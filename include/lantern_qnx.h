/*
 * Havenby Lantern - small helpers shared by the QNX processes.
 */
#ifndef LANTERN_QNX_H
#define LANTERN_QNX_H

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <sys/netmgr.h>
#include <sys/stat.h>

#include "lantern_proto.h"

/* Our message types must never collide with the system's I/O messages. */
_Static_assert(LMSG_BASE > _IO_MAX, "LMSG_BASE must be above _IO_MAX");

/* Scheduling priorities (QNX: higher number runs first; default is 10). */
#define LANTERN_PRIO_NORMAL 10
#define LANTERN_PRIO_WATCH  40 /* the watchman must outrank what it guards */
#define LANTERN_PRIO_ALERT  50 /* the alert path outranks everything else  */

/* User pulse codes. */
#define LPULSE_TICK      (_PULSE_CODE_MINAVAIL + 1) /* own periodic timer  */
#define LPULSE_HEARTBEAT (_PULSE_CODE_MINAVAIL + 2) /* server -> watchman  */

/* Every server ticks at this period and sends one heartbeat per tick. */
#define LANTERN_TICK_NS      100000000ll /* 100 ms */
/* Ticks without a heartbeat before the watchman replaces a server. */
#define LANTERN_MISSED_MAX   8

static inline uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/*
 * MsgSend() with a kernel timeout.
 *
 * While we are SEND-blocked (the server is not receiving: stopped, or busy
 * with something else) the timeout unblocks us with ETIMEDOUT.
 *
 * Once the server has received the message we are REPLY-blocked. Channels
 * made by name_attach() carry _NTO_CHF_UNBLOCK, so in that state the kernel
 * does not pull us out; it tells the server we want out and we stay blocked
 * until the server replies or dies. That is what we want for an alert: we
 * never end up unsure whether it was accepted. A server that hangs while
 * holding a message is the watchman's job; when it kills the server, the
 * kernel fails this call (ESRCH) and the caller retries.
 */
static inline long msg_send_timeout(int coid, const void *smsg, size_t sbytes,
                                    void *rmsg, size_t rbytes,
                                    uint64_t timeout_ns)
{
    if (TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                     NULL, &timeout_ns, NULL) == -1) {
        return -1;
    }
    return MsgSend(coid, smsg, sbytes, rmsg, rbytes);
}

/* Start a periodic LPULSE_TICK pulse on our own channel. 0 or -1. */
static inline int lantern_tick_start(int chid, int prio)
{
    int coid = ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) {
        return -1;
    }
    struct sigevent ev;
    timer_t timer;
    SIGEV_PULSE_INIT(&ev, coid, prio, LPULSE_TICK, 0);
    if (timer_create(CLOCK_MONOTONIC, &ev, &timer) == -1) {
        return -1;
    }
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = LANTERN_TICK_NS;
    its.it_interval = its.it_value;
    return timer_settime(timer, 0, &its, NULL);
}

/*
 * Tell the watchman this server's main loop is still turning. A pulse never
 * blocks the sender. Without a watchman (stand-alone run) this does nothing.
 */
static inline void lantern_heartbeat(int *watch_coid)
{
    if (*watch_coid == -1) {
        *watch_coid = name_open(LANTERN_WATCH_NAME, 0);
        if (*watch_coid == -1) {
            return;
        }
    }
    if (MsgSendPulse(*watch_coid, LANTERN_PRIO_WATCH, LPULSE_HEARTBEAT,
                     (int)getpid()) == -1) {
        name_close(*watch_coid);
        *watch_coid = -1;
    }
}

/*
 * Directory that holds the journals. LANTERN_DATA overrides the default.
 * The directory is created if missing. Returns NULL if it cannot be used.
 */
static inline const char *lantern_data_dir(void)
{
    const char *dir = getenv("LANTERN_DATA");
    if (dir == NULL || dir[0] == '\0') {
        dir = "/data/lantern";
    }
    if (mkdir(dir, 0700) == -1 && errno != EEXIST) {
        return NULL;
    }
    return dir;
}

/* Milliseconds since boot. Every process logs on this one timeline, so
 * lines from different processes can be read in order. */
static inline double log_ms(void)
{
    return (double)mono_ns() / 1e6;
}

#endif
