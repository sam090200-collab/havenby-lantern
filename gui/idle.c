/*
 * Havenby Lantern - the screen at rest. See idle.h.
 *
 * Every mood is drawn at full resolution, because its beauty is in fine
 * grain. Detailed pictures (nebulae, embers, clouds, light on water) are
 * made once, in a background thread, from seeded noise with many octaves;
 * each frame then only moves, turns and layers them, adds a few hundred
 * points of light, and blends. Only moods with a real share are drawn.
 *
 *   Ember  - a warm nebula heart turning slowly, sparks rising
 *   Water  - a running stream: light on it changing shape as it flows
 *   Voyage - a slow flight through nebulae, stars drifting past
 *   Dream  - glowing clouds, an eclipse and a valley of light lines
 *
 * Until the pictures are ready (the first seconds after start) a plain
 * night gradient with a breathing light is shown instead.
 */
#include "idle.h"

#include <math.h>
#include <pthread.h>
#ifdef IDLE_PREVIEW
#include <stdio.h>
#endif
#include <stdlib.h>
#include <string.h>

#define SW   1280
#define SH   768
#define NT   256                  /* noise texture size (tiles)   */
#define TEX  1024                 /* picture size (power of two)  */
#define NFLY 900                  /* stars flying past in Voyage  */
#define NSPARK 160                /* sparks, motes, stars         */

enum { EMBER, WATER, VOYAGE, DREAM, NMOOD };
enum { T_NEB0, T_NEB1, T_NEB2, T_EMB0, T_EMB1, T_CAU0, T_CAU1, T_RAYS, T_CLD0, T_CLD1, T_FLOW, T_DEEP, NTEX };

static float    *noise;           /* NT x NT, 0..1, tiles seamlessly */
static uint32_t *tex[NTEX];       /* TEX x TEX pictures              */
static uint32_t *bg[4];           /* SW x SH backgrounds: ember, water, voyage, dream */
static uint32_t *vbuf, *sbuf;     /* SW x SH: the blend, one mood    */
static float     fly[NFLY][4];    /* x, y, z, colour                 */
static float     spark[NSPARK][4];/* x, y, phase, size               */
static volatile int ready;        /* pictures made                   */
#define NCAU 24
static uint8_t  *cau[NCAU];       /* frames of the stream's light, one channel */
static volatile int ncau;         /* how many are made               */
static void *worker(void *arg);   /* draws half of each layer        */
static int whave;                 /* the helper thread is running    */

static uint32_t seed = 0x9E3779B9u;
static float rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (float)(seed & 0xFFFFFF) / 16777216.0f;
}

static float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static float smooth(float a, float b, float v)
{
    float t = clamp01((v - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}
static uint32_t rgbf(float r, float g, float b)
{
    r = r < 0.0f ? 0.0f : (r > 255.0f ? 255.0f : r);
    g = g < 0.0f ? 0.0f : (g > 255.0f ? 255.0f : g);
    b = b < 0.0f ? 0.0f : (b > 255.0f ? 255.0f : b);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* Bilinear lookup; u, v in texels, any value (the texture wraps). */
static float N(float u, float v)
{
    float fu = floorf(u), fv = floorf(v);
    int x0 = (int)fu & (NT - 1), y0 = (int)fv & (NT - 1);
    int x1 = (x0 + 1) & (NT - 1), y1 = (y0 + 1) & (NT - 1);
    float tx = u - fu, ty = v - fv;
    float a = noise[y0 * NT + x0], b = noise[y0 * NT + x1];
    float c = noise[y1 * NT + x0], d = noise[y1 * NT + x1];
    return (a + (b - a) * tx) * (1.0f - ty) + (c + (d - c) * tx) * ty;
}

/* many octaves, each turned and shifted so the repeats never line up */
static float fbm(float u, float v, int oct)
{
    float s = 0.0f, a = 0.5f, norm = 0.0f;
    for (int i = 0; i < oct; i++) {
        s += a * N(u, v);
        norm += a;
        float nu = u * 1.62f - v * 1.18f + 13.7f, nv = u * 1.18f + v * 1.62f + 7.3f;
        u = nu;
        v = nv;
        a *= 0.52f;
    }
    return s / norm;
}

static void put_add(uint32_t *img, int x, int y, float r, float g, float b)
{
    x &= TEX - 1;
    y &= TEX - 1;
    uint32_t p = img[(size_t)y * TEX + x];
    img[(size_t)y * TEX + x] = rgbf((float)((p >> 16) & 255) + r, (float)((p >> 8) & 255) + g, (float)(p & 255) + b);
}

/* small stars sprinkled into a picture, most where it is already lit */
static void sprinkle(uint32_t *img, int n, float warm)
{
    for (int i = 0; i < n; i++) {
        int x = (int)(rnd() * TEX), y = (int)(rnd() * TEX);
        uint32_t here = img[(size_t)y * TEX + x];
        int lum = (int)((here >> 16) & 255) + (int)((here >> 8) & 255) + (int)(here & 255);
        if (rnd() * 300.0f > (float)lum + 30.0f) continue;
        float b = rnd();
        b = b * b * b * b;
        float tint = rnd();
        float r = 150.0f + 105.0f * (tint > 0.7f - 0.4f * warm), g = 170.0f + 60.0f * (tint > 0.3f),
              bl = 200.0f + 55.0f * (tint < 0.7f - 0.5f * warm);
        float s = 0.25f + 0.75f * b;
        put_add(img, x, y, r * s, g * s, bl * s);
        if (b > 0.15f) {
            float q = s * 0.35f;
            put_add(img, x + 1, y, r * q, g * q, bl * q);
            put_add(img, x - 1, y, r * q, g * q, bl * q);
            put_add(img, x, y + 1, r * q, g * q, bl * q);
            put_add(img, x, y - 1, r * q, g * q, bl * q);
        }
        if (b > 0.55f) {
            for (int d = 2; d < 7; d++) {
                float q = s * 0.30f / (float)d;
                put_add(img, x + d, y, r * q, g * q, bl * q);
                put_add(img, x - d, y, r * q, g * q, bl * q);
                put_add(img, x, y + d, r * q, g * q, bl * q);
                put_add(img, x, y - d, r * q, g * q, bl * q);
            }
        }
    }
}

/* ----------------------------------------------------- the pictures --- */

/* a nebula: gas in two colours, darker dust lanes, a bright heart, fine
 * filaments; it fades out towards its edges so it can float over others */
static void make_cloud(uint32_t *img, const float P[3][3], float ox, float oy, float gain, float filk)
{
    for (int y = 0; y < TEX; y++) {
        for (int x = 0; x < TEX; x++) {
            float nx = (float)x / TEX - 0.5f, ny = (float)y / TEX - 0.5f;
            float u = (float)x * 0.020f + ox, v = (float)y * 0.020f + oy;
            float wx = fbm(u * 0.6f, v * 0.6f, 4), wy = fbm(u * 0.6f + 19.0f, v * 0.6f + 7.0f, 4);
            float rr = sqrtf(nx * nx + ny * ny) * (0.75f + 0.6f * wx);
            float env = smooth(0.50f, 0.12f, rr);
            float g = fbm(u + 3.4f * wx, v + 3.4f * wy, 7);
            float h = fbm(u * 1.7f + 50.0f + 2.2f * wy, v * 1.7f + 20.0f + 2.2f * wx, 6);
            float dust = smooth(0.52f, 0.70f, fbm(u * 1.25f + 7.0f + wx, v * 1.25f + 3.0f + wy, 6));
            float gas = smooth(0.38f, 0.80f, g);
            gas = gas * sqrtf(gas) * env * 1.9f;
            float gas2 = smooth(0.46f, 0.86f, h) * env * 1.5f;
            float fk = g * 9.0f;
            float fr = fk - floorf(fk);
            float fil = 1.0f - fabsf(2.0f * fr - 1.0f);
            fil = fil * fil;
            fil = fil * fil * fil;
            fil *= gas * filk;
            float heart = smooth(0.70f, 0.95f, g) * env * env * 1.6f;
            float shade = 1.0f - 0.75f * dust;
            float R = (P[0][0] * gas + P[1][0] * gas2 * 0.75f + P[2][0] * (heart + fil)) * shade;
            float G = (P[0][1] * gas + P[1][1] * gas2 * 0.75f + P[2][1] * (heart + fil)) * shade;
            float B = (P[0][2] * gas + P[1][2] * gas2 * 0.75f + P[2][2] * (heart + fil)) * shade;
            R = R / (1.0f + 0.45f * R);
            G = G / (1.0f + 0.45f * G);
            B = B / (1.0f + 0.45f * B);
            img[(size_t)y * TEX + x] = rgbf(R * 330.0f * gain, G * 330.0f * gain, B * 330.0f * gain);
        }
    }
}

/* light on a pool floor: the edges between slowly varying cells, on a
 * torus so the picture tiles seamlessly; a large and a fine pattern */
static float hash2(int x, int y, int k)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)k * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFF) / 16777216.0f;
}

