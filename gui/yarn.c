/*
 * Havenby Lantern - the yarn: something for the hands while answering the
 * worry questions.
 *
 * A length of yarn lies on a board, one end fixed. The person drags it until
 * it follows a faint guide line (a wave, a hill, a spiral...). When it does,
 * the next question is asked. Nothing here is scored: the yarn only decides
 * when the question appears, and it can always be skipped.
 *
 * The yarn is a chain of points held a fixed distance apart (position-based
 * "Verlet" simulation): each step, every point keeps most of its last
 * movement, then the distances are put right again a few times over. A
 * second, looser rule keeps every other point from folding too sharply, so
 * the yarn bends like wool and not like a chain.
 */
#include "yarn.h"

#include <math.h>
#include <string.h>

#define MAX_NODES   128
#define MAX_GUIDE   400
#define SEG_WANT    13.0f  /* pixels between points                       */
#define GUIDE_STEP  6.0f   /* pixels between stored guide samples         */
#define TOLERANCE   20.0f  /* how near counts as "on the line"            */
#define MATCH       0.86f  /* closeness at which the shape counts as made */
#define GRAB_REACH  36.0f
#define DAMPING     0.80f
#define ROUNDS      12
#define EDGE        16.0f  /* keep the yarn this far inside the board     */

static const char *NAMES[YARN_SHAPES] = {
    "A slow wave", "A hill", "A winding path", "A loop",
    "A full moon", "A spiral", "A heart",
};

static struct {
    float bx, by, bw, bh;
    int   ng;                       /* guide samples */
    float gx[MAX_GUIDE], gy[MAX_GUIDE];
    int   n;                        /* yarn points */
    float seg, bend_min;
    float x[MAX_NODES], y[MAX_NODES], px[MAX_NODES], py[MAX_NODES];
    int   grab, near;               /* point held / point under the pointer */
    float tx, ty;
    int   settling;
    float settle_t;
    float score, shown;
    int   done;
    float done_t, held_t, carry;
} Y;

const char *yarn_shape_name(int shape)
{
    return NAMES[(shape % YARN_SHAPES + YARN_SHAPES) % YARN_SHAPES];
}

/* ------------------------------------------------------------- shapes --- */

/* A point on shape s at u in 0..1, in board units (640 x 380). */
static void shape_at(int s, float u, float *x, float *y)
{
    const float PI = 3.14159265f;
    float t;
    switch (s) {
    case 0: /* wave */
        *x = 60.0f + 520.0f * u;
        *y = 190.0f - 62.0f * sinf(2.0f * PI * 2.0f * u);
        break;
    case 1: /* hill */
        t = PI * (1.0f - u);
        *x = 320.0f + 215.0f * cosf(t);
        *y = 312.0f - 205.0f * sinf(t);
        break;
    case 2: /* winding path */
        *x = 320.0f - 190.0f * sinf(2.0f * PI * u);
        *y = 52.0f + 276.0f * u;
        break;
    case 3: /* loop */
        t = 2.0f * PI * u;
        *x = 100.0f + 70.0f * t + 150.0f * sinf(t);
        *y = 196.0f + 98.0f * cosf(t);
        break;
    case 4: /* full moon, not quite closed */
        t = 0.56f * PI + 2.0f * PI * 0.94f * u;
        *x = 320.0f + 150.0f * cosf(t);
        *y = 190.0f + 150.0f * sinf(t);
        break;
    case 5: /* spiral */
        t = PI + 2.0f * PI * 1.6f * u;
        *x = 320.0f + (160.0f - 124.0f * u) * cosf(t);
        *y = 190.0f + (160.0f - 124.0f * u) * sinf(t);
        break;
    default: /* heart, from the bottom tip round and back */
        t = PI + 0.07f + (2.0f * PI - 0.14f) * u;
        *x = 320.0f + 9.4f * 16.0f * powf(sinf(t), 3.0f);
        *y = 172.0f - 9.4f * (13.0f * cosf(t) - 5.0f * cosf(2.0f * t) -
                              2.0f * cosf(3.0f * t) - cosf(4.0f * t));
        break;
    }
}

/* Walk the shape finely and keep one sample every GUIDE_STEP pixels. */
static float build_guide(int s)
{
    float lx, ly, total = 0.0f, since = 0.0f;
    shape_at(s, 0.0f, &lx, &ly);
    Y.ng = 0;
    Y.gx[Y.ng] = Y.bx + lx;
    Y.gy[Y.ng++] = Y.by + ly;
    for (int i = 1; i <= 4000; i++) {
        float x, y;
        shape_at(s, (float)i / 4000.0f, &x, &y);
        float d = hypotf(x - lx, y - ly);
        total += d;
        since += d;
        if (since >= GUIDE_STEP && Y.ng < MAX_GUIDE) {
            Y.gx[Y.ng] = Y.bx + x;
            Y.gy[Y.ng++] = Y.by + y;
            since = 0.0f;
        }
        lx = x;
        ly = y;
    }
    return total;
}

