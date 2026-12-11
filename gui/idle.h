/*
 * Havenby Lantern - the screen at rest: while nobody is using it, the
 * page and the lantern give way to a slow, full-screen drift of light.
 *
 * There are four moods of light, and the screen blends between them
 * according to how the past days have gone - worked out from the totals
 * the lantern already keeps (daily moods, the last PHQ-9 and GAD-7 totals),
 * never from single answers:
 *
 *   Ember  - a warm nebula heart, sparks rising.     (lower days)
 *   Water  - light on a running stream.                (more worry)
 *   Voyage - a slow flight through nebulae.           (in between, easier)
 *   Dream  - clouds, an eclipse, a valley of light.    (easiest days)
 *
 * It answers rather than mirrors: harder days never get dark, restless or
 * cold light - they get the warmest, slowest and steadiest. Nothing
 * flashes; every change takes seconds. The blend also drifts slowly by
 * itself, so the screen is never quite the same twice.
 *
 * It is ambience, not treatment, and makes no claim to calm anyone.
 */
#ifndef LANTERN_IDLE_H
#define LANTERN_IDLE_H

#include "gfx.h"
#include "lantern_proto.h"

typedef struct {
    float low;   /* 0..1: how low the recent days have been (mood, PHQ-9) */
    float worry; /* 0..1: how much worry (GAD-7)                          */
} idle_mood_t;

/* Builds the noise texture and the working buffers. 0, or -1 on failure. */
int idle_init(void);

/* 1 once the detailed pictures are made (a few seconds after idle_init). */
int idle_ready(void);

/* Works out the mood of the resting light from the history the UI already
 * has. support_now is 1 when this session has just shown the support page. */
idle_mood_t idle_mood(const lmsg_history_reply_t *h, int have_history, int support_now);

/* Draws the resting light over the frame. amount fades it in and out
 * (0..1; at 1 it covers the frame completely). t in seconds. */
void idle_draw(gfx_fb_t *fb, float amount, const idle_mood_t *m, double t);

#endif
