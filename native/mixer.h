#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { SOUND_RATE = 48000, SOUND_VOICES = 32, SOUND_GROUPS = 16 };

typedef struct {
    const float *samples;
    unsigned frames;
} SoundClip;

typedef struct {
    uint64_t id;
    const SoundClip *clip;
    double position, pitch;
    float volume, pan;
    double envelope, step;
    unsigned group, remaining;
    bool loop, fading_out;
} SoundVoice;

typedef struct {
    SoundVoice voices[SOUND_VOICES];
    float volume[SOUND_GROUPS];
    bool muted[SOUND_GROUPS];
    uint64_t serial;
} SoundMixer;

void sound_init(SoundMixer *m);
SoundVoice *sound_voice(SoundMixer *m, uint64_t id);
uint64_t sound_start(SoundMixer *m, const SoundClip *clip, unsigned group,
                     float volume, double pitch, float pan, bool loop, unsigned fade_ms);
void sound_fade(SoundVoice *voice, unsigned ms);
void sound_release(SoundMixer *m, const SoundClip *clip);
bool sound_mix(SoundMixer *m, float *stereo, unsigned frames);
