#define _POSIX_C_SOURCE 200809L
#include "diag_link.h"
#include "diagnostic_lease.h"
#include "gauge_core.h"
#include "gauge_coexistence.h"
#include "most/dsi_client.h"
#include "most/most_link.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

volatile sig_atomic_t diag_running = 1;

static int ready(int fd, short events, uint64_t deadline) {
    struct pollfd p;
    int rc;
    p.fd = fd; p.events = events; p.revents = 0;
    while (diag_running) {
        uint64_t now = bd_mono_ms();
        if (now >= deadline) return 0;
        rc = poll(&p, 1, (int)(deadline - now));
        if (rc < 0 && errno == EINTR) continue;
        return rc > 0 && (p.revents & events);
    }
    return 0;
}
static int transfer(int fd, unsigned char *buf, size_t n, int sending, uint64_t deadline) {
    while (n && diag_running) {
        ssize_t k;
        if (!ready(fd, sending ? POLLOUT : POLLIN, deadline)) return 0;
        k = sending ? send(fd, buf, n, 0) : recv(fd, buf, n, 0);
        if (k < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (k <= 0) return 0;
        buf += k; n -= (size_t)k;
    }
    return n == 0;
}
static int connect_ipv4(const char *host, unsigned port) {
    struct sockaddr_in a;
    int fd, error = 0, no_delay = 1;
    socklen_t len = sizeof error;
    memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1) return -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &no_delay, sizeof no_delay);
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0) { close(fd); return -1; }
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0 && errno != EINPROGRESS) {
        close(fd); return -1;
    }
    if (!ready(fd, POLLOUT, bd_mono_ms() + 1000) ||
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) || error) {
        close(fd); return -1;
    }
    return fd;
}

/* HSFZ UDP identification on the wired link-local subnet. Require a single
 * diagnostic gateway (DIAGADR10); head-unit replies have different tags. */
static int discover_gateway(char host[16]) {
    const unsigned char query[] = {0,0,0,0,0,0x11};
    const char tag[] = "DIAGADR10";
    int fd=socket(AF_INET, SOCK_DGRAM, 0);
    int enable=1, matches=0;
    struct sockaddr_in dest;
    struct in_addr found;
    if (fd<0) return 0;
    memset(&dest,0,sizeof dest);
    dest.sin_family=AF_INET;
    dest.sin_addr.s_addr=htonl(0xa9feffffu);
    dest.sin_port=htons(6811);
    if (setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&enable,sizeof enable)==0 &&
        fcntl(fd,F_SETFL,O_NONBLOCK)==0 &&
        sendto(fd,query,sizeof query,0,(struct sockaddr*)&dest,sizeof dest)==(ssize_t)sizeof query) {
        uint64_t until=bd_mono_ms()+600;
        while (ready(fd,POLLIN,until)) {
            unsigned char reply[1024];
            struct sockaddr_in sender;
            socklen_t size=sizeof sender;
            ssize_t count=recvfrom(fd,reply,sizeof reply,0,(struct sockaddr*)&sender,&size);
            if (count<6 || size<sizeof sender || sender.sin_family!=AF_INET) continue;
            uint32_t ip=ntohl(sender.sin_addr.s_addr);
            if ((ip & 0xffff0000u)!=0xa9fe0000u || (ip & 0x0000ff00u)==0 ||
                (ip & 0x0000ff00u)==0x0000ff00u || reply[4]!=0 || reply[5]!=0x11) continue;
            for (ssize_t i=6;i+(ssize_t)sizeof tag<=count;++i) {
                if (memcmp(reply+i,tag,sizeof tag-1) || (reply[i+sizeof tag-1]>='0' &&
                    reply[i+sizeof tag-1]<='9')) continue;
                if (matches && found.s_addr!=sender.sin_addr.s_addr) {
                    close(fd);
                    return 0;
                }
                found=sender.sin_addr;
                matches=1;
                break;
            }
        }
    }
    close(fd);
    return matches && inet_ntop(AF_INET,&found,host,16)!=0;
}

int diag_hsfz_connect(const char *host, unsigned port) {
    if (strcmp(host,"auto")) return connect_ipv4(host,port);
    char candidate[16];
    /* Preserve the established address when it answers, and try discovery only
     * on the default vehicle port when the established endpoint is unreachable. */
    int fd=connect_ipv4("169.254.21.3",port);
    if (fd>=0 || port!=6801 || !discover_gateway(candidate)) return fd;
    return connect_ipv4(candidate,port);
}

/* Set by --probe: print every HSFZ frame received, so a gateway refusal (control words
 * 0x0040-0x00FF) or an acknowledgement echo (0x0002) is no longer indistinguishable from
 * silence. Off in the running collector, where acks would flood the log. */
int diag_hsfz_verbose;

static void hsfz_dump(const char *dir, unsigned ctrl, const unsigned char *b, uint32_t len) {
    uint32_t k;
    fprintf(stderr, "HSFZ %s ctrl=%04X len=%u body=", dir, ctrl, (unsigned)len);
    for (k = 0; k < len && k < 24; ++k) fprintf(stderr, "%02x", b[k]);
    fprintf(stderr, "%s\n", len > 24 ? "..." : "");
}

