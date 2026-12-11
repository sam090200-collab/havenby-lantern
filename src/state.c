/*
 * Havenby Lantern - the scoring server's state. See state.h.
 *
 * Journal records (one line each):
 *   M <id> <when_s> <mood> <level> <reason>           daily mood check-in
 *   S <id> <when_s> <scale> <total> <level> <reason>  questionnaire total
 *   K <id> <latency_us>                               alert acknowledged
 *
 * A record with level >= SUPPORT is an alert that is pending until a K
 * record with the same id follows. Because the result is part of the same
 * line as the submission, "stored" and "alert owed" can never disagree.
 * Individual answers are never written, only totals.
 */
#include "state.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static void push_u8(uint8_t *a, int *n, int cap, uint8_t v)
{
    if (*n == cap) {
        memmove(a, a + 1, (size_t)(cap - 1) * sizeof(a[0]));
        (*n)--;
    }
    a[(*n)++] = v;
}

static void push_u16(uint16_t *a, int *n, int cap, uint16_t v)
{
    if (*n == cap) {
        memmove(a, a + 1, (size_t)(cap - 1) * sizeof(a[0]));
        (*n)--;
    }
    a[(*n)++] = v;
}

static const lseen_t *find_seen(const lstate_t *s, uint64_t id)
{
    for (int i = 0; i < s->n_seen; i++) {
        if (s->seen[i].id == id) {
            return &s->seen[i];
        }
    }
    return NULL;
}

static void remember(lstate_t *s, uint64_t id, const lrule_result_t *r)
{
    lseen_t *e = &s->seen[s->seen_next];
    e->id = id;
    e->result = *r;
    s->seen_next = (s->seen_next + 1) % LSTATE_SEEN_MAX;
    if (s->n_seen < LSTATE_SEEN_MAX) {
        s->n_seen++;
    }
}

static int add_pending(lstate_t *s, uint64_t id, int64_t when_s,
                       const lrule_result_t *r, uint64_t now_mono_ns)
{
    if (s->n_pending == LSTATE_PENDING_MAX) {
        return -1;
    }
    lpending_t *p = &s->pending[s->n_pending++];
    p->id = id;
    p->when_s = when_s;
    p->level = r->level;
    p->reason = r->reason;
    p->t_trigger_ns = now_mono_ns;
    return 0;
}

static void drop_pending(lstate_t *s, uint64_t id)
{
    for (int i = 0; i < s->n_pending; i++) {
        if (s->pending[i].id == id) {
            memmove(&s->pending[i], &s->pending[i + 1],
                    (size_t)(s->n_pending - i - 1) * sizeof(s->pending[0]));
            s->n_pending--;
            return;
        }
    }
}

const lpending_t *lstate_find_pending(const lstate_t *s, uint64_t id)
{
    for (int i = 0; i < s->n_pending; i++) {
        if (s->pending[i].id == id) {
            return &s->pending[i];
        }
    }
    return NULL;
}

/* Apply one accepted submission to the in-memory state. */
static void apply(lstate_t *s, char kind, uint64_t id, int64_t when_s,
                  int scale, const lrule_result_t *r, uint64_t now_mono_ns)
{
    if (kind == 'M') {
        push_u8(s->mood, &s->n_mood, LSTATE_MOOD_MAX, (uint8_t)r->total);
    } else if (scale == LSCALE_PHQ9) {
        push_u16(s->phq9, &s->n_phq9, LSTATE_TOTALS_MAX, r->total);
    } else if (scale == LSCALE_GAD7) {
        push_u16(s->gad7, &s->n_gad7, LSTATE_TOTALS_MAX, r->total);
    }
    remember(s, id, r);
    if (r->level >= LLEVEL_SUPPORT) {
        /* Cannot overflow on the live path (checked before the write). On
         * replay an overflow would mean > LSTATE_PENDING_MAX unacknowledged
         * alerts on disk; the oldest ones stay in the journal. */
        (void)add_pending(s, id, when_s, r, now_mono_ns);
    }
}

typedef struct {
    lstate_t *s;
    uint64_t  now_mono_ns;
} replay_ctx_t;

