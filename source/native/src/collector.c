#define _POSIX_C_SOURCE 200809L
#include "gauge_core.h"
#include "diagnostic_lease.h"
#include "diag_link.h"
#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* Transmission oil temp. The A90 answers it from the DME, not the EGS. */
#define DID_TRANS 0x4650u

/* Exhaust flap open position. The 340i routine writes 0x14FE; this car's valve did not
   move for it and took 0x03E8, which it then held. 0x2328 stays the closed position. */
#ifndef FLAP_OPEN_VALUE
#define FLAP_OPEN_VALUE 0x03E8u
#endif

static unsigned number(const char *s, unsigned lo, unsigned hi) {
    char *end; unsigned long n = strtoul(s, &end, 10);
    if (!*s || *end || n < lo || n > hi) { fprintf(stderr, "Invalid number: %s\n", s); exit(2); }
    return (unsigned)n;
}

#if defined(ENGINE_CODES_ONLY) || defined(MHD_MAPS_ONLY) || defined(EXHAUST_FLAP_ONLY)
#include <fcntl.h>

/* The result is out: end the plugin's pipe now, before the link's bounded close. */
static void result_done(void) {
    int null;
    fflush(stdout);
    null = open("/dev/null", O_WRONLY);
    if (null >= 0) { dup2(null, 1); close(null); }
}
#endif

#if defined(BM3_ONLY) || defined(XDRIVE_ONLY)
#ifdef BM3_ONLY
typedef struct diag_link *control_link;
static int exchange(control_link link, unsigned ecu, const unsigned char *uds, unsigned uds_size,
                    const unsigned char *prefix, unsigned prefix_size,
                    unsigned char *reply, unsigned reply_size, unsigned timeout_ms,
                    unsigned *negative) {
    return diag_link_request(link, ecu, uds, uds_size, prefix, prefix_size, reply, reply_size,
                             timeout_ms, negative);
}
#else
/* The shared MOST tunnel cannot address DSC, EGS or the transfer case. */
static void stop(int sig) { (void)sig; diag_running = 0; }
static int connect_gw(const char *host, unsigned port) { return diag_hsfz_connect(host, port); }
static int exchange(int fd, unsigned ecu, const unsigned char *uds, unsigned uds_size,
                    const unsigned char *prefix, unsigned prefix_size,
                    unsigned char *reply, unsigned reply_size, unsigned timeout_ms,
                    unsigned *negative) {
    return diag_hsfz_exchange(fd, ecu, uds, uds_size, prefix, prefix_size, reply, reply_size,
                              timeout_ms, negative);
}
#endif
#include <ctype.h>
#include "controls.c"
#elif defined(ENGINE_CODES_ONLY)
#include "most/most_link.h"

static void fault_codes(struct diag_link *link, int clear) {
    /* Fault, pending, confirmed, failed since clear, or warning requested.
     * Bits 0x10 and 0x40 only report incomplete tests. */
    enum { fault_status = 0xaf };
    const unsigned char read_request[]={0x19,0x02,fault_status}, read_reply[]={0x59,0x02};
    const unsigned char clear_request[]={0x14,0xff,0xff,0xff}, clear_reply[]={0x54};
    unsigned char reply[4094];
    unsigned negative;
    unsigned supported_fault_status;
    int n, i, count=0, shown=0, full;
    if (!diag_link_up(link)) { puts("Diagnostic gateway unavailable"); return; }
    if (clear) {
        n=diag_link_request(link,0x12,clear_request,4,clear_reply,1,reply,sizeof reply,8000,&negative);
        // Retry a clear only after a session-related refusal and a positive session reply.
        if (n==-2 && (negative==0x22 || negative==0x31 || negative==0x7e || negative==0x7f)) {
            const unsigned char extended[]={0x10,0x03}, extended_reply[]={0x50,0x03};
            const unsigned char normal[]={0x10,0x01}, normal_reply[]={0x50,0x01};
            unsigned session_nrc;
            if (diag_link_request(link,0x12,extended,2,extended_reply,2,reply,sizeof reply,2000,&session_nrc)>=2) {
                n=diag_link_request(link,0x12,clear_request,4,clear_reply,1,reply,sizeof reply,8000,&negative);
                diag_link_request(link,0x12,normal,2,normal_reply,2,reply,sizeof reply,2000,&session_nrc);
            }
        }
        if (n!=1) {
            if (n==-2 && (negative==0x22 || negative==0x83 || negative==0x88))
                printf("Clear refused (NRC %02X). Try ignition on, engine off.\n",negative);
            else if (n==-2) printf("Clear rejected (NRC %02X)\n",negative);
            else puts("Clear result unknown: read codes again");
            return;
        }
    }
    n=diag_link_request(link,0x12,read_request,3,read_reply,2,reply,sizeof reply,1800,&negative);
    if (n==-2) { printf("Read rejected (NRC %02X)\n",negative); return; }
    full = diag_link_on_most(link) && n==MOST_INNER_MAX;   /* the tunnel reply filled its cap */
    if (full) n-=(n-3)%4;   /* it may end mid-record */
    if (n<3 || (n-3)%4!=0) { puts(clear ? "Clear acknowledged; recheck unavailable" : "No valid code response"); return; }
    supported_fault_status=reply[2] & fault_status;
    for (i=3;i<n;i+=4)
        if (reply[i+3] & supported_fault_status) ++count;
    printf("Engine: %d %s%s\n",count,
           count==1 ? "code" : "codes",clear ? " after clear" : "");
    for (i=3;i<n && shown<128;i+=4) {
        if (!(reply[i+3] & supported_fault_status)) continue;
        printf("%02X%02X%02X  status %02X\n",reply[i],reply[i+1],reply[i+2],reply[i+3]);
        ++shown;
    }
    if (count>128) puts("More codes returned; first 128 shown");
    if (full) puts("More codes may exist");
}

