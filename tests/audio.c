#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../native/plugin.c"
#include "measure.h"

char *moi_asset_path(const char *name) { return SDL_strdup(name); }
static int bindings;
void moi_plugin_bind(const char *name, void *function) {
    assert(!strncmp(name, "moi_sound_", 10) && function);
    bindings++;
}

static void offline(void) {
    SoundMixer m;
    sound_init(&m);
    float samples[] = {1, 1, 0, 0};
    SoundClip c = {samples, 2};
    float out[256];
    assert(!sound_mix(&m, out, 1));
    assert(!sound_start(&m, &c, 0, 1, 0, 0, true, 0, 0, SOUND_REJECT));
    uint64_t a = sound_start(&m, &c, 1, 1, 0.5, -1, true, 0, 0, SOUND_REJECT);
    uint64_t b = sound_start(&m, &c, 0, 0.5, 1, 1, false, 0, 0, SOUND_REJECT);
    m.volume[1] = 0.75f;
    assert(a && b && a != b);
    assert(sound_mix(&m, out, 4));
    assert(out[0] == 0.75f && out[1] == 0.5f);
    assert(out[2] == 0.375f && out[3] == 0);
    assert(out[4] == 0 && out[6] == 0.375f);
    assert(!sound_voice(&m, b));
    m.muted[1] = true;
    sound_mix(&m, out, 1);
    assert(out[0] == 0 && out[1] == 0);
    m.muted[1] = false;
    sound_mix(&m, out, 1);
    assert(out[0] == 0.375f);
    sound_release(&m, &c);
    assert(!sound_voice(&m, a));

    c.frames = 1;
    a = sound_start(&m, &c, 0, 1, 8, 0, true, 1, 0, SOUND_REJECT);
    sound_mix(&m, out, 24);
    assert(out[0] == 0);
    sound_fade(sound_voice(&m, a), 1);
    sound_mix(&m, out, 49);
    assert(fabsf(out[0] - 0.5f) < 0.001f && fabsf(out[48] - 0.25f) < 0.001f);
    assert(out[96] == 0 && !sound_voice(&m, a));
    for (unsigned i = 0; i < SOUND_VOICES; i++)
        assert(sound_start(&m, &c, 0, 0.8f, 1, 0, true, 0, 0, SOUND_REJECT));
    assert(!sound_start(&m, &c, 0, 1, 1, 0, false, 0, 0, SOUND_REJECT));
    sound_mix(&m, out, 1);
    assert(out[0] == 1 && out[1] == 1);
    sound_release(&m, &c);
    assert(!sound_mix(&m, out, 1));
    puts("PASS stereo overlap, limits, interpolation, groups, mute, fades, loops and release");
}

