#include "moi_plugin.h"
#include "mixer.h"
#include <limits.h>

enum { CLIPS = 64, BLOCK = 256, STRIDE = 2 * sizeof(float) };
typedef struct {
    uint64_t id;
    SoundClip data;
} Slot;

static Slot slots[CLIPS];
static uint64_t serial;
static SoundMixer mixer;
static const SDL_AudioSpec format = {SDL_AUDIO_F32, 2, SOUND_RATE};
static SDL_AudioStream *stream;
static bool foreground, running, output_failed;
static SDL_AudioDeviceID output_device;
static Uint64 last_mix, retry_at;

// SDL holds the stream lock here. Only the app thread creates resources
// or changes the device state. Never cross into Scheme on the audio thread.
static void SDLCALL fill(void *unused, SDL_AudioStream *out, int bytes, int total) {
    (void)unused;
    (void)total;
    float block[BLOCK * 2];
    while (bytes > 0) {
        unsigned n = SDL_min(BLOCK, 1 + (bytes - 1) / STRIDE);
        if (!sound_mix(&mixer, block, n)) return;
        last_mix = SDL_GetTicks();
        if (!SDL_PutAudioStreamData(out, block, (int)n * STRIDE)) {
            output_failed = true;
            return;
        }
        bytes -= (int)n * STRIDE;
    }
}

static bool open_output(void) {
    if (stream) return true;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, fill, NULL);
    if (!stream) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    else output_device = SDL_GetAudioStreamDevice(stream);
    last_mix = SDL_GetTicks();
    return stream != NULL;
}

// Pausing the logical SDL device alone leaves Android's AAudio track active.
// Destroy the stream on the app thread, outside the audio callback lock.
static void close_output(void) {
    if (!stream) return;
    SDL_DestroyAudioStream(stream);
    stream = NULL;
    output_device = 0;
    running = output_failed = false;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

static Slot *lookup(uint64_t id) {
    for (unsigned i = 0; i < CLIPS; i++)
        if (slots[i].id == id) return &slots[i];
    return NULL;
}

static uint64_t convert_clip(const SDL_AudioSpec *source, const Uint8 *samples, Uint32 length) {
    Slot *slot = lookup(0);
    if (!slot) {
        SDL_SetError("All sound slots are in use");
        return 0;
    }
    Uint8 *converted = NULL;
    int size = 0;
    if (!length || length > INT_MAX) {
        SDL_SetError("Invalid sound length");
        return 0;
    }
    // SDL returns an owned buffer even when the input already matches.
    bool ok = SDL_ConvertAudioSamples(source, samples, (int)length, &format, &converted, &size);
    if (!ok || size < STRIDE || size % STRIDE || (foreground && !open_output())) {
        SDL_free(converted);
        return 0;
    }
    // A free slot is unreachable from the callback until sound_start.
    slot->data = (SoundClip){(float *)converted, (unsigned)size / STRIDE};
    slot->id = ++serial;
    return slot->id;
}

static uint64_t load_clip(const char *asset) {
    if (!lookup(0)) return 0;
    char *path = moi_asset_path(asset);
    if (!path) return 0;
    SDL_AudioSpec source;
    Uint8 *wav = NULL;
    Uint32 length = 0;
    bool ok = SDL_LoadWAV(path, &source, &wav, &length);
    SDL_free(path);
    if (!ok) return 0;
    uint64_t id = convert_clip(&source, wav, length);
    SDL_free(wav);
    return id;
}

static uint64_t load_pcm(const Uint8 *samples, Uint32 length, unsigned encoding, int rate, int channels) {
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_U8, SDL_AUDIO_S16LE, SDL_AUDIO_F32LE };
    if (!samples || !length || encoding >= SDL_arraysize(formats) ||
        rate < 8000 || rate > 192000 || (channels != 1 && channels != 2)) return 0;
    SDL_AudioSpec source = {formats[encoding], channels, rate};
    unsigned stride = (unsigned)channels * SDL_AUDIO_BYTESIZE(source.format);
    if (length % stride || length / stride > (unsigned)rate * 10) return 0;
    if (source.format == SDL_AUDIO_F32LE) {
        // Check the IEEE magnitude bits before resampling. Reject NaNs,
        // infinities and out-of-range values even in fast-math builds.
        for (Uint32 i = 0; i < length; i += 4) {
            Uint32 bits;
            SDL_memcpy(&bits, samples + i, sizeof(bits));
            if ((SDL_Swap32LE(bits) & 0x7fffffffu) > 0x3f800000u) return 0;
        }
    }
    return convert_clip(&source, samples, length);
}

static void clear_slot(Slot *slot) {
    SDL_free((void *)slot->data.samples);
    *slot = (Slot){0};
}

static int unload_clip(uint64_t id) {
    Slot *slot = id ? lookup(id) : NULL;
    if (!slot || (stream && !SDL_LockAudioStream(stream))) return 0;
    sound_release(&mixer, &slot->data);
    if (stream) SDL_UnlockAudioStream(stream);
    clear_slot(slot);
    for (unsigned i = 0; i < CLIPS; i++)
        if (slots[i].id) return 1;
    close_output();
    return 1;
}

static bool resume_output(void) {
    if (running) return true;
    if (!open_output() || !SDL_ResumeAudioStreamDevice(stream)) {
        close_output();
        return false;
    }
    running = true;
    return true;
}

