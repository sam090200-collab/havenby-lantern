/*
 * Havenby Lantern - software renderer. See gfx.h.
 */
#include "gfx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* ------------------------------------------------------------- files --- */

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint8_t *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    uint8_t *buf = NULL;
    long n = 0;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 &&
        fseek(f, 0, SEEK_SET) == 0) {
        buf = malloc((size_t)n);
        if (buf != NULL && fread(buf, 1, (size_t)n, f) != (size_t)n) {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    *len = (size_t)n;
    return buf;
}

/* The tail of both file kinds: raw length, packed length, zlib data. */
static uint8_t *unpack(const uint8_t *p, size_t avail, size_t want)
{
    if (avail < 8) {
        return NULL;
    }
    uint32_t raw = rd32(p), z = rd32(p + 4);
    if (raw != want || (size_t)z > avail - 8) {
        return NULL;
    }
    uint8_t *out = malloc(raw ? raw : 1);
    uLongf got = raw;
    if (out == NULL || uncompress(out, &got, p + 8, z) != Z_OK || got != raw) {
        free(out);
        return NULL;
    }
    return out;
}

/* ------------------------------------------------------------- fonts --- */

/*
 * Every character is stored four times, drawn a quarter pixel further right
 * each time. Choosing the variant nearest to where the pen really is keeps
 * the spacing between small letters even.
 */
#define SUBPOS 4

typedef struct {
    uint32_t cp;
    uint16_t x, y, w, h;
    int16_t  bx, by, adv; /* adv in 1/64 pixel */
} glyph_t;

typedef struct {
    uint64_t pair;
    int16_t  k; /* 1/64 pixel */
} kern_t;

struct gfx_font {
    int      px, ascent, descent, line;
    int      nglyph, nkern, aw, ah;
    glyph_t *glyph;
    kern_t  *kern;
    uint8_t *atlas;
    int16_t  ascii[128];
};

static uint8_t cov_lut[256]; /* slightly fuller coverage for light-on-dark */

static void init_lut(void)
{
    if (cov_lut[255] != 0) {
        return;
    }
    for (int i = 0; i < 256; i++) {
        cov_lut[i] = (uint8_t)(255.0 * pow(i / 255.0, 0.82) + 0.5);
    }
}

gfx_font_t *gfx_font_load(const char *path)
{
    size_t len;
    uint8_t *d = read_all(path, &len);
    if (d == NULL) {
        return NULL;
    }
    gfx_font_t *f = NULL;
    if (len < 20 || memcmp(d, "LFN1", 4) != 0) {
        goto out;
    }
    f = calloc(1, sizeof(*f));
    if (f == NULL) {
        goto out;
    }
    f->px = (int16_t)rd16(d + 4);
    f->ascent = (int16_t)rd16(d + 6);
    f->descent = (int16_t)rd16(d + 8);
    f->line = (int16_t)rd16(d + 10);
    f->nglyph = rd16(d + 12);
    f->nkern = rd16(d + 14);
    f->aw = rd16(d + 16);
    f->ah = rd16(d + 18);
    size_t need = 20 + (size_t)f->nglyph * 18 + (size_t)f->nkern * 10;
    if (len < need || f->nglyph % SUBPOS != 0) {
        goto bad;
    }
    f->glyph = calloc((size_t)f->nglyph + 1, sizeof(glyph_t));
    f->kern = calloc((size_t)f->nkern + 1, sizeof(kern_t));
    if (f->glyph == NULL || f->kern == NULL) {
        goto bad;
    }
    memset(f->ascii, -1, sizeof(f->ascii));
    const uint8_t *p = d + 20;
    for (int i = 0; i < f->nglyph; i++, p += 18) {
        glyph_t *g = &f->glyph[i];
        g->cp = rd32(p);
        g->x = rd16(p + 4);
        g->y = rd16(p + 6);
        g->w = rd16(p + 8);
        g->h = rd16(p + 10);
        g->bx = (int16_t)rd16(p + 12);
        g->by = (int16_t)rd16(p + 14);
        g->adv = (int16_t)rd16(p + 16);
        if (g->cp < 128 && f->ascii[g->cp] < 0) {
            f->ascii[g->cp] = (int16_t)i; /* first of its four variants */
        }
    }
    for (int i = 0; i < f->nkern; i++, p += 10) {
        f->kern[i].pair = ((uint64_t)rd32(p) << 32) | rd32(p + 4);
        f->kern[i].k = (int16_t)rd16(p + 8);
    }
    f->atlas = unpack(p, len - need, (size_t)f->aw * (size_t)f->ah);
    if (f->atlas == NULL) {
        goto bad;
    }
    init_lut();
    for (size_t i = 0; i < (size_t)f->aw * (size_t)f->ah; i++) {
        f->atlas[i] = cov_lut[f->atlas[i]];
    }
    goto out;
bad:
    free(f->glyph);
    free(f->kern);
    free(f);
    f = NULL;
out:
    free(d);
    return f;
}

int gfx_font_ascent(const gfx_font_t *f) { return f->ascent; }

static const glyph_t *find_glyph(const gfx_font_t *f, uint32_t cp)
{
    if (cp < 128) {
        return f->ascii[cp] >= 0 ? &f->glyph[f->ascii[cp]] : NULL;
    }
    for (int i = 0; i < f->nglyph; i += SUBPOS) {
        if (f->glyph[i].cp == cp) {
            return &f->glyph[i];
        }
    }
    return NULL;
}

static int find_kern(const gfx_font_t *f, uint32_t a, uint32_t b)
{
    uint64_t key = ((uint64_t)a << 32) | b;
    int lo = 0, hi = f->nkern - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (f->kern[mid].pair == key) {
            return f->kern[mid].k;
        }
        if (f->kern[mid].pair < key) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return 0;
}

/* Minimal UTF-8 decoder; bad bytes come out as '?'. */
static uint32_t next_cp(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p++;
    int more = 0;
    if (c >= 0xF0) {
        c &= 0x07;
        more = 3;
    } else if (c >= 0xE0) {
        c &= 0x0F;
        more = 2;
    } else if (c >= 0xC0) {
        c &= 0x1F;
        more = 1;
    } else if (c >= 0x80) {
        c = '?';
    }
    while (more-- > 0) {
        if ((*p & 0xC0) != 0x80) {
            c = '?';
            break;
        }
        c = (c << 6) | (*p++ & 0x3F);
    }
    *s = (const char *)p;
    return c;
}

static inline uint32_t mix(uint32_t d, uint32_t s, unsigned a) /* a 0..256 */
{
    uint32_t ia = 256 - a;
    uint32_t rb = ((s & 0xFF00FF) * a + (d & 0xFF00FF) * ia) >> 8;
    uint32_t g = ((s & 0x00FF00) * a + (d & 0x00FF00) * ia) >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}

static inline uint32_t add_sat(uint32_t d, unsigned r, unsigned g, unsigned b)
{
    unsigned dr = ((d >> 16) & 0xFF) + r, dg = ((d >> 8) & 0xFF) + g,
             db = (d & 0xFF) + b;
    if (dr > 255) dr = 255;
    if (dg > 255) dg = 255;
    if (db > 255) db = 255;
    return (dr << 16) | (dg << 8) | db;
}

float gfx_text_width(const gfx_font_t *f, const char *s, float tracking)
{
    int pen = 0, n = 0;
    uint32_t prev = 0;
    while (*s != '\0') {
        uint32_t cp = next_cp(&s);
        const glyph_t *g = find_glyph(f, cp);
        if (g == NULL) {
            continue;
        }
        if (prev != 0) {
            pen += find_kern(f, prev, cp);
        }
        pen += g->adv;
        prev = cp;
        n++;
    }
    return (float)pen / 64.0f + tracking * (float)(n > 0 ? n - 1 : 0);
}

float gfx_text(gfx_fb_t *fb, const gfx_font_t *f, float x, float y,
               const char *s, uint32_t rgb, float alpha, float tracking)
{
    if (alpha <= 0.003f) {
        return x + gfx_text_width(f, s, tracking);
    }
    if (alpha > 1.0f) {
        alpha = 1.0f;
    }
    unsigned a256 = (unsigned)(alpha * 256.0f + 0.5f);
    int pen = (int)lrintf(x * 64.0f);
    int track = (int)lrintf(tracking * 64.0f);
    int base = (int)lrintf(y);
    uint32_t prev = 0;
    while (*s != '\0') {
        uint32_t cp = next_cp(&s);
        const glyph_t *g = find_glyph(f, cp);
        if (g == NULL) {
            continue;
        }
        if (prev != 0) {
            pen += find_kern(f, prev, cp) + track;
        }
        int whole = pen >> 6, sub = ((pen & 63) + 8) >> 4;
        if (sub == SUBPOS) {
            sub = 0;
            whole++;
        }
        g += sub;
        int gx = whole + g->bx, gy = base + g->by;
        for (int j = 0; j < g->h; j++) {
            int py = gy + j;
            if (py < 0 || py >= fb->h) {
                continue;
            }
            const uint8_t *src = f->atlas + (size_t)(g->y + j) * (size_t)f->aw + g->x;
            uint32_t *dst = fb->px + (size_t)py * (size_t)fb->stride;
            for (int i = 0; i < g->w; i++) {
                int pxx = gx + i;
                if (src[i] == 0 || pxx < 0 || pxx >= fb->w) {
                    continue;
                }
                dst[pxx] = mix(dst[pxx], rgb, (src[i] * a256 + 128) >> 8);
            }
        }
        pen += g->adv; /* the same for all four variants */
        prev = cp;
    }
    return (float)pen / 64.0f;
}

/* ------------------------------------------------------------ shapes --- */

static inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

/* Signed distance from a point to a rounded rectangle (negative inside). */
static inline float sd_rrect(float px, float py, float cx, float cy, float hw,
                             float hh, float r)
{
    float qx = fabsf(px - cx) - (hw - r), qy = fabsf(py - cy) - (hh - r);
    float ox = qx > 0.0f ? qx : 0.0f, oy = qy > 0.0f ? qy : 0.0f;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0.0f ? in : 0.0f) - r;
}