static float cell_edge(float x, float y, int G, int k, float ph)
{
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float a = 9.0f, b = 9.0f;
    for (int j = -1; j <= 1; j++) {
        for (int i = -1; i <= 1; i++) {
            int cx = ix + i, cy = iy + j;
            int wx = ((cx % G) + G) % G, wy = ((cy % G) + G) % G;
            /* each point circles slowly; ph (0..1) is how far round */
            float an = 6.2831853f * (ph * (hash2(wx, wy, k + 3) < 0.5f ? 1.0f : -1.0f) + hash2(wx, wy, k + 2));
            float px = (float)cx + 0.5f + 0.26f * (hash2(wx, wy, k) - 0.5f) + 0.32f * cosf(an);
            float py = (float)cy + 0.5f + 0.26f * (hash2(wx, wy, k + 1) - 0.5f) + 0.32f * sinf(an);
            float dx = px - x, dy = py - y;
            float d = dx * dx + dy * dy;
            if (d < a) { b = a; a = d; } else if (d < b) { b = d; }
        }
    }
    return sqrtf(b) - sqrtf(a);
}

static void make_caustic(uint32_t *img, uint8_t *mono, int k, float ph)
{
    int G = k ? 26 : 15;
    for (int y = 0; y < TEX; y++) {
        for (int x = 0; x < TEX; x++) {
            float fx = (float)x / TEX, fy = (float)y / TEX;
            /* a gentle warp (periodic, so the tiling survives) */
            float wx = 0.020f * sinf(6.2831853f * (fy * 3.0f + fx)) + 0.012f * sinf(6.2831853f * fy * 7.0f);
            float wy = 0.020f * sinf(6.2831853f * (fx * 3.0f - fy)) + 0.012f * sinf(6.2831853f * fx * 5.0f);
            float e = cell_edge((fx + wx) * G, (fy + wy) * G, G, 11 + k * 7, ph);
            float c = 1.0f - smooth(0.0f, k ? 0.10f : 0.13f, e);
            c = c * c;
            c += 0.25f * (1.0f - smooth(0.0f, k ? 0.30f : 0.40f, e)); /* a soft glow round each line */
            float lift = k ? 0.65f : 1.0f;
            if (mono) { float m = c * 255.0f; mono[(size_t)y * TEX + x] = (uint8_t)(m > 255.0f ? 255.0f : m); continue; }
            img[(size_t)y * TEX + x] = rgbf(c * 150.0f * lift, c * 235.0f * lift, c * 235.0f * lift);
        }
    }
}

/* shafts of light from the surface, fanning down */
static void make_rays(uint32_t *img)
{
    for (int y = 0; y < TEX; y++) {
        for (int x = 0; x < TEX; x++) {
            float dx = ((float)x - TEX * 0.5f) / TEX, dy = ((float)y + TEX * 0.35f) / TEX;
            float a = atan2f(dx, dy);
            float r = N(a * 160.0f, 3.0f) * 0.6f + N(a * 420.0f, 9.0f) * 0.4f;
            r = smooth(0.50f, 0.90f, r);
            float fall = smooth(1.30f, 0.35f, dy) * smooth(0.55f, 0.20f, fabsf(dx));
            float v = r * fall;
            img[(size_t)y * TEX + x] = rgbf(v * 120.0f, v * 220.0f, v * 220.0f);
        }
    }
}

/* value noise that repeats every P cells across and Q cells down, so a
 * picture built from it tiles exactly; fx, fy are 0..1 across the picture */
static float vnoise(float x, float y, int P, int Q, int k)
{
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float tx = x - (float)ix, ty = y - (float)iy;
    tx = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
    ty = ty * ty * ty * (ty * (ty * 6.0f - 15.0f) + 10.0f);
    int x0 = ((ix % P) + P) % P, y0 = ((iy % Q) + Q) % Q;
    int x1 = (x0 + 1) % P, y1 = (y0 + 1) % Q;
    float a = hash2(x0, y0, k), b = hash2(x1, y0, k), c = hash2(x0, y1, k), d = hash2(x1, y1, k);
    return (a + (b - a) * tx) * (1.0f - ty) + (c + (d - c) * tx) * ty;
}

static float pfbm(float fx, float fy, int P, int Q, int oct, int k)
{
    float s = 0.0f, a = 0.5f, norm = 0.0f;
    for (int i = 0; i < oct; i++) {
        s += a * vnoise(fx * (float)P, fy * (float)Q, P, Q, k + 7 * i);
        norm += a;
        P *= 2;
        Q *= 2;
        a *= 0.5f;
    }
    return s / norm;
}

/* Billowing clouds lit from below. Red holds how solid the cloud is,
 * green how brightly it is lit; layer_cloud paints them in two colours. */
static void make_clouds(uint32_t *img, int P, int Q, int k)
{
    for (int y = 0; y < TEX; y++) {
        for (int x = 0; x < TEX; x++) {
            float fx = (float)x / TEX, fy = (float)y / TEX;
            float wx = pfbm(fx, fy, P, Q, 3, k + 100) - 0.5f, wy = pfbm(fx, fy, P, Q, 3, k + 200) - 0.5f;
            float ux = fx + 0.10f * wx, uy = fy + 0.10f * wy;
            float d = pfbm(ux, uy, P, Q, 6, k);
            float c = smooth(0.38f, 0.56f, d);
            if (c <= 0.004f) { img[(size_t)y * TEX + x] = 0; continue; }
            float d2 = pfbm(ux, uy + 0.010f, P, Q, 6, k);          /* a little below */
            float lit = clamp01(0.45f + (d - d2) * 16.0f);
            lit = clamp01(lit + 0.45f * (1.0f - c));                  /* thin edges glow */
            float al = c * (0.62f + 0.38f * smooth(0.55f, 0.72f, d));
            img[(size_t)y * TEX + x] = rgbf(al * 255.0f, lit * 255.0f, 0.0f);
        }
    }
}

/* glints on running water: thin bright threads stretched along the flow */
static void make_flow(uint32_t *img)
{
    for (int y = 0; y < TEX; y++) {
        for (int x = 0; x < TEX; x++) {
            float fx = (float)x / TEX, fy = (float)y / TEX;
            float w = pfbm(fx, fy, 2, 6, 3, 400) - 0.5f;
            float n = pfbm(fx, fy + 0.05f * w, 3, 36, 4, 300);
            float r = 1.0f - fabsf(2.0f * n - 1.0f);             /* ridges */
            float g = smooth(0.80f, 0.985f, r);
            float m = pfbm(fx, fy, 4, 8, 2, 500);                  /* in patches */
            g *= smooth(0.35f, 0.70f, m);
            img[(size_t)y * TEX + x] = rgbf(g * 150.0f, g * 245.0f, g * 235.0f);
        }
    }
}

/* the body of the stream: broad soft bands of deeper and paler water,
 * drawn out along the current */
static void make_deep(uint32_t *img)
{
    for (int y = 0; y < TEX; y++) {
        for (int x = 0; x < TEX; x++) {
            float fx = (float)x / TEX, fy = (float)y / TEX;
            float w = pfbm(fx, fy, 2, 4, 3, 850) - 0.5f;
            float n = pfbm(fx + 0.20f * w, fy + 0.06f * w, 2, 7, 5, 800);
            float band = smooth(0.30f, 0.78f, n);
            float fine = pfbm(fx, fy, 6, 40, 3, 870);          /* fine threads along the flow */
            float v = band * (0.75f + 0.5f * fine);
            img[(size_t)y * TEX + x] = rgbf(4.0f + 22.0f * v, 26.0f + 70.0f * v, 36.0f + 80.0f * v);
        }
    }
}

