/* The shared HSFZ-then-MOST link against an HSFZ listener on loopback and the fake DSI and DME. Host only.
 *
 * Each case runs in its own forked process: the fake binds once per process, and the link's MOST state,
 * alarms and stop flag are process wide. The parent never starts a thread and bounds each case itself. */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include "diag_link.h"
#include "diagnostic_lease.h"
#include "gauge_core.h"
#include "gauge_coexistence.h"
#include "drive_frame.h"
#include "fake_dme.h"
#include "fake_dsi.h"

extern int fake_most_binds;

static int failures;
#define CHECK(e) do { if (!(e)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #e); } } while (0)

static const unsigned char READ_4201[] = {0x22,0x42,0x01}, PFX_4201[] = {0x62,0x42,0x01};
static const unsigned char REPLY_4201[] = {0x62,0x42,0x01,0x63,0xca};

static void sleep_ms(int ms) { poll(0, 0, ms); }

static void test_launch_and_boost_bind_separately(void)
{
    int launch = gauge_bind(LAUNCH_DRIVE_PORT);
    int boost = gauge_bind(BOOST_ACTIVE_PORT);
    CHECK(launch >= 0);
    CHECK(boost >= 0);
    if (launch >= 0) close(launch);
    if (boost >= 0) close(boost);
}

static void start(struct diag_link *l, const char *fake, const char *host, unsigned port, int transport,
                  int kind, int session)
{
    static struct diag_link_cfg c;
    if (fake) setenv("ID6_FAKE_MOST", fake, 1);
    else unsetenv("ID6_FAKE_MOST");
    memset(&c, 0, sizeof c);
    c.host = host; c.port = port; c.transport = transport; c.kind = kind; c.dsi_name = "boostdeck";
    c.session = session;
    diag_link_init(l, &c);
}

static void finish(struct diag_link *l)
{
    diag_link_close(l);
    fake_dme_stop();
}

static int read_4201(struct diag_link *l, unsigned timeout_ms, unsigned char *reply)
{
    unsigned negative;
    return diag_link_request(l, 0x12, READ_4201, 3, PFX_4201, 3, reply, 64, timeout_ms, &negative);
}

static int listener(unsigned *port)
{
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) || getsockname(fd, (struct sockaddr *)&a, &n)) {
        printf("FAIL listener\n");
        exit(1);
    }
    *port = ntohs(a.sin_port);
    return fd;
}

/* A port nothing listens on, so a connect is refused. */
static unsigned refused_port(void)
{
    unsigned port;
    close(listener(&port));
    return port;
}

/* A one-connection HSFZ gateway in its own process. It checks the request to DME 0x12 (none when uds is
 * null), answers, then waits for the close. Its exit status is 0 when the request matched. */
static pid_t hsfz_server(unsigned *port, const unsigned char *uds, unsigned n,
                         const unsigned char *reply, unsigned rn)
{
    int fd = listener(port);
    pid_t pid;
    listen(fd, 1);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        unsigned char rq[64], out[64] = {0,0,0,0,0,1,0x12,0xf4};
        size_t got = 0;
        ssize_t k;
        int ok = 1, c = accept(fd, 0, 0);
        if (uds) {
            while (got < 8 + n && (k = recv(c, rq + got, 8 + n - got, 0)) > 0) got += (size_t)k;
            ok = got == 8 + n && rq[3] == n + 2 && rq[5] == 1 && rq[6] == 0xf4 && rq[7] == 0x12 &&
                 !memcmp(rq + 8, uds, n);
            out[3] = (unsigned char)(rn + 2);
            memcpy(out + 8, reply, rn);
            if (send(c, out, 8 + rn, 0) != (ssize_t)(8 + rn)) ok = 0;
        }
        while (recv(c, rq, sizeof rq, 0) > 0) {}
        _exit(ok ? 0 : 1);
    }
    close(fd);
    return pid;
}