/* Callers supply the UDS service, target, and response prefix. */
int diag_hsfz_exchange(int fd, unsigned ecu, const unsigned char *uds, unsigned uds_size,
                       const unsigned char *prefix, unsigned prefix_size,
                       unsigned char *reply, unsigned reply_size, unsigned timeout_ms,
                       unsigned *negative) {
    unsigned char request[48] = {0,0,0,0,0,1,0xf4,0};
    unsigned char header[6], body[4096];
    uint64_t deadline = bd_mono_ms() + timeout_ms;
    if (uds_size > sizeof request - 8) return -1;
    request[3] = (unsigned char)(uds_size+2);
    request[7] = (unsigned char)ecu;
    memcpy(request+8,uds,uds_size);
    *negative=0;
    if (diag_hsfz_verbose) hsfz_dump("tx", 1, request+6, uds_size+2);
    if (!transfer(fd,request,8+uds_size,1,deadline)) {
        if (diag_hsfz_verbose) fprintf(stderr, "HSFZ tx failed\n");
        return -1;
    }
    while (diag_running) {
        uint32_t len;
        unsigned ctrl;
        if (!transfer(fd,header,6,0,deadline)) {
            if (diag_hsfz_verbose) fprintf(stderr, "HSFZ rx nothing before the deadline\n");
            return -1;
        }
        len=((uint32_t)header[0]<<24)|((uint32_t)header[1]<<16)|((uint32_t)header[2]<<8)|header[3];
        ctrl=((unsigned)header[4]<<8)|header[5];
        if (len>sizeof body || !transfer(fd,body,len,0,deadline)) return -1;
        if (diag_hsfz_verbose) hsfz_dump("rx", ctrl, body, len);
        if (ctrl==0x12) {
            unsigned char alive[8]={0,0,0,2,0,0x13,0,0xf4};
            if (!transfer(fd,alive,8,1,deadline)) return -1;
            continue;
        }
        if (ctrl!=1 || len<3 || body[0]!=ecu || body[1]!=0xf4) continue;
        if (len==5 && body[2]==0x7f && body[3]==uds[0]) {
            if (body[4]==0x78) continue;
            *negative=body[4];
            return -2;
        }
        if (len-2<prefix_size || memcmp(body+2,prefix,prefix_size)) continue;
        if (len-2>reply_size) return -1;
        memcpy(reply,body+2,len-2);
        return (int)(len-2);
    }
    return -1;
}

/* ---- DoIP (ISO 13400). --------------------------------------------------------------------------
 * DoIP is the Supra's internal gateway's second diagnostic transport (external/OBD is HSFZ; the
 * internal gateway on the 169.254 link also runs a DoIP server, which Supra Live uses and benchmarks
 * -- see A90-NBTEVO.md). Frame: 8-byte header [ver=02][inv=FD][type:2][len:4 BE] + payload. A session
 * needs routing activation first, then UDS travels in Diagnostic Message (0x8001) frames addressed by
 * 2-byte logical address. The exact A90 logical addresses are not yet captured; see diag_doip_connect's
 * defaults and the capture probe. */
int diag_doip_verbose;
enum { DOIP_TESTER_DEFAULT = 0x0EFF };   /* external test-equipment source LA range 0x0E00-0x0EFF */

static void doip_dump(const char *dir, unsigned type, const unsigned char *b, uint32_t len) {
    uint32_t k;
    fprintf(stderr, "DoIP %s type=%04X len=%u payload=", dir, type, (unsigned)len);
    for (k = 0; k < len && k < 24; ++k) fprintf(stderr, "%02x", b[k]);
    fprintf(stderr, "%s\n", len > 24 ? "..." : "");
}

static unsigned doip_frame(unsigned char *out, unsigned type, const unsigned char *payload, unsigned n) {
    out[0]=0x02; out[1]=0xFD; out[2]=(unsigned char)(type>>8); out[3]=(unsigned char)type;
    out[4]=(unsigned char)(n>>24); out[5]=(unsigned char)(n>>16); out[6]=(unsigned char)(n>>8); out[7]=(unsigned char)n;
    if (n) memcpy(out+8, payload, n);
    return 8+n;
}

static int doip_read(int fd, unsigned *type, unsigned char *body, uint32_t cap, uint32_t *len, uint64_t deadline) {
    unsigned char h[8];
    uint32_t n;
    if (!transfer(fd, h, 8, 0, deadline)) return 0;
    *type = ((unsigned)h[2]<<8) | h[3];
    n = ((uint32_t)h[4]<<24)|((uint32_t)h[5]<<16)|((uint32_t)h[6]<<8)|h[7];
    if (n > cap) return 0;
    if (n && !transfer(fd, body, n, 0, deadline)) return 0;
    *len = n;
    if (diag_doip_verbose) doip_dump("rx", *type, body, n);
    return 1;
}

int diag_doip_connect(const char *host, unsigned port, unsigned tester, int act) {
    unsigned char frame[16], body[64], payload[7];
    uint64_t deadline;
    unsigned type; uint32_t len;
    int fd;
    if (!tester) tester = DOIP_TESTER_DEFAULT;
    fd = connect_ipv4(host, port ? port : 13400);
    if (fd < 0) return -1;
    deadline = bd_mono_ms() + 2000;
    payload[0]=(unsigned char)(tester>>8); payload[1]=(unsigned char)tester;
    payload[2]=(unsigned char)act;
    payload[3]=payload[4]=payload[5]=payload[6]=0;    /* ISO reserved */
    if (diag_doip_verbose) doip_dump("tx", 0x0005, payload, 7);
    if (!transfer(fd, frame, doip_frame(frame, 0x0005, payload, 7), 1, deadline)) { close(fd); return -1; }
    while (diag_running) {
        if (!doip_read(fd, &type, body, sizeof body, &len, deadline)) break;
        if (type == 0x0007) {            /* alive check request: answer with our source LA */
            unsigned char a[2] = { (unsigned char)(tester>>8), (unsigned char)tester };
            if (!transfer(fd, frame, doip_frame(frame, 0x0008, a, 2), 1, deadline)) break;
            continue;
        }
        if (type == 0x0006)              /* routing activation response: [tester(2)][entity(2)][code] */
            { if (len >= 5 && body[4] == 0x10) return fd; break; }   /* 0x10 = success */
        if (type == 0x0000) break;        /* generic header NACK */
    }
    close(fd); return -1;
}