static void *make_all(void *arg)
{
    (void)arg;
    static const float neb[3][3][3] = {
        { { 0.95f, 0.32f, 0.62f }, { 0.20f, 0.72f, 0.85f }, { 1.00f, 0.86f, 0.78f } }, /* rose, teal   */
        { { 1.00f, 0.55f, 0.22f }, { 0.30f, 0.42f, 1.00f }, { 1.00f, 0.92f, 0.75f } }, /* amber, blue  */
        { { 0.62f, 0.38f, 1.00f }, { 0.30f, 0.90f, 0.80f }, { 0.92f, 0.88f, 1.00f } }, /* violet, aqua */
    };
    static const float emb[2][3][3] = {
        { { 1.00f, 0.30f, 0.10f }, { 0.85f, 0.10f, 0.12f }, { 1.00f, 0.80f, 0.45f } }, /* flame, crimson */
        { { 1.00f, 0.55f, 0.18f }, { 0.60f, 0.12f, 0.30f }, { 1.00f, 0.90f, 0.70f } }, /* amber, wine    */
    };
    for (int k = 0; k < 3; k++) {
        make_cloud(tex[T_NEB0 + k], neb[k], 37.0f * (float)k, 91.0f * (float)k, 1.0f, 0.25f);
        sprinkle(tex[T_NEB0 + k], 2600, 0.0f);
    }
    for (int k = 0; k < 2; k++) {
        make_cloud(tex[T_EMB0 + k], emb[k], 211.0f + 53.0f * (float)k, 17.0f + 29.0f * (float)k, 0.95f, 0.55f);
        sprinkle(tex[T_EMB0 + k], 500, 1.0f);
    }
    make_caustic(tex[T_CAU0], NULL, 0, 0.0f);
    make_caustic(tex[T_CAU1], NULL, 1, 0.0f);
    make_rays(tex[T_RAYS]);
    make_clouds(tex[T_CLD0], 3, 6, 600);
    make_clouds(tex[T_CLD1], 4, 5, 700);
    make_flow(tex[T_FLOW]);
    make_deep(tex[T_DEEP]);
    __sync_synchronize();
    ready = 1;
    /* more frames of the light on the stream bed, so its shapes keep changing;
     * each one is used as soon as it is made */
    for (int i = 0; i < NCAU; i++) {
        uint8_t *f = malloc((size_t)TEX * TEX);
        if (f == NULL) break;
        make_caustic(NULL, f, 0, (float)i / NCAU);
        cau[i] = f;
        __sync_synchronize();
        ncau = i + 1;
    }
#ifdef IDLE_PREVIEW
    fprintf(stderr, "stream frames: %d\n", ncau);
#endif
    return NULL;
}

static void respawn(float *f, int anywhere)
{
    f[0] = (rnd() - 0.5f) * 1.6f;
    f[1] = (rnd() - 0.5f) * 1.0f;
    f[2] = anywhere ? 0.05f + rnd() * 0.95f : 1.0f;
    f[3] = rnd();
}

int idle_init(void)
{
    enum { L = 32 }; /* lattice points per side; the texture repeats every L */
    float lat[L * L];
    noise = malloc(sizeof(float) * NT * NT);
    vbuf = malloc(sizeof(uint32_t) * SW * SH);
    sbuf = malloc(sizeof(uint32_t) * SW * SH);
    if (noise == NULL || vbuf == NULL || sbuf == NULL) {
        return -1;
    }
    for (int k = 0; k < NTEX; k++) {
        tex[k] = calloc((size_t)TEX * TEX, sizeof(uint32_t));
        if (tex[k] == NULL) return -1;
    }
    for (int k = 0; k < 4; k++) {
        bg[k] = malloc(sizeof(uint32_t) * SW * SH);
        if (bg[k] == NULL) return -1;
    }
    for (int i = 0; i < L * L; i++) {
        lat[i] = rnd();
    }
    for (int y = 0; y < NT; y++) {
        for (int x = 0; x < NT; x++) {
            float fx = (float)x * L / NT, fy = (float)y * L / NT;
            int x0 = (int)fx, y0 = (int)fy;
            float tx = fx - x0, ty = fy - y0;
            tx = tx * tx * (3.0f - 2.0f * tx);
            ty = ty * ty * (3.0f - 2.0f * ty);
            int x1 = (x0 + 1) % L, y1 = (y0 + 1) % L;
            float a = lat[y0 * L + x0], b = lat[y0 * L + x1];
            float c = lat[y1 * L + x0], d = lat[y1 * L + x1];
            noise[y * NT + x] = (a + (b - a) * tx) * (1.0f - ty) + (c + (d - c) * tx) * ty;
        }
    }
    /* backgrounds: deep, a breath lighter where the light gathers */
    for (int y = 0; y < SH; y++) {
        for (int x = 0; x < SW; x++) {
            float fx = ((float)x - SW * 0.5f) / (float)SH, fy = ((float)y - SH * 0.47f) / (float)SH;
            float g = 1.0f / (1.0f + 6.0f * (fx * fx + fy * fy));
            float up = 1.0f - (float)y / SH;
            size_t i = (size_t)y * SW + x;
            bg[0][i] = rgbf(10 + 22 * g, 4 + 6 * g, 4 + 4 * g);                 /* ember: dark wine */
            bg[1][i] = rgbf(2 + 6 * up, 14 + 34 * up * up, 24 + 40 * up * up);  /* water: teal deep */
            bg[2][i] = rgbf(4 + 6 * g, 5 + 7 * g, 12 + 16 * g);                 /* voyage: space    */
            {   /* dream: deep blue above, through lilac and rose, to a white glow at the horizon */
                float hy = SH * 0.56f, yy = (float)y;
                if (yy < hy) {
                    float t = yy / hy, r, gg, bb;
                    if (t < 0.45f) { float k = t / 0.45f; r = 60 + 120 * k; gg = 70 + 50 * k; bb = 180 + 45 * k; }
                    else if (t < 0.80f) { float k = (t - 0.45f) / 0.35f; r = 180 + 70 * k; gg = 120 + 60 * k; bb = 225 + 10 * k; }
                    else { float k = (t - 0.80f) / 0.20f; r = 250 + 5 * k; gg = 180 + 60 * k; bb = 235 + 15 * k; }
                    bg[3][i] = rgbf(r, gg, bb);
                } else {
                    bg[3][i] = rgbf(46, 22, 96);
                }
            }
        }
    }
    for (int i = 0; i < NFLY; i++) {
        respawn(fly[i], 1);
    }
    for (int i = 0; i < NSPARK; i++) {
        spark[i][0] = rnd() * SW;
        spark[i][1] = rnd() * SH;
        spark[i][2] = rnd() * 6.2831853f;
        spark[i][3] = 0.4f + rnd() * rnd() * 1.6f;
    }
    /* the detailed pictures take a moment: make them without holding up the UI */
    pthread_t th;
    if (pthread_create(&th, NULL, worker, NULL) == 0) {
        pthread_detach(th);
        whave = 1;
    }
    if (pthread_create(&th, NULL, make_all, NULL) == 0) {
        pthread_detach(th);
    } else {
        make_all(NULL);
    }
    return 0;
}

int idle_ready(void)
{
    return ready;
}

idle_mood_t idle_mood(const lmsg_history_reply_t *h, int have_history, int support_now)
{
    idle_mood_t m = { 0.3f, 0.3f };
    if (!have_history || h == NULL) {
        return m;
    }
    float low_mood = 0.0f, low_phq = 0.0f, worry = 0.0f;
    int n = h->n_mood < 3 ? h->n_mood : 3; /* the last three days */
    if (n > 0) {
        float s = 0.0f, w = 0.0f;
        for (int i = 0; i < n; i++) {
            int md = h->mood[h->n_mood - 1 - i];
            float wi = 1.0f / (float)(i + 1); /* yesterday counts most */
            s += wi * clamp01((4.0f - (float)md) / 3.0f); /* 4 or 5: not low */
            w += wi;
        }
        low_mood = s / w;
    }
    if (h->n_phq9 > 0) {
        low_phq = clamp01(((float)h->phq9[h->n_phq9 - 1] - 4.0f) / 15.0f);
    }
    if (h->n_gad7 > 0) {
        worry = clamp01(((float)h->gad7[h->n_gad7 - 1] - 4.0f) / 11.0f);
    }
    m.low = clamp01(0.65f * low_mood + 0.55f * low_phq);
    m.worry = worry;
    if (support_now || h->pending_alerts > 0) { /* the steadiest, warmest light */
        m.low = m.low > 0.85f ? m.low : 0.85f;
        m.worry = m.worry > 0.4f ? m.worry : 0.4f;
    }
    return m;
}

