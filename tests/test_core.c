/*
 * Havenby Lantern - host unit tests for the OS-independent core:
 * rules, journal and state (including crash and replay cases).
 *
 * Build and run on any POSIX host:
 *   cc -std=c11 -Wall -Wextra -Iinclude tests/test_core.c src/rules.c \
 *      src/journal.c src/state.c -o test_core && ./test_core
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "journal.h"
#include "rules.h"
#include "state.h"

static int failures;
static int checks;

#define CHECK(cond)                                                       \
    do {                                                                  \
        checks++;                                                         \
        if (!(cond)) {                                                    \
            failures++;                                                   \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                 \
    } while (0)

static void items(uint8_t *dst, int n, const char *digits)
{
    for (int i = 0; i < n; i++) {
        dst[i] = (uint8_t)(digits[i] - '0');
    }
}

static void test_rules_scale(void)
{
    uint8_t a[9];
    lrule_result_t r;

    CHECK(lrules_item_count(LSCALE_PHQ9) == 9);
    CHECK(lrules_item_count(LSCALE_GAD7) == 7);
    CHECK(lrules_item_count(99) == 0);

    items(a, 9, "000000000");
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, NULL, 0);
    CHECK(r.total == 0 && r.level == LLEVEL_NONE && r.band == 0);

    items(a, 9, "111111100"); /* 7: mild, nothing fires */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, NULL, 0);
    CHECK(r.total == 7 && r.level == LLEVEL_NONE && r.band == 1);

    items(a, 9, "222222210"); /* 15: elevated */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, NULL, 0);
    CHECK(r.total == 15 && r.level == LLEVEL_SUPPORT);
    CHECK(r.reason == LREASON_TOTAL_ELEVATED && r.band == 3);

    items(a, 9, "333333200"); /* 20: severe */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, NULL, 0);
    CHECK(r.total == 20 && r.level == LLEVEL_HIGH);
    CHECK(r.reason == LREASON_TOTAL_SEVERE && r.band == 4);

    items(a, 9, "000000001"); /* item 9 = 1 with a low total */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, NULL, 0);
    CHECK(r.total == 1 && r.level == LLEVEL_SUPPORT);
    CHECK(r.reason == LREASON_SELF_HARM_ITEM);

    items(a, 9, "000000002"); /* item 9 = 2 is always HIGH */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, NULL, 0);
    CHECK(r.level == LLEVEL_HIGH && r.reason == LREASON_SELF_HARM_ITEM);

    items(a, 9, "333333303"); /* severe total and item 9: item is the reason */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, NULL, 0);
    CHECK(r.level == LLEVEL_HIGH && r.reason == LREASON_SELF_HARM_ITEM);

    items(a, 7, "3333330"); /* GAD-7 18: severe -> SUPPORT */
    r = lrules_eval_scale(LSCALE_GAD7, a, 7, NULL, 0);
    CHECK(r.total == 18 && r.level == LLEVEL_SUPPORT && r.band == 3);

    items(a, 7, "2222220"); /* GAD-7 12: moderate, nothing fires */
    r = lrules_eval_scale(LSCALE_GAD7, a, 7, NULL, 0);
    CHECK(r.total == 12 && r.level == LLEVEL_NONE && r.band == 2);

    /* Malformed input never produces a level. */
    a[0] = 4;
    CHECK(lrules_validate(LSCALE_GAD7, a, 7) == -1);
    r = lrules_eval_scale(LSCALE_GAD7, a, 7, NULL, 0);
    CHECK(r.level == LLEVEL_NONE && r.total == 0);
    items(a, 9, "000000000");
    CHECK(lrules_validate(LSCALE_PHQ9, a, 7) == -1);
    CHECK(lrules_validate(LSCALE_PHQ9, NULL, 9) == -1);
}

static void test_rules_trend(void)
{
    uint8_t a[9];
    lrule_result_t r;

    /* Jump of 5 or more since last time. */
    uint16_t prev1[] = { 4 };
    items(a, 9, "111111111"); /* 9, but item 9 = 1 -> SUPPORT wins */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, prev1, 1);
    CHECK(r.level == LLEVEL_SUPPORT);

    items(a, 9, "211111110"); /* 9, jump of 5 */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, prev1, 1);
    CHECK(r.total == 9 && r.level == LLEVEL_CARE && r.reason == LREASON_JUMP);

    items(a, 9, "111111110"); /* 8, jump of 4: nothing */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, prev1, 1);
    CHECK(r.total == 8 && r.level == LLEVEL_NONE);

    /* Two rises in a row. */
    uint16_t prev2[] = { 5, 7 };
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, prev2, 2);
    CHECK(r.level == LLEVEL_CARE && r.reason == LREASON_RISING);

    /* Rising but still minimal: ignored. */
    uint16_t prev3[] = { 1, 2 };
    items(a, 9, "111000000"); /* 3 */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, prev3, 2);
    CHECK(r.level == LLEVEL_NONE);

    /* Up then down: not rising. */
    uint16_t prev4[] = { 6, 12 };
    items(a, 9, "111111110"); /* 8 */
    r = lrules_eval_scale(LSCALE_PHQ9, a, 9, prev4, 2);
    CHECK(r.level == LLEVEL_NONE);
}

