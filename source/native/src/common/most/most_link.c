/* The MOST UDS tunnel over the DSI client.
 *
 * most_request() wraps one inner UDS request in a 0x0F0B tunnel datagram for instance 0xF0 (FBlock 0x06,
 * FktID 0x050) and waits on a condition variable for the matching Status report, which h_report() hands
 * across under g_mu. Open order: wait for the MOST client, then register the key, then wait for
 * informationConnect; the server only announces the target after the register.
 *
 * g_mu and g_cv are created once and never destroyed, so a DSI thread that outlives a failed close can
 * still lock them safely. Reply bytes are only read byte-wise. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <time.h>
#include "most_link.h"
#include "dsi_abi.h"
#include "dsi_client.h"
#include "most_proto.h"

#define MOST_ROLE        "MOSTSubSystem"
#define MOST_FBLOCK      0x06
#define MOST_INSTANCE    0xF0
#define MOST_KEY         ((uint16_t)((MOST_FBLOCK << 8) | MOST_INSTANCE))

/* The target we register for. The tunnel always wants 06.F0, but --mfn needs to address
   other FBlocks, and a reply only reaches us if we registered that block's key: probing
   06.F2 and 06.FA -- the same device 0x1002 as 06.F0 -- returned nothing at all until the
   registration followed the target. */
static uint8_t  g_tgt_fb   = MOST_FBLOCK;
static uint8_t  g_tgt_inst = MOST_INSTANCE;
static uint16_t g_tgt_key  = MOST_KEY;

void most_set_target(uint8_t fblock, uint8_t inst)
{
    g_tgt_fb = fblock;
    g_tgt_inst = inst;
    g_tgt_key = (uint16_t)((fblock << 8) | inst);
}
#define MOST_FKTID       0x050
#define MOST_ROUTINE     0x0F0B
#define MOST_DIAG_SRC    0x63

#define REQ_MAX          16
#define REPLY_CAP_DEF    64     /* most_request's reply cap */
#define FRAME_MAX        80     /* 9 header bytes and the inner request */
#define JOIN_STEP_MS     50
#define JOIN_MAX_MS      3000
#define PENDING_TOTAL_MS 5000   /* responsePending may stretch one request this long in all */
#define STOP_SLICE_MS    100    /* how often a wait looks at the running flag */

enum uds_result { UDS_POSITIVE, UDS_NEGATIVE, UDS_PENDING, UDS_MISMATCH };

struct most_ctx {
    int timeout_ms;          /* the open's; most_request's wait */
    pthread_t thr;
    int thr_running;         /* created and not yet joined; caller thread only */
    /* Below, guarded by g_mu. */
    int have_client, have_target;
    int retargeting;         /* a deliberate unregister is in flight: a target-down is expected */
    int registry_lacks_key;  /* decides NO_TARGET over NO_SERVER at the open timeout */
    int route_refused;       /* outer 7F 31 to the request in flight */
    unsigned route_nrc;      /* its NRC byte, so the caller can tell busy from refused */
    int disconnected, thread_exited, closing;
    int waiting, reply_ready, pending_seen;
    uint8_t req[REQ_MAX];
    uint8_t ecu;             /* the target in flight, for the reply-frame ECU comparison */
    uint8_t ecu_mismatch;    /* frame ECU when it differed from ecu; 0 when it matched */
    size_t req_len;
    uint8_t *resp;           /* the waiter's buffer; NULL once it must not be written */
    size_t resp_cap;         /* min(caller's cap, MOST_INNER_MAX) */
    size_t *resp_len;
};

static struct most_ctx g_most;
unsigned most_last_route_nrc(void) { return g_most.route_nrc; }
static int g_stuck;          /* a DSI thread never stopped: no second client in this process */
static pthread_mutex_t g_mu;
static pthread_cond_t g_cv;
static clockid_t g_clk = CLOCK_REALTIME;
static int g_sync_inited;
static const volatile sig_atomic_t *g_running;   /* waits end early once it reads 0 */