static void limits(void) {
    SoundMixer m;
    sound_init(&m);
    float data[] = {1, -1, 1, -1}, out[4];
    SoundClip c = {data, 2};
    assert(m.capacity == 32 && !sound_limit(&m, SOUND_GROUPS, 129));
    assert(sound_limit(&m, SOUND_GROUPS, 4) && sound_limit(&m, 1, 2));
    assert(!sound_limit(&m, 1, 0));
    uint64_t loop = sound_start(&m, &c, 0, 1, 1, 0, true, 0, 0, SOUND_REJECT);
    uint64_t a = sound_start(&m, &c, 1, 1, 1, 0, false, 0, 3, SOUND_REJECT);
    uint64_t b = sound_start(&m, &c, 1, 1, 1, 0, false, 0, 1, SOUND_REJECT);
    assert(loop && a && b && !sound_limit(&m, 1, 1));
    assert(!sound_start(&m, &c, 1, 1, 1, 0, false, 0, 255, SOUND_REJECT));
    assert(!sound_start(&m, &c, 1, 1, 1, 0, false, 0, 0, SOUND_LOWEST));
    uint64_t d = sound_start(&m, &c, 1, 1, 1, 0, false, 0, 4, SOUND_LOWEST);
    assert(d && !sound_voice(&m, b) && sound_voice(&m, a));
    assert(sound_start(&m, &c, 1, 1, 1, 0, false, 0, 5, SOUND_OLDEST));
    assert(!sound_voice(&m, a) && sound_voice(&m, d));
    assert(m.rejected[1] == 2 && m.replaced[1] == 2 && sound_count(&m, 1) == 2);
    assert(!sound_limit(&m, SOUND_GROUPS, 2));
    uint64_t tail = sound_start(&m, &c, 2, 1, 1, 0, false, 0, 9, SOUND_REJECT);
    assert(tail);
    m.paused[1] = true;
    assert(!sound_start(&m, &c, 1, 1, 1, 0, false, 0, 255, SOUND_LOWEST));
    assert(!sound_start(&m, &c, 3, 1, 1, 0, false, 0, 8, SOUND_OLDEST));
    uint64_t replacement = sound_start(&m, &c, 3, 1, 1, 0, false, 0, 9, SOUND_LOWEST);
    assert(replacement && !sound_voice(&m, tail) && m.replaced[2] == 1);
    assert(sound_mix(&m, out, 1) && out[0] == 1 && out[1] == -1);
    assert(sound_voice(&m, d)->position == 0 && sound_voice(&m, loop)->position == 1);
    sound_stop_group(&m, 1);
    assert(sound_limit(&m, SOUND_GROUPS, 2));
    assert(sound_voice(&m, replacement)->position == 1 && sound_voice(&m, loop));
    assert(sound_limit(&m, SOUND_GROUPS, 128) && sound_count(&m, SOUND_GROUPS) == 2);
    sound_release(&m, &c);
    for (unsigned i = 0; i < 128; ++i)
        assert(sound_start(&m, &c, 0, 1, 1, 0, true, 0, 0, SOUND_REJECT));
    assert(!sound_start(&m, &c, 0, 1, 1, 0, false, 0, 255, SOUND_OLDEST));
    assert(sound_mix(&m, out, 2) && out[0] == 1 && out[3] == -1);
    m.paused[0] = true;
    assert(!sound_advancing(&m) && !sound_mix(&m, out, 2));
    sound_stop_group(&m, 0);
    assert(!sound_count(&m, SOUND_GROUPS));
    puts("PASS group isolation, overload policies, counters, loop protection, compaction and pause");
}

static void pcm_and_recovery(void) {
    init(NULL);
    float data[4096] = {0.5f, -0.75f};
    Uint8 *bytes = (Uint8 *)data;
    assert(!load_pcm(bytes, 0, 0, 48000, 1));
    assert(!load_pcm(bytes, 7, 1, 48000, 2));
    assert(!load_pcm(bytes, 8, 3, 48000, 1));
    assert(!load_pcm(bytes, 8, 1, 0, 1));
    assert(!load_pcm(bytes, 8, 1, 48000, 3));
    assert(!load_pcm(bytes, 80001, 0, 8000, 1));
    float invalid[] = { NAN, INFINITY, -INFINITY, 1.5f, -1.5f };
    for (unsigned i = 0; i < SDL_arraysize(invalid); ++i)
        assert(!load_pcm((Uint8 *)&invalid[i], 4, 2, 48000, 1));
    assert(!stream);
    uint64_t id = load_pcm(bytes, sizeof(data), 2, 48000, 2);
    assert(id && stream && !running);
    data[0] = 0;
    assert(lookup(id)->data.samples[0] == 0.5f && lookup(id)->data.samples[1] == -0.75f);
    uint64_t mono = load_pcm(bytes, 3200, 1, 32000, 1);
    uint64_t u8 = load_pcm(bytes, 800, 0, 8000, 1);
    assert(mono && u8 && lookup(mono)->data.frames == 2400 && lookup(u8)->data.frames == 4800);
    assert(unload_clip(mono) && unload_clip(u8));
    assert(group_control(1, 5, 1) && group_control(SOUND_GROUPS, 5, 64));
    uint64_t loop = play(id, 1, 1, 1, 0, 1, 0, 4, SOUND_REJECT);
    assert(loop && !play(id, 1, 1, 1, 0, 0, 0, 255, SOUND_LOWEST));
    Uint64 stats[5];
    assert(statistics(1, stats) && stats[0] == 64 && stats[1] == 1 && stats[2] == 1 &&
           stats[3] == 1 && !stats[4]);
    assert(group_control(1, 4, 1));
    idle_at(SDL_GetTicks() + 6000);
    assert(!stream && control(loop, 0, 0));
    assert(group_control(1, 4, 0) && running);
    SDL_Event removed = { .adevice = { .type = SDL_EVENT_AUDIO_DEVICE_REMOVED, .which = output_device } };
    removed.adevice.recording = true;
    assert(!audio_event(&removed) && running);
    removed.adevice.recording = false;
    assert(play(id, 2, 1, 0.125, 0, 0, 0, 0, SOUND_REJECT));
    assert(!audio_event(&removed) && !running && !stream);
    assert(control(loop, 0, 0) && sound_count(&mixer, SOUND_GROUPS) == 1);
    idle_at(SDL_GetTicks() + 1);
    assert(running && stream && control(loop, 0, 0));
    assert(SDL_LockAudioStream(stream));
    output_failed = true;
    SDL_UnlockAudioStream(stream);
    Uint64 now = SDL_GetTicks();
    idle_at(now);
    idle_at(now + 999);
    assert(!stream);
    idle_at(now + 1000);
    assert(stream && running && control(loop, 0, 0));
    assert(unload_clip(id) && !stream && !control(loop, 0, 0));
    shutdown_engine();
    puts("PASS owned PCM, resampling, invalid data, group pause, lost output and loop recovery");
}