int main(int argc, char **argv) {
    const char *host=0;
    unsigned port=6801;
    int mode=0, transport=DIAG_AUTO, i;
    struct diag_link link;
    struct diag_link_cfg cfg;
    for (i=1;i<argc;++i) {
        if (!strcmp(argv[i],"--host") && i+1<argc && !host) host=argv[++i];
        else if (!strcmp(argv[i],"--port") && i+1<argc) port=number(argv[++i],1,65535);
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"auto")) ++i;
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"hsfz")) { transport=DIAG_HSFZ; ++i; }
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"most")) { transport=DIAG_MOST; ++i; }
        else if (!strcmp(argv[i],"--codes") && !mode) mode=1;
        else if (!strcmp(argv[i],"--clear") && !mode) mode=2;
        else break;
    }
    if (i!=argc || !mode || (transport==DIAG_HSFZ && !host)) {
        fprintf(stderr,"Usage: %s [--host IPv4] [--transport auto|hsfz|most] [--port 6801] (--codes | --clear)\n",argv[0]);
        return 2;
    }
    diag_link_signals();
    memset(&cfg,0,sizeof cfg);
    cfg.host=host; cfg.port=port; cfg.transport=transport; cfg.kind=DIAG_ONESHOT; cfg.dsi_name="enginecodes";
    diag_link_init(&link,&cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        puts(errno==EADDRINUSE ? "Diagnostics busy. Wait a moment and try again."
                               : "Could not reserve the diagnostics connection");
        return 0;
    }
    fault_codes(&link,mode==2);
    result_done();
    diag_link_close(&link);
    return 0;
}
#elif defined(EXHAUST_FLAP_ONLY)
int main(int argc, char **argv) {
    const char *host = 0;
    unsigned port = 6801, mode = 3, negative;
    int i, n, transport = DIAG_AUTO;
    struct diag_link link;
    struct diag_link_cfg cfg;
    static const unsigned char requests[][6] = {
        {0x2f, 0x60, 0xfd, 0},
        {0x2f, 0x60, 0xfd, 3, (unsigned char)(FLAP_OPEN_VALUE>>8), (unsigned char)(FLAP_OPEN_VALUE&0xff)},
        {0x2f, 0x60, 0xfd, 3, 0x23, 0x28}
    };
    static const char *labels[] = {"Exhaust auto", "Exhaust open", "Exhaust closed"};
    const unsigned char prefix[] = {0x6f, 0x60, 0xfd};
    unsigned char reply[64];

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--host") && i+1 < argc && !host) host = argv[++i];
        else if (!strcmp(argv[i], "--port") && i+1 < argc) port = number(argv[++i], 1, 65535);
        else if (!strcmp(argv[i], "--flap") && i+1 < argc && mode == 3) mode = number(argv[++i], 0, 2);
        else if (!strcmp(argv[i], "--transport") && i+1 < argc && !strcmp(argv[i+1], "auto")) ++i;
        else if (!strcmp(argv[i], "--transport") && i+1 < argc && !strcmp(argv[i+1], "hsfz")) {
            transport = DIAG_HSFZ; ++i;
        } else if (!strcmp(argv[i], "--transport") && i+1 < argc && !strcmp(argv[i+1], "most")) {
            transport = DIAG_MOST; ++i;
        } else return 2;
    }
    if (mode == 3 || (!host && transport == DIAG_HSFZ)) return 2;
    diag_link_signals();
    memset(&cfg, 0, sizeof cfg);
    cfg.host = host;
    cfg.port = port;
    cfg.transport = transport;
    cfg.kind = DIAG_ONESHOT;
    cfg.dsi_name = "exhaustflap";
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        puts("Diagnostics busy. Wait a moment and try again.");
        return 0;
    }
    if (diag_link_up(&link)) {
        n = diag_link_request(&link, 0x12, requests[mode], mode ? 6u : 4u,
                              prefix, sizeof prefix, reply, sizeof reply, 1600, &negative);
        if (n >= 3) printf("Confirmed: %s\n", labels[mode]);
        else if (n == -2) printf("%s refused by DME (NRC %02X)\n", labels[mode], negative);
        else printf("%s: no DME reply\n", labels[mode]);
    } else puts("Diagnostic gateway unavailable");
    result_done();
    diag_link_close(&link);
    return 0;
}
#elif defined(MHD_MAPS_ONLY)
int main(int argc, char **argv) {
    const char *host=0;
    unsigned port=6801, function=0, value=0, negative;
    int n, i, transport=DIAG_AUTO;
    struct diag_link link;
    struct diag_link_cfg cfg;
    unsigned char request[]={0x2f,0,0}, prefix[]={0x6f,0,0}, reply[16];
    const char *label = 0;
#ifdef PERF_LAB
    const char *flap[] = {"Exhaust OEM", "Exhaust open", "Exhaust closed"};
#endif
    for (i=1;i<argc;++i) {
        if (!strcmp(argv[i],"--host") && i+1<argc && !host) host=argv[++i];
        else if (!strcmp(argv[i],"--port") && i+1<argc) port=number(argv[++i],1,65535);
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"auto")) ++i;
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"hsfz")) { transport=DIAG_HSFZ; ++i; }
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"most")) { transport=DIAG_MOST; ++i; }
        else if (!strcmp(argv[i],"--map") && i+1<argc && !function) {
            function=1; value=number(argv[++i],1,4)-1;
        }
#ifdef PERF_LAB
        else if (!strcmp(argv[i],"--flap") && i+1<argc && !function) {
            function=2; value=number(argv[++i],0,2); label=flap[value];
        } else if (!strcmp(argv[i],"--cooling") && i+1<argc && !function) {
            function=3; value=number(argv[++i],0,1); label=value?"Max Cooling on":"Max Cooling off";
        }
#endif
        else return 2;
    }
    if (!function || (transport==DIAG_HSFZ && !host)) return 2;
    diag_link_signals();
    memset(&cfg,0,sizeof cfg);
    cfg.host=host; cfg.port=port; cfg.transport=transport; cfg.kind=DIAG_ONESHOT; cfg.dsi_name="mhdmaps";
    diag_link_init(&link,&cfg);
    if (!diag_link_reserve_oneshot(&link)) { puts("Diagnostics busy. Wait a moment and try again."); return 0; }
    if (!diag_link_up(&link)) {
        puts("Diagnostic gateway unavailable");
        result_done();
        diag_link_close(&link);
        return 0;
    }
    /* MHD+ live controls documented in idrive7-apps at 9f0f68a.
       The matching echo acknowledges the request. */
#ifdef PERF_LAB
    if (function==3 && value) {
        const unsigned char rpm[]={0x01,0x0c}, rpm_reply[]={0x41,0x0c};
        n=diag_link_request(&link,0x12,rpm,sizeof rpm,rpm_reply,sizeof rpm_reply,reply,sizeof reply,500,&negative);
        if (n!=4 || (((unsigned)reply[2]<<8)|reply[3])<=2000 ||
            (((unsigned)reply[2]<<8)|reply[3])>40000) {
            puts("Start the engine first. Max Cooling ON needs live RPM.");
            result_done();
            diag_link_close(&link);
            return 0;
        }
    }
#endif
    request[1]=prefix[1]=(unsigned char)function;
    request[2]=prefix[2]=(unsigned char)value;
    n=diag_link_request(&link,0x12,request,sizeof request,prefix,sizeof prefix,reply,sizeof reply,1600,&negative);
    if (label) {
        if (n>=3) printf("Accepted by DME: %s\n",label);
        else if (n==-2) printf("%s refused by DME (NRC %02X)\n",label,negative);
        else printf("%s: no matching DME reply\n",label);
    } else if (n>=3) printf("Accepted by DME: Map %u\n",value+1);
    else if (n==-2) printf("Map %u refused by DME (NRC %02X)\n",value+1,negative);
    else puts("Map result unknown. Check Current Map in MHD.");
    result_done();
    diag_link_close(&link);
    return 0;
}
#elif defined(SHIFT_DECK_ONLY)
#include "drive_frame.h"

/* The raw PID value, -1 when the ECU refused it. Returns 0 read, -1 link lost, -3 skip this frame. */
static int read_live_pid(struct diag_link *link, unsigned char pid, int width, int *value) {
    unsigned char req[]={0x01,pid}, prefix[]={0x41,pid}, reply[4];
    unsigned negative;
    int n=diag_link_request(link,0x12,req,sizeof req,prefix,sizeof prefix,reply,sizeof reply,250,&negative);
    *value=-1;
    if (n==-1 || n==-3) return n;
    if (n==width+2) *value=width==1 ? reply[2] : ((unsigned)reply[2]*256+reply[3])/4;
    return 0;
}