/* ------------------------------------------------------------ measure --- */

static float dist2_seg(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float u = l2 > 0.0f ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0.0f;
    u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
    float ex = px - (ax + u * dx), ey = py - (ay + u * dy);
    return ex * ex + ey * ey;
}

/*
 * Closeness, 0..1: the smaller of "how much of the guide has yarn on it" and
 * "how much of the yarn is on the guide". Both are needed: a yarn bunched up
 * on one part of the line covers little, and a yarn that wanders off the
 * line is not following it.
 */
static float closeness(const float *x, const float *y)
{
    float t2 = TOLERANCE * TOLERANCE;
    int covered = 0, on = 0;
    for (int i = 0; i < Y.ng; i++) {
        float best = 1e18f;
        for (int j = 0; j + 1 < Y.n; j++) {
            float d = dist2_seg(Y.gx[i], Y.gy[i], x[j], y[j], x[j + 1], y[j + 1]);
            if (d < best) best = d;
        }
        if (best <= t2) covered++;
    }
    for (int i = 0; i < Y.n; i++) {
        float best = 1e18f;
        for (int j = 0; j + 1 < Y.ng; j++) {
            float d = dist2_seg(x[i], y[i], Y.gx[j], Y.gy[j], Y.gx[j + 1], Y.gy[j + 1]);
            if (d < best) best = d;
        }
        if (best <= t2) on++;
    }
    float a = (float)covered / (float)Y.ng, b = (float)on / (float)Y.n;
    return a < b ? a : b;
}

/* Where yarn point i belongs on the guide (same distance along the line). */
static void home_of(int i, float *x, float *y)
{
    float at = (float)i * Y.seg / GUIDE_STEP;
    int k = (int)at;
    if (k >= Y.ng - 1) {
        *x = Y.gx[Y.ng - 1];
        *y = Y.gy[Y.ng - 1];
        return;
    }
    float f = at - (float)k;
    *x = Y.gx[k] + (Y.gx[k + 1] - Y.gx[k]) * f;
    *y = Y.gy[k] + (Y.gy[k + 1] - Y.gy[k]) * f;
}

/* ------------------------------------------------------------- set up --- */

static uint32_t lcg(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s >> 8;
}

static float frand(uint32_t *s) { return (float)(lcg(s) & 0xFFFF) / 65536.0f; }

/* Lay the yarn down in a lazy curve that is clearly not the answer. */
static void lay_out(int shape)
{
    uint32_t seed = 977u + (uint32_t)shape * 7919u;
    float cx = Y.bx + Y.bw * 0.5f, cy = Y.by + Y.bh * 0.5f;
    float tx[MAX_NODES], ty[MAX_NODES];
    for (int tries = 0; tries < 600; tries++) {
        float th0 = atan2f(cy - Y.gy[0], cx - Y.gx[0]) + (frand(&seed) - 0.5f) * 2.4f;
        float amp = 0.5f + 1.1f * frand(&seed), period = 300.0f + 520.0f * frand(&seed);
        float phase = 6.283f * frand(&seed);
        int ok = 1;
        tx[0] = Y.gx[0];
        ty[0] = Y.gy[0];
        for (int i = 1; i < Y.n && ok; i++) {
            float th = th0 + amp * sinf(6.283f * (float)i * Y.seg / period + phase);
            tx[i] = tx[i - 1] + cosf(th) * Y.seg;
            ty[i] = ty[i - 1] + sinf(th) * Y.seg;
            ok = tx[i] > Y.bx + EDGE + 8 && tx[i] < Y.bx + Y.bw - EDGE - 8 &&
                 ty[i] > Y.by + EDGE + 8 && ty[i] < Y.by + Y.bh - EDGE - 8;
        }
        if (ok && closeness(tx, ty) < 0.34f) {
            memcpy(Y.x, tx, sizeof(float) * (size_t)Y.n);
            memcpy(Y.y, ty, sizeof(float) * (size_t)Y.n);
            return;
        }
    }
    /* no luck: coil it loosely round the middle of the board */
    for (int i = 0; i < Y.n; i++) {
        float a = (float)i * 0.22f, r = 30.0f + (float)i * 1.1f;
        Y.x[i] = cx + cosf(a) * r;
        Y.y[i] = cy + sinf(a) * r * 0.6f;
    }
    Y.x[0] = Y.gx[0];
    Y.y[0] = Y.gy[0];
}

