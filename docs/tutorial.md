# An alert that does not get lost: a QNX message-passing walkthrough

This tutorial builds the core of Havenby Lantern in seven steps: two servers, a watchman and a caregiver station that together make one promise — *once an alert has been accepted, somebody is told, even if a process crashes or freezes on the way.*

It uses only what ships with QNX SDP 8.0: `name_attach`, `MsgSend`/`MsgReceive`/`MsgReply`, pulses, `TimerTimeout` and thread priorities. No resource-manager framework, no third-party code. Every excerpt is from this repository, and the last section shows the real log of the result running on QNX 8.0.

You need: QNX SDP 8.0 (the free non-commercial licence is fine), a QNX 8.0 target (a VM made by `mkqnximage` will do), and some C.

Two traps are easy to fall into along the way. They are marked **Trap** below; if you read nothing else, read those.

## The shape

```
 client --MsgSend--> scored --MsgSend--> alertd
                       :                    :
                       :....heartbeats.....:
                               :
                             watch
```

- `alertd` accepts an alert, makes it durable, confirms.
- `scored` decides an alert is owed and owns it until `alertd` has confirmed.
- `watch` starts both and replaces whichever one dies or hangs.

Messages only ever flow *left to right and down*. That rule matters in step 6.

## Step 1 — a server you can find by name

`name_attach()` creates a channel and registers a name under `/dev/name/local`. The receive loop has to tell three things apart: a pulse (`rcvid == 0`), the connect message that `name_open()` sends, and our own messages.

```c
name_attach_t *att = name_attach(NULL, LANTERN_ALERT_NAME, 0);

for (;;) {
    long rcvid = MsgReceive(att->chid, &msg, sizeof(msg), &info);
    if (rcvid == 0) {                    /* pulse */
        ...
        continue;
    }
    switch (msg.type) {
    case _IO_CONNECT:                    /* sent by name_open() */
        MsgReply(rcvid, EOK, NULL, 0);
        break;
    case LMSG_ALERT:
        ...
    default:
        MsgError(rcvid, ENOSYS);
    }
}
```

Our message types start above `_IO_MAX` so they can never be mistaken for a system I/O message. A compile-time check keeps it that way:

```c
#define LMSG_BASE 0x0300
_Static_assert(LMSG_BASE > _IO_MAX, "LMSG_BASE must be above _IO_MAX");
```

Every message starts with a `uint16_t type`, the same place a pulse and an `_IO_CONNECT` keep theirs, so one `switch` handles all three.

## Step 2 — the reply is the confirmation

`MsgSend()` blocks until the server calls `MsgReply()`. That gives us a confirmation for free, as long as the server does the important work *before* it replies:

```c
case LMSG_ALERT: {
    ...
    if (!duplicate) {
        /* On disk first, then the reply. If the write fails the
         * sender gets an error and keeps the alert. */
        if (ljournal_appendf(&journal, "A %" PRIu64 " ...", a.id, ...) != 0) {
            MsgError(rcvid, EIO);
            break;
        }
        mark_seen(a.id);
    }
    ...
    MsgReply(rcvid, EOK, &reply, sizeof(reply));
    announce(&a, latency_us, duplicate);   /* after the reply: a slow
                                              console cannot delay it */
    break;
}
```

`ljournal_appendf()` formats one line, writes it with a single `write()` and calls `fsync()`. So when `MsgSend()` returns success on the other side, the alert is on stable storage. If the server dies before replying, `MsgSend()` fails and the sender still has the alert.

Each alert carries an id. `alertd` remembers the ids it has journalled (and reloads them from the journal at start-up), so receiving the same alert twice is harmless. That turns "at least once" into "effectively once".

## Step 3 — own the alert until it is confirmed

`scored` must survive its own death too. The trick is to write the submission *and what follows from it* as one record:

```
S <id> <when> <scale> <total> <level> <reason>     a questionnaire and its result
K <id> <latency_us>                                the alert for <id> was confirmed
```

A record whose level is "support" or "high" is an alert that is owed until a `K` line with the same id appears. There is no window in which the answer is stored but the debt is not, or the other way round. On start-up the journal is replayed and every `S` without a `K` goes back on the pending list:

```c
static void replay_cb(const char *rec, void *arg)
{
    ...
    } else if (sscanf(rec, "S %" SCNu64 " %" SCNd64 " %u %u %u %u", ...) == 6) {
        apply(s, 'S', id, when_s, (int)a, &r, ctx->now_mono_ns);   /* may add a pending alert */
    } else if (sscanf(rec, "K %" SCNu64 " %u", &id, &a) == 2) {
        drop_pending(s, id);
    }
}
```