typedef struct { int x0, y0, x1, y1; } box_t;

static box_t clip_box(const gfx_fb_t *fb, float x0, float y0, float x1, float y1)
{
    box_t b;
    b.x0 = (int)floorf(x0);
    b.y0 = (int)floorf(y0);
    b.x1 = (int)ceilf(x1);
    b.y1 = (int)ceilf(y1);
    if (b.x0 < 0) b.x0 = 0;
    if (b.y0 < 0) b.y0 = 0;
    if (b.x1 > fb->w) b.x1 = fb->w;
    if (b.y1 > fb->h) b.y1 = fb->h;
    return b;
}

void gfx_rrect(gfx_fb_t *fb, float x, float y, float w, float h, float r,
               uint32_t rgb, float alpha)
{
    if (alpha <= 0.003f || w <= 0.0f || h <= 0.0f) {
        return;
    }
    float hw = w * 0.5f, hh = h * 0.5f, cx = x + hw, cy = y + hh;
    if (r > hw) r = hw;
    if (r > hh) r = hh;
    box_t b = clip_box(fb, x - 1, y - 1, x + w + 1, y + h + 1);
    float a256 = clamp01(alpha) * 256.0f;
    for (int py = b.y0; py < b.y1; py++) {
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int px = b.x0; px < b.x1; px++) {
            float d = sd_rrect((float)px + 0.5f, (float)py + 0.5f, cx, cy, hw, hh, r);
            float c = clamp01(0.5f - d);
            if (c > 0.0f) {
                row[px] = mix(row[px], rgb, (unsigned)(c * a256));
            }
        }
    }
}