/* the share of each mood in the blend; drifts slowly by itself */
static void weights(const idle_mood_t *m, float tt, float w[NMOOD])
{
    float low = clamp01(m->low), worry = clamp01(m->worry);
    float hard = low > worry ? low : worry;
    w[EMBER]  = smooth(0.25f, 0.75f, low);
    w[WATER]  = smooth(0.25f, 0.75f, worry);
    w[DREAM]  = smooth(0.32f, 0.02f, hard);
    /* the voyage holds the middle, and steps aside on the easiest days */
    w[VOYAGE] = (0.30f + 0.70f * smooth(0.60f, 0.10f, hard)) * (1.0f - 0.80f * w[DREAM]);
    /* a slow journey: each mood swells and recedes on its own long cycle,
     * so the screen moves between neighbouring moods over minutes */
    static const float period[NMOOD] = { 97.0f, 131.0f, 149.0f, 113.0f };
    float sum = 0.0f;
    for (int k = 0; k < NMOOD; k++) {
        w[k] *= 1.0f + 0.40f * sinf(tt * 6.2831853f / period[k] + (float)k * 1.7f);
        w[k] = w[k] * w[k] * w[k]; /* sharpen, so one mood leads at a time */
        sum += w[k];
    }
    for (int k = 0; k < NMOOD; k++) {
        w[k] = sum > 0.0f ? w[k] / sum : 0.25f;
        if (w[k] < 0.03f) w[k] = 0.0f;
    }
#ifdef IDLE_PREVIEW /* review one mood alone: IDLE_ONLY=0..3 */
    const char *only = getenv("IDLE_ONLY");
    if (only != NULL) {
        for (int k = 0; k < NMOOD; k++) w[k] = (k == atoi(only)) ? 1.0f : 0.0f;
    }
#endif
}

/* ------------------------------------------------- drawing helpers --- */

/* Adds picture img into dst as light. Screen point p shows picture point
 * (u0, v0) + R(-ang) (p - (cx, cy)) / mag. tile: the picture repeats;
 * otherwise it is drawn once, centred on (cx, cy). tr, tg, tb: strength
 * per colour, 0..256. Only rows ry0..ry1 are drawn, fading in and out over
 * the first and last `soft` rows. */
typedef struct {
    uint32_t *dst;
    const uint32_t *img;
    float ca, sa, cx, cy, u0, v0;
    int tr, tg, tb, tile, x0, x1, y0, y1, ry0, ry1, soft;
    const int32_t *uoff, *voff; /* wobble: per screen row and column, 16.16 */
    int cloud, sr, sg, sb, lr, lg, lb; /* cloud: paint over in two colours */
    const uint8_t *m0, *m1; int mk;    /* one-channel pictures, blended by mk/256 */
} job_t;

static int32_t zrow[SH], zcol[SW];       /* no wobble */
static const int32_t *g_uoff, *g_voff;   /* wobble for the next layer */
static int g_cloud, g_cs[6];             /* the next layer is a cloud, in these colours */
static const uint8_t *g_m0, *g_m1; static int g_mk; /* the next layer blends two one-channel pictures */

static void layer_rows(const job_t *j, int ya, int yb)
{
    int32_t du = (int32_t)(j->ca * 65536.0f), dv = (int32_t)(-j->sa * 65536.0f);
    const uint32_t *img = j->img;
    for (int y = ya; y < yb; y++) {
        int tr = j->tr, tg = j->tg, tb = j->tb;
        if (j->soft > 0) {
            int edge = y - j->ry0 < j->ry1 - 1 - y ? y - j->ry0 : j->ry1 - 1 - y;
            if (edge < j->soft) {
                float f = (float)(edge + 1) / (float)j->soft;
                f = f * f * (3.0f - 2.0f * f);
                tr = (int)(tr * f); tg = (int)(tg * f); tb = (int)(tb * f);
            }
        }
        float ry = (float)y - j->cy, rx = (float)j->x0 - j->cx;
        int32_t u = (int32_t)((j->u0 + rx * j->ca + ry * j->sa) * 65536.0f) + j->uoff[y];
        int32_t v0 = (int32_t)((j->v0 - rx * j->sa + ry * j->ca) * 65536.0f);
        uint32_t *row = j->dst + (size_t)y * SW;
        const int32_t *vo = j->voff;
        if (j->m0) { /* two one-channel pictures, tiled, mixed, then coloured */
            const uint8_t *A = j->m0, *B = j->m1;
            int mk = j->mk;
            for (int x = j->x0; x < j->x1; x++, u += du, v0 += dv) {
                int32_t v = v0 + vo[x];
                int iu = (u >> 16) & (TEX - 1), iv = (v >> 16) & (TEX - 1);
                int iu1 = (iu + 1) & (TEX - 1), iv1 = (iv + 1) & (TEX - 1);
                size_t i00 = (size_t)iv * TEX + iu, i10 = (size_t)iv * TEX + iu1, i01 = (size_t)iv1 * TEX + iu, i11 = (size_t)iv1 * TEX + iu1;
                int a = A[i00] + (((B[i00] - A[i00]) * mk) >> 8), b = A[i10] + (((B[i10] - A[i10]) * mk) >> 8);
                int c = A[i01] + (((B[i01] - A[i01]) * mk) >> 8), d = A[i11] + (((B[i11] - A[i11]) * mk) >> 8);
                if ((a | b | c | d) == 0) continue;
                int fx = (u >> 8) & 255, fy = (v >> 8) & 255;
                int top = a * 256 + (b - a) * fx, bot = c * 256 + (d - c) * fx;
                int m = (top * 256 + (bot - top) * fy) >> 16;
                uint32_t q = row[x];
                uint32_t sr = ((q >> 16) & 255) + (uint32_t)((m * tr) >> 8), sg = ((q >> 8) & 255) + (uint32_t)((m * tg) >> 8),
                         sb = (q & 255) + (uint32_t)((m * tb) >> 8);
                row[x] = ((sr > 255 ? 255 : sr) << 16) | ((sg > 255 ? 255 : sg) << 8) | (sb > 255 ? 255 : sb);
            }
            continue;
        }
        for (int x = j->x0; x < j->x1; x++, u += du, v0 += dv) {
            int32_t v = v0 + vo[x];
            int iu = u >> 16, iv = v >> 16;
            int iu1, iv1;
            if (j->tile) {
                iu &= TEX - 1; iv &= TEX - 1;
                iu1 = (iu + 1) & (TEX - 1); iv1 = (iv + 1) & (TEX - 1);
            } else {
                if ((unsigned)iu >= TEX - 1 || (unsigned)iv >= TEX - 1) continue;
                iu1 = iu + 1; iv1 = iv + 1;
            }
            uint32_t a = img[(size_t)iv * TEX + iu], b = img[(size_t)iv * TEX + iu1];
            uint32_t c = img[(size_t)iv1 * TEX + iu], d = img[(size_t)iv1 * TEX + iu1];
            if ((a | b | c | d) == 0) continue;
            uint32_t fx = (uint32_t)(u >> 8) & 255, fy = (uint32_t)(v >> 8) & 255;
            uint32_t w00 = (256 - fx) * (256 - fy) >> 8, w10 = fx * (256 - fy) >> 8;
            uint32_t w01 = (256 - fx) * fy >> 8, w11 = 256 - w00 - w10 - w01;
            /* two channels at a time: red+blue, then green */
            uint32_t rb = ((a & 0xFF00FF) * w00 + (b & 0xFF00FF) * w10 + (c & 0xFF00FF) * w01 + (d & 0xFF00FF) * w11) >> 8;
            uint32_t gg = ((a & 0x00FF00) * w00 + (b & 0x00FF00) * w10 + (c & 0x00FF00) * w01 + (d & 0x00FF00) * w11) >> 8;
            uint32_t q = row[x];
            if (j->cloud) {
                int al = (int)((((rb >> 16) & 255) * (uint32_t)tr) >> 8), l = (int)((gg >> 8) & 255);
                if (al == 0) continue;
                int cr = j->sr + (((j->lr - j->sr) * l) >> 8), cg = j->sg + (((j->lg - j->sg) * l) >> 8),
                    cb = j->sb + (((j->lb - j->sb) * l) >> 8);
                int qr = (int)((q >> 16) & 255), qg = (int)((q >> 8) & 255), qb = (int)(q & 255);
                qr += ((cr - qr) * al) >> 8; qg += ((cg - qg) * al) >> 8; qb += ((cb - qb) * al) >> 8;
                row[x] = ((uint32_t)qr << 16) | ((uint32_t)qg << 8) | (uint32_t)qb;
                continue;
            }
            uint32_t r = (((rb >> 16) & 255) * (uint32_t)tr) >> 8, g = (((gg >> 8) & 255) * (uint32_t)tg) >> 8,
                     bl = ((rb & 255) * (uint32_t)tb) >> 8;
            uint32_t sr = ((q >> 16) & 255) + r, sg = ((q >> 8) & 255) + g, sb = (q & 255) + bl;
            row[x] = ((sr > 255 ? 255 : sr) << 16) | ((sg > 255 ? 255 : sg) << 8) | (sb > 255 ? 255 : sb);
        }
    }
}

