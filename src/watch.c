/*
 * Havenby Lantern - watch, the night watchman.
 *
 * Starts alertd and scored and keeps them alive. It never sends a blocking
 * message to anything it guards, so nothing it guards can make it wait.
 * Three QNX mechanisms do the work:
 *
 *   - Death. Each server connects to our channel. When a server process
 *     dies, the kernel sends us a _PULSE_CODE_DISCONNECT pulse for that
 *     connection. A crash is noticed in the time it takes to deliver one
 *     pulse; nobody polls for it.
 *
 *   - Hang. A process can be alive and useless: stopped, deadlocked or
 *     spinning. Every server sends a heartbeat pulse from its main loop on
 *     each 100 ms tick. Pulses never block the sender. A server that
 *     misses LANTERN_MISSED_MAX ticks in a row is killed and replaced.
 *
 *   - Exit status. As a last net, every tick also collects child exit
 *     statuses with waitpid().
 *
 * The watchman keeps no application state. The servers recover their own
 * state from their journals. In a product, the system launcher would in
 * turn restart the watchman; that is outside this project.
 *
 * Usage: lantern_watch [directory holding lantern_alertd and lantern_scored]
 */
#include "lantern_qnx.h"

#include <libgen.h>
#include <spawn.h>
#include <sys/wait.h>

extern char **environ;

typedef struct {
    const char *label;
    const char *binary;
    char        path[256];
    pid_t       pid;
    int         scoid;     /* its connection to us; -1 until first heartbeat */
    int         silent;    /* ticks since the last heartbeat                 */
    unsigned    restarts;
    uint64_t    down_ns;   /* when we noticed it was gone; 0 = healthy       */
    uint64_t    start_ns;  /* when the current process was started           */
} child_t;

static child_t children[] = {
    { "alertd", "lantern_alertd", "", -1, -1, 0, 0, 0, 0 },
    { "scored", "lantern_scored", "", -1, -1, 0, 0, 0, 0 },
};
#define N_CHILDREN ((int)(sizeof(children) / sizeof(children[0])))

static int start(child_t *c)
{
    char *argv[] = { c->path, NULL };
    pid_t pid;
    int rc = posix_spawn(&pid, c->path, NULL, NULL, argv, environ);
    c->scoid = -1;
    c->silent = 0;
    c->start_ns = mono_ns();
    if (rc != 0) {
        printf("[watch  %10.1f ms] cannot start %s: %s\n", log_ms(), c->path,
               strerror(rc));
        c->pid = -1;
        return -1;
    }
    c->pid = pid;
    return 0;
}

/* The server is gone or useless: clean up and start a replacement. */
static void replace(child_t *c, const char *why)
{
    if (c->down_ns == 0) {
        c->down_ns = mono_ns();
    }
    printf("[watch  %10.1f ms] %s (pid %d) %s; restarting\n", log_ms(),
           c->label, (int)c->pid, why);
    if (c->pid > 0) {
        kill(c->pid, SIGKILL); /* no-op if it is already dead */
        waitpid(c->pid, NULL, WNOHANG);
    }
    c->restarts++;
    start(c);

    /* A server that was waiting on the one we just replaced has been
     * blocked through no fault of its own. The kernel has now failed its
     * send, so it will carry on; give it a fresh allowance of ticks. */
    for (int i = 0; i < N_CHILDREN; i++) {
        if (&children[i] != c) {
            children[i].silent = 0;
        }
    }
}

static child_t *by_pid(pid_t pid)
{
    for (int i = 0; i < N_CHILDREN; i++) {
        if (children[i].pid == pid) {
            return &children[i];
        }
    }
    return NULL;
}

static child_t *by_scoid(int scoid)
{
    for (int i = 0; i < N_CHILDREN; i++) {
        if (children[i].scoid == scoid) {
            return &children[i];
        }
    }
    return NULL;
}

