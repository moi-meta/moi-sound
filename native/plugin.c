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
static bool foreground, running;
static Uint64 last_mix;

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
        if (!SDL_PutAudioStreamData(out, block, (int)n * STRIDE)) return;
        bytes -= (int)n * STRIDE;
    }
}

static bool open_output(void) {
    if (stream) return true;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, fill, NULL);
    if (!stream) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    last_mix = SDL_GetTicks();
    return stream != NULL;
}

// Pausing the logical SDL device alone leaves Android's AAudio track active.
// Destroy the stream on the app thread, outside the audio callback lock.
static void close_output(void) {
    if (!stream) return;
    SDL_DestroyAudioStream(stream);
    stream = NULL;
    running = false;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

static Slot *lookup(uint64_t id) {
    for (unsigned i = 0; i < CLIPS; i++)
        if (slots[i].id == id) return &slots[i];
    return NULL;
}

static uint64_t load_clip(const char *asset) {
    Slot *slot = lookup(0);
    if (!slot) {
        SDL_SetError("All sound slots are in use");
        return 0;
    }
    char *path = moi_asset_path(asset);
    if (!path) return 0;
    SDL_AudioSpec source;
    Uint8 *wav = NULL, *converted = NULL;
    Uint32 length = 0;
    int size = 0;
    bool ok = SDL_LoadWAV(path, &source, &wav, &length);
    SDL_free(path);
    if (!ok) return 0;
    if (!length || length > INT_MAX) {
        SDL_free(wav);
        SDL_SetError("Invalid sound length");
        return 0;
    }
    ok = SDL_ConvertAudioSamples(&source, wav, (int)length, &format, &converted, &size);
    SDL_free(wav);
    if (!ok || size < STRIDE || (foreground && !open_output())) {
        SDL_free(converted);
        return 0;
    }
    // A free slot is unreachable from the callback until sound_start.
    slot->data = (SoundClip){(float *)converted, (unsigned)size / STRIDE};
    slot->id = ++serial;
    return slot->id;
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

static uint64_t play(uint64_t id, unsigned group, double volume, double pitch,
                     double pan, int loop, unsigned fade) {
    Slot *slot = id ? lookup(id) : NULL;
    if (!slot || !foreground || !open_output()) return 0;
    if (!SDL_LockAudioStream(stream)) return 0;
    uint64_t voice = sound_start(&mixer, &slot->data, group, (float)volume, pitch,
                                 (float)pan, loop != 0, fade, 0, SOUND_REJECT);
    if (voice) last_mix = SDL_GetTicks();
    SDL_UnlockAudioStream(stream);
    if (voice && !running) {
        running = SDL_ResumeAudioStreamDevice(stream);
        if (!running) {
            SDL_LockAudioStream(stream);
            SoundVoice *v = sound_voice(&mixer, voice);
            if (v) sound_fade(v, 0);
            SDL_UnlockAudioStream(stream);
            return 0;
        }
    }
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
    if (group >= SOUND_GROUPS || (stream && !SDL_LockAudioStream(stream))) return 0;
    if (action == 1) mixer.volume[group] = (float)value;
    if (action == 2) mixer.muted[group] = value != 0;
    if (stream) SDL_UnlockAudioStream(stream);
    return 1;
}

static void idle_at(Uint64 now) {
    if (!stream || !SDL_LockAudioStream(stream)) return;
    Uint64 elapsed = now >= last_mix ? now - last_mix : 0;
    bool quiet = elapsed > 250;
    for (unsigned i = 0; quiet && i < mixer.capacity; i++)
        if (mixer.voices[i].id) quiet = false;
    SDL_UnlockAudioStream(stream);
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
    if (!enabled) {
        close_output();
        for (unsigned i = 0; i < mixer.capacity; i++)
            if (!mixer.voices[i].loop) mixer.voices[i].id = 0;
    } else if (!running) {
        for (unsigned i = 0; i < mixer.capacity; i++)
            if (mixer.voices[i].id) {
                if (open_output()) running = SDL_ResumeAudioStreamDevice(stream);
                break;
            }
    }
}

static void shutdown_engine(void) {
    close_output();
    for (unsigned i = 0; i < CLIPS; i++) clear_slot(&slots[i]);
    running = foreground = false;
}

static void init(SDL_Window *window) {
    (void)window;
    sound_init(&mixer);
    foreground = true;
    moi_plugin_bind("moi_sound_load", (void *)load_clip);
    moi_plugin_bind("moi_sound_unload", (void *)unload_clip);
    moi_plugin_bind("moi_sound_play", (void *)play);
    moi_plugin_bind("moi_sound_control", (void *)control);
    moi_plugin_bind("moi_sound_group", (void *)group_control);
}

const MoiPluginV2 moi_moi_sound_plugin = {
    .init = init, .active = active, .redraw = idle, .close = shutdown_engine
};