int main(int argc, char **argv) {
    struct diag_link_cfg cfg={0,6801,DIAG_AUTO,DIAG_LOOP,"shiftdeck",1};
    struct diag_link link;
    unsigned udp_port=DRIVE_PORT, cycles=0, count=0;
    pid_t parent=getppid();
    struct sockaddr_in dest;
    int sock, i, lost, speed_only=0;
#ifdef NATIVE_FAST
    uint64_t speed_due=0;
    int last_speed=-1;
#endif
    for (i=1;i<argc;++i) {
        if (!strcmp(argv[i],"--host") && i+1<argc && !cfg.host) cfg.host=argv[++i];
        else if (!strcmp(argv[i],"--port") && i+1<argc) cfg.port=number(argv[++i],1,65535);
        else if (!strcmp(argv[i],"--speed-only")) speed_only=1;
        else if (!strcmp(argv[i],"--udp-port") && i+1<argc) udp_port=number(argv[++i],1,65535);
        else if (!strcmp(argv[i],"--cycles") && i+1<argc) cycles=number(argv[++i],1,1000);
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"auto")) ++i;
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"hsfz")) { cfg.transport=DIAG_HSFZ; ++i; }
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"most")) { cfg.transport=DIAG_MOST; ++i; }
        else return 2;
    }
    if ((!cfg.host && cfg.transport==DIAG_HSFZ) || parent<=1) return 2;
    diag_link_signals();
    diag_link_init(&link,&cfg);
    sock=socket(AF_INET,SOCK_DGRAM,0);
    if (sock<0) return 1;
    memset(&dest,0,sizeof dest);
    dest.sin_family=AF_INET;
    dest.sin_port=htons((uint16_t)udp_port);
    inet_pton(AF_INET,"127.0.0.1",&dest.sin_addr);
    while (diag_running && getppid()==parent && (!cycles || count<cycles) && !diag_link_lost(&link)) {
        struct drive_frame f;
        int rpm=-1,kph=-1,rc;
        uint64_t start=bd_mono_ms(), elapsed;
        int up=diag_link_up(&link);
        if (up) {
            if (speed_only) {
                rc=read_live_pid(&link,0x0d,1,&kph);
            } else {
                rc=read_live_pid(&link,0x0c,2,&rpm);
#ifdef NATIVE_FAST
                if (!rc && start>=speed_due) {
                    rc=read_live_pid(&link,0x0d,1,&last_speed);
                    speed_due=start+65;
                }
                kph=last_speed;
#else
                if (!rc) rc=read_live_pid(&link,0x0d,1,&kph);
#endif
            }
            if (rc==-1) diag_link_drop(&link);
            else if (!rc) {
                f.sampled_ms=bd_mono_ms();
                f.rpm=rpm;
                f.kph=kph;
                if (sendto(sock,&f,sizeof f,0,(struct sockaddr *)&dest,sizeof dest)!=(ssize_t)sizeof f) break;
                diag_link_should_yield(&link,f.sampled_ms);
            }
        }
        diag_link_tick(&link);
        ++count;
        elapsed=bd_mono_ms()-start;
#ifdef NATIVE_FAST
        if (diag_running) poll(0,0,!up ? 25 : elapsed<20 ? (int)(20-elapsed) : 2);
#else
        if (diag_running) poll(0,0,elapsed<70 ? (int)(70-elapsed) : 10);
#endif
    }
    lost=diag_link_lost(&link);
    diag_link_close(&link);
    close(sock);
    return lost ? 1 : 0;
}
#else
#include "most/dsi_client.h"
#include "most/most_link.h"

static int trace_reads = 0;
static int ring_dump = 0;
static const char *mfn_spec = 0;
static const char *scan_spec = 0;
static const char *dump_spec = 0;
static const char *strings_spec = 0;
static const char *didscan_spec = 0;
static int ecu_scan = 0;
static const char *listen_spec = 0;

/* --listen FB.INST[:SECONDS] -- register for a block and send nothing at all, printing
   whatever it pushes. FBlock 05.00 pushed ~9.5 reports/s unprompted with the dongle
   fitted, so a block that carries vehicle data should show itself without being asked.
   Nothing is requested here, so there is nothing for the gateway to refuse. */
static int run_listen(const char *spec)
{
    unsigned fb, inst, secs = 10;
    int seen;
    if (sscanf(spec, "%x.%x:%u", &fb, &inst, &secs) < 2 || fb > 0xFF || inst > 0xFF) {
        fprintf(stderr, "Usage: --listen FB.INST[:SECONDS]   e.g. 05.00:15\n");
        return 2;
    }
    if (secs < 1) secs = 1;
    if (secs > 45) secs = 45;          /* alarm() bounds a MOST loop at 60 s */
    most_set_target((unsigned char)fb, (unsigned char)inst);
    if (most_open(4000) != MOST_UP) { fprintf(stderr, "MOST open failed (no target for %02X.%02X?)\n", fb, inst); return 1; }
    fprintf(stderr, "[listen] %02X.%02X for %us, sending nothing\n", fb, inst, secs);
    seen = most_listen(secs * 1000);
    fprintf(stderr, "[listen] %02X.%02X reports=%d\n", fb, inst, seen);
    most_close();
    return 0;
}

/* --scan FB.INST: ask the block for its function list (FktID 0x000), then Get every
   function it advertises, in one session. The ring answers these without the gateway
   crossing the UDS tunnel needs, so this is cheap where a DID read is not; and using the
   block's own list beats guessing which FktIDs exist. */
static int run_scan(const char *spec)
{
    unsigned fb, inst, i, count;
    unsigned char list[512];
    size_t list_len = 0;
    unsigned ids[340];
    if (sscanf(spec, "%x.%x", &fb, &inst) != 2 || fb > 0xFF || inst > 0xFF) {
        fprintf(stderr, "Usage: --scan FB.INST   e.g. 05.00\n");
        return 2;
    }
    most_set_target((unsigned char)fb, (unsigned char)inst);
    if (most_open(4000) != MOST_UP) { fprintf(stderr, "MOST open failed (no target for %02X.%02X?)\n", fb, inst); return 1; }
    if (most_probe_fn((unsigned char)fb, (unsigned char)inst, 0x000, 1, 0, 0, 3000,
                      list, sizeof list, &list_len) <= 0 || list_len < 2) {
        fprintf(stderr, "[scan] %02X.%02X did not answer FktID 000\n", fb, inst);
        most_close();
        return 1;
    }
    /* 12-bit ids, packed, zero-nibble padded to a byte boundary. */
    count = (unsigned)(list_len * 2) / 3;
    if (count > sizeof ids / sizeof ids[0]) count = sizeof ids / sizeof ids[0];
    for (i = 0; i < count; i++) {
        unsigned nib0 = (i * 3 + 0) & 1 ? (list[(i * 3 + 0) / 2] & 0x0F) : (list[(i * 3 + 0) / 2] >> 4);
        unsigned nib1 = (i * 3 + 1) & 1 ? (list[(i * 3 + 1) / 2] & 0x0F) : (list[(i * 3 + 1) / 2] >> 4);
        unsigned nib2 = (i * 3 + 2) & 1 ? (list[(i * 3 + 2) / 2] & 0x0F) : (list[(i * 3 + 2) / 2] >> 4);
        ids[i] = (nib0 << 8) | (nib1 << 4) | nib2;
    }
    fprintf(stderr, "[scan] %02X.%02X advertises %u functions\n", fb, inst, count);
    for (i = 0; i < count; i++) {
        if (ids[i] == 0x000) continue;                 /* already have it */
        fprintf(stderr, "[scan] fkt=%03X ", ids[i]);
        if (most_probe_fn((unsigned char)fb, (unsigned char)inst, (unsigned short)ids[i], 1,
                          0, 0, 350, 0, 0, 0) <= 0)
            fprintf(stderr, "(silent)\n");
        if (!diag_running) break;
    }
    most_close();
    return 0;
}

/* --mfn FB.INST.FKT.OP[:hexpayload] -- one arbitrary MOST function call, printing whatever
   comes back. FBlocks on the ring answer without the gateway crossing the UDS tunnel needs,
   so this is the tool for finding a channel the OBD dongle cannot contend with. */