static void heartbeat(pid_t pid, int scoid)
{
    child_t *c = by_pid(pid);
    if (c == NULL) {
        return; /* a late pulse from a process we already replaced */
    }
    c->silent = 0;
    if (c->scoid == -1) { /* first sign of life from this process */
        c->scoid = scoid;
        if (c->down_ns != 0) {
            printf("[watch  %10.1f ms] %s is back (pid %d) after %.1f ms, "
                   "restart #%u\n", log_ms(), c->label, (int)c->pid,
                   (double)(mono_ns() - c->down_ns) / 1e6, c->restarts);
            c->down_ns = 0;
        } else {
            printf("[watch  %10.1f ms] %s is up (pid %d)\n", log_ms(),
                   c->label, (int)c->pid);
        }
    }
}

static void tick(void)
{
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        child_t *c = by_pid(pid);
        if (c != NULL) { /* still thought alive: the pulse has not come yet */
            replace(c, WIFSIGNALED(status) ? "was killed" : "exited");
        }
    }

    for (int i = 0; i < N_CHILDREN; i++) {
        child_t *c = &children[i];
        if (c->pid <= 0) { /* an earlier start failed; try again */
            start(c);
            continue;
        }
        if (++c->silent > LANTERN_MISSED_MAX) {
            replace(c, (c->scoid == -1) ? "never came up"
                                        : "stopped sending heartbeats");
        }
    }
}

int main(int argc, char **argv)
{
    union {
        uint16_t      type;
        struct _pulse pulse;
        char          pad[128];
    } msg;

    setvbuf(stdout, NULL, _IOLBF, 0);

    /* Find the servers next to this binary unless a directory is given. */
    char self_path[256];
    snprintf(self_path, sizeof(self_path), "%s", argv[0]);
    const char *bindir = (argc > 1) ? argv[1] : dirname(self_path);
    for (int i = 0; i < N_CHILDREN; i++) {
        snprintf(children[i].path, sizeof(children[i].path), "%s/%s", bindir,
                 children[i].binary);
    }

    /* The watchman must get the CPU while the things it guards misbehave. */
    pthread_setschedprio(pthread_self(), LANTERN_PRIO_WATCH);

    name_attach_t *att = name_attach(NULL, LANTERN_WATCH_NAME, 0);
    if (att == NULL) {
        perror("[watch] name_attach (is another watchman running?)");
        return EXIT_FAILURE;
    }
    if (lantern_tick_start(att->chid, LANTERN_PRIO_WATCH) == -1) {
        perror("[watch] tick timer");
        return EXIT_FAILURE;
    }

    printf("[watch  %10.1f ms] night watch begins (pid %d), servers in %s\n",
           log_ms(), (int)getpid(), bindir);
    for (int i = 0; i < N_CHILDREN; i++) {
        start(&children[i]);
    }

    for (;;) {
        long rcvid = MsgReceive(att->chid, &msg, sizeof(msg), NULL);
        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("[watch] MsgReceive");
            return EXIT_FAILURE;
        }
        if (rcvid > 0) {
            /* The only message we expect is the connect from name_open().
             * We answer at once and never hold a client. */
            if (msg.type == _IO_CONNECT) {
                MsgReply(rcvid, EOK, NULL, 0);
            } else {
                MsgError(rcvid, ENOSYS);
            }
            continue;
        }

        switch (msg.pulse.code) {
        case LPULSE_HEARTBEAT:
            heartbeat((pid_t)msg.pulse.value.sival_int, msg.pulse.scoid);
            break;
        case LPULSE_TICK:
            tick();
            break;
        case _PULSE_CODE_DISCONNECT: {
            /* A client's connection is gone: for our servers that means
             * the process died. */
            int scoid = msg.pulse.scoid;
            child_t *c = by_scoid(scoid);
            ConnectDetach(scoid);
            if (c != NULL) {
                c->scoid = -1;
                replace(c, "died (kernel disconnect pulse)");
            }
            break;
        }
        default:
            break;
        }
    }
}
