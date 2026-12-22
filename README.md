# moi-sound

Preload short WAV effects and mix overlapping voices, stereo panning, pitch, groups and fades.

**0.4.0** for moi 2.0.0-beta.1 · [API reference](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0) · [Registry](https://moi-meta.github.io/moi-registry/?package=moi-sound@0.4.0) · [For moi 1.1](https://github.com/moi-meta/moi-sound/tree/v0.3.0)

Preload short WAV effects and play overlapping instances in [moi](https://github.com/moi-meta/moi). The public API deals in clips, voices and groups. The plugin uses the host’s existing SDL3 audio implementation. It adds no media player, codec bundle, extra permissions or background service.

**Targets** Windows x64, Android ARM64, Android x86-64, Linux x64, macOS ARM64 and macOS x64

The [editor metadata](moi-editor.json) ships with this version. Run `moi deps .` in your project to load it in VS Code and Zed.

## Use in a project

Run from the directory containing `moi.json`.

```sh
moi add moi-sound@0.4.0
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

Use the testing toolkit from [moi 2.0.0-beta.1](https://github.com/moi-meta/moi/blob/v2.0.0-beta.1/docs/testing.md#testing-an-app). From a moi 2.0.0-beta.1 checkout run `moi test --suite package-probe --source ../moi-sound`. Add a target and an SDK emulator serial for an Android install. The release probe uses a short original chime made with `scheme --script tests/tone.ss tests/probe/assets/tone.wav`.

For the deterministic mixer and device tests, compile `tests/audio.c` and `native/mixer.c` as C11 with the moi SDK’s `platforms/shared/include` and SDL3 headers. Link SDL3 and run the executable with `tests/probe/assets/tone.wav` as its argument. It uses the SDL dummy driver. These checks cover sample values and lifetimes. Acoustic latency depends on the device and audio route.

## Public API

Select a call for its parameters, return value, examples and source. For local help use `moi api list moi-sound`.

### `moi-sound`

`(import moi-sound:sound)`

| Call | Purpose |
| --- | --- |
| [`(sound/fade-out! instance ms)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/fade-out!) | Fade one voice from its current gain and stop it. Use 0 to 60000 whole milliseconds. |
| [`(sound/group name)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/group) | Look up or create a group by symbol. Up to 15 named groups are available. |
| [`(sound/load asset)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/load) | Preload a short WAV relative to the app assets folder. Call once on the app thread before playback. |
| [`(sound/mute! g)`<br>`(sound/mute! g enabled?)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/mute!) | Mute a group without interrupting playback. Pass #f to unmute. |
| [`(sound/play! sound options ...)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/play!) | Start a voice on the app thread. Options are :volume (0–1), :pitch (0.125–8), :pan (−1 to 1), :loop, :group and :fade-in (milliseconds). |
| [`(sound/playing? instance)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/playing%3F) | Check whether this particular voice is still active. |
| [`(sound/stop! instance)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/stop!) | Stop one voice immediately. Other instances of the clip keep playing. |
| [`(sound/unload! sound)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/unload!) | Stop every instance of the clip and release the decoded samples. |
| [`(sound/volume! target level)`](https://moi-meta.github.io/moi/v2.0.0-beta.1/#moi-sound@0.4.0/volume!) | Set a voice or group gain from 0 (silent) to 1 (full). |
