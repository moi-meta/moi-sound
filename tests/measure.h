// Include only in the native test binary. The device test timestamps the
// first block carrying the cue at SDL postmix, never the speaker output.
static int compare_ns(const void *x, const void *y) {
    Uint64 a = *(const Uint64 *)x, b = *(const Uint64 *)y;
    return (a > b) - (a < b);
}

static void timings(const char *test, unsigned voices, Uint64 *ns, unsigned count) {
    qsort(ns, count, sizeof(*ns), compare_ns);
    printf("BENCH %s voices=%u n=%u median_us=%.2f p95_us=%.2f\n", test, voices, count,
           (ns[count / 2 - 1] + ns[count / 2]) / 2000.0, ns[(count * 95 + 99) / 100 - 1] / 1000.0);
}

static void mix_cost(unsigned voices) {
    enum { RUNS = 1000, WARM = 100 };
    Uint64 ns[RUNS];
    float data[BLOCK * 2], out[BLOCK * 2];
    for (unsigned i = 0; i < BLOCK * 2; ++i) data[i] = (float)(i % 7) * 0.001f;
    SoundClip clip = {data, BLOCK};
    SoundMixer m;
    sound_init(&m);
    assert(sound_limit(&m, SOUND_GROUPS, voices));
    for (unsigned i = 0; i < voices; ++i)
        assert(sound_start(&m, &clip, 0, 0.5f, 0.75 + 0.125 * (i % 5), 0.1f, true, 0, 0, SOUND_REJECT));
    for (unsigned i = 0; i < RUNS + WARM; ++i) {
        Uint64 start = SDL_GetTicksNS();
        assert(sound_mix(&m, out, BLOCK));
        Uint64 elapsed = SDL_GetTicksNS() - start;
        if (i >= WARM) ns[i - WARM] = elapsed;
        assert(out[1] >= 0);
    }
    timings("mix-256", voices, ns, RUNS);
}

typedef struct {
    SDL_Semaphore *ready;
    Uint64 arrival;
} CueTime;

static void SDLCALL postmix(void *user, const SDL_AudioSpec *spec, float *buffer, int bytes) {
    (void)spec;
    CueTime *t = user;
    Uint64 arrival = SDL_GetTicksNS();
    for (int i = 0; i < bytes / (int)sizeof(float); ++i) {
        if (buffer[i] > 0.1f) {
            t->arrival = arrival;
            SDL_SignalSemaphore(t->ready);
            break;
        }
    }
}

static void cue_latency(unsigned voices) {
    enum { RUNS = 60, WARM = 5 };
    Uint64 ns[RUNS];
    init(NULL);
    assert(group_control(SOUND_GROUPS, 5, voices));
    float bed[BLOCK * 2] = {0};
    float impulse[] = {0.5f, 0.5f};
    uint64_t base = load_pcm((Uint8 *)bed, sizeof(bed), 2, SOUND_RATE, 2);
    uint64_t cue = load_pcm((Uint8 *)impulse, sizeof(impulse), 2, SOUND_RATE, 2);
    assert(base && cue);
    CueTime t = {SDL_CreateSemaphore(0), 0};
    assert(t.ready && SDL_SetAudioPostmixCallback(output_device, postmix, &t));
    for (unsigned i = 1; i < voices; ++i)
        assert(play(base, 0, 1, 1, 0, 1, 0, 0, SOUND_REJECT));
    for (unsigned i = 0; i < RUNS + WARM; ++i) {
        SDL_Delay(1 + i % 13);
        Uint64 start = SDL_GetTicksNS();
        assert(play(cue, 1, 1, 1, 0, 0, 0, 0, SOUND_REJECT));
        assert(SDL_WaitSemaphoreTimeout(t.ready, 2000) && t.arrival >= start);
        if (i >= WARM) ns[i - WARM] = t.arrival - start;
    }
    assert(SDL_SetAudioPostmixCallback(output_device, NULL, NULL));
    shutdown_engine();
    SDL_DestroySemaphore(t.ready);
    timings("dummy-postmix", voices, ns, RUNS);
}
