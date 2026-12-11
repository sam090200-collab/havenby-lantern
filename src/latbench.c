/*
 * Havenby Lantern - latbench, the alert-path latency probe.
 *
 * Question it answers: when something must be told to the alert server at
 * a known instant, how long until the alert server has confirmed it, while
 * the machine is kept busy?
 *
 * Method: a set of "hog" threads burns every CPU at a low priority (8,
 * below the default 10, so shells and system services stay responsive).
 * The probe sleeps until an absolute deadline T, then does one MsgSend()
 * to alertd and records (time of reply - T). That figure includes waking
 * up, getting a CPU, the send, alertd being scheduled, and the reply.
 *
 * Run it twice:
 *   lantern_latbench -p 50   probe at priority 50; alertd inherits 50 from
 *                            the message and both preempt the hogs
 *   lantern_latbench -p 8    probe at the hogs' priority; probe, alertd and
 *                            hogs share the CPUs round-robin, as on a
 *                            system that does not use priorities
 *
 * Options: -n samples (default 2000)   -l hog threads (default 2 per CPU)
 *          -p probe priority (default 50)   -c file.csv (raw samples, us)
 *          -t seconds (default 30): hard limit; the hogs stop on their own
 *             after this long even if the probe itself is stuck
 *          -x  hypervisor assist, for virtual machines only (see below)
 *
 * About -x. A hog never blocks and never makes a kernel call. On real
 * hardware the timer interrupt preempts it regardless. Under some
 * hypervisors (seen with VirtualBox running on top of Hyper-V) a virtual
 * CPU that spins like this is not interrupted, the guest's timers stall
 * and nothing can be measured. With -x each hog executes a CPUID
 * instruction every few thousand iterations. CPUID always traps to the
 * hypervisor, which then gets the chance to deliver pending interrupts.
 * To QNX the hog is still a thread that never yields; the option only
 * compensates for the hypervisor. Do not use it on real hardware.
 *
 * Numbers from a virtual machine show the effect of priority scheduling
 * but are not hard real-time figures: the host can deschedule the whole VM.
 * Run it on an otherwise idle host.
 */
#include "lantern_qnx.h"

#include <sys/syspage.h>

#define LOAD_PRIO 8

static volatile int hogs_run = 1;
static uint64_t     hogs_deadline_ns; /* hogs stop by themselves after this */
static int          hv_assist;        /* -x: trap to the hypervisor now and then */

static inline void trap_to_hypervisor(void)
{
#if defined(__x86_64__)
    uint32_t a = 0, b, c = 0, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    (void)b;
    (void)d;
#endif
}

