/*
 * Havenby Lantern - the graphical UI, independent of the operating system.
 *
 * The caller owns the window and the clock: each frame it hands over a
 * frame buffer, what the person did since the last frame, and the time.
 */
#ifndef LANTERN_APP_H
#define LANTERN_APP_H

#include "gfx.h"

enum {
    APP_KEY_BACKSPACE = 8,
    APP_KEY_TAB = 9,
    APP_KEY_ENTER = 13,
    APP_KEY_ESC = 27,
    /* printable keys arrive as their ASCII code */
    APP_KEY_UP = 0x100,
    APP_KEY_DOWN,
    APP_KEY_LEFT,
    APP_KEY_RIGHT
};

typedef struct {
    int has_pointer;  /* mx, my are valid                                  */
    int show_pointer; /* draw our own pointer (no system cursor on screen) */
    int mx, my;       /* in frame-buffer pixels                            */
    int pressed;      /* the button or finger went down since last frame   */
    int down;         /* the button or finger is held down right now       */
    int key;          /* 0, an APP_KEY_ value, or an ASCII code            */
} app_input_t;

/* Loads fonts and drawings from the asset folder. 0, or -1 on failure. */
int app_init(const char *assets);

/* After this many seconds without a touch on the home page, the page fades
 * and the lantern rests with flowing light (idle.h). Default 45. */
void app_set_idle_after(double seconds);

/* Demo aid: the resting light shows each of its moods in turn. */
void app_set_idle_tour(int on);

/* Draws one complete frame. now is in seconds and must not go backwards. */
void app_frame(gfx_fb_t *fb, const app_input_t *in, double now);

#endif