static int exited_ok(pid_t pid)
{
    int status = 0;
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* ---- DoIP (ISO 13400) fake gateway and cases. ---------------------------------------------------
 * One connection in its own process: read the routing activation (type 0x0005), answer 0x0006, then
 * serve diagnostic messages (type 0x8001). Modes shape the answer so each path is exercised. */
enum { DOIP_OK, DOIP_NRC, DOIP_NACK, DOIP_NOREPLY, DOIP_ROUTEFAIL, DOIP_ALIVE };

static unsigned doip_hdr(unsigned char *o, unsigned type, unsigned n)
{ o[0]=0x02;o[1]=0xFD;o[2]=(unsigned char)(type>>8);o[3]=(unsigned char)type;
  o[4]=(unsigned char)(n>>24);o[5]=(unsigned char)(n>>16);o[6]=(unsigned char)(n>>8);o[7]=(unsigned char)n;return 8+n; }

static int doip_recv(int c, unsigned *type, unsigned char *body, unsigned cap, unsigned *len)
{   unsigned char h[8]; size_t got=0; ssize_t k; unsigned n;
    while (got<8 && (k=recv(c,h+got,8-got,0))>0) got+=(size_t)k;
    if (got<8) return 0;
    *type=((unsigned)h[2]<<8)|h[3];
    n=((unsigned)h[4]<<24)|((unsigned)h[5]<<16)|((unsigned)h[6]<<8)|h[7];
    if (n>cap) return 0;
    got=0; while (got<n && (k=recv(c,body+got,n-got,0))>0) got+=(size_t)k;
    *len=n; return got==n; }

/* ecu LA the fake answers as; the diag response echoes the tester LA the client addressed. */
#define DOIP_ECU 0x1726u

static pid_t doip_server(unsigned *port, int mode, const unsigned char *uds, unsigned n,
                         const unsigned char *reply, unsigned rn)
{
    int fd = listener(port);
    pid_t pid;
    listen(fd, 1);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        unsigned char body[4096], out[4096];
        unsigned type, len, ok = 1, c = (unsigned)accept(fd, 0, 0);
        /* Routing activation. */
        if (!doip_recv((int)c, &type, body, sizeof body, &len) || type != 0x0005 || len != 7) _exit(1);
        if (mode == DOIP_ROUTEFAIL) {
            unsigned char p[9] = {0,0, 0x00,0x10, 0x06, 0,0,0,0};   /* code 0x06 = denied */
            p[0]=body[0]; p[1]=body[1];
            send((int)c, out, doip_hdr(out, 0x0006, 9), 0);
            memcpy(out+8, p, 9); send((int)c, out+8, 9, 0);
            while (recv((int)c, body, sizeof body, 0) > 0) {}
            _exit(0);
        } else {
            unsigned char p[9] = {0,0, 0x00,0x10, 0x10, 0,0,0,0};   /* code 0x10 = success */
            unsigned m; p[0]=body[0]; p[1]=body[1];
            m = doip_hdr(out, 0x0006, 9); memcpy(out+8, p, 9);
            if (send((int)c, out, m, 0) != (ssize_t)m) _exit(1);
        }
        /* Diagnostic messages. */
        for (;;) {
            unsigned char *u; unsigned tester_la, ul, m;
            if (!doip_recv((int)c, &type, body, sizeof body, &len)) break;
            if (type != 0x8001 || len < 4) continue;
            tester_la = ((unsigned)body[0]<<8)|body[1];       /* client source */
            if ((((unsigned)body[2]<<8)|body[3]) != DOIP_ECU) ok = 0;   /* must address the ecu */
            if (uds && (len-4 != n || memcmp(body+4, uds, n))) ok = 0;
            if (mode == DOIP_NOREPLY) { while (recv((int)c, body, sizeof body, 0) > 0) {} break; }
            if (mode == DOIP_ALIVE) {  /* ask alive, require the 0x0008 answer, then reply */
                unsigned char got[64]; unsigned gt, gl;
                send((int)c, out, doip_hdr(out, 0x0007, 0), 0);
                if (!doip_recv((int)c, &gt, got, sizeof got, &gl) || gt != 0x0008) ok = 0;
            }
            if (mode == DOIP_NACK) {
                unsigned char nk[5]; nk[0]=(unsigned char)(DOIP_ECU>>8);nk[1]=(unsigned char)DOIP_ECU;
                nk[2]=(unsigned char)(tester_la>>8);nk[3]=(unsigned char)tester_la;nk[4]=0x02;
                m = doip_hdr(out, 0x8003, 5); memcpy(out+8, nk, 5); send((int)c, out, m, 0);
                continue;
            }
            /* positive ack then the UDS response (NRC body when mode==DOIP_NRC) */
            { unsigned char ack[5]={0,0,0,0,0x00}; ack[0]=(unsigned char)(DOIP_ECU>>8);ack[1]=(unsigned char)DOIP_ECU;
              ack[2]=(unsigned char)(tester_la>>8);ack[3]=(unsigned char)tester_la;
              m=doip_hdr(out,0x8002,5); memcpy(out+8,ack,5); send((int)c,out,m,0); }
            if (mode == DOIP_NRC) { static const unsigned char nrc[]={0x7f,0x22,0x31}; u=(unsigned char*)nrc; ul=3; }
            else { u=(unsigned char*)reply; ul=rn; }
            out[8]=(unsigned char)(DOIP_ECU>>8); out[9]=(unsigned char)DOIP_ECU;
            out[10]=(unsigned char)(tester_la>>8); out[11]=(unsigned char)tester_la;
            memcpy(out+12, u, ul);
            m = doip_hdr(out, 0x8001, 4+ul);
            if (send((int)c, out, m, 0) != (ssize_t)m) ok = 0;
        }
        _exit(ok ? 0 : 1);
    }
    close(fd);
    return pid;
}

static void test_doip_exchange_ok(void)
{
    struct diag_link l; unsigned char reply[64]; unsigned port, neg = 1; int fd, rc;
    pid_t s = doip_server(&port, DOIP_OK, READ_4201, 3, REPLY_4201, 5);
    (void)l;
    fd = diag_doip_connect("127.0.0.1", port, 0, 0);
    CHECK(fd >= 0);
    rc = diag_doip_exchange(fd, DOIP_ECU, 0, READ_4201, 3, PFX_4201, 3, reply, 64, 800, &neg);
    CHECK(rc == 5);
    CHECK(!memcmp(reply, REPLY_4201, 5));
    if (fd >= 0) close(fd);
    CHECK(exited_ok(s));
}

