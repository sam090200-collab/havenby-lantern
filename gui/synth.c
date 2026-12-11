/*
 * Havenby Lantern - a small synthesizer for the UI's sounds and the piano.
 *
 * A note is a handful of sine partials, each fading at its own speed: a low
 * note keeps its fundamental for a long time while the bright upper partials
 * die away quickly, which is most of what makes a struck string or a bell
 * sound like one. Each partial is produced by the two-multiply recurrence
 * y[n] = 2 cos(w) y[n-1] - y[n-2], so no sin() is called while playing.
 *
 * Notes can be asked for from the UI thread while the audio thread is
 * rendering; a mutex guards the short list of sounding voices.
 */
#include "sound.h"

#include <math.h>
#include <pthread.h>
#include <string.h>

#define VOICES   40
#define PARTIALS 5

typedef struct {
    int   active;
    long  delay, age, length, attack; /* in frames */
    int   np;
    float y1[PARTIALS], y2[PARTIALS], k[PARTIALS]; /* oscillators */
    float amp[PARTIALS], fade[PARTIALS];           /* level and per-frame fade */
    float left, right;
} voice_t;

static voice_t V[VOICES];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

enum { K_PIANO, K_BELL, K_TICK, K_SOFT };

/* ratio, level, and how much faster than the fundamental each partial fades */
static const float SHAPE[4][PARTIALS][3] = {
    /* piano  */ { { 1.0f, 1.00f, 1.0f }, { 2.001f, 0.46f, 1.7f }, { 3.004f, 0.22f, 2.6f },
                   { 4.009f, 0.10f, 3.6f }, { 5.016f, 0.05f, 4.8f } },
    /* bell   */ { { 1.0f, 1.00f, 1.0f }, { 2.0f, 0.38f, 1.6f }, { 3.01f, 0.14f, 2.8f },
                   { 4.2f, 0.05f, 4.0f }, { 0, 0, 0 } },
    /* tick   */ { { 1.0f, 1.00f, 1.0f }, { 2.7f, 0.45f, 1.6f }, { 0, 0, 0 }, { 0, 0, 0 },
                   { 0, 0, 0 } },
    /* soft   */ { { 1.0f, 1.00f, 1.0f }, { 2.0f, 0.10f, 2.0f }, { 0, 0, 0 }, { 0, 0, 0 },
                   { 0, 0, 0 } },
};

static void note(int kind, float hz, float level, float delay_s)
{
    /* seconds for the fundamental to fall to about a third */
    float hold = kind == K_PIANO ? 1.9f * powf(261.6f / hz, 0.45f)
               : kind == K_BELL  ? 0.75f
               : kind == K_TICK  ? 0.020f
                                 : 0.55f;
    float attack = kind == K_SOFT ? 0.050f : (kind == K_TICK ? 0.0008f : 0.004f);

    pthread_mutex_lock(&lock);
    voice_t *v = &V[0];
    for (int i = 0; i < VOICES; i++) { /* a free voice, else the oldest */
        if (!V[i].active) {
            v = &V[i];
            break;
        }
        if (V[i].age > v->age) {
            v = &V[i];
        }
    }
    memset(v, 0, sizeof(*v));
    v->delay = (long)(delay_s * SOUND_RATE);
    v->attack = (long)(attack * SOUND_RATE) + 1;
    v->length = (long)(hold * 6.0f * SOUND_RATE);
    for (int p = 0; p < PARTIALS; p++) {
        float ratio = SHAPE[kind][p][0], f = hz * ratio;
        if (ratio == 0.0f || f > SOUND_RATE * 0.45f) {
            break;
        }
        float w = 2.0f * 3.14159265f * f / SOUND_RATE;
        v->k[p] = 2.0f * cosf(w);
        v->y1[p] = 0.0f;       /* sin(0)  */
        v->y2[p] = -sinf(w);   /* sin(-w) */
        v->amp[p] = level * SHAPE[kind][p][1];
        v->fade[p] = expf(-SHAPE[kind][p][2] / (hold * SOUND_RATE));
        v->np = p + 1;
    }
    /* low notes a little to the left, high notes to the right */
    float pan = 0.5f + 0.22f * (log2f(hz / 440.0f) / 2.0f);
    pan = pan < 0.15f ? 0.15f : (pan > 0.85f ? 0.85f : pan);
    v->left = cosf(pan * 1.5708f);
    v->right = sinf(pan * 1.5708f);
    v->active = 1;
    pthread_mutex_unlock(&lock);
}

