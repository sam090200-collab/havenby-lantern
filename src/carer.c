/*
 * Havenby Lantern - lantern_carer, the caregiver's end.
 *
 * In a real installation this would be a lamp and a buzzer at a nurses'
 * station, or a pager. Here it is a small terminal program, meant to run in
 * its own window beside the lantern: it shows the alerts nobody has seen
 * yet, makes a sound when a new one arrives, repeats the sound while any are
 * waiting, and lets a caregiver mark an alert as seen.
 *
 * It keeps no state of its own. "Open" and "seen" live in the alert
 * server's journal, so this program, the alert server, or both can be
 * restarted at any time and the list comes back as it was. It only ever
 * asks; the alert server answers at once and never waits for it.
 *
 *   lantern_carer              the station (Enter marks the oldest as seen)
 *   lantern_carer list         print what is waiting, once
 *   lantern_carer seen         mark the oldest as seen
 *   lantern_carer seen all     mark everything as seen
 */
#include "lantern_qnx.h"

#include <inttypes.h>
#include <signal.h>
#include <sys/select.h>

#include "rules.h"
#include "sound.h"

#define ASK_TIMEOUT_NS 150000000ull
#define POLL_MS        250

static int alert_coid = -1;
static volatile sig_atomic_t stop;

static void on_signal(int sig)
{
    (void)sig;
    stop = 1; /* the station's loop ends and closes the sound device properly */
}

/* 1 answered, 0 the alert server is away just now, -1 it refused */
static int ask(const void *msg, size_t len, lmsg_carer_reply_t *r)
{
    if (alert_coid == -1) {
        alert_coid = name_open(LANTERN_ALERT_NAME, 0);
        if (alert_coid == -1) {
            return 0;
        }
    }
    if (msg_send_timeout(alert_coid, msg, len, r, sizeof(*r), ASK_TIMEOUT_NS) != -1) {
        return 1;
    }
    if (errno == EIO || errno == EBADMSG || errno == ENOSYS) {
        return -1;
    }
    name_close(alert_coid); /* it may have been replaced; look it up again */
    alert_coid = -1;
    return 0;
}

static int poll_open(lmsg_carer_reply_t *r)
{
    lmsg_hdr_t q = { LMSG_CARER_POLL, 0 };
    return ask(&q, sizeof(q), r);
}

static int mark_seen(uint64_t id, lmsg_carer_reply_t *r)
{
    lmsg_carer_seen_t m;
    memset(&m, 0, sizeof(m));
    m.hdr.type = LMSG_CARER_SEEN;
    m.id = id;
    return ask(&m, sizeof(m), r);
}

static void clock_text(int64_t when_s, char *buf, size_t n)
{
    time_t t = (time_t)when_s;
    struct tm tmv;
    if (localtime_r(&t, &tmv) != NULL) {
        strftime(buf, n, "%d %b %H:%M", &tmv);
    } else {
        snprintf(buf, n, "?");
    }
}

static void print_list(const lmsg_carer_reply_t *r, int colour)
{
    for (unsigned i = 0; i < r->n_open && i < LANTERN_OPEN_SHOWN; i++) {
        const lcarer_alert_t *a = &r->open[i];
        char when[32];
        clock_text(a->when_s, when, sizeof(when));
        if (colour) {
            printf("   %s %-7s \033[0m  %-42s %s\r\n",
                   a->level >= LLEVEL_HIGH ? "\033[1;97;41m" : "\033[1;30;43m",
                   lrules_level_name(a->level), lrules_reason_text(a->reason), when);
        } else {
            printf("  %-7s  %-42s %s  id=%" PRIu64 "\n", lrules_level_name(a->level),
                   lrules_reason_text(a->reason), when, a->id);
        }
    }
    if (r->n_open > LANTERN_OPEN_SHOWN) {
        printf("   ... and %u more\r\n", r->n_open - LANTERN_OPEN_SHOWN);
    }
}