static void test_doip_exchange_nrc(void)
{
    unsigned char reply[64]; unsigned port, neg = 0; int fd, rc;
    pid_t s = doip_server(&port, DOIP_NRC, READ_4201, 3, 0, 0);
    fd = diag_doip_connect("127.0.0.1", port, 0, 0);
    CHECK(fd >= 0);
    rc = diag_doip_exchange(fd, DOIP_ECU, 0, READ_4201, 3, PFX_4201, 3, reply, 64, 800, &neg);
    CHECK(rc == -2);
    CHECK(neg == 0x31);
    if (fd >= 0) close(fd);
    CHECK(exited_ok(s));
}

static void test_doip_nack_is_minus1(void)
{
    unsigned char reply[64]; unsigned port, neg = 0; int fd, rc;
    pid_t s = doip_server(&port, DOIP_NACK, READ_4201, 3, 0, 0);
    fd = diag_doip_connect("127.0.0.1", port, 0, 0);
    CHECK(fd >= 0);
    rc = diag_doip_exchange(fd, DOIP_ECU, 0, READ_4201, 3, PFX_4201, 3, reply, 64, 800, &neg);
    CHECK(rc == -1);
    if (fd >= 0) close(fd);
    kill(s, SIGTERM); waitpid(s, 0, 0);
}

static void test_doip_noreply_is_minus1(void)
{
    unsigned char reply[64]; unsigned port, neg = 0; int fd, rc;
    pid_t s = doip_server(&port, DOIP_NOREPLY, READ_4201, 3, 0, 0);
    fd = diag_doip_connect("127.0.0.1", port, 0, 0);
    CHECK(fd >= 0);
    rc = diag_doip_exchange(fd, DOIP_ECU, 0, READ_4201, 3, PFX_4201, 3, reply, 64, 400, &neg);
    CHECK(rc == -1);
    if (fd >= 0) close(fd);
    kill(s, SIGTERM); waitpid(s, 0, 0);
}

static void test_doip_alive_check_answered(void)
{
    unsigned char reply[64]; unsigned port, neg = 1; int fd, rc;
    pid_t s = doip_server(&port, DOIP_ALIVE, READ_4201, 3, REPLY_4201, 5);
    fd = diag_doip_connect("127.0.0.1", port, 0, 0);
    CHECK(fd >= 0);
    rc = diag_doip_exchange(fd, DOIP_ECU, 0, READ_4201, 3, PFX_4201, 3, reply, 64, 800, &neg);
    CHECK(rc == 5);
    CHECK(!memcmp(reply, REPLY_4201, 5));
    if (fd >= 0) close(fd);
    CHECK(exited_ok(s));   /* the gateway's alive request was answered with 0x0008 */
}

static void test_doip_routing_fail_no_connect(void)
{
    unsigned port; int fd;
    pid_t s = doip_server(&port, DOIP_ROUTEFAIL, 0, 0, 0, 0);
    fd = diag_doip_connect("127.0.0.1", port, 0, 0);
    CHECK(fd < 0);                 /* activation denied -> no usable link */
    if (fd >= 0) close(fd);
    CHECK(exited_ok(s));
}

/* The DIAG_DOIP link: connect does routing activation, a read rides a diagnostic message, and the
   link never falls over to MOST (DoIP is an fd transport like HSFZ). */
static void test_doip_link_reads_never_most(void)
{
    struct diag_link l; unsigned char reply[64]; unsigned port, neg;
    pid_t s = doip_server(&port, DOIP_OK, 0, 0, REPLY_4201, 5);
    static struct diag_link_cfg c;
    setenv("ID6_FAKE_MOST", "up", 1);
    memset(&c, 0, sizeof c);
    c.host = "127.0.0.1"; c.port = port; c.transport = DIAG_DOIP; c.kind = DIAG_LOOP;
    c.dsi_name = "boostdeck"; c.doip_ecu_base = DOIP_ECU;   /* ecu 0x00 -> LA 0x1726 */
    diag_link_init(&l, &c);
    CHECK(diag_link_up(&l) == 1);
    CHECK(!diag_link_on_most(&l));
    CHECK(diag_link_request(&l, 0x00, READ_4201, 3, PFX_4201, 3, reply, 64, 800, &neg) == 5);
    CHECK(!memcmp(reply, REPLY_4201, 5));
    CHECK(!diag_link_on_most(&l));
    CHECK(fake_most_binds == 0);
    finish(&l);
    kill(s, SIGTERM); waitpid(s, 0, 0);
}

static void test_doip_link_routing_fail_never_most(void)
{
    struct diag_link l; unsigned port;
    pid_t s = doip_server(&port, DOIP_ROUTEFAIL, 0, 0, 0, 0);
    static struct diag_link_cfg c;
    setenv("ID6_FAKE_MOST", "up", 1);
    memset(&c, 0, sizeof c);
    c.host = "127.0.0.1"; c.port = port; c.transport = DIAG_DOIP; c.kind = DIAG_LOOP;
    c.dsi_name = "boostdeck";
    diag_link_init(&l, &c);
    CHECK(diag_link_up(&l) == 0);       /* activation denied */
    CHECK(!diag_link_on_most(&l));       /* DoIP never falls over to MOST */
    CHECK(fake_most_binds == 0);
    finish(&l);
    CHECK(exited_ok(s));
}