int diag_doip_exchange(int fd, unsigned ecu_la, unsigned tester, const unsigned char *uds, unsigned uds_size,
                       const unsigned char *prefix, unsigned prefix_size,
                       unsigned char *reply, unsigned reply_size, unsigned timeout_ms, unsigned *negative) {
    unsigned char frame[8+4+48], payload[4+48], body[4096];
    uint64_t deadline = bd_mono_ms() + timeout_ms;
    unsigned type; uint32_t len;
    if (!tester) tester = DOIP_TESTER_DEFAULT;
    if (uds_size > sizeof payload - 4) return -1;
    *negative = 0;
    payload[0]=(unsigned char)(tester>>8); payload[1]=(unsigned char)tester;
    payload[2]=(unsigned char)(ecu_la>>8); payload[3]=(unsigned char)ecu_la;
    memcpy(payload+4, uds, uds_size);
    if (diag_doip_verbose) doip_dump("tx", 0x8001, payload, 4+uds_size);
    if (!transfer(fd, frame, doip_frame(frame, 0x8001, payload, 4+uds_size), 1, deadline)) return -1;
    while (diag_running) {
        if (!doip_read(fd, &type, body, sizeof body, &len, deadline)) return -1;
        if (type == 0x0007) {
            unsigned char a[2] = { (unsigned char)(tester>>8), (unsigned char)tester };
            if (!transfer(fd, frame, doip_frame(frame, 0x0008, a, 2), 1, deadline)) return -1;
            continue;
        }
        if (type == 0x8002) continue;     /* diagnostic message positive ack */
        if (type == 0x8003) return -1;     /* diagnostic message NACK: no UDS reply */
        if (type != 0x8001 || len < 4) continue;
        if ((((unsigned)body[0]<<8)|body[1]) != ecu_la) continue;   /* source LA must be the ECU */
        {
            const unsigned char *u = body + 4;        /* [src(2)][tgt(2)][uds...] */
            unsigned un = len - 4;
            if (un >= 3 && u[0]==0x7f && u[1]==uds[0]) {
                if (u[2]==0x78) continue;
                *negative = u[2];
                return -2;
            }
            if (un < prefix_size || memcmp(u, prefix, prefix_size)) continue;
            if (un > reply_size) return -1;
            memcpy(reply, u, un);
            return (int)un;
        }
    }
    return -1;
}

/* A DSI send has no timeout, so once MOST is in use SIGALRM's default action bounds every loop and the
 * shutdown. */
enum { LOOP_FAILS_TO_MOST = 5, HSFZ_MUTE_LIMIT = 5, MOST_OPEN_MS = 2000, MOST_RETRY_MS = 30000, MOST_GAUGE_RETRY_MS = 250, MOST_WAIT_MIN_MS = 2000,
       LOOP_WATCHDOG_S = 60, STOP_WATCHDOG_S = 15, LOOP_LEASE_WAIT_MS = 300, ONESHOT_LEASE_WAIT_MS = 3000,
       LEASE_POLL_MS = 20, MOST_YIELD_MS = 100,
       /* An OBD dongle on the K-CAN makes the gateway answer 7F 31 21 to most requests. A
          refusal arrives in milliseconds, so a few short retries cost far less than the
          read they save; 4 x 120 ms stays inside the 2 s floor on the MOST wait. */
       MOST_BUSY_RETRIES = 4, MOST_BUSY_PAUSE_MS = 120,
       /* Once contention is sustained, retrying only adds traffic the gateway is already
          arbitrating, so back off entirely for a while. */
       MOST_BUSY_STREAK = 3, MOST_BUSY_QUIET_MS = 5000 };
static volatile sig_atomic_t most_armed;

static void stop(int sig) {
    (void)sig;
    if (diag_running && most_armed) alarm(STOP_WATCHDOG_S); /* first signal only */
    diag_running = 0;
}

void diag_link_signals(void) {
    struct sigaction sa;
    sigset_t alarm_set;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = stop;
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0);
    signal(SIGPIPE, SIG_IGN); signal(SIGALRM, SIG_DFL);
    sigemptyset(&alarm_set); sigaddset(&alarm_set, SIGALRM);
    sigprocmask(SIG_UNBLOCK, &alarm_set, 0);
}

enum { DIAG_PROBE_MS = 30000, DIAG_PROBE_BACKOFF_MS = 120000, DIAG_PROBE_BACKOFF_AFTER = 3,
       DIAG_PROBE_TIMEOUT_MS = 600 };

/* The fd transport is HSFZ or DoIP; either way MOST is not a fallback for it. DIAG_AUTO (HSFZ+MOST)
   and DIAG_MOST still allow MOST. */
static int fd_only(const struct diag_link *l) {
    return l->cfg.transport == DIAG_HSFZ || l->cfg.transport == DIAG_DOIP;
}
/* Open the fd transport: DoIP (TCP + routing activation) or HSFZ. */
static int fd_connect(struct diag_link *l) {
    return l->use_doip
        ? diag_doip_connect(l->cfg.host, l->cfg.port, l->cfg.doip_tester, l->cfg.doip_act)
        : diag_hsfz_connect(l->cfg.host, l->cfg.port);
}

void diag_link_init(struct diag_link *l, const struct diag_link_cfg *cfg) {
    memset(l, 0, sizeof *l);
    l->cfg = *cfg;
    l->use_doip = (cfg->transport == DIAG_DOIP);
    if (l->use_doip && !l->cfg.port) l->cfg.port = 13400;
    if (l->cfg.transport == DIAG_MOST) l->cfg.host = 0;
    l->fd = l->lock = l->gauge_most_lock = -1;
    l->most_usable = 1;
    l->probe_at = bd_mono_ms() + DIAG_PROBE_MS;   /* first standby probe one interval in */
}