int main(int argc, char **argv) {
    assert(argc == 2 || (argc == 3 && !strcmp(argv[2], "--bench")));
    offline();
    limits();
    assert(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));
    assert(SDL_Init(0));
    pcm_and_recovery();
    for (int i = 0; i < 3; i++) {
        bindings = 0;
        init(NULL);
        assert(bindings == 7 && !stream);
        assert(!load_clip("missing.wav") && !stream);
        uint64_t clip = load_clip(argv[1]);
        assert(clip && stream);
        uint64_t loop = play(clip, 0, 1, 1.2, 0, 1, 20, 0, SOUND_REJECT);
        uint64_t click = play(clip, 1, 1, 1, 0, 0, 0, 0, SOUND_REJECT);
        assert(loop && click);
        idle_at(SDL_GetTicks() + 6000);
        assert(stream && running);
        active(false);
        assert(!stream && !running);
        assert(control(loop, 0, 0) && !control(click, 0, 0));
        assert(!play(clip, 1, 1, 1, 0, 0, 0, 0, SOUND_REJECT));
        active(true);
        assert(control(loop, 1, 10));
        for (int wait = 0; wait < 100 && control(loop, 0, 0); wait++) SDL_Delay(10);
        assert(!control(loop, 0, 0));
        SDL_Delay(300);
        idle();
        assert(!running && stream);
        idle_at(SDL_GetTicks() + 6000);
        assert(!stream);
        assert(!control(loop, 0, 0));
        assert(play(clip, 1, 1, 1, 0, 1, 0, 0, SOUND_REJECT));
        uint64_t other = load_clip(argv[1]);
        assert(other && unload_clip(other) && stream);
        assert(unload_clip(clip) && !unload_clip(clip));
        assert(!stream && !running && !SDL_WasInit(SDL_INIT_AUDIO));
        assert(!play(clip, 0, 1, 1, 0, 0, 0, 0, SOUND_REJECT));
        shutdown_engine();
        shutdown_engine();
        assert(!stream && !SDL_WasInit(SDL_INIT_AUDIO));
    }
    if (argc == 3) {
        mix_cost(1);
        mix_cost(32);
        mix_cost(128);
        cue_latency(32);
        cue_latency(128);
    }
    SDL_Quit();
    puts("PASS SDL callback, WAV conversion, foreground, idle close, reopen, stale handles and repeated shutdown");
    return 0;
}