/* Another process holding the diagnostic lease until release_holder. */
static int holder_fd = -1;
static pid_t hold_lease(void)
{
    int ready[2], hold[2];
    char c = 0;
    pid_t pid;
    if (pipe(ready) || pipe(hold)) exit(1);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        int lock = reserve_gateway();
        close(ready[0]); close(hold[1]);
        if (write(ready[1], lock >= 0 ? "y" : "n", 1) != 1) _exit(1);
        while (read(hold[0], &c, 1) > 0) {}
        _exit(0);
    }
    close(ready[1]); close(hold[0]);
    CHECK(read(ready[0], &c, 1) == 1 && c == 'y');
    close(ready[0]);
    holder_fd = hold[1];
    return pid;
}

static void release_holder(pid_t pid)
{
    close(holder_fd);
    CHECK(exited_ok(pid));
}

static void test_hsfz_ok_never_binds(void)
{
    struct diag_link l;
    unsigned char reply[64];
    unsigned port;
    pid_t server = hsfz_server(&port, READ_4201, 3, REPLY_4201, 5);
    start(&l, "up", "127.0.0.1", port, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    CHECK(!diag_link_on_most(&l));
    CHECK(read_4201(&l, 500, reply) == 5);
    CHECK(!memcmp(reply, REPLY_4201, 5));
    finish(&l);
    CHECK(exited_ok(server));
    CHECK(fake_most_binds == 0);
}

static void test_loop_switches_after_5(void)
{
    struct diag_link l;
    unsigned char reply[64];
    int i;
    start(&l, "up", "127.0.0.1", refused_port(), DIAG_AUTO, DIAG_LOOP, 0);
    for (i = 0; i < 4; ++i) CHECK(diag_link_up(&l) == 0);
    CHECK(fake_most_binds == 0);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_on_most(&l));
    CHECK(read_4201(&l, 500, reply) == 5);
    CHECK(!memcmp(reply, REPLY_4201, 5));
    finish(&l);
}

static void test_oneshot_switches_after_1(void)
{
    struct diag_link l;
    unsigned char reply[64];
    start(&l, "up", "127.0.0.1", refused_port(), DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_on_most(&l));
    CHECK(read_4201(&l, 500, reply) == 5);
    finish(&l);
}

static void test_no_host_goes_straight_to_most(void)
{
    struct diag_link l;
    unsigned char reply[64];
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_on_most(&l));
    CHECK(read_4201(&l, 500, reply) == 5);
    finish(&l);
}

static void test_transport_most_ignores_host(void)
{
    struct diag_link l;
    unsigned char reply[64];
    unsigned port;
    pid_t server = hsfz_server(&port, 0, 0, 0, 0);
    start(&l, "up", "127.0.0.1", port, DIAG_MOST, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_on_most(&l));
    CHECK(read_4201(&l, 500, reply) == 5);
    finish(&l);
    kill(server, SIGTERM);
    waitpid(server, 0, 0);
}

static void test_transport_hsfz_never_most(void)
{
    struct diag_link l;
    int i;
    start(&l, "up", "127.0.0.1", refused_port(), DIAG_HSFZ, DIAG_LOOP, 0);
    for (i = 0; i < 10; ++i) CHECK(diag_link_up(&l) == 0);
    CHECK(!diag_link_on_most(&l));
    CHECK(fake_most_binds == 0);
    finish(&l);
}

static void test_no_library_disables_most(void)
{
    struct diag_link l;
    int i;
    start(&l, 0, 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    for (i = 0; i < 3; ++i) CHECK(diag_link_up(&l) == 0);
    CHECK(fake_most_binds == 1);
    finish(&l);
}

static void test_most_nrc_is_minus2(void)
{
    static const unsigned char rq[] = {0x2f,0x01,0x00}, prefix[] = {0x6f,0x01,0x00};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative = 0;
    start(&l, "mhd-refuse", 0, 6801, DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 3, reply, sizeof reply, 1600, &negative) == -2);
    CHECK(negative == 0x31);
    CHECK(!diag_link_lost(&l));
    finish(&l);
}

/* With an OBD dongle on the K-CAN the gateway answers most tunnel requests with
   7F 31 21. The refusal comes back in milliseconds, so retrying the same request a few
   times recovers the read instead of reporting the DID as unavailable. */
static void test_most_busy_is_retried(void)
{
    static const unsigned char rq[] = {0x22,0x42,0x01}, prefix[] = {0x62,0x42,0x01};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative = 0;
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 1);
    fake_dme_tunnel_busy_for("224201", 0x21, 2);
    CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 3, reply, sizeof reply, 1600, &negative) > 0);
    CHECK(fake_dme_count("224201") == 3);   /* two refusals, then the read */
    finish(&l);
}

/* A plain 7F 31 31 is a closed route: retrying it only adds traffic, so the request must
   go out exactly once. */
static void test_most_noroute_is_not_retried(void)
{
    static const unsigned char rq[] = {0x22,0x42,0x01}, prefix[] = {0x62,0x42,0x01};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative = 0;
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 1);
    fake_dme_tunnel_busy_for("224201", 0x31, 1);
    CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 3, reply, sizeof reply, 1600, &negative) == -3);
    CHECK(fake_dme_count("224201") == 1);
    finish(&l);
}

/* Sustained contention: after three requests exhaust their retries the link stops retrying
   for a while, so a fourth request costs one send rather than five. */
