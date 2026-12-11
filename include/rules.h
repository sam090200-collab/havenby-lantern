/*
 * Havenby Lantern - scoring and trend rules.
 *
 * Pure C with no OS calls, so the same file runs on QNX and in the host
 * unit tests. The cut-offs are the published severity bands of each scale
 * plus a few simple trend rules. They are prompts for self-awareness and
 * referral. They are not a diagnosis.
 */
#ifndef LANTERN_RULES_H
#define LANTERN_RULES_H

#include <stdint.h>

enum { LSCALE_PHQ9 = 1, LSCALE_GAD7 = 2 };

enum {
    LLEVEL_NONE = 0, /* nothing to say                                     */
    LLEVEL_CARE,     /* gentle note on the device only                     */
    LLEVEL_SUPPORT,  /* show support resources and notify the caregiver    */
    LLEVEL_HIGH      /* same, at the highest urgency                       */
};

enum {
    LREASON_NONE = 0,
    LREASON_SELF_HARM_ITEM,  /* PHQ-9 item 9 answered above zero           */
    LREASON_TOTAL_SEVERE,    /* total in the severe band                   */
    LREASON_TOTAL_ELEVATED,  /* total in the band just below severe        */
    LREASON_JUMP,            /* total rose sharply since last time         */
    LREASON_RISING,          /* total rose two times in a row              */
    LREASON_LOW_MOOD_STREAK  /* several low-mood days in a row             */
};

/* Thresholds, kept in one place so a clinical advisor can review them. */
#define LRULE_PHQ9_SEVERE     20
#define LRULE_PHQ9_ELEVATED   15
#define LRULE_GAD7_SEVERE     15
#define LRULE_JUMP_POINTS      5
#define LRULE_RISING_FLOOR     5 /* ignore "rising" while still minimal    */
#define LRULE_MOOD_LOW         2 /* mood <= this counts as a low day       */
#define LRULE_MOOD_STREAK_CARE     3
#define LRULE_MOOD_STREAK_SUPPORT  7

typedef struct {
    uint8_t  level;
    uint8_t  reason;
    uint8_t  band;
    uint16_t total;
} lrule_result_t;

/* Number of items for a scale, or 0 if the scale is unknown. */
int lrules_item_count(int scale);

/* 0 if the answers are well formed for the scale, -1 otherwise. */
int lrules_validate(int scale, const uint8_t *items, int n);

/*
 * Evaluate one questionnaire. prev_totals holds earlier totals of the same
 * scale, oldest first; nprev may be 0.
 */
lrule_result_t lrules_eval_scale(int scale, const uint8_t *items, int n,
                                 const uint16_t *prev_totals, int nprev);

/* Evaluate the mood history, oldest first, newest last (just added). */
lrule_result_t lrules_eval_mood(const uint8_t *moods, int n);

const char *lrules_scale_name(int scale);
const char *lrules_band_name(int scale, int band);
const char *lrules_level_name(int level);
const char *lrules_reason_text(int reason);

#endif