/* a helper thread takes the upper half of each layer */
static pthread_mutex_t wm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  wgo = PTHREAD_COND_INITIALIZER, wdone = PTHREAD_COND_INITIALIZER;
static job_t wjob;
static int   wya, wyb, wpending;

static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&wm);
        while (!wpending) pthread_cond_wait(&wgo, &wm);
        job_t j = wjob;
        int ya = wya, yb = wyb;
        pthread_mutex_unlock(&wm);
        layer_rows(&j, ya, yb);
        pthread_mutex_lock(&wm);
        wpending = 0;
        pthread_cond_signal(&wdone);
        pthread_mutex_unlock(&wm);
    }
    return NULL;
}

static void layer_band(uint32_t *dst, const uint32_t *img, float mag, float ang, float cx, float cy,
                       float u0, float v0, int tr, int tg, int tb, int tile, int ry0, int ry1, int soft)
{
    if (tr < 2 && tg < 2 && tb < 2) { g_uoff = g_voff = NULL; g_cloud = 0; g_m0 = g_m1 = NULL; return; }
    job_t j;
    j.dst = dst; j.img = img;
    j.ca = cosf(ang) / mag; j.sa = sinf(ang) / mag;
    j.cx = cx; j.cy = cy;
    j.tr = tr; j.tg = tg; j.tb = tb; j.tile = tile;
    j.ry0 = ry0 < 0 ? 0 : ry0; j.ry1 = ry1 > SH ? SH : ry1; j.soft = soft;
    j.uoff = g_uoff ? g_uoff : zrow; j.voff = g_voff ? g_voff : zcol;
    g_uoff = g_voff = NULL;
    j.cloud = g_cloud; g_cloud = 0;
    j.m0 = g_m0; j.m1 = g_m1; j.mk = g_mk; g_m0 = g_m1 = NULL;
    j.sr = g_cs[0]; j.sg = g_cs[1]; j.sb = g_cs[2]; j.lr = g_cs[3]; j.lg = g_cs[4]; j.lb = g_cs[5];
    j.y0 = j.ry0; j.y1 = j.ry1; j.x0 = 0; j.x1 = SW;
    if (!tile) {
        u0 = v0 = TEX * 0.5f;
        float ext = TEX * 0.5f * mag * 1.42f;
        int y0 = (int)(cy - ext), y1 = (int)(cy + ext), x0 = (int)(cx - ext), x1 = (int)(cx + ext);
        if (y0 > j.y0) j.y0 = y0;
        if (y1 < j.y1) j.y1 = y1;
        j.x0 = x0 < 0 ? 0 : x0;
        j.x1 = x1 > SW ? SW : x1;
    } else {
        /* keep the coordinates small and positive for the fixed point */
        u0 = fmodf(u0, (float)TEX); if (u0 < 0.0f) u0 += TEX;
        v0 = fmodf(v0, (float)TEX); if (v0 < 0.0f) v0 += TEX;
        u0 += 4.0f * TEX;
        v0 += 4.0f * TEX;
    }
    j.u0 = u0; j.v0 = v0;
    if (j.y1 <= j.y0 || j.x1 <= j.x0) return;
    int mid = (j.y0 + j.y1) / 2;
    if (whave && j.y1 - j.y0 > 64) {
        pthread_mutex_lock(&wm);
        wjob = j; wya = j.y0; wyb = mid; wpending = 1;
        pthread_cond_signal(&wgo);
        pthread_mutex_unlock(&wm);
        layer_rows(&j, mid, j.y1);
        pthread_mutex_lock(&wm);
        while (wpending) pthread_cond_wait(&wdone, &wm);
        pthread_mutex_unlock(&wm);
    } else {
        layer_rows(&j, j.y0, j.y1);
    }
}

static void layer(uint32_t *dst, const uint32_t *img, float mag, float ang, float cx, float cy,
                  float u0, float v0, int A, int tile)
{
    layer_band(dst, img, mag, ang, cx, cy, u0, v0, A, A, A, tile, 0, SH, 0);
}

/* paints clouds over dst: shadow colour s, lit colour l, opacity A (0..256) */
static void layer_cloud(uint32_t *dst, const uint32_t *img, float mag, float u0, float v0, int A,
                        uint32_t s, uint32_t l, int ry0, int ry1, int soft)
{
    g_cloud = 1;
    g_cs[0] = (int)((s >> 16) & 255); g_cs[1] = (int)((s >> 8) & 255); g_cs[2] = (int)(s & 255);
    g_cs[3] = (int)((l >> 16) & 255); g_cs[4] = (int)((l >> 8) & 255); g_cs[5] = (int)(l & 255);
    layer_band(dst, img, mag, 0.0f, SW * 0.5f, 0.0f, u0, v0, A, A, A, 1, ry0, ry1, soft);
}

/* fills a triangle with a flat colour, A = 0..256 */
static void fill_tri(uint32_t *dst, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t col, int A)
{
    float ymin = fminf(y0, fminf(y1, y2)), ymax = fmaxf(y0, fmaxf(y1, y2));
    int ya = (int)ceilf(ymin - 0.5f), yb = (int)floorf(ymax - 0.5f);
    if (ya < 0) ya = 0;
    if (yb > SH - 1) yb = SH - 1;
    float X[3] = { x0, x1, x2 }, Y[3] = { y0, y1, y2 };
    int cr = (int)((col >> 16) & 255), cg = (int)((col >> 8) & 255), cb = (int)(col & 255);
    for (int y = ya; y <= yb; y++) {
        float yc = (float)y + 0.5f, lo = 1e9f, hi = -1e9f;
        for (int e = 0; e < 3; e++) {
            float ax = X[e], ay = Y[e], bx = X[(e + 1) % 3], by = Y[(e + 1) % 3];
            if ((yc < ay) == (yc < by)) continue;
            float xx = ax + (yc - ay) * (bx - ax) / (by - ay);
            if (xx < lo) lo = xx;
            if (xx > hi) hi = xx;
        }
        int xa = (int)ceilf(lo - 0.5f), xb = (int)floorf(hi - 0.5f);
        if (xa < 0) xa = 0;
        if (xb > SW - 1) xb = SW - 1;
        uint32_t *row = dst + (size_t)y * SW;
        if (A >= 256) {
            for (int x = xa; x <= xb; x++) row[x] = col;
        } else {
            for (int x = xa; x <= xb; x++) {
                uint32_t q = row[x];
                int qr = (int)((q >> 16) & 255), qg = (int)((q >> 8) & 255), qb = (int)(q & 255);
                qr += ((cr - qr) * A) >> 8; qg += ((cg - qg) * A) >> 8; qb += ((cb - qb) * A) >> 8;
                row[x] = ((uint32_t)qr << 16) | ((uint32_t)qg << 8) | (uint32_t)qb;
            }
        }
    }
}

static uint32_t mixc(uint32_t a, uint32_t b, float t)
{
    t = clamp01(t);
    float ar = (float)((a >> 16) & 255), ag = (float)((a >> 8) & 255), ab = (float)(a & 255);
    float br = (float)((b >> 16) & 255), bgc = (float)((b >> 8) & 255), bb = (float)(b & 255);
    return rgbf(ar + (br - ar) * t, ag + (bgc - ag) * t, ab + (bb - ab) * t);
}

/* A line of light, added to dst: steps along its long axis and touches only
 * the few pixels across it, so long lines stay cheap. A = 0..256. */
