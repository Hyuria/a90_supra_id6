/* The diagnostic link every worker uses: HSFZ to the gateway, or the MOST UDS tunnel when HSFZ cannot be
 * reached. One link per process, used from one thread. */
#ifndef DIAG_LINK_H
#define DIAG_LINK_H

#include <signal.h>
#include <stdint.h>

enum { DIAG_AUTO, DIAG_HSFZ, DIAG_MOST, DIAG_DOIP };   /* transport */
enum { DIAG_LOOP, DIAG_ONESHOT };           /* kind */
struct diag_link_cfg { const char *host; unsigned port; int transport; int kind;
                       const char *dsi_name; int session;
                       int check_first;   /* DIAG_AUTO one-shot: TesterPresent an unproven gateway
                                             before a long request (EngineCodes) */
                       /* DIAG_DOIP only (ISO 13400). 0 selects the defaults in diag_link.c: the
                          internal gateway speaks DoIP on this car (Supra Live benchmarks it; see
                          A90-NBTEVO.md), but the exact logical addresses are not yet captured, so
                          these are overridable once a parked capture has them. doip_ecu_base is
                          added to the 1-byte ecu of each request to form the 2-byte target LA. */
                       unsigned doip_tester;      /* tester source logical address (default 0x0EFF) */
                       unsigned doip_ecu_base;    /* target LA = doip_ecu_base + ecu (default 0x0000) */
                       int doip_act;              /* routing activation type (default 0x00) */ };
struct diag_link {
    struct diag_link_cfg cfg;
    int fd, lock;                     /* HSFZ connection and lease lock, -1 when closed */
    int on_most, most_usable, lost, gauge_most_lock;
    int hsfz_seen;                    /* HSFZ has ANSWERED a request: MOST then takes over only after
                                         repeated connect failures, never for silence. Latching this on connect alone stranded the gauges on a
                                         gateway that accepted the socket and returned nothing. */
    unsigned hsfz_fails;              /* failed HSFZ connects in a row */
    unsigned hsfz_mute;               /* consecutive HSFZ requests that drew no reply at all */
    int last_busy;                    /* the last -3 from diag_link_request was "busy" (gateway or
                                         lease occupied), not "unanswered". Busy says nothing about
                                         whether the target module is reachable. */
    char last_kind;                   /* why the last request failed, for the park log: 'T' timeout,
                                         'N' no route, 'M' reply did not match the request, 'B' busy,
                                         'L' lease held elsewhere, 'Z' NRC 0x25 (set by read_did) */
    uint64_t retry_at, lease_until, most_retry_at;
    uint64_t most_yield_until;        /* a loop worker on MOST waits until then before its next request */
    uint64_t busy_quiet_until;        /* contention is sustained: skip retries until then */
    unsigned busy_streak;             /* consecutive requests that exhausted their retries */
    /* Transport failover (DIAG_AUTO only, 2026-12-05). The active transport is on_most; the
       other one is the standby. A request the active transport leaves unanswered is tried once
       on the standby, and an answer there makes it the active one. A loop worker also probes the
       standby with TesterPresent every DIAG_PROBE_MS (backing off while it stays silent), so
       failover goes straight to a transport known to answer. */
    int most_open;                    /* the tunnel is open, whether or not MOST is active */
    int standby_ok;                   /* the standby answered its last probe or failover try */
    unsigned probe_fails;             /* consecutive standby probes/tries with no answer */
    uint64_t probe_at;                /* next standby probe (loop workers) */
    unsigned switches;                /* transport changes in this process */
    int pinned;                       /* diag_link_pin: no automatic failover */
    int use_doip;                     /* the fd transport is DoIP (ISO 13400), not HSFZ */
};

extern volatile sig_atomic_t diag_running;          /* cleared by SIGINT and SIGTERM */
void diag_link_init(struct diag_link *, const struct diag_link_cfg *);
/* SIGINT/SIGTERM clear diag_running, arming alarm(15) once MOST has been used; SIGPIPE is ignored and
   SIGALRM keeps its default action. */
void diag_link_signals(void);
/* 1 when usable (HSFZ connected or MOST up), 0 not yet. Connects, retries and switches to MOST. */
int  diag_link_up(struct diag_link *);
/* The UDS reply length; -1 link lost; -2 negative reply, *negative holding its code; -3 this request failed
   but the link is kept (MOST only). */
