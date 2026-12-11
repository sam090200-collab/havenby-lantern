/*
 * Havenby Lantern - scored, the scoring server.
 *
 * Receives daily mood check-ins and weekly questionnaires, applies the
 * rules, and owns every alert until alertd has acknowledged it:
 *
 *   1. the submission and its result are written to the journal (one line,
 *      fsync'd) before anything else happens;
 *   2. an alert is sent to alertd at high priority with a kernel timeout;
 *   3. only alertd's reply turns "pending" into "acknowledged".
 *
 * If alertd is down or stopped, the alert stays pending and every tick
 * (100 ms) retries it. If this process dies, the watchman restarts it, the
 * journal is replayed and the pending alerts are sent.
 */
#include "lantern_qnx.h"

#include <inttypes.h>

#include "rules.h"
#include "state.h"

#define ALERT_TIMEOUT_NS  200000000ull /* 200 ms per attempt  */

static lstate_t state;
static int      alert_coid = -1;
static int      watch_coid = -1;

/* Send one pending alert. 0 once alertd has acknowledged it. */
static int send_alert(const lpending_t *p, uint32_t *latency_us)
{
    if (alert_coid == -1) {
        alert_coid = name_open(LANTERN_ALERT_NAME, 0);
        if (alert_coid == -1) {
            return -1;
        }
    }

    lmsg_alert_t a;
    memset(&a, 0, sizeof(a));
    a.hdr.type = LMSG_ALERT;
    a.id = p->id;
    a.when_s = p->when_s;
    a.level = p->level;
    a.reason = p->reason;
    a.t_trigger_ns = p->t_trigger_ns;

    lmsg_reply_t r;
    memset(&r, 0, sizeof(r));

    /* The alert leaves at high priority; alertd's receiving thread inherits
     * it, so nothing at normal priority can stand in the way. */
    pthread_setschedprio(pthread_self(), LANTERN_PRIO_ALERT);
    long rc = msg_send_timeout(alert_coid, &a, sizeof(a), &r, sizeof(r),
                               ALERT_TIMEOUT_NS);
    int err = errno;
    uint64_t now = mono_ns();
    pthread_setschedprio(pthread_self(), LANTERN_PRIO_NORMAL);

    if (rc == -1) {
        printf("[scored %10.1f ms] alert id=%" PRIu64 " not acknowledged "
               "(%s); kept pending\n", log_ms(), p->id, strerror(err));
        name_close(alert_coid);
        alert_coid = -1;
        return -1;
    }
    uint64_t us = (now >= p->t_trigger_ns) ? (now - p->t_trigger_ns) / 1000u
                                           : 0;
    *latency_us = (us > UINT32_MAX) ? UINT32_MAX : (uint32_t)us;
    return 0;
}

/* Try every pending alert, oldest first. Stops at the first failure. */
static void flush_pending(void)
{
    while (state.n_pending > 0) {
        lpending_t p = state.pending[0];
        uint32_t latency_us = 0;
        if (send_alert(&p, &latency_us) != 0) {
            return;
        }
        if (lstate_ack(&state, p.id, latency_us) != 0) {
            perror("[scored] journal ack");
            return;
        }
        printf("[scored %10.1f ms] alert id=%" PRIu64 " acknowledged after "
               "%u us\n", log_ms(), p.id, (unsigned)latency_us);
    }
}

/* Common tail of both submission kinds: deliver the alert if one is owed. */
static void finish(long rcvid, int rc, uint64_t id, const lrule_result_t *res)
{
    lmsg_reply_t reply;
    memset(&reply, 0, sizeof(reply));

    switch (rc) {
    case LSTATE_INVALID:
        reply.status = LSTATUS_INVALID;
        MsgReply(rcvid, EOK, &reply, sizeof(reply));
        return;
    case LSTATE_FULL:
        MsgError(rcvid, EAGAIN);
        return;
    case LSTATE_IOERROR:
        MsgError(rcvid, EIO);
        return;
    default:
        break;
    }

    reply.status = (rc == LSTATE_DUPLICATE) ? LSTATUS_DUPLICATE : LSTATUS_OK;
    reply.level = res->level;
    reply.reason = res->reason;
    reply.band = res->band;
    reply.total = res->total;
    reply.alert_state = LALERT_NONE;

    if (res->level >= LLEVEL_SUPPORT) {
        const lpending_t *p = lstate_find_pending(&state, id);
        if (p == NULL) {
            reply.alert_state = LALERT_DELIVERED; /* acknowledged earlier */
        } else {
            lpending_t copy = *p;
            uint32_t latency_us = 0;
            if (send_alert(&copy, &latency_us) == 0 &&
                lstate_ack(&state, id, latency_us) == 0) {
                reply.alert_state = LALERT_DELIVERED;
                reply.latency_us = latency_us;
            } else {
                reply.alert_state = LALERT_PENDING;
            }
        }
    }
    reply.t_ack_ns = mono_ns();
    MsgReply(rcvid, EOK, &reply, sizeof(reply));
}

static void copy_tail_u8(uint8_t *dst, uint8_t *count, const uint8_t *src,
                         int n)
{
    int k = (n > LANTERN_HIST_MAX) ? LANTERN_HIST_MAX : n;
    memcpy(dst, src + (n - k), (size_t)k * sizeof(dst[0]));
    *count = (uint8_t)k;
}