static void replay_cb(const char *rec, void *arg)
{
    replay_ctx_t *ctx = arg;
    lstate_t *s = ctx->s;
    uint64_t id;
    int64_t when_s;
    unsigned a, b, c, d;
    lrule_result_t r = { 0, 0, 0, 0 };

    if (sscanf(rec, "M %" SCNu64 " %" SCNd64 " %u %u %u",
               &id, &when_s, &a, &b, &c) == 5) {
        r.total = (uint16_t)a;
        r.level = (uint8_t)b;
        r.reason = (uint8_t)c;
        apply(s, 'M', id, when_s, 0, &r, ctx->now_mono_ns);
    } else if (sscanf(rec, "S %" SCNu64 " %" SCNd64 " %u %u %u %u",
                      &id, &when_s, &a, &b, &c, &d) == 6) {
        r.total = (uint16_t)b;
        r.level = (uint8_t)c;
        r.reason = (uint8_t)d;
        apply(s, 'S', id, when_s, (int)a, &r, ctx->now_mono_ns);
    } else if (sscanf(rec, "K %" SCNu64 " %u", &id, &a) == 2) {
        drop_pending(s, id);
    }
    /* Unknown record kinds are ignored so newer files stay readable. */
}

int lstate_open(lstate_t *s, const char *path, uint64_t now_mono_ns)
{
    memset(s, 0, sizeof(*s));
    s->journal.fd = -1;

    replay_ctx_t ctx = { s, now_mono_ns };
    int n = ljournal_replay(path, replay_cb, &ctx, &s->skipped);
    if (n < 0) {
        return -1;
    }
    s->replayed = n;
    return ljournal_open(&s->journal, path);
}

void lstate_close(lstate_t *s)
{
    ljournal_close(&s->journal);
}

int lstate_add_mood(lstate_t *s, uint64_t id, int64_t when_s, uint8_t mood,
                    uint64_t now_mono_ns, lrule_result_t *out)
{
    const lseen_t *dup = find_seen(s, id);
    if (dup != NULL) {
        *out = dup->result;
        return LSTATE_DUPLICATE;
    }
    if (mood < 1 || mood > 5) {
        return LSTATE_INVALID;
    }

    /* Evaluate against the history as it will be once this entry is in. */
    uint8_t tmp[LSTATE_MOOD_MAX];
    int n = s->n_mood;
    memcpy(tmp, s->mood, (size_t)n);
    push_u8(tmp, &n, LSTATE_MOOD_MAX, mood);
    lrule_result_t r = lrules_eval_mood(tmp, n);

    if (r.level >= LLEVEL_SUPPORT && s->n_pending == LSTATE_PENDING_MAX) {
        return LSTATE_FULL;
    }
    if (ljournal_appendf(&s->journal, "M %" PRIu64 " %" PRId64 " %u %u %u",
                         id, when_s, (unsigned)mood, (unsigned)r.level,
                         (unsigned)r.reason) != 0) {
        return LSTATE_IOERROR;
    }
    apply(s, 'M', id, when_s, 0, &r, now_mono_ns);
    *out = r;
    return LSTATE_NEW;
}

int lstate_add_scale(lstate_t *s, uint64_t id, int64_t when_s, int scale,
                     const uint8_t *items, int n, uint64_t now_mono_ns,
                     lrule_result_t *out)
{
    const lseen_t *dup = find_seen(s, id);
    if (dup != NULL) {
        *out = dup->result;
        return LSTATE_DUPLICATE;
    }
    if (lrules_validate(scale, items, n) != 0) {
        return LSTATE_INVALID;
    }

    const uint16_t *prev = (scale == LSCALE_PHQ9) ? s->phq9 : s->gad7;
    int nprev = (scale == LSCALE_PHQ9) ? s->n_phq9 : s->n_gad7;
    lrule_result_t r = lrules_eval_scale(scale, items, n, prev, nprev);

    if (r.level >= LLEVEL_SUPPORT && s->n_pending == LSTATE_PENDING_MAX) {
        return LSTATE_FULL;
    }
    if (ljournal_appendf(&s->journal,
                         "S %" PRIu64 " %" PRId64 " %d %u %u %u",
                         id, when_s, scale, (unsigned)r.total,
                         (unsigned)r.level, (unsigned)r.reason) != 0) {
        return LSTATE_IOERROR;
    }
    apply(s, 'S', id, when_s, scale, &r, now_mono_ns);
    *out = r;
    return LSTATE_NEW;
}

int lstate_ack(lstate_t *s, uint64_t id, uint32_t latency_us)
{
    if (lstate_find_pending(s, id) == NULL) {
        return 0;
    }
    if (ljournal_appendf(&s->journal, "K %" PRIu64 " %u", id,
                         (unsigned)latency_us) != 0) {
        return -1;
    }
    drop_pending(s, id);
    return 0;
}