static void sync_init_once(void)
{
    pthread_condattr_t ca;
    if (g_sync_inited) return;
    pthread_mutex_init(&g_mu, NULL);
    pthread_condattr_init(&ca);
    /* Deadlines must use the clock the condition variable really runs on. */
#ifdef __APPLE__
    g_clk = CLOCK_REALTIME;   /* no pthread_condattr_setclock */
#else
    g_clk = pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) == 0 ? CLOCK_MONOTONIC : CLOCK_REALTIME;
#endif
    pthread_cond_init(&g_cv, &ca);
    pthread_condattr_destroy(&ca);
    g_sync_inited = 1;
}

static void deadline_in(struct timespec *ts, int ms)
{
    clock_gettime(g_clk, ts);
    ts->tv_sec += ms / 1000;
    ts->tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts->tv_nsec >= 1000000000L) { ts->tv_sec += 1; ts->tv_nsec -= 1000000000L; }
}

static int ts_after(const struct timespec *a, const struct timespec *b)
{
    return a->tv_sec != b->tv_sec ? a->tv_sec > b->tv_sec : a->tv_nsec > b->tv_nsec;
}

static int stopping(void) { return g_running && !*g_running; }

/* pthread_cond_timedwait on g_cv up to dl, in slices that notice the running flag. ETIMEDOUT at dl or
   once stopping; 0 otherwise, so the caller rechecks its condition. Caller holds g_mu. */
static int wait_until(const struct timespec *dl)
{
    struct timespec slice, now;
    if (stopping()) return ETIMEDOUT;
    deadline_in(&slice, STOP_SLICE_MS);
    if (ts_after(&slice, dl)) slice = *dl;
    if (pthread_cond_timedwait(&g_cv, &g_mu, &slice) != ETIMEDOUT) return 0;
    clock_gettime(g_clk, &now);
    return !ts_after(dl, &now) || stopping() ? ETIMEDOUT : 0;
}

/* Classifies resp as the reply to req. Positive 0x22 must echo the DID, 0x01 the PID and 0x19 the
   subfunction; 0x2C and 0x2F echo up to three bytes, so MHD's three-byte 2F 01 <slot> echoes two. */
static enum uds_result uds_check(const uint8_t *req, size_t req_len, const uint8_t *resp, size_t resp_len)
{
    size_t echo = 0;
    if (req_len < 1 || resp_len < 1) return UDS_MISMATCH;
    if (resp[0] == 0x7F) {
        if (resp_len < 3 || resp[1] != req[0]) return UDS_MISMATCH;
        return resp[2] == 0x78 ? UDS_PENDING : UDS_NEGATIVE;
    }
    if (resp[0] != (uint8_t)(req[0] + 0x40)) return UDS_MISMATCH;
    if (req[0] == 0x22 || req[0] == 0x2E) echo = 2;        /* the DID */
    else if (req[0] == 0x01 || req[0] == 0x19 || req[0] == 0x21) echo = 1;
                                        /* the PID, the subfunction, the local identifier */
    else if (req[0] == 0x31) echo = 3;  /* subfunction + 2-byte routine id, per ISO 14229-1.
                                           CORRECTED 2026-11-28: this used to say "without
                                           this, a 71 to ANY routine was accepted as the
                                           answer to ours", which was not a finding. uds_check
                                           only ever sees the INNER UDS payload, and the outer
                                           tunnel routine is already validated in
                                           most_tunnel_parse. No caller in this tree sends an
                                           inner 0x31, so this arm is correct but unexercised.
                                           Kept for when something does. */
    /* 0x2C: ISO's clearDynamicallyDefinedDataIdentifier may omit the DID ("clear all"), which
       is a 2-byte request; echo 2 then makes req_len < 1 + echo and the reply is discarded,
       so such a request could never be matched. ISO's own shape is subFunction + DID, hence
       1 when the DID is absent. 0x2F echoes DID + control parameter. */
    else if (req[0] == 0x2C) echo = req_len >= 4 ? 3 : 1;
    else if (req[0] == 0x2F) echo = req_len > 3 ? 3 : 2;
    if (echo && (req_len < 1 + echo || resp_len < 1 + echo || memcmp(req + 1, resp + 1, echo)))
        return UDS_MISMATCH;
    return UDS_POSITIVE;
}

