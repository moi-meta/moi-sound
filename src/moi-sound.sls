(library (moi-sound)
  (export load load-pcm unload! bank next-clip
          play! playing? stop! fade-out! volume!
          group mute! pause! limit! capacity!
          voice-statistics)
  (import (except (chezscheme) load))

  ;; Keep all native calls on the app thread. Clips and voices have
  ;; distinct handles, so stopping one instance preserves its siblings.
  (define owner (get-thread-id))
  (define (check-owner)
    (unless (= (get-thread-id) owner)
      (error 'sound "use sound effects on the application thread")))
  (define-record-type clip (fields id))
  (define-record-type voice (fields id))
  (define-record-type mixer-group (fields id))
  (define-record-type (effect-bank make-bank bank?)
    (fields clips random? (mutable state)))
  (define groups (make-eq-hashtable))
  (define load-file (foreign-procedure "moi_sound_load" (utf-8) unsigned-64))
  (define load-bytes (foreign-procedure "moi_sound_pcm" (u8* unsigned unsigned int int) unsigned-64))
  (define release-file (foreign-procedure "moi_sound_unload" (unsigned-64) int))
  (define start (foreign-procedure "moi_sound_play"
                  (unsigned-64 unsigned double double double int unsigned unsigned unsigned) unsigned-64))
  (define control (foreign-procedure "moi_sound_control" (unsigned-64 int double) int))
  (define adjust (foreign-procedure "moi_sound_group" (unsigned int double) int))
  (define read-stats (foreign-procedure "moi_sound_statistics" (unsigned u8*) int))
  (define all-groups 16)

  (define (integer-in who x low high)
    (unless (and (fixnum? x) (<= low x high))
      (error who "expected a whole number in range" x low high))
    x)

  (define (load-pcm data format rate channels)
    (check-owner)
    (integer-in 'load-pcm rate 8000 192000)
    (integer-in 'load-pcm channels 1 2)
    (let* ([code (case format
                   [(u8) 0] [(s16le) 1] [(f32le) 2]
                   [else (error 'load-pcm "expected u8, s16le or f32le" format)])]
           [stride (* channels (bitwise-arithmetic-shift-left 1 code))]
           [size (bytevector-length data)])
      (unless (and (positive? size) (zero? (mod size stride)) (<= size (* 10 rate stride)))
        (error 'load-pcm "expected whole frames and up to ten seconds of audio" size))
      (let ([id (load-bytes data size code rate channels)])
        (and (positive? id) (make-clip id)))))

  ;; A bank borrows clip handles. Keep the order and generator private to
  ;; this bank. Neither rejection nor inspection consumes a variation.
  (define bank
    (case-lambda
      [(clips) (bank clips 'sequential)]
      [(clips mode) (bank clips mode #f)]
      [(clips mode seed)
       (check-owner)
       (unless (and (list? clips) (<= 1 (length clips) 64) (for-all clip? clips))
         (error 'bank "expected a list of 1 to 64 clips"))
       (case mode
         [(sequential)
          (when seed (error 'bank "a sequential bank takes no seed"))
          (make-bank (list->vector clips) #f 0)]
         [(random)
          (make-bank (list->vector clips) #t (integer-in 'bank seed 0 #xffffffff))]
         [else (error 'bank "expected sequential or random" mode)])]))
  (define (next-state b)
    (let ([s (effect-bank-state b)])
      (if (effect-bank-random? b)
          (bitwise-and #xffffffff (+ 1013904223 (* 1664525 s)))
          (mod (+ s 1) (vector-length (effect-bank-clips b))))))
  (define (next-clip b)
    (check-owner)
    (let ([clips (effect-bank-clips b)])
      (vector-ref clips (if (effect-bank-random? b)
                            (quotient (* (next-state b) (vector-length clips)) #x100000000)
                            (effect-bank-state b)))))

  (define (load asset)
    (check-owner)
    (unless (and (string? asset)
                 (let loop ([i 0] [begin 0])
                   (cond
                     [(or (= i (string-length asset)) (char=? (string-ref asset i) #\/))
                      (and (> i begin) (not (member (substring asset begin i) '("." "..")))
                           (or (= i (string-length asset)) (loop (+ i 1) (+ i 1))))]
                     [(memv (string-ref asset i) '(#\nul #\: #\\)) #f]
                     [else (loop (+ i 1) begin)])))
      (error 'load "expected a relative WAV asset path" asset))
    (let ([id (load-file asset)]) (and (positive? id) (make-clip id))))
  (define (unload! sound)
    (check-owner)
    (not (zero? (release-file (clip-id sound)))))

  (define (group name)
    (check-owner)
    (unless (symbol? name) (error 'group "expected a group name" name))
    (or (hashtable-ref groups name #f)
        (let ([id (+ (hashtable-size groups) 1)])
          (when (> id 15) (error 'group "all 15 named groups are in use"))
          (let ([g (make-mixer-group id)])
            (hashtable-set! groups name g)
            g))))
  (define (bounded x low high)
    (unless (and (real? x) (<= low x high))
      (error 'sound "value outside the allowed range" x low high))
    (inexact x))
  (define (milliseconds x)
    (unless (and (fixnum? x) (<= 0 x 60000))
      (error 'sound "expected a whole duration in milliseconds, 0 to 60000" x))
    x)
  (define (flag x)
    (unless (boolean? x) (error 'sound "expected a boolean" x))
    (if x 1 0))
  (define (play! sound . options)
    (check-owner)
    (let ([gain 1.0] [pitch 1.0] [pan 0.0] [looping 0] [fade 0] [bus 0]
          [priority 0] [policy 0])
      (let parse ([args options] [seen '()])
        (unless (null? args)
          (when (or (null? (cdr args)) (memq (car args) seen))
            (error 'play! "missing value or repeated option" (car args)))
          (let ([value (cadr args)])
            (case (car args)
              [(volume) (set! gain (bounded value 0 1))]
              [(pitch) (set! pitch (bounded value 1/8 8))]
              [(pan) (set! pan (bounded value -1 1))]
              [(loop) (set! looping (flag value))]
              [(fade-in) (set! fade (milliseconds value))]
              [(group) (set! bus (mixer-group-id value))]
              [(priority) (set! priority (integer-in 'play! value 0 255))]
              [(replace) (set! policy (case value
                                        [(reject) 0] [(oldest) 1] [(lowest-priority) 2]
                                        [else (error 'play! "unknown replacement policy" value)]))]
              [else (error 'play! "unknown playback option" (car args))]))
          (parse (cddr args) (cons (car args) seen))))
      (let* ([clip (if (bank? sound) (next-clip sound) sound)]
             [id (start (clip-id clip) bus gain pitch pan looping fade priority policy)])
        (and (positive? id)
             (begin
               (when (bank? sound) (effect-bank-state-set! sound (next-state sound)))
               (make-voice id))))))
  (define (playing? instance)
    (check-owner)
    (not (zero? (control (voice-id instance) 0 0.0))))
  (define (fade-out! instance ms)
    (check-owner)
    (not (zero? (control (voice-id instance) 1 (inexact (milliseconds ms))))))
  (define (stop! instance)
    (check-owner)
    (if (mixer-group? instance)
        (positive? (adjust (mixer-group-id instance) 3 0.0))
        (fade-out! instance 0)))
  (define (capacity! count)
    (check-owner)
    (positive? (adjust all-groups 5 (inexact (integer-in 'capacity! count 1 128)))))
  (define (limit! g count)
    (check-owner)
    (positive? (adjust (mixer-group-id g) 5 (inexact (integer-in 'limit! count 1 128)))))
  (define pause!
    (case-lambda
      [(g) (pause! g #t)]
      [(g enabled?)
       (check-owner)
       (positive? (adjust (mixer-group-id g) 4 (inexact (flag enabled?))))]))
  (define voice-statistics
    (case-lambda
      [() (voice-statistics #f)]
      [(g)
       (check-owner)
       (let ([data (make-bytevector 40)])
         (and (positive? (read-stats (if g (mixer-group-id g) all-groups) data))
              (map (lambda (k i) (cons k (bytevector-u64-native-ref data i)))
                   '(capacity limit active rejected replaced) '(0 8 16 24 32))))]))
  (define (volume! target level)
    (check-owner)
    (let ([x (bounded level 0 1)])
      (not (zero? (if (voice? target)
                      (control (voice-id target) 2 x)
                      (adjust (mixer-group-id target) 1 x))))))
  (define mute!
    (case-lambda
      [(g) (mute! g #t)]
      [(g enabled?)
       (check-owner)
       (not (zero? (adjust (mixer-group-id g) 2 (inexact (flag enabled?)))))])))
