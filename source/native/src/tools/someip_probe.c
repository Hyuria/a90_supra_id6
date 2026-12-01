/* someip_probe -- ask SOME/IP services for their eventgroups and record what they send.
 *
 * Purpose (2026-11-30): find a diagnostic-independent source for intake-air and transmission
 * temperature among the ~70 services the A90's gateway offers on vlan73. Passive listening at
 * the HMI node showed no powertrain data, so this sends standard SOME/IP-SD SubscribeEventgroup
 * entries, records SubscribeAck/Nack and every notification that arrives, then sends
 * StopSubscribe (TTL 0) for everything it subscribed to before it exits.
 *
 * Deliberately conservative:
 *  - SD traffic goes from a private source port (never 30490), with the reboot flag clear and
 *    our own session counter, so the gateway sees a separate communication partner and the
 *    head unit's own SD state is untouched (the gateway's partner bookkeeping is per sender
 *    address and port in the SD specification; how this gateway implements it is unverified).
 *  - Subscriptions carry a short TTL (default 3 s) and are renewed only while listening, so a
 *    crash or kill lets them lapse within seconds even without the StopSubscribe.
 *  - Entries are sent in small batches with a pause between them.
 *  - It never offers a service, never calls a method and never sends a Find.
 *
 * Output (stdout, line-oriented, for hu-agent logs):
 *   SUB   svc inst eg            subscription request sent
 *   ACK   svc inst eg ttl        SubscribeEventgroupAck (ttl>0)
 *   NACK  svc inst eg            SubscribeEventgroupAck with ttl 0
 *   EVT   t_ms src svc meth len hex   notification payload (first 64 bytes)
 *   SUMMARY ...                  per svc/method counts and how many payload bytes changed
 */
#if !defined(__QNX__)
#define _POSIX_C_SOURCE 200809L
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MAX_SVC 256
#define MAX_EG 16
#define MAX_FLOW 512
#define BATCH 8            /* entries per SD message */
#define BATCH_PAUSE_MS 60

struct svc { uint16_t id, inst; uint8_t major; };
struct flow { uint16_t svc, meth; unsigned n, len; uint8_t first[64], seen_diff[64]; };

static volatile sig_atomic_t running = 1;
static void on_sig(int s) { (void)s; running = 0; }

static uint64_t now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
static void sleep_ms(unsigned ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&t, 0); }
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static unsigned get16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static struct svc svcs[MAX_SVC]; static unsigned n_svc;
static unsigned egs[MAX_EG], n_eg;
static uint8_t acked[MAX_SVC][MAX_EG];
static struct flow flows[MAX_FLOW]; static unsigned n_flow;
static uint16_t session = 1;

/* One SD message with up to BATCH subscribe entries sharing one IPv4 UDP endpoint option. */
static size_t build_sd(uint8_t *out, const unsigned *idx, unsigned n, unsigned ttl,
                       struct in_addr local, unsigned port) {
    uint8_t *e;
    size_t entries = 16u * n, opts = 12, sdlen = 4 + 4 + entries + 4 + opts, len;
    unsigned k;
    memset(out, 0, 16 + sdlen);
    put16(out, 0xFFFF); put16(out + 2, 0x8100);
    len = 8 + sdlen; put32(out + 4, (uint32_t)len);
    put16(out + 8, 0x0000); put16(out + 10, session); session = session == 0xFFFF ? 1 : session + 1;
    out[12] = 1; out[13] = 1; out[14] = 0x02; out[15] = 0x00;
    out[16] = 0x40;                         /* unicast flag only; reboot flag clear */
    put32(out + 20, (uint32_t)entries);
    e = out + 24;
    for (k = 0; k < n; ++k, e += 16) {
        const struct svc *s = &svcs[idx[k] / MAX_EG];
        e[0] = 0x06; e[1] = 0; e[2] = 0; e[3] = 0x10;      /* one option, run 1 */
        put16(e + 4, s->id); put16(e + 6, s->inst);
        e[8] = s->major; e[9] = (uint8_t)(ttl >> 16); e[10] = (uint8_t)(ttl >> 8); e[11] = (uint8_t)ttl;
        e[12] = 0; e[13] = 0;                               /* counter 0 */
        put16(e + 14, egs[idx[k] % MAX_EG]);
    }
    put32(e, (uint32_t)opts); e += 4;
    put16(e, 0x0009); e[2] = 0x04; e[3] = 0;
    memcpy(e + 4, &local.s_addr, 4); e[8] = 0; e[9] = 0x11; put16(e + 10, port);
    return 16 + sdlen;
}

