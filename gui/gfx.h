/*
 * Havenby Lantern - a small software renderer for the graphical UI.
 *
 * Plain C, no OS calls beyond reading files, so the same code draws on QNX
 * (into a Screen window buffer) and on a development host (into a picture
 * file for review). Pixels are 32-bit 0x00RRGGBB, which is what QNX Screen
 * calls SCREEN_FORMAT_RGBX8888 on a little-endian machine.
 *
 * Shapes are anti-aliased by computing a signed distance per pixel. Text
 * comes from glyph atlases made ahead of time by tools/make_assets.py.
 */
#ifndef LANTERN_GFX_H
#define LANTERN_GFX_H

#include <stdint.h>

typedef struct {
    int       w, h;
    int       stride; /* in pixels */
    uint32_t *px;
} gfx_fb_t;

typedef struct gfx_font gfx_font_t;

typedef struct {
    int      w, h, ch; /* ch: 4 = premultiplied RGBA, 3 = RGB for adding */
    uint8_t *px;
} gfx_image_t;

#define GFX_RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

gfx_font_t  *gfx_font_load(const char *path);
gfx_image_t *gfx_image_load(const char *path);

int   gfx_font_ascent(const gfx_font_t *f);
float gfx_text_width(const gfx_font_t *f, const char *utf8, float tracking);
/* Draws at a baseline; returns the x where the text ended. */
float gfx_text(gfx_fb_t *fb, const gfx_font_t *f, float x, float y,
               const char *utf8, uint32_t rgb, float alpha, float tracking);

void gfx_rrect(gfx_fb_t *fb, float x, float y, float w, float h, float r,
               uint32_t rgb, float alpha);
void gfx_rrect_stroke(gfx_fb_t *fb, float x, float y, float w, float h,
                      float r, float t, uint32_t rgb, float alpha);
/* Light added around (and under) a rounded rectangle. */
void gfx_rrect_glow(gfx_fb_t *fb, float x, float y, float w, float h, float r,
                    float spread, uint32_t rgb, float strength);
void gfx_line(gfx_fb_t *fb, float x0, float y0, float x1, float y1, float t,
              uint32_t rgb, float alpha);
void gfx_disc(gfx_fb_t *fb, float cx, float cy, float r, uint32_t rgb,
              float alpha);
void gfx_ring(gfx_fb_t *fb, float cx, float cy, float r, float t, uint32_t rgb,
              float alpha);
/* A disc shaded from a centre colour to an edge colour. */
void gfx_orb(gfx_fb_t *fb, float cx, float cy, float r, uint32_t centre,
             uint32_t edge, float alpha);
/* Soft light added to what is there. */
void gfx_light(gfx_fb_t *fb, float cx, float cy, float radius, uint32_t rgb,
               float strength);

void gfx_blit(gfx_fb_t *fb, const gfx_image_t *img, int x, int y, float alpha);
void gfx_blit_add(gfx_fb_t *fb, const gfx_image_t *img, int x, int y, float k);

#endif