void synth_render(int16_t *out, int frames)
{
    float mix[512][2];
    while (frames > 0) {
        int n = frames > 512 ? 512 : frames;
        memset(mix, 0, sizeof(float) * 2 * (size_t)n);
        pthread_mutex_lock(&lock);
        for (int i = 0; i < VOICES; i++) {
            voice_t *v = &V[i];
            if (!v->active) {
                continue;
            }
            for (int s = 0; s < n; s++) {
                if (v->delay > 0) {
                    v->delay--;
                    continue;
                }
                float x = 0.0f;
                for (int p = 0; p < v->np; p++) {
                    float y = v->k[p] * v->y1[p] - v->y2[p];
                    v->y2[p] = v->y1[p];
                    v->y1[p] = y;
                    x += y * v->amp[p];
                    v->amp[p] *= v->fade[p];
                }
                if (v->age < v->attack) {
                    x *= (float)v->age / (float)v->attack;
                }
                mix[s][0] += x * v->left;
                mix[s][1] += x * v->right;
                if (++v->age >= v->length) {
                    v->active = 0;
                    break;
                }
            }
        }
        pthread_mutex_unlock(&lock);
        for (int s = 0; s < n; s++) {
            for (int c = 0; c < 2; c++) {
                float x = mix[s][c] * 0.42f;
                x = x / (1.0f + fabsf(x)); /* many notes at once lean, never clip */
                *out++ = (int16_t)(x * 30000.0f);
            }
        }
        frames -= n;
    }
}

static float midi_hz(int midi) { return 440.0f * powf(2.0f, (float)(midi - 69) / 12.0f); }

void sound_key(int midi, float level, float delay_s)
{
    note(K_PIANO, midi_hz(midi), level, delay_s);
}

void sound_select(void) { note(K_BELL, midi_hz(79), 0.16f, 0.0f); }
void sound_touch(void) { note(K_TICK, 1250.0f, 0.30f, 0.0f); }

void sound_light(int mood)
{
    static const int STEP[5] = { 60, 62, 64, 67, 69 }; /* C D E G A */
    mood = mood < 1 ? 1 : (mood > 5 ? 5 : mood);
    note(K_BELL, midi_hz(STEP[mood - 1] + 12), 0.34f, 0.0f);
    note(K_SOFT, midi_hz(STEP[mood - 1]), 0.20f, 0.0f);
}

void sound_chime(void)
{
    note(K_BELL, midi_hz(72), 0.34f, 0.00f);
    note(K_BELL, midi_hz(76), 0.30f, 0.16f);
    note(K_BELL, midi_hz(79), 0.30f, 0.32f);
    note(K_SOFT, midi_hz(60), 0.18f, 0.00f);
}

void sound_back(void)
{
    note(K_SOFT, midi_hz(67), 0.22f, 0.00f);
    note(K_SOFT, midi_hz(72), 0.22f, 0.18f);
}

/* For the caregiver's end: meant to be noticed across a room, not to soothe. */
void sound_alert(int high)
{
    if (high) {
        for (int i = 0; i < 3; i++) {
            note(K_BELL, midi_hz(81), 0.70f, (float)i * 0.26f);
            note(K_BELL, midi_hz(76), 0.50f, (float)i * 0.26f);
        }
    } else {
        note(K_BELL, midi_hz(79), 0.60f, 0.00f);
        note(K_BELL, midi_hz(84), 0.60f, 0.28f);
    }
}