void gfx_rrect_stroke(gfx_fb_t *fb, float x, float y, float w, float h,
                      float r, float t, uint32_t rgb, float alpha)
{
    if (alpha <= 0.003f || w <= 0.0f || h <= 0.0f) {
        return;
    }
    float hw = w * 0.5f, hh = h * 0.5f, cx = x + hw, cy = y + hh;
    if (r > hw) r = hw;
    if (r > hh) r = hh;
    box_t b = clip_box(fb, x - 1, y - 1, x + w + 1, y + h + 1);
    float a256 = clamp01(alpha) * 256.0f, ht = t * 0.5f;
    for (int py = b.y0; py < b.y1; py++) {
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int px = b.x0; px < b.x1; px++) {
            float d = sd_rrect((float)px + 0.5f, (float)py + 0.5f, cx, cy, hw, hh, r);
            float c = clamp01(0.5f - (fabsf(d + ht) - ht));
            if (c > 0.0f) {
                row[px] = mix(row[px], rgb, (unsigned)(c * a256));
            }
        }
    }
}

void gfx_rrect_glow(gfx_fb_t *fb, float x, float y, float w, float h, float r,
                    float spread, uint32_t rgb, float strength)
{
    if (strength <= 0.003f) {
        return;
    }
    float hw = w * 0.5f, hh = h * 0.5f, cx = x + hw, cy = y + hh;
    float reach = spread * 3.0f;
    box_t b = clip_box(fb, x - reach, y - reach, x + w + reach, y + h + reach);
    float sr = (float)((rgb >> 16) & 0xFF) * strength,
          sg = (float)((rgb >> 8) & 0xFF) * strength,
          sb = (float)(rgb & 0xFF) * strength;
    for (int py = b.y0; py < b.y1; py++) {
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int px = b.x0; px < b.x1; px++) {
            float d = sd_rrect((float)px + 0.5f, (float)py + 0.5f, cx, cy, hw, hh, r);
            float k = d <= 0.0f ? 1.0f : expf(-(d * d) / (spread * spread));
            if (k > 0.004f) {
                row[px] = add_sat(row[px], (unsigned)(sr * k), (unsigned)(sg * k),
                                  (unsigned)(sb * k));
            }
        }
    }
}

