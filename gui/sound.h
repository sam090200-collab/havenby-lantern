/*
 * Havenby Lantern - sound.
 *
 * Every sound is made in code (gui/synth.c): there are no audio files. The
 * synthesizer is portable C. Only sound_start() and sound_stop() know about
 * the audio device; on QNX they are in sound_qnx.c, which talks to QNX Sound
 * (io-snd) and stays silent, without failing, where that is not running.
 */
#ifndef LANTERN_SOUND_H
#define LANTERN_SOUND_H

#include <stdint.h>

#define SOUND_RATE 48000

/* Device (per platform). sound_start() returns 1 if sounds will be heard. */
int  sound_start(void);
void sound_stop(void);
int  sound_on(void);

/* Cues (portable). Safe to call from the UI thread at any time. */
void sound_select(void);           /* something was chosen               */
void sound_touch(void);            /* a light touch: picking up the yarn */
void sound_light(int mood);        /* one of the five lights, 1..5       */
void sound_chime(void);            /* a shape made, a page of thanks     */
void sound_back(void);             /* the scoring server is back         */
void sound_alert(int high);        /* the caregiver station: look here   */
/* A piano note, MIDI number (60 = middle C), level 0..1, starting delay_s from now. */
void sound_key(int midi, float level, float delay_s);

/* The synthesizer itself: fill frames of interleaved stereo. */
void synth_render(int16_t *stereo, int frames);

#endif