static void pause_until(uint64_t until) {
    uint64_t now;
    while (diag_running && (now = bd_mono_ms()) < until) poll(0, 0, (int)(until - now));
}

/* The lease, retrying while another worker holds it. errno is the last try's. */
static int take_lease(unsigned wait_ms) {
    uint64_t until = bd_mono_ms() + wait_ms;
    for (;;) {
        int lock = reserve_gateway();
        uint64_t now;
        if (lock >= 0 || errno != EADDRINUSE || !diag_running) return lock;
        now = bd_mono_ms();
        if (now >= until) return lock;
        poll(0, 0, until - now < LEASE_POLL_MS ? (int)(until - now) : LEASE_POLL_MS);
    }
}

int diag_link_reserve_oneshot(struct diag_link *l) {
    if (l->lock < 0) l->lock = take_lease(ONESHOT_LEASE_WAIT_MS);
    return l->lock >= 0;
}

/* 1 when the tunnel is up, -1 while a gauge owns arbitration. A failed open is closed here; when that close cannot stop the DSI thread, or the
 * library is missing, MOST stays off for this process. */
static int open_most(struct diag_link *l) {
    enum most_open_rc rc;
    unsigned gauge_port = 0;
    if (l->cfg.kind == DIAG_LOOP && l->cfg.dsi_name) {
        if (!strcmp(l->cfg.dsi_name, "boostdeck")) gauge_port = BOOST_MOST_PORT;
        else if (!strcmp(l->cfg.dsi_name, "shiftdeck")) gauge_port = SHIFT_MOST_PORT;
        else if (!strcmp(l->cfg.dsi_name, "launchdeck")) gauge_port = LAUNCH_MOST_PORT;
        else if (!strcmp(l->cfg.dsi_name, "warmdeck")) gauge_port = WARM_MOST_PORT;
    }
    if (gauge_port) {
        l->gauge_most_lock = gauge_bind(gauge_port);
        if (l->gauge_most_lock < 0) return -1;
    }
    most_armed = 1;
    alarm(LOOP_WATCHDOG_S);
    if (l->cfg.dsi_name) dsi_client_set_name(l->cfg.dsi_name);
    most_set_running(&diag_running);
    rc = most_open(MOST_OPEN_MS);
    if (rc == MOST_UP) { fputs("transport: MOST\n", stderr); return 1; }
    fprintf(stderr, "MOST open failed: %s\n", rc == MOST_NO_LIBRARY ? "no library" :
            rc == MOST_NO_TARGET ? "no target" : "no server");
    if (rc == MOST_NO_LIBRARY) l->most_usable = 0;
    alarm(STOP_WATCHDOG_S);
    if (most_close() != 0) l->most_usable = 0;
    else if (l->gauge_most_lock >= 0) {
        close(l->gauge_most_lock);
        l->gauge_most_lock = -1;
    }
    if (diag_running) alarm(0);
    return 0;
}

/* Re-establish the tunnel after it has been taken down.
 *
 * Once l->lost is latched every request returns -1 without touching the car, and nothing
 * used to clear it. That is how a 17-module "bus map" and a four-module one came out of the
 * same car twenty minutes apart: the remainder of a sweep reported silence it never measured.
 *
 * CORRECTED 2026-11-28. This comment used to claim two things as measured mechanism that the
 * code does not do, and they should not be repeated:
 *   - "a request to a target that does not answer takes the whole tunnel down: most_request_wait
 *     reports MOST_CLOSED". It does not. A plain non-answer is MOST_TIMEOUT, which becomes -3
 *     and keeps the link. MOST_CLOSED requires closing, disconnected or thread_exited, i.e. a
 *     DSI-level disconnect or an h_target_down -- gateway behaviour, not a consequence of
 *     silence. That may well happen on the car, but nothing in this tree demonstrates it and
 *     the fake only reaches it via fake_dme_drop_link_after().
 *   - "a gauge loop needs only one refused read to go dark for the rest of its life". A refused
 *     read is -3 and keeps the link (pinned by test_most_timeout_is_minus3_and_kept). A lost link
 *     makes the gauge worker exit 1 and the plugin restarts it, so there is no dark-forever
 *     process. The dongle symptom had a different cause entirely.
 *
 * Returns 1 when the tunnel is up again. Note l->most_usable: diag_link_up clears it for a
 * ONESHOT link whose open_most fails, so after that no reopen will try MOST again, which makes
 * SCAN_REOPEN_RUN and SCAN_REOPEN_MAX smaller than they look. Left as is for now -- changing it
 * changes scan behaviour -- but it is why a long sweep stops recovering. */
int diag_link_reopen(struct diag_link *l) {
    int closed;
    if (!l->on_most) { diag_link_drop(l); return diag_link_up(l); }
    alarm(STOP_WATCHDOG_S);
    closed = most_close();
    /* Every path below runs whatever most_close returned. The old code returned early on a
       close failure, before any of it: that left a 15 s STOP_WATCHDOG_S alarm armed with
       SIGALRM at its default action, so a process that survived a failed reopen was killed by
       it; it leaked gauge_most_lock, keeping the arbitration port bound for the rest of the
       process; and it left on_most set with lost set, so every later reopen took this same
       branch and failed the same way instead of falling through to diag_link_up. */
    if (l->gauge_most_lock >= 0) { close(l->gauge_most_lock); l->gauge_most_lock = -1; }
    if (diag_running) alarm(0);
    l->on_most = 0;
    l->most_open = 0;
    if (closed != 0) { l->most_usable = 0; return 0; }   /* most_close sets g_stuck */
    l->lost = 0;
    l->most_retry_at = 0;
    l->busy_streak = 0;
    l->busy_quiet_until = 0;
    if (open_most(l) == 1) { l->on_most = 1; l->most_open = 1; return 1; }
    l->most_open = 0;
    return 0;
}

