/* doip-probe: a parked, read-only DoIP discovery and latency probe for the A90's internal gateway.
 *
 * Supra Live's binary proves the car's internal gateway speaks DoIP (ISO 13400) and even benchmarks
 * it (see A90-NBTEVO.md). diag_link now has a DIAG_DOIP transport, but its logical-address defaults
 * are marked "fill from capture" because the real addresses were never measured on this car. This
 * tool measures them. Run it ON THE HEAD UNIT with the car awake but STATIONARY (ignition on, not
 * moving). It is READ-ONLY: the only things it puts on the bus are a DoIP vehicle-identification
 * request (UDP 13400), a routing activation, and UDS ReadDataByIdentifier (0x22) reads. It never
 * writes, flashes, or clears anything. It is bounded: fixed iteration counts, short timeouts, and it
 * exits on its own (or on Ctrl-C).
 *
 * What it prints, and why each line matters:
 *   1. UDP vehicle identification -> every DoIP entity's source IP, logical address and VIN.
 *      The entity's logical address is the doip_ecu_base / gateway LA diag_link needs.
 *   2. Routing activation -> the gateway's entity logical address and the accept code. Confirms the
 *      tester source LA (default 0x0EFF) is accepted.
 *   3. Labelled 0x22 reads to candidate target LAs -> which target answers, and the SOURCE LA in the
 *      response (the ECU's real logical address, e.g. the DME). That source LA is what goes into
 *      diag_link's DoIP config once measured.
 *   4. HSFZ-vs-DoIP latency for the same read -> the numbers behind the car_second_hsfz /
 *      car_second_doip telemetry Supra Live exposes; tells us whether DoIP is worth switching to.
 *   5. Single-vs-batched read of the collector's nine DIDs, AND the raw batched response. The raw
 *      response finally shows each DID's true on-wire length on this car -- the "only the car settles
 *      it" length question the survey table flags -- which is the prerequisite for trusting batching.
 *
 * Build: make build/doip-probe. Usage:
 *   doip-probe [--doip-host IP] [--hsfz-host IP] [--target LA[,LA...]] [--bcast IP] [--iters N]
 * Defaults: discover the DoIP host over UDP (broadcast to 255.255.255.255 and 169.254.255.255),
 * HSFZ host auto (169.254.x via diag_hsfz_connect "auto"), target LAs = discovered gateway LA plus
 * 0x0010, iters = 20. Nothing here is specific to one car beyond those defaults.
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "diag_link.h"
#include "gauge_core.h"

#define DOIP_PORT 13400
#define TESTER_LA 0x0EFFu

/* The collector's nine channels, in dids.c order (see boost_deck_worker.c and A90-NBTEVO.md). */
static const unsigned COLLECTOR_DIDS[] =
    {0x4201,0x4205,0x5889,0x4402,0x580f,0x586f,0x56d7,0x4650,0x4300};
#define NDIDS ((unsigned)(sizeof COLLECTOR_DIDS / sizeof COLLECTOR_DIDS[0]))

static uint64_t now_ms(void) { return bd_mono_ms(); }

/* Plain blocking TCP connect (the probe does its own activation so it can print the entity LA, which
   diag_doip_connect hides). */
static int tcp_connect(const char *host, unsigned port) {
    struct sockaddr_in a; int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1) { close(fd); return -1; }
    if (connect(fd, (struct sockaddr*)&a, sizeof a)) { close(fd); return -1; }
    return fd;
}

/* ---- DoIP framing (inline, so the probe can see source LAs and acks diag_link hides). ---------- */
static unsigned put_hdr(unsigned char *o, unsigned type, unsigned n) {
    o[0]=0x02; o[1]=0xFD; o[2]=(unsigned char)(type>>8); o[3]=(unsigned char)type;
    o[4]=(unsigned char)(n>>24); o[5]=(unsigned char)(n>>16); o[6]=(unsigned char)(n>>8); o[7]=(unsigned char)n;
    return 8+n;
}

static int send_all(int fd, const unsigned char *b, unsigned n) {
    unsigned off = 0; ssize_t k;
    while (off < n) { k = send(fd, b+off, n-off, 0); if (k <= 0) return 0; off += (unsigned)k; }
    return 1;
}