static void *hog(void *arg)
{
    (void)arg;
    volatile uint64_t x = 0;
    while (hogs_run) {
        x += 1;
        if (hv_assist && (x & 0xFFFu) == 0) {
            trap_to_hypervisor();
        }
        /* Look at the clock now and then, so the load ends even if the
         * probe never gets to say stop. */
        if ((x & 0xFFFFFu) == 0 && mono_ns() > hogs_deadline_ns) {
            break;
        }
    }
    return NULL;
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
    int samples = 2000;
    int n_hogs = 2 * (int)_syspage_ptr->num_cpu;
    int prio = LANTERN_PRIO_ALERT;
    int limit_s = 30;
    const char *csv = NULL;
    int opt;

    setvbuf(stdout, NULL, _IOLBF, 0);

    while ((opt = getopt(argc, argv, "n:l:p:c:t:x")) != -1) {
        switch (opt) {
        case 'n': samples = atoi(optarg); break;
        case 'l': n_hogs = atoi(optarg); break;
        case 'p': prio = atoi(optarg); break;
        case 'c': csv = optarg; break;
        case 't': limit_s = atoi(optarg); break;
        case 'x': hv_assist = 1; break;
        default:
            fprintf(stderr, "usage: lantern_latbench [-n samples] [-l hogs] "
                            "[-p priority] [-c file.csv] [-t seconds] [-x]\n");
            return EXIT_FAILURE;
        }
    }
    if (samples < 1 || samples > 1000000 || n_hogs < 0 || n_hogs > 256 ||
        prio < 1 || prio > 63 || limit_s < 1 || limit_s > 600) {
        fprintf(stderr, "latbench: option out of range\n");
        return EXIT_FAILURE;
    }
    uint64_t t_start = mono_ns();
    uint64_t t_limit = t_start + (uint64_t)limit_s * 1000000000ull;
    hogs_deadline_ns = t_limit;

    int coid = name_open(LANTERN_ALERT_NAME, 0);
    if (coid == -1) {
        perror("latbench: name_open (is lantern_watch running?)");
        return EXIT_FAILURE;
    }
    uint32_t *lat = calloc((size_t)samples, sizeof(lat[0]));
    pthread_t *tids = calloc((size_t)(n_hogs ? n_hogs : 1), sizeof(tids[0]));
    if (lat == NULL || tids == NULL) {
        perror("latbench: calloc");
        return EXIT_FAILURE;
    }

    /* Hogs: explicit round-robin at low priority on every CPU. */
    pthread_attr_t attr;
    struct sched_param sp;
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_RR);
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = LOAD_PRIO;
    pthread_attr_setschedparam(&attr, &sp);
    for (int i = 0; i < n_hogs; i++) {
        int rc = pthread_create(&tids[i], &attr, hog, NULL);
        if (rc != 0) {
            fprintf(stderr, "latbench: pthread_create: %s\n", strerror(rc));
            return EXIT_FAILURE;
        }
    }

    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = prio;
    int rc = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    if (rc != 0) {
        fprintf(stderr, "latbench: cannot set priority %d: %s\n", prio,
                strerror(rc));
        return EXIT_FAILURE;
    }

    printf("latbench: %d samples, %d hog threads on %d CPU(s), probe "
           "priority %d, hogs at %d, limit %d s%s\n", samples, n_hogs,
           (int)_syspage_ptr->num_cpu, prio, LOAD_PRIO, limit_s,
           hv_assist ? ", hypervisor assist on" : "");

    lmsg_bench_t m;
    lmsg_reply_t r;
    memset(&m, 0, sizeof(m));
    m.hdr.type = LMSG_BENCH;

    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    int failed = 0;
    int taken = 0;

    for (int i = 0; i < samples; i++) {
        if (mono_ns() > t_limit) {
            printf("latbench: time limit reached after %d samples\n", i);
            break;
        }
        taken = i + 1;
        /* Next deadline: 2 ms on, plus a little jitter so we do not lock
         * on to the scheduler's own rhythm. */
        next.tv_nsec += 2000000 + (long)(i % 7) * 137000;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);

        uint64_t deadline = (uint64_t)next.tv_sec * 1000000000ull +
                            (uint64_t)next.tv_nsec;
        m.t_send_ns = deadline;
        if (MsgSend(coid, &m, sizeof(m), &r, sizeof(r)) == -1) {
            failed++;
            lat[i] = UINT32_MAX;
            name_close(coid); /* alertd may have been restarted */
            coid = name_open(LANTERN_ALERT_NAME, 0);
            if (coid == -1) {
                usleep(50000);
                coid = name_open(LANTERN_ALERT_NAME, 0);
            }
            clock_gettime(CLOCK_MONOTONIC, &next);
            continue;
        }
        uint64_t done = mono_ns();
        uint64_t us = (done > deadline) ? (done - deadline) / 1000u : 0;
        lat[i] = (us >= UINT32_MAX) ? UINT32_MAX - 1 : (uint32_t)us;

        /* If we fell behind, start again from now. */
        if (done > deadline + 2000000ull) {
            clock_gettime(CLOCK_MONOTONIC, &next);
        }
    }

    hogs_run = 0;
    for (int i = 0; i < n_hogs; i++) {
        pthread_join(tids[i], NULL);
    }

    if (csv != NULL) {
        FILE *f = fopen(csv, "w");
        if (f == NULL) {
            perror("latbench: csv");
        } else {
            fprintf(f, "sample,latency_us\n");
            for (int i = 0; i < taken; i++) {
                if (lat[i] != UINT32_MAX) {
                    fprintf(f, "%d,%u\n", i, (unsigned)lat[i]);
                }
            }
            fclose(f);
        }
    }

    qsort(lat, (size_t)taken, sizeof(lat[0]), cmp_u32);
    int ok = taken - failed; /* failures sort to the end */
    if (ok <= 0) {
        printf("latbench: no sample succeeded\n");
        return EXIT_FAILURE;
    }
    uint64_t sum = 0;
    for (int i = 0; i < ok; i++) {
        sum += lat[i];
    }
    printf("latbench: deadline -> acknowledged, microseconds\n"
           "  min %u   median %u   mean %u   p99 %u   max %u   "
           "(%d ok, %d failed)\n",
           (unsigned)lat[0], (unsigned)lat[ok / 2], (unsigned)(sum / (uint64_t)ok),
           (unsigned)lat[(int)((double)(ok - 1) * 0.99)],
           (unsigned)lat[ok - 1], ok, failed);
    return EXIT_SUCCESS;
}
