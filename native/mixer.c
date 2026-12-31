#include "mixer.h"
#include <stddef.h>

void sound_init(SoundMixer *m) {
    *m = (SoundMixer){ .capacity = SOUND_VOICES };
    for (unsigned i = 0; i < SOUND_GROUPS; i++) {
        m->volume[i] = 1;
        m->limit[i] = SOUND_MAX_VOICES;
    }
}

SoundVoice *sound_voice(SoundMixer *m, uint64_t id) {
    if (id) for (unsigned i = 0; i < m->capacity; i++)
        if (m->voices[i].id == id) return &m->voices[i];
    return NULL;
}

// SOUND_GROUPS selects the whole mixer. Paused voices still occupy slots.
unsigned sound_count(const SoundMixer *m, unsigned group) {
    unsigned count = 0;
    for (unsigned i = 0; i < m->capacity; ++i) {
        const SoundVoice *v = &m->voices[i];
        if (v->id && (group == SOUND_GROUPS || group == v->group)) ++count;
    }
    return count;
}

bool sound_limit(SoundMixer *m, unsigned group, unsigned limit) {
    if (group > SOUND_GROUPS || !limit || limit > SOUND_MAX_VOICES || sound_count(m, group) > limit)
        return false;
    if (group < SOUND_GROUPS) {
        m->limit[group] = limit;
        return true;
    }
    // Handles are serial numbers. Compact on shrink without changing a
    // survivor's handle, cursor or envelope. No allocation in the mixer.
    if (limit < m->capacity) {
        unsigned next = 0;
        for (unsigned i = 0; i < m->capacity; ++i)
            if (m->voices[i].id) m->voices[next++] = m->voices[i];
        while (next < m->capacity) m->voices[next++] = (SoundVoice){0};
    }
    m->capacity = limit;
    return true;
}

void sound_stop_group(SoundMixer *m, unsigned group) {
    for (unsigned i = 0; i < m->capacity; ++i)
        if (m->voices[i].group == group) m->voices[i].id = 0;
}

bool sound_advancing(const SoundMixer *m) {
    for (unsigned i = 0; i < m->capacity; ++i)
        if (m->voices[i].id && !m->paused[m->voices[i].group]) return true;
    return false;
}

static SoundVoice *select_voice(SoundMixer *m, unsigned group, unsigned priority, enum SoundPolicy policy) {
    bool local = m->limit[group] <= m->capacity && sound_count(m, group) >= m->limit[group];
    SoundVoice *best = NULL;
    for (unsigned i = 0; i < m->capacity; ++i) {
        SoundVoice *v = &m->voices[i];
        if (!v->id && !local) return v;
        if (!v->id || policy == SOUND_REJECT || v->loop || m->paused[v->group] ||
            v->priority > priority || (local && v->group != group)) continue;
        // A group limit can only be relieved by replacing a member of that group.
        if (!best || (policy == SOUND_LOWEST && v->priority != best->priority
                      ? v->priority < best->priority : v->id < best->id)) best = v;
    }
    return best;
}

uint64_t sound_start(SoundMixer *m, const SoundClip *clip, unsigned group,
                     float volume, double pitch, float pan, bool loop, unsigned fade_ms,
                     unsigned priority, enum SoundPolicy policy) {
    if (!clip || !clip->samples || !clip->frames || group >= SOUND_GROUPS ||
        !(pitch >= 0.125 && pitch <= 8 && volume >= 0 && volume <= 1 &&
          pan >= -1 && pan <= 1) || fade_ms > 60000 || priority > 255 ||
        (unsigned)policy > SOUND_LOWEST) return 0;
    SoundVoice *v = m->paused[group] ? NULL : select_voice(m, group, priority, policy);
    if (!v) {
        ++m->rejected[group];
        return 0;
    }
    if (v->id) ++m->replaced[v->group];
    unsigned n = fade_ms * (SOUND_RATE / 1000);
    *v = (SoundVoice){ .id = ++m->serial, .clip = clip, .group = group, .volume = volume,
                       .pan = pan, .pitch = pitch, .loop = loop, .remaining = n, .priority = priority,
                       .envelope = n ? 0 : 1, .step = n ? 1.0 / n : 0 };
    return v->id;
}

void sound_fade(SoundVoice *v, unsigned ms) {
    if (!ms) {
        v->id = 0;
        return;
    }
    v->remaining = ms * (SOUND_RATE / 1000);
    v->step = -v->envelope / v->remaining;
    v->fading_out = true;
}

void sound_release(SoundMixer *m, const SoundClip *clip) {
    for (unsigned i = 0; i < m->capacity; i++)
        if (m->voices[i].id && m->voices[i].clip == clip) m->voices[i].id = 0;
}

static float sample(float x, float y, float fraction) {
    return x + (y - x) * fraction;
}

// All buffers are interleaved stereo. Interpolate through a loop boundary
// and hold the final sample of one-shots. Muting does not stop time.
bool sound_mix(SoundMixer *m, float *stereo, unsigned frames) {
    bool active = false;
    for (unsigned i = 0; i < frames * 2; i++) stereo[i] = 0;
    for (unsigned i = 0; i < m->capacity; i++) {
        SoundVoice *v = &m->voices[i];
        if (!v->id || m->paused[v->group]) continue;
        active = true;
        const float *data = v->clip->samples;
        unsigned length = v->clip->frames;
        float gain = m->muted[v->group] ? 0 : m->volume[v->group] * v->volume;
        float left = gain * (v->pan > 0 ? 1 - v->pan : 1);
        float right = gain * (v->pan < 0 ? 1 + v->pan : 1);
        for (unsigned f = 0; f < frames && v->id; f++) {
            unsigned a = (unsigned)v->position;
            unsigned b = a + 1 < length ? a + 1 : (v->loop ? 0 : a);
            float fraction = (float)(v->position - a);
            stereo[f*2] += sample(data[2*a], data[2*b], fraction) * left * v->envelope;
            stereo[f*2+1] += sample(data[2*a+1], data[2*b+1], fraction) * right * v->envelope;
            if (v->remaining) {
                v->envelope += v->step;
                if (!--v->remaining) {
                    if (v->fading_out) v->id = 0;
                    else v->envelope = 1;
                }
            }
            v->position += v->pitch;
            if (v->position >= length) {
                if (v->loop) while (v->position >= length) v->position -= length;
                else v->id = 0;
            }
        }
    }
    for (unsigned i = 0; i < frames * 2; i++) {
        float x = stereo[i];
        stereo[i] = x > 1 ? 1 : x < -1 ? -1 : (x == x ? x : 0);
    }
    return active;
}
