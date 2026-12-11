/*
 * Havenby Lantern - autopilot: the UI plays a written demo by itself.
 *
 * For filming. A plain text script moves a pretend pointer the way a hand
 * would, clicks, presses keys, works the yarn, and can run a shell command
 * at a given moment (to break a server on cue). Everything else - the
 * servers, the alerts, the sound - is the real system responding.
 */
#ifndef LANTERN_AUTOPILOT_H
#define LANTERN_AUTOPILOT_H

#include "app.h"

/* Loads a script. 0, or -1 with a message on stderr. */
int autopilot_load(const char *path);

/* 1 while the script still has steps to play. */
int autopilot_active(void);

/*
 * Fills *in for the frame at time now. shell() is called for "shell"
 * steps and mark() for "mark" steps (both may be NULL).
 */
void autopilot_step(double now, app_input_t *in, void (*shell)(const char *cmd),
                    void (*mark)(double t, const char *label));

#endif
