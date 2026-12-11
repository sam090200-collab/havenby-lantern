/*
 * Havenby Lantern - autopilot. See autopilot.h.
 *
 * Script, one step per line ('#' starts a comment):
 *
 *   wait S            do nothing for S seconds
 *   move X Y [S]      glide the pointer to X,Y over S seconds (default 0.6)
 *   click             press and release where the pointer is
 *   drag X Y [S]      hold the button and glide to X,Y, then let go
 *   key K             a key: a single character, or esc enter tab up down left right
 *   yarn [S]          work the yarn onto its line, for at most S seconds (default 8)
 *   shell COMMAND     run a shell command at this moment
 *   mark TEXT         note the time (for finding the shots when editing)
 */
#include "autopilot.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yarn.h"

#define MAX_STEPS 512

enum { S_WAIT, S_MOVE, S_CLICK, S_DRAG, S_KEY, S_YARN, S_SHELL, S_MARK };

typedef struct {
    int   kind;
    float x, y, secs;
    int   key;
    char  text[200];
} step_t;

static step_t steps[MAX_STEPS];
static int    nsteps, cur = -1;
static double t_step;           /* when the current step began */
static float  px = 640, py = 600; /* where the pretend pointer is */
static float  fx, fy;           /* where the current glide started */
static int    phase;            /* sub-step within click / yarn */

/* yarn: which point is being carried, and the sub-glide */
static int    y_next, y_point;
static double y_t0;
static float  y_hx, y_hy;

static int parse_key(const char *s)
{
    if (strcmp(s, "esc") == 0) return APP_KEY_ESC;
    if (strcmp(s, "enter") == 0) return APP_KEY_ENTER;
    if (strcmp(s, "tab") == 0) return APP_KEY_TAB;
    if (strcmp(s, "up") == 0) return APP_KEY_UP;
    if (strcmp(s, "down") == 0) return APP_KEY_DOWN;
    if (strcmp(s, "left") == 0) return APP_KEY_LEFT;
    if (strcmp(s, "right") == 0) return APP_KEY_RIGHT;
    if (strcmp(s, "backspace") == 0) return APP_KEY_BACKSPACE;
    return (unsigned char)s[0];
}

int autopilot_load(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[300];
    int n = 0;
    if (f == NULL) {
        perror(path);
        return -1;
    }
    nsteps = 0;
    while (fgets(line, sizeof(line), f) != NULL) {
        char word[32] = "", rest[256] = "";
        n++;
        char *hash = strchr(line, '#');
        if (hash != NULL && strncmp(line, "shell", 5) != 0) {
            *hash = '\0';
        }
        if (sscanf(line, " %31s %255[^\r\n]", word, rest) < 1) {
            continue;
        }
        if (nsteps == MAX_STEPS) {
            fprintf(stderr, "autopilot: %s: too many steps\n", path);
            break;
        }
        step_t *s = &steps[nsteps];
        memset(s, 0, sizeof(*s));
        if (strcmp(word, "wait") == 0) {
            s->kind = S_WAIT;
            s->secs = (float)atof(rest);
        } else if (strcmp(word, "move") == 0 || strcmp(word, "drag") == 0) {
            s->kind = word[0] == 'm' ? S_MOVE : S_DRAG;
            s->secs = 0.6f;
            if (sscanf(rest, "%f %f %f", &s->x, &s->y, &s->secs) < 2) {
                fprintf(stderr, "autopilot: %s:%d: %s needs X Y\n", path, n, word);
                fclose(f);
                return -1;
            }
        } else if (strcmp(word, "click") == 0) {
            s->kind = S_CLICK;
        } else if (strcmp(word, "key") == 0) {
            s->kind = S_KEY;
            s->key = parse_key(rest);
        } else if (strcmp(word, "yarn") == 0) {
            s->kind = S_YARN;
            s->secs = rest[0] ? (float)atof(rest) : 8.0f;
        } else if (strcmp(word, "shell") == 0) {
            s->kind = S_SHELL;
            snprintf(s->text, sizeof(s->text), "%s", rest);
        } else if (strcmp(word, "mark") == 0) {
            s->kind = S_MARK;
            snprintf(s->text, sizeof(s->text), "%s", rest);
        } else {
            fprintf(stderr, "autopilot: %s:%d: unknown step '%s'\n", path, n, word);
            fclose(f);
            return -1;
        }
        nsteps++;
    }
    fclose(f);
    cur = -1;
    return 0;
}

int autopilot_active(void) { return nsteps > 0 && cur < nsteps; }