int diag_link_up(struct diag_link *l) {
    int oneshot = l->cfg.kind == DIAG_ONESHOT, session = l->cfg.session && !oneshot;
    uint64_t now = bd_mono_ms();
    /* A gateway that accepts the socket and never answers has not proven HSFZ. On the A90 it does
       exactly that: every connect succeeds and no request is answered. Once it has swallowed
       HSFZ_MUTE_LIMIT requests, stop reconnecting to it and let the MOST fallback below run.
       This must not depend on the socket still being open -- the gauge loop drops the link after
       every silent request, so by the time this runs the socket is usually already closed, and
       the reconnect that follows would reset hsfz_fails and hide the failure. */
    int hsfz_mute = !l->hsfz_seen && l->hsfz_mute >= (unsigned)HSFZ_MUTE_LIMIT &&
                    !fd_only(l) && l->most_usable;
    if (l->on_most) return !l->lost;
    if (hsfz_mute && l->hsfz_mute == (unsigned)HSFZ_MUTE_LIMIT) {
        fprintf(stderr, "transport: HSFZ accepted the connection but answered none of %u requests;"
                        " trying MOST\n", (unsigned)HSFZ_MUTE_LIMIT);
        ++l->hsfz_mute;                    /* report once */
    }
    if (hsfz_mute && l->fd >= 0) release_gateway(&l->fd, &l->lock);
    if (l->fd >= 0) return 1;
    if (l->cfg.host && !hsfz_mute && now >= l->retry_at) {
        if (session) l->lock = reserve_gateway();
        if (!session || l->lock >= 0) {
            l->fd = fd_connect(l);
            l->hsfz_fails = l->fd < 0 ? l->hsfz_fails+1 : 0;
            if (l->fd >= 0 && !l->hsfz_seen && !l->hsfz_mute)
                fprintf(stderr, "transport: %s connected to %s, not yet answered\n",
                        l->use_doip ? "DoIP" : "HSFZ", l->cfg.host);
            if (l->fd < 0 && session) {
                release_gateway(&l->fd, &l->lock);
                l->retry_at = bd_mono_ms()+DIAGNOSTIC_RETRY_MS;
            } else if (session) l->lease_until = bd_mono_ms()+DIAGNOSTIC_LEASE_MS;
        }
    }
    if (l->fd >= 0) return 1;
    /* A gateway that has answered is preferred, but only while it still accepts connections:
       once it has refused LOOP_FAILS_TO_MOST connects in a row (one for a one-shot) MOST may take
       over even after HSFZ was proven (Codex T-006 review, 2026-12-05). The standby probe brings
       HSFZ back when it answers again. */
    /* A pinned link (a diagnostic session open on HSFZ) never reconnects onto MOST: the session's
       verification read and restore must not land on another route (Codex, 2026-12-06). */
    if (l->most_usable && !fd_only(l) && diag_running && !l->pinned &&
        now >= l->most_retry_at &&
        (!l->cfg.host || hsfz_mute ||
         l->hsfz_fails >= (oneshot ? 1u : (unsigned)LOOP_FAILS_TO_MOST))) {
        int opened = open_most(l);
        if (opened == 1) { l->on_most = 1; l->most_open = 1; return 1; }
        if (opened < 0) {
            l->most_retry_at = bd_mono_ms()+MOST_GAUGE_RETRY_MS;
            return 0;
        }
        if (oneshot) l->most_usable = 0;
        l->most_retry_at = bd_mono_ms()+MOST_RETRY_MS;
        l->hsfz_fails = 0;
        l->hsfz_mute = 0;    /* MOST would not open: give HSFZ another chance meanwhile */
    }
    return 0;
}

/* ---- Functional requests (HSFZ). -------------------------------------------------------------- */

static int bring_up(struct diag_link *l, int most);

int diag_link_functional(struct diag_link *l, unsigned target, const unsigned char *uds, unsigned n,
                         unsigned idle_ms, unsigned limit_ms,
                         void (*each)(void *ctx, unsigned module, const unsigned char *reply, unsigned len),
                         void *ctx) {
    unsigned char request[48] = {0,0,0,0,0,1,0xf4,0};
    unsigned char header[6], body[4096];
    const uint64_t limit = bd_mono_ms() + limit_ms;
    uint64_t idle;
    int count = 0;
    if (n > sizeof request - 8 || !n) return -1;
    if (l->fd < 0 && !bring_up(l, 0)) return -1;
    request[3] = (unsigned char)(n+2);
    request[7] = (unsigned char)target;
    memcpy(request+8, uds, n);
    if (diag_hsfz_verbose) hsfz_dump("tx", 1, request+6, n+2);
    if (!transfer(l->fd, request, 8+n, 1, limit)) return -1;
    idle = bd_mono_ms() + idle_ms;
    while (diag_running) {
        uint32_t len;
        unsigned ctrl;
        const uint64_t deadline = idle < limit ? idle : limit;
        if (!transfer(l->fd, header, 6, 0, deadline)) break;      /* quiet for idle_ms: done */
        len = ((uint32_t)header[0]<<24)|((uint32_t)header[1]<<16)|((uint32_t)header[2]<<8)|header[3];
        ctrl = ((unsigned)header[4]<<8)|header[5];
        if (len > sizeof body || !transfer(l->fd, body, len, 0, limit)) break;
        if (diag_hsfz_verbose) hsfz_dump("rx", ctrl, body, len);
        if (ctrl == 0x12) {
            unsigned char alive[8] = {0,0,0,2,0,0x13,0,0xf4};
            if (!transfer(l->fd, alive, 8, 1, limit)) break;
            continue;
        }
        if (ctrl != 1 || len < 3 || body[1] != 0xf4) continue;
        l->hsfz_seen = 1; l->hsfz_mute = 0;
        idle = bd_mono_ms() + idle_ms;
        if (len == 5 && body[2] == 0x7f && body[3] == uds[0] && body[4] == 0x78) continue;
        each(ctx, body[0], body+2, len-2);
        ++count;
    }
    return count;
}