void yarn_start(int shape, float bx, float by, float bw, float bh)
{
    shape = (shape % YARN_SHAPES + YARN_SHAPES) % YARN_SHAPES;
    memset(&Y, 0, sizeof(Y));
    Y.bx = bx;
    Y.by = by;
    Y.bw = bw;
    Y.bh = bh;
    float len = build_guide(shape);
    Y.n = (int)(len / SEG_WANT + 0.5f) + 1;
    if (Y.n > MAX_NODES) Y.n = MAX_NODES;
    if (Y.n < 8) Y.n = 8;
    Y.seg = len / (float)(Y.n - 1);
    Y.bend_min = 2.0f * Y.seg * cosf(0.32f);
    Y.grab = Y.near = -1;
    lay_out(shape);
    memcpy(Y.px, Y.x, sizeof(Y.px));
    memcpy(Y.py, Y.y, sizeof(Y.py));
    Y.score = Y.shown = closeness(Y.x, Y.y);
}

/* ------------------------------------------------------------ physics --- */

static void pull_apart(int a, int b, float want, int only_if_closer)
{
    float dx = Y.x[b] - Y.x[a], dy = Y.y[b] - Y.y[a];
    float d = hypotf(dx, dy);
    if (d < 1e-5f) {
        d = 1e-5f;
    }
    if (only_if_closer && d >= want) {
        return;
    }
    float wa = (a == 0 || a == Y.grab) ? 0.0f : 1.0f;
    float wb = (b == 0 || b == Y.grab) ? 0.0f : 1.0f;
    float ws = wa + wb;
    if (ws == 0.0f) {
        return;
    }
    float k = (d - want) / d;
    Y.x[a] += dx * k * wa / ws;
    Y.y[a] += dy * k * wa / ws;
    Y.x[b] -= dx * k * wb / ws;
    Y.y[b] -= dy * k * wb / ws;
}

static void step(void)
{
    float ax = Y.gx[0], ay = Y.gy[0];
    for (int i = 1; i < Y.n; i++) {
        if (i == Y.grab) {
            continue;
        }
        float vx = (Y.x[i] - Y.px[i]) * DAMPING, vy = (Y.y[i] - Y.py[i]) * DAMPING;
        Y.px[i] = Y.x[i];
        Y.py[i] = Y.y[i];
        Y.x[i] += vx;
        Y.y[i] += vy;
        if (Y.settling || Y.done) {
            /* each point drifts to its place on the line: when asked to
             * settle, and to tidy the shape once it has been made */
            float hx, hy, k = Y.done ? 0.06f
                                     : 0.03f + 0.10f * (Y.settle_t > 1.0f ? 1.0f : Y.settle_t);
            home_of(i, &hx, &hy);
            Y.x[i] += (hx - Y.x[i]) * k;
            Y.y[i] += (hy - Y.y[i]) * k;
        }
    }
    if (Y.grab > 0) {
        Y.px[Y.grab] = Y.x[Y.grab];
        Y.py[Y.grab] = Y.y[Y.grab];
        Y.x[Y.grab] = Y.tx;
        Y.y[Y.grab] = Y.ty;
    }
    for (int r = 0; r < ROUNDS; r++) {
        Y.x[0] = ax;
        Y.y[0] = ay;
        for (int q = 0; q + 1 < Y.n; q++) { /* alternate direction each round */
            int a = (r & 1) ? Y.n - 2 - q : q;
            pull_apart(a, a + 1, Y.seg, 0);
        }
        for (int a = 0; a + 2 < Y.n; a++) {
            pull_apart(a, a + 2, Y.bend_min, 1);
        }
        if (Y.grab > 0) {
            Y.x[Y.grab] = Y.tx;
            Y.y[Y.grab] = Y.ty;
        }
    }
    for (int i = 1; i < Y.n; i++) {
        if (Y.x[i] < Y.bx + EDGE) Y.x[i] = Y.bx + EDGE;
        if (Y.x[i] > Y.bx + Y.bw - EDGE) Y.x[i] = Y.bx + Y.bw - EDGE;
        if (Y.y[i] < Y.by + EDGE) Y.y[i] = Y.by + EDGE;
        if (Y.y[i] > Y.by + Y.bh - EDGE) Y.y[i] = Y.by + Y.bh - EDGE;
    }
}

void yarn_settle(void)
{
    if (!Y.done) {
        Y.settling = 1;
        Y.settle_t = 0.0f;
        Y.grab = -1;
    }
}

