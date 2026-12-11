/*
 * Havenby Lantern - lantern_gui, the graphical UI on QNX.
 *
 * This file is the only part of the UI that knows about QNX Screen. It
 * opens one window, asks Screen for a plain 32-bit buffer, lets app.c draw
 * a frame into it, posts it, and turns pointer, touch and keyboard events
 * into the small input record app.c understands.
 *
 * Drawing is done in software on purpose: the UI needs no GPU driver, so it
 * runs the same on a virtual machine and on a small board.
 *
 * Sound is optional: with QNX Sound (io-snd) running and libasound on the
 * library path there are a few quiet sounds and the "little music" page;
 * without them the UI is silent and otherwise the same.
 *
 * Usage:
 *   lantern_gui [--assets DIR] [--day N] [--no-pointer]
 *     --assets DIR   folder with the .lfn and .lim files
 *                    (default: $LANTERN_ASSETS, else /data/lantern/assets)
 *     --day N        date new entries N days from today (demo aid)
 *     --no-pointer   do not draw our own pointer (for touch screens)
 *     --idle-after S rest (flowing light) after S seconds untouched on the
 *                    home page; default 45
 *     --idle-tour    demo aid: the resting light shows each mood in turn
 *     --autopilot F  play the demo script F (see autopilot.c), then hand
 *                    over to the real mouse and keyboard
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <screen/screen.h>
#include <sys/keycodes.h>

#include "app.h"
#include "autopilot.h"
#include "backend.h"
#include "scene.h"
#include "sound.h"

static volatile sig_atomic_t quit;
static double t_start;

static void run_shell(const char *cmd)
{
    int rc = system(cmd);
    fprintf(stderr, "[autopilot] shell \"%s\" -> %d\n", cmd, rc);
}

static void note_mark(double t, const char *label)
{
    fprintf(stderr, "[autopilot %7.2f s] %s\n", t - t_start, label);
}

static void on_signal(int sig)
{
    (void)sig;
    quit = 1;
}

static double seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int map_key(int sym)
{
    switch (sym) {
    case KEYCODE_RETURN:
    case KEYCODE_KP_ENTER:  return APP_KEY_ENTER;
    case KEYCODE_ESCAPE:    return APP_KEY_ESC;
    case KEYCODE_BACKSPACE: return APP_KEY_BACKSPACE;
    case KEYCODE_TAB:       return APP_KEY_TAB;
    case KEYCODE_UP:        return APP_KEY_UP;
    case KEYCODE_DOWN:      return APP_KEY_DOWN;
    case KEYCODE_LEFT:      return APP_KEY_LEFT;
    case KEYCODE_RIGHT:     return APP_KEY_RIGHT;
    default:                return (sym >= 32 && sym < 127) ? sym : 0;
    }
}

#define CHECK(call)                                              \
    do {                                                         \
        if ((call) != 0) {                                       \
            fprintf(stderr, "lantern_gui: %s: %s\n", #call, strerror(errno)); \
            return EXIT_FAILURE;                                 \
        }                                                        \
    } while (0)

int main(int argc, char **argv)
{
    const char *assets = getenv("LANTERN_ASSETS");
    int own_pointer = 1;

    if (assets == NULL || assets[0] == '\0') {
        assets = "/data/lantern/assets";
    }
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--assets") == 0 && i + 1 < argc) {
            assets = argv[++i];
        } else if (strcmp(argv[i], "--day") == 0 && i + 1 < argc) {
            be_set_day_offset(atoi(argv[++i]));
        } else if (strcmp(argv[i], "--no-pointer") == 0) {
            own_pointer = 0;
        } else if (strcmp(argv[i], "--idle-after") == 0 && i + 1 < argc) {
            app_set_idle_after(atof(argv[++i]));
        } else if (strcmp(argv[i], "--idle-tour") == 0) {
            app_set_idle_tour(1);
        } else if (strcmp(argv[i], "--autopilot") == 0 && i + 1 < argc) {
            if (autopilot_load(argv[++i]) != 0) {
                return EXIT_FAILURE;
            }
        } else {
            fprintf(stderr, "usage: lantern_gui [--assets DIR] [--day N] [--no-pointer] "
                            "[--idle-after S] [--idle-tour] [--autopilot FILE]\n");
            return EXIT_FAILURE;
        }
    }
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    if (app_init(assets) != 0) {
        return EXIT_FAILURE;
    }
    be_open();
    sound_start(); /* silent, and says why on stderr, if QNX Sound is not there */

    screen_context_t ctx;
    screen_window_t win;
    screen_event_t ev;
    CHECK(screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT));
    CHECK(screen_create_window(&win, ctx));
    CHECK(screen_create_event(&ev));

    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    int format = SCREEN_FORMAT_RGBX8888;
    int bsize[2] = { SCENE_W, SCENE_H };
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &format));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_BUFFER_SIZE, bsize));
    screen_set_window_property_cv(win, SCREEN_PROPERTY_ID_STRING,
                                  (int)strlen("havenby-lantern"), "havenby-lantern");

    /* Fill the display but keep the picture's proportions. */
    screen_display_t disp = NULL;
    int dsize[2] = { SCENE_W, SCENE_H };
    if (screen_get_window_property_pv(win, SCREEN_PROPERTY_DISPLAY, (void **)&disp) == 0 &&
        disp != NULL) {
        screen_get_display_property_iv(disp, SCREEN_PROPERTY_SIZE, dsize);
    }
    int wsize[2], wpos[2];
    if (dsize[0] * SCENE_H <= dsize[1] * SCENE_W) {
        wsize[0] = dsize[0];
        wsize[1] = dsize[0] * SCENE_H / SCENE_W;
    } else {
        wsize[1] = dsize[1];
        wsize[0] = dsize[1] * SCENE_W / SCENE_H;
    }
    wpos[0] = (dsize[0] - wsize[0]) / 2;
    wpos[1] = (dsize[1] - wsize[1]) / 2;
    screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, wsize);
    screen_set_window_property_iv(win, SCREEN_PROPERTY_POSITION, wpos);
    CHECK(screen_create_window_buffers(win, 2));
    fprintf(stderr, "lantern_gui: display %dx%d, window %dx%d, drawing %dx%d\n",
            dsize[0], dsize[1], wsize[0], wsize[1], SCENE_W, SCENE_H);

    app_input_t in;
    memset(&in, 0, sizeof(in));
    in.show_pointer = own_pointer;
    int buttons_before = 0;
    double next = seconds();
    unsigned long frames = 0;

    while (!quit) {
        /* what happened since the last frame */
        in.pressed = 0;
        in.key = 0;
        app_input_t real = in;
        app_input_t *dst = autopilot_active() ? &real : &in;
        while (dst->key == 0 && screen_get_event(ctx, ev, 0) == 0) {
            int type = SCREEN_EVENT_NONE;
            screen_get_event_property_iv(ev, SCREEN_PROPERTY_TYPE, &type);
            if (type == SCREEN_EVENT_NONE) {
                break;
            }
            if (type == SCREEN_EVENT_POINTER || type == SCREEN_EVENT_MTOUCH_TOUCH ||
                type == SCREEN_EVENT_MTOUCH_MOVE || type == SCREEN_EVENT_MTOUCH_RELEASE) {
                int pos[2] = { 0, 0 }, buttons = 0;
                screen_get_event_property_iv(ev, SCREEN_PROPERTY_SOURCE_POSITION, pos);
                dst->has_pointer = 1;
                dst->mx = pos[0];
                dst->my = pos[1];
                if (type == SCREEN_EVENT_POINTER) {
                    screen_get_event_property_iv(ev, SCREEN_PROPERTY_BUTTONS, &buttons);
                    if ((buttons & SCREEN_LEFT_MOUSE_BUTTON) &&
                        !(buttons_before & SCREEN_LEFT_MOUSE_BUTTON)) {
                        dst->pressed = 1;
                    }
                    buttons_before = buttons;
                    dst->down = (buttons & SCREEN_LEFT_MOUSE_BUTTON) != 0;
                } else if (type == SCREEN_EVENT_MTOUCH_TOUCH) {
                    dst->pressed = 1;
                    dst->down = 1;
                } else if (type == SCREEN_EVENT_MTOUCH_RELEASE) {
                    dst->down = 0;
                }
            } else if (type == SCREEN_EVENT_KEYBOARD) {
                int flags = 0, sym = 0;
                screen_get_event_property_iv(ev, SCREEN_PROPERTY_FLAGS, &flags);
                screen_get_event_property_iv(ev, SCREEN_PROPERTY_SYM, &sym);
                if ((flags & KEY_DOWN) && (flags & KEY_SYM_VALID)) {
                    dst->key = map_key(sym); /* one key per frame; the rest wait */
                }
            } else if (type == SCREEN_EVENT_CLOSE) {
                quit = 1;
            }
        }

        /* a demo being played: the script has the pointer and keys */
        if (autopilot_active()) {
            if (t_start == 0.0) {
                t_start = seconds();
            }
            autopilot_step(seconds(), &in, run_shell, note_mark);
            if (!autopilot_active()) {
                fprintf(stderr, "[autopilot %7.2f s] finished; the mouse and keyboard are back\n",
                        seconds() - t_start);
            }
        }

        /* draw straight into the buffer Screen will show next */
        screen_buffer_t buf[2] = { NULL, NULL };
        void *pixels = NULL;
        int stride = 0;
        CHECK(screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)buf));
        CHECK(screen_get_buffer_property_pv(buf[0], SCREEN_PROPERTY_POINTER, &pixels));
        CHECK(screen_get_buffer_property_iv(buf[0], SCREEN_PROPERTY_STRIDE, &stride));
        gfx_fb_t fb = { SCENE_W, SCENE_H, stride / 4, pixels };
        double t0 = seconds();
        app_frame(&fb, &in, t0);
        double t1 = seconds();
        int rect[4] = { 0, 0, SCENE_W, SCENE_H };
        CHECK(screen_post_window(win, buf[0], 1, rect, 0));

        if (++frames == 90) {
            fprintf(stderr, "lantern_gui: one frame drawn in %.1f ms\n", (t1 - t0) * 1e3);
        }
        /* thirty frames a second is plenty for a quiet light */
        next += 1.0 / 30.0;
        double now = seconds();
        if (next < now) {
            next = now;
        } else {
            struct timespec nap;
            double d = next - now;
            nap.tv_sec = (time_t)d;
            nap.tv_nsec = (long)((d - (double)nap.tv_sec) * 1e9);
            nanosleep(&nap, NULL);
        }
    }

    sound_stop();
    screen_destroy_event(ev);
    screen_destroy_window(win);
    screen_destroy_context(ctx);
    return EXIT_SUCCESS;
}