static void test_most_busy_backs_off_when_sustained(void)
{
    static const unsigned char rq[] = {0x22,0x42,0x01}, prefix[] = {0x62,0x42,0x01};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative = 0;
    int i;
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 1);
    fake_dme_tunnel_busy_for("224201", 0x21, 0);   /* refuse every attempt */
    for (i = 0; i < 3; i++)
        CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 3, reply, sizeof reply, 1600, &negative) == -3);
    CHECK(fake_dme_count("224201") == 15);         /* 3 x (1 + 4 retries) */
    CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 3, reply, sizeof reply, 1600, &negative) == -3);
    CHECK(fake_dme_count("224201") == 16);         /* quiet period: one send, no retries */
    finish(&l);
}

static void test_most_slot_echo(void)
{
    static const unsigned char rq[] = {0x2f,0x01,0x02}, prefix[] = {0x6f,0x01,0x02};
    static const unsigned char rpm[] = {0x01,0x0c}, rpm_prefix[] = {0x41,0x0c};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative;
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 3, reply, sizeof reply, 1600, &negative) == 3);
    CHECK(diag_link_request(&l, 0x12, rpm, 2, rpm_prefix, 2, reply, sizeof reply, 250, &negative) == 4);
    CHECK(reply[2] == 0x1a && reply[3] == 0xf8);
    /* a positive reply to another request is not this one's */
    CHECK(diag_link_request(&l, 0x12, rpm, 2, prefix, 3, reply, sizeof reply, 250, &negative) == -3);
    finish(&l);
}

static void test_most_timeout_is_minus3_and_kept(void)
{
    struct diag_link l;
    unsigned char reply[64];
    uint64_t t0;
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    fake_dme_silent_window(1, 1);
    t0 = bd_mono_ms();
    CHECK(read_4201(&l, 250, reply) == -3);
    CHECK(bd_mono_ms() - t0 >= 1900);   /* max(timeout_ms, 2000) */
    CHECK(read_4201(&l, 250, reply) == 5);
    CHECK(!diag_link_lost(&l));
    CHECK(diag_link_up(&l) == 1);
    diag_link_drop(&l);   /* nothing on MOST */
    CHECK(diag_link_on_most(&l) && diag_link_up(&l) == 1);
    CHECK(read_4201(&l, 250, reply) == 5);
    finish(&l);
}

static void test_most_closed_is_minus1_lost(void)
{
    struct diag_link l;
    unsigned char reply[64];
    int i;
    start(&l, "drop", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    for (i = 0; i < 4; ++i) CHECK(read_4201(&l, 500, reply) == 5);
    CHECK(!diag_link_lost(&l));
    CHECK(read_4201(&l, 500, reply) == -1);
    CHECK(diag_link_lost(&l));
    CHECK(diag_link_up(&l) == 0);
    finish(&l);
}

/* This replaces test_egs_on_most_is_minus3, which asserted that a request to ECU 0x18 was
 * refused locally with -3 and never put on the bus. That guard existed because 0x12 was the
 * only target that had ever been seen through the tunnel -- an observation, not a protocol
 * limit; the tunnel frame carries the target ECU as a parameter. The car refutes it: on
 * 2026-11-27 ECU 0x18 returned the VIN for 0xF190 on 9 of 10 reads and the transmission oil
 * temperature for 0x6000, and ECU 0x37 answered 0xF190 3 of 3. The TRANS tile now depends on
 * 0x18 answering, so the guard is gone and this test pins the behaviour that replaced it:
 * the request is forwarded, and a DID the target does not implement comes back as that
 * target's own negative response (-2) rather than as a local refusal. */
static void test_non_dme_ecu_reaches_the_bus(void)
{
    static const unsigned char rq[] = {0x22,0xda,0x12}, prefix[] = {0x62,0xda,0x12};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative;
    uint64_t t0;
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    t0 = bd_mono_ms();
    CHECK(diag_link_request(&l, 0x18, rq, 3, prefix, 3, reply, sizeof reply, 500, &negative) == -2);
    CHECK(bd_mono_ms() - t0 < 100);
    CHECK(fake_dme_count("22DA12") == 1);   /* forwarded, not refused by us */
    CHECK(!diag_link_lost(&l));             /* a refused DID must not cost the tunnel */
    finish(&l);
}

static void *late_reply(void *arg)
{
    (void)arg;
    while (fake_dme_count("224201") < 1) sleep_ms(1);
    sleep_ms(1000);
    fake_dme_deliver_tunnel_reply(0x050, REPLY_4201, sizeof REPLY_4201);
    return NULL;
}

static void test_most_wait_floor(void)
{
    struct diag_link l;
    unsigned char reply[64];
    pthread_t t;
    uint64_t t0;
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    fake_dme_silent_window(1, 1);
    CHECK(pthread_create(&t, 0, late_reply, 0) == 0);
    t0 = bd_mono_ms();
    CHECK(read_4201(&l, 250, reply) == 5);
    CHECK(bd_mono_ms() - t0 >= 950);
    pthread_join(t, 0);
    finish(&l);
}

static void test_failed_open_retries_after_30s(void)
{
    struct diag_link l;
    uint64_t t0;
    start(&l, "no-server", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 0);
    t0 = bd_mono_ms();
    CHECK(l.most_retry_at > t0 + 29500 && l.most_retry_at <= t0 + 30000);
    CHECK(diag_link_up(&l) == 0);
    CHECK(bd_mono_ms() - t0 < 100);   /* no second open inside the 30 s */
    CHECK(fake_client_inits == 1);
    CHECK(fake_free_calls == 1);      /* the failed open was closed */
    finish(&l);
}

static void test_oneshot_failed_open_is_final(void)
{
    struct diag_link l;
    start(&l, "no-server", "127.0.0.1", refused_port(), DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 0);
    l.most_retry_at = 0;
    CHECK(diag_link_up(&l) == 0);
    CHECK(fake_client_inits == 1);
    finish(&l);
}

static void test_loop_busy_lease_minus3(void)
{
    struct diag_link l;
    unsigned char reply[64];
    uint64_t t0, dt;
    int probe;
    pid_t holder = hold_lease();
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    t0 = bd_mono_ms();
    CHECK(read_4201(&l, 250, reply) == -3);
    dt = bd_mono_ms() - t0;
    CHECK(dt >= 250 && dt <= 450);
    CHECK(fake_dme_count("22") == 0);
    release_holder(holder);
    CHECK(read_4201(&l, 250, reply) == 5);
    probe = reserve_gateway();   /* the lease is held only for the request */
    CHECK(probe >= 0);
    close(probe);
    finish(&l);
}

static void test_oneshot_busy_waits_3s(void)
{
    struct diag_link l;
    uint64_t t0, dt;
    int probe;
    pid_t holder = hold_lease();
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_ONESHOT, 0);
    t0 = bd_mono_ms();
    CHECK(diag_link_reserve_oneshot(&l) == 0);
    CHECK(errno == EADDRINUSE);
    dt = bd_mono_ms() - t0;
    CHECK(dt >= 2950 && dt <= 3500);
    release_holder(holder);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(reserve_gateway() < 0);    /* held for the run */
    finish(&l);
    probe = reserve_gateway();
    CHECK(probe >= 0);
    close(probe);
}