/* ---- Transport failover (DIAG_AUTO). -------------------------------------------------------- */

static int hsfz_request_link(struct diag_link *l, unsigned ecu, const unsigned char *uds, unsigned n,
                             const unsigned char *prefix, unsigned pn, unsigned char *reply,
                             unsigned cap, unsigned timeout_ms, unsigned *negative) {
    int rc;
    if (l->fd < 0) return -1;
    /* A reply, positive or negative, is what proves HSFZ usable -- not the connect. */
    rc = l->use_doip
       ? diag_doip_exchange(l->fd, l->cfg.doip_ecu_base + ecu, l->cfg.doip_tester, uds, n, prefix, pn, reply, cap, timeout_ms, negative)
       : diag_hsfz_exchange(l->fd, ecu, uds, n, prefix, pn, reply, cap, timeout_ms, negative);
    if (rc >= 0 || rc == -2) { l->hsfz_seen = 1; l->hsfz_mute = 0; }
    else if (rc == -1) ++l->hsfz_mute;
    return rc;
}

static int most_request_link(struct diag_link *l, unsigned ecu, const unsigned char *uds, unsigned n,
                             const unsigned char *prefix, unsigned pn, unsigned char *reply, unsigned cap,
                             unsigned timeout_ms, unsigned *negative);

static int request_on(struct diag_link *l, int most, unsigned ecu, const unsigned char *uds,
                      unsigned n, const unsigned char *prefix, unsigned pn, unsigned char *reply,
                      unsigned cap, unsigned timeout_ms, unsigned *negative) {
    return most ? most_request_link(l, ecu, uds, n, prefix, pn, reply, cap, timeout_ms, negative)
                : hsfz_request_link(l, ecu, uds, n, prefix, pn, reply, cap, timeout_ms, negative);
}

/* Only requests that are safe to send twice fail over by themselves: reads and TesterPresent.
   A clear (14), write (2E), actuator (2F), routine (31) or session change (10) that drew no reply
   may still have run, and a session must stay on the route it was opened on (Codex T-006 review,
   2026-12-05). Those report the timeout to their caller, which decides. */
static int failover_safe(const unsigned char *uds, unsigned n) {
    /* OBD 04 (clear emission DTCs) and 08 (control on-board system) act on the car. */
    return n > 0 && (uds[0] == 0x19 || uds[0] == 0x22 || uds[0] == 0x3e ||
                     (uds[0] >= 0x01 && uds[0] <= 0x0a && uds[0] != 0x04 && uds[0] != 0x08));
}

/* No answer at all: a lost or silent link, a timeout, or the gateway reporting the target silent
   (0x25). Busy refusals and replies that did not match say the transport is working. */
static int unanswered(const struct diag_link *l, int most, int rc) {
    return rc == -1 || (most && rc == -3 && !l->last_busy);
}

static void close_tunnel(struct diag_link *l) {
    int closed;
    if (!l->most_open) return;
    alarm(STOP_WATCHDOG_S);
    closed = most_close();
    if (l->gauge_most_lock >= 0) { close(l->gauge_most_lock); l->gauge_most_lock = -1; }
    if (diag_running) alarm(0);
    l->most_open = 0;
    l->lost = 0;
    if (closed != 0) l->most_usable = 0;
}

static void close_hsfz(struct diag_link *l) {
    if (l->cfg.kind == DIAG_ONESHOT) {     /* a one-shot keeps its lease for the run */
        if (l->fd >= 0) close(l->fd);
        l->fd = -1;
    } else release_gateway(&l->fd, &l->lock);
}

/* Opens the standby without making it active. 1 when it can take a request. */
static int bring_up(struct diag_link *l, int most) {
    if (!diag_running) return 0;
    if (most) {
        int opened;
        if (l->most_open && l->lost) close_tunnel(l);
        if (l->most_open) return 1;
        if (!l->most_usable) return 0;
        opened = open_most(l);
        if (opened == 1) { l->most_open = 1; return 1; }
        return 0;
    }
    if (l->fd >= 0) return 1;
    if (!l->cfg.host) return 0;
    if (l->cfg.session && l->cfg.kind == DIAG_LOOP && l->lock < 0 && (l->lock = reserve_gateway()) < 0)
        return 0;
    l->fd = fd_connect(l);
    if (l->fd < 0) { close_hsfz(l); return 0; }
    if (l->cfg.session && l->cfg.kind == DIAG_LOOP) l->lease_until = bd_mono_ms() + DIAGNOSTIC_LEASE_MS;
    return 1;
}

static void standby_result(struct diag_link *l, int most, int answered) {
    const int was = l->standby_ok;
    l->standby_ok = answered;
    l->probe_fails = answered ? 0 : l->probe_fails + 1;
    l->probe_at = bd_mono_ms() + (answered || l->probe_fails < (unsigned)DIAG_PROBE_BACKOFF_AFTER ?
                                  DIAG_PROBE_MS : DIAG_PROBE_BACKOFF_MS);
    if (!answered && !most) close_hsfz(l);   /* do not hold a silent gateway's lease */
    if (was != answered)
        fprintf(stderr, "transport: standby %s %s\n", most ? "MOST" : "HSFZ",
                answered ? "answering" : "silent");
}

static void switch_to(struct diag_link *l, int most) {
    fprintf(stderr, "transport: switched to %s (%s left a request unanswered)\n",
            most ? "MOST" : "HSFZ", most ? "HSFZ" : "MOST");
    if (most) close_hsfz(l);
    else if (l->lost) close_tunnel(l);
    l->on_most = most;
    ++l->switches;
    l->standby_ok = 0;                       /* the transport just left is unproven until probed */
    l->probe_fails = 0;
    l->probe_at = bd_mono_ms() + DIAG_PROBE_MS;
}

