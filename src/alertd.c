/*
 * Havenby Lantern - alertd, the alert server.
 *
 * The one job of this process: once it has replied to an alert, that alert
 * is on disk and has been announced. It keeps no other state, so it can be
 * killed and restarted at any time. The sender keeps every alert until it
 * sees our reply, and we recognise an alert we have already handled by its
 * id, so a resend after a crash is harmless.
 *
 * It also answers the caregiver station: which alerts has nobody seen yet,
 * and "this one has been seen". Those are ordinary questions answered at
 * once; this server never sends to the station and never waits for it.
 *
 * The receive thread inherits the priority of whoever sends to it (QNX
 * message passing does this for us), so an alert sent at high priority is
 * handled at high priority even while the machine is busy.
 */
#include "lantern_qnx.h"

#include <inttypes.h>

#include "journal.h"
#include "rules.h"

#define SEEN_MAX 512

static int      watch_coid = -1;
static uint64_t seen[SEEN_MAX];
static int      n_seen;
static int      seen_next;

/* Alerts on record that no caregiver has marked as seen, oldest first. */
#define OPEN_MAX 64
static lcarer_alert_t open_list[OPEN_MAX];
static int            n_open;
static unsigned       n_total;

static void open_add(uint64_t id, int64_t when_s, unsigned level, unsigned reason)
{
    if (n_open == OPEN_MAX) { /* full: the oldest gives way; it stays in the journal */
        memmove(&open_list[0], &open_list[1], sizeof(open_list[0]) * (OPEN_MAX - 1));
        n_open--;
    }
    memset(&open_list[n_open], 0, sizeof(open_list[0]));
    open_list[n_open].id = id;
    open_list[n_open].when_s = when_s;
    open_list[n_open].level = (uint8_t)level;
    open_list[n_open].reason = (uint8_t)reason;
    n_open++;
}

static int open_remove(uint64_t id)
{
    for (int i = 0; i < n_open; i++) {
        if (open_list[i].id == id) {
            memmove(&open_list[i], &open_list[i + 1],
                    sizeof(open_list[0]) * (size_t)(n_open - i - 1));
            n_open--;
            return 1;
        }
    }
    return 0;
}

static int was_seen(uint64_t id)
{
    for (int i = 0; i < n_seen; i++) {
        if (seen[i] == id) {
            return 1;
        }
    }
    return 0;
}

static void mark_seen(uint64_t id)
{
    seen[seen_next] = id;
    seen_next = (seen_next + 1) % SEEN_MAX;
    if (n_seen < SEEN_MAX) {
        n_seen++;
    }
}

static void replay_cb(const char *rec, void *arg)
{
    (void)arg;
    uint64_t id;
    int64_t when_s;
    unsigned level, reason;
    if (sscanf(rec, "A %" SCNu64 " %" SCNd64 " %u %u", &id, &when_s, &level, &reason) == 4) {
        mark_seen(id);
        open_add(id, when_s, level, reason);
        n_total++;
    } else if (sscanf(rec, "C %" SCNu64, &id) == 1) {
        open_remove(id); /* a caregiver saw it */
    }
}

/*
 * Where a real installation tells a human: light the lamp, page the
 * caregiver station. Here it prints one line. It runs after the reply, so
 * a slow console can never delay the acknowledgement.
 */
static void announce(const lmsg_alert_t *a, uint32_t latency_us, int duplicate)
{
    printf("[alertd %10.1f ms] %s level=%s reason=\"%s\" id=%" PRIu64
           " latency=%u us\n",
           log_ms(), duplicate ? "duplicate (already journalled)" : "*** ALERT",
           lrules_level_name(a->level), lrules_reason_text(a->reason),
           a->id, (unsigned)latency_us);
}