Two details make the journal trustworthy. Every line ends in a CRC, so a line torn by a power cut is detected and skipped. And when the journal is reopened, a torn tail is terminated with a newline first — otherwise the next good record would be glued to the fragment and lost with it. The host unit tests (`make test`) cover both.

None of this is QNX-specific, which is deliberate: `journal.c`, `state.c` and `rules.c` are plain C and are unit-tested on a Linux host.

## Step 4 — send with a timeout, retry on a pulse

`scored` sends the alert with a kernel timeout, so a server that is not listening cannot hold it for ever:

```c
static inline long msg_send_timeout(int coid, const void *smsg, size_t sbytes,
                                    void *rmsg, size_t rbytes, uint64_t timeout_ns)
{
    if (TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                     NULL, &timeout_ns, NULL) == -1) {
        return -1;
    }
    return MsgSend(coid, smsg, sbytes, rmsg, rbytes);
}
```

> **Trap 1: the timeout does not always get you out.**
> A channel made by `name_attach()` carries `_NTO_CHF_UNBLOCK`. While you are SEND-blocked (the server has not received yet) the timeout works as you expect: `MsgSend()` fails with `ETIMEDOUT`. But once the server *has* received your message you are REPLY-blocked, and on such a channel the kernel does not pull you out. It sends the server a `_PULSE_CODE_UNBLOCK` pulse and leaves you blocked until the server replies or dies.
>
> For an alert that is exactly right: you never end up unsure whether it was accepted. But it means a timeout alone cannot protect you from a server that hangs *while holding your message*. Something else has to kill that server; when it dies, the kernel fails your `MsgSend()` with `ESRCH` and you retry. That something is the watchman in step 6. The first draft of the watchman pinged its servers with `msg_send_timeout()`, which would have let a hung server hang the watchman.

Retries are driven by a periodic timer that delivers a pulse to the server's own channel, so they are handled in the same loop as everything else and need no second thread:

```c
int coid = ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0);
SIGEV_PULSE_INIT(&ev, coid, prio, LPULSE_TICK, 0);
timer_create(CLOCK_MONOTONIC, &ev, &timer);
...
case LPULSE_TICK:
    lantern_heartbeat(&watch_coid);
    flush_pending();          /* try every alert that is still owed */
    break;
```

## Step 5 — the alert goes first

QNX runs the highest-priority ready thread, always. And a server thread that receives a message runs at the *sender's* priority. So to make the alert path outrank everything else, the sender raises its own priority around the send; the server follows without being told:

```c
pthread_setschedprio(pthread_self(), LANTERN_PRIO_ALERT);      /* 50 */
long rc = msg_send_timeout(alert_coid, &a, sizeof(a), &r, sizeof(r), ALERT_TIMEOUT_NS);
...
pthread_setschedprio(pthread_self(), LANTERN_PRIO_NORMAL);     /* 10 */
```

`lantern_latbench` measures what this buys. It keeps every CPU busy with threads at priority 8, then times "deadline → alert server has answered" with the probe at priority 50 and again at priority 8. In a QNX 8.0 virtual machine, 1000 samples each:

| Alert path runs at | median | 99th percentile | worst |
|---|---|---|---|
| priority 50, above the load | 1.40 ms | 2.61 ms | 4.12 ms |
| priority 8, the same as the load | 17.59 ms | 30.65 ms | 56.57 ms |

Same code, same load, one number changed.

> **A note for anyone measuring in a VM.** On the test host VirtualBox runs on top of Hyper-V, and there a virtual CPU that spins without ever trapping is not interrupted: the guest's timers simply stop until the spinning thread ends. The first attempt at this measurement froze the whole VM. `lantern_latbench -x` makes each load thread execute a CPUID instruction every few thousand iterations; CPUID always traps to the hypervisor, which can then deliver the pending timer interrupt. The figures above were taken with `-x`. They show what priority does. They are not hard real-time guarantees.

## Step 6 — a watchman that cannot be made to wait

The watchman has to notice two different failures.

**A process dies.** Each server connects to the watchman's channel (it does so to send heartbeats). When a process dies, the kernel closes its connections, and a channel with `_NTO_CHF_DISCONNECT` — which `name_attach()` sets — gets a `_PULSE_CODE_DISCONNECT` pulse carrying the server connection id. Nobody polls:

```c
case _PULSE_CODE_DISCONNECT: {
    int scoid = msg.pulse.scoid;
    child_t *c = by_scoid(scoid);
    ConnectDetach(scoid);
    if (c != NULL) {
        c->scoid = -1;
        replace(c, "died (kernel disconnect pulse)");
    }
    break;
}
```

**A process hangs.** It is alive, so the kernel says nothing. Each server therefore sends a heartbeat pulse from its main loop on every tick:

```c
MsgSendPulse(*watch_coid, LANTERN_PRIO_WATCH, LPULSE_HEARTBEAT, (int)getpid());
```

A pulse never blocks the sender, and it comes from the main loop, so it proves the loop is turning, not merely that the process exists. The watchman counts ticks since each server's last heartbeat; after eight silent ticks it kills the server and starts a new one.

> **Trap 2: two processes that `name_open()` each other can deadlock.**
> `name_open()` sends a connect message and waits for the reply. If the watchman opens a connection to a server at the same moment the server opens one to the watchman, each is blocked sending to the other and neither is in `MsgReceive()`. The fix is a rule, not a lock: decide which way blocking sends may go and never break it. Here the servers connect to the watchman; the watchman only ever *replies*. It learns everything it needs from pulses.

One more detail. When `alertd` hangs, `scored` may be REPLY-blocked on it (Trap 1) and so cannot send heartbeats either. The first version killed both. Now, when the watchman replaces one server it gives the others a fresh allowance of ticks: the kernel has just failed their blocked send, so they are about to carry on.

```c
for (int i = 0; i < N_CHILDREN; i++) {
    if (&children[i] != c) {
        children[i].silent = 0;
    }
}
```

## Step 7 — the caregiver's end: ask, never be asked

"Somebody is told" needs a somebody. `lantern_carer` stands in for a lamp at a nurses' station: it lists the alerts nobody has seen yet, sounds when one arrives, and lets a caregiver mark one as seen.

The tempting design is for `alertd` to send each new alert to the station. That breaks the rule from step 6: a station that hangs would hold `alertd` in a blocked send, and `alertd` is the one process that must always be ready to receive. So the dependency runs the other way. The station asks four times a second; `alertd` answers at once from memory and never sends to the station at all:

```c
case LMSG_CARER_POLL: {
    lmsg_carer_reply_t r;
    memset(&r, 0, sizeof(r));
    r.status = LSTATUS_OK;
    r.n_open = (uint32_t)n_open;
    r.n_total = n_total;
    for (int i = 0; i < n_open && i < LANTERN_OPEN_SHOWN; i++) {
        r.open[i] = open_list[i];
    }
    MsgReply(rcvid, EOK, &r, sizeof(r));
    break;
}
```

A quarter of a second is nothing to a person walking to a bedside, and in exchange the station can be slow, hung, restarted or absent without the alert path noticing.

"Seen" is a fact like any other, so it gets the same treatment as the alert itself: on disk first, then the reply.

```c
for (int i = 0; i < n_open; i++) {
    if (open_list[i].id == id) {
        /* on disk first, like the alert itself */
        if (ljournal_appendf(&journal, "C %" PRIu64 " %" PRId64, id,
                             (int64_t)time(NULL)) != 0) {
            r.status = -1;
            break;
        }
        open_remove(id);
        r.status = LSTATUS_OK;
        break;
    }
}
```

If the write fails the station gets an error (`MsgError(rcvid, EIO)`) and the alert stays open.

