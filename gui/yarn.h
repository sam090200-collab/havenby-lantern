/*
 * Havenby Lantern - the yarn board. See yarn.c.
 */
#ifndef LANTERN_YARN_H
#define LANTERN_YARN_H

#include "gfx.h"

#define YARN_SHAPES 7

const char *yarn_shape_name(int shape);

/* Put a fresh length of yarn on a board at (bx, by), bw x bh pixels. */
void yarn_start(int shape, float bx, float by, float bw, float bh);

/* Once per frame. down: the button or finger is held; pressed: it just went down. */
void yarn_update(double dt, int has_pointer, float px, float py, int down, int pressed);

/* Let the yarn find the line by itself (for anyone who would rather watch). */
void yarn_settle(void);

float yarn_closeness(void); /* 0..1, smoothed for display          */
int   yarn_done(void);      /* the shape has been made             */
float yarn_done_age(void);  /* seconds since then                  */
int   yarn_held(void);      /* a point is being dragged right now  */

void yarn_draw(gfx_fb_t *fb, float alpha, float dy, double t);

/* For the host preview script: where the points are, and where they belong. */
int  yarn_points(void);
void yarn_point(int i, float *x, float *y);
void yarn_home(int i, float *x, float *y);
/* A point on the faint line, u = 0 (fixed end) .. 1, and the line's length. */
void  yarn_guide_at(float u, float *x, float *y);
float yarn_guide_length(void);

#endif