static void test_hsfz_session_lease(void)
{
    struct diag_link l;
    unsigned port;
    pid_t server = hsfz_server(&port, 0, 0, 0, 0);
    int probe;
    uint64_t now;
    start(&l, "up", "127.0.0.1", port, DIAG_AUTO, DIAG_LOOP, 1);
    CHECK(diag_link_up(&l) == 1);
    CHECK(reserve_gateway() < 0 && errno == EADDRINUSE);
    now = bd_mono_ms();
    CHECK(diag_link_should_yield(&l, now) == 0);
    CHECK(diag_link_should_yield(&l, now + DIAGNOSTIC_LEASE_MS) == 1);
    probe = reserve_gateway();
    CHECK(probe >= 0);
    close(probe);
    CHECK(diag_link_up(&l) == 0);    /* the yield backs off */
    CHECK(exited_ok(server));
    CHECK(fake_most_binds == 0);
    finish(&l);
}

static void test_reply_cap(void)
{
    static const unsigned char rq[] = {0x19,0x02,0xaf}, prefix[] = {0x59,0x02};
    struct diag_link l;
    unsigned char reply[512];
    unsigned negative;
    start(&l, "codes-512", 0, 6801, DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 2, reply, sizeof reply, 1800, &negative) == 512);
    CHECK(reply[2] == 0xff && reply[3] == 0x01 && reply[6] == 0x08 && reply[3 + 4 * 126 + 2] == 126);
    CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 2, reply, 64, 250, &negative) == -3);
    finish(&l);
}

static void test_reply_over_cap(void)
{
    static const unsigned char rq[] = {0x19,0x02,0xaf}, prefix[] = {0x59,0x02};
    struct diag_link l;
    unsigned char reply[512];
    unsigned negative;
    start(&l, "codes-513", 0, 6801, DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_reserve_oneshot(&l) == 1);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_request(&l, 0x12, rq, 3, prefix, 2, reply, sizeof reply, 1800, &negative) == -3);
    CHECK(!diag_link_lost(&l));
    finish(&l);
}

static void test_link_sigterm_during_request(void)
{
    int err[2], up[2], status = 0, waited;
    char buf[4096], c;
    size_t got = 0;
    ssize_t k;
    struct pollfd p;
    uint64_t t0;
    pid_t pid;
    if (pipe(err) || pipe(up)) exit(1);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        struct diag_link l;
        unsigned char reply[64];
        dup2(err[1], 2);
        close(err[0]); close(up[0]);
        diag_link_signals();
        start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
        if (diag_link_up(&l) != 1) _exit(3);
        fake_dme_silent_window(1, -1);
        if (write(up[1], "u", 1) != 1) _exit(4);
        while (diag_running) {
            diag_link_tick(&l);
            read_4201(&l, 250, reply);
        }
        finish(&l);
        exit(0);
    }
    close(err[1]); close(up[1]);
    p.fd = up[0]; p.events = POLLIN; p.revents = 0;
    CHECK(poll(&p, 1, 8000) == 1 && read(up[0], &c, 1) == 1);
    sleep_ms(300);
    t0 = bd_mono_ms();
    kill(pid, SIGTERM);
    for (waited = 0; waited < 5000 && waitpid(pid, &status, WNOHANG) != pid; waited += 5) sleep_ms(5);
    CHECK(bd_mono_ms() - t0 < 3000);
    if (waited >= 5000) { kill(pid, SIGKILL); waitpid(pid, &status, 0); }
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    while (got < sizeof buf - 1 && (k = read(err[0], buf + got, sizeof buf - 1 - got)) > 0) got += (size_t)k;
    buf[got] = 0;
    CHECK(strstr(buf, "FAKE-MOST exit unregister_target=1 unregister_client=1 free=1") != 0);
    close(err[0]); close(up[0]);
}