static void record_event(const uint8_t *b, size_t n, const char *src, uint64_t t0) {
    unsigned svc, meth, i, plen;
    struct flow *f = 0;
    if (n < 16) return;
    svc = get16(b); meth = get16(b + 2);
    plen = (unsigned)(n - 16);
    printf("EVT %llu %s 0x%04X 0x%04X %u ", (unsigned long long)(now_ms() - t0), src, svc, meth, plen);
    for (i = 0; i < plen && i < 64; ++i) printf("%02x", b[16 + i]);
    printf("\n");
    for (i = 0; i < n_flow; ++i) if (flows[i].svc == svc && flows[i].meth == meth) { f = &flows[i]; break; }
    if (!f && n_flow < MAX_FLOW) {
        f = &flows[n_flow++]; memset(f, 0, sizeof *f); f->svc = (uint16_t)svc; f->meth = (uint16_t)meth;
        f->len = plen; memcpy(f->first, b + 16, plen < 64 ? plen : 64);
    }
    if (!f) return;
    for (i = 0; i < plen && i < 64 && i < f->len; ++i) if (b[16 + i] != f->first[i]) f->seen_diff[i] = 1;
    f->n++;
}

static void handle_sd(const uint8_t *b, size_t n) {
    uint32_t elen; size_t k;
    if (n < 28 || get16(b) != 0xFFFF || get16(b + 2) != 0x8100) return;
    elen = get32(b + 20);
    for (k = 24; k + 16 <= 24 + elen && k + 16 <= n; k += 16) {
        const uint8_t *e = b + k;
        unsigned svc = get16(e + 4), inst = get16(e + 6), eg = get16(e + 14), i, j;
        uint32_t ttl = (uint32_t)e[9] << 16 | (uint32_t)e[10] << 8 | e[11];
        if (e[0] != 0x07) continue;
        printf("%s 0x%04X %u %u %u\n", ttl ? "ACK" : "NACK", svc, inst, eg, (unsigned)ttl);
        for (i = 0; i < n_svc; ++i) if (svcs[i].id == svc && svcs[i].inst == inst)
            for (j = 0; j < n_eg; ++j) if (egs[j] == eg) acked[i][j] = ttl ? 1 : 2;
    }
}

static int parse_services(const char *spec) {
    char *copy = strdup(spec), *tok, *save = 0;
    for (tok = strtok_r(copy, ",", &save); tok && n_svc < MAX_SVC; tok = strtok_r(0, ",", &save)) {
        unsigned id = 0, inst = 1, major = 1;
        if (sscanf(tok, "%x:%u:%u", &id, &inst, &major) < 1 || id > 0xFFFF) { free(copy); return -1; }
        svcs[n_svc].id = (uint16_t)id; svcs[n_svc].inst = (uint16_t)inst; svcs[n_svc].major = (uint8_t)major; ++n_svc;
    }
    free(copy);
    return n_svc ? 0 : -1;
}

static void send_round(int sd, const struct sockaddr_in *gw, unsigned ttl, struct in_addr local,
                       unsigned port, int only_acked, int announce) {
    unsigned idx[BATCH], n = 0, i, j;
    uint8_t buf[16 + 8 + 16 * BATCH + 16];
    for (i = 0; i < n_svc; ++i) for (j = 0; j < n_eg; ++j) {
        if (only_acked && acked[i][j] != 1) continue;
        if (!only_acked && acked[i][j] == 2) continue;   /* nacked: do not ask again */
        idx[n++] = i * MAX_EG + j;
        if (announce) printf("%s 0x%04X %u %u\n", ttl ? "SUB" : "STOP", svcs[i].id, svcs[i].inst, egs[j]);
        if (n == BATCH) {
            size_t len = build_sd(buf, idx, n, ttl, local, port);
            sendto(sd, buf, len, 0, (const struct sockaddr *)gw, sizeof *gw);
            n = 0; sleep_ms(BATCH_PAUSE_MS);
        }
    }
    if (n) { size_t len = build_sd(buf, idx, n, ttl, local, port); sendto(sd, buf, len, 0, (const struct sockaddr *)gw, sizeof *gw); }
}

static int udp_bind(struct in_addr a, unsigned port) {
    struct sockaddr_in sa; int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    memset(&sa, 0, sizeof sa); sa.sin_family = AF_INET; sa.sin_addr = a; sa.sin_port = htons((uint16_t)port);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0) { close(s); return -1; }
    return s;
}

