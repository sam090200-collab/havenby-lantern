/*
 * Havenby Lantern - a stand-in for the QNX servers, for drawing the UI on a
 * development host. It scores in-process with the same rules.c, keeps
 * everything in memory, and can pretend the scoring server is away.
 */
#include "backend.h"

#include <stdio.h>
#include <string.h>

#include "backend_demo.h"
#include "rules.h"

static uint8_t  moods[64];
static uint16_t phq9[64], gad7[64];
static int      n_mood, n_phq9, n_gad7, away, hold;
static uint64_t next_id = 1, last_id;
static lmsg_reply_t last_reply;

void be_demo_away(int on) { away = on; }
void be_demo_hold_alerts(int on) { hold = on; }

void be_demo_seed(const uint8_t *m, int nm, const uint16_t *p, int np,
                  const uint16_t *g, int ng)
{
    memcpy(moods, m, (size_t)nm);
    memcpy(phq9, p, (size_t)np * sizeof(uint16_t));
    memcpy(gad7, g, (size_t)ng * sizeof(uint16_t));
    n_mood = nm;
    n_phq9 = np;
    n_gad7 = ng;
}

int be_open(void) { return 0; }
void be_set_day_offset(int days) { (void)days; }
uint64_t be_new_id(void) { return next_id++; }
int be_alive(void) { return !away; }

static void fill(lmsg_reply_t *out, lrule_result_t r)
{
    memset(out, 0, sizeof(*out));
    out->status = LSTATUS_OK;
    out->level = r.level;
    out->reason = r.reason;
    out->band = r.band;
    out->total = r.total;
    if (r.level >= LLEVEL_SUPPORT) {
        out->alert_state = hold ? LALERT_PENDING : LALERT_DELIVERED;
        out->latency_us = hold ? 0 : 11300;
    }
}

int be_mood(uint64_t id, int mood, lmsg_reply_t *out)
{
    if (away) {
        return BE_AWAY;
    }
    if (id == last_id) { /* a repeat: answer again, count nothing twice */
        *out = last_reply;
        out->status = LSTATUS_DUPLICATE;
        return BE_OK;
    }
    moods[n_mood++] = (uint8_t)mood;
    fill(out, lrules_eval_mood(moods, n_mood));
    last_id = id;
    last_reply = *out;
    return BE_OK;
}

int be_scale(uint64_t id, int scale, const uint8_t *items, int n, lmsg_reply_t *out)
{
    if (away) {
        return BE_AWAY;
    }
    if (id == last_id) {
        *out = last_reply;
        out->status = LSTATUS_DUPLICATE;
        return BE_OK;
    }
    uint16_t *prev = (scale == LSCALE_PHQ9) ? phq9 : gad7;
    int *np = (scale == LSCALE_PHQ9) ? &n_phq9 : &n_gad7;
    lrule_result_t r = lrules_eval_scale(scale, items, n, prev, *np);
    prev[(*np)++] = r.total;
    fill(out, r);
    last_id = id;
    last_reply = *out;
    return BE_OK;
}

int be_history(lmsg_history_reply_t *out)
{
    if (away) {
        return BE_AWAY;
    }
    memset(out, 0, sizeof(*out));
    int a = n_mood > LANTERN_HIST_MAX ? n_mood - LANTERN_HIST_MAX : 0;
    for (int i = a; i < n_mood; i++) out->mood[out->n_mood++] = moods[i];
    a = n_phq9 > LANTERN_HIST_MAX ? n_phq9 - LANTERN_HIST_MAX : 0;
    for (int i = a; i < n_phq9; i++) out->phq9[out->n_phq9++] = phq9[i];
    a = n_gad7 > LANTERN_HIST_MAX ? n_gad7 - LANTERN_HIST_MAX : 0;
    for (int i = a; i < n_gad7; i++) out->gad7[out->n_gad7++] = gad7[i];
    out->pending_alerts = (uint8_t)(hold ? 1 : 0);
    return BE_OK;
}

int be_export(const lmsg_history_reply_t *h, char *where, size_t n)
{
    (void)h;
    snprintf(where, n, "/data/lantern/lantern_summary.txt");
    return BE_OK;
}