static void wake(void) { pthread_cond_broadcast(&g_cv); }

static void h_connected(void *u) { (void)u; }   /* responseMOSTClient is the real gate */

static void h_disconnected(void *u)
{
    struct most_ctx *m = u;
    pthread_mutex_lock(&g_mu);
    m->have_client = m->have_target = 0;
    m->disconnected = 1;
    wake();
    pthread_mutex_unlock(&g_mu);
}

/* Our own address on the ring. The DSI hands both to us here at connect and they were
   discarded, which is why arming a MOST Notification looked impossible: Notification's Set
   takes the DeviceID that the pushes should be sent to, and that is this one. */
static uint32_t g_own_client;
static uint16_t g_own_device;

static void h_most_client(void *u, uint32_t client_id, uint16_t device_id)
{
    struct most_ctx *m = u;
    pthread_mutex_lock(&g_mu);
    g_own_client = client_id;
    g_own_device = device_id;
    m->have_client = 1;
    wake();
    pthread_mutex_unlock(&g_mu);
}

int most_own_ids(uint32_t *client, uint16_t *device)
{
    int known;
    pthread_mutex_lock(&g_mu);
    known = g_own_device != 0 || g_own_client != 0;
    if (client) *client = g_own_client;
    if (device) *device = g_own_device;
    pthread_mutex_unlock(&g_mu);
    return known;
}

/* The ring's own enumeration, as the DSI server hands it to us at connect: (device, key) for
   every FBlock instance present, key = fblock<<8 | inst. Captured rather than printed, because
   this arrives on the DSI thread that also delivers informationConnect and formatting it there
   once cost us the open. */
#define MOST_REG_MAX 256
static uint16_t g_reg_dev[MOST_REG_MAX], g_reg_key[MOST_REG_MAX];
static int g_reg_n;

/* Registries can arrive in pieces, so one without the key does not end the open's wait. */
static void h_registry(void *u, const uint16_t *pairs, int n_pairs)
{
    struct most_ctx *m = u;
    int i, j, found = 0;
    pthread_mutex_lock(&g_mu);
    for (i = 0; i < n_pairs; i++) {
        if (pairs[2 * i + 1] == g_tgt_key) found = 1;
        for (j = 0; j < g_reg_n; j++)
            if (g_reg_key[j] == pairs[2 * i + 1]) break;
        if (j == g_reg_n && g_reg_n < MOST_REG_MAX) {
            g_reg_dev[g_reg_n] = pairs[2 * i];
            g_reg_key[g_reg_n] = pairs[2 * i + 1];
            g_reg_n++;
        }
    }
    if (!found) m->registry_lacks_key = 1;
    pthread_mutex_unlock(&g_mu);
}

int most_registry(uint16_t *dev, uint16_t *key, int max)
{
    int n;
    pthread_mutex_lock(&g_mu);
    n = g_reg_n < max ? g_reg_n : max;
    if (n > 0) {
        memcpy(dev, g_reg_dev, (size_t)n * sizeof *dev);
        memcpy(key, g_reg_key, (size_t)n * sizeof *key);
    }
    pthread_mutex_unlock(&g_mu);
    return n;
}

static void h_target_up(void *u, uint16_t device)
{
    struct most_ctx *m = u;
    (void)device;
    pthread_mutex_lock(&g_mu);
    m->have_target = 1;
    wake();
    pthread_mutex_unlock(&g_mu);
}

static void h_target_down(void *u)
{
    struct most_ctx *m = u;
    pthread_mutex_lock(&g_mu);
    m->have_target = 0;
    if (!m->retargeting) m->disconnected = 1;
    wake();
    pthread_mutex_unlock(&g_mu);
}