static void test_rules_mood(void)
{
    uint8_t m1[] = { 4, 3, 2, 2 };
    CHECK(lrules_eval_mood(m1, 4).level == LLEVEL_NONE);

    uint8_t m2[] = { 4, 2, 1, 2 };
    lrule_result_t r = lrules_eval_mood(m2, 4);
    CHECK(r.level == LLEVEL_CARE && r.reason == LREASON_LOW_MOOD_STREAK);

    uint8_t m3[] = { 2, 2, 2, 4 }; /* streak broken by today */
    CHECK(lrules_eval_mood(m3, 4).level == LLEVEL_NONE);

    uint8_t m4[] = { 5, 2, 1, 2, 2, 1, 2, 2 };
    CHECK(lrules_eval_mood(m4, 8).level == LLEVEL_SUPPORT);

    uint8_t m5[] = { 3, 2, 1, 2, 2, 1, 2 }; /* 6 low days */
    CHECK(lrules_eval_mood(m5, 7).level == LLEVEL_CARE);

    CHECK(lrules_eval_mood(NULL, 0).level == LLEVEL_NONE);
}

static int count_cb_n;
static char last_rec[LJOURNAL_LINE_MAX];

static void count_cb(const char *rec, void *arg)
{
    (void)arg;
    count_cb_n++;
    snprintf(last_rec, sizeof(last_rec), "%s", rec);
}

static void test_journal(const char *dir)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/j1.journal", dir);
    unlink(path);

    int bad = -1;
    CHECK(ljournal_replay(path, NULL, NULL, &bad) == 0 && bad == 0);

    ljournal_t j;
    CHECK(ljournal_open(&j, path) == 0);
    CHECK(ljournal_appendf(&j, "A %d %s", 1, "hello") == 0);
    CHECK(ljournal_appendf(&j, "B two\nlines") == 0); /* newline flattened */
    ljournal_close(&j);

    count_cb_n = 0;
    CHECK(ljournal_replay(path, count_cb, NULL, &bad) == 2 && bad == 0);
    CHECK(count_cb_n == 2 && strcmp(last_rec, "B two lines") == 0);

    /* Torn tail: half a record with no newline, as after a power cut. */
    int fd = open(path, O_WRONLY | O_APPEND);
    CHECK(fd != -1);
    CHECK(write(fd, "S 99 123 1 20 3", 15) == 15);
    close(fd);
    CHECK(ljournal_replay(path, count_cb, NULL, &bad) == 2 && bad == 1);

    /* Reopening must terminate the torn fragment first; otherwise the
     * next record would be glued to it and lost with it. */
    CHECK(ljournal_open(&j, path) == 0);
    CHECK(ljournal_appendf(&j, "C after tear") == 0);
    ljournal_close(&j);
    count_cb_n = 0;
    int good = ljournal_replay(path, count_cb, NULL, &bad);
    printf("  after torn tail + append: good=%d bad=%d\n", good, bad);
    CHECK(good == 3);

    /* A flipped byte in the middle only loses that one record. */
    FILE *f = fopen(path, "r+");
    CHECK(f != NULL);
    fseek(f, 2, SEEK_SET);
    fputc('9', f);
    fclose(f);
    good = ljournal_replay(path, NULL, NULL, &bad);
    CHECK(good == 2 && bad >= 1);
}