int main(void)
{
    union {
        uint16_t      type;
        lmsg_hdr_t    hdr;
        struct _pulse pulse;
        lmsg_alert_t  alert;
        lmsg_bench_t  bench;
        lmsg_carer_seen_t carer_seen;
        char          pad[128];
    } msg;
    struct _msg_info info;
    char path[256];

    setvbuf(stdout, NULL, _IOLBF, 0);

    const char *dir = lantern_data_dir();
    if (dir == NULL) {
        perror("[alertd] data directory");
        return EXIT_FAILURE;
    }
    snprintf(path, sizeof(path), "%s/alerts.journal", dir);

    int bad = 0;
    int n = ljournal_replay(path, replay_cb, NULL, &bad);
    ljournal_t journal;
    if (n < 0 || ljournal_open(&journal, path) != 0) {
        perror("[alertd] journal");
        return EXIT_FAILURE;
    }

    name_attach_t *att = name_attach(NULL, LANTERN_ALERT_NAME, 0);
    if (att == NULL) {
        perror("[alertd] name_attach");
        return EXIT_FAILURE;
    }
    if (lantern_tick_start(att->chid, LANTERN_PRIO_WATCH) == -1) {
        perror("[alertd] tick timer");
        return EXIT_FAILURE;
    }
    printf("[alertd %10.1f ms] ready pid=%d, %u alerts on record, "
           "%d not yet seen by a caregiver, %d torn lines skipped\n",
           log_ms(), (int)getpid(), n_total, n_open, bad);
    lantern_heartbeat(&watch_coid); /* tell the watchman at once */

    for (;;) {
        long rcvid = MsgReceive(att->chid, &msg, sizeof(msg), &info);
        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("[alertd] MsgReceive");
            break;
        }
        if (rcvid == 0) { /* pulse */
            switch (msg.pulse.code) {
            case LPULSE_TICK:
                lantern_heartbeat(&watch_coid);
                break;
            case _PULSE_CODE_DISCONNECT: /* a client went away */
                ConnectDetach(msg.pulse.scoid);
                break;
            case _PULSE_CODE_COIDDEATH: /* something we connect to died */
                if (msg.pulse.value.sival_int == watch_coid) {
                    name_close(watch_coid);
                    watch_coid = -1;
                }
                break;
            default: /* _PULSE_CODE_UNBLOCK: we always reply before the next
                      * receive, so the client already has its answer */
                break;
            }
            continue;
        }

        lmsg_reply_t reply;
        memset(&reply, 0, sizeof(reply));

        switch (msg.type) {
        case _IO_CONNECT: /* sent by name_open() */
            MsgReply(rcvid, EOK, NULL, 0);
            break;

        case LMSG_PING:
        case LMSG_BENCH:
            reply.t_ack_ns = mono_ns();
            MsgReply(rcvid, EOK, &reply, sizeof(reply));
            break;

        case LMSG_ALERT: {
            if ((size_t)info.msglen < sizeof(lmsg_alert_t)) {
                MsgError(rcvid, EBADMSG);
                break;
            }
            lmsg_alert_t a = msg.alert;
            uint64_t now = mono_ns();
            uint32_t latency_us = 0;
            if (a.t_trigger_ns != 0 && now >= a.t_trigger_ns) {
                uint64_t us = (now - a.t_trigger_ns) / 1000u;
                latency_us = (us > UINT32_MAX) ? UINT32_MAX : (uint32_t)us;
            }

            int duplicate = was_seen(a.id);
            if (!duplicate) {
                /* On disk first, then the reply. If the write fails the
                 * sender gets an error and keeps the alert. */
                if (ljournal_appendf(&journal,
                                     "A %" PRIu64 " %" PRId64 " %u %u %u",
                                     a.id, a.when_s, (unsigned)a.level,
                                     (unsigned)a.reason,
                                     (unsigned)latency_us) != 0) {
                    MsgError(rcvid, EIO);
                    break;
                }
                mark_seen(a.id);
                open_add(a.id, a.when_s, a.level, a.reason);
                n_total++;
            }
            reply.status = duplicate ? LSTATUS_DUPLICATE : LSTATUS_OK;
            reply.level = a.level;
            reply.reason = a.reason;
            reply.alert_state = LALERT_DELIVERED;
            reply.latency_us = latency_us;
            reply.t_ack_ns = mono_ns();
            MsgReply(rcvid, EOK, &reply, sizeof(reply));
            announce(&a, latency_us, duplicate);
            break;
        }

        case LMSG_CARER_POLL: {
            lmsg_carer_reply_t r;
            memset(&r, 0, sizeof(r));
            r.status = LSTATUS_OK;
            r.n_open = (uint32_t)n_open;
            r.n_total = n_total;
            for (int i = 0; i < n_open && i < LANTERN_OPEN_SHOWN; i++) {
                r.open[i] = open_list[i];
            }
            MsgReply(rcvid, EOK, &r, sizeof(r));
            break;
        }

        case LMSG_CARER_SEEN: {
            if ((size_t)info.msglen < sizeof(lmsg_carer_seen_t)) {
                MsgError(rcvid, EBADMSG);
                break;
            }
            uint64_t id = msg.carer_seen.id;
            lmsg_carer_reply_t r;
            memset(&r, 0, sizeof(r));
            r.status = LSTATUS_DUPLICATE;
            for (int i = 0; i < n_open; i++) {
                if (open_list[i].id == id) {
                    /* on disk first, like the alert itself */
                    if (ljournal_appendf(&journal, "C %" PRIu64 " %" PRId64, id,
                                         (int64_t)time(NULL)) != 0) {
                        r.status = -1;
                        break;
                    }
                    open_remove(id);
                    r.status = LSTATUS_OK;
                    break;
                }
            }
            if (r.status == -1) {
                MsgError(rcvid, EIO);
                break;
            }
            r.n_open = (uint32_t)n_open;
            r.n_total = n_total;
            MsgReply(rcvid, EOK, &r, sizeof(r));
            if (r.status == LSTATUS_OK) {
                printf("[alertd %10.1f ms] seen by a caregiver id=%" PRIu64 ", %d still waiting\n",
                       log_ms(), id, n_open);
            }
            break;
        }

        default:
            MsgError(rcvid, ENOSYS);
            break;
        }
    }

    name_detach(att, 0);
    ljournal_close(&journal);
    return EXIT_FAILURE;
}