static void copy_tail_u16(uint16_t *dst, uint8_t *count, const uint16_t *src,
                          int n)
{
    int k = (n > LANTERN_HIST_MAX) ? LANTERN_HIST_MAX : n;
    memcpy(dst, src + (n - k), (size_t)k * sizeof(dst[0]));
    *count = (uint8_t)k;
}

int main(void)
{
    union {
        uint16_t      type;
        lmsg_hdr_t    hdr;
        struct _pulse pulse;
        lmsg_mood_t   mood;
        lmsg_scale_t  scale;
        char          pad[128];
    } msg;
    struct _msg_info info;
    char path[256];

    setvbuf(stdout, NULL, _IOLBF, 0);

    const char *dir = lantern_data_dir();
    if (dir == NULL) {
        perror("[scored] data directory");
        return EXIT_FAILURE;
    }
    snprintf(path, sizeof(path), "%s/lantern.journal", dir);
    if (lstate_open(&state, path, mono_ns()) != 0) {
        perror("[scored] journal");
        return EXIT_FAILURE;
    }

    name_attach_t *att = name_attach(NULL, LANTERN_SCORE_NAME, 0);
    if (att == NULL) {
        perror("[scored] name_attach");
        return EXIT_FAILURE;
    }

    /* A periodic pulse on our own channel drives retries and heartbeats. */
    if (lantern_tick_start(att->chid, LANTERN_PRIO_WATCH) == -1) {
        perror("[scored] tick timer");
        return EXIT_FAILURE;
    }

    printf("[scored %10.1f ms] ready pid=%d, replayed %d records "
           "(%d torn lines skipped), %d alerts pending\n", log_ms(),
           (int)getpid(), state.replayed, state.skipped, state.n_pending);
    lantern_heartbeat(&watch_coid); /* tell the watchman at once */

    /* Anything left over from before a crash goes out first. */
    flush_pending();

    for (;;) {
        long rcvid = MsgReceive(att->chid, &msg, sizeof(msg), &info);
        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("[scored] MsgReceive");
            break;
        }
        if (rcvid == 0) { /* pulse */
            switch (msg.pulse.code) {
            case LPULSE_TICK:
                lantern_heartbeat(&watch_coid);
                flush_pending();
                break;
            case _PULSE_CODE_DISCONNECT: /* a client went away */
                ConnectDetach(msg.pulse.scoid);
                break;
            case _PULSE_CODE_COIDDEATH: { /* something we connect to died */
                int dead = msg.pulse.value.sival_int;
                if (dead == alert_coid) {
                    name_close(alert_coid);
                    alert_coid = -1;
                } else if (dead == watch_coid) {
                    name_close(watch_coid);
                    watch_coid = -1;
                }
                break;
            }
            default: /* _PULSE_CODE_UNBLOCK: we always reply before the next
                      * receive, so the client already has its answer */
                break;
            }
            continue;
        }

        lrule_result_t res = { 0, 0, 0, 0 };

        switch (msg.type) {
        case _IO_CONNECT: /* sent by name_open() */
            MsgReply(rcvid, EOK, NULL, 0);
            break;

        case LMSG_PING: {
            lmsg_reply_t reply;
            memset(&reply, 0, sizeof(reply));
            reply.t_ack_ns = mono_ns();
            MsgReply(rcvid, EOK, &reply, sizeof(reply));
            break;
        }

        case LMSG_MOOD: {
            if ((size_t)info.msglen < sizeof(lmsg_mood_t)) {
                MsgError(rcvid, EBADMSG);
                break;
            }
            int rc = lstate_add_mood(&state, msg.mood.id, msg.mood.when_s,
                                     msg.mood.mood, mono_ns(), &res);
            finish(rcvid, rc, msg.mood.id, &res);
            break;
        }

        case LMSG_SCALE: {
            if ((size_t)info.msglen < sizeof(lmsg_scale_t)) {
                MsgError(rcvid, EBADMSG);
                break;
            }
            int rc = lstate_add_scale(&state, msg.scale.id, msg.scale.when_s,
                                      msg.scale.scale, msg.scale.item,
                                      msg.scale.n, mono_ns(), &res);
            finish(rcvid, rc, msg.scale.id, &res);
            break;
        }

        case LMSG_HISTORY: {
            lmsg_history_reply_t h;
            memset(&h, 0, sizeof(h));
            copy_tail_u8(h.mood, &h.n_mood, state.mood, state.n_mood);
            copy_tail_u16(h.phq9, &h.n_phq9, state.phq9, state.n_phq9);
            copy_tail_u16(h.gad7, &h.n_gad7, state.gad7, state.n_gad7);
            h.pending_alerts = (uint8_t)((state.n_pending > 255)
                                             ? 255 : state.n_pending);
            MsgReply(rcvid, EOK, &h, sizeof(h));
            break;
        }

        default:
            MsgError(rcvid, ENOSYS);
            break;
        }
    }

    name_detach(att, 0);
    lstate_close(&state);
    return EXIT_FAILURE;
}
