/*
 * Havenby Lantern - ui, the part a person sees.
 *
 * A small terminal client. It keeps no data of its own: every answer goes
 * to scored in one synchronous message. If scored is restarting, the same
 * message (same id) is sent again until it is answered, so a crash in the
 * middle of a check-in costs the person nothing.
 *
 * Usage:
 *   lantern_ui                       interactive menu
 *   lantern_ui mood <1-5>            one daily check-in
 *   lantern_ui phq9 <9 digits 0-3>   one PHQ-9, for example 012301230
 *   lantern_ui gad7 <7 digits 0-3>   one GAD-7
 *   lantern_ui history               recent history
 *   lantern_ui export [file]         write a summary the person can take along
 * Add "--day N" to any submission to date it N days from today (demo aid).
 *
 * The wording of the questions here is shortened to topic labels. A real
 * deployment must show the official wording of each questionnaire.
 */
#include "lantern_qnx.h"

#include <ctype.h>
#include <inttypes.h>

#include "rules.h"

#define SEND_TIMEOUT_NS 2000000000ull /* per attempt            */
#define SEND_ATTEMPTS   50            /* about 5 s of patience  */

static int score_coid = -1;
static int day_offset;

static const char *LANTERN_LIT =
    "        _____\n"
    "       /_____\\\n"
    "       | . . |\n"
    "       | \\*/ |      Havenby Lantern\n"
    "       | /*\\ |      a light that stays on\n"
    "       |_____|\n"
    "       \\_____/\n";

static const char *PHQ9_TOPICS[9] = {
    "little interest or pleasure in doing things",
    "feeling down or hopeless",
    "trouble with sleep",
    "feeling tired or low on energy",
    "changes in appetite",
    "feeling bad about yourself",
    "trouble concentrating",
    "moving or speaking slowly, or being restless",
    "thoughts of hurting yourself",
};

static const char *GAD7_TOPICS[7] = {
    "feeling nervous or on edge",
    "not being able to stop worrying",
    "worrying too much about different things",
    "trouble relaxing",
    "being so restless it is hard to sit still",
    "becoming easily annoyed",
    "feeling afraid something awful might happen",
};

static uint64_t new_id(void)
{
    return ((uint64_t)time(NULL) << 24) ^ (mono_ns() & 0xFFFFFFu) ^
           ((uint64_t)getpid() << 40);
}

static int64_t stamp(void)
{
    return (int64_t)time(NULL) + (int64_t)day_offset * 86400;
}

/*
 * Send until answered. The id inside the message makes repeats harmless.
 * Returns 0 on success; on failure errno says why.
 */
static int send_patiently(const void *msg, size_t len, void *reply,
                          size_t rlen)
{
    int told = 0;
    for (int attempt = 0; attempt < SEND_ATTEMPTS; attempt++) {
        if (score_coid == -1) {
            score_coid = name_open(LANTERN_SCORE_NAME, 0);
        }
        if (score_coid != -1) {
            if (msg_send_timeout(score_coid, msg, len, reply, rlen,
                                 SEND_TIMEOUT_NS) != -1) {
                return 0;
            }
            if (errno == EAGAIN || errno == EIO || errno == EBADMSG ||
                errno == ENOSYS) {
                return -1; /* scored answered with a real error */
            }
            name_close(score_coid);
            score_coid = -1;
        }
        if (!told) {
            printf("  (the lantern flickered - one moment...)\n");
            told = 1;
        }
        usleep(100000);
    }
    errno = ETIMEDOUT;
    return -1;
}

static void show_resources(void)
{
    char path[256];
    const char *dir = getenv("LANTERN_DATA");
    snprintf(path, sizeof(path), "%s/resources.txt",
             (dir && dir[0]) ? dir : "/data/lantern");
    FILE *f = fopen(path, "r");
    if (f != NULL) { /* a site can install its own local numbers */
        char line[200];
        while (fgets(line, sizeof(line), f) != NULL) {
            printf("    %s", line);
        }
        fclose(f);
        printf("\n");
        return;
    }
    printf("    You do not have to carry this alone. People who will listen:\n"
           "      1925  Mental health support line (Taiwan, 24 hours)\n"
           "      1995  Lifeline (Taiwan)\n"
           "      1980  Teacher Chang counselling line (Taiwan)\n"
           "    If you are in immediate danger, call your local emergency "
           "number.\n");
}

