/*
 * Havenby Lantern - what the graphical UI needs from the rest of the system.
 *
 * Two implementations exist: backend_qnx.c talks to lantern_scored with QNX
 * messages, exactly like the text UI does; backend_demo.c scores in-process
 * with the same rules so the UI can be drawn and reviewed on a host.
 *
 * No call here waits for long. When the scoring server is away the call
 * returns BE_AWAY and the UI simply asks again with the same id on a later
 * frame. The id makes the repeat harmless.
 */
#ifndef LANTERN_BACKEND_H
#define LANTERN_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#include "lantern_proto.h"

enum { BE_OK = 1, BE_AWAY = 0, BE_REFUSED = -1 };

int      be_open(void);
/* Demo aid: date new entries this many days from today. */
void     be_set_day_offset(int days);
uint64_t be_new_id(void);
int      be_alive(void); /* 1 when the scoring server answers */
int      be_mood(uint64_t id, int mood, lmsg_reply_t *out);
int      be_scale(uint64_t id, int scale, const uint8_t *items, int n,
                  lmsg_reply_t *out);
int      be_history(lmsg_history_reply_t *out);
/* Write the take-along summary; the path used is copied to where[]. */
int      be_export(const lmsg_history_reply_t *h, char *where, size_t n);

#endif