static int run_mfn(const char *spec)
{
    unsigned fb, inst, fkt, op;
    unsigned char payload[64];
    size_t n = 0;
    const char *colon = strchr(spec, ':');
    int seen;
    if (sscanf(spec, "%x.%x.%x.%x", &fb, &inst, &fkt, &op) != 4 ||
        fb > 0xFF || inst > 0xFF || fkt > 0xFFF || op > 0xF) {
        fprintf(stderr, "Usage: --mfn FB.INST.FKT.OP[:hexpayload]  e.g. 06.F0.000.1\n");
        return 2;
    }
    if (colon) {
        const char *h = colon + 1;
        while (h[0] && h[1] && n < sizeof payload) {
            unsigned b;
            if (sscanf(h, "%2x", &b) != 1) { fprintf(stderr, "bad hex payload\n"); return 2; }
            payload[n++] = (unsigned char)b;
            h += 2;
        }
    }
    /* Register for the block we are about to address, not the tunnel's. */
    most_set_target((unsigned char)fb, (unsigned char)inst);
    if (most_open(4000) != MOST_UP) { fprintf(stderr, "MOST open failed (no target for %02X.%02X?)\n", fb, inst); return 1; }
    fprintf(stderr, "[probe] sending fblock=%02X inst=%02X fkt=%03X op=%X len=%u\n",
            fb, inst, fkt, op, (unsigned)n);
    seen = most_probe_fn((unsigned char)fb, (unsigned char)inst, (unsigned short)fkt,
                         (unsigned char)op, n ? payload : 0, n, 3000, 0, 0, 0);
    fprintf(stderr, "[probe] reports=%d\n", seen);
    most_close();
    return seen > 0 ? 0 : 1;
}
static void pause_ms(int ms) { while (diag_running && poll(0, 0, ms) < 0 && errno == EINTR) {} }

static int decode_reply(unsigned ecu, unsigned did, const unsigned char *reply, int n, double *value) {
    int decoded=bd_decode_did(did,reply+3,(size_t)n-3,value);
    int i;
    if (trace_reads) {
        fprintf(stderr,"RAW mono_ms=%llu ecu=%02X did=%04X payload=",
                (unsigned long long)bd_mono_ms(),ecu,did);
        for (i=3;i<n;++i) fprintf(stderr,"%02X",reply[i]);
        if (decoded) fprintf(stderr," decoded=%.6f\n",*value);
        else fprintf(stderr," unavailable%s\n",did==0x4a49 && n==5 &&
                     reply[3]==255 && reply[4]==255 ?
                     " reason=ambiguous-FFFF" : " reason=invalid-or-out-of-range");
    }
    return decoded;
}

/* 1 decoded, 0 unavailable or refused, -1 link lost, -3 this read failed but the link is kept. */
static int read_did(struct diag_link *link, unsigned ecu, unsigned did, double *value) {
    unsigned char request[]={0x22,(unsigned char)(did>>8),(unsigned char)did};
    unsigned char prefix[]={0x62,request[1],request[2]};
    unsigned char reply[4094];
    unsigned negative;
    int n=diag_link_request(link,ecu,request,3,prefix,3,reply,
                            diag_link_on_most(link) ? 64 : sizeof reply,500,&negative);
    if (n==-2) {
        fprintf(stderr,"ECU %02X DID %04X NRC %02X\n",ecu,did,negative);
        return 0;
    }
    if (n==-3) return -3;
    if (n<0) return -1;
    return decode_reply(ecu,did,reply,n,value);
}

/* Every diagnostic read in this project has gone to one ECU, the DME at 0x12, because that is
   all the MOST tunnel will carry. HSFZ has no such limit -- the target is a byte in the frame --
   so the rest of the car has never been asked anything. Tyre pressure lives in the RDC module,
   which is not the DME, which is why neither the ring nor CDS has it.

   --ecu-scan finds who answers. An ECU that refuses with an NRC has still answered: it exists.
   Only silence means absent. */
static int run_ecu_scan(void)
{
    struct diag_link link;
    struct diag_link_cfg cfg;
    unsigned ecu, found = 0;
    diag_link_signals();
    memset(&cfg, 0, sizeof cfg);
    cfg.port = 6801;                  /* host unset: diag_link discovers the DIAGADR10 gateway */
    cfg.transport = DIAG_HSFZ;        /* MOST only ever reaches the DME */
    cfg.kind = DIAG_ONESHOT;
    cfg.dsi_name = "boostdeck";
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        fprintf(stderr, "diagnostics busy; close the gauge app and retry\n");
        return 1;
    }
    fprintf(stderr, "ECUSCAN start (HSFZ, gateway by discovery)\n");
    for (ecu = 0; ecu <= 0xFF && diag_running; ++ecu) {
        unsigned char request[] = {0x22, 0xF1, 0x90};     /* VIN: almost universally served */
        unsigned char prefix[] = {0x62, 0xF1, 0x90};
        unsigned char reply[512];
        unsigned negative = 0;
        int n = diag_link_request(&link, ecu, request, 3, prefix, 3, reply, sizeof reply,
                                  300, &negative);
        if (n == -2) {
            fprintf(stderr, "ECU %02X present (refused, NRC %02X)\n", ecu, negative);
            ++found;
        } else if (n >= 0) {
            int i;
            fprintf(stderr, "ECU %02X present, VIN=", ecu);
            for (i = 3; i < n; ++i)
                fputc(reply[i] >= 0x20 && reply[i] < 0x7F ? reply[i] : '.', stderr);
            fputc('\n', stderr);
            ++found;
        }
    }
    fprintf(stderr, "ECUSCAN done, %u present\n", found);
    diag_link_close(&link);
    return 0;
}

/* --did-scan ECU:LO-HI -- every DID in a range off one ECU, raw, timestamped. Nothing is
   decoded here: the DME's scaling does not apply to another module, so the payloads go back
   whole and the correlation happens offline against values read off the car's own screen. */
static int run_did_scan(const char *spec)
{
    struct diag_link link;
    struct diag_link_cfg cfg;
    unsigned ecu, lo, hi, did, answered = 0;
    if (sscanf(spec, "%x:%x-%x", &ecu, &lo, &hi) != 3 || ecu > 0xFF || lo > 0xFFFF ||
        hi > 0xFFFF || hi < lo) {
        fprintf(stderr, "Usage: --did-scan ECU:LO-HI   e.g. 33:4000-4FFF\n");
        return 2;
    }
    diag_link_signals();
    memset(&cfg, 0, sizeof cfg);
    cfg.port = 6801;
    cfg.transport = DIAG_HSFZ;
    cfg.kind = DIAG_ONESHOT;
    cfg.dsi_name = "boostdeck";
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        fprintf(stderr, "diagnostics busy; close the gauge app and retry\n");
        return 1;
    }
    fprintf(stderr, "DIDSCAN ecu=%02X range=%04X-%04X\n", ecu, lo, hi);
    for (did = lo; did <= hi && diag_running; ++did) {
        unsigned char request[] = {0x22, (unsigned char)(did >> 8), (unsigned char)did};
        unsigned char prefix[] = {0x62, request[1], request[2]};
        unsigned char reply[512];
        unsigned negative = 0;
        int n = diag_link_request(&link, ecu, request, 3, prefix, 3, reply, sizeof reply,
                                  200, &negative);
        if (n >= 3) {
            int i;
            ++answered;
            fprintf(stderr, "DIDR t=%llu ecu=%02X did=%04X raw=",
                    (unsigned long long)bd_mono_ms(), ecu, did);
            for (i = 3; i < n; ++i) fprintf(stderr, "%02x", reply[i]);
            fputc('\n', stderr);
        }
    }
    fprintf(stderr, "DIDSCAN done, %u answered\n", answered);
    diag_link_close(&link);
    return 0;
}