/* A FktID 0x050 report: [src][tgt], then either 71 01 <routine> <ecu> <len:2> <inner> (the ECU's reply) or
   7F 31 <nrc> (the tunnel routine itself refused). 7F 31 78 and an inner 7F xx 78 mean pending: keep waiting. */
/* Probe mode: print every report rather than parsing it as a tunnel frame. Set only while
   most_probe_fn waits, so the normal path is untouched. */
static int g_probe, g_probe_seen;
static uint8_t *g_probe_out;      /* first report's payload, for a caller that parses it */
static size_t   g_probe_out_cap, *g_probe_out_len;
/* most_get_fn narrows the capture: only a Status (op C) report for this one FktID counts, the
   line is not printed, and the waiter is released at the first match. 0 = most_probe_fn's
   any-report behaviour. Needed because C02 and C09 are both 8 bytes: an unfiltered "first
   report" let a late C09 temperature reply be decoded as pressures. */
static unsigned g_probe_fkt;      /* 0 = any; otherwise 0x1000 | fkt */

static void h_report(void *u, uint16_t fkt, uint8_t op, const uint8_t *p, size_t n)
{
    uint8_t frame_ecu = 0;
    struct most_ctx *m = u;
    static uint8_t inner[MOST_INNER_MAX];   /* static: small DSI thread stack; reports are serialized */
    size_t ilen = 0;
    enum uds_result r;
    /* Which capture a report belongs to -- filtered Get, any-report probe, or neither -- is
       decided and acted on in one hold of g_mu: most_get_fn and most_probe_fn arm and clear
       the capture under it, so a report cannot be classified against one state and copied
       under another. Only the probe's text is written after the lock is released. */
    {
        int generic = 0;
        pthread_mutex_lock(&g_mu);
        if (g_probe && g_probe_fkt) {
            if (op == 0x0C && (0x1000u | fkt) == g_probe_fkt && g_probe_seen == 0) {
                if (g_probe_out && g_probe_out_len) {
                    size_t cp = n < g_probe_out_cap ? n : g_probe_out_cap;
                    if (cp) memcpy(g_probe_out, p, cp);
                    *g_probe_out_len = cp;
                }
                g_probe_seen = 1;
                wake();
            }
            pthread_mutex_unlock(&g_mu);
            return;
        }
        if (g_probe) {
            if (g_probe_seen == 0 && g_probe_out && g_probe_out_len) {
                size_t cp = n < g_probe_out_cap ? n : g_probe_out_cap;
                if (cp) memcpy(g_probe_out, p, cp);
                *g_probe_out_len = cp;
            }
            g_probe_seen++;
            wake();
            generic = 1;
        }
        pthread_mutex_unlock(&g_mu);
        if (generic) {
            /* One write, not one per byte. The caller prints its own lines from another thread
               onto the same unbuffered stream, and fprintf is not atomic, so a payload emitted
               a byte at a time gets cut in half by whatever the other thread writes next. A ring
               walk produced exactly that, and a spliced payload is indistinguishable from a
               short one. */
            static char line[1200];
            size_t k, used = 0;
            used = (size_t)snprintf(line, sizeof line, "[probe] fkt=%03X op=%X len=%u p=",
                                    (unsigned)fkt, (unsigned)op, (unsigned)n);
            for (k = 0; k < n && k < 512 && used + 3 < sizeof line; k++)
                used += (size_t)snprintf(line + used, sizeof line - used, "%02x", p[k]);
            snprintf(line + used, sizeof line - used, "%s\n", n > 512 ? "..." : "");
            fputs(line, stderr);
            return;
        }
    }
    (void)op;
    pthread_mutex_lock(&g_mu);
    if (!m->waiting || m->reply_ready || fkt != MOST_FKTID || n < 2) goto out;
    if (n >= 5 && p[2] == 0x7F && p[3] == 0x31 && p[4] == 0x78) { m->pending_seen = 1; wake(); goto out; }
    if (n >= 4 && p[2] == 0x7F && p[3] == 0x31) {
        m->route_nrc = n >= 5 ? p[4] : 0;
        m->route_refused = 1; wake(); goto out;
    }
    if (most_tunnel_parse(p + 2, n - 2, MOST_ROUTINE, &frame_ecu, inner, m->resp_cap, &ilen) != 0) goto out;
    /* A reply whose frame names a different target than the request. This is how one
       module's answer would be attributed to another, and nothing else in the stack can
       catch it: the routine id is the same on every tunnelled request and the inner UDS
       echo cannot separate two modules when the request bytes match. It is logged and the
       reply is still accepted, because every reply frame captured from this car so far
       carries 0x12 and every request captured was addressed to 0x12 -- an echo and a
       constant look identical in that data. Capture a reply to a 0x18 request on the car to
       settle it; if this byte tracks the target, turn this into a `goto out`. */
    if (frame_ecu != m->ecu)
        m->ecu_mismatch = frame_ecu;   /* reported by the waiter, not from this thread */
    r = uds_check(m->req, m->req_len, inner, ilen);
    if (r == UDS_MISMATCH) goto out;   /* a reply to some other request */
    if (r == UDS_PENDING) { m->pending_seen = 1; wake(); goto out; }
    if (m->resp && m->resp_cap) {
        size_t cp = ilen < m->resp_cap ? ilen : m->resp_cap;
        if (cp) memcpy(m->resp, inner, cp);
        if (m->resp_len) *m->resp_len = cp;
    } else if (m->resp_len) {
        *m->resp_len = 0;
    }
    m->reply_ready = 1;
    wake();
out:
    pthread_mutex_unlock(&g_mu);
}

