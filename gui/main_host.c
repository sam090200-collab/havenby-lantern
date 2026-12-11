/*
 * Havenby Lantern - draw the graphical UI on a development host.
 *
 * There is no window here. A fixed script moves a pretend pointer through
 * the screens and saves pictures (PPM), so the design can be reviewed and
 * changed without a QNX target at hand. The drawing code is the same code
 * that runs on QNX; only the window and the servers are stand-ins.
 *
 *   lantern_gui_host <asset-folder> <output-folder>
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "backend_demo.h"
#include "scene.h"
#include "sound.h"
#include "yarn.h"
#include "autopilot.h"

static gfx_fb_t fb;
static app_input_t in;
static double now;
static const char *outdir;

/* everything the synthesizer produced during the run, for one WAV file */
static int16_t *tape;
static size_t tape_frames, tape_room;

static void frame(void)
{
    app_frame(&fb, &in, now);
    if (tape_frames + SOUND_RATE / 30 > tape_room) {
        tape_room = tape_room ? tape_room * 2 : (size_t)SOUND_RATE * 60;
        tape = realloc(tape, tape_room * 2 * sizeof(int16_t));
        if (tape == NULL) {
            exit(1);
        }
    }
    synth_render(tape + tape_frames * 2, SOUND_RATE / 30);
    tape_frames += SOUND_RATE / 30;
    now += 1.0 / 30.0;
    in.pressed = 0;
    in.key = 0;
}

static void put32(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); fputc(v >> 16, f); fputc(v >> 24, f); }

/* Save the part of the tape from second a to second b. */
static void save_wav(const char *name, double a, double b)
{
    char path[512];
    size_t from = (size_t)(a * SOUND_RATE), to = (size_t)(b * SOUND_RATE);
    if (to > tape_frames) to = tape_frames;
    if (from >= to) return;
    uint32_t bytes = (uint32_t)((to - from) * 4);
    snprintf(path, sizeof(path), "%s/%s.wav", outdir, name);
    FILE *f = fopen(path, "wb");
    if (f == NULL) return;
    fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put32(f, 0x00020001); put32(f, SOUND_RATE); put32(f, SOUND_RATE * 4);
    put32(f, 0x00100004); fwrite("data", 1, 4, f); put32(f, bytes);
    fwrite(tape + from * 2, 4, to - from, f);
    fclose(f);
}

static void run(double secs)
{
    for (int i = 0; i < (int)(secs * 30.0 + 0.5); i++) frame();
}

static void move(int x, int y)
{
    in.has_pointer = 1;
    in.show_pointer = 1;
    in.mx = x;
    in.my = y;
    run(0.5);
}

static void click(void)
{
    in.pressed = 1;
    in.down = 1;
    frame();
    in.down = 0;
    frame();
}

/* Press on yarn point i and carry it, in a straight line, to where it belongs. */
static void carry(int i, double secs)
{
    float x0, y0, x1, y1;
    yarn_point(i, &x0, &y0);
    yarn_home(i, &x1, &y1);
    in.has_pointer = in.show_pointer = 1;
    in.mx = (int)x0;
    in.my = (int)y0;
    frame();
    in.pressed = 1;
    in.down = 1;
    int steps = (int)(secs * 30.0);
    for (int k = 1; k <= steps; k++) {
        in.mx = (int)(x0 + (x1 - x0) * (float)k / (float)steps);
        in.my = (int)(y0 + (y1 - y0) * (float)k / (float)steps);
        frame();
    }
}

static void let_go(void)
{
    in.down = 0;
    run(0.2);
}
static void key(int k) { in.key = k; frame(); }

static void shot(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", outdir, name);
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        perror(path);
        exit(1);
    }
    fprintf(f, "P6 %d %d 255\n", fb.w, fb.h);
    for (int i = 0; i < fb.w * fb.h; i++) {
        unsigned char c[3] = { (unsigned char)(fb.px[i] >> 16),
                               (unsigned char)(fb.px[i] >> 8), (unsigned char)fb.px[i] };
        fwrite(c, 1, 3, f);
    }
    fclose(f);
}