int main(int argc, char **argv) {
    const char *gw_ip = "160.48.199.16", *local_ip = "160.48.199.119", *svc_spec = 0, *eg_spec = "1-8";
    unsigned gw_port = 30490, sd_port = 30611, ev_port = 30612, listen_s = 30, ttl = 3, i;
    struct sockaddr_in gw; struct in_addr local; int sd, ev; uint64_t t0, end, next_renew;
    for (i = 1; i < (unsigned)argc; ++i) {
        if (!strcmp(argv[i], "--gw") && i + 1 < (unsigned)argc) gw_ip = argv[++i];
        else if (!strcmp(argv[i], "--gw-port") && i + 1 < (unsigned)argc) gw_port = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--local") && i + 1 < (unsigned)argc) local_ip = argv[++i];
        else if (!strcmp(argv[i], "--sd-port") && i + 1 < (unsigned)argc) sd_port = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--port") && i + 1 < (unsigned)argc) ev_port = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--services") && i + 1 < (unsigned)argc) svc_spec = argv[++i];
        else if (!strcmp(argv[i], "--eg") && i + 1 < (unsigned)argc) eg_spec = argv[++i];
        else if (!strcmp(argv[i], "--listen") && i + 1 < (unsigned)argc) listen_s = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ttl") && i + 1 < (unsigned)argc) ttl = (unsigned)atoi(argv[++i]);
        else { fprintf(stderr, "usage: %s --services ID[:INST[:MAJOR]],... [--eg 1-8] [--listen S] [--ttl S] [--gw IP] [--local IP] [--sd-port P] [--port P]\n", argv[0]); return 2; }
    }
    if (!svc_spec || parse_services(svc_spec) < 0) { fprintf(stderr, "need --services\n"); return 2; }
    { unsigned a = 1, b = 8; if (sscanf(eg_spec, "%u-%u", &a, &b) < 2) b = a; for (i = a; i <= b && n_eg < MAX_EG; ++i) egs[n_eg++] = i; }
    if (sd_port == 30490 || ttl == 0 || ttl > 10 || listen_s > 300) { fprintf(stderr, "refusing: sd-port 30490, ttl outside 1-10 s, or listen > 300 s\n"); return 2; }
    memset(&gw, 0, sizeof gw); gw.sin_family = AF_INET; gw.sin_port = htons((uint16_t)gw_port);
    if (inet_pton(AF_INET, gw_ip, &gw.sin_addr) != 1 || inet_pton(AF_INET, local_ip, &local) != 1) { fprintf(stderr, "bad address\n"); return 2; }
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGALRM, on_sig);
    alarm(listen_s + 20);   /* hard bound even if the loop misbehaves */
    sd = udp_bind(local, sd_port); ev = udp_bind(local, ev_port);
    if (sd < 0 || ev < 0) { fprintf(stderr, "bind failed: %s\n", strerror(errno)); return 1; }
    setvbuf(stdout, 0, _IOLBF, 0);
    printf("START gw=%s:%u local=%s sd=%u ev=%u services=%u eventgroups=%u ttl=%u listen=%u\n",
           gw_ip, gw_port, local_ip, sd_port, ev_port, n_svc, n_eg, ttl, listen_s);
    t0 = now_ms(); end = t0 + listen_s * 1000u;
    send_round(sd, &gw, ttl, local, ev_port, 0, 1);
    next_renew = now_ms() + ttl * 1000u / 2;
    while (running && now_ms() < end) {
        struct pollfd p[2] = { { sd, POLLIN, 0 }, { ev, POLLIN, 0 } };
        uint8_t buf[2048]; struct sockaddr_in from; socklen_t fl = sizeof from; ssize_t n;
        if (poll(p, 2, 100) > 0) {
            if (p[0].revents & POLLIN && (n = recvfrom(sd, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl)) > 0) handle_sd(buf, (size_t)n);
            fl = sizeof from;
            if (p[1].revents & POLLIN && (n = recvfrom(ev, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl)) > 0) {
                char src[16]; inet_ntop(AF_INET, &from.sin_addr, src, sizeof src); record_event(buf, (size_t)n, src, t0);
            }
        }
        if (now_ms() >= next_renew) { send_round(sd, &gw, ttl, local, ev_port, 1, 0); next_renew = now_ms() + ttl * 1000u / 2; }
    }
    send_round(sd, &gw, 0, local, ev_port, 1, 1);   /* StopSubscribe everything that was acked */
    {
        unsigned a = 0, na = 0, j;
        for (i = 0; i < n_svc; ++i) for (j = 0; j < n_eg; ++j) { if (acked[i][j] == 1) ++a; else if (acked[i][j] == 2) ++na; }
        printf("SUMMARY acked=%u nacked=%u flows=%u\n", a, na, n_flow);
        for (i = 0; i < n_flow; ++i) {
            unsigned k; printf("FLOW 0x%04X 0x%04X n=%u len=%u changing_bytes=", flows[i].svc, flows[i].meth, flows[i].n, flows[i].len);
            for (k = 0; k < 64 && k < flows[i].len; ++k) if (flows[i].seen_diff[k]) printf("%u,", k);
            printf(" first=");
            for (k = 0; k < 64 && k < flows[i].len; ++k) printf("%02x", flows[i].first[k]);
            printf("\n");
        }
    }
    close(sd); close(ev);
    return 0;
}