/* Read one DoIP frame within deadline. 1 ok, 0 timeout/closed. */
static int recv_frame(int fd, unsigned *type, unsigned char *body, unsigned cap, unsigned *len, uint64_t deadline) {
    unsigned char h[8]; unsigned off = 0, n; ssize_t k; int ms;
    while (off < 8) {
        ms = (int)(deadline - now_ms()); if (ms < 0) return 0;
        { struct pollfd p = { fd, POLLIN, 0 }; if (poll(&p, 1, ms) <= 0) return 0; }
        k = recv(fd, h+off, 8-off, 0); if (k <= 0) return 0; off += (unsigned)k;
    }
    *type = ((unsigned)h[2]<<8)|h[3];
    n = ((unsigned)h[4]<<24)|((unsigned)h[5]<<16)|((unsigned)h[6]<<8)|h[7];
    if (n > cap) return 0;
    off = 0;
    while (off < n) {
        ms = (int)(deadline - now_ms()); if (ms < 0) return 0;
        { struct pollfd p = { fd, POLLIN, 0 }; if (poll(&p, 1, ms) <= 0) return 0; }
        k = recv(fd, body+off, n-off, 0); if (k <= 0) return 0; off += (unsigned)k;
    }
    *len = n;
    return 1;
}

/* Routing activation; prints the entity LA and code. Returns 1 on success (code 0x10). */
static int activate(int fd, unsigned tester) {
    unsigned char out[16], body[64]; unsigned type, len;
    uint64_t deadline = now_ms() + 2000;
    unsigned char p[7] = { (unsigned char)(tester>>8), (unsigned char)tester, 0x00, 0,0,0,0 };
    memcpy(out+8, p, 7);
    if (!send_all(fd, out, put_hdr(out, 0x0005, 7))) { printf("  routing activation: send failed\n"); return 0; }
    for (;;) {
        if (!recv_frame(fd, &type, body, sizeof body, &len, deadline)) { printf("  routing activation: no response\n"); return 0; }
        if (type == 0x0007) {   /* alive check request -> answer */
            unsigned char a[2] = { (unsigned char)(tester>>8), (unsigned char)tester };
            memcpy(out+8, a, 2); send_all(fd, out, put_hdr(out, 0x0008, 2)); continue;
        }
        if (type == 0x0006 && len >= 5) {
            unsigned entity = ((unsigned)body[2]<<8)|body[3];
            printf("  routing activation: entity LA 0x%04X, code 0x%02X %s\n",
                   entity, body[4], body[4]==0x10 ? "(accepted)" : "(DENIED)");
            return body[4] == 0x10;
        }
        if (type == 0x0000) { printf("  routing activation: generic header NACK\n"); return 0; }
    }
}

/* One 0x22 read over DoIP. Prints the responding source LA and raw payload. Returns ms, or -1. */
static long doip_read(int fd, unsigned target, unsigned tester, const unsigned char *uds, unsigned n,
                      int quiet) {
    unsigned char out[64], body[4096]; unsigned type, len; uint64_t t0, deadline;
    out[8]=(unsigned char)(tester>>8); out[9]=(unsigned char)tester;
    out[10]=(unsigned char)(target>>8); out[11]=(unsigned char)target;
    memcpy(out+12, uds, n);
    t0 = now_ms(); deadline = t0 + 800;
    if (!send_all(fd, out, put_hdr(out, 0x8001, 4+n))) return -1;
    for (;;) {
        if (!recv_frame(fd, &type, body, sizeof body, &len, deadline)) return -1;
        if (type == 0x0007) {
            unsigned char a[2] = { (unsigned char)(tester>>8), (unsigned char)tester };
            memcpy(out+8, a, 2); send_all(fd, out, put_hdr(out, 0x0008, 2)); continue;
        }
        if (type == 0x8002) continue;               /* positive ack */
        if (type == 0x8003) { if (!quiet) printf("    target 0x%04X: DoIP NACK 0x%02X\n",
                                                 target, len>=5?body[4]:0); return -1; }
        if (type != 0x8001 || len < 4) continue;
        { unsigned src = ((unsigned)body[0]<<8)|body[1]; long ms = (long)(now_ms() - t0); unsigned i;
          if (!quiet) {
              printf("    target 0x%04X answered from source LA 0x%04X in %ld ms, uds=", target, src, ms);
              for (i = 4; i < len && i < 4+24; ++i) printf("%02X", body[i]);
              printf("%s\n", len-4 > 24 ? "..." : "");
          }
          return ms; }
    }
}