static void *most_run(void *arg)
{
    struct most_ctx *m = arg;
    const dsi_handlers_t h = {
        h_connected, h_disconnected, h_most_client, h_registry, h_target_up, h_target_down, h_report
    };
    sigset_t set;
    /* Stop signals belong to the caller's thread. SIGALRM stays deliverable as the hard bound. */
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    dsi_client_run(MOST_ROLE, &h, m);
    pthread_mutex_lock(&g_mu);
    m->thread_exited = m->disconnected = 1;
    m->have_client = m->have_target = 0;
    wake();
    pthread_mutex_unlock(&g_mu);
    return NULL;
}

/* Stops the DSI loop and joins the thread, giving up after JOIN_MAX_MS. 0 when joined. */
static int most_teardown(struct most_ctx *m)
{
    int exited = 0, waited = 0;
    pthread_mutex_lock(&g_mu);
    m->closing = 1;
    m->resp = NULL;
    m->resp_len = NULL;
    wake();
    pthread_mutex_unlock(&g_mu);
    while (waited < JOIN_MAX_MS) {
        struct timespec dl;
        pthread_mutex_lock(&g_mu);
        exited = m->thread_exited;
        pthread_mutex_unlock(&g_mu);
        if (exited) break;
        dsi_client_stop();   /* a no-op until DSIClientRun is running */
        deadline_in(&dl, JOIN_STEP_MS);
        pthread_mutex_lock(&g_mu);
        if (!m->thread_exited) pthread_cond_timedwait(&g_cv, &g_mu, &dl);
        exited = m->thread_exited;
        pthread_mutex_unlock(&g_mu);
        waited += JOIN_STEP_MS;
    }
    m->thr_running = 0;
    if (!exited) { g_stuck = 1; return -1; }   /* left running; the process is expected to exit */
    pthread_join(m->thr, NULL);
    return 0;
}

void most_set_running(const volatile sig_atomic_t *running) { g_running = running; }

