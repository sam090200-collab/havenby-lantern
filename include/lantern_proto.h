/*
 * Havenby Lantern - wire protocol shared by every process.
 *
 * All processes talk with QNX synchronous message passing
 * (MsgSend / MsgReceive / MsgReply). This header only holds plain data
 * definitions so it also compiles on a non-QNX host for the unit tests.
 */
#ifndef LANTERN_PROTO_H
#define LANTERN_PROTO_H

#include <stdint.h>

/* Names registered with name_attach() (they appear under /dev/name/local). */
#define LANTERN_ALERT_NAME "havenby_lantern_alert"
#define LANTERN_SCORE_NAME "havenby_lantern_score"
#define LANTERN_WATCH_NAME "havenby_lantern_watch"

/*
 * Message types. They must sit above _IO_MAX (0x1FF) so they never collide
 * with the system's own I/O messages; the QNX sources assert this.
 */
#define LMSG_BASE     0x0300
#define LMSG_PING     (LMSG_BASE + 1) /* "are you there?" from any client   */
#define LMSG_MOOD     (LMSG_BASE + 2) /* daily mood check-in -> scored       */
#define LMSG_SCALE    (LMSG_BASE + 3) /* weekly questionnaire -> scored      */
#define LMSG_ALERT    (LMSG_BASE + 4) /* scored -> alertd, must not be lost  */
#define LMSG_BENCH    (LMSG_BASE + 5) /* latency probe -> alertd             */
#define LMSG_HISTORY  (LMSG_BASE + 6) /* ui asks scored for recent history   */
#define LMSG_CARER_POLL (LMSG_BASE + 7) /* caregiver station asks alertd what is waiting */
#define LMSG_CARER_SEEN (LMSG_BASE + 8) /* a caregiver has seen this alert     */

#define LANTERN_MAX_ITEMS 9
#define LANTERN_HIST_MAX  12

typedef struct {
    uint16_t type;
    uint16_t subtype;
} lmsg_hdr_t;

typedef struct {
    lmsg_hdr_t hdr;
    uint64_t   id;      /* unique per submission; makes resends idempotent */
    int64_t    when_s;  /* wall clock, seconds since the epoch             */
    uint8_t    mood;    /* 1 (very low) .. 5 (good)                        */
} lmsg_mood_t;

typedef struct {
    lmsg_hdr_t hdr;
    uint64_t   id;
    int64_t    when_s;
    uint8_t    scale;   /* LSCALE_PHQ9 or LSCALE_GAD7                      */
    uint8_t    n;       /* number of items                                 */
    uint8_t    item[LANTERN_MAX_ITEMS]; /* each 0..3                        */
} lmsg_scale_t;

/* The alert carries a level and a reason only - never the answers. */
typedef struct {
    lmsg_hdr_t hdr;
    uint64_t   id;           /* same id as the record that triggered it    */
    int64_t    when_s;
    uint8_t    level;        /* LLEVEL_*                                   */
    uint8_t    reason;       /* LREASON_*                                  */
    uint64_t   t_trigger_ns; /* CLOCK_MONOTONIC at the moment of trigger   */
} lmsg_alert_t;

typedef struct {
    lmsg_hdr_t hdr;
    uint64_t   t_send_ns;
} lmsg_bench_t;

/* alert_state values in lmsg_reply_t */
#define LALERT_NONE      0 /* nothing to send                               */
#define LALERT_DELIVERED 1 /* alertd acknowledged and journalled it         */
#define LALERT_PENDING   2 /* journalled locally, alertd not reachable yet  */

/* status values in lmsg_reply_t */
#define LSTATUS_OK        0
#define LSTATUS_DUPLICATE 1 /* id already processed; reply repeats the result */
#define LSTATUS_INVALID   2

typedef struct {
    int32_t  status;
    uint8_t  level;
    uint8_t  reason;
    uint8_t  band;        /* severity band index for the scale              */
    uint8_t  alert_state;
    uint16_t total;
    uint16_t reserved;
    uint32_t latency_us;  /* trigger -> acknowledged, when delivered        */
    uint64_t t_ack_ns;
} lmsg_reply_t;

typedef struct {
    int32_t  status;
    uint8_t  n_mood;
    uint8_t  n_phq9;
    uint8_t  n_gad7;
    uint8_t  pending_alerts;
    uint8_t  mood[LANTERN_HIST_MAX];  /* oldest first */
    uint16_t phq9[LANTERN_HIST_MAX];
    uint16_t gad7[LANTERN_HIST_MAX];
} lmsg_history_reply_t;

/*
 * The caregiver's end. An alert is "open" from the moment alertd has it on
 * disk until a person at the caregiver station says they have seen it. The
 * station asks; alertd answers at once and never waits for the station, so a
 * station that is slow, hung or absent cannot hold the alert server up.
 */
#define LANTERN_OPEN_SHOWN 8

typedef struct {
    lmsg_hdr_t hdr;
    uint64_t   id;
} lmsg_carer_seen_t;

typedef struct {
    uint64_t id;
    int64_t  when_s;
    uint8_t  level;
    uint8_t  reason;
    uint8_t  reserved[6];
} lcarer_alert_t;

typedef struct {
    int32_t        status;   /* LSTATUS_OK; for SEEN, DUPLICATE if it was not open */
    uint32_t       n_open;   /* alerts nobody has seen yet                        */
    uint32_t       n_total;  /* alerts on record                                  */
    uint32_t       reserved;
    lcarer_alert_t open[LANTERN_OPEN_SHOWN]; /* the oldest open ones, oldest first */
} lmsg_carer_reply_t;

#endif