/* A gateway that has ANSWERED and then stops accepting connections must not pin the process to
   it: after LOOP_FAILS_TO_MOST refused connects, MOST takes over (Codex T-006 review, 2026-12-05).
   The reply, not the connect, is still what marks HSFZ proven: a connect-only latch once
   stranded every gauge on the A90's gateway, which accepts the socket and answers nothing. */
static void test_hsfz_seen_then_refused_reaches_most(void)
{
    static const unsigned char rq[] = {0x22,0x42,0x05}, pfx[] = {0x62,0x42,0x05};
    static const unsigned char rsp[] = {0x62,0x42,0x05,0x12,0x34};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative, port;
    int i;
    pid_t server = hsfz_server(&port, rq, 3, rsp, 5);
    start(&l, "up", "127.0.0.1", port, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    CHECK(!l.hsfz_seen);                 /* a connected socket is not a working link */
    CHECK(diag_link_request(&l, 0x12, rq, 3, pfx, 3, reply, sizeof reply, 1800, &negative) >= 0);
    CHECK(l.hsfz_seen);                  /* the reply is what proves it */
    diag_link_drop(&l);
    CHECK(exited_ok(server));
    for (i = 0; i < 12 && !diag_link_on_most(&l); ++i) (void)diag_link_up(&l);
    CHECK(diag_link_on_most(&l));
    CHECK(l.hsfz_seen);                  /* still proven; the probe can bring it back */
    CHECK(fake_most_binds == 1);
    CHECK(read_4201(&l, 1800, reply) == 5);
    finish(&l);
}

/* A gateway that accepts every connection and reads requests without ever answering. This is
   the A90's HSFZ gateway as observed on the car: the connect succeeds, nothing comes back. */
static pid_t mute_server(unsigned *port, int connections)
{
    int fd = listener(port);
    pid_t pid;
    listen(fd, 4);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        unsigned char rq[64];
        int i;
        for (i = 0; i < connections; ++i) {
            int c = accept(fd, 0, 0);
            if (c < 0) break;
            while (recv(c, rq, sizeof rq, 0) > 0) {}   /* swallow it, never answer */
            close(c);
        }
        _exit(0);
    }
    close(fd);
    return pid;
}

/* The car's sequence, end to end, as the gauge loop drives it: up, request, no reply (-1), drop,
   up again -- and every reconnect succeeds. The old code latched hsfz_seen on that connect and
   reset hsfz_fails on it, so MOST was unreachable for the life of the process and every DID tile
   stayed blank. An earlier version of this fix also passed a test that injected the mute state
   with the socket still open, while failing this sequence; that is why this test drives the
   real loop rather than setting fields. */
static void test_mute_gateway_reaches_most(void)
{
    static const unsigned char rq[] = {0x22,0x42,0x05}, pfx[] = {0x62,0x42,0x05};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative, port;
    int i;
    pid_t server = mute_server(&port, 32);
    start(&l, "up", "127.0.0.1", port, DIAG_AUTO, DIAG_LOOP, 0);
    for (i = 0; i < 24 && !diag_link_on_most(&l); ++i) {
        if (diag_link_up(&l) != 1 || diag_link_on_most(&l)) continue;
        if (diag_link_request(&l, 0x12, rq, 3, pfx, 3, reply, sizeof reply, 100, &negative) == -1)
            diag_link_drop(&l);
    }
    CHECK(diag_link_on_most(&l));
    CHECK(!l.hsfz_seen);
    CHECK(fake_most_binds == 1);
    kill(server, SIGKILL);
    waitpid(server, 0, 0);
    finish(&l);
}

/* OBD 04 (clear emission DTCs) and 08 (control on-board system) act on the car: with no reply
   they are never resent on the other route; an OBD read (01) is. Codex review, 2026-12-06. */
static void test_obd_actions_never_fail_over(void)
{
    static const unsigned char clear_obd[] = {0x04}, control[] = {0x08,0x01}, read_obd[] = {0x01,0x0c};
    static const unsigned char pfx4[] = {0x44}, pfx8[] = {0x48}, pfx1[] = {0x41};
    struct diag_link l;
    unsigned char reply[64];
    unsigned negative, port;
    pid_t server = mute_server(&port, 4);
    start(&l, "up", "127.0.0.1", port, DIAG_AUTO, DIAG_ONESHOT, 0);
    CHECK(diag_link_up(&l) == 1);
    CHECK(diag_link_request(&l, 0x12, clear_obd, 1, pfx4, 1, reply, sizeof reply, 300, &negative) == -1);
    CHECK(!diag_link_on_most(&l));
    CHECK(diag_link_request(&l, 0x12, control, 2, pfx8, 1, reply, sizeof reply, 300, &negative) == -1);
    CHECK(!diag_link_on_most(&l));
    CHECK(fake_most_binds == 0);
    (void)diag_link_request(&l, 0x12, read_obd, 2, pfx1, 1, reply, sizeof reply, 300, &negative);
    CHECK(diag_link_on_most(&l));        /* a read is safe to resend */
    kill(server, SIGKILL);
    waitpid(server, 0, 0);
    finish(&l);
}