enum most_open_rc most_open(int timeout_ms)
{
    struct most_ctx *m = &g_most;
    struct timespec dl;
    enum most_open_rc rc;
    int have_client;
    if (g_stuck || m->thr_running) return MOST_NO_SERVER;
    if (most_dsi_bind() != 0) return MOST_NO_LIBRARY;
    sync_init_once();
    memset(m, 0, sizeof *m);
    g_reg_n = 0;                  /* a new link re-enumerates; stale pairs are worse than none */
    m->timeout_ms = timeout_ms;
    dsi_client_set_target(g_tgt_key, g_tgt_fb, g_tgt_inst);   /* before the client runs */
    if (pthread_create(&m->thr, NULL, most_run, m) != 0) return MOST_NO_SERVER;
    m->thr_running = 1;

    deadline_in(&dl, timeout_ms);
    pthread_mutex_lock(&g_mu);
    while (!m->have_client && !m->disconnected && !m->thread_exited)
        if (wait_until(&dl) == ETIMEDOUT) break;
    have_client = m->have_client;
    pthread_mutex_unlock(&g_mu);
    if (!have_client) return MOST_NO_SERVER;

    dsi_register_target();
    deadline_in(&dl, timeout_ms);
    pthread_mutex_lock(&g_mu);
    while (!m->have_target && !m->disconnected && !m->thread_exited)
        if (wait_until(&dl) == ETIMEDOUT) break;
    if (m->have_target) rc = MOST_UP;
    else if (m->registry_lacks_key && !m->disconnected && !m->thread_exited) rc = MOST_NO_TARGET;
    else rc = MOST_NO_SERVER;
    pthread_mutex_unlock(&g_mu);
    return rc;
}

enum most_rc most_request_wait(uint8_t ecu, const uint8_t *uds, size_t uds_len,
                               uint8_t *resp, size_t resp_cap, size_t *resp_len, unsigned timeout_ms)
{
    struct most_ctx *m = &g_most;
    uint8_t frame[FRAME_MAX];
    size_t flen;
    struct timespec dl, hard;
    enum most_rc rc;
    if (!g_sync_inited) return MOST_CLOSED;
    pthread_mutex_lock(&g_mu);
    m->route_refused = 0;   /* a refusal answers one request only */
    m->route_nrc = 0;
    if (m->closing || m->disconnected || m->thread_exited || !m->have_target ||
        uds_len == 0 || uds_len > sizeof m->req) {
        pthread_mutex_unlock(&g_mu);
        return MOST_CLOSED;
    }
    memcpy(m->req, uds, uds_len);
    m->ecu = ecu;
    m->ecu_mismatch = 0;
    m->req_len = uds_len;
    m->resp = resp;
    m->resp_cap = resp_cap < MOST_INNER_MAX ? resp_cap : MOST_INNER_MAX;
    m->resp_len = resp_len;
    m->reply_ready = m->pending_seen = 0;
    m->waiting = 1;
    pthread_mutex_unlock(&g_mu);

    /* Sent outside the lock; a report arriving at once sets the sticky reply_ready. */
    flen = most_tunnel_build(frame, sizeof frame, MOST_DIAG_SRC, MOST_INSTANCE, MOST_ROUTINE, ecu, uds, uds_len);
    if (!flen || dsi_send_fn(MOST_FBLOCK, MOST_INSTANCE, MOST_FKTID, 0, frame, flen) != 0) {
        pthread_mutex_lock(&g_mu);
        m->waiting = 0;
        m->resp = NULL;
        m->resp_len = NULL;
        pthread_mutex_unlock(&g_mu);
        return MOST_CLOSED;
    }
    deadline_in(&dl, (int)timeout_ms);
    deadline_in(&hard, timeout_ms > PENDING_TOTAL_MS ? (int)timeout_ms : PENDING_TOTAL_MS);
    pthread_mutex_lock(&g_mu);
    for (;;) {
        while (!m->reply_ready && !m->route_refused && !m->closing && !m->disconnected &&
               !m->thread_exited && !m->pending_seen)
            if (wait_until(&dl) == ETIMEDOUT) break;
        if (m->reply_ready || m->route_refused || m->closing || m->disconnected || m->thread_exited) break;
        if (!m->pending_seen || stopping()) break;   /* timed out */
        m->pending_seen = 0;           /* pending: re-arm, never past the hard cap */
        deadline_in(&dl, (int)timeout_ms);
        if (ts_after(&dl, &hard)) dl = hard;
    }
    if (m->closing || m->disconnected || m->thread_exited) rc = MOST_CLOSED;
    /* reply_ready is tested before route_refused: both can be set, because h_report's guard
       blocks on reply_ready but not on route_refused, so a refusal belonging to an earlier
       attempt can land inside this one's window. A refusal cannot legitimately follow a
       positive reply to the same request, so when we have an answer we keep it -- the old
       order threw a good reply away and reported MOST_BUSY, which also inflated busy_streak
       and armed the quiet window for a request that had in fact succeeded. */
    else if (m->reply_ready) rc = MOST_REPLY;
    else if (m->route_refused)
        /* 21 busyRepeatRequest and 25 noResponseFromSubnetComponent are contention, not a
           closed route: the gateway is arbitrating with whatever else holds the K-CAN.
           The two codes do mean different things -- 0x21 is the gateway itself busy, 0x25 is
           the gateway reporting silence from the target it forwarded to -- and it is tempting
           to treat only 0x21 as retryable. On this car that is wrong. With the OBD dongle
           polling at ~41 requests/s the DME goes transiently silent, and a retry after
           MOST_BUSY_PAUSE_MS can land in a gap between the dongle's 30 ms and 125 ms task
           cycles: DID 0x581E answered 6 of 10 reads with the dongle fitted, which is an
           intermittent target rather than a dead route. Both codes retry.
           route_nrc keeps the distinction for diagnosis; only the retry policy is shared.
           Every other NRC, and a refusal that carried no NRC at all, stays MOST_NOROUTE. */
        rc = (m->route_nrc == 0x21 || m->route_nrc == 0x25) ? MOST_BUSY : MOST_NOROUTE;
    else rc = MOST_TIMEOUT;
    /* One write from the caller's thread, so it cannot be spliced by the DSI thread's own
       output (see the note in h_report). A mismatch means the reply frame named a different
       target than we asked for, which is how one module's answer could be read as another's.
       Accepted for now and only reported: see h_report for why, and what would settle it. */
    if (m->ecu_mismatch) {
        char line[96];
        snprintf(line, sizeof line, "[most] reply frame ecu=%02x for a request to ecu=%02x (accepted)\n",
                 (unsigned)m->ecu_mismatch, (unsigned)m->ecu);
        fputs(line, stderr);
    }
    m->waiting = 0;
    m->resp = NULL;
    m->resp_len = NULL;
    pthread_mutex_unlock(&g_mu);
    return rc;
}