/* --dump-ring [SECS] -- every FBlock on the ring plus the DIDs the gauges already decode, in one
   process on one clock. An FBlock only answers the holder of its key, so this retargets its way
   around the registry instead of opening a link per block, and drops back to the UDS tunnel every
   few blocks to re-read the DIDs. The temperatures we are hunting move slowly, so a DID reading
   taken near an unknown payload in time is what pins that payload to a value offline. Read-only:
   FktID 000 and Get, nothing else. Everything goes to stderr, where most_probe_fn already prints,
   so one redirect captures the whole run in order. */
#define DUMP_IDS_MAX 340
#define DUMP_REG_MAX 256

static const unsigned dump_dids[] = {0x4201,0x4205,0x5889,0x4402,0x580f,0x4650,0x56d7,0x586f,0x4300};

/* One sweep of those DIDs through the tunnel. The link must already be targeted at 06.F0. */
static void dump_did_pass(const char *tag)
{
    unsigned i;
    for (i = 0; i < sizeof dump_dids / sizeof dump_dids[0] && diag_running; ++i) {
        unsigned did = dump_dids[i];
        unsigned char uds[3] = {0x22, (unsigned char)(did >> 8), (unsigned char)did};
        unsigned char reply[MOST_INNER_MAX];
        size_t len = 0, k;
        double v = 0;
        enum most_rc rc = most_request_wait(MOST_ECU_DME, uds, 3, reply, sizeof reply, &len, 600);
        fprintf(stderr, "DID t=%llu tag=%s did=%04X ",
                (unsigned long long)bd_mono_ms(), tag, did);
        if (rc != MOST_REPLY) { fprintf(stderr, "rc=%d\n", (int)rc); continue; }
        if (len < 3 || reply[0] != 0x62 || reply[1] != uds[1] || reply[2] != uds[2]) {
            fprintf(stderr, "unexpected=");
            for (k = 0; k < len; ++k) fprintf(stderr, "%02x", reply[k]);
            fprintf(stderr, "\n");
            continue;
        }
        fprintf(stderr, "raw=");
        for (k = 3; k < len; ++k) fprintf(stderr, "%02x", reply[k]);
        if (bd_decode_did(did, reply + 3, len - 3, &v)) fprintf(stderr, " decoded=%.6f\n", v);
        else fprintf(stderr, " undecoded\n");
    }
}

/* This unit has no strings(1), and its grep does not read binary files at all: a grep for a
   string certainly present in our own binary returns 0. Every "that string is not in that
   binary" conclusion drawn with grep on this unit is therefore void, which is how an HMI
   binary came to be called searched when it had never been read. This supplies the missing
   tool -- printable runs out of any file, as text -- so the unit's own grep can filter the
   output instead of the input. --strings PATH[:MINLEN], default MINLEN 6. */
static int run_strings(const char *spec)
{
    char path[512];
    char run[1024];
    unsigned char buf[32768];
    unsigned minlen = 6;
    const char *colon = strrchr(spec, ':');
    size_t used = 0, got, i;
    FILE *f;
    if (colon && colon[1] >= '0' && colon[1] <= '9') {
        size_t len = (size_t)(colon - spec);
        if (len >= sizeof path) len = sizeof path - 1;
        memcpy(path, spec, len);
        path[len] = 0;
        minlen = number(colon + 1, 1, sizeof run - 1);
    } else {
        snprintf(path, sizeof path, "%s", spec);
    }
    f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "--strings: cannot open %s\n", path); return 1; }
    while ((got = fread(buf, 1, sizeof buf, f)) > 0 && diag_running) {
        for (i = 0; i < got; ++i) {
            unsigned char c = buf[i];
            if (c >= 0x20 && c < 0x7F) {
                if (used + 1 < sizeof run) run[used++] = (char)c;
            } else {
                if (used >= minlen) { run[used] = 0; puts(run); }
                used = 0;
            }
        }
    }
    if (used >= minlen) { run[used] = 0; puts(run); }
    fclose(f);
    return 0;
}

static int run_dump_ring(const char *spec)
{
    uint16_t dev[DUMP_REG_MAX], key[DUMP_REG_MAX];
    unsigned order[DUMP_REG_MAX];
    unsigned budget_s = spec && *spec ? number(spec, 10, 7200) : 900;
    unsigned ids[DUMP_IDS_MAX];
    unsigned char list[512];
    uint64_t deadline;
    int n = 0, i, j, b;

    most_set_target(0x06, 0xF0);
    if (most_open(6000) != MOST_UP) { fprintf(stderr, "MOST open failed (tunnel 06.F0)\n"); return 1; }
    deadline = bd_mono_ms() + (uint64_t)budget_s * 1000u;

    /* The registry rides in with the connect; it may land a moment after the target does. */
    for (i = 0; i < 20 && diag_running; ++i) {
        n = most_registry(dev, key, DUMP_REG_MAX);
        if (n > 0) break;
        pause_ms(100);
    }
    fprintf(stderr, "RUN t=%llu budget_s=%u pairs=%d\n",
            (unsigned long long)bd_mono_ms(), budget_s, n);
    for (i = 0; i < n; ++i)
        fprintf(stderr, "REG dev=%04X blk=%02X.%02X\n",
                (unsigned)dev[i], (unsigned)(key[i] >> 8), (unsigned)(key[i] & 0xFF));
    if (n <= 0) { most_close(); return 1; }

    /* FBlock 05 first. Its fkt C09 is the only ring channel already tied to a number the stock
       screens show, so a run that exhausts its budget still lands on C09's neighbours. */
    for (j = 0, b = 0; b < 2; ++b)
        for (i = 0; i < n; ++i)
            if ((b == 0) == ((key[i] >> 8) == 0x05)) order[j++] = (unsigned)i;

    dump_did_pass("pre");

    for (j = 0; j < n && diag_running && bd_mono_ms() < deadline; ++j) {
        unsigned idx = order[j];
        unsigned fb = key[idx] >> 8, inst = key[idx] & 0xFF;
        size_t list_len = 0;
        unsigned count;
        if (fb == 0x06) continue;              /* the tunnel itself: the DID passes cover it */
        fprintf(stderr, "BLK t=%llu dev=%04X blk=%02X.%02X\n",
                (unsigned long long)bd_mono_ms(), (unsigned)dev[idx], fb, inst);
        if (most_retarget((unsigned char)fb, (unsigned char)inst, 2000) != 0) {
            fprintf(stderr, "BLKFAIL blk=%02X.%02X reason=no-target\n", fb, inst);
            continue;
        }
        if (most_probe_fn((unsigned char)fb, (unsigned char)inst, 0x000, 1, 0, 0, 2000,
                          list, sizeof list, &list_len) <= 0 || list_len < 2) {
            fprintf(stderr, "BLKFAIL blk=%02X.%02X reason=no-fkt000\n", fb, inst);
            continue;
        }
        count = (unsigned)(list_len * 2) / 3;
        if (count > DUMP_IDS_MAX) count = DUMP_IDS_MAX;
        for (i = 0; i < (int)count; ++i) {
            unsigned n0 = (i * 3 + 0) & 1 ? (list[(i * 3 + 0) / 2] & 0x0F) : (list[(i * 3 + 0) / 2] >> 4);
            unsigned n1 = (i * 3 + 1) & 1 ? (list[(i * 3 + 1) / 2] & 0x0F) : (list[(i * 3 + 1) / 2] >> 4);
            unsigned n2 = (i * 3 + 2) & 1 ? (list[(i * 3 + 2) / 2] & 0x0F) : (list[(i * 3 + 2) / 2] >> 4);
            ids[i] = (n0 << 8) | (n1 << 4) | n2;
        }
        fprintf(stderr, "FNLIST blk=%02X.%02X count=%u\n", fb, inst, count);
        for (i = 0; i < (int)count && diag_running && bd_mono_ms() < deadline; ++i) {
            if (ids[i] == 0x000) continue;     /* the list itself, already captured */
            fprintf(stderr, "FN t=%llu blk=%02X.%02X fkt=%03X\n",
                    (unsigned long long)bd_mono_ms(), fb, inst, ids[i]);
            /* 350 ms, as --scan uses: a report that lands after its own window is attributed to
               the next function, and a mis-attributed payload is worse than a slower walk. */
            most_probe_fn((unsigned char)fb, (unsigned char)inst, (unsigned short)ids[i],
                          1, 0, 0, 350, 0, 0, 0);
        }
        if ((j % 4) == 3 && diag_running && bd_mono_ms() < deadline &&
            most_retarget(0x06, 0xF0, 2000) == 0) dump_did_pass("mid");
    }

    if (diag_running && most_retarget(0x06, 0xF0, 2000) == 0) dump_did_pass("post");
    fprintf(stderr, "END t=%llu truncated=%d\n", (unsigned long long)bd_mono_ms(),
            bd_mono_ms() >= deadline ? 1 : 0);
    most_close();
    return 0;
}

