/*
 * Havenby Lantern - the graphical UI: what is on each screen and what a tap
 * or a key does.
 *
 * It keeps no data of its own. Every answer goes to the scoring server
 * through backend.h. If the server is away (crashed, being replaced by the
 * watchman), the UI keeps the answer, shows that the lantern flickered, and
 * asks again with the same id on a later frame until it is answered.
 *
 * The screens are drawn fresh every frame from the current state
 * ("immediate mode"), which keeps this file short: a button is one function
 * call that both draws it and reports whether it was chosen.
 *
 * The wording of the questions is shortened to topic labels. A real
 * deployment must show the official wording of each questionnaire.
 */
#include "app.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "backend.h"
#include "rules.h"
#include "scene.h"
#include "idle.h"
#include "sound.h"
#include "yarn.h"

/* ------------------------------------------------------------ design --- */

#define INK    GFX_RGB(244, 237, 224) /* warm paper white                  */
#define LAMP   GFX_RGB(232, 184, 106) /* the window-light yellow           */
#define EMBER  GFX_RGB(217, 137, 74)
#define MIST   GFX_RGB(193, 207, 208) /* quiet blue-grey for calm facts    */

#define COL_X  560.0f                 /* left edge of the text column      */
#define COL_W  640.0f

enum { SCR_HOME, SCR_MOOD, SCR_WEEKLY, SCR_QUESTION, SCR_RESULT, SCR_LOOKBACK, SCR_YARN, SCR_PIANO };

/* the yarn board fills the text column */
#define BOARD_Y 214.0f
#define BOARD_H 372.0f

static gfx_font_t *F72, *F52, *F40, *FI30, *FI24, *S24, *S19, *S16, *SM13, *SL38;

static const char *PHQ9_TOPICS[9] = {
    "Little interest or pleasure in doing things",
    "Feeling down or hopeless",
    "Trouble with sleep",
    "Feeling tired or low on energy",
    "Changes in appetite",
    "Feeling bad about yourself",
    "Trouble concentrating",
    "Moving or speaking slowly, or being restless",
    "Thoughts of hurting yourself",
};

static const char *GAD7_TOPICS[7] = {
    "Feeling nervous or on edge",
    "Not being able to stop worrying",
    "Worrying too much about different things",
    "Trouble relaxing",
    "Being so restless it is hard to sit still",
    "Becoming easily annoyed",
    "Feeling afraid something awful might happen",
};

static const char *ANSWERS[4] = {
    "Not at all", "Several days", "More than half the days", "Nearly every day",
};

static const char *MOOD_NAMES[5] = { "Very low", "Low", "In between", "Okay", "Good" };

/* ------------------------------------------------------------- state --- */

#define MAX_WIDGETS 16

static struct {
    gfx_fb_t *fb;
    const app_input_t *in;
    double now, dt;

    int    screen, next, leaving;
    double t_enter, t_leave;
    float  alpha, dy; /* how far the current screen has faded in */

    int   focus, nwidgets, prev_nwidgets, hovered, moved, last_mx, last_my;
    float hot[MAX_WIDGETS];
    int   pointer_seen;

    float bright;

    int    link_up, was_down;
    double t_link_check, t_link_back;

    /* an answer on its way to the scoring server */
    int      sending, answered, send_scale, send_mood;
    uint64_t send_id;
    double   t_send, t_try;

    int     scale, q, q_next, pick; /* questionnaire in progress */
    int     yarn;                   /* ...taken with the yarn board */
    int     yarn_was_held, yarn_was_done;
    double  t_tap;                  /* last tap: where and when */
    float   tap_x, tap_y;
    int     tap_at_pointer;
    double  t_pick;
    uint8_t items[LANTERN_MAX_ITEMS];

    lmsg_reply_t res; /* what the result screen shows */
    int          res_scale;
    double       t_poll;

    lmsg_history_reply_t hist;
    int                  hist_ok;

    char   toast[200];
    double t_toast;

    /* the lantern at rest */
    double t_input;       /* last time anyone touched anything */
    double t_support;     /* when this session last showed the support page */
    float  idle_k;        /* 0 = in use ... 1 = resting */
    idle_mood_t idle_m;   /* the mood of the resting light (idle.h)      */
    float  ui;            /* how much of the page shows (1 - idle_k) */
} A;

static double idle_after = 45.0; /* seconds without a touch on the home page */

void app_set_idle_after(double seconds)
{
    idle_after = seconds > 1.0 ? seconds : 1.0;
}

static int idle_tour; /* demo aid: show each mood of the resting light in turn */

void app_set_idle_tour(int on)
{
    idle_tour = on;
}