/* One TesterPresent to the DME on that (already open) transport. Any reply, even a refusal, is the
   transport answering; a busy MOST refusal is too. The caller's busy/park bookkeeping is kept. */
static int answers(struct diag_link *l, int most) {
    static const unsigned char tester_present[] = {0x3e, 0x00}, positive[] = {0x7e};
    unsigned char reply[8];
    unsigned refused = 0;
    const int busy = l->last_busy;
    const char kind = l->last_kind;
    const int rc = request_on(l, most, 0x12, tester_present, sizeof tester_present, positive,
                              sizeof positive, reply, sizeof reply, DIAG_PROBE_TIMEOUT_MS, &refused);
    /* A busy refusal from the gateway ('B') is the far end answering; a lease we could not take
       locally ('L') or a reply meant for another request ('M') proves nothing about the route. */
    const int answered = rc >= 0 || rc == -2 || (most && rc == -3 && l->last_kind == 'B');
    l->last_busy = busy;
    l->last_kind = kind;
    return answered;
}

static void probe_standby(struct diag_link *l) {
    const int most = !l->on_most;
    standby_result(l, most, bring_up(l, most) && answers(l, most));
}

/* Any ECU may be addressed through the tunnel; 0x12 is simply the one the gauges use. Loop workers hold
 * the lease for each request and step aside when a waiter showed up; a one-shot worker already holds it
 * for the run. A target that does not answer costs the tunnel: see diag_link_reopen. */
static int most_request_link(struct diag_link *l, unsigned ecu, const unsigned char *uds, unsigned n,
                             const unsigned char *prefix, unsigned pn, unsigned char *reply, unsigned cap,
                             unsigned timeout_ms, unsigned *negative) {
    size_t len = 0;
    enum most_rc rc;
    int lock = -1;
    if (l->lost) return -1;
    /* The tunnel frame carries the target ECU as a parameter (most_tunnel_build, out[6]), so
       it was never restricted to the DME by the protocol -- only by this guard, which was
       written because 0x12 was the only target that had been seen through it. That is an
       observation, and it prevented the test that would have checked it. Any ECU may be
       addressed; whether one answers is for the car to say. */
    if (!diag_running || n == 0 || n > 16) return -3;
    if (l->cfg.kind == DIAG_LOOP) {
        pause_until(l->most_yield_until);   /* a yield does not count against the 300 ms */
        if ((lock = take_lease(LOOP_LEASE_WAIT_MS)) < 0) { l->last_busy = 1; l->last_kind = 'L'; return -3; }
    }
    {
        const int retries = bd_mono_ms() >= l->busy_quiet_until ? (int)MOST_BUSY_RETRIES : 0;
        int tries = 0;
        for (;;) {
            rc = most_request_wait(ecu, uds, n, reply, cap, &len,
                                   timeout_ms > MOST_WAIT_MIN_MS ? timeout_ms : MOST_WAIT_MIN_MS);
            if (rc != MOST_BUSY || tries++ >= retries || !diag_running) break;
            pause_until(bd_mono_ms() + MOST_BUSY_PAUSE_MS);
        }
        if (rc == MOST_BUSY) {
            /* Only a request that actually got its retry budget says anything about how busy
               the bus is. A request made DURING the quiet window gets zero retries and fails
               in about 40 ms without really trying, so counting it re-armed the window from
               the very requests the window had suppressed -- three of them inside 120 ms,
               renewing a 5 s window indefinitely. Under sustained contention the link could
               then never leave the quiet state.
               UNVERIFIED, and worth saying so: the car data that prompted this does not
               actually demonstrate re-arming. Of 50 reads of one DID with the steering-wheel
               hub fitted (it polls the DME continuously and cannot be unplugged), 3 answered,
               all 3 inside the first 16 while retries were live -- 19% -- and reads 17 to 50
               failed flat at ~40 ms, 0%. But those 34 reads spanned only ~1.3 s, which fits
               inside a single 5 s window, so one un-extended window explains the tail just as
               well. The guard below is defensible on its own terms -- a request that never
               retried has learned nothing about the bus -- but it is not a fix for a measured
               fault. The fault that IS measured is that the channel is usable at roughly one
               in five and the quiet window zeroes it for 5 s at a time; whether it then
               recovers needs a run long enough to span several windows. The fake cannot
               settle it either: its refusals are keyed to request count, not elapsed time. */
            if (retries > 0 && ++l->busy_streak >= (unsigned)MOST_BUSY_STREAK) {
                l->busy_quiet_until = bd_mono_ms() + MOST_BUSY_QUIET_MS;
                l->busy_streak = 0;
            }
            /* MOST_BUSY covers two route NRCs. 0x21 is the gateway saying it is busy -- its state,
               not the target's -- so it does not count toward parking. 0x25 is the gateway saying
               the TARGET did not respond, which is exactly what parking is for; lumping it with
               busy (e650663) meant a module the gateway reports silent was never parked.
               Found in review (Codex T-004, 2026-11-29). */
            if (most_last_route_nrc() == 0x25) { l->last_busy = 0; l->last_kind = 'G'; }
            else { l->last_busy = 1; l->last_kind = 'B'; }
            rc = MOST_NOROUTE;
        } else if (rc == MOST_REPLY) {
            l->busy_streak = 0;
        }
    }
    if (lock >= 0) {
        char waiting;
        /* Another worker asked for the lease during this request: let it in before the next one. */
        if (recv(lock, &waiting, sizeof waiting, 0) > 0) l->most_yield_until = bd_mono_ms() + MOST_YIELD_MS;
        close(lock);
    }
    if (rc == MOST_CLOSED) { l->lost = 1; return -1; }
    if (rc != MOST_REPLY) {
        if (!l->last_kind) l->last_kind = rc == MOST_TIMEOUT ? 'T' : 'N';
        return -3;
    }
    if (len >= 3 && reply[0] == 0x7f) { *negative = reply[2]; return -2; }
    if (len < pn || memcmp(reply, prefix, pn)) {
        /* A reply arrived but not to this request. The wrapper's address byte is not yet a reliable
           attribution: a 2026-11-30 trace shows 0x12 on a DME positive and 0x18 on an EGS negative,
           but no positive EGS wrapper has been captured (KB section 13). A likely source is a
           late reply to an earlier request that had already timed out. It says nothing about the
           module this request was for, so it must not count toward parking it -- treated as busy.
           2026-11-29: the gearbox parked with no busy refusal logged, after e650663 stopped
           counting busy; a stale DME reply landing in its wait is one way that happens. */
        l->last_busy = 1;
        l->last_kind = 'M';
        return -3;
    }
    return (int)len;
}