static void aline(uint32_t *dst, float x0, float y0, float x1, float y1, float th, uint32_t col, int A)
{
    if (A <= 0) return;
    float dx = x1 - x0, dy = y1 - y0;
    int steep = fabsf(dy) > fabsf(dx);
    if (steep) { float q; q = x0; x0 = y0; y0 = q; q = x1; x1 = y1; y1 = q; q = dx; dx = dy; dy = q; }
    if (x0 > x1) { float q; q = x0; x0 = x1; x1 = q; q = y0; y0 = y1; y1 = q; dx = -dx; dy = -dy; }
    if (dx < 0.01f) return;
    float g = dy / dx;
    float cosr = 1.0f / sqrtf(1.0f + g * g);     /* across-distance per step of the short axis */
    float ht = th * 0.5f, reach = (ht + 1.0f) / cosr;
    int lim = steep ? SH : SW, lim2 = steep ? SW : SH;
    int xa = (int)floorf(x0), xb = (int)ceilf(x1);
    if (xa < 0) xa = 0;
    if (xb > lim) xb = lim;
    int cr = (int)((col >> 16) & 255) * A >> 8, cg = (int)((col >> 8) & 255) * A >> 8, cb = (int)(col & 255) * A >> 8;
    for (int x = xa; x < xb; x++) {
        float xc = (float)x + 0.5f;
        float end = fminf(xc - x0, x1 - xc) + 0.5f;  /* soft ends */
        if (end <= 0.0f) continue;
        float ef = end > 1.0f ? 1.0f : end;
        float yc = y0 + (xc - x0) * g;
        int ya = (int)floorf(yc - reach), yb = (int)ceilf(yc + reach);
        if (ya < 0) ya = 0;
        if (yb > lim2) yb = lim2;
        for (int y = ya; y < yb; y++) {
            float d = fabsf((float)y + 0.5f - yc) * cosr;
            float c = (ht + 0.5f - d) * ef;
            if (c <= 0.0f) continue;
            if (c > 1.0f) c = 1.0f;
            int ci = (int)(c * 256.0f);
            uint32_t *pp = steep ? dst + (size_t)x * SW + y : dst + (size_t)y * SW + x;
            uint32_t q = *pp;
            uint32_t r = ((q >> 16) & 255) + (uint32_t)(cr * ci >> 8), gg = ((q >> 8) & 255) + (uint32_t)(cg * ci >> 8),
                     b = (q & 255) + (uint32_t)(cb * ci >> 8);
            *pp = ((r > 255 ? 255 : r) << 16) | ((gg > 255 ? 255 : gg) << 8) | (b > 255 ? 255 : b);
        }
    }
}

typedef struct {
    float tt, st, dt, speed, breath, cx, cy; /* cx, cy in pixels */
} env_t;

/* ---------------------------------------------------------- moods --- */

static void draw_ember(uint32_t *dst, const env_t *e)
{
    gfx_fb_t fb = { SW, SH, SW, dst };
    memcpy(dst, bg[0], sizeof(uint32_t) * SW * SH);
    float pulse = 1.0f + 0.035f * e->breath;
    layer(dst, tex[T_EMB1], 1.75f * pulse, -e->st * 0.035f + 1.3f, e->cx, e->cy, 0, 0, 150, 0);
    layer(dst, tex[T_EMB0], 1.20f * pulse, e->st * 0.025f, e->cx, e->cy, 0, 0, 235, 0);
    /* sparks rising and fading */
    for (int i = 0; i < NSPARK; i++) {
        float *s = spark[i];
        float life = fmodf(e->st * (0.050f + 0.030f * s[3]) + s[2] * 0.16f, 1.0f);
        float x = e->cx + (s[0] - SW * 0.5f) * 0.55f + 18.0f * sinf(e->st * 0.5f + s[2] * 3.0f);
        float y = e->cy + 230.0f - life * 520.0f * (0.6f + 0.4f * s[3]);
        float b = sinf(life * 3.1415927f) * (0.5f + 0.5f * sinf(e->tt * (2.0f + s[3]) + s[2]));
        gfx_light(&fb, x, y, 1.2f + 1.3f * s[3], GFX_RGB(255, 170, 80), 0.55f * b);
    }
    gfx_light(&fb, e->cx, e->cy, 160.0f * pulse, GFX_RGB(255, 140, 60), 0.10f + 0.06f * e->breath);
}

/* Water: looking down into a running stream. The pebbles stay; the light
 * on them and the glints on the surface run downstream, wobbling. */
static void draw_water(uint32_t *dst, const env_t *e)
{
    gfx_fb_t fb = { SW, SH, SW, dst };
    static int32_t ua[SH], va[SW], uc[SH], vc[SW];
    memcpy(dst, bg[1], sizeof(uint32_t) * SW * SH);
    float t = e->st;
    /* the wobble of the water, different for each layer so they shift against each other */
    for (int y = 0; y < SH; y++) {
        float fy = (float)y;
        ua[y] = (int32_t)(65536.0f * (20.0f * sinf(fy * 0.011f + t * 1.7f) + 8.0f * sinf(fy * 0.037f - t * 2.9f)));
        uc[y] = (int32_t)(65536.0f * (16.0f * sinf(fy * 0.008f + t * 1.1f) + 7.0f * sinf(fy * 0.027f - t * 2.4f)));
    }
    for (int x = 0; x < SW; x++) {
        float fx = (float)x;
        va[x] = (int32_t)(65536.0f * (18.0f * sinf(fx * 0.009f - t * 1.5f) + 7.0f * sinf(fx * 0.031f + t * 2.6f)));
        vc[x] = (int32_t)(65536.0f * (6.0f * sinf(fx * 0.006f - t * 0.9f) + 5.0f * sinf(fx * 0.022f + t * 2.1f)));
    }
    /* the current runs down the screen, a little to the left */
    const float ang = -1.16f;
    int lit = (int)(140.0f + 40.0f * e->breath);
    /* the water itself, slow broad currents under the light */
    g_uoff = uc; g_voff = vc;
    layer(dst, tex[T_DEEP], 1.30f, ang, SW * 0.5f, SH * 0.5f, t * 28.0f, 0.0f, 220, 1);
    g_uoff = ua; g_voff = va;
    if (ncau < NCAU) {
        layer(dst, tex[T_CAU0], 1.00f, ang, SW * 0.5f, SH * 0.5f, t * 70.0f, t * 6.0f, lit, 1);
    } else { /* the light on the bed changes shape: one frame melting into the next */
        static float since = -1.0f;      /* start at frame 0, the picture shown until now */
        if (since < 0.0f || e->tt < since) since = e->tt;
        float f = fmodf((e->tt - since) * 3.5f, (float)NCAU);
        int i0 = (int)f;
        float k = f - (float)i0;
        g_m0 = cau[i0]; g_m1 = cau[(i0 + 1) % NCAU]; g_mk = (int)(k * 256.0f);
        layer_band(dst, NULL, 1.00f, ang, SW * 0.5f, SH * 0.5f, t * 70.0f, t * 6.0f,
                   lit * 150 / 256, lit * 235 / 256, lit * 235 / 256, 1, 0, SH, 0);
    }
    /* glints on the surface, quicker than the light below */
    g_uoff = uc; g_voff = vc;
    layer(dst, tex[T_FLOW], 1.10f, ang + 0.05f, SW * 0.5f, SH * 0.5f, t * 190.0f, 0.0f, 120, 1);
    /* specks carried along by the current */
    const float fxd = 0.40f, fyd = 0.92f;
    for (int i = 0; i < NSPARK; i++) {
        float *s = spark[i];
        float d = e->st * (70.0f + 60.0f * s[3]);
        float x = fmodf(s[0] - fxd * d + 18.0f * sinf(e->st * 1.3f + s[2]), (float)SW);
        float y = fmodf(s[1] + fyd * d, (float)SH);
        if (x < 0.0f) x += SW;
        if (y < 0.0f) y += SH;
        float b = 0.5f + 0.5f * sinf(e->tt * 1.6f + s[2]);
        gfx_light(&fb, x, y, 1.0f + 1.0f * s[3], GFX_RGB(190, 250, 240), 0.32f * b);
    }
}