static float ease(float t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

static void go(int screen)
{
    if (A.leaving) {
        return;
    }
    A.next = screen;
    A.leaving = 1;
    A.t_leave = A.now;
}

static void toast(const char *msg)
{
    snprintf(A.toast, sizeof(A.toast), "%s", msg);
    A.t_toast = A.now;
}

static void refresh_history(void)
{
    lmsg_history_reply_t h;
    if (be_history(&h) == BE_OK) {
        A.hist = h;
        A.hist_ok = 1;
    }
}

/* ----------------------------------------------------------- drawing --- */

static float txt(const gfx_font_t *f, float x, float y, const char *s,
                 uint32_t rgb, float a)
{
    return gfx_text(A.fb, f, x, y + A.dy, s, rgb, a * A.alpha, 0.0f);
}

/* Small capitals with open spacing: section labels. */
static float label(float x, float y, const char *s, uint32_t rgb, float a)
{
    char up[160];
    size_t i = 0;
    for (; s[i] != '\0' && i + 1 < sizeof(up); i++) {
        up[i] = (char)(((unsigned char)s[i] < 128) ? toupper((unsigned char)s[i]) : s[i]);
    }
    up[i] = '\0';
    return gfx_text(A.fb, SM13, x, y + A.dy, up, rgb, a * A.alpha, 2.3f);
}

static void txt_centre(const gfx_font_t *f, float cx, float y, const char *s,
                       uint32_t rgb, float a)
{
    txt(f, cx - gfx_text_width(f, s, 0.0f) * 0.5f, y, s, rgb, a);
}

static void txt_right(const gfx_font_t *f, float rx, float y, const char *s,
                      uint32_t rgb, float a)
{
    txt(f, rx - gfx_text_width(f, s, 0.0f), y, s, rgb, a);
}

/* Word-wrapped text. Returns the baseline after the last line. */
static float para(const gfx_font_t *f, float x, float y, float maxw, float lh,
                  const char *s, uint32_t rgb, float a)
{
    char line[256];
    size_t len = 0;
    line[0] = '\0';
    while (*s != '\0') {
        const char *e = s;
        while (*e != '\0' && *e != ' ') e++;
        size_t wl = (size_t)(e - s);
        if (wl > 120) {
            wl = 120; /* no word here is that long; this only bounds the copy */
        }
        /* try the word on the current line */
        size_t add = (len > 0 ? 1 : 0) + wl;
        if (len + add < sizeof(line)) {
            if (len > 0) line[len] = ' ';
            memcpy(line + len + (len > 0 ? 1 : 0), s, wl);
            line[len + add] = '\0';
        }
        if (len > 0 && (len + add >= sizeof(line) ||
                        gfx_text_width(f, line, 0.0f) > maxw)) {
            line[len] = '\0'; /* too wide: print without it, start a new line */
            txt(f, x, y, line, rgb, a);
            y += lh;
            memcpy(line, s, wl);
            line[wl] = '\0';
            len = wl;
        } else {
            len += add;
        }
        s = e;
        while (*s == ' ') s++;
    }
    if (len > 0) {
        txt(f, x, y, line, rgb, a);
        y += lh;
    }
    return y;
}

static void chevron(float x, float y, float a)
{
    gfx_line(A.fb, x - 4, y - 7 + A.dy, x + 3, y + A.dy, 1.8f, INK, a * A.alpha);
    gfx_line(A.fb, x + 3, y + A.dy, x - 4, y + 7 + A.dy, 1.8f, INK, a * A.alpha);
}

/* ----------------------------------------------------------- widgets --- */

/*
 * Registers a touch target. Returns 1 on the frame it is chosen (tap, Enter
 * while highlighted, or its shortcut key). *hot eases between 0 and 1 as the
 * highlight arrives and leaves.
 */
static int widget(float x, float y, float w, float h, int shortcut, float *hot)
{
    int idx = A.nwidgets < MAX_WIDGETS ? A.nwidgets : MAX_WIDGETS - 1;
    A.nwidgets++;
    y += A.dy;
    int inside = A.pointer_seen && (float)A.in->mx >= x && (float)A.in->mx < x + w &&
                 (float)A.in->my >= y && (float)A.in->my < y + h;
    if (inside) {
        A.hovered = idx;
        if (A.moved || A.in->pressed) {
            A.focus = idx;
        }
    }
    float target = (A.focus == idx) ? 1.0f : 0.0f;
    float step = (float)A.dt * 13.0f;
    A.hot[idx] += (target - A.hot[idx]) * (step > 1.0f ? 1.0f : step);
    *hot = A.hot[idx];
    if (A.leaving || A.sending || A.alpha < 0.6f) {
        return 0;
    }
    if (inside && A.in->pressed) {
        return 1;
    }
    if (A.focus == idx && (A.in->key == APP_KEY_ENTER || A.in->key == ' ')) {
        return 1;
    }
    return shortcut != 0 && A.in->key == shortcut;
}

static int card_h(float y, float h, const char *title, const char *sub, int shortcut)
{
    float hot, x = COL_X, w = COL_W;
    int chosen = widget(x, y, w, h, shortcut, &hot);
    float yy = y + A.dy;
    gfx_rrect_glow(A.fb, x, yy, w, h, 20, 16.0f, LAMP, 0.10f * hot * A.alpha);
    gfx_rrect(A.fb, x, yy, w, h, 20, INK, (0.045f + 0.035f * hot) * A.alpha);
    gfx_rrect(A.fb, x, yy, w, h, 20, LAMP, 0.07f * hot * A.alpha);
    gfx_rrect_stroke(A.fb, x, yy, w, h, 20, 1.0f, INK, 0.10f * (1.0f - hot) * A.alpha);
    gfx_rrect_stroke(A.fb, x, yy, w, h, 20, 1.2f, LAMP, 0.70f * hot * A.alpha);
    txt(S24, x + 30, y + h * 0.5f - 5.0f, title, INK, 0.96f);
    txt(S16, x + 30, y + h * 0.5f + 20.0f, sub, INK, 0.52f + 0.12f * hot);
    chevron(x + w - 36 + 4.0f * hot, y + h * 0.5f, 0.35f + 0.55f * hot);
    if (chosen) {
        sound_select();
    }
    return chosen;
}

static int card(float y, const char *title, const char *sub, int shortcut)
{
    return card_h(y, 84.0f, title, sub, shortcut);
}

static int pill(float x, float y, float w, const char *text, int shortcut)
{
    float hot, h = 52.0f;
    int chosen = widget(x, y, w, h, shortcut, &hot);
    float yy = y + A.dy;
    gfx_rrect_glow(A.fb, x, yy, w, h, h / 2, 14.0f, LAMP, 0.10f * hot * A.alpha);
    gfx_rrect(A.fb, x, yy, w, h, h / 2, LAMP, (0.13f + 0.12f * hot) * A.alpha);
    gfx_rrect_stroke(A.fb, x, yy, w, h, h / 2, 1.2f, LAMP, (0.55f + 0.40f * hot) * A.alpha);
    txt_centre(S19, x + w * 0.5f, y + 33, text, INK, 0.96f);
    if (chosen) {
        sound_select();
    }
    return chosen;
}

static int back_link(const char *text)
{
    float hot, x = COL_X, y = 92.0f;
    float w = 34.0f + gfx_text_width(S16, text, 0.0f) + 16.0f;
    int chosen = widget(x - 10, y, w, 36, APP_KEY_ESC, &hot);
    float a = 0.50f + 0.45f * hot, my = y + 18 + A.dy, ax = x - 3.0f * hot;
    gfx_line(A.fb, ax, my, ax + 16, my, 1.6f, INK, a * A.alpha);
    gfx_line(A.fb, ax, my, ax + 6, my - 5.5f, 1.6f, INK, a * A.alpha);
    gfx_line(A.fb, ax, my, ax + 6, my + 5.5f, 1.6f, INK, a * A.alpha);
    txt(S16, x + 28, y + 23.5f, text, INK, a);
    if (chosen) {
        sound_select();
    }
    return chosen || (A.in->key == APP_KEY_BACKSPACE && !A.leaving && !A.sending);
}

/* ------------------------------------------------------------ chrome --- */

static void chrome(void)
{
    float ui = A.link_up ? A.ui : 1.0f; /* a lost link always shows */
    gfx_text(A.fb, SM13, 64, 58, "HAVENBY LANTERN", INK, 0.46f * A.ui, 3.0f);

    const char *text = "Night watch on";
    uint32_t dot = LAMP;
    float pulse = 0.5f + 0.5f * sinf((float)A.now * 1.6f);
    float ta = 0.60f;
    if (!A.link_up) {
        text = "Reconnecting\xE2\x80\xA6";
        dot = EMBER;
        pulse = 0.5f + 0.5f * sinf((float)A.now * 7.0f);
        ta = 0.85f;
    } else if (A.was_down && A.now - A.t_link_back < 3.5) {
        text = "Back. Nothing was lost.";
        ta = 0.90f;
    }
    float w = gfx_text_width(S16, text, 0.0f);
    float x = COL_X + COL_W - w;
    gfx_text(A.fb, S16, x, 59, text, INK, ta * ui, 0.0f);
    gfx_light(A.fb, x - 16, 54, 13, dot, (0.16f + 0.20f * pulse) * ui);
    gfx_disc(A.fb, x - 16, 54, 3.6f, dot, (0.75f + 0.25f * pulse) * ui);
}

/* ------------------------------------------------------------ screens --- */

static void head(const char *eyebrow, const char *title, const char *sub)
{
    label(COL_X + 2, 172, eyebrow, LAMP, 0.92f);
    txt(F72, COL_X - 3, 248, title, INK, 1.0f);
    if (sub != NULL) {
        txt(FI30, COL_X, 296, sub, INK, 0.66f);
    }
}

/* --------------------------------------------------------- mood piano --- */

/*
 * "A little music": twelve moods, each with a short figure of four notes.
 * The person touches eight of them, in any order and as often as they like,
 * and the lantern makes a tune out of it: brighter moods lean it towards a
 * major key, darker ones towards a minor key, livelier ones make it faster.
 * Nothing is scored and nothing is kept.
 */
#define PIANO_TOUCHES 8
#define PIANO_MAXNOTES 160

typedef struct {
    const char *name, *image, *noun;
    float bright, lively;  /* -1..1 and 0..1 */
    int   step[4];         /* scale steps above the chord's root */
    int   rhythm;          /* index into RHYTHMS */
} mood_key_t;

static const float RHYTHMS[5][4] = { /* beats; each row adds up to four */
    { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.5f, 0.5f, 1.0f, 1.0f }, { 0.5f, 0.5f, 1.0f, 2.0f },
    { 2.0f, 0.5f, 0.5f, 1.0f }, { 1.0f, 0.5f, 0.5f, 2.0f },
};

static const mood_key_t MOODS[12] = {
    { "Calm",    "still water",            "calm",         0.6f, 0.20f, { 0, 2, 4, 2 }, 0 },
    { "Bright",  "light on its feet",      "brightness",   0.9f, 0.90f, { 4, 5, 7, 9 }, 2 },
    { "Lonely",  "an empty room",          "loneliness",  -0.8f, 0.15f, { 4, 2, 1, 0 }, 3 },
    { "Tender",  "a gentle hand",   "tenderness",   0.5f, 0.30f, { 2, 4, 3, 2 }, 1 },
    { "Anxious", "a tangled thread",       "worry",       -0.5f, 0.85f, { 0, 1, 0, -1 }, 2 },
    { "Longing", "a far-off letter", "longing",     -0.6f, 0.30f, { 0, 4, 5, 4 }, 3 },
    { "Hurt",    "a lump in the throat",   "hurt",        -0.7f, 0.35f, { 2, 1, 1, 0 }, 4 },
    { "Safe",    "warm blankets",          "safety",       0.8f, 0.25f, { 0, 2, 4, 7 }, 0 },
    { "Angry",   "fire under the floor",   "anger",       -0.4f, 1.00f, { 0, 0, 2, -2 }, 2 },
    { "Lost",    "fog on the road",        "feeling lost", -0.3f, 0.40f, { 1, 3, 2, 5 }, 1 },
    { "Hopeful", "light under the door",   "hope",         0.7f, 0.60f, { 0, 2, 4, 5 }, 4 },
    { "Drowsy",  "an afternoon nap",       "drowsiness",   0.2f, 0.05f, { 4, 3, 2, 0 }, 3 },
};

typedef struct {
    float at, len; /* beats */
    int   midi, track; /* track: 0 melody, 1 harmony, 2 bass */
    float level;
} pnote_t;

static struct {
    int     n, pick[PIANO_TOUCHES];
    int     made;                 /* the tune exists */
    int     minor, tonic;         /* key */
    float   bpm, beats;
    const char *key_name;
    pnote_t note[PIANO_MAXNOTES];
    int     nn, lo, hi;           /* count, lowest and highest pitch */
    int     playing, raw, next;   /* raw: only the touches, as touched */
    double  t0;
    float   lit[12];              /* how recently each mood key sounded */
    char    line[3][120];         /* a few words about the tune */
} P;

static const int MAJOR[7] = { 0, 2, 4, 5, 7, 9, 11 }, MINOR[7] = { 0, 2, 3, 5, 7, 8, 10 };

/* A scale step (may be negative or above 6) as semitones above the tonic. */
static int scale(int minor, int step)
{
    int oct = step >= 0 ? step / 7 : -((6 - step) / 7);
    int in = step - oct * 7;
    return oct * 12 + (minor ? MINOR[in] : MAJOR[in]);
}

static void piano_reset(void)
{
    memset(&P, 0, sizeof(P));
}

static void piano_add(float at, float len, int midi, int track, float level)
{
    if (P.nn < PIANO_MAXNOTES) {
        pnote_t *n = &P.note[P.nn++];
        n->at = at;
        n->len = len;
        n->midi = midi;
        n->track = track;
        n->level = level;
        if (P.nn == 1 || midi < P.lo) P.lo = midi;
        if (P.nn == 1 || midi > P.hi) P.hi = midi;
    }
}

static int by_start(const void *a, const void *b)
{
    float d = ((const pnote_t *)a)->at - ((const pnote_t *)b)->at;
    return d < 0 ? -1 : (d > 0 ? 1 : 0);
}

/* Turn the eight touches into a tune: a bar per touch, over a simple round of chords. */
static void piano_compose(void)
{
    static const int ROUND_MAJOR[8] = { 0, 5, 3, 4, 0, 5, 3, 4 }; /* I vi IV V */
    static const int ROUND_MINOR[8] = { 0, 5, 2, 6, 0, 5, 3, 4 }; /* i VI III VII, i VI iv v */
    float bright = 0.0f, lively = 0.0f;
    int count[12] = { 0 }, most = P.pick[0];

    for (int i = 0; i < P.n; i++) {
        bright += MOODS[P.pick[i]].bright;
        lively += MOODS[P.pick[i]].lively;
        if (++count[P.pick[i]] > count[most]) {
            most = P.pick[i];
        }
    }
    bright /= (float)P.n;
    lively /= (float)P.n;
    if (bright > 0.30f) {
        P.minor = 0, P.tonic = 60, P.key_name = "C major";
    } else if (bright > -0.12f) {
        P.minor = 0, P.tonic = 65, P.key_name = "F major";
    } else {
        P.minor = 1, P.tonic = 57, P.key_name = "A minor";
    }
    P.bpm = 66.0f + 44.0f * lively;
    P.nn = 0;

    for (int bar = 0; bar < P.n; bar++) {
        const mood_key_t *m = &MOODS[P.pick[bar]];
        int root = (P.minor ? ROUND_MINOR : ROUND_MAJOR)[bar % 8];
        float at = (float)bar * 4.0f;
        /* the melody: the mood's figure, moved to sit on this bar's chord */
        float t = at;
        for (int k = 0; k < 4; k++) {
            int step = root + m->step[k];
            if (step > 9) step -= 7;
            piano_add(t, RHYTHMS[m->rhythm][k], P.tonic + 12 + scale(P.minor, step), 0,
                      k == 0 ? 0.62f : 0.50f);
            t += RHYTHMS[m->rhythm][k];
        }
        /* under it: the chord's root low down, and its third and fifth, softly */
        piano_add(at, 4.0f, P.tonic - 12 + scale(P.minor, root), 2, 0.42f);
        piano_add(at + 2.0f, 2.0f, P.tonic - 12 + scale(P.minor, root + 4), 2, 0.26f);
        piano_add(at + 1.0f, 1.0f, P.tonic + scale(P.minor, root + 2), 1, 0.20f);
        piano_add(at + 3.0f, 1.0f, P.tonic + scale(P.minor, root + 4), 1, 0.20f);
    }
    /* a last bar that comes home */
    float end = (float)P.n * 4.0f;
    piano_add(end, 4.0f, P.tonic - 12, 2, 0.44f);
    piano_add(end, 4.0f, P.tonic + scale(P.minor, 2), 1, 0.24f);
    piano_add(end + 0.5f, 3.5f, P.tonic + scale(P.minor, 4), 1, 0.24f);
    piano_add(end + 1.0f, 3.0f, P.tonic + 12, 0, 0.58f);
    P.beats = end + 4.0f;
    qsort(P.note, (size_t)P.nn, sizeof(pnote_t), by_start);

    const char *first = MOODS[P.pick[0]].noun, *last = MOODS[P.pick[P.n - 1]].noun;
    snprintf(P.line[0], sizeof(P.line[0]), "It begins with %s.", first);
    if (count[most] > 1) {
        const char *w = MOODS[most].noun;
        snprintf(P.line[1], sizeof(P.line[1]), "%c%s keeps coming back.", toupper((unsigned char)w[0]), w + 1);
    } else {
        snprintf(P.line[1], sizeof(P.line[1]), "No two bars feel the same.");
    }
    snprintf(P.line[2], sizeof(P.line[2]), "It ends on %s, and the door closes softly.", last);
    P.made = 1;
}

static void piano_play(int raw)
{
    P.playing = 1;
    P.raw = raw;
    P.next = 0;
    P.t0 = A.now + 0.15;
}

/* Hand the synthesizer every note that falls due within the next moment. */
static void piano_run(void)
{
    if (!P.playing) {
        return;
    }
    float spb = 60.0f / P.bpm;
    double ahead = A.now + 0.12;
    if (P.raw) { /* only the touches, one figure after another */
        while (P.next < P.n * 4) {
            double due = P.t0 + (double)P.next * 0.20 + (double)(P.next / 4) * 0.25;
            if (due > ahead) break;
            const mood_key_t *m = &MOODS[P.pick[P.next / 4]];
            int minor = m->bright < 0.0f;
            sound_key((minor ? 69 : 72) + scale(minor, m->step[P.next % 4]), 0.55f,
                      (float)(due - A.now));
            P.lit[P.pick[P.next / 4]] = 1.0f;
            A.t_tap = A.now;
            A.tap_at_pointer = 0;
            P.next++;
        }
        if (P.next >= P.n * 4 && A.now > P.t0 + (double)P.n * 1.05 + 1.0) {
            P.playing = 0;
        }
        return;
    }
    while (P.next < P.nn) {
        const pnote_t *n = &P.note[P.next];
        double due = P.t0 + (double)(n->at * spb);
        if (due > ahead) break;
        sound_key(n->midi, n->level, (float)(due - A.now > 0.0 ? due - A.now : 0.0));
        if (n->track == 0) {
            A.t_tap = A.now; /* the flame keeps time with the melody */
            A.tap_at_pointer = 0;
        }
        P.next++;
    }
    if (A.now > P.t0 + (double)(P.beats * spb) + 1.5) {
        P.playing = 0;
    }
}

static void piano_roll(float x, float y, float w, float h)
{
    static const uint32_t TRACK[3] = { GFX_RGB(240, 196, 120), GFX_RGB(160, 140, 232),
                                       GFX_RGB(170, 196, 204) };
    float yy = y + A.dy, span = (float)(P.hi - P.lo + 1);
    gfx_rrect(A.fb, x, yy, w, h, 18, INK, 0.035f * A.alpha);
    gfx_rrect_stroke(A.fb, x, yy, w, h, 18, 1.0f, INK, 0.09f * A.alpha);
    float pad = 18.0f, rw = w - 2 * pad, rh = h - 2 * pad;
    float spb = 60.0f / P.bpm;
    float head = (P.playing && !P.raw) ? (float)((A.now - P.t0) / (double)spb) : -1.0f;
    for (int bar = 1; bar <= P.n; bar++) {
        float bx = x + pad + rw * (float)bar * 4.0f / P.beats;
        gfx_rrect(A.fb, bx, yy + pad, 1, rh, 0, INK, 0.06f * A.alpha);
    }
    for (int i = 0; i < P.nn; i++) {
        const pnote_t *n = &P.note[i];
        float nx = x + pad + rw * n->at / P.beats;
        float nw = rw * n->len / P.beats - 3.0f;
        float ny = yy + pad + rh * (1.0f - ((float)(n->midi - P.lo) + 0.5f) / span);
        float thick = n->track == 0 ? 7.0f : 5.0f;
        int sounding = head >= n->at && head < n->at + n->len;
        float a = (n->track == 0 ? 0.90f : 0.55f) + (sounding ? 0.10f : 0.0f);
        if (nw < thick) nw = thick;
        if (sounding) {
            gfx_light(A.fb, nx + nw * 0.5f, ny, 22, TRACK[n->track], 0.30f * A.alpha);
        }
        gfx_rrect(A.fb, nx, ny - thick * 0.5f, nw, thick, thick * 0.5f, TRACK[n->track],
                  a * A.alpha);
    }
    if (head >= 0.0f && head <= P.beats) {
        float hx = x + pad + rw * head / P.beats;
        gfx_rrect(A.fb, hx, yy + 8, 1.5f, h - 16, 0.75f, INK, 0.55f * A.alpha);
    }
}

static void screen_piano(void)
{
    char buf[120];
    if (back_link("Back")) {
        P.playing = 0;
        go(SCR_HOME);
    }
    piano_run();
    for (int i = 0; i < 12; i++) {
        float k = (float)A.dt * 2.6f;
        P.lit[i] -= P.lit[i] * (k > 1.0f ? 1.0f : k);
    }

    if (!P.made) {
        snprintf(buf, sizeof(buf), "A little music  \xC2\xB7  %d of %d", P.n, PIANO_TOUCHES);
        label(COL_X + 2, 172, buf, LAMP, 0.92f);
        txt(F40, COL_X - 1, 222, "Touch how it is, right now.", INK, 1.0f);
        txt(S16, COL_X + 1, 250,
            "Eight touches, any mood, as often as you like. No right or wrong, and no score.",
            INK, 0.52f);
        for (int i = 0; i < 12; i++) {
            float hot, w = 151.0f, h = 84.0f;
            float x = COL_X + (float)(i % 4) * (w + 12.0f), y = 280.0f + (float)(i / 4) * (h + 12.0f);
            int chosen = widget(x, y, w, h, 0, &hot);
            float lit = P.lit[i], yy = y + A.dy;
            gfx_rrect_glow(A.fb, x, yy, w, h, 16, 16.0f, LAMP, (0.09f * hot + 0.16f * lit) * A.alpha);
            gfx_rrect(A.fb, x, yy, w, h, 16, INK, (0.045f + 0.03f * hot) * A.alpha);
            gfx_rrect(A.fb, x, yy, w, h, 16, LAMP, (0.07f * hot + 0.26f * lit) * A.alpha);
            gfx_rrect_stroke(A.fb, x, yy, w, h, 16, 1.0f, INK, 0.10f * (1.0f - hot) * A.alpha);
            gfx_rrect_stroke(A.fb, x, yy, w, h, 16, 1.2f, LAMP, (0.70f * hot + 0.30f * lit) * A.alpha);
            txt(S19, x + 16, y + 36, MOODS[i].name, INK, 0.95f);
            txt(S16, x + 16, y + 60, MOODS[i].image, INK, 0.46f + 0.14f * hot);
            if (chosen && P.n < PIANO_TOUCHES) {
                /* hear the figure at once, in a plain major or minor */
                int minor = MOODS[i].bright < 0.0f;
                for (int k = 0; k < 4; k++) {
                    sound_key((minor ? 69 : 72) + scale(minor, MOODS[i].step[k]), 0.55f,
                              (float)k * 0.17f);
                }
                P.lit[i] = 1.0f;
                P.pick[P.n++] = i;
                A.t_pick = A.now;
            }
        }
        /* eight small lights fill up */
        for (int i = 0; i < PIANO_TOUCHES; i++) {
            float cx = COL_X + 12.0f + (float)i * 26.0f, cy = 588.0f + A.dy;
            if (i < P.n) {
                gfx_light(A.fb, cx, cy, 14, LAMP, 0.28f * A.alpha);
                gfx_disc(A.fb, cx, cy, 5.0f, LAMP, A.alpha);
            } else {
                gfx_ring(A.fb, cx, cy, 4.5f, 1.2f, INK, 0.28f * A.alpha);
            }
        }
        if (P.n == PIANO_TOUCHES && A.now - A.t_pick > 1.0 && !A.leaving) {
            piano_compose();
            piano_play(0);
            sound_touch();
            A.t_enter = A.now; /* the page turns in place */
        }
        txt(S16, COL_X + 2, 706, "Nothing here is scored or kept. It is only for now.", INK, 0.40f);
        return;
    }

    snprintf(buf, sizeof(buf), "Your tune  \xC2\xB7  %s  \xC2\xB7  %d beats a minute", P.key_name,
             (int)(P.bpm + 0.5f));
    label(COL_X + 2, 172, buf, LAMP, 0.92f);
    txt(F40, COL_X - 1, 222, "This is how it sounds.", INK, 1.0f);
    piano_roll(COL_X, 246, COL_W, 214);
    txt(S16, COL_X + 2, 484, "Gold is the tune, violet the harmony, blue-grey the bass.", INK, 0.42f);
    txt(FI24, COL_X, 524, P.line[0], INK, 0.78f);
    txt(FI24, COL_X, 554, P.line[1], INK, 0.78f);
    txt(FI24, COL_X, 584, P.line[2], INK, 0.78f);
    if (pill(COL_X, 614, 150, P.playing && !P.raw ? "Stop" : "Play it", 'p')) {
        if (P.playing && !P.raw) {
            P.playing = 0;
        } else {
            piano_play(0);
        }
    }
    if (pill(COL_X + 164, 614, 226, "Only my eight touches", 'o')) {
        piano_play(1);
    }
    if (pill(COL_X + 404, 614, 160, "Start again", 'n')) {
        piano_reset();
        A.t_enter = A.now;
    }
    txt(S16, COL_X + 2, 706, "Nothing here is scored or kept. It is only for now.", INK, 0.40f);
}

static void screen_home(void)
{
    char day[64] = "A light that stays on";
    time_t t = time(NULL);
    struct tm tmv;
    if (localtime_r(&t, &tmv) != NULL && tmv.tm_year + 1900 >= 2026) {
        static const char *WD[7] = { "Sunday", "Monday", "Tuesday", "Wednesday",
                                     "Thursday", "Friday", "Saturday" };
        static const char *MO[12] = { "January", "February", "March", "April",
                                      "May", "June", "July", "August", "September",
                                      "October", "November", "December" };
        snprintf(day, sizeof(day), "%s  \xC2\xB7  %d %s", WD[tmv.tm_wday],
                 tmv.tm_mday, MO[tmv.tm_mon]);
    }
    head(day, "Welcome back.", "The light is still on.");

    /* with sound there is a fourth thing to do, so the cards sit closer */
    int music = sound_on();
    float h = music ? 70.0f : 84.0f, step = music ? 81.0f : 98.0f, y = music ? 338.0f : 352.0f;
    if (card_h(y, h, "How is today?", "A ten-second check-in", '1')) {
        go(SCR_MOOD);
    }
    if (card_h(y + step, h, "Weekly reflection",
               "A few short questions about the past two weeks", '2')) {
        go(SCR_WEEKLY);
    }
    if (card_h(y + 2 * step, h, "Look back", "Your recent days, kept only on this device", '3')) {
        go(SCR_LOOKBACK);
    }
    if (music && card_h(y + 3 * step, h, "A little music",
                        "Touch how it is right now and hear it as a tune", '4')) {
        piano_reset();
        go(SCR_PIANO);
    }
    txt(S16, COL_X + 2, 706,
        "Works offline  \xC2\xB7  Keeps totals, never your answers  \xC2\xB7  Not a diagnosis",
        INK, 0.40f);
}

static float mood_light(int mood) /* 1..5 -> lantern brightness */
{
    static const float L[5] = { 0.30f, 0.46f, 0.64f, 0.82f, 1.02f };
    return L[mood - 1];
}

static void mood_orb(float cx, float cy, int mood, float hot, float chosen)
{
    float b = (float)(mood - 1) / 4.0f; /* 0 dim .. 1 bright */
    float r = 33.0f + 3.0f * hot;
    float a = A.alpha;
    cy += A.dy;
    gfx_light(A.fb, cx, cy, r * (2.0f + 1.5f * b + 0.5f * hot), LAMP,
              (0.10f + 0.34f * b + 0.10f * hot) * a);
    uint32_t edge = GFX_RGB(70 + (int)(150 * b), 44 + (int)(96 * b), 40 + (int)(26 * b));
    uint32_t core = GFX_RGB(120 + (int)(135 * b), 76 + (int)(156 * b), 56 + (int)(124 * b));
    gfx_orb(A.fb, cx, cy, r, core, edge, a);
    gfx_ring(A.fb, cx, cy, r + 8.0f + 3.0f * chosen, 1.4f, LAMP,
             (0.85f * hot + 0.15f * chosen) * a);
}

static void screen_mood(void)
{
    if (back_link("Back")) {
        go(SCR_HOME);
    }
    head("Daily check-in", "How is today?", "Choose the light that feels closest.");

    for (int m = 1; m <= 5; m++) {
        float cx = COL_X + 64.0f + (float)(m - 1) * 128.0f, cy = 432.0f, hot;
        int chosen = widget(cx - 56, cy - 60, 112, 160, '0' + m, &hot);
        int mine = A.sending && A.send_mood == m;
        mood_orb(cx, cy, m, mine ? 1.0f : hot,
                 mine ? 0.5f + 0.5f * sinf((float)(A.now - A.t_send) * 6.0f) : 0.0f);
        txt_centre(S16, cx, 512, MOOD_NAMES[m - 1], INK, 0.50f + 0.45f * hot);
        if (chosen) {
            sound_light(m);
            A.sending = 1;
            A.send_scale = 0;
            A.send_mood = m;
            A.send_id = be_new_id();
            A.t_send = A.now;
            A.t_try = 0.0;
        }
    }
    txt(S16, COL_X + 2, 600, "Tap a light, or press 1 to 5.", INK, 0.38f);
}

static void start_scale(int scale, int with_yarn)
{
    A.scale = scale;
    A.yarn = with_yarn;
    A.q_next = 0;
    A.pick = -1;
    memset(A.items, 0, sizeof(A.items));
    go(with_yarn ? SCR_YARN : SCR_QUESTION);
}

static void screen_weekly(void)
{
    if (back_link("Back")) {
        go(SCR_HOME);
    }
    head("Weekly reflection", "A few questions", "About the past two weeks. Take either, or both.");
    if (card(352, "Mood", "Nine short questions  \xC2\xB7  PHQ-9", '1')) {
        start_scale(LSCALE_PHQ9, 0);
    }
    if (card(450, "Worry", "Seven short questions  \xC2\xB7  GAD-7", '2')) {
        start_scale(LSCALE_GAD7, 0);
    }
    if (card(548, "Worry, with yarn",
             "The same seven questions, with something for your hands", '3')) {
        start_scale(LSCALE_GAD7, 1);
    }
    para(S16, COL_X + 2, 676, COL_W - 40, 24,
         "This build shows each question as a short topic label. A real "
         "deployment must show the official wording of each questionnaire.",
         INK, 0.38f);
}

static void screen_question(void)
{
    int n = lrules_item_count(A.scale);
    const char **topics = (A.scale == LSCALE_PHQ9) ? PHQ9_TOPICS : GAD7_TOPICS;
    char buf[96];

    if (A.yarn) {
        if (back_link("Back to the yarn")) {
            A.q_next = A.q;
            go(SCR_YARN);
        }
    } else if (back_link(A.q > 0 ? "Previous question" : "Back")) {
        if (A.q > 0) {
            A.q_next = A.q - 1;
            A.pick = -1;
            go(SCR_QUESTION);
        } else {
            go(SCR_WEEKLY);
        }
    }
    snprintf(buf, sizeof(buf), "%s  \xC2\xB7  %d of %d",
             A.scale == LSCALE_PHQ9 ? "Mood" : (A.yarn ? "Worry, with yarn" : "Worry"),
             A.q + 1, n);
    label(COL_X + 2, 172, buf, LAMP, 0.92f);

    /* progress: a thin line of light. It is not part of the page turn. */
    float done = ((float)A.q + (A.pick >= 0 ? 1.0f : 0.0f)) / (float)n;
    gfx_rrect(A.fb, COL_X, 190, COL_W, 3, 1.5f, INK, 0.10f);
    gfx_rrect(A.fb, COL_X, 190, COL_W * done, 3, 1.5f, LAMP, 0.90f);
    gfx_light(A.fb, COL_X + COL_W * done, 191.5f, 12, LAMP, 0.35f);

    txt(S19, COL_X + 1, 244, "Over the last two weeks, how often have you been bothered by",
        INK, 0.58f);
    para(F40, COL_X - 1, 296, COL_W, 46, topics[A.q], INK, 1.0f);

    for (int v = 0; v < 4; v++) {
        float hot, x = COL_X, y = 396.0f + (float)v * 68.0f, w = COL_W, h = 56.0f;
        int chosen = widget(x, y, w, h, '0' + v, &hot);
        float sel = (A.pick == v) ? 1.0f : 0.0f, yy = y + A.dy;
        gfx_rrect_glow(A.fb, x, yy, w, h, 16, 14.0f, LAMP, (0.09f * hot + 0.10f * sel) * A.alpha);
        gfx_rrect(A.fb, x, yy, w, h, 16, INK, (0.045f + 0.03f * hot) * A.alpha);
        gfx_rrect(A.fb, x, yy, w, h, 16, LAMP, (0.07f * hot + 0.20f * sel) * A.alpha);
        gfx_rrect_stroke(A.fb, x, yy, w, h, 16, 1.0f, INK, 0.10f * (1.0f - hot) * A.alpha);
        gfx_rrect_stroke(A.fb, x, yy, w, h, 16, 1.2f, LAMP,
                         (0.70f * hot + 0.30f * sel) * A.alpha);
        txt(S19, x + 26, y + 35, ANSWERS[v], INK, 0.94f);
        snprintf(buf, sizeof(buf), "%d", v);
        txt_right(S16, x + w - 26, y + 34, buf, INK, 0.30f + 0.3f * hot);
        if (chosen && A.pick < 0) {
            sound_select();
            A.pick = v;
            A.t_pick = A.now;
            A.items[A.q] = (uint8_t)v;
        }
    }

    /* a short beat so the person sees what they chose, then move on */
    if (A.pick >= 0 && !A.leaving && !A.sending && A.now - A.t_pick > 0.26) {
        if (A.q + 1 < n) {
            A.q_next = A.q + 1;
            go(A.yarn ? SCR_YARN : SCR_QUESTION);
        } else {
            A.sending = 1;
            A.send_scale = A.scale;
            A.send_id = be_new_id();
            A.t_send = A.now;
            A.t_try = 0.0;
        }
    }
}

static void screen_yarn(void)
{
    int n = lrules_item_count(A.scale);
    char buf[96];

    if (back_link(A.q > 0 ? "Previous question" : "Back")) {
        if (A.q > 0) {
            A.q_next = A.q - 1;
            go(SCR_QUESTION);
        } else {
            go(SCR_WEEKLY);
        }
    }
    snprintf(buf, sizeof(buf), "Worry, with yarn  \xC2\xB7  %d of %d", A.q + 1, n);
    label(COL_X + 2, 172, buf, LAMP, 0.92f);
    float done = (float)A.q / (float)n;
    gfx_rrect(A.fb, COL_X, 190, COL_W, 3, 1.5f, INK, 0.10f);
    gfx_rrect(A.fb, COL_X, 190, COL_W * done, 3, 1.5f, LAMP, 0.90f);
    gfx_light(A.fb, COL_X + COL_W * done, 191.5f, 12, LAMP, 0.35f);

    /* the board takes the pointer directly; it is not a button */
    int live = !A.leaving && A.alpha > 0.6f;
    yarn_update(A.dt, live && A.pointer_seen, (float)A.in->mx, (float)A.in->my - A.dy,
                live && A.in->down, live && A.in->pressed);
    yarn_draw(A.fb, A.alpha, A.dy, A.now);
    if (yarn_held() && !A.yarn_was_held) {
        sound_touch();
    }
    if (yarn_done() && !A.yarn_was_done) {
        sound_chime();
    }
    A.yarn_was_held = yarn_held();
    A.yarn_was_done = yarn_done();

    if (yarn_done()) {
        float a = ease(yarn_done_age() / 0.4f);
        txt(FI30, COL_X + 2, 636, "There. Nicely done.", INK, 0.90f * a);
        if (yarn_done_age() > 1.3f && !A.leaving) {
            A.q_next = A.q;
            go(SCR_QUESTION);
        }
    } else {
        if (pill(COL_X, 606, 176, "Let it settle", 's')) {
            yarn_settle();
        }
        if (pill(COL_X + 192, 606, 176, "Skip the yarn", 'k')) {
            A.q_next = A.q;
            go(SCR_QUESTION);
        }
        txt_right(FI24, COL_X + COL_W - 2, 630, yarn_shape_name(A.q), INK, 0.70f);
        txt_right(S16, COL_X + COL_W - 2, 654, "Drag the yarn onto the faint line.", INK, 0.42f);
    }
}

static void resource_row(float y, const char *number, const char *who, const char *note)
{
    txt(SL38, COL_X - 1, y + 2, number, LAMP, 1.0f); /* plain figures, easy to read */
    txt(S19, COL_X + 122, y - 11, who, INK, 0.94f);
    txt(S16, COL_X + 122, y + 12, note, INK, 0.50f);
}

static void screen_result(void)
{
    const lmsg_reply_t *r = &A.res;
    char eyebrow[120];

    if (A.res_scale != 0 && r->level >= LLEVEL_SUPPORT) {
        /* the total, without a clinical label: this page is for comfort */
        snprintf(eyebrow, sizeof(eyebrow), "%s  \xC2\xB7  total %u",
                 lrules_scale_name(A.res_scale), (unsigned)r->total);
    } else if (A.res_scale != 0) {
        snprintf(eyebrow, sizeof(eyebrow), "%s  \xC2\xB7  total %u  \xC2\xB7  %s",
                 lrules_scale_name(A.res_scale), (unsigned)r->total,
                 lrules_band_name(A.res_scale, r->band));
    } else {
        snprintf(eyebrow, sizeof(eyebrow), "Today  \xC2\xB7  kept");
    }

    if (r->level >= LLEVEL_SUPPORT) {
        if (back_link("Home")) {
            go(SCR_HOME);
        }
        label(COL_X + 2, 172, eyebrow, LAMP, 0.92f);
        txt(F52, COL_X - 2, 228, "You do not have to", INK, 1.0f);
        txt(F52, COL_X - 2, 282, "carry this alone.", INK, 1.0f);
        txt(FI24, COL_X, 322, "Thank you for being honest. That took courage.", INK, 0.66f);

        resource_row(388, "1925", "Mental health support line", "Taiwan  \xC2\xB7  24 hours");
        resource_row(450, "1995", "Lifeline", "Taiwan");
        resource_row(512, "1980", "Teacher Chang counselling line", "Taiwan");

        /* the caregiver line: calm, factual, and it updates by itself */
        float y = 548.0f, yy = y + A.dy;
        gfx_rrect(A.fb, COL_X, yy, COL_W, 58, 16, INK, 0.05f * A.alpha);
        gfx_rrect_stroke(A.fb, COL_X, yy, COL_W, 58, 16, 1.0f, MIST, 0.18f * A.alpha);
        if (r->alert_state == LALERT_DELIVERED) {
            char lat[64] = "confirmed";
            if (r->latency_us != 0) {
                snprintf(lat, sizeof(lat), "confirmed in %u.%u ms",
                         (unsigned)(r->latency_us / 1000u),
                         (unsigned)((r->latency_us % 1000u) / 100u));
            }
            gfx_light(A.fb, COL_X + 28, yy + 29, 13, MIST, 0.22f * A.alpha);
            gfx_disc(A.fb, COL_X + 28, yy + 29, 4.0f, MIST, A.alpha);
            txt(S19, COL_X + 48, y + 36, "A caregiver has been told.", INK, 0.94f);
            txt_right(S16, COL_X + COL_W - 24, y + 35, lat, MIST, 0.85f);
        } else {
            float p = 0.5f + 0.5f * sinf((float)A.now * 5.0f);
            gfx_light(A.fb, COL_X + 28, yy + 29, 13, EMBER, (0.15f + 0.2f * p) * A.alpha);
            gfx_disc(A.fb, COL_X + 28, yy + 29, 4.0f, EMBER, (0.6f + 0.4f * p) * A.alpha);
            txt(S19, COL_X + 48, y + 36,
                "A caregiver will be told. The lantern keeps trying.", INK, 0.94f);
        }
        txt(S16, COL_X + 2, 646, "If you are in immediate danger, call your local emergency number.",
            INK, 0.62f);
        txt(S16, COL_X + 2, 706, "A prompt for reflection and support. Not a diagnosis.", INK, 0.40f);
        return;
    }

    if (r->level == LLEVEL_CARE) {
        label(COL_X + 2, 172, A.res_scale ? eyebrow : "A gentle note", LAMP, 0.92f);
        txt(F52, COL_X - 2, 240, "Thank you for telling", INK, 1.0f);
        txt(F52, COL_X - 2, 294, "the lantern.", INK, 1.0f);
        float y = para(S19, COL_X + 1, 348, COL_W - 60, 30,
                       "It has noticed that things have been heavier lately. Be gentle "
                       "with yourself today. Talking to someone you trust can help.",
                       INK, 0.80f);
        char why[120];
        snprintf(why, sizeof(why), "Why this note: %s.", lrules_reason_text(r->reason));
        txt(S16, COL_X + 2, y + 10, why, INK, 0.46f);
        if (pill(COL_X, y + 44, 170, "Done", APP_KEY_ESC)) {
            go(SCR_HOME);
        }
    } else {
        head(eyebrow, "Thank you.", "The lantern is lit for today.");
        txt(S19, COL_X + 1, 352, "Come back tomorrow. It will be here.", INK, 0.70f);
        if (pill(COL_X, 398, 170, "Done", APP_KEY_ESC)) {
            go(SCR_HOME);
        }
    }
    txt(S16, COL_X + 2, 706, "A prompt for reflection and support. Not a diagnosis.", INK, 0.40f);
}

static void bars(float x, float y, const char *name, const uint16_t *v, int n, int max)
{
    char buf[48];
    label(x, y, name, INK, 0.50f);
    float base = y + 96.0f + A.dy;
    gfx_rrect(A.fb, x, base, 280, 1, 0, INK, 0.12f * A.alpha);
    if (n == 0) {
        txt(S16, x, y + 60, "Nothing yet", INK, 0.36f);
        return;
    }
    for (int i = 0; i < n; i++) {
        float h = 4.0f + 66.0f * (float)v[i] / (float)max;
        float bx = x + (float)i * 19.0f;
        int last = (i == n - 1);
        gfx_rrect(A.fb, bx, base - h, 11, h, 5.5f, LAMP, (last ? 0.95f : 0.38f) * A.alpha);
        if (last) {
            gfx_light(A.fb, bx + 5.5f, base - h, 16, LAMP, 0.22f * A.alpha);
        }
    }
    snprintf(buf, sizeof(buf), "latest %u of %d", (unsigned)v[n - 1], max);
    txt_right(S16, x + 280, y + 2, buf, INK, 0.50f);
}

static void screen_lookback(void)
{
    const lmsg_history_reply_t *h = &A.hist;
    if (back_link("Back")) {
        go(SCR_HOME);
    }
    label(COL_X + 2, 172, "Look back", LAMP, 0.92f);
    txt(F52, COL_X - 2, 232, "Your recent days", INK, 1.0f);
    txt(FI24, COL_X, 270, "Kept on this device. Totals only, never your answers.", INK, 0.66f);

    label(COL_X + 2, 328, "Daily light", INK, 0.50f);
    if (!A.hist_ok || h->n_mood == 0) {
        txt(S16, COL_X + 2, 388, "Nothing yet. The first light is the hardest.", INK, 0.40f);
    } else {
        float px = 0, py = 0;
        for (int i = 0; i < h->n_mood; i++) {
            float b = (float)(h->mood[i] - 1) / 4.0f;
            float cx = COL_X + 22.0f + (float)i * 52.0f;
            float cy = 412.0f - 44.0f * b + A.dy;
            if (i > 0) {
                gfx_line(A.fb, px, py, cx, cy, 1.2f, LAMP, 0.20f * A.alpha);
            }
            px = cx;
            py = cy;
        }
        for (int i = 0; i < h->n_mood; i++) {
            float b = (float)(h->mood[i] - 1) / 4.0f;
            float cx = COL_X + 22.0f + (float)i * 52.0f;
            float cy = 412.0f - 44.0f * b + A.dy;
            uint32_t edge = GFX_RGB(70 + (int)(150 * b), 44 + (int)(96 * b), 40 + (int)(26 * b));
            uint32_t core = GFX_RGB(120 + (int)(135 * b), 76 + (int)(156 * b), 56 + (int)(124 * b));
            gfx_light(A.fb, cx, cy, 16.0f + 22.0f * b, LAMP, (0.10f + 0.30f * b) * A.alpha);
            gfx_orb(A.fb, cx, cy, 8.0f + 3.0f * b, core, edge, A.alpha);
        }
    }

    bars(COL_X + 2, 474, "Mood  \xC2\xB7  PHQ-9", h->phq9, A.hist_ok ? h->n_phq9 : 0, 27);
    bars(COL_X + 356, 474, "Worry  \xC2\xB7  GAD-7", h->gad7, A.hist_ok ? h->n_gad7 : 0, 21);

    if (pill(COL_X, 606, 282, "Take a summary with you", 's')) {
        char where[160], msg[200];
        refresh_history();
        if (A.hist_ok && be_export(&A.hist, where, sizeof(where)) == BE_OK) {
            snprintf(msg, sizeof(msg), "Saved to %s. It is yours to keep or share.", where);
        } else {
            snprintf(msg, sizeof(msg), "The summary could not be written just now.");
        }
        toast(msg);
    }
    if (A.hist_ok && h->pending_alerts > 0) {
        char buf[96];
        snprintf(buf, sizeof(buf), "%u message%s to the caregiver still waiting to be confirmed",
                 (unsigned)h->pending_alerts, h->pending_alerts == 1 ? "" : "s");
        txt(S16, COL_X + 2, 706, buf, EMBER, 0.85f);
    } else {
        txt(S16, COL_X + 2, 706, "The summary holds totals and the trend. Nothing leaves "
                                 "this device unless you take it.", INK, 0.40f);
    }
}

/* ------------------------------------------------------------- frame --- */

/*
 * The answer leaves on the very frame it is given: nothing here delays an
 * alert. Only the page turn waits a moment, so the person sees what they
 * chose before the screen changes.
 */
static void try_send(void)
{
    if (!A.answered) {
        lmsg_reply_t r;
        int rc;
        if (A.now - A.t_try < 0.12) {
            return;
        }
        A.t_try = A.now;
        memset(&r, 0, sizeof(r));
        if (A.send_scale != 0) {
            rc = be_scale(A.send_id, A.send_scale, A.items,
                          lrules_item_count(A.send_scale), &r);
        } else {
            rc = be_mood(A.send_id, A.send_mood, &r);
        }
        if (rc == BE_AWAY) {
            if (A.link_up) {
                A.link_up = 0;
                A.was_down = 1;
            }
            return; /* keep the answer and ask again; the id makes that safe */
        }
        if (!A.link_up) {
            A.link_up = 1;
            A.t_link_back = A.now;
            sound_back();
        }
        if (rc != BE_OK || r.status == LSTATUS_INVALID) {
            A.sending = 0;
            toast("That answer could not be read. Nothing was saved.");
            go(SCR_HOME);
            return;
        }
        A.res = r;
        A.res_scale = A.send_scale;
        A.answered = 1;
    }
    if (A.now - A.t_send < 0.45) {
        return;
    }
    A.sending = 0;
    A.answered = 0;
    A.t_poll = A.now;
    if (A.res_scale != 0 && A.res.level < LLEVEL_SUPPORT) {
        sound_chime(); /* a thank-you; the support page stays quiet */
    }
    go(SCR_RESULT);
}

int app_init(const char *assets)
{
    static const struct { gfx_font_t **f; const char *name; } FONTS[] = {
        { &F72, "serif_72" }, { &F52, "serif_52" }, { &F40, "serif_40" },
        { &FI30, "serifi_30" }, { &FI24, "serifi_24" }, { &S24, "sans_24" },
        { &S19, "sans_19" }, { &S16, "sans_16" }, { &SM13, "sansm_13" },
        { &SL38, "sansl_38" },
    };
    char path[512];
    for (size_t i = 0; i < sizeof(FONTS) / sizeof(FONTS[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s.lfn", assets, FONTS[i].name);
        *FONTS[i].f = gfx_font_load(path);
        if (*FONTS[i].f == NULL) {
            fprintf(stderr, "lantern_gui: cannot load %s\n", path);
            return -1;
        }
    }
    if (idle_init() != 0) {
        fprintf(stderr, "lantern_gui: out of memory for the resting light\n");
        return -1;
    }
    if (scene_init(assets) != 0) {
        fprintf(stderr, "lantern_gui: cannot load the lantern drawing from %s\n", assets);
        return -1;
    }
    memset(&A, 0, sizeof(A));
    A.screen = SCR_HOME;
    A.focus = -1;
    A.hovered = -1;
    A.pick = -1;
    A.bright = 0.2f; /* the lantern comes up as the first screen fades in */
    A.link_up = 1;
    A.t_enter = -1.0;
    A.idle_m.low = 0.3f;
    A.idle_m.worry = 0.3f;
    A.ui = 1.0f;
    return 0;
}

void app_frame(gfx_fb_t *fb, const app_input_t *in, double now)
{
    A.fb = fb;
    A.in = in;
    if (A.t_enter < 0.0) { /* first frame */
        A.t_enter = now;
        A.now = now;
        A.link_up = be_alive();
        A.was_down = 0;
        refresh_history();
    }
    A.dt = now - A.now;
    if (A.dt < 0.0) A.dt = 0.0;
    if (A.dt > 0.25) A.dt = 0.25;
    A.now = now;

    if (in->has_pointer) {
        A.moved = !A.pointer_seen || in->mx != A.last_mx || in->my != A.last_my;
        A.pointer_seen = 1;
        A.last_mx = in->mx;
        A.last_my = in->my;
    } else {
        A.moved = 0;
    }

    /* any touch counts as someone being here; the touch that wakes the
     * resting lantern only wakes it, it does not also press a button */
    static app_input_t quiet;
    if (A.t_input <= 0.0) {
        A.t_input = now;
    }
    if (in->pressed || in->key != 0 || in->down || A.moved) {
        if (A.idle_k > 0.25f) {
            quiet = *in;
            quiet.pressed = 0;
            quiet.key = 0;
            quiet.down = 0;
            in = &quiet;
            A.in = in;
        }
        A.t_input = now;
    }

    /* is the scoring server there? (the watchman brings it back if not) */
    if (!A.sending && now - A.t_link_check > 0.4) {
        int up = be_alive();
        A.t_link_check = now;
        if (up && !A.link_up) {
            A.t_link_back = now;
            sound_back();
        }
        if (!up) {
            A.was_down = 1;
        }
        A.link_up = up;
    }
    if (A.sending) {
        try_send();
    }
    /* a held alert: watch for the moment it is confirmed */
    if (A.screen == SCR_RESULT && A.res.level >= LLEVEL_SUPPORT &&
        A.res.alert_state == LALERT_PENDING && now - A.t_poll > 0.3) {
        lmsg_history_reply_t h;
        A.t_poll = now;
        if (be_history(&h) == BE_OK && h.pending_alerts == 0) {
            A.res.alert_state = LALERT_DELIVERED;
            A.res.latency_us = 0;
        }
    }

    /* page turns: the old page fades quickly, the new one rises in */
    if (A.leaving && now - A.t_leave > 0.13) {
        A.leaving = 0;
        A.screen = A.next;
        A.t_enter = now;
        A.focus = -1;
        memset(A.hot, 0, sizeof(A.hot));
        if (A.screen == SCR_QUESTION || A.screen == SCR_YARN) {
            A.q = A.q_next;
            A.pick = -1;
        }
        if (A.screen == SCR_YARN) {
            yarn_start(A.q, COL_X, BOARD_Y, COL_W, BOARD_H);
            A.yarn_was_held = A.yarn_was_done = 0;
        }
        if (A.screen == SCR_HOME || A.screen == SCR_LOOKBACK) {
            refresh_history();
        }
    }
    if (A.leaving) {
        A.alpha = 1.0f - ease((float)((now - A.t_leave) / 0.13));
        A.dy = 0.0f;
    } else {
        A.alpha = ease((float)((now - A.t_enter) / 0.42));
        A.dy = (1.0f - A.alpha) * 12.0f;
    }

    /* keyboard: arrows walk the highlight through the touch targets */
    if (A.prev_nwidgets > 0 && !A.leaving) {
        if (in->key == APP_KEY_DOWN || in->key == APP_KEY_RIGHT || in->key == APP_KEY_TAB) {
            A.focus = (A.focus + 1) % A.prev_nwidgets;
        } else if (in->key == APP_KEY_UP || in->key == APP_KEY_LEFT) {
            A.focus = (A.focus <= 0 ? A.prev_nwidgets : A.focus) - 1;
        }
    }

    /* the lantern answers: it mirrors the light being considered, swells
     * after a thank-you, and gutters while the scoring server is away */
    float target = 0.90f;
    if (A.screen == SCR_MOOD) {
        target = 0.62f;
        if (A.sending && A.send_scale == 0) {
            target = mood_light(A.send_mood);
        } else if (A.focus >= 1 && A.focus <= 5) {
            target = mood_light(A.focus);
        }
    } else if (A.screen == SCR_RESULT) {
        target = 1.06f;
    } else if (A.screen == SCR_QUESTION || A.screen == SCR_LOOKBACK) {
        target = 0.80f;
    } else if (A.screen == SCR_YARN) {
        target = 0.62f + 0.42f * yarn_closeness(); /* the nearer, the brighter */
    } else if (A.screen == SCR_PIANO) {
        target = 0.74f;
    }
    float breath = 1.0f + 0.035f * sinf((float)now * 1.2f) + 0.012f * sinf((float)now * 3.1f + 1.3f);
    if (!A.link_up) {
        target = 0.40f;
        breath = 0.80f + 0.20f * sinf((float)now * 23.0f) * sinf((float)now * 7.7f);
    }
    /* at rest: only on the home page, and never in the middle of anything */
    int may_rest = A.screen == SCR_HOME && !A.leaving && !A.sending;
    float want = (may_rest && now - A.t_input > idle_after) ? 1.0f : 0.0f;
    if (want > A.idle_k) {
        A.idle_k = fminf(want, A.idle_k + (float)A.dt / 3.5f);  /* settles slowly */
    } else {
        A.idle_k = fmaxf(want, A.idle_k - (float)A.dt / 0.35f); /* wakes at once */
    }
    if (A.screen == SCR_RESULT && A.res.level >= LLEVEL_SUPPORT) {
        A.t_support = now;
    }
    int support_now = A.t_support > 0.0 && now - A.t_support < 3.0 * 3600.0;
    idle_mood_t mood_to = idle_mood(&A.hist, A.hist_ok, support_now);
    float follow = fminf(1.0f, (float)A.dt * 0.25f); /* changes over seconds */
    if (idle_tour) { /* low, worried, in between, easy: 15 seconds each */
        static const idle_mood_t TOUR[4] = { { 0.95f, 0.10f }, { 0.10f, 0.95f }, { 0.40f, 0.20f }, { 0.0f, 0.0f } };
        mood_to = TOUR[(int)(now / 15.0) % 4];
        follow = fminf(1.0f, (float)A.dt * 1.2f);
    }
    A.idle_m.low += (mood_to.low - A.idle_m.low) * follow;
    A.idle_m.worry += (mood_to.worry - A.idle_m.worry) * follow;
    float rest = ease(A.idle_k);
    A.ui = 1.0f - rest;
    A.alpha *= A.ui;
    if (A.link_up) {
        target = target * (1.0f - rest) + 0.84f * rest;
    }

    float step = (float)A.dt * 3.2f;
    A.bright += (target - A.bright) * (step > 1.0f ? 1.0f : step);

    /* every tap is answered: the flame jumps (there is no sound to do it) */
    if (in->pressed || in->key == APP_KEY_ENTER || in->key == ' ') {
        A.t_tap = now;
        A.tap_at_pointer = in->pressed && A.pointer_seen;
        A.tap_x = (float)in->mx;
        A.tap_y = (float)in->my;
    }
    float tap_age = (float)(now - A.t_tap);
    float flare = (A.t_tap > 0.0 && tap_age < 1.0f) ? 0.13f * expf(-tap_age * 7.0f) : 0.0f;

    if (rest < 0.999f) { /* fully at rest the lantern is out of sight */
        scene_draw(fb, A.bright * breath + flare, now);
    }
    idle_draw(fb, rest, &A.idle_m, now);
    chrome();

    A.nwidgets = 0;
    A.hovered = -1;
    switch (A.screen) {
    case SCR_HOME:     screen_home(); break;
    case SCR_MOOD:     screen_mood(); break;
    case SCR_WEEKLY:   screen_weekly(); break;
    case SCR_QUESTION: screen_question(); break;
    case SCR_YARN:     screen_yarn(); break;
    case SCR_PIANO:    screen_piano(); break;
    case SCR_RESULT:   screen_result(); break;
    default:           screen_lookback(); break;
    }
    A.prev_nwidgets = A.nwidgets < MAX_WIDGETS ? A.nwidgets : MAX_WIDGETS;
    if (A.moved && A.hovered < 0) {
        A.focus = -1; /* the pointer left every target */
    }

    if (A.sending && now - A.t_send > 0.7) {
        gfx_text(fb, FI24, COL_X, 702, "The lantern flickered. It is holding your answer.",
                 INK, 0.80f, 0.0f);
    }
    if (A.toast[0] != '\0') {
        float age = (float)(now - A.t_toast);
        float a = ease(age / 0.3f) * (1.0f - ease((age - 5.0f) / 0.6f));
        if (age > 5.6f) {
            A.toast[0] = '\0';
        } else {
            gfx_text(fb, S16, COL_X + 2, 682, A.toast, MIST, 0.95f * a, 0.0f);
        }
    }

    /* ...and a ring of light opens where the finger landed */
    if (A.tap_at_pointer && A.t_tap > 0.0 && tap_age < 0.5f) {
        float e = ease(tap_age / 0.5f);
        gfx_ring(fb, A.tap_x, A.tap_y, 8.0f + 40.0f * e, 1.6f, LAMP, 0.55f * (1.0f - e));
        gfx_light(fb, A.tap_x, A.tap_y, 30.0f + 30.0f * e, LAMP, 0.16f * (1.0f - e));
    }

    /* our own pointer: a small light, like a fingertip in the dark */
    if (A.pointer_seen && in->show_pointer && A.ui > 0.01f) {
        gfx_light(fb, (float)in->mx, (float)in->my, 18, LAMP, 0.20f * A.ui);
        gfx_ring(fb, (float)in->mx, (float)in->my, 4.2f, 1.0f, GFX_RGB(40, 28, 24), 0.45f * A.ui);
        gfx_disc(fb, (float)in->mx, (float)in->my, 3.6f, GFX_RGB(255, 238, 206), 0.95f * A.ui);
    }
}