/* ---- UDP vehicle identification. --------------------------------------------------------------- */
static unsigned udp_vehicle_id(const char *bcast, char gw_ip[16], unsigned *gw_la) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0); int on = 1; unsigned found = 0;
    struct sockaddr_in to; unsigned char req[8]; uint64_t deadline;
    if (fd < 0) return 0;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
    memset(&to, 0, sizeof to); to.sin_family = AF_INET; to.sin_port = htons(DOIP_PORT);
    if (inet_pton(AF_INET, bcast, &to.sin_addr) != 1) { close(fd); return 0; }
    put_hdr(req, 0x0001, 0);                         /* vehicle identification request */
    if (sendto(fd, req, 8, 0, (struct sockaddr*)&to, sizeof to) != 8) { close(fd); return 0; }
    printf("  UDP vehicle-ID to %s:%d ...\n", bcast, DOIP_PORT);
    deadline = now_ms() + 1500;
    for (;;) {
        unsigned char buf[128]; struct sockaddr_in from; socklen_t fl = sizeof from;
        int ms = (int)(deadline - now_ms()); ssize_t k; struct pollfd p = { fd, POLLIN, 0 };
        if (ms < 0 || poll(&p, 1, ms) <= 0) break;
        k = recvfrom(fd, buf, sizeof buf, 0, (struct sockaddr*)&from, &fl);
        if (k >= 8+17+2) {                           /* header + VIN(17) + LA(2) at least */
            char ip[16]; unsigned la = ((unsigned)buf[8+17]<<8)|buf[8+17+1]; int i;
            inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
            printf("    entity %s: LA 0x%04X, VIN ", ip, la);
            for (i = 8; i < 8+17; ++i) putchar(buf[i] >= 0x20 && buf[i] < 0x7f ? buf[i] : '.');
            putchar('\n');
            if (!found) { strncpy(gw_ip, ip, 16); gw_ip[15]=0; *gw_la = la; }
            found++;
        }
    }
    close(fd);
    return found;
}

static int parse_targets(const char *s, unsigned *out, int cap) {
    int n = 0; const char *p = s;
    while (*p && n < cap) { out[n++] = (unsigned)strtoul(p, 0, 0); p = strchr(p, ','); if (!p) break; ++p; }
    return n;
}

static void summarize(const char *label, const long *v, int n) {
    long mn = 0, mx = 0, sum = 0; int i, ok = 0;
    for (i = 0; i < n; ++i) if (v[i] >= 0) { if (!ok || v[i]<mn) mn=v[i]; if (!ok || v[i]>mx) mx=v[i]; sum+=v[i]; ok++; }
    if (!ok) { printf("  %-18s no successful reads\n", label); return; }
    printf("  %-18s min %ld ms, mean %ld ms, max %ld ms (%d/%d ok)\n", label, mn, sum/ok, mx, ok, n);
}

