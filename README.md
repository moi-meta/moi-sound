# moi-sound

Preload short WAV or PCM effects and mix overlapping voices in [moi](https://github.com/moi-meta/moi). A bank chooses a variation for each successful play. Set voice limits and priorities to keep important sounds audible during a burst.

**0.5.0** · [Release](https://github.com/moi-meta/moi-sound/releases/tag/v0.5.0) · [Registry](https://moi-meta.github.io/moi-registry/?package=moi-sound@0.5.0) · [Previous version](https://github.com/moi-meta/moi-sound/tree/v0.4.0) · [MIT](LICENSE)

The package uses SDL3 and native plugin ABI 2 on Windows x64, Linux x64, macOS ARM64 and x64, and Android ARM64 and x86-64. It supports the moi 2.x series from 2.0.0-beta.1, including 2.0.0-rc.1. No package dependencies, extra permissions or background services are required. Use [moi-playback](https://github.com/moi-meta/moi-playback) or [moi-mpv](https://github.com/moi-meta/moi-mpv) for music and video.

## Use in a project

Run from the directory containing `moi.json`.

```sh
moi add moi-sound@0.5.0
moi deps .
```

To upgrade an existing pin, run `moi update moi-sound@0.5.0`. Existing WAV calls need no changes. The default mixer still has 32 voices, 64 clip slots, 15 named groups plus the default group, and rejects new voices when full. Run `moi api list moi-sound` for local help. [Editor metadata](moi-editor.json) provides signatures and examples for VS Code and Zed.

Place a short WAV at `assets/sounds/click.wav`. Load it once from the app thread. Trigger playback from an event or effect so a redraw cannot repeat the sound.

```scheme
(import
  moi-sound:sound)

(def effects (sound/group :effects))
(def click (sound/load "sounds/click.wav"))

(defn confirm! []
  (and click (sound/play! click :group effects :volume 0.7 :pitch 1.1)))
```

Each successful call returns a distinct voice. Save a handle to stop or fade a loop. A failed load or playback returns `#f`. An invalid asset path, option or argument raises an error.

## Prepare variations

Prepare samples before the first cue. Keep recording edits, synthesis and cue names in the app. In this example the caller supplies two bytevectors of 32 kHz stereo float samples.

```scheme
(defn load-impacts [soft hard]
  (let* [a (sound/load-pcm soft :f32le 32000 2)
      b (sound/load-pcm hard :f32le 32000 2)]
    (if (and a b)
      (cons (sound/bank (list a b) :random 42) (list a b))
      (begin
        (when a (sound/unload! a))
        (when b (sound/unload! b))
        #f))))

(defn impact! [impacts pan]
  (and impacts
    (sound/play! (car impacts) :group effects :pan pan :priority 10 :replace :lowest-priority)))

(defn release-impacts! [impacts]
  (when impacts (for-each sound/unload! (cdr impacts))))
```

- `(sound/load-pcm data format rate channels)` copies interleaved whole frames from a bytevector. Reuse the bytes immediately. Supported formats are unsigned `:u8`, signed little-endian `:s16le` and little-endian IEEE `:f32le`. Nonfinite floats and values outside −1 to 1 return `#f`. Use 8000–192000 Hz and 1 or 2 channels, left then right for stereo. Empty, partial or over-ten-second PCM buffers raise an error.
- WAV and PCM share the same 64 slots. SDL converts each clip to 48 kHz stereo float on the application thread, about 384,000 bytes per second. The audio callback only mixes prepared samples. Keep the clips for cleanup and call `(sound/unload! clip)` on each. Unloading stops its voices immediately and frees its samples.
- `(sound/bank clips)` or `(sound/bank clips :sequential)` cycles through 1–64 clips in list order. `(sound/bank clips :random seed)` uses an independent unsigned 32-bit seed. Equal seeds and clip order give equal sequences, including possible repeats. `(sound/next-clip bank)` previews the next choice. Rejected starts leave that choice unchanged.
- Banks copy the order and borrow the clip handles. Keep the original clips loaded while using the bank. If the next handle was unloaded, playback returns `#f` until you rebuild the bank. Dropping a bank has no effect on clip lifetimes.

## Manage voices

```scheme
(sound/capacity! 64)
(sound/limit! effects 12)
(sound/pause! effects)
(sound/pause! effects #f)
(sound/stop! effects)
(sound/voice-statistics effects)
```

Set `capacity!` and `limit!` between 1 and 128. Both return `#f` without changes if shrinking would discard any active voice. A group's effective limit is the smaller of its configured ceiling (initially 128) and global capacity. Use `(sound/group name)` with a symbol to retrieve the same group each time.

`play!` accepts a clip or bank and optional keyword pairs. Pass quoted symbols such as `'volume` in Scheme source.

| Option | Default | Meaning |
| --- | --- | --- |
| `:group` | Default group | Named group from `sound/group` |
| `:volume` | 1 | Gain from 0 to 1 |
| `:pan` | 0 | −1 left to 1 right |
| `:pitch` | 1 | Playback rate from 0.125 to 8, also changing duration |
| `:loop` | `#f` | Repeat until stopped |
| `:fade-in` | 0 | Whole milliseconds from 0 to 60000 |
| `:priority` | 0 | Integer 0–255, higher is more important |
| `:replace` | `:reject` | Admission policy when a limit is reached |

At the group limit, only that group's voices can be replaced. If only global capacity is full, any group is eligible. Loops, paused voices and voices of higher priority than the incoming cue are always protected. `:reject` never replaces. `:oldest` takes the oldest eligible voice. `:lowest-priority` takes the least important eligible voice, breaking ties by age. With no candidate the call returns `#f`. Replacement invalidates the old handle immediately.

| Call | Behavior |
| --- | --- |
| `(sound/playing? voice)` | Check whether a handle is still active, including while paused. |
| `(sound/volume! target level)` | Set a voice or group gain from 0 to 1. |
| `(sound/mute! group)` | Silence the group while time advances. Pass a second argument of `#f` to unmute. |
| `(sound/pause! group)` | Freeze positions and fades and reject new starts. Pass `#f` to resume. |
| `(sound/stop! target)` | Immediately stop one voice or all voices in a group, including loops. |
| `(sound/fade-out! voice ms)` | Fade to silence and stop within 0–60000 whole milliseconds. |
| `(sound/voice-statistics)` | Read mixer totals. Supply a group for its own counters. |

Controls return a boolean indicating success. Statistics return an association list or `#f` if locking fails. `:capacity` is global, `:limit` is effective capacity and `:active` includes paused and muted voices. Since initialization, `:rejected` counts failed starts against the requesting group and `:replaced` counts evictions against the displaced group. Stops and natural completions do not count as evictions.

## Lifetime and verification

Call the API on the application thread. Backgrounding discards one-shots and suspends loops. SDL handles changes to the default route. A lost logical output or stream failure closes the output, discards one-shots and retries for surviving loops in the foreground. An explicitly paused group stays paused. The stream pauses after 250 ms without advancing voices and closes after five idle seconds. Unloading the last clip closes it immediately. Shutdown releases all clips.

From a sibling moi SDK checkout run `./moi test --suite package-probe --source ../moi-sound`. Use `.\moi.cmd` on Windows. The [release probe](tests/probe/main.moi) checks legacy WAV calls, deterministic variations, overload, counters and slot limits. Supply an Android target and a disposable emulator serial to run on Android.

Build [the native tests](tests/audio.c) from this repository with CMake, setting `MOI_ROOT` to the SDK checkout and `SDL3_DIR` to the directory containing SDL3Config.cmake. Run the resulting `audio` binary with `tests/probe/assets/tone.wav` and optionally `--bench` for [mixer cost and dummy-device latency](tests/measure.h). Release builds keep the test assertions enabled. These tests use no microphone or speakers.
