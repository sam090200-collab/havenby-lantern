/*
 * Havenby Lantern - sound on a development host: nothing is played. The
 * preview program pulls the synthesizer's output itself and writes it to a
 * WAV file, so the sounds can be checked without a QNX target.
 */
#include "sound.h"

int sound_start(void) { return 1; }
void sound_stop(void) {}
int sound_on(void) { return 1; }