#ifdef PERF_LAB
/* Query selected standardized channels only. Diesel substitutes Mode 01
 * for unverified gasoline DIDs and reads the ambient reference before boost. */
static const struct {
    unsigned char pid;
    unsigned slot, diesel_only;
} obd_pids[] = {
    {0x33, BD_BARO, 0}, {0x5c, BD_OIL_TEMP, 0}, {0x42, BD_BATTERY, 0},
    {0x0c, BD_RPM, 0}, {0x0d, BD_SPEED, 0}, {0x04, BD_LOAD, 0},
    {0x0b, BD_MAP, 0}, {0x10, BD_MAF, 0}, {0x11, BD_THROTTLE, 0},
    {0x46, BD_AMBIENT, 0}, {0x5e, BD_FUEL_RATE, 0},
    {0x2f, BD_FUEL_LEVEL, 0}, {0x49, BD_ACCELERATOR, 0},
    {0x05, BD_COOLANT, 1}, {0x0f, BD_IAT, 1}, {0x23, BD_RAIL, 1},
    {0x0b, BD_BOOST, 1},
    {0x0e, BD_SPARK_ADVANCE, 0}, {0x43, BD_ABS_LOAD, 0},
    {0x06, BD_STFT_B1, 0}, {0x07, BD_LTFT_B1, 0},
    {0x08, BD_STFT_B2, 0}, {0x09, BD_LTFT_B2, 0},
    {0x44, BD_LAMBDA_TARGET, 0}, {0x3c, BD_CAT_TEMP, 0},
    {0x4c, BD_THROTTLE_TARGET, 0}
};

/* Same contract as read_did: 1 decoded, 0 unavailable or refused, -1 link lost, -3 kept. */
static int read_pid(struct diag_link *link, unsigned char pid, double *value) {
    unsigned char request[]={0x01,pid}, prefix[]={0x41,pid}, reply[16];
    unsigned negative;
    int decoded, j;
    int n=diag_link_request(link,0x12,request,2,prefix,2,reply,sizeof reply,500,&negative);
    if (n==-2) {
        fprintf(stderr,"ECU 12 PID %02X NRC %02X\n",pid,negative);
        return 0;
    }
    if (n==-3) return -3;
    if (n<0) return -1;
    decoded=n>=2 && bd_decode_obd(pid,reply+2,(size_t)n-2,value);
    if (trace_reads) {
        fprintf(stderr,"RAW mono_ms=%llu ecu=12 pid=%02X payload=",(unsigned long long)bd_mono_ms(),pid);
        for (j=2;j<n;++j) fprintf(stderr,"%02X",reply[j]);
        if (decoded) fprintf(stderr," decoded=%.6f\n",*value);
        else fprintf(stderr," unavailable reason=invalid-or-out-of-range\n");
    }
    return decoded;
}
#endif