On start-up `alertd` rebuilds the list from its journal: every `A` line opens an alert, every `C` line closes one. An alert now has three states that survive any crash — owed (`scored`'s journal), confirmed (`A`), seen by a person (`C`).

The station keeps nothing. Kill `alertd` between two looks and the list is the same:

```
[alertd  2501516.1 ms] ready pid=5906463, 4 alerts on record, 4 not yet seen by a caregiver, 0 torn lines skipped
[alertd  2503526.6 ms] seen by a caregiver id=6042428319695338949, 3 still waiting
[alertd  2503529.3 ms] seen by a caregiver id=6033421120445147749, 2 still waiting
[watch   2503550.1 ms] alertd (pid 5906463) died (kernel disconnect pulse); restarting
[alertd  2503551.7 ms] ready pid=5984287, 4 alerts on record, 2 not yet seen by a caregiver, 0 torn lines skipped
```

(From the VMware run. The alert server's "ready" line gained the "not yet seen" count when this step was added; the log in the next section is from an earlier build and does not have it.)

## Try to break it

Start everything, submit an elevated score and a high one, then `kill -9` the alert server, `kill -9` the scoring server, and finally `kill -STOP` the alert server and submit a high alert into the frozen system. This is the watchman's log of that run on QNX 8.0 (milliseconds since boot):

```
[watch     13692.3 ms] night watch begins (pid 643097), servers in /data/lantern/bin
[alertd    13732.9 ms] ready pid=651291, 0 alerts on record, 0 torn lines skipped
[watch     13745.6 ms] alertd is up (pid 651291)
[scored    13757.9 ms] ready pid=651292, replayed 0 records (0 torn lines skipped), 0 alerts pending
[watch     13759.6 ms] scored is up (pid 651292)
[alertd    15876.9 ms] *** ALERT level=support reason="total in the elevated band" id=768708419335148477 latency=11065 us
[alertd    15931.0 ms] *** ALERT level=high reason="self-harm item answered above zero" id=759701220081707961 latency=12913 us
[watch     16059.6 ms] alertd (pid 651291) died (kernel disconnect pulse); restarting
[alertd    16073.9 ms] ready pid=770075, 2 alerts on record, 0 torn lines skipped
[watch     16074.4 ms] alertd is back (pid 770075) after 14.7 ms, restart #1
[alertd    16102.6 ms] *** ALERT level=support reason="total in the severe band" id=854276812253388971 latency=16176 us
[watch     17228.4 ms] scored (pid 651292) died (kernel disconnect pulse); restarting
[scored    17232.8 ms] ready pid=835612, replayed 8 records (0 torn lines skipped), 0 alerts pending
[watch     17232.8 ms] scored is back (pid 835612) after 4.4 ms, restart #1
[watch     19093.7 ms] alertd (pid 770075) stopped sending heartbeats; restarting
[scored    19093.8 ms] alert id=1007399199628229156 not acknowledged (No such process); kept pending
[alertd    19099.8 ms] ready pid=892957, 3 alerts on record, 0 torn lines skipped
[watch     19099.9 ms] alertd is back (pid 892957) after 6.2 ms, restart #2
[alertd    19156.5 ms] *** ALERT level=high reason="self-harm item answered above zero" id=1007399199628229156 latency=787932 us
[scored    19167.7 ms] alert id=1007399199628229156 acknowledged after 804718 us
```

Read the last five lines against the two traps. The frozen `alertd` goes silent; `scored` is stuck on it and its timeout cannot free it (Trap 1). After eight missed heartbeats the watchman kills `alertd`. The same instant, the kernel fails `scored`'s send with `ESRCH` ("No such process") and `scored` keeps the alert as pending. Six milliseconds later a new `alertd` is up, having reloaded three alerts from its journal. On its next tick `scored` sends the held alert, and 788 ms after it was triggered it is confirmed. `scored` was not restarted.

Afterwards the two journals agree: four alerts owed, four confirmed, the same four ids on the alert server's side.

Caveat: this ran in a virtual machine on a busy host. The figures show the flow is right; they are not real-time guarantees.

## Lessons

1. Let the reply mean something. If the server replies only after the work is durable, the client needs no separate acknowledgement protocol.
2. Put the fact and its consequence in one record. Then a crash cannot separate them.
3. Give every request an id and make every handler idempotent. Retrying becomes the answer to almost every failure.
4. Know which blocked state your timeout covers (Trap 1).
5. Pick a direction for blocking sends and keep to it (Trap 2). Use pulses for everything that flows the other way.
6. When something must never wait for something else, let the other side do the asking (step 7). Polling is unfashionable and here it is exactly right.
7. Test the logic where it is cheap. The torn-tail bug in the journal was caught by a host unit test in seconds, before the code ever met the target.

## Run it yourself

```
source ~/qnx800/qnxsdp-env.sh && make            # or build.bat on Windows
# put build/lantern_* in /data/lantern/bin on a QNX 8.0 target, then on the target:
cd /data/lantern/bin
./lantern_watch &
./lantern_ui phq9 222222210
kill -9 <pid of lantern_alertd>
./lantern_ui phq9 000000003
cat /data/lantern/lantern.journal /data/lantern/alerts.journal
```

The README has the full build and VM instructions. A second walkthrough, [`sound-on-vmware.md`](sound-on-vmware.md), records how the UI got its sound on QNX 8.0.