/* ---- autopilot on the host: the servers' faults become demo-backend states */
static double away_until, hold_until;
static int marks;

static void host_shell(const char *cmd)
{
    printf("[%7.2f s] shell: %s\n", now, cmd);
    if (strstr(cmd, "kill-scored") != NULL) {
        away_until = now + 0.5;
    } else if (strstr(cmd, "freeze-alertd") != NULL) {
        hold_until = now + 1.2;
    }
}

static void host_mark(double t, const char *label)
{
    char name[64];
    printf("[%7.2f s] mark: %s\n", t, label);
    snprintf(name, sizeof(name), "ap%02d", ++marks);
    shot(name);
}

static int run_autopilot(const char *script)
{
    if (autopilot_load(script) != 0) {
        return 1;
    }
    static const uint8_t M[] = { 3, 4, 4, 3, 2, 3, 4, 3, 4, 4, 3 };
    static const uint16_t P[] = { 3, 5 }, G[] = { 3 };
    be_demo_seed(M, 11, P, 2, G, 1);
    while (autopilot_active() || now < 1.0) {
        be_demo_away(now < away_until);
        be_demo_hold_alerts(now < hold_until);
        autopilot_step(now, &in, host_shell, host_mark);
        app_frame(&fb, &in, now);
        if (tape_frames + SOUND_RATE / 30 > tape_room) {
            tape_room = tape_room ? tape_room * 2 : (size_t)SOUND_RATE * 60;
            tape = realloc(tape, tape_room * 2 * sizeof(int16_t));
            if (tape == NULL) return 1;
        }
        synth_render(tape + tape_frames * 2, SOUND_RATE / 30);
        tape_frames += SOUND_RATE / 30;
        now += 1.0 / 30.0;
        const char *snap = getenv("AP_SNAP"); /* "from,to": a picture every half second */
        double s0, s1;
        if (snap != NULL && sscanf(snap, "%lf,%lf", &s0, &s1) == 2 && now >= s0 && now <= s1 &&
            ((int)lrint(now * 30.0)) % 15 == 0) {
            char name[64];
            snprintf(name, sizeof(name), "snap_%06.2f", now);
            shot(name);
        }
    }
    printf("autopilot finished at %.1f s\n", now);
    save_wav("autopilot", 0.0, now);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3 && argc != 4) {
        fprintf(stderr, "usage: %s <asset-folder> <output-folder> [autopilot-script]\n", argv[0]);
        return 1;
    }
    outdir = argv[2];
    fb.w = fb.stride = SCENE_W;
    fb.h = SCENE_H;
    fb.px = malloc((size_t)SCENE_W * SCENE_H * sizeof(uint32_t));
    if (fb.px == NULL || app_init(argv[1]) != 0) {
        return 1;
    }
    if (getenv("IDLE_AFTER") != NULL) {
        app_set_idle_after(atof(getenv("IDLE_AFTER")));
    }
    if (argc == 4) {
        return run_autopilot(argv[3]);
    }
    static const uint8_t M[] = { 3, 4, 4, 3, 2, 3, 4, 5, 4, 3 };
    static const uint16_t P[] = { 6, 8, 7, 11 }, G[] = { 5, 4, 6 };
    be_demo_seed(M, 10, P, 4, G, 3);

    run(2.0);
    shot("01_home");
    move(900, 394);
    shot("02_home_hover");
    click();
    run(1.0);
    move(1200, 640);
    shot("03_mood");
    move(1136, 426);
    shot("04_mood_bright");
    move(624, 426);
    shot("05_mood_dim");
    move(1008, 426);
    click();
    run(0.3);
    shot("06_mood_chosen");
    run(1.5);
    move(1100, 600);
    shot("07_thanks");
    key(APP_KEY_ESC);
    run(1.0);
    key('2');
    run(1.0);
    shot("08_weekly");
    key('1');
    run(1.0);
    move(900, 490);
    shot("09_question");
    for (int q = 0; q < 8; q++) {
        key(q % 2 ? '2' : '3');
        run(0.9);
    }
    move(900, 420);
    shot("10_question_last");
    be_demo_hold_alerts(1);
    key('1');
    run(2.0);
    move(1230, 700);
    shot("11_support_pending");
    be_demo_hold_alerts(0);
    run(1.0);
    shot("12_support");
    key(APP_KEY_ESC);
    run(1.0);

    /* the worry questions again, this time with the yarn */
    key('2');
    run(1.0);
    move(900, 590);
    shot("16_weekly_yarn");
    click();
    run(1.2);
    move(1240, 700);
    shot("17_yarn_start");
    int np = yarn_points();
    carry(np / 3, 0.8);
    shot("18_yarn_drag");
    let_go();
    carry(2 * np / 3, 0.8);
    let_go();
    carry(np - 1, 0.8);
    let_go();
    for (int pass = 0; pass < 3 && !yarn_done(); pass++) {
        for (int i = 6; i < np && !yarn_done(); i += 6) {
            carry(i, 0.3);
            let_go();
        }
    }
    printf("wave by hand: closeness %.2f, done %d\n", (double)yarn_closeness(), yarn_done());
    move(1240, 700);
    shot("19_yarn_made");
    run(2.2);
    shot("20_yarn_question");
    key('1');
    run(1.6);
    key('s'); /* the hill: let it settle by itself */
    run(0.7);
    shot("21_yarn_settling");
    for (int f = 0; f < 150 && !yarn_done(); f++) frame();
    printf("hill settled: closeness %.2f, done %d\n", (double)yarn_closeness(), yarn_done());
    run(3.0);
    key('0');
    run(1.6);
    for (int q = 2; q < 7; q++) { /* the other shapes: settle, look, answer */
        char name[32];
        snprintf(name, sizeof(name), "22_yarn_shape%d_before", q);
        shot(name);
        key('s');
        for (int f = 0; f < 150 && !yarn_done(); f++) frame();
        run(0.8);
        snprintf(name, sizeof(name), "22_yarn_shape%d", q);
        shot(name);
        printf("shape %d (%s): closeness %.2f, done %d\n", q, yarn_shape_name(q),
               (double)yarn_closeness(), yarn_done());
        run(2.4);
        key('0');
        run(q == 6 ? 2.5 : 1.6);
    }
    shot("23_yarn_result");
    key(APP_KEY_ESC);
    run(1.0);

    /* a little music: eight touches, then the tune */
    key('4');
    run(1.2);
    double music_from = now;
    static const int TOUCH[8] = { 0, 4, 4, 2, 5, 3, 10, 7 };
    for (int i = 0; i < 8; i++) {
        move(560 + (TOUCH[i] % 4) * 163 + 75, 280 + (TOUCH[i] / 4) * 96 + 42);
        click();
        run(0.5);
        if (i == 3) shot("24_music_touch");
    }
    move(1240, 700);
    run(6.0);
    shot("25_music_tune");
    run(24.0);
    save_wav("music_tune", music_from, now);
    key(APP_KEY_ESC);
    run(1.0);

    key('3');
    run(1.2);
    move(700, 632);
    shot("13_lookback");
    key(APP_KEY_ESC);
    run(1.0);
    be_demo_away(1);
    run(1.2);
    shot("14_away");
    be_demo_away(0);
    run(1.0);
    shot("15_back");

    /* the lantern at rest, then woken by a touch that presses nothing */
    app_set_idle_after(2.0);
    run(7.0);
    shot("26_rest");
    click();
    run(0.2);
    shot("27_woken");
    run(1.0);
    shot("28_home_again");
    save_wav("whole_run", 0.0, now);
    return 0;
}