/* Smooth start and stop, like a hand. */
static float ease(float t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

/* A glide from (fx,fy) to (x,y) with a slight bow, so it does not look ruled. */
static void glide(float t, float x, float y)
{
    float e = ease(t), dx = x - fx, dy = y - fy, d = hypotf(dx, dy);
    float bow = (d > 1.0f) ? sinf(3.14159f * e) * d * 0.06f : 0.0f;
    px = fx + dx * e - dy / (d > 1.0f ? d : 1.0f) * bow;
    py = fy + dy * e + dx / (d > 1.0f ? d : 1.0f) * bow;
}

static void begin(int i, double now)
{
    cur = i;
    t_step = now;
    phase = 0;
    fx = px;
    fy = py;
    if (i < nsteps && steps[i].kind == S_YARN) {
        y_next = 0;
        y_point = -1;
        y_t0 = now;
    }
}

/* The order in which the yarn is worked: a few long pulls, then tidying. */
static int yarn_pick(int k, int n)
{
    static const float FIRST[3] = { 0.34f, 0.67f, 1.0f };
    if (k < 3) {
        int i = (int)(FIRST[k] * (float)(n - 1) + 0.5f);
        return i < 1 ? 1 : i;
    }
    int i = 5 + ((k - 3) * 5) % (n > 6 ? n - 5 : 1);
    return i >= n ? n - 1 : i;
}

void autopilot_step(double now, app_input_t *in, void (*shell)(const char *),
                    void (*mark)(double, const char *))
{
    in->pressed = 0;
    in->key = 0;
    if (!autopilot_active()) {
        return;
    }
    if (cur < 0) {
        begin(0, now);
    }
    in->has_pointer = 1;
    in->show_pointer = 1;

    for (int guard = 0; guard < 8 && cur < nsteps; guard++) {
        step_t *s = &steps[cur];
        float t = (float)(now - t_step);
        int done = 0;

        switch (s->kind) {
        case S_WAIT:
            done = t >= s->secs;
            break;
        case S_MOVE:
            in->down = 0;
            glide(s->secs > 0 ? t / s->secs : 1.0f, s->x, s->y);
            done = t >= s->secs;
            break;
        case S_DRAG:
            if (phase == 0) { /* press */
                in->pressed = 1;
                in->down = 1;
                phase = 1;
                t_step = now;
                in->mx = (int)lrintf(px);
                in->my = (int)lrintf(py);
                return;
            }
            in->down = 1;
            glide(s->secs > 0 ? t / s->secs : 1.0f, s->x, s->y);
            if (t >= s->secs) {
                in->down = 0;
                done = 1;
            }
            break;
        case S_CLICK:
            if (phase == 0) {
                in->pressed = 1;
                in->down = 1;
                phase = 1;
                t_step = now;
                in->mx = (int)lrintf(px);
                in->my = (int)lrintf(py);
                return;
            }
            in->down = 0;
            done = t >= 0.08f;
            break;
        case S_KEY:
            in->key = s->key;
            done = 1;
            break;
        case S_SHELL:
            if (shell != NULL) shell(s->text);
            done = 1;
            break;
        case S_MARK:
            if (mark != NULL) mark(now, s->text);
            done = 1;
            break;
        case S_YARN: {
            /*
             * A few pulls the way a hand would: reach a point of the yarn,
             * carry it to where it belongs on the line, let go. The script
             * usually follows this with "Let it settle".
             */
            int n = yarn_points();
            if (yarn_done() || t >= s->secs || n < 2) {
                in->down = 0;
                done = 1;
                break;
            }
            float u = (float)(now - y_t0);
            if (y_point < 0) {                   /* between pulls */
                in->down = 0;
                if (u < 0.25f && y_next > 0) {
                    break;
                }
                y_point = yarn_pick(y_next++, n);
                y_t0 = now;
                fx = px;
                fy = py;
                u = 0.0f;
            }
            float ptx, pty;
            yarn_point(y_point, &ptx, &pty);
            if (u < 0.32f) {                      /* reach */
                glide(u / 0.32f, ptx, pty);
            } else if (phase == 0) {              /* take hold */
                px = ptx;
                py = pty;
                in->pressed = 1;
                in->down = 1;
                yarn_home(y_point, &y_hx, &y_hy);
                fx = px;
                fy = py;
                phase = 1;
            } else if (u < 0.95f) {               /* carry */
                in->down = 1;
                glide((u - 0.35f) / 0.6f, y_hx, y_hy);
            } else {                              /* let go */
                in->down = 0;
                phase = 0;
                y_point = -1;
                y_t0 = now;
            }
            break;
        }
        }
        in->mx = (int)lrintf(px);
        in->my = (int)lrintf(py);
        if (!done) {
            return;
        }
        begin(cur + 1, now);
        if (cur >= nsteps) {
            return;
        }
    }
}
