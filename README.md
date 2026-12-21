# moi-sound

Use [moi-sound 0.2.0](https://github.com/moi-meta/moi-sound/tree/v0.2.0) with [moi 0.85](https://github.com/moi-meta/moi/blob/v0.85.0/docs/sdk-upgrades.md). The catalog also admits 1.0.0-rc.1, 1.0.0-rc.2 and stable 1.0.x. For an older SDK, keep [0.1.1](https://github.com/moi-meta/moi-sound/tree/v0.1.1) and its original pins.

Preload short WAV effects and play overlapping instances in [moi](https://github.com/moi-meta/moi). The public API deals in clips, voices and groups. The plugin uses the host’s existing SDL3 audio implementation. It adds no media player, codec bundle, extra permissions or background service.

**Targets** Windows x64, Android ARM64, Android x86-64, Linux x64, macOS ARM64 and macOS x64

The [editor metadata](moi-editor.json) ships with this version. Run `moi deps .` in your project to load it in VS Code and Zed. For an older SDK, keep the [previous release](https://github.com/moi-meta/moi-sound/releases/tag/v0.1.0).

## Use in a project

Run from the directory containing `moi.json`.

```sh
moi add moi-sound@0.2.0
```

For long music tracks and video, see [moi-playback](https://github.com/moi-meta/moi-playback). For a UI cue, place a WAV file in your app’s `assets/sounds/` directory. Load it once from the app thread.

```scheme
(import
  moi
  moi-sound:sound)

(def effects (sound/group 'effects))
(def click (sound/load "sounds/click.wav"))

(defn confirm! []
  (when click
    (sound/play! click :group effects :volume 0.7 :pitch 1.1)))

(defn quieter! []
  (sound/volume! effects 0.4))

(defn silence! []
  (sound/mute! effects #t))
```

Each call to `play!` returns an independent voice. The same clip can be playing in many voices. For a sustained sound, retain its voice handle and stop it explicitly.

```scheme
(def rain (sound/load "sounds/rain.wav"))
(def ambience (and rain (sound/play! rain :loop #t :fade-in 400 :pan -0.2)))
(when ambience (sound/fade-out! ambience 500))
```

## Operating limits

The plugin uses ABI 2. Call it from the application thread. Launch sounds from an event or effect so redraws do not retrigger them.

- `load` resolves a relative asset name, opens the output device on demand and decodes WAV data into memory. It returns a clip or `#f` for missing, invalid or unavailable audio. Keep clips short. The internal 48 kHz stereo float format occupies 384,000 bytes per second.
- `play!` accepts `:volume` from 0 to 1, `:pan` from −1 (left) to 1 (right), `:pitch` from 0.125 to 8, `:loop` as a boolean, a named `:group` and `:fade-in` in whole milliseconds. Defaults are full volume, center, original speed, one pass, the default group and no fade. In Scheme source pass quoted symbols such as `'volume` for the option names. Pitch changes the speed and duration too.
- There are 64 clip slots and 32 voices. When full, loading or playing returns `#f`. An unloaded clip or a backgrounded app cannot start a voice. Invalid paths and options raise an error.
- `group` accepts a symbol and returns the same group for each name, up to 15 named groups. `volume!` adjusts an active voice or group. `mute!` silences a group without interrupting playback. Pass `#f` as the second argument to unmute.
- `playing?` checks a voice. `stop!` ends it immediately. `fade-out!` ramps from its current gain and stops the voice. Both fade durations range from 0 to 60,000 ms. Playback controls return a boolean indicating success.
- `unload!` stops all voices using a clip and releases its samples. Old handles cannot affect newly allocated voices. Backgrounding discards one-shots and pauses loops. Foregrounding resumes loops. Unloading the last clip or leaving the foreground closes the output device. After a quarter second of silence, the stream pauses. After five idle seconds the device closes. Samples stay decoded, so the next voice needs only to reopen the device. Shutdown releases all clips automatically.

See [Daybreak](https://github.com/moi-meta/moi/tree/main/examples/daybreak) for a working example.

## Testing

Use the testing toolkit from [moi 0.61.0 or later](https://github.com/moi-meta/moi/blob/main/docs/testing.md#testing-an-app). From a moi 0.85.0 or later checkout run `moi test --suite package-probe --source ../moi-sound`. Add a target and an SDK emulator serial for an Android install. The release probe uses a short original chime made with `scheme --script tests/tone.ss tests/probe/assets/tone.wav`.

For the deterministic mixer and device tests, compile `tests/audio.c` and `native/mixer.c` as C11 with the moi SDK’s `platforms/shared/include` and SDL3 headers. Link SDL3 and run the executable with `tests/probe/assets/tone.wav` as its argument. It uses the SDL dummy driver. These checks cover sample values and lifetimes. Acoustic latency depends on the device and audio route.