static void show_result(int scale, const lmsg_reply_t *r)
{
    if (r->status == LSTATUS_INVALID) {
        printf("  That answer could not be read. Nothing was saved.\n");
        return;
    }
    if (scale != 0) {
        printf("  %s total: %u (%s)\n", lrules_scale_name(scale),
               (unsigned)r->total, lrules_band_name(scale, r->band));
    }
    switch (r->level) {
    case LLEVEL_NONE:
        printf("  Thank you. The lantern is lit for today.\n");
        break;
    case LLEVEL_CARE:
        printf("  Thank you for telling the lantern.\n"
               "  It has noticed things have been heavier lately (%s).\n"
               "  Be gentle with yourself today. Talking to someone you "
               "trust can help.\n", lrules_reason_text(r->reason));
        break;
    default:
        printf("  Thank you for being honest. That took courage.\n");
        show_resources();
        if (r->alert_state == LALERT_DELIVERED) {
            printf("  A caregiver has been let know (confirmed in %u us).\n",
                   (unsigned)r->latency_us);
        } else {
            printf("  A caregiver will be let know. The lantern keeps "
                   "trying until it is confirmed.\n");
        }
        break;
    }
    printf("  This is a prompt for reflection and support, "
           "not a diagnosis.\n");
    if (r->status == LSTATUS_DUPLICATE) {
        printf("  (This entry was already saved; it was not counted "
               "twice.)\n");
    }
}

static int submit_mood(int mood)
{
    lmsg_mood_t m;
    lmsg_reply_t r;
    memset(&m, 0, sizeof(m));
    memset(&r, 0, sizeof(r));
    m.hdr.type = LMSG_MOOD;
    m.id = new_id();
    m.when_s = stamp();
    m.mood = (uint8_t)mood;
    if (send_patiently(&m, sizeof(m), &r, sizeof(r)) != 0) {
        printf("  The lantern could not save this (%s). Please tell a "
               "caregiver.\n", strerror(errno));
        return -1;
    }
    show_result(0, &r);
    return 0;
}

static int submit_scale(int scale, const uint8_t *items, int n)
{
    lmsg_scale_t m;
    lmsg_reply_t r;
    memset(&m, 0, sizeof(m));
    memset(&r, 0, sizeof(r));
    m.hdr.type = LMSG_SCALE;
    m.id = new_id();
    m.when_s = stamp();
    m.scale = (uint8_t)scale;
    m.n = (uint8_t)n;
    memcpy(m.item, items, (size_t)n);
    if (send_patiently(&m, sizeof(m), &r, sizeof(r)) != 0) {
        printf("  The lantern could not save this (%s). Please tell a "
               "caregiver.\n", strerror(errno));
        return -1;
    }
    show_result(scale, &r);
    return 0;
}

static int fetch_history(lmsg_history_reply_t *h)
{
    lmsg_hdr_t q = { LMSG_HISTORY, 0 };
    memset(h, 0, sizeof(*h));
    return send_patiently(&q, sizeof(q), h, sizeof(*h));
}

static void print_history(FILE *out, const lmsg_history_reply_t *h)
{
    fprintf(out, "Daily mood, oldest first (1 very low .. 5 good):");
    for (int i = 0; i < h->n_mood; i++) fprintf(out, " %u", h->mood[i]);
    fprintf(out, "%s\n", h->n_mood ? "" : " none yet");

    fprintf(out, "PHQ-9 totals, oldest first (0-27):");
    for (int i = 0; i < h->n_phq9; i++) fprintf(out, " %u", h->phq9[i]);
    fprintf(out, "%s\n", h->n_phq9 ? "" : " none yet");

    fprintf(out, "GAD-7 totals, oldest first (0-21):");
    for (int i = 0; i < h->n_gad7; i++) fprintf(out, " %u", h->gad7[i]);
    fprintf(out, "%s\n", h->n_gad7 ? "" : " none yet");
}

static int show_history(void)
{
    lmsg_history_reply_t h;
    if (fetch_history(&h) != 0) {
        printf("  The lantern could not read its history (%s).\n",
               strerror(errno));
        return -1;
    }
    print_history(stdout, &h);
    printf("Alerts still waiting for confirmation: %u\n",
           (unsigned)h.pending_alerts);
    return 0;
}

/*
 * The only way data leaves the device: the person asks for a summary file.
 * It holds totals and the mood trend, never individual answers.
 */
static int export_summary(const char *file)
{
    lmsg_history_reply_t h;
    if (fetch_history(&h) != 0) {
        printf("  The lantern could not read its history (%s).\n",
               strerror(errno));
        return -1;
    }
    FILE *out = fopen(file, "w");
    if (out == NULL) {
        printf("  Could not write %s (%s).\n", file, strerror(errno));
        return -1;
    }
    fprintf(out, "Havenby Lantern summary\n"
                 "Totals and trend only. Individual answers are never "
                 "stored or exported.\n"
                 "For reflection and conversation with a professional. "
                 "Not a diagnosis.\n\n");
    print_history(out, &h);
    fclose(out);
    printf("  Summary written to %s. It is yours to keep or share.\n", file);
    return 0;
}