void gfx_line(gfx_fb_t *fb, float x0, float y0, float x1, float y1, float t,
              uint32_t rgb, float alpha)
{
    if (alpha <= 0.003f) {
        return;
    }
    float ht = t * 0.5f;
    float minx = x0 < x1 ? x0 : x1, maxx = x0 < x1 ? x1 : x0;
    float miny = y0 < y1 ? y0 : y1, maxy = y0 < y1 ? y1 : y0;
    box_t b = clip_box(fb, minx - ht - 1, miny - ht - 1, maxx + ht + 1, maxy + ht + 1);
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    float a256 = clamp01(alpha) * 256.0f;
    for (int py = b.y0; py < b.y1; py++) {
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int px = b.x0; px < b.x1; px++) {
            float qx = (float)px + 0.5f - x0, qy = (float)py + 0.5f - y0;
            float u = len2 > 0.0f ? clamp01((qx * dx + qy * dy) / len2) : 0.0f;
            float ex = qx - u * dx, ey = qy - u * dy;
            float c = clamp01(ht + 0.5f - sqrtf(ex * ex + ey * ey));
            if (c > 0.0f) {
                row[px] = mix(row[px], rgb, (unsigned)(c * a256));
            }
        }
    }
}

void gfx_disc(gfx_fb_t *fb, float cx, float cy, float r, uint32_t rgb, float alpha)
{
    gfx_orb(fb, cx, cy, r, rgb, rgb, alpha);
}

void gfx_ring(gfx_fb_t *fb, float cx, float cy, float r, float t, uint32_t rgb,
              float alpha)
{
    if (alpha <= 0.003f) {
        return;
    }
    box_t b = clip_box(fb, cx - r - t - 1, cy - r - t - 1, cx + r + t + 1, cy + r + t + 1);
    float a256 = clamp01(alpha) * 256.0f, ht = t * 0.5f;
    for (int py = b.y0; py < b.y1; py++) {
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int px = b.x0; px < b.x1; px++) {
            float ex = (float)px + 0.5f - cx, ey = (float)py + 0.5f - cy;
            float c = clamp01(ht + 0.5f - fabsf(sqrtf(ex * ex + ey * ey) - r));
            if (c > 0.0f) {
                row[px] = mix(row[px], rgb, (unsigned)(c * a256));
            }
        }
    }
}

void gfx_orb(gfx_fb_t *fb, float cx, float cy, float r, uint32_t centre,
             uint32_t edge, float alpha)
{
    if (alpha <= 0.003f || r <= 0.0f) {
        return;
    }
    box_t b = clip_box(fb, cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1);
    float a256 = clamp01(alpha) * 256.0f;
    for (int py = b.y0; py < b.y1; py++) {
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int px = b.x0; px < b.x1; px++) {
            float ex = (float)px + 0.5f - cx, ey = (float)py + 0.5f - cy;
            float d = sqrtf(ex * ex + ey * ey);
            float c = clamp01(r + 0.5f - d);
            if (c > 0.0f) {
                float u = clamp01(d / r);
                uint32_t col = centre == edge
                                   ? centre
                                   : mix(centre, edge, (unsigned)(u * u * 256.0f));
                row[px] = mix(row[px], col, (unsigned)(c * a256));
            }
        }
    }
}

