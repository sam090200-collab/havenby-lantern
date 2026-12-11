/*
 * Havenby Lantern - scoring and trend rules. See rules.h.
 */
#include "rules.h"

#include <stddef.h>

int lrules_item_count(int scale)
{
    switch (scale) {
    case LSCALE_PHQ9: return 9;
    case LSCALE_GAD7: return 7;
    default:          return 0;
    }
}

int lrules_validate(int scale, const uint8_t *items, int n)
{
    int want = lrules_item_count(scale);
    if (want == 0 || items == NULL || n != want) {
        return -1;
    }
    for (int i = 0; i < n; i++) {
        if (items[i] > 3) {
            return -1;
        }
    }
    return 0;
}

/* Published severity bands. PHQ-9: 0-4, 5-9, 10-14, 15-19, 20-27.
 * GAD-7: 0-4, 5-9, 10-14, 15-21. */
static uint8_t band_of(int scale, int total)
{
    if (total < 5)  return 0;
    if (total < 10) return 1;
    if (total < 15) return 2;
    if (scale == LSCALE_PHQ9 && total < 20) return 3;
    return (scale == LSCALE_PHQ9) ? 4 : 3;
}

static void raise(lrule_result_t *r, uint8_t level, uint8_t reason)
{
    if (level > r->level) {
        r->level = level;
        r->reason = reason;
    }
}

lrule_result_t lrules_eval_scale(int scale, const uint8_t *items, int n,
                                 const uint16_t *prev_totals, int nprev)
{
    lrule_result_t r = { LLEVEL_NONE, LREASON_NONE, 0, 0 };

    if (lrules_validate(scale, items, n) != 0) {
        return r;
    }

    int total = 0;
    for (int i = 0; i < n; i++) {
        total += items[i];
    }
    r.total = (uint16_t)total;
    r.band = band_of(scale, total);

    /* Trend rules first: they can only reach CARE. */
    if (prev_totals != NULL && nprev >= 1) {
        int last = prev_totals[nprev - 1];
        if (total - last >= LRULE_JUMP_POINTS) {
            raise(&r, LLEVEL_CARE, LREASON_JUMP);
        }
        if (nprev >= 2) {
            int before = prev_totals[nprev - 2];
            if (before < last && last < total && total >= LRULE_RISING_FLOOR) {
                raise(&r, LLEVEL_CARE, LREASON_RISING);
            }
        }
    }

    /* Level rules. */
    if (scale == LSCALE_PHQ9) {
        if (total >= LRULE_PHQ9_ELEVATED) {
            raise(&r, LLEVEL_SUPPORT, LREASON_TOTAL_ELEVATED);
        }
        if (items[8] == 1) {
            raise(&r, LLEVEL_SUPPORT, LREASON_SELF_HARM_ITEM);
        }
        if (total >= LRULE_PHQ9_SEVERE) {
            raise(&r, LLEVEL_HIGH, LREASON_TOTAL_SEVERE);
        }
        if (items[8] >= 2) {
            /* The item itself outranks the total as the stated reason. */
            r.level = LLEVEL_HIGH;
            r.reason = LREASON_SELF_HARM_ITEM;
        }
    } else if (scale == LSCALE_GAD7) {
        if (total >= LRULE_GAD7_SEVERE) {
            raise(&r, LLEVEL_SUPPORT, LREASON_TOTAL_SEVERE);
        }
    }
    return r;
}

lrule_result_t lrules_eval_mood(const uint8_t *moods, int n)
{
    lrule_result_t r = { LLEVEL_NONE, LREASON_NONE, 0, 0 };
    if (moods == NULL || n <= 0) {
        return r;
    }
    r.total = moods[n - 1];

    int streak = 0;
    for (int i = n - 1; i >= 0; i--) {
        if (moods[i] >= 1 && moods[i] <= LRULE_MOOD_LOW) {
            streak++;
        } else {
            break;
        }
    }
    if (streak >= LRULE_MOOD_STREAK_SUPPORT) {
        raise(&r, LLEVEL_SUPPORT, LREASON_LOW_MOOD_STREAK);
    } else if (streak >= LRULE_MOOD_STREAK_CARE) {
        raise(&r, LLEVEL_CARE, LREASON_LOW_MOOD_STREAK);
    }
    return r;
}

const char *lrules_scale_name(int scale)
{
    switch (scale) {
    case LSCALE_PHQ9: return "PHQ-9";
    case LSCALE_GAD7: return "GAD-7";
    default:          return "unknown";
    }
}

const char *lrules_band_name(int scale, int band)
{
    static const char *phq9[] = { "minimal", "mild", "moderate",
                                  "moderately severe", "severe" };
    static const char *gad7[] = { "minimal", "mild", "moderate", "severe" };
    if (scale == LSCALE_PHQ9 && band >= 0 && band < 5) return phq9[band];
    if (scale == LSCALE_GAD7 && band >= 0 && band < 4) return gad7[band];
    return "-";
}

const char *lrules_level_name(int level)
{
    switch (level) {
    case LLEVEL_NONE:    return "none";
    case LLEVEL_CARE:    return "care";
    case LLEVEL_SUPPORT: return "support";
    case LLEVEL_HIGH:    return "high";
    default:             return "?";
    }
}

const char *lrules_reason_text(int reason)
{
    switch (reason) {
    case LREASON_NONE:            return "no rule fired";
    case LREASON_SELF_HARM_ITEM:  return "self-harm item answered above zero";
    case LREASON_TOTAL_SEVERE:    return "total in the severe band";
    case LREASON_TOTAL_ELEVATED:  return "total in the elevated band";
    case LREASON_JUMP:            return "total rose sharply since last time";
    case LREASON_RISING:          return "total rose two times in a row";
    case LREASON_LOW_MOOD_STREAK: return "several low-mood days in a row";
    default:                      return "?";
    }
}