static void test_state(const char *dir)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/s1.journal", dir);
    unlink(path);

    lstate_t s;
    lrule_result_t r;
    uint8_t a[9];

    CHECK(lstate_open(&s, path, 1000) == 0);
    CHECK(s.replayed == 0 && s.n_pending == 0);

    /* Three low days -> CARE, no alert owed. */
    CHECK(lstate_add_mood(&s, 1, 100, 2, 1000, &r) == LSTATE_NEW);
    CHECK(lstate_add_mood(&s, 2, 200, 2, 1000, &r) == LSTATE_NEW);
    CHECK(r.level == LLEVEL_NONE);
    CHECK(lstate_add_mood(&s, 3, 300, 1, 1000, &r) == LSTATE_NEW);
    CHECK(r.level == LLEVEL_CARE && s.n_pending == 0);

    /* Resend of the same id: same answer, nothing added. */
    CHECK(lstate_add_mood(&s, 3, 300, 1, 1000, &r) == LSTATE_DUPLICATE);
    CHECK(r.level == LLEVEL_CARE && s.n_mood == 3);

    CHECK(lstate_add_mood(&s, 4, 400, 9, 1000, &r) == LSTATE_INVALID);
    CHECK(s.n_mood == 3);

    /* Elevated PHQ-9 -> SUPPORT, alert pending. */
    items(a, 9, "222222210");
    CHECK(lstate_add_scale(&s, 10, 500, LSCALE_PHQ9, a, 9, 2000, &r)
          == LSTATE_NEW);
    CHECK(r.level == LLEVEL_SUPPORT && s.n_pending == 1);
    CHECK(lstate_find_pending(&s, 10) != NULL);
    CHECK(lstate_find_pending(&s, 10)->t_trigger_ns == 2000);

    /* Severe PHQ-9 -> HIGH, second alert pending. */
    items(a, 9, "333333302");
    CHECK(lstate_add_scale(&s, 11, 600, LSCALE_PHQ9, a, 9, 3000, &r)
          == LSTATE_NEW);
    CHECK(r.level == LLEVEL_HIGH && s.n_pending == 2);

    /* Acknowledge the first one only, then "crash" (no clean shutdown). */
    CHECK(lstate_ack(&s, 10, 250) == 0);
    CHECK(s.n_pending == 1);
    close(s.journal.fd);

    /* Restart: history is back and exactly the unacknowledged alert is owed. */
    lstate_t t;
    CHECK(lstate_open(&t, path, 9000) == 0);
    CHECK(t.replayed == 6 && t.skipped == 0);
    CHECK(t.n_mood == 3 && t.n_phq9 == 2);
    CHECK(t.phq9[0] == 15 && t.phq9[1] == 23);
    CHECK(t.n_pending == 1 && t.pending[0].id == 11);
    CHECK(t.pending[0].level == LLEVEL_HIGH);
    CHECK(t.pending[0].t_trigger_ns == 9000);

    /* A resend that arrives after the restart is still recognised. */
    CHECK(lstate_add_scale(&t, 11, 600, LSCALE_PHQ9, a, 9, 9500, &r)
          == LSTATE_DUPLICATE);
    CHECK(r.level == LLEVEL_HIGH && t.n_phq9 == 2 && t.n_pending == 1);

    /* Trend carries across the restart: 15, 23 -> lower total, no rise. */
    items(a, 9, "111111110");
    CHECK(lstate_add_scale(&t, 12, 700, LSCALE_PHQ9, a, 9, 9600, &r)
          == LSTATE_NEW);
    CHECK(r.total == 8 && r.level == LLEVEL_NONE);

    CHECK(lstate_ack(&t, 11, 400) == 0);
    CHECK(t.n_pending == 0);
    CHECK(lstate_ack(&t, 11, 400) == 0); /* acking twice is harmless */
    lstate_close(&t);

    CHECK(lstate_open(&t, path, 1) == 0);
    CHECK(t.n_pending == 0 && t.n_phq9 == 3);
    lstate_close(&t);
}

static void test_state_full(const char *dir)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/s2.journal", dir);
    unlink(path);

    lstate_t s;
    lrule_result_t r;
    uint8_t a[9];
    items(a, 9, "000000002");

    CHECK(lstate_open(&s, path, 0) == 0);
    for (int i = 0; i < LSTATE_PENDING_MAX; i++) {
        CHECK(lstate_add_scale(&s, 1000 + (uint64_t)i, 1, LSCALE_PHQ9, a, 9,
                               0, &r) == LSTATE_NEW);
    }
    CHECK(s.n_pending == LSTATE_PENDING_MAX);
    /* One more would be an alert we cannot track: refuse it loudly. */
    CHECK(lstate_add_scale(&s, 5000, 1, LSCALE_PHQ9, a, 9, 0, &r)
          == LSTATE_FULL);
    /* A submission that raises no alert is still accepted. */
    items(a, 9, "000000000");
    CHECK(lstate_add_scale(&s, 5001, 1, LSCALE_PHQ9, a, 9, 0, &r)
          == LSTATE_NEW);
    lstate_close(&s);
}

int main(void)
{
    char dir[] = "/tmp/lantern_test_XXXXXX";
    if (mkdtemp(dir) == NULL) {
        perror("mkdtemp");
        return 2;
    }
    test_rules_scale();
    test_rules_trend();
    test_rules_mood();
    test_journal(dir);
    test_state(dir);
    test_state_full(dir);

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
