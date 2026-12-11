/*
 * Havenby Lantern - the room and the lantern. See scene.c.
 */
#ifndef LANTERN_SCENE_H
#define LANTERN_SCENE_H

#include "gfx.h"

#define SCENE_W 1280
#define SCENE_H 768

/* Loads the lantern drawing from the asset folder. 0, or -1 on failure. */
int scene_init(const char *assets);

/* Fills the whole frame. k is the lantern's brightness (1 = fully lit). */
void scene_draw(gfx_fb_t *fb, float k, double t);

#endif
