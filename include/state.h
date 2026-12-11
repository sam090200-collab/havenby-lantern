/*
 * Havenby Lantern - the scoring server's state.
 *
 * Holds the recent history, the list of alerts that still wait for an
 * acknowledgement, and a small cache that makes resent submissions
 * idempotent. Everything is rebuilt from the journal at start-up, so the
 * server can be killed at any instant and lose nothing it has replied to.
 * No OS-specific calls: the same file runs in the host unit tests.
 */
#ifndef LANTERN_STATE_H
#define LANTERN_STATE_H

#include <stdint.h>

#include "journal.h"
#include "rules.h"

#define LSTATE_MOOD_MAX    64
#define LSTATE_TOTALS_MAX  32
#define LSTATE_SEEN_MAX    64
#define LSTATE_PENDING_MAX 128

typedef struct {
    uint64_t id;
    int64_t  when_s;
    uint8_t  level;
    uint8_t  reason;
    uint64_t t_trigger_ns; /* CLOCK_MONOTONIC; reset at start-up on replay */
} lpending_t;

typedef struct {
    uint64_t       id;
    lrule_result_t result;
} lseen_t;

typedef struct {
    ljournal_t journal;

    uint8_t  mood[LSTATE_MOOD_MAX];
    int      n_mood;
    uint16_t phq9[LSTATE_TOTALS_MAX];
    int      n_phq9;
    uint16_t gad7[LSTATE_TOTALS_MAX];
    int      n_gad7;

    lseen_t  seen[LSTATE_SEEN_MAX];
    int      n_seen;
    int      seen_next;

    lpending_t pending[LSTATE_PENDING_MAX];
    int        n_pending;

    int replayed;  /* valid records read at start-up   */
    int skipped;   /* torn or corrupt lines skipped    */
} lstate_t;

/* Return codes of lstate_add_*(). */
#define LSTATE_NEW        0 /* stored; *out holds the result                 */
#define LSTATE_DUPLICATE  1 /* id seen before; *out repeats the first result */
#define LSTATE_INVALID   -1 /* malformed input; nothing stored               */
#define LSTATE_FULL      -2 /* too many unacknowledged alerts; nothing stored */
#define LSTATE_IOERROR   -3 /* the journal write failed; nothing stored      */

/* Replay the journal at path, then open it for appending. 0 or -1. */
int lstate_open(lstate_t *s, const char *path, uint64_t now_mono_ns);
void lstate_close(lstate_t *s);

int lstate_add_mood(lstate_t *s, uint64_t id, int64_t when_s, uint8_t mood,
                    uint64_t now_mono_ns, lrule_result_t *out);

int lstate_add_scale(lstate_t *s, uint64_t id, int64_t when_s, int scale,
                     const uint8_t *items, int n, uint64_t now_mono_ns,
                     lrule_result_t *out);

/* Pointer to the pending alert with this id, or NULL. */
const lpending_t *lstate_find_pending(const lstate_t *s, uint64_t id);

/* Journal the acknowledgement and drop the alert from the pending list. */
int lstate_ack(lstate_t *s, uint64_t id, uint32_t latency_us);

#endif