int main(int argc, char **argv) {
    const char *doip_host = 0, *hsfz_host = "auto", *bcasts[2] = { "255.255.255.255", "169.254.255.255" };
    unsigned targets[8]; int ntargets = 0, iters = 20, i, b;
    char gw_ip[16] = ""; unsigned gw_la = 0;
    int fd;
    static const unsigned char READ_4201[] = { 0x22, 0x42, 0x01 };

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--doip-host") && i+1 < argc) doip_host = argv[++i];
        else if (!strcmp(argv[i], "--hsfz-host") && i+1 < argc) hsfz_host = argv[++i];
        else if (!strcmp(argv[i], "--bcast") && i+1 < argc) { bcasts[0] = argv[++i]; bcasts[1] = 0; }
        else if (!strcmp(argv[i], "--target") && i+1 < argc) ntargets = parse_targets(argv[++i], targets, 8);
        else if (!strcmp(argv[i], "--iters") && i+1 < argc) iters = atoi(argv[++i]);
        else { fprintf(stderr, "usage: %s [--doip-host IP] [--hsfz-host IP] [--target LA[,LA]] [--bcast IP] [--iters N]\n", argv[0]); return 2; }
    }
    if (iters < 1) iters = 1;
    if (iters > 200) iters = 200;
    diag_link_signals();
    setvbuf(stdout, 0, _IONBF, 0);

    printf("== DoIP probe (read-only, parked) ==\n");

    /* 1. Discover DoIP entities over UDP, unless a host was given. */
    printf("[1] UDP vehicle identification\n");
    for (b = 0; b < 2 && bcasts[b] && !doip_host; ++b)
        if (udp_vehicle_id(bcasts[b], gw_ip, &gw_la) && gw_ip[0]) doip_host = gw_ip;
    if (!doip_host) {
        printf("  no DoIP entity answered UDP discovery; pass --doip-host IP to probe directly.\n");
        printf("  (the internal gateway may not answer broadcast vehicle-ID; try the HSFZ gateway IP.)\n");
        return 1;
    }
    printf("  using DoIP host %s\n", doip_host);
    if (!ntargets) { targets[0] = gw_la ? gw_la : 0x0010; targets[1] = 0x0010; ntargets = (targets[0]==0x0010)?1:2; }

    /* 2. TCP connect + routing activation (prints the entity LA). */
    printf("[2] routing activation on %s:%d (tester LA 0x%04X)\n", doip_host, DOIP_PORT, TESTER_LA);
    fd = tcp_connect(doip_host, DOIP_PORT);
    if (fd < 0) { printf("  TCP connect failed -- is the DoIP server up on this host?\n"); return 1; }
    if (!activate(fd, TESTER_LA)) { close(fd); return 1; }

    /* 3. Labelled reads to candidate target LAs: find which answers and its source LA. */
    printf("[3] UDS 0x22 F190 (VIN) and 0x22 4201 (ambient) to candidate targets\n");
    for (i = 0; i < ntargets && diag_running; ++i) {
        static const unsigned char F190[] = { 0x22, 0xF1, 0x90 };
        doip_read(fd, targets[i], TESTER_LA, F190, 3, 0);
        doip_read(fd, targets[i], TESTER_LA, READ_4201, 3, 0);
    }

    /* 4. HSFZ vs DoIP latency for the ambient read. */
    printf("[4] latency: ambient (0x4201) x%d\n", iters);
    {
        long *dv = calloc((size_t)iters, sizeof *dv), *hv = calloc((size_t)iters, sizeof *hv);
        unsigned target = targets[0];
        int hfd = diag_hsfz_connect(hsfz_host, 6801);
        for (i = 0; i < iters && diag_running; ++i) dv[i] = doip_read(fd, target, TESTER_LA, READ_4201, 3, 1);
        summarize("DoIP", dv, iters);
        if (hfd >= 0) {
            unsigned char reply[64]; unsigned neg; static const unsigned char PFX[] = { 0x62, 0x42, 0x01 };
            for (i = 0; i < iters && diag_running; ++i) {
                uint64_t t0 = now_ms();
                int n = diag_hsfz_exchange(hfd, 0x12, READ_4201, 3, PFX, 3, reply, sizeof reply, 800, &neg);
                hv[i] = n > 0 ? (long)(now_ms() - t0) : -1;
            }
            summarize("HSFZ", hv, iters);
            close(hfd);
        } else printf("  HSFZ host %s unreachable; DoIP-only run.\n", hsfz_host);
        free(dv); free(hv);
    }

    /* 5. Single vs batched read of the nine collector DIDs, plus the raw batched response. */
    printf("[5] collector DIDs: %u single reads vs one batched 0x22\n", NDIDS);
    {
        unsigned target = targets[0], j;
        uint64_t t0;
        /* single */
        t0 = now_ms();
        for (j = 0; j < NDIDS && diag_running; ++j) {
            unsigned char uds[3] = { 0x22, (unsigned char)(COLLECTOR_DIDS[j]>>8), (unsigned char)COLLECTOR_DIDS[j] };
            doip_read(fd, target, TESTER_LA, uds, 3, 1);
        }
        printf("  %u single reads: %ld ms total\n", NDIDS, (long)(now_ms() - t0));
        /* batched: 0x22 then all DIDs */
        {
            unsigned char out[64], body[4096]; unsigned type, len, m = 0; uint64_t deadline;
            unsigned char uds[1 + 2*16]; unsigned un = 0;
            uds[un++] = 0x22;
            for (j = 0; j < NDIDS; ++j) { uds[un++] = (unsigned char)(COLLECTOR_DIDS[j]>>8); uds[un++] = (unsigned char)COLLECTOR_DIDS[j]; }
            out[8]=(unsigned char)(TESTER_LA>>8); out[9]=(unsigned char)TESTER_LA;
            out[10]=(unsigned char)(target>>8); out[11]=(unsigned char)target;
            memcpy(out+12, uds, un);
            t0 = now_ms(); deadline = t0 + 1500;
            if (send_all(fd, out, put_hdr(out, 0x8001, 4+un))) {
                for (;;) {
                    if (!recv_frame(fd, &type, body, sizeof body, &len, deadline)) { printf("  batched: no response (gateway may not allow multi-DID)\n"); break; }
                    if (type == 0x8002) continue;
                    if (type == 0x8003) { printf("  batched: NACK 0x%02X (multi-DID not accepted on this LA)\n", len>=5?body[4]:0); break; }
                    if (type != 0x8001 || len < 4) continue;
                    printf("  batched: %ld ms, %u response bytes. RAW (shows each DID's true length):\n    ", (long)(now_ms()-t0), len-4);
                    for (m = 4; m < len; ++m) { printf("%02X", body[m]); if ((m-3)%2==0) putchar(' '); }
                    putchar('\n');
                    printf("  -> split this by hand against the DID order above to confirm per-DID widths before enabling --batch.\n");
                    break;
                }
            }
        }
    }

    printf("== probe done ==\n");
    return 0;
}