static int parse_digits(const char *s, uint8_t *items, int n)
{
    if ((int)strlen(s) != n) {
        return -1;
    }
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '3') {
            return -1;
        }
        items[i] = (uint8_t)(s[i] - '0');
    }
    return 0;
}

/* Read one number in [lo, hi] from the terminal. -1 on end of input. */
static int ask_number(const char *prompt, int lo, int hi)
{
    char line[64];
    for (;;) {
        printf("%s", prompt);
        fflush(stdout);
        if (fgets(line, sizeof(line), stdin) == NULL) {
            return -1;
        }
        char *p = line;
        while (isspace((unsigned char)*p)) p++;
        if (isdigit((unsigned char)*p)) {
            int v = atoi(p);
            if (v >= lo && v <= hi) {
                return v;
            }
        }
        printf("  Please type a number from %d to %d.\n", lo, hi);
    }
}

static int ask_scale(int scale)
{
    const char **topics = (scale == LSCALE_PHQ9) ? PHQ9_TOPICS : GAD7_TOPICS;
    int n = lrules_item_count(scale);
    uint8_t items[LANTERN_MAX_ITEMS];

    printf("\nOver the last two weeks, how often were you bothered by each "
           "of these?\n  0 not at all   1 several days   "
           "2 more than half the days   3 nearly every day\n\n");
    for (int i = 0; i < n; i++) {
        char prompt[160];
        snprintf(prompt, sizeof(prompt), "  %d/%d  %s: ", i + 1, n, topics[i]);
        int v = ask_number(prompt, 0, 3);
        if (v < 0) {
            return -1;
        }
        items[i] = (uint8_t)v;
    }
    printf("\n");
    return submit_scale(scale, items, n);
}

static void menu(void)
{
    printf("\n%s\n", LANTERN_LIT);
    for (;;) {
        printf("\n  1  How are you today? (daily check-in)\n"
               "  2  Weekly reflection: mood (PHQ-9)\n"
               "  3  Weekly reflection: worry (GAD-7)\n"
               "  4  Look back\n"
               "  5  Take a summary with you\n"
               "  0  Leave the lantern on and go\n");
        int c = ask_number("\n> ", 0, 5);
        if (c <= 0) {
            printf("\n  The lantern stays on. Good night.\n");
            return;
        }
        if (c == 1) {
            int m = ask_number("  From 1 (very low) to 5 (good), how is "
                               "today? ", 1, 5);
            if (m > 0) {
                printf("\n");
                submit_mood(m);
            }
        } else if (c == 2) {
            ask_scale(LSCALE_PHQ9);
        } else if (c == 3) {
            ask_scale(LSCALE_GAD7);
        } else if (c == 4) {
            printf("\n");
            show_history();
        } else {
            printf("\n");
            export_summary("lantern_summary.txt");
        }
    }
}

static int usage(void)
{
    fprintf(stderr,
            "usage: lantern_ui [--day N] [mood <1-5> | phq9 <9 digits> | "
            "gad7 <7 digits> | history | export [file]]\n");
    return EXIT_FAILURE;
}

int main(int argc, char **argv)
{
    uint8_t items[LANTERN_MAX_ITEMS];
    int i = 1;

    setvbuf(stdout, NULL, _IOLBF, 0);

    while (i < argc && strcmp(argv[i], "--day") == 0) {
        if (i + 1 >= argc) {
            return usage();
        }
        day_offset = atoi(argv[i + 1]);
        i += 2;
    }
    if (i >= argc) {
        menu();
        return EXIT_SUCCESS;
    }

    const char *cmd = argv[i];
    const char *arg = (i + 1 < argc) ? argv[i + 1] : NULL;
    int rc;

    if (strcmp(cmd, "mood") == 0 && arg != NULL && strlen(arg) == 1 &&
        arg[0] >= '1' && arg[0] <= '5') {
        rc = submit_mood(arg[0] - '0');
    } else if (strcmp(cmd, "phq9") == 0 && arg != NULL &&
               parse_digits(arg, items, 9) == 0) {
        rc = submit_scale(LSCALE_PHQ9, items, 9);
    } else if (strcmp(cmd, "gad7") == 0 && arg != NULL &&
               parse_digits(arg, items, 7) == 0) {
        rc = submit_scale(LSCALE_GAD7, items, 7);
    } else if (strcmp(cmd, "history") == 0) {
        rc = show_history();
    } else if (strcmp(cmd, "export") == 0) {
        rc = export_summary(arg ? arg : "lantern_summary.txt");
    } else {
        return usage();
    }
    return (rc == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