int  diag_link_request(struct diag_link *, unsigned ecu, const unsigned char *uds, unsigned n,
                       const unsigned char *prefix, unsigned pn, unsigned char *reply, unsigned cap,
                       unsigned timeout_ms, unsigned *negative);
/* Functional request over HSFZ only (the MOST tunnel addresses one module): one UDS request to the
   functional address `target` (0xDF = every module, as a workshop tester clears), then every reply
   from every module is passed to each(ctx, module, uds_reply, length) until idle_ms pass with none
   (bounded by limit_ms). A module's 7F xx 78 (pending) is not passed on and extends its wait.
   Returns the number of replies passed on, or -1 when HSFZ is unavailable or the send failed. */
int  diag_link_functional(struct diag_link *, unsigned target, const unsigned char *uds, unsigned n,
                          unsigned idle_ms, unsigned limit_ms,
                          void (*each)(void *ctx, unsigned module, const unsigned char *reply, unsigned len),
                          void *ctx);
/* Tear the MOST tunnel down and bring it back up, clearing the lost latch. 1 when up again.
   A single unanswered target latches that flag, so without this every later request on the link
   returns -1 untried and reads as a silent module. */
int  diag_link_reopen(struct diag_link *);
void diag_link_drop(struct diag_link *);       /* HSFZ: release fd+lock, retry later; MOST: no-op */
int  diag_link_on_most(const struct diag_link *);
/* DIAG_AUTO only: bring up the other transport and make it the active one, for a request the
   active transport ANSWERED but refused in a way the other path may not (EngineCodes clear,
   NRC 0x22 over the MOST tunnel). 1 when switched; the next request then proves whether it
   answers, and an unanswered one fails back as usual. 0 when not possible. */
int  diag_link_switch_transport(struct diag_link *);
/* While pinned, no request fails over by itself: a caller holding a diagnostic session open keeps
   every request of that session (reads included) on the route it was opened on. */
void diag_link_pin(struct diag_link *, int pinned);
int  diag_link_lost(const struct diag_link *); /* MOST link gone: a loop worker should exit 1 */
/* Session mode on HSFZ: 1 when the lease should go to a waiting worker; the link has then released it
   and backs off. 0 on MOST. */
int  diag_link_should_yield(struct diag_link *, uint64_t now);
/* Arms the 60 s loop alarm while the tunnel is open, and on DIAG_AUTO loop links probes the standby
   transport when due (one TesterPresent to the DME; up to the probe's timeout). */
void diag_link_tick(struct diag_link *);
void diag_link_close(struct diag_link *);      /* bounded shutdown */
/* Plain HSFZ, for workers that never use MOST: a connected fd or -1, and one request on it with
   diag_link_request's return values, without -3. Both stop early once diag_running is cleared. */
int  diag_hsfz_connect(const char *host, unsigned port);
extern int diag_hsfz_verbose;
int  diag_hsfz_exchange(int fd, unsigned ecu, const unsigned char *uds, unsigned n,
                        const unsigned char *prefix, unsigned pn, unsigned char *reply, unsigned cap,
                        unsigned timeout_ms, unsigned *negative);
/* DoIP (ISO 13400) equivalents, for DIAG_DOIP links and the read-only capture probe. connect opens
   TCP to host:port (default 13400) and performs routing activation with the tester source address and
   activation type; it returns a connected fd (activation accepted) or -1. exchange sends one UDS
   request to the 2-byte target logical address and returns diag_hsfz_exchange's values (a DoIP-level
   NACK reads as -1, no reply). diag_doip_verbose dumps frames like diag_hsfz_verbose. */
int  diag_doip_connect(const char *host, unsigned port, unsigned tester, int act);
int  diag_doip_exchange(int fd, unsigned ecu_la, unsigned tester, const unsigned char *uds, unsigned n,
                        const unsigned char *prefix, unsigned pn, unsigned char *reply, unsigned cap,
                        unsigned timeout_ms, unsigned *negative);
extern int diag_doip_verbose;
/* One-shot: hold the lease for the run, retrying up to 2000 ms. 0 when not held, errno from the last try. */
int  diag_link_reserve_oneshot(struct diag_link *);

#endif
