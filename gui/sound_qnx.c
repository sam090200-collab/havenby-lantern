/*
 * Havenby Lantern - sound output on QNX, through QNX Sound (io-snd).
 *
 * QNX Sound for SDP 8.0 is an add-on (and marked experimental), so this file
 * does not link against it. It looks for libasound at run time; if the
 * library or the sound card is missing, the UI simply runs silent.
 *
 * One thread opens the device, asks the synthesizer for 10 ms of sound at a
 * time and hands it to the PCM device. The write blocks until the device wants more, which is
 * what paces the thread. It runs above the UI's priority so that drawing a
 * frame never makes the sound stutter.
 */
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "sound.h"

/* The few libasound calls used, as their header declares them. */
typedef struct snd_pcm snd_pcm_t;
#define PCM_STREAM_PLAYBACK       0 /* SND_PCM_STREAM_PLAYBACK       */
#define PCM_FORMAT_S16_LE         2 /* SND_PCM_FORMAT_S16_LE         */
#define PCM_ACCESS_RW_INTERLEAVED 3 /* SND_PCM_ACCESS_RW_INTERLEAVED */

static int  (*pcm_open)(snd_pcm_t **, const char *, int, int);
static int  (*pcm_set_params)(snd_pcm_t *, int, int, unsigned, unsigned, int, unsigned);
static long (*pcm_writei)(snd_pcm_t *, const void *, unsigned long);
static int  (*pcm_recover)(snd_pcm_t *, int, int);
static int  (*pcm_close)(snd_pcm_t *);

#define AUDIO_PRIO 21
#define BLOCK      480 /* frames: 10 ms */

static pthread_t thread;
static volatile int running, ready, finished;

/* Keep the synthesizer's clock moving while there is no device, so notes
 * asked for in the meantime fade as they would have, instead of piling up. */
static void idle(int ms)
{
    int16_t scratch[BLOCK * 2];
    for (int t = 0; t < ms && running; t += 10) {
        synth_render(scratch, BLOCK);
        usleep(10000);
    }
}

/*
 * Everything that touches the device happens here, never on the caller's
 * thread: QNX Sound is an experimental add-on, and if io-snd stops answering
 * an open or a write can block. Then only this thread waits; the UI goes on,
 * silent. If the device fails, it is closed and opened again.
 */
static void *audio_thread(void *arg)
{
    int16_t buf[BLOCK * 2];
    int said = 0;
    (void)arg;
    while (running) {
        snd_pcm_t *pcm = NULL;
        int rc = pcm_open(&pcm, "default", PCM_STREAM_PLAYBACK, 0);
        if (rc >= 0) {
            /* stereo, 48 kHz, 16 bit; about 60 ms from asking for a note to hearing it */
            rc = pcm_set_params(pcm, PCM_FORMAT_S16_LE, PCM_ACCESS_RW_INTERLEAVED, 2,
                                SOUND_RATE, 1, 60000);
            if (rc < 0) {
                pcm_close(pcm);
            }
        }
        if (rc < 0) {
            if (!said) {
                fprintf(stderr, "lantern: no sound yet (playback device error %d; "
                                "is io-snd running?); still trying\n", rc);
                said = 1;
            }
            idle(2000);
            continue;
        }
        fprintf(stderr, "lantern: sound on (QNX Sound, 48 kHz stereo)\n");
        said = 0;
        ready = 1;
        int failures = 0;
        while (running) {
            synth_render(buf, BLOCK);
            long n = pcm_writei(pcm, buf, BLOCK);
            if (n >= 0) {
                failures = 0;
            } else if (pcm_recover(pcm, (int)n, 1) < 0 && ++failures > 5) {
                fprintf(stderr, "lantern: the sound device failed; opening it again\n");
                break;
            }
        }
        ready = 0;
        pcm_close(pcm); /* closed properly, also when stopping */
        if (running) {
            idle(500);
        }
    }
    finished = 1;
    return NULL;
}

int sound_start(void)
{
    void *lib = dlopen("libasound.so.5", RTLD_NOW);
    if (lib == NULL) {
        lib = dlopen("libasound.so", RTLD_NOW);
    }
    if (lib == NULL) {
        fprintf(stderr, "lantern: no sound (libasound not found)\n");
        return 0;
    }
    pcm_open = (int (*)(snd_pcm_t **, const char *, int, int))dlsym(lib, "snd_pcm_open");
    pcm_set_params = (int (*)(snd_pcm_t *, int, int, unsigned, unsigned, int, unsigned))
        dlsym(lib, "snd_pcm_set_params");
    pcm_writei = (long (*)(snd_pcm_t *, const void *, unsigned long))dlsym(lib, "snd_pcm_writei");
    pcm_recover = (int (*)(snd_pcm_t *, int, int))dlsym(lib, "snd_pcm_recover");
    pcm_close = (int (*)(snd_pcm_t *))dlsym(lib, "snd_pcm_close");
    if (pcm_open == NULL || pcm_set_params == NULL || pcm_writei == NULL ||
        pcm_recover == NULL || pcm_close == NULL) {
        fprintf(stderr, "lantern: no sound (libasound lacks a needed call)\n");
        return 0;
    }

    pthread_attr_t attr;
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = AUDIO_PRIO;
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_RR);
    pthread_attr_setschedparam(&attr, &sp);
    running = 1;
    finished = 0;
    if (pthread_create(&thread, &attr, audio_thread, NULL) != 0 &&
        pthread_create(&thread, NULL, audio_thread, NULL) != 0) {
        running = 0;
        fprintf(stderr, "lantern: no sound (could not start the audio thread)\n");
        return 0;
    }
    pthread_attr_destroy(&attr);
    pthread_detach(thread);
    return 1;
}

/* Close the device properly if the audio thread can; never wait long for it. */
void sound_stop(void)
{
    if (running) {
        running = 0;
        for (int i = 0; i < 40 && !finished; i++) {
            usleep(10000);
        }
    }
}

/* 1 once a device is open and playing (the UI offers music only then). */
int sound_on(void) { return ready; }