static int send_frame(int sock, struct sockaddr_in *dest, bd_frame *f, uint64_t *observed) {
    char packet[BD_MAX_PACKET];
    uint64_t now = bd_mono_ms();
    unsigned i;
    int len;
    f->sent_ms=now;
    for (i = 0; i < BD_COUNT; ++i) {
        uint64_t age = now - observed[i];
        f->age_ms[i] = age > 999999 ? 999999 : (unsigned)age;
    }
    len = bd_encode(f, packet, sizeof packet);
    return len > 0 && sendto(sock, packet, (size_t)len, 0,
        (struct sockaddr *)dest, sizeof *dest) == len;
}
int main(int argc, char **argv) {
    const char *host = 0;
    unsigned port = 6801, udp_port = BD_UDP_PORT, cycles = 0, count = 0, i;
    int demo = 0, sock, no_trans = 0, session = 0, scanned = 0, transport = DIAG_AUTO, most_lost = 0;
    struct diag_link link;
    struct diag_link_cfg cfg;
    pid_t parent = getppid();
    struct sockaddr_in dest;
    bd_frame f;
    uint64_t observed[BD_COUNT] = {0};
    double ambient = 0;
    uint64_t ambient_time = 0;
    int have_ambient = 0;
#ifdef NATIVE_FAST
    const unsigned tick_ms = 35;
    const unsigned minimum_idle_ms = 3;
#else
    const unsigned tick_ms = 150;
    const unsigned minimum_idle_ms = 10;
#endif
    /* Each slow signal has its own deadline. Stagger temperature reads
     * after the first scan so they do not delay the fast gauges together. */
    /* A90 (B58) DIDs, all DME-side; see source/docs/A90.md for how each was validated.
     * 0x4402 oil temp and 0x4650 transmission replace 0x4a49 (answers FFFF here) and
     * 0xda12 (EGS-side on the F/G series), so no read needs ECU 0x18 and every signal
     * survives on the MOST tunnel. */
    const unsigned dids[] = {0x4201,0x4205,0x5889,0x4402,0x580f,0x4650,0x56d7,0x586f,0x4300};
    const unsigned periods[] = {1000,0,0,2000,2000,2000,0,0,2000};
    const unsigned first_delay[] = {900,0,0,1400,500,1150,0,0,1700};
    uint64_t due[sizeof dids/sizeof dids[0]] = {0};
    uint64_t failed_until[sizeof dids/sizeof dids[0]] = {0};
    /* A failed read ends the scan, so the DIDs below the first failure are never tried.
     * Under contention the first failure lands early and the temperatures, which sit at
     * the bottom, never get a first reading at all -- no staleness window can fix that,
     * because there is nothing to keep. So once reads are failing, scan the temperatures
     * first; on track they are what gets read in the 1.4 s available for a glance.
     * Ambient stays immediately before boost in both orders: boost rejects an ambient
     * reading older than 1800 ms. */
    static const unsigned fast_first[]  = {0,1,2,3,4,5,6,7,8};
    static const unsigned temps_first[] = {3,4,5,8,0,1,2,6,7};
    unsigned order_buf[sizeof dids/sizeof dids[0]];
    unsigned misses = 0, slot, rotate = 0;
    enum { SCAN_DEGRADED_MISSES = 6, SCAN_MISS_CAP = 12, SCAN_TEMPS = 4 };
#ifdef PERF_LAB
    int ethanol=0, diesel=0;
    unsigned selected=(1u << 8) - 1;
    uint64_t next_ethanol=0;
    uint64_t obd_due[sizeof obd_pids/sizeof obd_pids[0]] = {0};
    uint64_t obd_failed_until[sizeof obd_pids/sizeof obd_pids[0]] = {0};
#endif
    for (i = 1; i < (unsigned)argc; ++i) {
        if (!strcmp(argv[i], "--demo")) demo = 1;
#ifdef PERF_LAB
        else if (!strcmp(argv[i], "--ethanol")) ethanol = 1;
        else if (!strcmp(argv[i], "--extended")) selected |= (1u << BD_OIL_TEMP) | (1u << BD_BATTERY);
        else if (!strcmp(argv[i], "--diesel")) diesel=1;
        else if (!strcmp(argv[i], "--signals") && i+1 < (unsigned)argc)
            selected=number(argv[++i],1,(1u << BD_COUNT)-1);
#endif
        else if (!strcmp(argv[i], "--session")) session = 1;
        else if (!strcmp(argv[i], "--trace")) trace_reads = 1;
        else if (!strcmp(argv[i], "--ring")) ring_dump = 1;
        else if (!strcmp(argv[i], "--mfn") && i + 1 < (unsigned)argc) mfn_spec = argv[++i];
        else if (!strcmp(argv[i], "--scan") && i + 1 < (unsigned)argc) scan_spec = argv[++i];
        else if (!strcmp(argv[i], "--strings") && i + 1 < (unsigned)argc) strings_spec = argv[++i];
        else if (!strcmp(argv[i], "--ecu-scan")) ecu_scan = 1;
        else if (!strcmp(argv[i], "--did-scan") && i + 1 < (unsigned)argc) didscan_spec = argv[++i];
        else if (!strcmp(argv[i], "--dump-ring")) {
            dump_spec = i + 1 < (unsigned)argc && argv[i + 1][0] != '-' ? argv[++i] : "";
        }
        else if (!strcmp(argv[i], "--listen") && i + 1 < (unsigned)argc) listen_spec = argv[++i];
        else if (!strcmp(argv[i], "--no-trans")) no_trans = 1;
        else if (!strcmp(argv[i], "--host") && i+1 < (unsigned)argc) host = argv[++i];
        else if (!strcmp(argv[i], "--port") && i+1 < (unsigned)argc) port = number(argv[++i],1,65535);
        else if (!strcmp(argv[i], "--udp-port") && i+1 < (unsigned)argc) udp_port = number(argv[++i],1,65535);
        else if (!strcmp(argv[i], "--cycles") && i+1 < (unsigned)argc) cycles = number(argv[++i],1,1000000);
        else if (!strcmp(argv[i], "--transport") && i+1 < (unsigned)argc && !strcmp(argv[i+1], "auto")) ++i;
        else if (!strcmp(argv[i], "--transport") && i+1 < (unsigned)argc && !strcmp(argv[i+1], "hsfz")) { transport = DIAG_HSFZ; ++i; }
        else if (!strcmp(argv[i], "--transport") && i+1 < (unsigned)argc && !strcmp(argv[i+1], "most")) { transport = DIAG_MOST; ++i; }
        else { fprintf(stderr, "Usage: %s (--host IPv4 | --demo) [--transport auto|hsfz|most] [--port 6801] [--udp-port 42860] [--cycles N] [--no-trans] [--trace] [--ring] [--mfn FB.INST.FKT.OP[:hex]] [--scan FB.INST] [--dump-ring [SECS]] [--strings PATH[:MINLEN]] [--ecu-scan] [--did-scan ECU:LO-HI] [--listen FB.INST[:SECS]] [--session]\n", argv[0]); return 2; }
    }
    /* Reads a file and nothing else: no vehicle link, so it runs before the link is set up
       and without --host or --demo. */
    if (strings_spec) { diag_link_signals(); return run_strings(strings_spec); }
    if (host && demo) { fprintf(stderr, "Choose --host or --demo, never both.\n"); return 2; }
    if (!host && !demo && transport == DIAG_HSFZ) { fprintf(stderr, "--transport hsfz needs --host.\n"); return 2; }
    if (transport == DIAG_MOST) host = 0;
    memset(&cfg, 0, sizeof cfg);
    cfg.host = host; cfg.port = port; cfg.transport = transport; cfg.kind = DIAG_LOOP;
    cfg.dsi_name = "boostdeck"; cfg.session = session;
    diag_link_init(&link, &cfg);
    diag_link_signals();
    if (trace_reads) most_log_level(MOST_LOG_I);
    /* Dumps the ring's device/FBlock registry. Kept out of --trace because printing it
       costs the DSI thread time during the handshake, and because a traced run has to
       stay comparable with the ones taken before this existed. */
    if (ring_dump) most_log_level(MOST_LOG_D);
    if (ecu_scan) return run_ecu_scan();
    if (didscan_spec) return run_did_scan(didscan_spec);
    if (mfn_spec) return run_mfn(mfn_spec);
    if (scan_spec) return run_scan(scan_spec);
    if (dump_spec) return run_dump_ring(dump_spec);
    if (listen_spec) return run_listen(listen_spec);
    if (session && (parent <= 1 || demo)) return 2;
    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) { perror("UDP socket"); return 1; }
    memset(&dest,0,sizeof dest); dest.sin_family=AF_INET; dest.sin_port=htons((uint16_t)udp_port);
    inet_pton(AF_INET,"127.0.0.1",&dest.sin_addr); /* local process IPC only */
    memset(&f,0,sizeof f); f.demo=(unsigned)demo;
    fprintf(stderr, "%s: 2016 340i candidate profile; validate against ISTA/logger.\n",
        demo ? "DEMO / NO VEHICLE CONNECTION" : host ? "READ ONLY / HSFZ" : "READ ONLY / MOST");
    while (diag_running && (!cycles || count < cycles) && (!session || getppid() == parent)) {
        uint64_t start = bd_mono_ms();
        f.seq++;
        if (demo) {
            double t = count * (tick_ms / 1000.0);
            f.value[0]=12+8*sin(t); f.value[1]=13.2+.6*sin(t);
            f.value[2]=8+3*sin(t); f.value[3]=44+2*sin(t); f.value[4]=88;
            f.value[BD_RAIL]=95+22*sin(t); f.value[BD_OIL]=2.5+.5*sin(t);
            f.value[BD_COOLANT]=86+3*sin(t);
#ifdef PERF_LAB
            f.value[BD_ETHANOL]=38;
            f.value[BD_OIL_TEMP]=98+4*sin(t); f.value[BD_BATTERY]=14.2;
            f.value[BD_RPM]=2800; f.value[BD_SPEED]=80; f.value[BD_LOAD]=53;
            f.value[BD_MAP]=185; f.value[BD_MAF]=62; f.value[BD_THROTTLE]=45;
            f.value[BD_BARO]=101; f.value[BD_AMBIENT]=23; f.value[BD_FUEL_RATE]=14;
            f.value[BD_FUEL_LEVEL]=69; f.value[BD_ACCELERATOR]=48;
            f.value[BD_SPARK_ADVANCE]=12; f.value[BD_ABS_LOAD]=94;
            f.value[BD_STFT_B1]=2.3; f.value[BD_LTFT_B1]=-1.5;
            f.value[BD_STFT_B2]=1.6; f.value[BD_LTFT_B2]=-0.8;
            f.value[BD_LAMBDA_TARGET]=.95; f.value[BD_CAT_TEMP]=580;
            f.value[BD_THROTTLE_TARGET]=46;
#endif
            f.valid=(1u<<BD_COUNT)-1;
            for (i=0;i<BD_COUNT;++i) observed[i]=bd_mono_ms();
        } else {
            int full_scan = session ? !scanned : link.fd < 0 && !diag_link_on_most(&link);
            int up, stopped = 0; /* the DID scan ended early on a failed read */
            diag_link_tick(&link);
            up = diag_link_up(&link);
            const unsigned *order = fast_first;
            if (misses >= SCAN_DEGRADED_MISSES) {
                /* Whichever temperature leads is the one most likely to get through, and a
                 * refused read is then blocked for 2 s on top of its 2 s period -- so a
                 * fixed order lets one or two temperatures hold the slot and starves the
                 * rest. Rotate which of the four leads each scan. */
                unsigned k, n = sizeof dids / sizeof dids[0];
                for (k = 0; k < SCAN_TEMPS; ++k)
                    order_buf[k] = temps_first[(k + rotate) % SCAN_TEMPS];
                for (k = SCAN_TEMPS; k < n; ++k) order_buf[k] = temps_first[k];
                order = order_buf;
                rotate = (rotate + 1) % SCAN_TEMPS;
            }
            for (slot=0; up && slot < sizeof dids / sizeof dids[0] && diag_running; ++slot) {
                double v = 0;
                int rc;
                unsigned kept;
                int on_most = diag_link_on_most(&link);
                i = order[slot];
#ifdef PERF_LAB
                if (diesel && dids[i] != DID_TRANS) continue;
                if (!(selected & (1u << (i ? i-1 : BD_BOOST)))) continue;
#endif
                /* 0x4650 comes from the DME, so unlike the EGS read it survives the tunnel. */
                if (no_trans && dids[i] == DID_TRANS) continue;
                if ((session || on_most) && start < failed_until[i]) continue;
                if (!full_scan && periods[i] && start < due[i]) continue;
                if (full_scan) due[i]=start+first_delay[i];
                else if (periods[i]) {
                    due[i]+=periods[i];
                    if (due[i]<=start) due[i]=start+periods[i];
                }
                kept = i != 0 ? f.valid & (1u << (i-1)) : 0;
                f.valid &= ~kept;
                rc = read_did(&link, 0x12, dids[i], &v);
                if (rc == -3) { /* skip it for a while; a value still fresh stays shown */
                    failed_until[i] = bd_mono_ms()+2000;
                    if (kept) {
                        uint64_t age = bd_mono_ms()-observed[i-1];
                        f.age_ms[i-1] = age > 999999 ? 999999 : (unsigned)age;
                        f.valid |= kept;
                        if (!bd_is_fresh(&f, i-1, 0)) f.valid &= ~kept;
                    }
                    stopped = 1;
                    break;
                }
                if (rc < 0) {
                    diag_link_drop(&link);
                    if (diag_link_lost(&link)) { most_lost = 1; diag_running = 0; }
                    else if (session) failed_until[i]=bd_mono_ms()+2000;
                    else {
                        f.valid=0;
                        have_ambient=0;
                    }
                    stopped = 1;
                    break;
                }
                if (i == 0) {
                    have_ambient=rc != 0;
                    if (have_ambient) { ambient=v; ambient_time=bd_mono_ms(); }
                    continue;
                }
                if (!rc) continue;
                if (i == 1) {
                    if (!have_ambient || bd_mono_ms()-ambient_time > 1800) continue;
                    v = (v-ambient) * .145037738; /* kPa absolute - measured ambient -> gauge psi */
                }
                if (i == 2) v *= 14.7; /* measured lambda -> gasoline-equivalent AFR */
                f.value[i-1]=v; observed[i-1]=bd_mono_ms(); f.valid |= 1u << (i-1);
                /* A tunnel read is slow, so each new value goes out at once. */
                if (diag_link_on_most(&link) && !send_frame(sock,&dest,&f,observed)) { perror("send frame"); diag_running=0; }
            }
            /* A scan that ended early is the starvation condition itself: the DIDs below
               the failure were not attempted. Decay rather than reset, so one complete scan
               between refusals does not flip the order back and forth. */
            if (stopped) { if (misses < SCAN_MISS_CAP) ++misses; }
            else if (misses) --misses;
#ifdef PERF_LAB
            for (i=0; up && !stopped && diag_running &&
                      i < sizeof obd_pids / sizeof obd_pids[0]; ++i) {
                const unsigned k = obd_pids[i].slot;
                double v = 0;
                int rc;
                const unsigned wanted = selected | (diesel && (selected & (1u<<BD_BOOST)) ?
                                                         (1u<<BD_BARO) : 0);
                if (!(wanted & (1u<<k)) || (obd_pids[i].diesel_only && !diesel)) continue;
                if (start < obd_due[i] || start < obd_failed_until[i]) continue;
                if (full_scan && i && !obd_due[i]) { obd_due[i]=start+100+i*65; continue; }
                obd_due[i]=start+2000;
                rc = read_pid(&link, obd_pids[i].pid, &v);
                if (rc == -3) { obd_failed_until[i]=bd_mono_ms()+2000; break; }
                if (rc < 0) {
                    diag_link_drop(&link);
                    if (diag_link_lost(&link)) { most_lost = 1; diag_running = 0; }
                    else if (session) obd_failed_until[i]=bd_mono_ms()+2000;
                    else {
                        f.valid=0;
                        have_ambient=0;
                    }
                    break;
                }
                if (!rc) { f.valid &= ~(1u<<k); continue; }
                if (k == BD_BOOST) {
                    if (!(f.valid & (1u<<BD_BARO)) || bd_mono_ms()-observed[BD_BARO]>=BD_TEMP_STALE_MS)
                        continue;
                    v=(v-f.value[BD_BARO])*.145037738;
                }
                f.value[k]=v; observed[k]=bd_mono_ms(); f.valid |= 1u << k;
                if (diag_link_on_most(&link) && !send_frame(sock,&dest,&f,observed)) { perror("send frame"); diag_running=0; }
            }
            /* Not over MOST: the tunnel's echo check and 2 s wait do not suit this read. */
            if (up && link.fd>=0 && ethanol && !diesel && start>=next_ethanol && diag_running) {
                /* Published MHD+ MG1 monitor layout. This is the tune's active
                 * ethanol percentage, distinct from the raw ECA sensor. */
                const unsigned char query[]={0x2c,0x88,0x01}, prefix[]={0x6c,0x88};
                unsigned char reply[38];
                unsigned negative;
                const int n=diag_link_request(&link,0x12,query,sizeof query,prefix,sizeof prefix,
                                              reply,sizeof reply,180,&negative);
                f.valid &= ~(1u<<BD_ETHANOL);
                if (n==38 && reply[17]<=100) {
                    observed[BD_ETHANOL]=bd_mono_ms();
                    f.value[BD_ETHANOL]=reply[17];
                    f.valid |= 1u<<BD_ETHANOL;
                    next_ethanol=observed[BD_ETHANOL]+5000;
                } else {
                    next_ethanol=bd_mono_ms()+30000;
                    if (n==-1) diag_link_drop(&link);
                }
            }
#endif
            if (diag_link_on_most(&link)) scanned=1;
            else if (link.fd>=0) {
                scanned=1;
                (void)diag_link_should_yield(&link,bd_mono_ms());
            }
        }
        if (!send_frame(sock,&dest,&f,observed)) { perror("send frame"); diag_running=0; }
        ++count;
        {
            uint64_t elapsed = bd_mono_ms()-start;
            unsigned interval = session && link.fd<0 && !diag_link_on_most(&link) ? 55 : tick_ms;
            unsigned idle_ms = elapsed < interval ? (unsigned)(interval-elapsed) : 0;
            if (!demo && idle_ms < minimum_idle_ms) idle_ms = minimum_idle_ms;
            if (idle_ms) pause_ms((int)idle_ms);
        }
    }
    diag_link_close(&link);
    close(sock);
    return most_lost ? 1 : 0;
}
#endif