/* A loop worker that saw a waiter during its request lets it take the lease before its next one. */
static void test_loop_yields_to_waiter(void)
{
    struct diag_link l;
    unsigned char reply[64];
    int got[2];
    char c = 0;
    pid_t pid;
    uint64_t t0;
    start(&l, "up", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
    CHECK(diag_link_up(&l) == 1);
    fake_dme_hold_ms(100);
    if (pipe(got)) exit(1);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {   /* a one-shot worker: retries every 20 ms for up to 2 s */
        uint64_t until;
        int lock = -1;
        close(got[0]);
        sleep_ms(30);
        for (until = bd_mono_ms() + 2000; lock < 0 && bd_mono_ms() < until; sleep_ms(20))
            lock = reserve_gateway();
        if (write(got[1], lock >= 0 ? "y" : "n", 1) != 1) _exit(1);
        sleep_ms(10);
        _exit(lock >= 0 ? 0 : 1);
    }
    close(got[1]);
    CHECK(read_4201(&l, 250, reply) == 5);
    CHECK(l.most_yield_until > bd_mono_ms());
    t0 = bd_mono_ms();
    CHECK(read_4201(&l, 250, reply) == 5);   /* the yield is not a busy lease */
    CHECK(bd_mono_ms() - t0 >= 100);
    CHECK(read(got[0], &c, 1) == 1 && c == 'y');
    CHECK(exited_ok(pid));
    close(got[0]);
    finish(&l);
}

/* SIGTERM while the MOST open waits for a server ends the wait. */
static void test_sigterm_during_open(void)
{
    int up[2], status = 0, waited;
    char c;
    struct pollfd p;
    uint64_t t0;
    pid_t pid;
    if (pipe(up)) exit(1);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        struct diag_link l;
        close(up[0]);
        diag_link_signals();
        start(&l, "no-server", 0, 6801, DIAG_AUTO, DIAG_LOOP, 0);
        if (write(up[1], "u", 1) != 1) _exit(4);
        while (diag_running) diag_link_up(&l);
        finish(&l);
        _exit(0);
    }
    close(up[1]);
    p.fd = up[0]; p.events = POLLIN; p.revents = 0;
    CHECK(poll(&p, 1, 8000) == 1 && read(up[0], &c, 1) == 1);
    sleep_ms(300);   /* inside the 2 s wait for a server */
    t0 = bd_mono_ms();
    kill(pid, SIGTERM);
    for (waited = 0; waited < 5000 && waitpid(pid, &status, WNOHANG) != pid; waited += 5) sleep_ms(5);
    CHECK(bd_mono_ms() - t0 < 1000);
    if (waited >= 5000) { kill(pid, SIGKILL); waitpid(pid, &status, 0); }
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    close(up[0]);
}

static int run(const char *name, void (*fn)(void))
{
    int status = 0, waited;
    pid_t pid;
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        fn();
        fflush(stdout);
        exit(failures != 0);
    }
    for (waited = 0; waited < 30000 && waitpid(pid, &status, WNOHANG) != pid; waited += 5) sleep_ms(5);
    if (waited >= 30000) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        printf("FAIL %s: timed out\n", name);
        return 1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) {
        printf("FAIL %s (status 0x%x)\n", name, status);
        return 1;
    }
    printf("ok %s\n", name);
    return 0;
}

#define RUN(fn) (++tests, bad += run(#fn, fn))

int main(void)
{
    int tests = 0, bad = 0;
    RUN(test_launch_and_boost_bind_separately);
    RUN(test_hsfz_ok_never_binds);
    RUN(test_loop_switches_after_5);
    RUN(test_oneshot_switches_after_1);
    RUN(test_no_host_goes_straight_to_most);
    RUN(test_transport_most_ignores_host);
    RUN(test_transport_hsfz_never_most);
    RUN(test_no_library_disables_most);
    RUN(test_most_nrc_is_minus2);
    RUN(test_most_busy_is_retried);
    RUN(test_most_noroute_is_not_retried);
    RUN(test_most_busy_backs_off_when_sustained);
    RUN(test_most_slot_echo);
    RUN(test_most_timeout_is_minus3_and_kept);
    RUN(test_most_closed_is_minus1_lost);
    RUN(test_non_dme_ecu_reaches_the_bus);
    RUN(test_most_wait_floor);
    RUN(test_failed_open_retries_after_30s);
    RUN(test_oneshot_failed_open_is_final);
    RUN(test_loop_busy_lease_minus3);
    RUN(test_oneshot_busy_waits_3s);
    RUN(test_hsfz_session_lease);
    RUN(test_reply_cap);
    RUN(test_reply_over_cap);
    RUN(test_link_sigterm_during_request);
    RUN(test_hsfz_seen_then_refused_reaches_most);
    RUN(test_mute_gateway_reaches_most);
    RUN(test_obd_actions_never_fail_over);
    RUN(test_loop_yields_to_waiter);
    RUN(test_sigterm_during_open);
    RUN(test_doip_exchange_ok);
    RUN(test_doip_exchange_nrc);
    RUN(test_doip_nack_is_minus1);
    RUN(test_doip_noreply_is_minus1);
    RUN(test_doip_alive_check_answered);
    RUN(test_doip_routing_fail_no_connect);
    RUN(test_doip_link_reads_never_most);
    RUN(test_doip_link_routing_fail_never_most);
    printf("test-diag-link: %d tests, %d failures\n", tests, bad);
    return bad != 0;
}