void yarn_update(double dt, int has_pointer, float px, float py, int down,
                 int pressed)
{
    /* which point is under the pointer? */
    Y.near = -1;
    if (has_pointer && !Y.done && !Y.settling) {
        float best = GRAB_REACH * GRAB_REACH;
        for (int i = 1; i < Y.n; i++) {
            float d = (Y.x[i] - px) * (Y.x[i] - px) + (Y.y[i] - py) * (Y.y[i] - py);
            if (d < best) {
                best = d;
                Y.near = i;
            }
        }
    }
    if (pressed && Y.near > 0) {
        Y.grab = Y.near;
    }
    if (!down || Y.done || Y.settling) {
        Y.grab = -1;
    }
    if (Y.grab > 0) {
        /* the hand cannot take a point further than the yarn before it reaches */
        float ax = Y.gx[0], ay = Y.gy[0];
        float reach = (float)Y.grab * Y.seg * 0.985f;
        float dx = px - ax, dy = py - ay, d = hypotf(dx, dy);
        if (d > reach) {
            px = ax + dx * reach / d;
            py = ay + dy * reach / d;
        }
        if (px < Y.bx + EDGE) px = Y.bx + EDGE;
        if (px > Y.bx + Y.bw - EDGE) px = Y.bx + Y.bw - EDGE;
        if (py < Y.by + EDGE) py = Y.by + EDGE;
        if (py > Y.by + Y.bh - EDGE) py = Y.by + Y.bh - EDGE;
        Y.tx = px;
        Y.ty = py;
    }

    /* fixed steps of 1/120 s, however long the frame took */
    Y.carry += (float)dt;
    if (Y.carry > 0.1f) Y.carry = 0.1f;
    while (Y.carry >= 1.0f / 120.0f) {
        Y.carry -= 1.0f / 120.0f;
        if (Y.settling) Y.settle_t += 1.0f / 120.0f;
        step();
    }

    Y.score = closeness(Y.x, Y.y);
    float k = (float)dt * 8.0f;
    Y.shown += (Y.score - Y.shown) * (k > 1.0f ? 1.0f : k);
    if (!Y.done) {
        /* made: on the line and let go, or held there for a moment */
        Y.held_t = (Y.score >= MATCH) ? Y.held_t + (float)dt : 0.0f;
        if (Y.score >= MATCH && (Y.grab < 0 || Y.held_t > 0.6f) &&
            (!Y.settling || Y.score >= 0.97f || Y.settle_t > 2.5f)) {
            Y.done = 1;
            Y.done_t = 0.0f;
            Y.grab = -1;
            Y.settling = 0;
        }
    } else {
        Y.done_t += (float)dt;
    }
}

float yarn_closeness(void) { return Y.shown; }
int yarn_done(void) { return Y.done; }
float yarn_done_age(void) { return Y.done ? Y.done_t : 0.0f; }
int yarn_held(void) { return Y.grab > 0; }
int yarn_points(void) { return Y.n; }

void yarn_point(int i, float *x, float *y)
{
    i = i < 0 ? 0 : (i >= Y.n ? Y.n - 1 : i);
    *x = Y.x[i];
    *y = Y.y[i];
}

void yarn_guide_at(float u, float *x, float *y)
{
    u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
    float at = u * (float)(Y.ng - 1);
    int k = (int)at;
    if (k >= Y.ng - 1) {
        *x = Y.gx[Y.ng - 1];
        *y = Y.gy[Y.ng - 1];
        return;
    }
    float f = at - (float)k;
    *x = Y.gx[k] + (Y.gx[k + 1] - Y.gx[k]) * f;
    *y = Y.gy[k] + (Y.gy[k + 1] - Y.gy[k]) * f;
}

float yarn_guide_length(void) { return (float)(Y.ng - 1) * GUIDE_STEP; }

void yarn_home(int i, float *x, float *y)
{
    home_of(i < 0 ? 0 : (i >= Y.n ? Y.n - 1 : i), x, y);
}

/* --------------------------------------------------------------- draw --- */

static uint32_t blend(uint32_t a, uint32_t b, float t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    int r = (int)((float)((a >> 16) & 255) + ((float)((b >> 16) & 255) - (float)((a >> 16) & 255)) * t);
    int g = (int)((float)((a >> 8) & 255) + ((float)((b >> 8) & 255) - (float)((a >> 8) & 255)) * t);
    int bl = (int)((float)(a & 255) + ((float)(b & 255) - (float)(a & 255)) * t);
    return GFX_RGB(r, g, bl);
}