static void draw_voyage(uint32_t *dst, const env_t *e)
{
    gfx_fb_t vb = { SW, SH, SW, dst };
    memcpy(dst, bg[2], sizeof(uint32_t) * SW * SH);
    const float m0 = 0.30f, m1 = 2.0f;          /* screen pixels per picture pixel */
    const float lnr = logf(m1 / m0);
    const float cycle = 34.0f;                  /* scaled seconds for a cloud to pass */
    for (int k = 0; k < 3; k++) {
        float ph = e->st / cycle + (float)k / 3.0f;
        ph -= floorf(ph);
        float mag = m0 * expf(ph * lnr);
        float fade = sinf(ph * 3.1415927f);
        fade = fade * sqrtf(fade);
        float ang = (float)k * 2.1f + e->tt * 0.006f * (k & 1 ? 1.0f : -1.0f);
        layer(dst, tex[T_NEB0 + k], mag, ang, e->cx, e->cy, 0, 0, (int)(fade * 256.0f), 0);
    }
    float f = 0.62f * (float)SW;
    for (int i = 0; i < NFLY; i++) {
        float *s = fly[i];
        float z0 = s[2];
        s[2] -= e->dt * 0.070f * e->speed;
        if (s[2] < 0.04f) {
            respawn(s, 0);
            continue;
        }
        float sx = e->cx + s[0] / s[2] * f, sy = e->cy + s[1] / s[2] * f;
        if (sx < -20.0f || sx > SW + 20.0f || sy < -20.0f || sy > SH + 20.0f) {
            respawn(s, 0);
            continue;
        }
        float near = 1.0f - s[2];
        float b = (0.25f + 0.75f * near * near) * clamp01(near * 4.0f);
        uint32_t col = s[3] < 0.6f ? GFX_RGB(220, 230, 255) : (s[3] < 0.85f ? GFX_RGB(255, 236, 210) : GFX_RGB(200, 215, 255));
        if (near > 0.80f) {
            float px = e->cx + s[0] / z0 * f, py = e->cy + s[1] / z0 * f;
            gfx_line(&vb, px, py, sx, sy, 0.6f + 8.0f * (near - 0.8f), col, 0.35f * b);
        }
        gfx_light(&vb, sx, sy, 1.1f + 2.6f * near * near, col, 0.85f * b);
    }
    gfx_light(&vb, e->cx, e->cy, 26.0f, GFX_RGB(210, 220, 255), 0.10f + 0.06f * e->breath);
}

/* Dream: a lilac sky of billowing clouds, a white glow and a doorway of
 * light at the horizon, an eclipse, and a valley of violet glass mountains
 * drawn in lines of light, flying towards you through mist */
static void draw_dream(uint32_t *dst, const env_t *e)
{
    gfx_fb_t fb = { SW, SH, SW, dst };
    const float hy = SH * 0.56f, cx = SW * 0.5f;
    memcpy(dst, bg[3], sizeof(uint32_t) * SW * SH);
    float t = e->st;

    /* faint stars in the deep blue */
    for (int i = 0; i < NSPARK; i += 2) {
        float *s = spark[i];
        float y = s[1] * 0.30f;
        float b = 0.5f + 0.5f * sinf(e->tt * (0.4f + 0.1f * s[3]) + s[2]);
        gfx_light(&fb, s[0], y, 1.0f + s[3], GFX_RGB(240, 235, 255), 0.35f * b * (1.0f - y / (hy * 0.4f)));
    }
    /* high clouds drifting across */
    layer_cloud(dst, tex[T_CLD0], 1.35f, t * 16.0f, 200.0f, 236, GFX_RGB(96, 100, 205), GFX_RGB(255, 196, 238),
                0, (int)(hy * 0.62f), 90);
    /* the eclipse, high to the right, with a warm halo */
    float ex = SW * 0.74f, ey = SH * 0.20f, er = 40.0f;
    gfx_light(&fb, ex, ey, er * 7.0f, GFX_RGB(255, 170, 120), 0.40f + 0.08f * e->breath);
    gfx_light(&fb, ex, ey, er * 2.2f, GFX_RGB(255, 225, 150), 0.65f);
    gfx_disc(&fb, ex, ey, er + 6.0f, GFX_RGB(255, 222, 120), 1.0f);
    gfx_disc(&fb, ex + 3.0f, ey - 1.0f, er, GFX_RGB(70, 44, 56), 1.0f);
    /* the white glow and a doorway of light behind the valley */
    gfx_light(&fb, cx, hy - 20.0f, 520.0f, GFX_RGB(255, 225, 245), 0.55f + 0.10f * e->breath);
    {
        float w = 150.0f, top = hy - 250.0f, a0 = 0.30f + 0.08f * e->breath;
        for (int y = (int)top; y < (int)hy; y++) {
            float fy = smooth(top, top + 40.0f, (float)y);
            uint32_t *row = dst + (size_t)y * SW;
            for (int x = (int)(cx - w - 30.0f); x < (int)(cx + w + 30.0f); x++) {
                float fx = smooth(w + 30.0f, w - 10.0f, fabsf((float)x - cx));
                int al = (int)(256.0f * a0 * fx * fy);
                if (al <= 0) continue;
                uint32_t q = row[x];
                int qr = (int)((q >> 16) & 255), qg = (int)((q >> 8) & 255), qb = (int)(q & 255);
                qr += ((255 - qr) * al) >> 8; qg += ((214 - qg) * al) >> 8; qb += ((245 - qb) * al) >> 8;
                row[x] = ((uint32_t)qr << 16) | ((uint32_t)qg << 8) | (uint32_t)qb;
            }
        }
    }
    /* a bank of rosy clouds on the horizon */
    layer_cloud(dst, tex[T_CLD1], 0.95f, -t * 9.0f, 520.0f, 230, GFX_RGB(214, 120, 214), GFX_RGB(255, 238, 250),
                (int)(hy - 190.0f), (int)hy + 30, 100);

    /* the valley: violet facets edged in light; mountains rise on both sides */
    const float cam = 1.35f, focal = 600.0f, DZ = 0.62f;  /* DZ: ground between rows */
    float run = t * 2.2f / DZ;                   /* rows travelled */
    float fr = run - floorf(run);
    int base = (int)floorf(run);
    enum { NX = 63, NZ = 52 };
    static float px[NZ][NX], py[NZ][NX], ph[NZ][NX], zr[NZ];
    for (int iz = 0; iz < NZ; iz++) {
        float z = ((float)iz + 2.4f - fr) * DZ;
        float zw = (float)(iz + base) * DZ;
        zr[iz] = z;
        for (int ix = 0; ix < NX; ix++) {
            int k = ix - NX / 2;
            float ak = (float)abs(k);
            float x = (k < 0 ? -1.0f : 1.0f) * 0.6f * (ak + 0.012f * ak * ak * sqrtf(ak));
            float side = fabsf(x) - 1.4f;
            float h = side > 0.0f ? 0.30f * powf(side, 1.10f) : 0.0f;
            h = h > 4.2f ? 4.2f : h;
            /* the mountains slowly change shape: two landscapes fading into each other,
             * and a swell that rolls through them */
            float mt = 0.5f + 0.5f * sinf(t * 0.35f + x * 0.05f);
            float n1 = N(x * 1.7f + 40.0f, zw * 1.1f), n2 = N(x * 1.5f + 140.0f + t * 0.8f, zw * 1.3f + 60.0f);
            h *= 0.40f + 1.05f * (n1 + (n2 - n1) * mt);
            h *= 0.80f + 0.35f * sinf(t * 0.9f + x * 0.35f - zw * 0.45f);
            h += 0.20f * N(x * 5.0f + 9.0f, zw * 3.0f) * smooth(0.5f, 2.5f, fabsf(x));
            /* and the valley floor ripples */
            h += 0.22f * sinf(x * 0.9f + t * 1.6f) * sinf(zw * 0.55f - t * 1.1f) * smooth(4.0f, 0.0f, fabsf(x));
            ph[iz][ix] = h;
            px[iz][ix] = cx + x * focal / z;
            py[iz][ix] = hy + (cam - h) * focal / z;
        }
    }
    const uint32_t fog = GFX_RGB(250, 196, 238), deep = GFX_RGB(58, 26, 150), high = GFX_RGB(150, 86, 236);
    const uint32_t lc = GFX_RGB(90, 200, 255), dc = GFX_RGB(170, 70, 230);
    const float zfar = ((float)NZ + 1.4f) * DZ;
    for (int iz = NZ - 2; iz >= 0; iz--) {
        float zm = 0.5f * (zr[iz] + zr[iz + 1]);
        float f = smooth(4.0f, zfar - 1.5f, zm);
        int A = (int)(256.0f * smooth((float)NZ - 1.0f, (float)NZ - 5.0f, (float)iz + 1.0f - fr));
        if (A <= 0) continue;
        float la = (1.0f - f * f) * (A / 256.0f);
        float th = 0.8f + 0.9f * smooth(9.0f, 1.5f, zm);
        int L = (int)(256.0f * la), Ld = (int)(150.0f * la);
        /* outside in, so the inner slopes cover the outer ones */
        for (int pass = 0; pass < 2; pass++) {
            for (int n = 0; n < NX / 2; n++) {
                int ix = pass == 0 ? n : NX - 2 - n;
                float hq = 0.25f * (ph[iz][ix] + ph[iz][ix + 1] + ph[iz + 1][ix] + ph[iz + 1][ix + 1]);
                uint32_t c = mixc(deep, high, hq / 6.0f);
                uint32_t c1 = mixc(c, fog, f), c2 = mixc(mixc(c, GFX_RGB(20, 10, 70), 0.25f), fog, f);
                fill_tri(dst, px[iz][ix], py[iz][ix], px[iz][ix + 1], py[iz][ix + 1], px[iz + 1][ix], py[iz + 1][ix], c1, A);
                fill_tri(dst, px[iz][ix + 1], py[iz][ix + 1], px[iz + 1][ix + 1], py[iz + 1][ix + 1], px[iz + 1][ix], py[iz + 1][ix], c2, A);
                if (L > 6) {
                    /* the near edge, both sides, and a diagonal across the facet */
                    aline(dst, px[iz][ix], py[iz][ix], px[iz][ix + 1], py[iz][ix + 1], th, lc, L);
                    aline(dst, px[iz][ix], py[iz][ix], px[iz + 1][ix], py[iz + 1][ix], th, lc, L * 3 / 4);
                    aline(dst, px[iz][ix + 1], py[iz][ix + 1], px[iz + 1][ix + 1], py[iz + 1][ix + 1], th, lc, L * 3 / 4);
                    aline(dst, px[iz][ix + 1], py[iz][ix + 1], px[iz + 1][ix], py[iz + 1][ix], th * 0.8f, dc, Ld);
                }
            }
        }
        if (la > 0.05f && iz < 24) { /* sparks of light where the lines meet */
            for (int ix = 1; ix < NX; ix += 2) {
                gfx_light(&fb, px[iz][ix], py[iz][ix], 2.0f + 2.5f * (1.0f - f), GFX_RGB(200, 250, 255), 0.45f * la);
            }
        }
    }
    /* mist rolling towards you over the near ground */
    layer_cloud(dst, tex[T_CLD1], 1.7f, t * 8.0f, -t * 55.0f, 150, GFX_RGB(40, 34, 96), GFX_RGB(170, 160, 228),
                SH - 230, SH, 120);
}