static void paint(const lmsg_carer_reply_t *r, int reachable)
{
    printf("\033[2J\033[H\r\n   \033[1mCAREGIVER STATION\033[0m   \xC2\xB7   Havenby Lantern\r\n"
           "   ------------------------------------------------------------------\r\n\r\n");
    if (!reachable) {
        printf("   \033[33mThe lantern's alert server is not answering. Still trying.\033[0m\r\n");
    } else if (r->n_open == 0) {
        printf("   \033[32mAll quiet.\033[0m  %u alert%s on record, all seen.\r\n", r->n_total,
               r->n_total == 1 ? "" : "s");
    } else {
        print_list(r, 1);
        printf("\r\n   %u waiting. Press Enter when you have seen the oldest one.\r\n", r->n_open);
    }
    fflush(stdout);
}

static int station(void)
{
    lmsg_carer_reply_t r, shown;
    int shown_reach = -1, have_sound, watch_keys = 1;
    uint64_t newest = 0;
    double last_sound = 0.0;

    memset(&shown, 0xFF, sizeof(shown));
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    signal(SIGINT, on_signal);
    have_sound = sound_start();
    while (!stop) {
        int reach = poll_open(&r) == 1;
        double now = (double)mono_ns() / 1e9;
        if (reach) {
            /* something new since the last look? */
            uint64_t last = r.n_open ? r.open[(r.n_open < LANTERN_OPEN_SHOWN ? r.n_open
                                                                              : LANTERN_OPEN_SHOWN) - 1].id
                                     : 0;
            int high = 0;
            for (unsigned i = 0; i < r.n_open && i < LANTERN_OPEN_SHOWN; i++) {
                high |= r.open[i].level >= LLEVEL_HIGH;
            }
            int fresh = r.n_open > 0 && (last != newest || r.n_open > shown.n_open);
            /* say it once on arrival, then again every few seconds until seen */
            if (r.n_open > 0 && (fresh || now - last_sound > (high ? 6.0 : 12.0))) {
                if (have_sound && sound_on()) {
                    sound_alert(high);
                } else {
                    printf("\a");
                }
                last_sound = now;
            }
            newest = last;
        }
        if (reach != shown_reach || (reach && memcmp(&r, &shown, sizeof(r)) != 0)) {
            paint(&r, reach);
            shown = r;
            shown_reach = reach;
        }

        /* wait a quarter of a second, or until Enter */
        fd_set fds;
        struct timeval tv = { 0, POLL_MS * 1000 };
        FD_ZERO(&fds);
        if (watch_keys) {
            FD_SET(STDIN_FILENO, &fds);
        }
        if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) > 0) {
            char buf[64];
            ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
            if (n <= 0) {
                watch_keys = 0; /* no keyboard here; keep showing */
            } else if (buf[0] == 'q' || buf[0] == 'Q') {
                break;
            } else if (reach && r.n_open > 0) {
                lmsg_carer_reply_t after;
                mark_seen(r.open[0].id, &after);
                memset(&shown, 0xFF, sizeof(shown)); /* repaint */
            }
        }
    }
    sound_stop();
    return EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    lmsg_carer_reply_t r;
    setvbuf(stdout, NULL, _IOLBF, 0);

    if (argc == 1) {
        return station();
    }
    if (strcmp(argv[1], "list") == 0) {
        if (poll_open(&r) != 1) {
            printf("the alert server is not answering\n");
            return EXIT_FAILURE;
        }
        printf("%u waiting, %u on record\n", r.n_open, r.n_total);
        print_list(&r, 0);
        return EXIT_SUCCESS;
    }
    if (strcmp(argv[1], "seen") == 0) {
        int all = argc > 2 && strcmp(argv[2], "all") == 0;
        do {
            if (poll_open(&r) != 1) {
                printf("the alert server is not answering\n");
                return EXIT_FAILURE;
            }
            if (r.n_open == 0) {
                break;
            }
            uint64_t id = r.open[0].id;
            lmsg_carer_reply_t after;
            if (mark_seen(id, &after) != 1) {
                printf("could not mark id=%" PRIu64 " as seen\n", id);
                return EXIT_FAILURE;
            }
            printf("seen id=%" PRIu64 ", %u still waiting\n", id, after.n_open);
        } while (all);
        return EXIT_SUCCESS;
    }
    fprintf(stderr, "usage: lantern_carer [list | seen [all]]\n");
    return EXIT_FAILURE;
}