void yarn_draw(gfx_fb_t *fb, float alpha, float dy, double t)
{
    const uint32_t ink = GFX_RGB(244, 237, 224), lamp = GFX_RGB(232, 184, 106);
    float glow = Y.done ? 1.0f : 0.0f;
    float warm = Y.shown;

    /* the board */
    gfx_rrect(fb, Y.bx, Y.by + dy, Y.bw, Y.bh, 22, ink, 0.035f * alpha);
    gfx_rrect_stroke(fb, Y.bx, Y.by + dy, Y.bw, Y.bh, 22, 1.0f, ink, 0.09f * alpha);

    /* the guide: a faint dotted line, fading once the yarn lies on it */
    float ga = (Y.done ? 0.10f : 0.30f) * alpha;
    for (int i = 0; i < Y.ng; i += 2) {
        gfx_disc(fb, Y.gx[i], Y.gy[i] + dy, 1.7f, ink, ga);
    }

    /* light under the yarn when the shape is made */
    if (glow > 0.0f) {
        float pulse = 0.75f + 0.25f * sinf(Y.done_t * 5.0f);
        float in = Y.done_t < 0.4f ? Y.done_t / 0.4f : 1.0f;
        for (int i = 0; i < Y.n; i += 2) {
            gfx_light(fb, Y.x[i], Y.y[i] + dy, 30, lamp, 0.085f * pulse * in * alpha);
        }
    }

    /* the yarn: a dark edge, the strand, and a lighter thread along it */
    uint32_t strand = blend(GFX_RGB(168, 112, 80), GFX_RGB(240, 190, 116), warm * warm + glow * 0.3f);
    uint32_t thread = blend(GFX_RGB(214, 164, 124), GFX_RGB(255, 232, 178), warm + glow * 0.3f);
    for (int i = 0; i + 1 < Y.n; i++) {
        gfx_line(fb, Y.x[i], Y.y[i] + dy + 1.5f, Y.x[i + 1], Y.y[i + 1] + dy + 1.5f, 11.5f,
                 GFX_RGB(10, 8, 14), 0.30f * alpha);
    }
    for (int i = 0; i + 1 < Y.n; i++) {
        gfx_line(fb, Y.x[i], Y.y[i] + dy, Y.x[i + 1], Y.y[i + 1] + dy, 9.0f, strand, alpha);
    }
    for (int i = 0; i + 1 < Y.n; i++) {
        /* a twist of lighter thread: short strokes slanting across the strand */
        float dx = Y.x[i + 1] - Y.x[i], dyy = Y.y[i + 1] - Y.y[i];
        float d = hypotf(dx, dyy);
        if (d < 1e-3f) {
            continue;
        }
        float nx = -dyy / d, ny = dx / d;
        float mx = (Y.x[i] + Y.x[i + 1]) * 0.5f, my = (Y.y[i] + Y.y[i + 1]) * 0.5f + dy;
        gfx_line(fb, mx - nx * 2.6f - dx / d * 2.2f, my - ny * 2.6f - dyy / d * 2.2f,
                 mx + nx * 2.6f + dx / d * 2.2f, my + ny * 2.6f + dyy / d * 2.2f, 2.0f,
                 thread, 0.55f * alpha);
    }

    /* the loose end */
    gfx_disc(fb, Y.x[Y.n - 1], Y.y[Y.n - 1] + dy, 5.2f, thread, alpha);

    /* the fixed end: a small ball of yarn */
    float hx = Y.gx[0], hy = Y.gy[0] + dy;
    gfx_light(fb, hx, hy, 40, lamp, (0.10f + 0.16f * warm) * alpha);
    gfx_orb(fb, hx, hy, 15.0f, GFX_RGB(244, 198, 128), GFX_RGB(150, 98, 70), alpha);
    for (int k = -1; k <= 1; k++) {
        float o = (float)k * 5.5f;
        gfx_line(fb, hx - 10.0f, hy + o - 3.0f, hx + 10.0f, hy + o + 3.0f, 1.3f,
                 GFX_RGB(120, 76, 56), 0.55f * alpha);
    }

    /* where the hand is, or could be */
    if (Y.grab > 0) {
        gfx_ring(fb, Y.x[Y.grab], Y.y[Y.grab] + dy, 15.0f, 1.6f, lamp, 0.9f * alpha);
        gfx_light(fb, Y.x[Y.grab], Y.y[Y.grab] + dy, 34, lamp, 0.20f * alpha);
    } else if (Y.near > 0) {
        float p = 0.5f + 0.5f * sinf((float)t * 4.0f);
        gfx_ring(fb, Y.x[Y.near], Y.y[Y.near] + dy, 13.0f + 2.0f * p, 1.3f, lamp,
                 (0.35f + 0.25f * p) * alpha);
    }
}
