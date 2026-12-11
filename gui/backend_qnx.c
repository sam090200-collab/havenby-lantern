/*
 * Havenby Lantern - the graphical UI's link to lantern_scored on QNX.
 *
 * The same messages as the text UI (src/ui.c), with one difference: the UI
 * must keep drawing, so a call never waits long. If the scoring server is
 * away the call returns BE_AWAY and the UI asks again on a later frame with
 * the same id.
 *
 * Note on the timeout: it only covers the time we are SEND-blocked (the
 * server is not receiving). Once the server holds our message we stay
 * blocked until it replies or dies - see msg_send_timeout() in
 * lantern_qnx.h. A server that hangs while holding a message is replaced by
 * the watchman within about a second, and the kernel then fails our call.
 */
#include "lantern_qnx.h"

#include "backend.h"
#include "rules.h"

#define UI_TIMEOUT_NS 120000000ull /* per attempt */

static int score_coid = -1;
static int day_offset;

int be_open(void) { return 0; }
void be_set_day_offset(int days) { day_offset = days; }

uint64_t be_new_id(void)
{
    return ((uint64_t)time(NULL) << 24) ^ (mono_ns() & 0xFFFFFFu) ^
           ((uint64_t)getpid() << 40);
}

static int64_t stamp(void)
{
    return (int64_t)time(NULL) + (int64_t)day_offset * 86400;
}

static int ask(const void *msg, size_t len, void *reply, size_t rlen)
{
    if (score_coid == -1) {
        score_coid = name_open(LANTERN_SCORE_NAME, 0);
        if (score_coid == -1) {
            return BE_AWAY;
        }
    }
    if (msg_send_timeout(score_coid, msg, len, reply, rlen, UI_TIMEOUT_NS) != -1) {
        return BE_OK;
    }
    if (errno == EAGAIN || errno == EIO || errno == EBADMSG || errno == ENOSYS) {
        return BE_REFUSED; /* scored answered with a real error */
    }
    name_close(score_coid);
    score_coid = -1;
    return BE_AWAY;
}

int be_alive(void)
{
    lmsg_hdr_t q = { LMSG_PING, 0 };
    lmsg_reply_t r;
    return ask(&q, sizeof(q), &r, sizeof(r)) == BE_OK;
}

int be_mood(uint64_t id, int mood, lmsg_reply_t *out)
{
    lmsg_mood_t m;
    memset(&m, 0, sizeof(m));
    m.hdr.type = LMSG_MOOD;
    m.id = id;
    m.when_s = stamp();
    m.mood = (uint8_t)mood;
    return ask(&m, sizeof(m), out, sizeof(*out));
}

int be_scale(uint64_t id, int scale, const uint8_t *items, int n, lmsg_reply_t *out)
{
    lmsg_scale_t m;
    if (n < 0 || n > LANTERN_MAX_ITEMS) {
        return BE_REFUSED;
    }
    memset(&m, 0, sizeof(m));
    m.hdr.type = LMSG_SCALE;
    m.id = id;
    m.when_s = stamp();
    m.scale = (uint8_t)scale;
    m.n = (uint8_t)n;
    memcpy(m.item, items, (size_t)n);
    return ask(&m, sizeof(m), out, sizeof(*out));
}

int be_history(lmsg_history_reply_t *out)
{
    lmsg_hdr_t q = { LMSG_HISTORY, 0 };
    memset(out, 0, sizeof(*out));
    return ask(&q, sizeof(q), out, sizeof(*out));
}

/*
 * The only way data leaves the device: the person asks for a summary file.
 * It holds totals and the mood trend, never individual answers.
 */
int be_export(const lmsg_history_reply_t *h, char *where, size_t n)
{
    const char *dir = lantern_data_dir();
    if (dir == NULL) {
        return BE_REFUSED;
    }
    snprintf(where, n, "%s/lantern_summary.txt", dir);
    FILE *out = fopen(where, "w");
    if (out == NULL) {
        return BE_REFUSED;
    }
    fprintf(out, "Havenby Lantern summary\n"
                 "Totals and trend only. Individual answers are never "
                 "stored or exported.\n"
                 "For reflection and conversation with a professional. "
                 "Not a diagnosis.\n\n");
    fprintf(out, "Daily mood, oldest first (1 very low .. 5 good):");
    for (int i = 0; i < h->n_mood; i++) fprintf(out, " %u", h->mood[i]);
    fprintf(out, "%s\n", h->n_mood ? "" : " none yet");
    fprintf(out, "PHQ-9 totals, oldest first (0-27):");
    for (int i = 0; i < h->n_phq9; i++) fprintf(out, " %u", h->phq9[i]);
    fprintf(out, "%s\n", h->n_phq9 ? "" : " none yet");
    fprintf(out, "GAD-7 totals, oldest first (0-21):");
    for (int i = 0; i < h->n_gad7; i++) fprintf(out, " %u", h->gad7[i]);
    fprintf(out, "%s\n", h->n_gad7 ? "" : " none yet");
    return fclose(out) == 0 ? BE_OK : BE_REFUSED;
}