static uint64_t play(uint64_t id, unsigned group, double volume, double pitch,
                     double pan, int loop, unsigned fade, unsigned priority, unsigned policy) {
    if (group >= SOUND_GROUPS) return 0;
    Slot *slot = id ? lookup(id) : NULL;
    // Resume before committing a replacement. A device failure must not
    // steal a voice or advance the caller's variation sequence.
    if (!slot || !foreground || mixer.paused[group] || !resume_output() || !SDL_LockAudioStream(stream)) {
        ++mixer.rejected[group];
        return 0;
    }
    uint64_t voice = 0;
    if (output_failed) ++mixer.rejected[group];
    else voice = sound_start(&mixer, &slot->data, group, (float)volume, pitch,
                             (float)pan, loop != 0, fade, priority, (enum SoundPolicy)policy);
    if (voice) last_mix = SDL_GetTicks();
    SDL_UnlockAudioStream(stream);
    return voice;
}

static int control(uint64_t id, int action, double value) {
    if (stream && !SDL_LockAudioStream(stream)) return 0;
    SoundVoice *v = sound_voice(&mixer, id);
    if (v) {
        if (action == 1) sound_fade(v, (unsigned)value);
        if (action == 2) v->volume = (float)value;
    }
    if (stream) SDL_UnlockAudioStream(stream);
    return v != NULL;
}

static int group_control(unsigned group, int action, double value) {
    if (group > SOUND_GROUPS || (group == SOUND_GROUPS && action != 5)) return 0;
    if (action == 4 && !value && foreground && mixer.paused[group] && !running &&
        sound_count(&mixer, group) && !resume_output()) return 0;
    if (stream && !SDL_LockAudioStream(stream)) return 0;
    bool ok = true;
    switch (action) {
    case 1: mixer.volume[group] = (float)value; break;
    case 2: mixer.muted[group] = value != 0; break;
    case 3: sound_stop_group(&mixer, group); break;
    case 4: mixer.paused[group] = value != 0; break;
    case 5: ok = sound_limit(&mixer, group, (unsigned)value); break;
    default: ok = false; break;
    }
    if (stream) SDL_UnlockAudioStream(stream);
    return ok;
}

static int statistics(unsigned group, Uint64 *out) {
    if (group > SOUND_GROUPS || (stream && !SDL_LockAudioStream(stream))) return 0;
    out[0] = mixer.capacity;
    out[1] = group == SOUND_GROUPS ? mixer.capacity : SDL_min(mixer.capacity, mixer.limit[group]);
    out[2] = sound_count(&mixer, group);
    out[3] = out[4] = 0;
    for (unsigned i = 0; i < SOUND_GROUPS; ++i) {
        if (group != SOUND_GROUPS && group != i) continue;
        out[3] += mixer.rejected[i];
        out[4] += mixer.replaced[i];
    }
    if (stream) SDL_UnlockAudioStream(stream);
    return 1;
}

static void interrupt_output(void) {
    close_output();
    for (unsigned i = 0; i < mixer.capacity; ++i)
        if (!mixer.voices[i].loop) mixer.voices[i].id = 0;
}

static bool audio_event(const SDL_Event *event) {
    // SDL migrates the default route itself. Ignore unrelated physical
    // devices and react only to the loss of our logical playback device.
    if (event->type == SDL_EVENT_AUDIO_DEVICE_REMOVED && !event->adevice.recording &&
        output_device && event->adevice.which == output_device) {
        interrupt_output();
        retry_at = SDL_GetTicks();
    }
    return false;
}

static void idle_at(Uint64 now) {
    if (foreground && !running && now >= retry_at && sound_advancing(&mixer)) {
        if (!resume_output()) retry_at = now + 1000;
        return;
    }
    if (!stream || !SDL_LockAudioStream(stream)) return;
    Uint64 elapsed = now >= last_mix ? now - last_mix : 0;
    bool failed = output_failed;
    bool quiet = elapsed > 250 && !sound_advancing(&mixer);
    SDL_UnlockAudioStream(stream);
    if (failed) {
        interrupt_output();
        retry_at = now + 1000;
        return;
    }
    if (!quiet) return;
    if (elapsed >= 5000) close_output();
    else if (running && SDL_PauseAudioStreamDevice(stream)) running = false;
}

static bool idle(void) {
    idle_at(SDL_GetTicks());
    return false;
}

static void active(bool enabled) {
    foreground = enabled;
    if (!enabled) interrupt_output();
    else if (!running && sound_advancing(&mixer) && !resume_output()) retry_at = SDL_GetTicks() + 1000;
}

static void shutdown_engine(void) {
    interrupt_output();
    for (unsigned i = 0; i < mixer.capacity; ++i) mixer.voices[i].id = 0;
    for (unsigned i = 0; i < CLIPS; i++) clear_slot(&slots[i]);
    running = foreground = false;
}

static void init(SDL_Window *window) {
    (void)window;
    uint64_t previous = mixer.serial;
    sound_init(&mixer);
    mixer.serial = previous;
    retry_at = 0;
    foreground = true;
    moi_plugin_bind("moi_sound_load", (void *)load_clip);
    moi_plugin_bind("moi_sound_pcm", (void *)load_pcm);
    moi_plugin_bind("moi_sound_statistics", (void *)statistics);
    moi_plugin_bind("moi_sound_unload", (void *)unload_clip);
    moi_plugin_bind("moi_sound_play", (void *)play);
    moi_plugin_bind("moi_sound_control", (void *)control);
    moi_plugin_bind("moi_sound_group", (void *)group_control);
}

const MoiPluginV2 moi_moi_sound_plugin = {
    .init = init, .active = active, .event = audio_event, .redraw = idle, .close = shutdown_engine
};