enum most_rc most_request(uint8_t ecu, const uint8_t *uds, size_t uds_len,
                          uint8_t *resp, size_t resp_cap, size_t *resp_len)
{
    return most_request_wait(ecu, uds, uds_len, resp, resp_cap < REPLY_CAP_DEF ? resp_cap : REPLY_CAP_DEF,
                             resp_len, (unsigned)g_most.timeout_ms);
}

int most_listen(unsigned wait_ms)
{
    struct timespec dl;
    int seen;
    pthread_mutex_lock(&g_mu);
    g_probe = 1;
    g_probe_seen = 0;
    pthread_mutex_unlock(&g_mu);
    deadline_in(&dl, (int)wait_ms);
    pthread_mutex_lock(&g_mu);
    while (wait_until(&dl) != ETIMEDOUT)
        ;
    seen = g_probe_seen;
    g_probe = 0;
    pthread_mutex_unlock(&g_mu);
    return seen;
}

/* Point the open link at another FBlock instance without tearing the DSI thread down.
   dsi_send_fn routes to the registered target's *device*, so a block on another device is only
   reachable after re-registering: unregister, set the key, register, wait for informationConnect.
   0 when the new target is up, -1 otherwise (the link itself survives a refusal). */
int most_retarget(uint8_t fblock, uint8_t inst, int timeout_ms)
{
    struct most_ctx *m = &g_most;
    struct timespec dl;
    int up;
    if (g_stuck || !m->thr_running) return -1;
    pthread_mutex_lock(&g_mu);
    if (m->disconnected || m->thread_exited) { pthread_mutex_unlock(&g_mu); return -1; }
    m->retargeting = 1;
    pthread_mutex_unlock(&g_mu);
    dsi_unregister_target();
    pthread_mutex_lock(&g_mu);
    m->have_target = 0;
    m->registry_lacks_key = 0;
    pthread_mutex_unlock(&g_mu);
    most_set_target(fblock, inst);
    dsi_client_set_target(g_tgt_key, fblock, inst);
    if (dsi_register_target() != 0) {
        pthread_mutex_lock(&g_mu);
        m->retargeting = 0;
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    deadline_in(&dl, timeout_ms);
    pthread_mutex_lock(&g_mu);
    while (!m->have_target && !m->disconnected && !m->thread_exited)
        if (wait_until(&dl) == ETIMEDOUT) break;
    up = m->have_target;
    m->retargeting = 0;
    pthread_mutex_unlock(&g_mu);
    return up ? 0 : -1;
}

int most_probe_fn(uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op,
                  const uint8_t *payload, size_t n, unsigned wait_ms,
                  uint8_t *first_out, size_t first_cap, size_t *first_len)
{
    struct timespec dl;
    int seen;
    pthread_mutex_lock(&g_mu);
    g_probe = 1;
    g_probe_seen = 0;
    g_probe_out = first_out;
    g_probe_out_cap = first_cap;
    g_probe_out_len = first_len;
    if (first_len) *first_len = 0;
    pthread_mutex_unlock(&g_mu);
    if (dsi_send_fn(fblock, inst, fkt, op, payload, n) != 0) {
        pthread_mutex_lock(&g_mu);
        g_probe = 0;
        g_probe_out = 0;
        g_probe_out_len = 0;
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    /* No reply is itself a result: an FBlock that ignores us is as informative as one that
       answers, so this always waits the full window rather than stopping at the first report. */
    deadline_in(&dl, (int)wait_ms);
    pthread_mutex_lock(&g_mu);
    while (wait_until(&dl) != ETIMEDOUT)
        ;
    seen = g_probe_seen;
    g_probe = 0;
    g_probe_out = 0;
    g_probe_out_len = 0;
    pthread_mutex_unlock(&g_mu);
    return seen;
}

int most_get_fn(uint8_t fblock, uint8_t inst, uint16_t fkt, unsigned wait_ms,
                uint8_t *out, size_t cap, size_t *out_len)
{
    struct timespec dl;
    int seen;
    if (!out || !out_len || fkt > 0xFFF) return -1;
    pthread_mutex_lock(&g_mu);
    g_probe = 1;
    g_probe_fkt = 0x1000u | fkt;
    g_probe_seen = 0;
    g_probe_out = out;
    g_probe_out_cap = cap;
    g_probe_out_len = out_len;
    *out_len = 0;
    pthread_mutex_unlock(&g_mu);
    if (dsi_send_fn(fblock, inst, fkt, 0x01, 0, 0) != 0) {
        pthread_mutex_lock(&g_mu);
        g_probe = 0; g_probe_fkt = 0; g_probe_out = 0; g_probe_out_len = 0;
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    deadline_in(&dl, (int)wait_ms);
    pthread_mutex_lock(&g_mu);
    while (!g_probe_seen && wait_until(&dl) != ETIMEDOUT)
        ;
    seen = g_probe_seen;
    g_probe = 0; g_probe_fkt = 0; g_probe_out = 0; g_probe_out_len = 0;
    pthread_mutex_unlock(&g_mu);
    return seen ? 1 : 0;
}

int most_close(void)
{
    struct most_ctx *m = &g_most;
    if (!m->thr_running) return g_stuck ? -1 : 0;
    /* Target, then client, then stop. Each sends nothing without a MOST client. */
    dsi_unregister_target();
    dsi_unregister_client();
    return most_teardown(m);
}
