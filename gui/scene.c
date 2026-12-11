/*
 * Havenby Lantern - the room: night, a table, and the lantern on it.
 *
 * Everything that does not change is worked out once at start: the dark
 * background (kept at 16 bits per channel so the gradients stay smooth) and
 * the shape of the lantern's glow on the wall and the table. Each frame
 * then only scales the glow by the current brightness and adds it, with a
 * fixed dither pattern so the dark tones do not show bands.
 */
#include "scene.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LANTERN_X   250.0f /* centre of the lantern on screen         */
#define SPRITE_X    40     /* where the 420x620 lantern drawing sits  */
#define SPRITE_Y    96
#define FLAME_Y     468.0f
#define TABLE_Y     600.0f /* the lantern's foot rests here           */

static uint16_t *bg16;   /* 3 per pixel, 8.8 fixed point */
static uint16_t *glow16; /* 3 per pixel, 8.8 fixed point, at brightness 1 */
static uint8_t  *dither;
static gfx_image_t *img_body, *img_light, *img_flame;

static uint32_t rng_state = 0x1234ABCDu;
static float frand(void) /* 0..1 */
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return (float)(rng_state & 0xFFFFFF) / 16777216.0f;
}

static float smooth(float a, float b, float v)
{
    float t = (v - a) / (b - a);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

static uint16_t fix88(float v)
{
    if (v < 0.0f) v = 0.0f;
    if (v > 255.0f) v = 255.0f;
    return (uint16_t)(v * 256.0f);
}

int scene_init(const char *assets)
{
    char path[512];
    size_t n = (size_t)SCENE_W * SCENE_H;

    snprintf(path, sizeof(path), "%s/lantern_body.lim", assets);
    img_body = gfx_image_load(path);
    snprintf(path, sizeof(path), "%s/lantern_light.lim", assets);
    img_light = gfx_image_load(path);
    snprintf(path, sizeof(path), "%s/lantern_flame.lim", assets);
    img_flame = gfx_image_load(path);
    bg16 = malloc(n * 3 * sizeof(uint16_t));
    glow16 = malloc(n * 3 * sizeof(uint16_t));
    dither = malloc(n);
    if (img_body == NULL || img_light == NULL || img_flame == NULL ||
        bg16 == NULL || glow16 == NULL || dither == NULL) {
        return -1;
    }

    for (int y = 0; y < SCENE_H; y++) {
        for (int x = 0; x < SCENE_W; x++) {
            size_t i = ((size_t)y * SCENE_W + (size_t)x) * 3;
            float fx = (float)x + 0.5f, fy = (float)y + 0.5f;

            /* night: a deep violet-black, a breath lighter at the top */
            float t = smooth(0.0f, 1.0f, fy / (float)SCENE_H);
            float r = 22.0f + (12.0f - 22.0f) * t;
            float g = 18.0f + (10.0f - 18.0f) * t;
            float b = 33.0f + (18.0f - 33.0f) * t;
            /* a hint of night sky from the far corner */
            float hx = fx - 1160.0f, hy = fy + 60.0f;
            float h = 1.0f / (1.0f + (hx * hx + hy * hy) / (400.0f * 400.0f));
            h = h * h * 0.085f;
            r += 107.0f * h;
            g += 79.0f * h;
            b += 216.0f * h;
            /* the edges fall away */
            float vx = (fx - 640.0f) / 820.0f, vy = (fy - 384.0f) / 540.0f;
            float v = 1.0f - 0.24f * (vx * vx + vy * vy);
            float grain = (frand() - 0.5f) * 1.3f;

            /* the lantern's light on the wall behind it */
            float dx = fx - LANTERN_X, dy = fy - FLAME_Y;
            float d2 = dx * dx + dy * dy;
            float near = expf(-d2 / (105.0f * 105.0f));
            float mid = powf(1.0f + d2 / (175.0f * 175.0f), -1.6f);
            float far = powf(1.0f + d2 / (540.0f * 540.0f), -2.0f);
            float wr = 70.0f * near + 60.0f * mid + 22.0f * far;
            float wg = 44.0f * near + 34.0f * mid + 11.0f * far;
            float wb = 19.0f * near + 13.0f * mid + 7.0f * far;

            /* the table: a pool of light around the foot, seen at a slant */
            float below = smooth(TABLE_Y - 1.5f, TABLE_Y + 1.5f, fy);
            float dz = (fy - TABLE_Y) * 3.3f;
            float p2 = dx * dx + dz * dz;
            float pool = powf(1.0f + p2 / (180.0f * 180.0f), -1.5f);
            /* and a soft streak where the polished top mirrors the flame */
            float mx = dx / 62.0f, my = (fy - TABLE_Y) / 58.0f;
            float mirror = fy > TABLE_Y ? expf(-mx * mx - my) : 0.0f;
            float tr = 150.0f * pool + 46.0f * mirror;
            float tg = 92.0f * pool + 28.0f * mirror;
            float tb = 42.0f * pool + 11.0f * mirror;
            /* where the foot stands, the table is in shadow */
            float sx = dx / 92.0f, sy = (fy - (TABLE_Y + 2.0f)) / 4.5f;
            float contact = 1.0f - 0.7f * expf(-(sx * sx * sx * sx) - sy * sy);

            float gr = wr * (1.0f - below) + (tr + wr * 0.16f) * below * contact;
            float gg = wg * (1.0f - below) + (tg + wg * 0.16f) * below * contact;
            float gb = wb * (1.0f - below) + (tb + wb * 0.16f) * below * contact;
            /* the table top itself is a shade warmer than the wall */
            r += 2.5f * below;
            g += 1.6f * below;
            b += 0.8f * below;

            bg16[i] = fix88(r * v + grain);
            bg16[i + 1] = fix88(g * v + grain);
            bg16[i + 2] = fix88(b * v + grain);
            glow16[i] = fix88(gr);
            glow16[i + 1] = fix88(gg);
            glow16[i + 2] = fix88(gb);
            dither[(size_t)y * SCENE_W + (size_t)x] = (uint8_t)(frand() * 255.0f);
        }
    }
    return 0;
}

/* A few slow specks of light near the lamp, the way dust shows in lamplight. */
static void motes(gfx_fb_t *fb, float k, double t)
{
    for (int i = 0; i < 14; i++) {
        float a = (float)i * 2.399963f; /* golden angle spreads them out */
        float rad = 120.0f + 26.0f * (float)(i % 7);
        float sp = 0.035f + 0.006f * (float)(i % 5);
        float x = LANTERN_X + cosf(a + (float)t * sp) * rad +
                  14.0f * sinf((float)t * 0.21f + a * 3.0f);
        float y = FLAME_Y - 90.0f + sinf(a * 1.7f + (float)t * sp * 1.3f) * rad * 0.62f -
                  18.0f * sinf((float)t * 0.13f + a);
        if (y > TABLE_Y - 12.0f) {
            continue;
        }
        float tw = 0.5f + 0.5f * sinf((float)t * (0.5f + 0.07f * (float)i) + a * 5.0f);
        float s = (0.10f + 0.26f * tw) * k;
        gfx_light(fb, x, y, 3.0f + 2.2f * tw, GFX_RGB(255, 206, 140), s);
        gfx_light(fb, x, y, 11.0f, GFX_RGB(255, 170, 90), s * 0.22f);
    }
}

void scene_draw(gfx_fb_t *fb, float k, double t)
{
    if (k < 0.0f) k = 0.0f;
    if (k > 1.6f) k = 1.6f;
    unsigned k256 = (unsigned)(k * 256.0f);

    for (int y = 0; y < SCENE_H && y < fb->h; y++) {
        const uint16_t *b = bg16 + (size_t)y * SCENE_W * 3;
        const uint16_t *g = glow16 + (size_t)y * SCENE_W * 3;
        const uint8_t *dz = dither + (size_t)y * SCENE_W;
        uint32_t *row = fb->px + (size_t)y * (size_t)fb->stride;
        for (int x = 0; x < SCENE_W && x < fb->w; x++, b += 3, g += 3) {
            unsigned n = dz[x];
            unsigned r = (b[0] + ((g[0] * k256) >> 8) + n) >> 8;
            unsigned gg = (b[1] + ((g[1] * k256) >> 8) + n) >> 8;
            unsigned bb = (b[2] + ((g[2] * k256) >> 8) + n) >> 8;
            if (r > 255) r = 255;
            if (gg > 255) gg = 255;
            if (bb > 255) bb = 255;
            row[x] = (r << 16) | (gg << 8) | bb;
        }
    }

    motes(fb, k, t);

    /* the flame leans and stretches a little; it never sits perfectly still */
    float alive = 1.0f + 0.05f * sinf((float)t * 9.1f) * sinf((float)t * 2.3f);
    gfx_blit(fb, img_body, SPRITE_X, SPRITE_Y, 1.0f);
    gfx_blit_add(fb, img_light, SPRITE_X, SPRITE_Y, k);
    gfx_blit_add(fb, img_flame, SPRITE_X, SPRITE_Y,
                 (0.70f + 0.30f * (k > 1.0f ? 1.0f : k)) * alive);
}