void gfx_light(gfx_fb_t *fb, float cx, float cy, float radius, uint32_t rgb,
               float strength)
{
    if (strength <= 0.003f || radius <= 0.0f) {
        return;
    }
    box_t b = clip_box(fb, cx - radius, cy - radius, cx + radius, cy + radius);
    float sr = (float)((rgb >> 16) & 0xFF) * strength,
          sg = (float)((rgb >> 8) & 0xFF) * strength,
          sb = (float)(rgb & 0xFF) * strength;
    float inv = 1.0f / (radius * radius);
    for (int py = b.y0; py < b.y1; py++) {
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int px = b.x0; px < b.x1; px++) {
            float ex = (float)px + 0.5f - cx, ey = (float)py + 0.5f - cy;
            float u = 1.0f - (ex * ex + ey * ey) * inv;
            if (u > 0.0f) {
                float k = u * u * u; /* smooth, reaches zero at the radius */
                row[px] = add_sat(row[px], (unsigned)(sr * k), (unsigned)(sg * k),
                                  (unsigned)(sb * k));
            }
        }
    }
}

/* ------------------------------------------------------------ images --- */

gfx_image_t *gfx_image_load(const char *path)
{
    size_t len;
    uint8_t *d = read_all(path, &len);
    if (d == NULL) {
        return NULL;
    }
    gfx_image_t *im = NULL;
    if (len >= 12 && memcmp(d, "LIM1", 4) == 0) {
        im = calloc(1, sizeof(*im));
        if (im != NULL) {
            im->w = rd16(d + 4);
            im->h = rd16(d + 6);
            im->ch = rd16(d + 8);
            im->px = (im->ch == 3 || im->ch == 4)
                         ? unpack(d + 12, len - 12,
                                  (size_t)im->w * (size_t)im->h * (size_t)im->ch)
                         : NULL;
            if (im->px == NULL) {
                free(im);
                im = NULL;
            }
        }
    }
    free(d);
    return im;
}

void gfx_blit(gfx_fb_t *fb, const gfx_image_t *img, int x, int y, float alpha)
{
    if (img == NULL || img->ch != 4 || alpha <= 0.003f) {
        return;
    }
    unsigned a256 = (unsigned)(clamp01(alpha) * 256.0f);
    for (int j = 0; j < img->h; j++) {
        int py = y + j;
        if (py < 0 || py >= fb->h) {
            continue;
        }
        const uint8_t *s = img->px + (size_t)j * (size_t)img->w * 4;
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int i = 0; i < img->w; i++, s += 4) {
            int px = x + i;
            if (s[3] == 0 || px < 0 || px >= fb->w) {
                continue;
            }
            /* premultiplied source over destination */
            unsigned sa = (s[3] * a256) >> 8, inv = 256 - sa - (sa >> 7);
            uint32_t d = row[px];
            unsigned r = ((s[0] * a256) >> 8) + ((((d >> 16) & 0xFF) * inv) >> 8);
            unsigned g = ((s[1] * a256) >> 8) + ((((d >> 8) & 0xFF) * inv) >> 8);
            unsigned b = ((s[2] * a256) >> 8) + (((d & 0xFF) * inv) >> 8);
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            row[px] = (r << 16) | (g << 8) | b;
        }
    }
}

void gfx_blit_add(gfx_fb_t *fb, const gfx_image_t *img, int x, int y, float k)
{
    if (img == NULL || img->ch != 3 || k <= 0.003f) {
        return;
    }
    unsigned k256 = (unsigned)(k * 256.0f);
    for (int j = 0; j < img->h; j++) {
        int py = y + j;
        if (py < 0 || py >= fb->h) {
            continue;
        }
        const uint8_t *s = img->px + (size_t)j * (size_t)img->w * 3;
        uint32_t *row = fb->px + (size_t)py * (size_t)fb->stride;
        for (int i = 0; i < img->w; i++, s += 3) {
            int px = x + i;
            if ((s[0] | s[1] | s[2]) == 0 || px < 0 || px >= fb->w) {
                continue;
            }
            row[px] = add_sat(row[px], (s[0] * k256) >> 8, (s[1] * k256) >> 8,
                              (s[2] * k256) >> 8);
        }
    }
}