/* ------------------------------------------------------------ frame --- */

void idle_draw(gfx_fb_t *fb, float amount, const idle_mood_t *m, double t)
{
    if (amount <= 0.003f || noise == NULL || m == NULL) {
        return;
    }
    float tt = (float)t;
    float w[NMOOD];
    weights(m, tt, w);

    env_t e;
    float hard = m->low > m->worry ? m->low : m->worry;
    e.tt = tt;
    e.speed = 0.95f - 0.45f * clamp01(hard);   /* harder days move more slowly */
    /* scaled time adds up speed x elapsed time, so a change of mood changes how
     * fast things move, never where they are: no jump when moods cross */
    {
        static double st_acc = 0.0, st_last = -1.0;
        double ddt = st_last < 0.0 ? 0.0 : t - st_last;
        if (ddt < 0.0) ddt = 0.0;
        if (ddt > 0.25) ddt = 0.25;
        st_last = t;
        st_acc += ddt * (double)e.speed;
        e.st = (float)st_acc;
    }
    float period = 10.0f + 2.0f * clamp01(hard); /* light breathes ~6 times a minute */
    e.breath = 0.5f + 0.5f * sinf(tt * 6.2831853f / period);
    e.cx = SW * (0.50f + 0.05f * sinf(tt * 0.031f) + 0.025f * sinf(tt * 0.077f + 1.0f));
    e.cy = SH * (0.47f + 0.04f * sinf(tt * 0.043f + 2.0f));
    static double last_t = -1.0;
    int fresh = last_t < 0.0 || t - last_t > 1.0 || t < last_t;
    e.dt = last_t < 0.0 ? 0.0f : (float)(t - last_t);
    if (e.dt > 0.25f) e.dt = 0.25f;
    last_t = t;
    {   /* moods change over a few seconds, never in a blink: ease the shares */
        static float ws[NMOOD];
        float k = fresh ? 1.0f : 1.0f - expf(-e.dt / 1.6f), sum = 0.0f;
        for (int i = 0; i < NMOOD; i++) {
            ws[i] += (w[i] - ws[i]) * k;
            sum += ws[i];
        }
        for (int i = 0; i < NMOOD; i++) {
            w[i] = sum > 0.0f ? ws[i] / sum : (i == VOYAGE ? 1.0f : 0.0f);
            if (w[i] < 0.01f) w[i] = 0.0f;
            if (w[i] > 0.99f) w[i] = 1.0f;
        }
    }

    /* the pictures move slowly: drawing them about sixteen times a second is
     * enough, and halves the work; the frames between show the last one */
    static double last_draw = -1.0;
    int redraw = 1; /* every frame: smooth motion */
    if (redraw) {
        e.dt = last_draw < 0.0 ? 0.0f : (float)(t - last_draw);
        if (e.dt > 0.25f) e.dt = 0.25f;
        last_draw = t;
    }
    if (!redraw) {
        /* nothing to draw: keep vbuf */
    } else if (!ready) { /* the first seconds after start: a plain night and a breathing light */
        gfx_fb_t vb = { SW, SH, SW, vbuf };
        for (size_t i = 0; i < (size_t)SW * SH; i++) vbuf[i] = GFX_RGB(6, 6, 14);
        gfx_light(&vb, e.cx, e.cy, 180.0f, GFX_RGB(200, 180, 255), 0.10f + 0.06f * e.breath);
    } else {
        int first = 1;
        for (int k = 0; k < NMOOD; k++) {
            if (w[k] <= 0.0f) continue;
            uint32_t *dst = w[k] > 0.995f ? vbuf : sbuf;
            switch (k) {
            case EMBER:  draw_ember(dst, &e); break;
            case WATER:  draw_water(dst, &e); break;
            case VOYAGE: draw_voyage(dst, &e); break;
            default:     draw_dream(dst, &e); break;
            }
            if (dst == vbuf) break;
            /* vbuf (+)= sbuf x weight */
            uint32_t W = (uint32_t)(w[k] * 256.0f + 0.5f);
            for (size_t i = 0; i < (size_t)SW * SH; i++) {
                uint32_t s = sbuf[i];
                uint32_t rb = ((s & 0xFF00FF) * W >> 8) & 0xFF00FF, g = ((s & 0x00FF00) * W >> 8) & 0x00FF00;
                if (first) {
                    vbuf[i] = rb | g;
                } else {
                    uint32_t q = vbuf[i];
                    uint32_t r2 = ((q >> 16) & 255) + (rb >> 16), g2 = ((q >> 8) & 255) + (g >> 8), b2 = (q & 255) + (rb & 255);
                    vbuf[i] = ((r2 > 255 ? 255 : r2) << 16) | ((g2 > 255 ? 255 : g2) << 8) | (b2 > 255 ? 255 : b2);
                }
            }
            first = 0;
        }
    }

    /* onto the screen, blended over what is there by amount */
    int Wd = fb->w < SW ? fb->w : SW, Hd = fb->h < SH ? fb->h : SH;
    uint32_t A = (uint32_t)(clamp01(amount) * 256.0f + 0.5f), IA = 256 - A;
    for (int y = 0; y < Hd; y++) {
        uint32_t *row = fb->px + (size_t)y * (size_t)fb->stride;
        const uint32_t *v = vbuf + (size_t)y * SW;
        if (A >= 256) {
            memcpy(row, v, sizeof(uint32_t) * (size_t)Wd);
            continue;
        }
        for (int x = 0; x < Wd; x++) {
            uint32_t p = row[x], q = v[x];
            uint32_t rb = (((p & 0xFF00FF) * IA + (q & 0xFF00FF) * A) >> 8) & 0xFF00FF;
            uint32_t g = (((p & 0x00FF00) * IA + (q & 0x00FF00) * A) >> 8) & 0x00FF00;
            row[x] = rb | g;
        }
    }
}