int diag_link_request(struct diag_link *l, unsigned ecu, const unsigned char *uds, unsigned n,
                      const unsigned char *prefix, unsigned pn, unsigned char *reply, unsigned cap,
                      unsigned timeout_ms, unsigned *negative) {
    int rc, sent = 1;
    *negative = 0;
    l->last_busy = 0;
    l->last_kind = 0;
    /* On a one-shot link, a gateway that has never answered gets a 600 ms TesterPresent before
       a long request (a clear waits 15 s): on the A90 the HSFZ socket opens and nothing ever comes back, and
       sending the real request into it only delays the failover. */
    if (!l->on_most && l->cfg.transport == DIAG_AUTO && l->cfg.check_first &&
        !l->hsfz_seen && l->fd >= 0 && timeout_ms > DIAG_PROBE_TIMEOUT_MS && !answers(l, 0)) {
        rc = -1;
        sent = 0;      /* never transmitted: safe to send on the other route, whatever it is */
    } else rc = request_on(l, l->on_most, ecu, uds, n, prefix, pn, reply, cap, timeout_ms, negative);
    if (l->cfg.transport == DIAG_AUTO && diag_running && !l->pinned && (!sent || failover_safe(uds, n)) &&
        unanswered(l, l->on_most, rc) &&
        (l->cfg.kind == DIAG_ONESHOT || l->standby_ok || bd_mono_ms() >= l->probe_at)) {
        const int to_most = !l->on_most, busy = l->last_busy;
        const char kind = l->last_kind;
        const unsigned refused = *negative;
        unsigned other_negative = 0;
        int other = bring_up(l, to_most) ?
            request_on(l, to_most, ecu, uds, n, prefix, pn, reply, cap, timeout_ms, &other_negative) : -1;
        if (other >= 0 || other == -2) {
            *negative = other_negative;
            switch_to(l, to_most);
            return other;
        }
        standby_result(l, to_most, 0);
        /* The answer stays the active transport's: its busy/park bookkeeping must not take the
           standby's failure for its own. */
        l->last_busy = busy;
        l->last_kind = kind;
        *negative = refused;
    }
    return rc;
}

/* A one-shot worker keeps its lease for the run. */
void diag_link_drop(struct diag_link *l) {
    if (l->on_most) return;
    if (l->cfg.kind == DIAG_ONESHOT) {
        if (l->fd >= 0) close(l->fd);
        l->fd = -1;
        return;
    }
    release_gateway(&l->fd, &l->lock);
    if (l->cfg.session) l->retry_at = bd_mono_ms()+DIAGNOSTIC_RETRY_MS;
}

int diag_link_on_most(const struct diag_link *l) { return l->on_most; }

void diag_link_pin(struct diag_link *l, int pinned) { l->pinned = pinned; }

int diag_link_switch_transport(struct diag_link *l) {
    const int to_most = !l->on_most;
    if (l->cfg.transport != DIAG_AUTO || !bring_up(l, to_most)) return 0;
    if (!answers(l, to_most)) { standby_result(l, to_most, 0); return 0; }
    fprintf(stderr, "transport: trying %s for a request %s refused\n",
            to_most ? "MOST" : "HSFZ", to_most ? "HSFZ" : "MOST");
    if (to_most) close_hsfz(l);
    l->on_most = to_most;
    ++l->switches;
    return 1;
}
int diag_link_lost(const struct diag_link *l) { return l->on_most && l->lost; }

int diag_link_should_yield(struct diag_link *l, uint64_t now) {
    if (l->on_most || l->fd < 0 || !l->cfg.session || l->cfg.kind != DIAG_LOOP ||
        !gateway_should_yield(l->lock, now, l->lease_until)) return 0;
    release_gateway(&l->fd, &l->lock);
    l->retry_at = now+DIAGNOSTIC_YIELD_MS;
    return 1;
}

static void probe_standby(struct diag_link *l);

void diag_link_tick(struct diag_link *l) {
    if (l->on_most || l->most_open) alarm(diag_running ? LOOP_WATCHDOG_S : STOP_WATCHDOG_S);
    if (l->cfg.transport == DIAG_AUTO && l->cfg.kind == DIAG_LOOP && diag_running &&
        bd_mono_ms() >= l->probe_at)
        probe_standby(l);
}

void diag_link_close(struct diag_link *l) {
    release_gateway(&l->fd, &l->lock);
    if (most_armed) {
        alarm(STOP_WATCHDOG_S);
        if (most_close() == 0) {
            if (l->gauge_most_lock >= 0) close(l->gauge_most_lock);
            l->gauge_most_lock = -1;
            if (diag_running) alarm(0);
        }
    }
    l->on_most = 0;
    l->most_open = 0;
}
