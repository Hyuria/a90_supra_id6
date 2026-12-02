#define _POSIX_C_SOURCE 200809L
#include "gauge_core.h"
#include "diagnostic_lease.h"
#include "gauge_coexistence.h"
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

static unsigned number(const char *s, unsigned lo, unsigned hi) {
    char *end; unsigned long n = strtoul(s, &end, 10);
    if (!*s || *end || n < lo || n > hi) { fprintf(stderr, "Invalid number: %s\n", s); exit(2); }
    return (unsigned)n;
}


#include "most/dsi_client.h"
#include "most/most_link.h"

/* Transmission oil temperature, read from gszfbce (ECU 0x18) -- see the ecus[] table and
   the 0x6000 case in gauge_core.c. Was 0x4650 on the DME, whose scaling was never
   confirmed. Used by --no-trans and by diesel mode, which reads this DID alone. */
#define DID_TRANS 0x6000u

#ifdef __QNX__
int boost_alert_tone(void);
#endif

static int trace_reads = 0;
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

/* Per-ECU parking. On the A90 the DME stopped answering tunnel requests (0 of 5 isolated reads,
   2026-11-29) while the gearbox answered 5 of 5 in ~45 ms. In a full scan the gearbox then decoded
   nothing: failed DIDs were only deferred one at a time (failed_until, 2 s), so with seven DME
   DIDs plus the OBD fallbacks the dead DME was asked again almost continuously, and a request
   still outstanding at the gateway gets the next tunnel request refused as busy -- 157 tunnel
   replies, every one a refusal. With the DME removed from the loop (--signals 16) the gearbox
   decoded every ~2 s. So an ECU that fails ECU_FAIL_LIMIT reads in a row is left alone for
   ECU_PARK_MS; after that, the next read of it is a probe that either un-parks it or re-parks it.
   Only -3, "unanswered", counts. -4, "busy", does not: on 2026-11-29 with the Zestek connected
   this parked the GEARBOX -- its reads came back NRC 21 because the gateway was busy with DME
   and dongle traffic, three of those parked it, every 10 s probe hit another busy window, and
   the Trans temp tile expired and never came back (log: "ECU 18 parked", no "answering again").
   Busy means alive but occupied; it is the gateway's state, not evidence about the module.
   0 or a value means the module answered, which proves it reachable and resets the count. */
enum { ECU_FAIL_LIMIT = 3, ECU_PARK_MS = 10000 };
static unsigned char ecu_fails[256];
static uint64_t ecu_park_until[256];
static char ecu_kinds[256][ECU_FAIL_LIMIT];   /* why the counted failures happened, newest last */
static int ecu_parked(unsigned ecu, uint64_t now) { return now < ecu_park_until[ecu & 0xff]; }
static void ecu_outcome(unsigned ecu, int rc, char kind) {
    ecu &= 0xff;
    if (rc == -3) {
        memmove(ecu_kinds[ecu], ecu_kinds[ecu] + 1, ECU_FAIL_LIMIT - 1);
        ecu_kinds[ecu][ECU_FAIL_LIMIT - 1] = kind ? kind : '?';
        if (ecu_fails[ecu] < 255) ++ecu_fails[ecu];
        if (ecu_fails[ecu] >= ECU_FAIL_LIMIT) {
            if (ecu_fails[ecu] == ECU_FAIL_LIMIT)
                fprintf(stderr, "ECU %02X parked: %u reads in a row went unanswered (%.*s; T timeout,"
                                " N no route, G gateway: module silent, Z NRC 25); retrying every %u ms\n",
                        ecu, (unsigned)ECU_FAIL_LIMIT, (int)ECU_FAIL_LIMIT, ecu_kinds[ecu],
                        (unsigned)ECU_PARK_MS);
            ecu_park_until[ecu] = bd_mono_ms() + ECU_PARK_MS;
        }
    } else if (rc >= 0) {
        if (ecu_fails[ecu] >= ECU_FAIL_LIMIT) fprintf(stderr, "ECU %02X answering again\n", ecu);
        ecu_fails[ecu] = 0;
        ecu_park_until[ecu] = 0;
    }
}

/* 1 decoded, 0 unavailable or refused, -1 link lost, -3 unanswered (link kept), -4 busy (link
   kept; the gateway or module was occupied, which says nothing about reachability). */
static int read_did(struct diag_link *link, unsigned ecu, unsigned did, double *value) {
    unsigned char request[]={0x22,(unsigned char)(did>>8),(unsigned char)did};
    unsigned char prefix[]={0x62,request[1],request[2]};
    unsigned char reply[4094];
    unsigned negative;
    int n=diag_link_request(link,ecu,request,3,prefix,3,reply,
                            diag_link_on_most(link) ? 64 : sizeof reply,500,&negative);
    if (n==-2) {
        fprintf(stderr,"ECU %02X DID %04X NRC %02X\n",ecu,did,negative);
        /* 0x21 busyRepeatRequest and 0x78 responsePending are the module saying "ask again",
           not "I do not have this". Returning 0 for them told the caller the value was
           unavailable, and rc==0 is the one path that never restores the tile's valid bit --
           f.valid &= ~kept happens before the read and is only put back on rc==-3. So ONE
           transient busy blanked the tile, and with an OBD dongle making the gateway busy
           that is most reads. Measured on the car 2026-11-28: adding a single DME DID to the
           scan turned a gearbox read that answered 3/3 on its own into "ECU 18 DID 6000
           NRC 21", and every DID-backed tile went blank while the two CDS-fed ones stayed.
           0x25 noResponseFromSubnetComponent gets the same treatment, for the reason in
           most_link.c: on this car the target is intermittent, not absent. */
        if (negative == 0x21 || negative == 0x78) return -4;   /* busy / pending: ask again */
        if (negative == 0x25) { link->last_kind = 'Z'; return -3; } /* the module did not answer */
        return 0;
    }
    if (n==-3) return link->last_busy ? -4 : -3;
    if (n<0) return -1;
    return decode_reply(ecu,did,reply,n,value);
}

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
    {0x05, BD_COOLANT, 0}, {0x0f, BD_IAT, 1}, {0x23, BD_RAIL, 0},
    {0x0b, BD_BOOST, 1},
    {0x0e, BD_SPARK_ADVANCE, 0}, {0x43, BD_ABS_LOAD, 0},
    {0x06, BD_STFT_B1, 0}, {0x07, BD_LTFT_B1, 0},
    {0x08, BD_STFT_B2, 0}, {0x09, BD_LTFT_B2, 0},
    {0x44, BD_LAMBDA_TARGET, 0}, {0x3c, BD_CAT_TEMP, 0},
    {0x4c, BD_THROTTLE_TARGET, 0}
};

/* Does this slot's alternate list contain `did`? Used by the --no-trans and diesel guards,
   which must recognise the transmission slot whichever member of its pair is currently
   primary, since the two swap when the alternate answers. */
static int slot_has_did(const unsigned *alts, unsigned did) {
    unsigned n;
    for (n = 0; n < BD_MAX_ALTS; ++n) {
        if (!alts[n]) return 0;
        if (alts[n] == did) return 1;
    }
    return 0;
}

/* Same contract as read_did: 1 decoded, 0 unavailable or refused, -1 link lost, -3 kept. */
static int read_pid(struct diag_link *link, unsigned char pid, double *value) {
    unsigned char request[]={0x01,pid}, prefix[]={0x41,pid}, reply[16];
    unsigned negative;
    int decoded, j;
    int n=diag_link_request(link,0x12,request,2,prefix,2,reply,sizeof reply,500,&negative);
    if (n==-2) {
        fprintf(stderr,"ECU 12 PID %02X NRC %02X\n",pid,negative);
        /* Same rule as read_did: busy, pending and no-response-from-subnet mean "ask again",
           not "unavailable". Returning 0 blanked an OBD-sourced tile on one transient busy, and
           would now also tell the ECU parking that the DME had answered. */
        if (negative == 0x21 || negative == 0x78) return -4;
        if (negative == 0x25) { link->last_kind = 'Z'; return -3; }
        return 0;
    }
    if (n==-3) return link->last_busy ? -4 : -3;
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

/* PID 40 advertises support for 41 through 60. Some DMEs stay silent on
 * an unsupported fuel-rate request, which also interrupts other HSFZ reads. */
static int read_fuel_rate(struct diag_link *link, int *check_support, int *supported, double *value) {
    if (*check_support) {
        const unsigned char query[]={0x01,0x40}, prefix[]={0x41,0x40};
        unsigned char reply[16];
        unsigned negative;
        int n=diag_link_request(link,0x12,query,sizeof query,prefix,sizeof prefix,
                                reply,sizeof reply,500,&negative);
        *check_support=0;
        if (n==6) *supported=(reply[5] & 0x04)!=0;
        if (n==-1) return -1;
    }
    return *supported ? read_pid(link,0x5e,value) : 0;
}

static int send_frame(int sock, struct sockaddr_in *dest, bd_frame *f, uint64_t *observed) {
    char packet[BD_MAX_PACKET];
    uint64_t now = bd_mono_ms();
    unsigned i;
    int len;
    f->sent_ms=now;
    for (i = 0; i < BD_FRAME_COUNT; ++i) {
        uint64_t age = now - observed[i];
        f->age_ms[i] = age > 999999 ? 999999 : (unsigned)age;
    }
    len = bd_encode(f, packet, sizeof packet);
    return len > 0 && sendto(sock, packet, (size_t)len, 0,
        (struct sockaddr *)dest, sizeof *dest) == len;
}
/* --tyres [PERIOD_MS]: tyre pressures and temperatures for BoostDeck's tyre tiles, from the
   native MOST ring rather than diagnostics. Registers the Vehicle block 05.00 -- the block CB8
   oil/coolant answers on -- and Gets C02 (pressures) and C09 (temperatures), decoded by
   bd_decode_ring, every period. It never opens the diagnostic tunnel and never takes the
   diagnostic lease, so the tyre tiles stay live while the gateway refuses the DME. Sends
   bd_tyre_frame to the plugin on BD_TYRE_PORT. A set that stops answering keeps its last
   value with a growing age, so the tile blanks after BD_TYRE_STALE_MS instead of freezing.
   Three silent rounds in a row, or a failed send, close the link and reopen it. */
enum { TYRE_PERIOD_MS = 5000, TYRE_WAIT_MS = 1500, TYRE_REOPEN_MS = 5000, TYRE_SILENT_REOPEN = 3 };
static int run_tyres(unsigned period_ms, unsigned udp_port, unsigned cycles, const unsigned char order[4])
{
    const pid_t parent = getppid();
    static const uint16_t fkts[2] = {0xC02, 0xC09};
    struct sockaddr_in dest;
    bd_tyre_frame t;
    uint64_t seen[2] = {0, 0};
    unsigned rounds = 0, silent = 0, k;
    int sock = socket(AF_INET, SOCK_DGRAM, 0), up = 0;
    if (sock < 0) { perror("UDP socket"); return 1; }
    memset(&dest, 0, sizeof dest);
    dest.sin_family = AF_INET;
    dest.sin_port = htons((uint16_t)udp_port);
    inet_pton(AF_INET, "127.0.0.1", &dest.sin_addr);   /* local process IPC only */
    memset(&t, 0, sizeof t);
    most_set_running(&diag_running);
    fprintf(stderr, "tyres: READ ONLY / MOST 05.00 C02+C09 every %u ms\n", period_ms);
    /* Its own request-0x0F name, so the ring sees two clients rather than one name twice
       when the diagnostic collector is also on MOST. Whether the two coexist is a car test. */
    dsi_client_set_name("tyredeck");
    /* Exits with its parent, like the collector's --session guard: a plugin killed outright
       must not leave a ring client polling. */
    while (diag_running && (!cycles || rounds < cycles) && getppid() == parent) {
        const uint64_t start = bd_mono_ms();
        int lost = 0, answered = 0;
        char packet[BD_TYRE_MAX_PACKET];
        int len;
        if (!up) {
            most_set_target(0x05, 0x00);
            if (most_open(4000) == MOST_UP) {
                up = 1;
                fputs("tyres: MOST 05.00 up\n", stderr);
            } else {
                fputs("tyres: MOST 05.00 open failed; retrying\n", stderr);
                alarm(5); most_close(); alarm(0);
            }
        }
        for (k = 0; up && k < 2 && diag_running; ++k) {
            unsigned char buf[16];
            size_t n = 0;
            double v[4];
            const int rc = most_get_fn(0x05, 0x00, fkts[k], TYRE_WAIT_MS, buf, sizeof buf, &n);
            if (rc < 0) { lost = 1; break; }
            if (rc == 1 && bd_decode_ring(fkts[k], buf, n, v, 4) == 4) {
                unsigned c;
                /* Corner c (FL,FR,RL,RR) takes C02 word order[c]; C09 is already in that order. */
                for (c = 0; c < 4; ++c) (k ? t.celsius : t.psi)[c] = v[k ? c : order[c]];
                t.valid |= 1u << k;
                seen[k] = bd_mono_ms();
                answered = 1;
            }
        }
        silent = answered ? 0 : silent + 1;
        if (up && (lost || silent >= TYRE_SILENT_REOPEN)) {
            fprintf(stderr, "tyres: %s; reopening\n", lost ? "send failed" : "no reply for 3 rounds");
            alarm(5); most_close(); alarm(0);
            up = 0; silent = 0;
        }
        {
            const uint64_t now = bd_mono_ms();
            t.seq++;
            t.sent_ms = now;
            for (k = 0; k < 2; ++k) {
                const uint64_t age = seen[k] ? now - seen[k] : 999999;
                t.age_ms[k] = age > 999999 ? 999999 : (unsigned)age;
            }
        }
        len = bd_tyre_encode(&t, packet, sizeof packet);
        if (len > 0) sendto(sock, packet, (size_t)len, 0, (struct sockaddr *)&dest, sizeof dest);
        ++rounds;
        if (diag_running && (!cycles || rounds < cycles)) {
            const uint64_t spent = bd_mono_ms() - start;
            pause_ms(spent >= period_ms ? 1 : (int)(period_ms - spent));
            if (!up) pause_ms(TYRE_REOPEN_MS);
        }
    }
    if (up) { alarm(5); most_close(); alarm(0); }
    close(sock);
    return 0;
}

static int ring_dump = 0;
static const char *mfn_spec = 0;
static const char *scan_spec = 0;
static const char *dump_spec = 0;
static const char *strings_spec = 0;
static const char *didscan_spec = 0;
static const char *probe_spec = 0;
static const char *notify_spec = 0;
static int survey = 0;
static const char *track_spec = 0;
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
/* The control: the one read this car is known to answer, used to tell "that module is not
   there" apart from "the link is gone". Without it a wedged link reports silence for every
   address after the first non-answer, and that silence reads as a finished bus map.

   It retries, and that matters more than it looks. Under the dongle the car refuses most
   tunnel requests -- around 94% in our own measurements -- so a SINGLE control read fails
   about nineteen times in twenty whether the link is healthy or dead. A one-shot control is
   not a liveness test under contention, it is a coin flip, and reading VOID off it blames the
   car for the instrument. The attempt count is also the measurement: how many tries the
   control needed is a direct read of how contended the bus is right now. */
#define SCAN_CTRL_ECU   0x12u
#define SCAN_CTRL_DID   0xF190u
#define SCAN_CTRL_TRIES 8
#define SCAN_REOPEN_MAX 512
#define SCAN_REOPEN_RUN 3       /* consecutive failed reopens before the run is void */

/* 1 when the control answered. *used is the attempts spent, *last the final return code. */
static int scan_control_ok(struct diag_link *link, int *used, int *last)
{
    unsigned char request[3] = {0x22, (unsigned char)(SCAN_CTRL_DID >> 8), (unsigned char)SCAN_CTRL_DID};
    unsigned char prefix[3] = {0x62, request[1], request[2]};
    unsigned char reply[512];
    int i;
    *used = 0;
    *last = 0;
    for (i = 0; i < SCAN_CTRL_TRIES && diag_running; ++i) {
        unsigned negative = 0;
        int n = diag_link_request(link, SCAN_CTRL_ECU, request, 3, prefix, 3, reply, sizeof reply,
                                  300, &negative);
        ++*used;
        *last = n;
        if (n >= 3 || n == -2) return 1;
        /* -1 is the lost latch: no number of retries clears it, only a reopen. */
        if (n == -1) return 0;
    }
    return 0;
}

static void scan_control_report(const char *tag, int ok, int used, int last)
{
    if (ok) fprintf(stderr, "CTRL %s ok on attempt %d of %d\n", tag, used, SCAN_CTRL_TRIES);
    else fprintf(stderr, "CTRL %s failed after %d attempts, last rc=%d\n", tag, used, last);
}

/* Called after any request that produced neither a reply nor a refusal. Returns 1 when the link
   is good and the non-answer was the module's own, 0 when the link had to be rebuilt and the
   non-answer tells us nothing, and -1 when the link cannot be rebuilt and the run is void. */
static int scan_recover(struct diag_link *link, int rc, unsigned *reopens)
{
    int used = 0, last = 0, ok, run;
    if (rc != -1) {
        ok = scan_control_ok(link, &used, &last);
        scan_control_report("post", ok, used, last);
        if (ok) return 1;
    }
    for (run = 0; run < SCAN_REOPEN_RUN; ++run) {
        uint64_t t0;
        if (*reopens >= SCAN_REOPEN_MAX) {
            fprintf(stderr, "LINK giving up after %u reopens\n", *reopens);
            return -1;
        }
        ++*reopens;
        t0 = bd_mono_ms();
        fprintf(stderr, "LINK down (rc=%d), reopening #%u\n", rc, *reopens);
        if (!diag_link_reopen(link)) {
            fprintf(stderr, "LINK reopen %u failed to open the tunnel\n", *reopens);
            continue;
        }
        ok = scan_control_ok(link, &used, &last);
        scan_control_report("reopen", ok, used, last);
        if (ok) {
            fprintf(stderr, "LINK recovered in %llu ms\n", (unsigned long long)(bd_mono_ms() - t0));
            return 0;
        }
    }
    fprintf(stderr, "LINK %d reopens did not restore the control -- VOID from here\n", SCAN_REOPEN_RUN);
    return -1;
}

/* --survey -- every open question this project has, asked once, on one link.
 *
 * Built from BMW's own EDIABAS descriptions (decoded out of C:\EC-APPS\ISTA\Ecu), so the
 * names, units and scalings here are read values rather than guesses. What the survey is for
 * is the opposite direction: proving those descriptions against this actual car, because no
 * J29-specific SGBD exists for any module except the instrument cluster, so every other map
 * is a labelled proxy until a real response agrees with it.
 *
 * Why one process rather than a shell loop: bringing the tunnel up costs about 400 ms, a
 * request to a module that is not there costs a 2 s timeout AND leaves the tunnel needing a
 * reopen, and a loop of forty invocations would pay both forty times over while wedging
 * repeatedly. One link, one pass, with the same liveness control the scans use.
 *
 * Only ever service 0x22. Many identifiers carry both 0x22 and 0x2E in one SGBD cell -- the
 * same identifier reads or WRITES depending solely on the service byte -- and the write side
 * of these ECUs sets odometer offsets, recalibrates steering sensors and fires airbag
 * circuits. The request is therefore assembled here and never taken from the table.
 *
 * Every ECU is asked for F150 (SGBD-Index) first, because a diagnostic address does not
 * identify a module: 0x20 is the tyre-pressure ECU on this car but a front-right radar on
 * others, and reading one as the other would produce plausible numbers that are entirely
 * wrong. A mismatch against the expected index is reported, not silently tolerated.
 *
 * Raw bytes and the response length are printed for everything, decoded values only where
 * BMW wrote a scaling down. The length matters as much as the value: a RES_ sub-table gives
 * each field's name, type and scaling in order but no byte offsets, so the field boundaries
 * of every multi-value response stay unproven until a real length is measured against the
 * expected field count. Three independent agents hit that same wall, and only the car settles
 * it.
 */

struct survey_item {
    unsigned char ecu;
    unsigned short did;
    const char *name;       /* BMW's own German description, trimmed */
    const char *unit;
    double mul, div, add;   /* physical = raw * mul/div + add; mul < 0 means "not written down" */
    unsigned char width;    /* expected value width in bytes, 0 = multi-field/unknown */
    const char *note;       /* what we expect, or why we are asking */
};

#define U -1.0, 1.0, 0.0    /* scaling BMW left blank: print raw only */

static const struct survey_item g_survey[] = {
 /* --- DME, expected SGBD index 0F26B4 "DME-86T0 B58TUE1 SP2018" ------------------------- */
 {0x12, 0xF150, "SGBD-Index",                   "",     U,              0, "expect 0F26B4"},
 {0x12, 0x4300, "Motor-Temperatur",             "C",    0.1,1.0,-273.14, 2, "~90 warm"},
 {0x12, 0x580F, "Ansaugluft-Temperatur",        "C",    0.75,1.0,-48.0,  1, "measured 9.75 cold"},
 {0x12, 0x4402, "Oeltemperatur nach Filter",    "C",    0.75,1.0,-48.0,  2, "measured 93.75"},
 {0x12, 0x586F, "Oeldruck",                     "hPa",  U,              2, "OIL PRESSURE not temp; scaling blank in DME8, s55 says 1 hPa/bit -> expect ~2600 raw"},
 {0x12, 0x4650, "Getriebetemperatur",           "C",    0.75,1.0,-48.0,  1, "SUPERSEDED by 0x18/0x6000: this scale was inherited from the DME temperature block and never confirmed"},
 {0x12, 0x581E, "Ansaugluft-Temperatur (alt)",  "C",    0.75,1.0,-48.0,  1, "same scale as 0x580F; answers more often under dongle contention"},
 /* Further intake-air DIDs, from dme8ff_r.prg decoded off the ISTA set (EDIABAS obfuscates
  * its string table with a single-byte XOR; the key is 0xF7). dme8ff_r is this car's DME:
  * it is the only SGBD carrying 0x4402, 0x580F and 0x581E all at address 0x12, which is what
  * the car answers. The catalogue records that BMW wrote a scaling for each of these but not
  * what it is, so they print RAW ONLY on purpose. Confirm by reading one of these and 0x581E
  * in the SAME window: equal raws mean the same sensor and the same scale, which is a
  * stronger result than comparing two guessed decodes. Only then do they go in alt_dids. */
 {0x12, 0x562A, "Ansauglufttemp. Bank 2",       "C",    U,              1, "linearised+converted, bank 2: the closest sibling of 0x581E. Compare raw with 0x581E same window"},
 {0x12, 0x59D4, "Ansauglufttemp. vor DK",       "C",    U,              1, "measured BEFORE the throttle, so it may legitimately differ from 0x581E by a few degrees"},
 {0x12, 0x578C, "Ansaugluftsensor 3 Rohwert",   "C",    U,              1, "raw value of intake sensor 3, SENT interface. Raw may need its own scale"},
 {0x12, 0x583A, "Ansaugluft-Temp. bei Start",   "C",    U,              1, "latched at engine start, NOT live -- expect it to sit still while 0x581E moves"},
 {0x12, 0x5889, "Lambda-Istwert",               "",     1.0,4096.0,0.0,  2, "~1.00"},
 {0x12, 0x5816, "Lambda-Sollwert",              "",     1.0,4096.0,0.0,  2, 0},
 {0x12, 0x56D7, "Raildruck Istwert (abs)",      "MPa",  0.002,1.0,0.0,   2, "0x58F0 twin uses 0.0005 - 4x trap"},
 {0x12, 0x4201, "Umgebungsdruck",               "hPa",  0.0390625,1.0,0.0,2,"~1013"},
 {0x12, 0x4205, "Druck vor Drosselklappe",      "hPa",  20.0,256.0,0.0,  2, "pre-throttle, NOT manifold"},
 {0x12, 0x57CA, "Saugrohrdruck (true MAP)",     "",     U,              0, "scaling not yet read"},
 {0x12, 0x550D, "Prozent Alkohol im Kraftstoff","%",    0.39215686,1.0,0.0,1,"ethanol"},
 {0x12, 0x59FA, "Istzuendwinkel",               "degKW",0.75,1.0,0.0,    1, 0},
 {0x12, 0x5890, "Temp Motorkuehlerausgang",     "C",    U,              0, "radiator outlet; dT vs 0x4300"},
 {0x12, 0x4ABC, "Luftmassenfluss gefiltert",    "kg/h", 0.1,1.0,0.0,     2, 0},
 {0x12, 0x4600, "Drosselklappenwinkel",         "%",    0.0078125,1.0,0.0,2,0},
 {0x12, 0x4601, "Sollwert Drosselklappenwinkel","%",    100.0,65536.0,0.0,2,0},
 {0x12, 0x480B, "normierter Fahrpedalwinkel",   "%",    0.01220703,1.0,0.0,2,0},
 {0x12, 0x4521, "Kraftstoffmassenstrom",        "kg/h", 0.1,1.0,0.0,     2, "mass not volume"},
 {0x12, 0x480C, "Soll-Fuellung",                "%",    0.75,32.0,0.0,   2, 0},
 {0x12, 0x4AB0, "Ladedruck-Sollwert",           "",     U,              0, 0},
 {0x12, 0x5927, "Ist Position El. Wastegate",   "%",    U,              0, "BMW states the unit as % but wrote no scaling; expect 0..100 across the raw range"},
 /* --- ACSM airbag: the 6-axis IMU, at the one address already proven to answer ---------- */
 {0x01, 0xF150, "SGBD-Index",                   "",     U,              0, "expect an ACSM index"},
 {0x01, 0x4101, "Werte von den IMU Sensoren",   "",     U,              0, "12 fields: 6 axes + 6 qualifiers; LENGTH IS THE POINT"},
 /* --- RDC tyre pressure, expected index 0F1760 (0x20 is shared with a radar) ------------ */
 {0x20, 0xF150, "SGBD-Index",                   "",     U,              0, "expect 0F1760 RDCUDS; 0F2600 would be a radar - abort"},
 {0x20, 0xDCD5, "Messdatenblock GEN3 1",        "",     U,              0, "one wheel: bar=int16/1000, target, temp, corner"},
 {0x20, 0xDCD6, "Messdatenblock GEN3 2",        "",     U,              0, 0},
 {0x20, 0xDCD7, "Messdatenblock GEN3 3",        "",     U,              0, 0},
 {0x20, 0xDCD8, "Messdatenblock GEN3 4",        "",     U,              0, "expect 2344/2482/2482/2413 across the four"},
 {0x20, 0xDCD9, "RE lesen Druckcodierung",      "",     U,              0, "all 8 slots, no corner"},
 /* --- EGS gearbox, expected index 0F25D0 "8HP TU 2018" --------------------------------- */
 {0x18, 0xF150, "SGBD-Index",                   "",     U,              0, "expect 0F25D0 GSZFBCE"},
 {0x18, 0x6000, "GETRIEBEOELTEMPERATUR",        "C",    1.0,1.0,-40.0,   1, "ATF temp, and what the TRANS tile now reads; measured raw 3D -> 21 C. Note -40 here vs -48 on DME 0x4650. NOT 0x30/0x6000, which is steering rack travel -- which is why this row must stay below 0x18's F150 above"},
 /* The gearbox's other temperatures, from gszfbce.prg (same 0xF7 decode). The TRANS tile has
  * no alternate yet and these are the candidates. 0xD9D0 was already in this table below and
  * is the strongest: its oil temp is a second ATF reading on the same ECU. */
 {0x18, 0x65DF, "Substrattemperatur (LM71)",    "C",    U,              1, "hot-shutdown protection sensor: ELECTRONICS temp, not ATF. Do not feed the TRANS tile with it"},
 {0x18, 0x6210, "Kupplung Ueberhitzung + Temp", "",     U,              0, "which clutch raised CLUTCHOVERHEAT and that clutch's temperature; fault-linked, may answer only when set"},
 {0x18, 0xD9D0, "Sensorwerte vom Getriebe",     "",     U,              0, "oil temp + ECU temp + both shaft speeds -- so the oil temp here is a SECOND ATF source and the best alternate candidate for the TRANS tile. RES_ tables carry no byte offsets, so measure the LENGTH against the field count before trusting any slice"},
 {0x18, 0xDA2E, "Istgang",                      "",     U,              0, "gear 8 = 0x10, 0xFF invalid"},
 /* --- DSC chassis, expected index 0F2510 ----------------------------------------------- */
 {0x29, 0xF150, "SGBD-Index",                   "",     U,              0, "expect 0F2510 DSC_G20"},
 {0x29, 0xDBE4, "Geschwindigkeit Rad",          "",     U,              0, "4 wheel speeds + road speed, km/h /100"},
 {0x29, 0xDBE5, "Bremsdruck",                   "",     U,              0, "6 slots, bar /10"},
 {0x29, 0xDBF5, "Bremspedalweg",                "",     U,              0, "mm /100"},
 {0x29, 0xDBDA, "Querbeschleunigung",           "",     U,              0, "dsc_g11 only - may not exist here"},
 /* --- KOMBI cluster: the one J29-specific module, index 0F27B0 or 0F2820 ---------------- */
 {0x60, 0xF150, "SGBD-Index",                   "",     U,              0, "expect 0F27B0 or 0F2820 KOMB_J29"},
 {0x60, 0xD107, "Geschwindigkeit Veff",         "km/h", 1.0,10.0,0.0,    2, "true speed, no speedo tolerance"},
 {0x60, 0xD11F, "Tankinhalt",                   "",     U,              0, "multi-field: 2 senders + summed damped/undamped + phase, each l = raw/128"},
 {0x60, 0xD112, "Aussentemperatur",             "C",    1.0,2.0,-40.0,   1, "the -40 is easy to drop"},
 {0x60, 0xD122, "Gesamtwegstreckenzaehler",     "km",   1.0,1.0,0.0,     4, "odometer - read only, never write"},
 {0x60, 0xD106, "Drehzahl",                     "rpm",  1.0,1.0,0.0,     2, 0},
 /* --- NBT Evo: the head unit this code runs on, index 0F2230 ---------------------------- */
 {0x63, 0xF150, "SGBD-Index",                   "",     U,              0, "expect 0F2230 NBTEVO"},
 {0x63, 0xD030, "STATUS_SPEED",                 "",     U,              0, "4 wheel speeds + combined + GPS, 1 km/h/bit, no bus request"},
 /* --- BDC: 0x40 vs 0x41 is unresolved between two sources; ask both -------------------- */
 /* The BDC is at 0x40, settled offline: ZUORDNUNGSTABELLEUDS has six rows at ADR_INDEX 40
    carrying all three BDC variants, while 0x41 holds exactly one row, TMS3_L, a left headlamp
    driver module. The earlier 0x40-versus-0x41 disagreement turned out to be a systematic
    off-by-one in one source -- eleven unrelated ECUs all reading exactly +1 -- so 0x41 is not
    probed: it could not answer anything about the BDC and each dead read costs a 2 s timeout
    plus a tunnel reopen. */
 {0x40, 0xF150, "SGBD-Index",                   "",     U,              0, "expect a BDC index"},
 {0x40, 0x482F, "Batteriesensor IBS",           "",     U,              0, "V x0.001, signed A x0.05"},
 {0x40, 0xE2E6, "Kuehlmitteltemperatur S3",     "",     U,              0, "ahead of the radiator"},
 /* --- EPS steering and IHKA climate ---------------------------------------------------- */
 {0x30, 0xF150, "SGBD-Index",                   "",     U,              0, 0},
 {0x30, 0xDB57, "Ritzelwinkel",                 "",     U,              0, "deg /100 + angular velocity"},
 {0x30, 0xDB99, "Lenkmoment",                   "",     U,              0, "Nm /128"},
 {0x78, 0xF150, "SGBD-Index",                   "",     U,              0, 0},
 {0x78, 0xD8D9, "Klima Sensorblock",            "",     U,              0, "outside temp, humidity, coolant, refrigerant"},
};

/* One UDS read, service 0x22 only, assembled here so the table can never smuggle a write. */
static int survey_read(struct diag_link *link, unsigned ecu, unsigned did,
                       unsigned char *reply, size_t cap, unsigned *nrc)
{
    unsigned char request[3] = {0x22, (unsigned char)(did >> 8), (unsigned char)did};
    unsigned char prefix[3]  = {0x62, request[1], request[2]};
    *nrc = 0;
    return diag_link_request(link, (unsigned char)ecu, request, 3, prefix, 3, reply, cap, 300, nrc);
}

static int run_survey(const char *host)
{
    struct diag_link link;
    struct diag_link_cfg cfg;
    unsigned i, n = sizeof g_survey / sizeof g_survey[0];
    unsigned reopens = 0, ok = 0, refused = 0, skipped = 0, absent_ecu = 0;
    unsigned cur_ecu = 0x100, ecu_dead = 0;
    int void_from = 0;

    diag_link_signals();
    memset(&cfg, 0, sizeof cfg);
    cfg.host = host;
    cfg.port = 6801;
    cfg.transport = DIAG_AUTO;
    cfg.kind = DIAG_ONESHOT;
    cfg.dsi_name = "boostdeck";
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        fprintf(stderr, "diagnostics busy; close the gauge app and retry\n");
        return 1;
    }
    fprintf(stderr, "SURVEY start %u reads (auto via %s), built %s %s\n",
            n, host ? host : "discovery", __DATE__, __TIME__);
    if (!diag_link_up(&link)) {
        fprintf(stderr, "SURVEY no diagnostic link -- VOID, nothing was measured\n");
        diag_link_close(&link);
        return 1;
    }
    fprintf(stderr, "SURVEY link=%s\n", diag_link_on_most(&link) ? "MOST tunnel" : "HSFZ");

    for (i = 0; i < n && diag_running; ++i) {
        const struct survey_item *it = &g_survey[i];
        unsigned char reply[512];
        unsigned nrc = 0;
        int rc, k;

        if (it->ecu != cur_ecu) {
            cur_ecu = it->ecu;
            ecu_dead = 0;
            fprintf(stderr, "\nSURVEY ecu=%02X\n", cur_ecu);
        }
        /* An ECU whose SGBD-Index did not answer is almost certainly not fitted. Skipping the
           rest of its reads saves a 2 s timeout plus a tunnel reopen for each one. */
        if (ecu_dead) {
            fprintf(stderr, "  SKIP  %04X %-30s (ecu did not answer F150)\n", it->did, it->name);
            ++skipped;
            continue;
        }

        rc = survey_read(&link, it->ecu, it->did, reply, sizeof reply, &nrc);

        if (rc >= 3) {
            int len = rc - 3;
            ++ok;
            fprintf(stderr, "  OK    %04X len=%-3d raw=", it->did, len);
            for (k = 3; k < rc && k < 3 + 24; ++k) fprintf(stderr, "%02x", reply[k]);
            if (rc > 3 + 24) fprintf(stderr, "...");
            if (it->mul >= 0 && it->width && len >= it->width) {
                unsigned long v = 0;
                for (k = 0; k < it->width; ++k) v = (v << 8) | reply[3 + k];
                fprintf(stderr, "  = %.3f %s", (double)v * it->mul / it->div + it->add, it->unit);
            }
            fprintf(stderr, "  %s", it->name);
            if (it->note) fprintf(stderr, "   [%s]", it->note);
            fputc('\n', stderr);
        } else if (rc == -2) {
            ++refused;
            fprintf(stderr, "  NRC   %04X nrc=%02X  %s%s%s\n", it->did, nrc, it->name,
                    it->note ? "   " : "", it->note ? it->note : "");
            if (it->did == 0xF150) { ecu_dead = 0; }   /* refusal still proves the ECU is there */
        } else {
            int state;
            fprintf(stderr, "  FAIL  %04X rc=%-3d %s\n", it->did, rc, it->name);
            state = scan_recover(&link, rc, &reopens);
            if (state < 0) { void_from = 1; break; }
            if (it->did == 0xF150) {
                ecu_dead = 1;
                ++absent_ecu;
                fprintf(stderr, "  ----  ecu %02X treated as not fitted; its reads will be skipped\n",
                        it->ecu);
            }
        }
    }

    fprintf(stderr,
            "\nSURVEY done: %u answered, %u refused, %u skipped, %u ecus absent, %u reopens%s\n",
            ok, refused, skipped, absent_ecu, reopens,
            void_from ? "  -- VOID from the first unrecoverable link loss; the rest was never measured" : "");
    fprintf(stderr, "SURVEY note: len= is as important as the value -- no RES_ table carries byte\n"
                    "offsets, so multi-field boundaries stay unproven until the length is checked\n"
                    "against the expected field count.\n");
    diag_link_close(&link);
    return 0;
}

/* --notify FB.INST:FKT[,FKT...][:SECS] -- arm a MOST Notification and listen for the pushes.
   This is how the car's own TPMS screen gets its data. HmiMain3D contains
   "[CDevCarTpmStatusImpl::setNotifications] Cannot set notifications because one or more MOST
   function not initialized %i, %i, %i" -- three MOST functions, pushed not polled, which is
   why every Get on the six 040c functions of 05.00 is refused at any parameter length.

   Notification is FktID 0x001, OpType Set, parameters Control, DeviceID, FktIDList, with
   Control 0x01 meaning SetFunction: enter this DeviceID in the notification matrix for the
   listed functions. The DeviceID is our own ring address, which the DSI gives us at connect.

   We arm and then listen in one process, because the registration is ours and dies with the
   client. We do NOT send a clear on the way out: the clear Control code is not something this
   has verified, and sending an unverified Set to the car's Vehicle block to tidy up is a worse
   risk than leaving an entry that refers to a device which no longer exists. */
#define MOST_FKT_NOTIFICATION 0x001u
#define MOST_NOTIFY_SETFUNCTION 0x01u

static int run_notify(const char *spec)
{
    unsigned fb, inst, fkts[8], n_fkts = 0, secs = 20, i;
    uint8_t payload[3 + 2 * 8];
    size_t pn = 0;
    uint8_t first[MOST_INNER_MAX];
    size_t first_len = 0;
    uint32_t own_client = 0;
    uint16_t own_device = 0;
    char list[128];
    const char *p, *colon2;
    int reports, armed;

    if (sscanf(spec, "%x.%x:", &fb, &inst) != 2 || fb > 0xFF || inst > 0xFF) {
        fprintf(stderr, "Usage: --notify FB.INST:FKT[,FKT...][:SECS]   e.g. 05.00:C80,C85,CF7:30\n");
        return 2;
    }
    p = strchr(spec, ':');
    if (!p) { fprintf(stderr, "Usage: --notify FB.INST:FKT[,FKT...][:SECS]\n"); return 2; }
    ++p;
    colon2 = strchr(p, ':');
    if (colon2) {
        size_t n = (size_t)(colon2 - p);
        if (n >= sizeof list) { fprintf(stderr, "--notify: function list too long\n"); return 2; }
        memcpy(list, p, n);
        list[n] = '\0';
        secs = (unsigned)strtoul(colon2 + 1, 0, 10);
        if (secs < 1 || secs > 600) secs = 20;
    } else {
        snprintf(list, sizeof list, "%s", p);
    }
    for (p = list; *p && n_fkts < sizeof fkts / sizeof fkts[0]; ) {
        unsigned v;
        int used = 0;
        while (*p == ',' || *p == ' ') ++p;
        if (!*p) break;
        if (sscanf(p, "%x%n", &v, &used) != 1 || used == 0 || v > 0xFFF) {
            fprintf(stderr, "--notify: bad FktID near \"%s\"\n", p);
            return 2;
        }
        fkts[n_fkts++] = v;
        p += used;
    }
    if (n_fkts == 0) { fprintf(stderr, "--notify: no FktIDs\n"); return 2; }

    diag_link_signals();
    if (most_open(4000) != MOST_UP) { fprintf(stderr, "NOTIFY no MOST link\n"); return 1; }
    if (!most_own_ids(&own_client, &own_device) || own_device == 0) {
        fprintf(stderr, "NOTIFY our ring address is unknown -- cannot name a push destination\n");
        most_close();
        return 1;
    }
    fprintf(stderr, "NOTIFY own client=%lu device=%04X, arming %u function(s) on %02X.%02X for %us\n",
            (unsigned long)own_client, own_device, n_fkts, fb, inst, secs);

    payload[pn++] = (uint8_t)MOST_NOTIFY_SETFUNCTION;
    payload[pn++] = (uint8_t)(own_device >> 8);
    payload[pn++] = (uint8_t)own_device;
    for (i = 0; i < n_fkts; ++i) {
        payload[pn++] = (uint8_t)(fkts[i] >> 8);
        payload[pn++] = (uint8_t)fkts[i];
    }
    fprintf(stderr, "NOTIFY set %02X.%02X.%03X op=0 p=", fb, inst, MOST_FKT_NOTIFICATION);
    for (i = 0; i < pn; ++i) fprintf(stderr, "%02x", payload[i]);
    fputc('\n', stderr);

    armed = most_probe_fn((uint8_t)fb, (uint8_t)inst, (uint16_t)MOST_FKT_NOTIFICATION, 0,
                          payload, pn, 3000, first, sizeof first, &first_len);
    if (armed < 0) {
        fprintf(stderr, "NOTIFY the Set was not sent\n");
        most_close();
        return 1;
    }
    if (armed == 0)
        fprintf(stderr, "NOTIFY no reply to the Set -- 001 may not be implemented here; "
                        "listening anyway, since a Set needs no answer\n");

    fprintf(stderr, "NOTIFY listening %us\n", secs);
    reports = most_listen(secs * 1000u);
    fprintf(stderr, "NOTIFY done, %d report(s) while armed\n", reports);
    most_close();
    return 0;
}

/* --probe [ECU:DID[:N]] -- the least invasive question we can ask the car.
   One UDS read, N times, with the elapsed time of each. No control retries, no reopen, no
   recovery of any kind: this exists because every other diagnostic in here answers a failure
   with 8 control reads and 3 tunnel reopens, which is 33 abandoned requests per attempt and
   no way to watch a sick bus without pushing on it. Defaults to the one read this car is
   known to answer. Elapsed time is the point as much as the result: a 2000 ms failure is the
   wait floor expiring with no reply, while a fast one is an active refusal, and -3 alone
   cannot tell those apart. */
static int run_probe(const char *spec, const char *host)
{
    struct diag_link link;
    struct diag_link_cfg cfg;
    unsigned ecu = SCAN_CTRL_ECU, did = SCAN_CTRL_DID, n_reads = 1, i, ok = 0;
    /* What to send. Default a DID read (22 xx xx). Two fixed alternatives, nothing free-form:
       ECU:T sends Tester Present 3E 00 exactly (bm3's CustomROM uses 3E with subfunction 14 as
       a memory write, so the subfunction is never caller-supplied); ECU:Pxx sends OBD mode 01
       PID xx. */
    unsigned char request[3], prefix[3];
    unsigned req_n = 3, pre_n = 3;
    char kind = 'D';
    if (spec && *spec) {
        unsigned a, b, c = 1;
        char t[8] = {0};
        int got = sscanf(spec, "%x:%7[^:]:%u", &a, t, &c);
        int valid = got >= 2 && a <= 0xFF;
        if (valid && (t[0] == 'T' || t[0] == 't') && !t[1]) kind = 'T';
        else if (valid && (t[0] == 'P' || t[0] == 'p') && sscanf(t + 1, "%x", &b) == 1 && b <= 0xFF) { kind = 'P'; did = b; }
        else if (valid && sscanf(t, "%x", &b) == 1 && b <= 0xFFFF) did = b;
        else valid = 0;
        if (!valid) {
            fprintf(stderr, "Usage: --probe ECU:DID[:N] | ECU:T[:N] | ECU:Pxx[:N]   e.g. 12:F190  12:T:3  12:P0C\n");
            return 2;
        }
        ecu = a;
        if (got == 3 && c >= 1 && c <= 200) n_reads = c;
    }
    if (kind == 'T') { request[0] = 0x3E; request[1] = 0x00; prefix[0] = 0x7E; prefix[1] = 0x00; req_n = pre_n = 2; }
    else if (kind == 'P') { request[0] = 0x01; request[1] = (unsigned char)did; prefix[0] = 0x41; prefix[1] = (unsigned char)did; req_n = pre_n = 2; }
    else { request[0] = 0x22; request[1] = (unsigned char)(did >> 8); request[2] = (unsigned char)did;
           prefix[0] = 0x62; prefix[1] = request[1]; prefix[2] = request[2]; }
    diag_hsfz_verbose = 1;
    diag_link_signals();
    memset(&cfg, 0, sizeof cfg);
    cfg.host = host;
    cfg.port = 6801;
    cfg.transport = DIAG_AUTO;
    cfg.kind = DIAG_ONESHOT;
    cfg.dsi_name = "boostdeck";
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        fprintf(stderr, "diagnostics busy; close the gauge app and retry\n");
        return 1;
    }
    fprintf(stderr, "PROBE ecu=%02X %s=%04X reads=%u\n", ecu, kind == 'T' ? "tester-present" : kind == 'P' ? "obd-pid" : "did", kind == 'T' ? 0x3E00 : did, n_reads);
    if (!diag_link_up(&link)) {
        fprintf(stderr, "PROBE no link at all (neither HSFZ nor the MOST tunnel came up)\n");
        diag_link_close(&link);
        return 1;
    }
    fprintf(stderr, "PROBE link=%s\n", diag_link_on_most(&link) ? "MOST tunnel" : "HSFZ");
    for (i = 0; i < n_reads && diag_running; ++i) {
        unsigned char reply[512];
        unsigned negative = 0;
        uint64_t t0 = bd_mono_ms();
        int rc = diag_link_request(&link, ecu, request, req_n, prefix, pre_n, reply, sizeof reply,
                                   300, &negative);
        uint64_t ms = bd_mono_ms() - t0;
        if (rc >= (int)pre_n) {
            int k;
            ++ok;
            fprintf(stderr, "PROBE %u/%u ok %llu ms raw=", i+1, n_reads, (unsigned long long)ms);
            for (k = (int)pre_n; k < rc; ++k) fprintf(stderr, "%02x", reply[k]);
            fprintf(stderr, " txt=\"");
            for (k = (int)pre_n; k < rc; ++k)
                fputc(reply[k] >= 0x20 && reply[k] < 0x7F ? reply[k] : '.', stderr);
            fprintf(stderr, "\"\n");
        } else if (rc == -2) {
            ++ok;
            fprintf(stderr, "PROBE %u/%u refused %llu ms nrc=%02X  (the module answered)\n",
                    i+1, n_reads, (unsigned long long)ms, negative);
        } else {
            fprintf(stderr, "PROBE %u/%u fail %llu ms rc=%d%s\n", i+1, n_reads,
                    (unsigned long long)ms, rc,
                    rc == -1 ? "  (link lost: only a reopen clears this)" : "");
        }
    }
    fprintf(stderr, "PROBE done, %u of %u answered\n", ok, n_reads);
    diag_link_close(&link);
    return 0;
}

static int run_ecu_scan(const char *host)
{
    struct diag_link link;
    struct diag_link_cfg cfg;
    unsigned ecu, found = 0, reopens = 0, undecided = 0, void_from = 0;
    diag_link_signals();
    memset(&cfg, 0, sizeof cfg);
    cfg.host = host;
    cfg.port = 6801;
    /* HSFZ does not work from the head unit: a scan forced onto it got no answer even from
       the DME. auto reaches the MOST tunnel, which is how the gauges read DIDs, and the
       tunnel addresses any ECU. */
    cfg.transport = DIAG_AUTO;
    cfg.kind = DIAG_ONESHOT;
    cfg.dsi_name = "boostdeck";
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        fprintf(stderr, "diagnostics busy; close the gauge app and retry\n");
        return 1;
    }
    fprintf(stderr, "ECUSCAN start (auto via %s)\n", host ? host : "discovery");
    /* diag_link_init only fills in the config: diag_link_up is what opens a transport,
       trying HSFZ and falling back to the tunnel. Without it every request goes out with no
       link at all, which is how this scan reported an empty bus twice over. */
    if (!diag_link_up(&link)) {
        fprintf(stderr, "no diagnostic link (neither HSFZ nor the MOST tunnel came up)\n");
        diag_link_close(&link);
        return 1;
    }
    fprintf(stderr, "ECUSCAN link=%s\n", diag_link_on_most(&link) ? "MOST tunnel" : "HSFZ");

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
        } else if (n < 0) {
            /* Not "absent": unmeasured until the control says the link survived it. One
               unanswered address latches the link, and every address after it then returns
               -1 untried -- which is how this scan once reported seventeen modules and, on
               the same car, four. */
            int state = scan_recover(&link, n, &reopens);
            if (state < 0) {
                fprintf(stderr, "ECU %02X..FF never measured\n", ecu);
                void_from = 1;
                break;
            }
            if (state == 0) {
                fprintf(stderr, "ECU %02X undecided (link had died; retrying it)\n", ecu);
                ++undecided;
                --ecu;      /* the link is back: ask this address again before moving on */
                continue;
            }
        } else if (n >= 0) {
            int i;
            fprintf(stderr, "ECU %02X present, VIN=", ecu);
            for (i = 3; i < n; ++i)
                fputc(reply[i] >= 0x20 && reply[i] < 0x7F ? reply[i] : '.', stderr);
            fputc('\n', stderr);
            ++found;
        }
    }
    /* ECU 0x12 is the DME, which this car certainly answers -- the gauges read it. Its
       absence means the transport never reached the bus, so an empty result is void
       rather than negative, which is how a broken HSFZ link first read as "no ECUs". */
    fprintf(stderr, "ECUSCAN done, %u present, %u undecided, %u reopens%s\n", found, undecided, reopens,
            void_from ? "  -- VOID: the link could not be rebuilt; the rest was never measured" :
            found == 0 ? "  -- VOID: the DME did not answer, so the bus was never reached" : "");
    diag_link_close(&link);
    return 0;
}

/* --did-scan ECUS:LO-HI -- every DID in a range off one or more ECUs, raw, timestamped.
   ECUS is a comma-separated list of hex addresses, so a sweep across the whole bus is one
   process on one link: the tunnel bring-up and the oneshot reservation cost far more than
   the requests do, and one process per ECU meant paying both eighteen times over.

   Transport is auto, not HSFZ. HSFZ does not work from the head unit -- a scan forced onto
   it got no answer even from the DME -- and --host was never needed for the tunnel, which
   is the same mistake that had --ecu-scan reporting an empty bus three times.

   Payloads go back raw AND as ASCII. Nothing is scaled: the DME's scaling does not apply to
   another module, so numeric correlation still happens offline. But the identification block
   (F190-F19F) is text by definition, and rendering it here is what turns a sweep into a list
   of module names. Negative replies are printed too: "served but refused" and "no answer at
   all" are different facts about a module, and collapsing them loses the DME. */
static int run_did_scan(const char *spec, const char *host)
{
    struct diag_link link;
    struct diag_link_cfg cfg;
    unsigned ecus[64], n_ecus = 0, lo, hi, did, e, answered = 0, refused = 0;
    unsigned reopens = 0, silent = 0, undecided = 0, void_from = 0;
    const char *colon = strrchr(spec, ':');
    const char *p = spec;
    char list[256];
    size_t llen;

    if (!colon || sscanf(colon + 1, "%x-%x", &lo, &hi) != 2 ||
        lo > 0xFFFF || hi > 0xFFFF || hi < lo) {
        fprintf(stderr, "Usage: --did-scan ECU[,ECU...]:LO-HI   e.g. 33:4000-4FFF  12,01,E0:F190-F19F\n");
        return 2;
    }
    llen = (size_t)(colon - spec);
    if (llen == 0 || llen >= sizeof list) {
        fprintf(stderr, "Usage: --did-scan ECU[,ECU...]:LO-HI\n");
        return 2;
    }
    memcpy(list, spec, llen);
    list[llen] = '\0';
    for (p = list; *p && n_ecus < sizeof ecus / sizeof ecus[0]; ) {
        unsigned v;
        int used = 0;
        while (*p == ',' || *p == ' ') ++p;
        if (!*p) break;
        if (sscanf(p, "%x%n", &v, &used) != 1 || used == 0 || v > 0xFF) {
            fprintf(stderr, "--did-scan: bad ECU address near \"%s\"\n", p);
            return 2;
        }
        ecus[n_ecus++] = v;
        p += used;
    }
    if (n_ecus == 0) { fprintf(stderr, "--did-scan: no ECU addresses\n"); return 2; }

    diag_link_signals();
    memset(&cfg, 0, sizeof cfg);
    cfg.host = host;
    cfg.port = 6801;
    cfg.transport = DIAG_AUTO;
    cfg.kind = DIAG_ONESHOT;
    cfg.dsi_name = "boostdeck";
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        fprintf(stderr, "diagnostics busy; close the gauge app and retry\n");
        return 1;
    }
    fprintf(stderr, "DIDSCAN start ecus=%u range=%04X-%04X (auto via %s)\n",
            n_ecus, lo, hi, host ? host : "discovery");
    if (!diag_link_up(&link)) {
        fprintf(stderr, "no diagnostic link (neither HSFZ nor the MOST tunnel came up)\n");
        diag_link_close(&link);
        return 1;
    }
    fprintf(stderr, "DIDSCAN link=%s\n", diag_link_on_most(&link) ? "MOST tunnel" : "HSFZ");

    for (e = 0; e < n_ecus && diag_running; ++e) {
        unsigned ecu = ecus[e], a = 0, r = 0;
        fprintf(stderr, "DIDECU %02X begin\n", ecu);
        for (did = lo; did <= hi && diag_running; ++did) {
            unsigned char request[] = {0x22, (unsigned char)(did >> 8), (unsigned char)did};
            unsigned char prefix[] = {0x62, request[1], request[2]};
            unsigned char reply[512];
            unsigned negative = 0;
            int n = diag_link_request(&link, ecu, request, 3, prefix, 3, reply, sizeof reply,
                                      200, &negative);
            if (n == -2) {
                /* A refusal is a module answering. NRC 31 means "this ECU does not serve
                   that DID", which still proves the ECU is there and the link reached it. */
                fprintf(stderr, "DIDN  t=%llu ecu=%02X did=%04X nrc=%02X\n",
                        (unsigned long long)bd_mono_ms(), ecu, did, negative);
                ++r; ++refused;
            } else if (n < 0) {
                /* Neither a reply nor a refusal. Print the return code, then ask the control
                   whether the link is still alive -- silence from a live link is the module's,
                   silence from a dead one is ours and means nothing. */
                int state;
                fprintf(stderr, "DIDX  t=%llu ecu=%02X did=%04X rc=%d\n",
                        (unsigned long long)bd_mono_ms(), ecu, did, n);
                state = scan_recover(&link, n, &reopens);
                if (state < 0) { void_from = 1; break; }
                if (state == 0) ++undecided;
                else ++silent;
            } else if (n >= 3) {
                int i;
                ++a; ++answered;
                fprintf(stderr, "DIDR  t=%llu ecu=%02X did=%04X raw=",
                        (unsigned long long)bd_mono_ms(), ecu, did);
                for (i = 3; i < n; ++i) fprintf(stderr, "%02x", reply[i]);
                fprintf(stderr, " txt=\"");
                for (i = 3; i < n; ++i)
                    fputc(reply[i] >= 0x20 && reply[i] < 0x7F ? reply[i] : '.', stderr);
                fprintf(stderr, "\"\n");
            }
        }
        fprintf(stderr, "DIDECU %02X end answered=%u refused=%u%s\n", ecu, a, r,
                (a == 0 && r == 0) ? "  -- no answer (link checked)" : "");
        if (void_from) break;
    }
    /* A non-answer is only reportable at all where the control answered afterwards; anything
       measured on a link that had died is undecided, never folded into a negative result.
       Even then it is "no answer", not "absent": on a contended bus a present module can miss
       a request, so absence is a claim only a quiet bus supports. */
    fprintf(stderr, "DIDSCAN done, %u answered, %u refused, %u noanswer, %u undecided, %u reopens%s\n",
            answered, refused, silent, undecided, reopens,
            void_from ? "  -- VOID: the link could not be rebuilt; the rest was never measured" : "");
    if (silent)
        fprintf(stderr, "DIDSCAN note: noanswer is not absence -- a contended bus drops requests "
                        "from modules that are present\n");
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

static const unsigned dump_dids[] = {0x4201,0x4205,0x5889,0x4402,0x581e,0x6000,0x56d7,0x586f,0x4300};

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

/* --track FB.INST.FKT[,...][:SECS] -- the same few ring functions and all the DIDs, sampled
   repeatedly on one clock, so each becomes a series rather than a point.

   A single reading cannot tell a live field from a constant that happens to equal the signal
   right now: 40.01 fkt C16 matched intake-air temperature to 0.00% across 88,000 candidate
   fields and turned out never to change at all. Over a warm-up a real field tracks its signal
   and a constant does not, which is a difference no tolerance threshold can fake. A counter
   tracks elapsed time instead, and falls out of the same comparison.

   Functions are visited grouped by block so each cycle costs one retarget per block rather
   than one per function. Read-only: Get, and the DID reads the gauges already make. */
#define TRACK_MAX 24

struct track_fn { unsigned char fb, inst; unsigned short fkt; };

static int track_parse(const char *spec, struct track_fn *out, unsigned *n_out, unsigned *secs)
{
    const char *p = spec;
    unsigned n = 0;
    *secs = 900;
    while (*p && n < TRACK_MAX) {
        unsigned fb, inst, fkt;
        if (sscanf(p, "%x.%x.%x", &fb, &inst, &fkt) != 3 || fb > 0xFF || inst > 0xFF || fkt > 0xFFF)
            return -1;
        out[n].fb = (unsigned char)fb;
        out[n].inst = (unsigned char)inst;
        out[n].fkt = (unsigned short)fkt;
        ++n;
        while (*p && *p != ',' && *p != ':') ++p;
        if (*p == ':') { *secs = number(p + 1, 5, 7200); break; }
        if (*p == ',') ++p; else break;
    }
    if (n == 0) return -1;
    *n_out = n;
    return 0;
}

static int run_track(const char *spec)
{
    struct track_fn fns[TRACK_MAX];
    unsigned n = 0, secs = 900, i, j, cycle = 0;
    uint64_t deadline;
    int cur_fb = -1, cur_inst = -1;

    if (track_parse(spec, fns, &n, &secs) != 0) {
        fprintf(stderr, "Usage: --track FB.INST.FKT[,FB.INST.FKT...][:SECS]\n"
                        "   e.g. --track 05.00.C09,05.00.C18,40.01.C16:600\n");
        return 2;
    }
    /* Grouped by block, so a cycle pays one retarget per block, not one per function. */
    for (i = 0; i + 1 < n; ++i)
        for (j = i + 1; j < n; ++j)
            if ((fns[j].fb < fns[i].fb) ||
                (fns[j].fb == fns[i].fb && fns[j].inst < fns[i].inst)) {
                struct track_fn t = fns[i]; fns[i] = fns[j]; fns[j] = t;
            }

    most_set_target(0x06, 0xF0);
    if (most_open(6000) != MOST_UP) { fprintf(stderr, "MOST open failed (tunnel 06.F0)\n"); return 1; }
    deadline = bd_mono_ms() + (uint64_t)secs * 1000u;
    fprintf(stderr, "TRACK t=%llu functions=%u secs=%u\n",
            (unsigned long long)bd_mono_ms(), n, secs);
    for (i = 0; i < n; ++i)
        fprintf(stderr, "TRACKFN blk=%02X.%02X fkt=%03X\n",
                (unsigned)fns[i].fb, (unsigned)fns[i].inst, (unsigned)fns[i].fkt);

    while (diag_running && bd_mono_ms() < deadline) {
        fprintf(stderr, "CYCLE n=%u t=%llu\n", cycle, (unsigned long long)bd_mono_ms());
        if (most_retarget(0x06, 0xF0, 2000) == 0) dump_did_pass("track");
        cur_fb = cur_inst = -1;
        for (i = 0; i < n && diag_running && bd_mono_ms() < deadline; ++i) {
            if ((int)fns[i].fb != cur_fb || (int)fns[i].inst != cur_inst) {
                if (most_retarget(fns[i].fb, fns[i].inst, 2000) != 0) {
                    fprintf(stderr, "TRACKFAIL blk=%02X.%02X reason=no-target\n",
                            (unsigned)fns[i].fb, (unsigned)fns[i].inst);
                    cur_fb = cur_inst = -1;
                    continue;
                }
                cur_fb = fns[i].fb; cur_inst = fns[i].inst;
            }
            fprintf(stderr, "TFN t=%llu blk=%02X.%02X fkt=%03X\n",
                    (unsigned long long)bd_mono_ms(), (unsigned)fns[i].fb,
                    (unsigned)fns[i].inst, (unsigned)fns[i].fkt);
            most_probe_fn(fns[i].fb, fns[i].inst, fns[i].fkt, 1, 0, 0, 350, 0, 0, 0);
        }
        ++cycle;
    }
    fprintf(stderr, "TRACKEND t=%llu cycles=%u\n", (unsigned long long)bd_mono_ms(), cycle);
    most_close();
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

int main(int argc, char **argv) {
#ifdef __QNX__
    if (argc==2 && !strcmp(argv[1],"--alert-tone")) return boost_alert_tone();
#endif
    const char *host = 0;
    unsigned port = 6801, udp_port = BD_UDP_PORT, cycles = 0, count = 0, i;
    int demo = 0, sock, active = -1, no_trans = 0, session = 0, scanned = 0, transport = DIAG_AUTO, most_lost = 0;
    struct diag_link link;
    struct diag_link_cfg cfg;
    pid_t parent = getppid();
    unsigned char c02_order[4] = {0, 1, 2, 3};
    struct sockaddr_in dest;
    bd_frame f;
    uint64_t observed[BD_FRAME_COUNT] = {0};
    double ambient = 0;
    uint64_t ambient_time = 0;
    int have_ambient = 0;
    unsigned did_values = 0;
    const unsigned tick_ms = 35;
    const unsigned minimum_idle_ms = 3;
    const unsigned read_retry_ms = 2000;
    /* Each slow signal has its own deadline. Stagger temperature reads
     * after the first scan so they do not delay the fast gauges together. */
    /* A90 (B58) DIDs; see source/docs/A90.md for how each was validated. All DME-side except
     * transmission -- do not restore the old "all DME-side" claim, it is what the stale
     * no_trans comment below used to repeat.
     * 0x4402 oil temp and 0x4650 transmission replace 0x4a49 (answers FFFF here) and
     * 0xda12 (EGS-side on the F/G series). The transmission tile has since moved to the
     * gearbox's own 0x6000 on ECU 0x18, which this car answers through the tunnel -- see
     * test_non_dme_ecu_reaches_the_bus. Every other signal is still DME-side. */
    /* Not const: a DID and its alternate swap places once the alternate answers, so the
     * pair converges on whichever this car actually serves instead of paying for the dead
     * one on every cycle forever. Both members of a pair must map to the same tile. */
    unsigned dids[] = {0x4201,0x4205,0x5889,0x4402,0x581e,0x6000,0x56d7,0x586f,0x4300};
    /* Position in dids[] fixes the tile: index i feeds f.value[i-1], so an entry can be
     * swapped but never inserted. Each DID carries the ECU it must be asked on -- the
     * transmission answers 0x6000 on gszfbce (0x18), everything else is the DME.
     * alt_dids[] is a second DID for the same tile on the same ECU, tried only when the
     * first is answered-but-unavailable (rc 0); a busy or lost link is left to the
     * existing back-off rather than spending another request on a loaded gateway.
     * Intake air has one: 0x581E answered 6 of 10 reads with the dongle fitted where
     * 0x580F needed the dongle quiet, and both carry the same measured 0.75/-48 scale.
     * Transmission deliberately has none: 0x4650's 0.75/-48 scaling was inherited from
     * the DME temperature block and never confirmed, so falling back to it would put a
     * plausible-looking wrong number on the tile instead of a blank. */
    const unsigned ecus[]     = {0x12,0x12,0x12,0x12,0x12,0x18,0x12,0x12,0x12};
    /* Up to BD_MAX_ALTS alternates per tile, 0-terminated, all on the same ECU as the
     * primary. Only ONE is tried per cycle and the starting point rotates, so a tile costs
     * at most two reads per cycle however many alternates it has -- three alternates tried
     * eagerly would be four reads a cycle on a bus that already refuses most of them. Over
     * successive cycles every alternate still gets its turn, and the swap below makes the
     * one that answers the new primary, so a car that serves only the third settles on it.
     * Candidates are added here only once the car has confirmed BOTH that the DID answers
     * and what its scaling is; see the survey table for the ones still being probed. */
    unsigned alt_dids[][BD_MAX_ALTS] = {
        {0},              /* 0 ambient 0x4201  */
        {0},              /* 1 boost   0x4205  */
        {0},              /* 2 AFR     0x5889  */
        {0},              /* 3 oil T   0x4402  */
        {0x580f, 0, 0},   /* 4 IAT     0x581E -- same 0.75/-48 scale, confirmed on the car */
        {0},              /* 5 trans   0x18/0x6000 -- candidates still being probed */
        {0},              /* 6 rail    0x56D7  */
        {0},              /* 7 oil p   0x586F  */
        {0}               /* 8 coolant 0x4300  */
    };
    unsigned alt_next[sizeof dids / sizeof dids[0]];
    /* Every loop bound below is sizeof dids, so a tenth DID added without extending these
     * two would read past their ends silently. Same idiom as bd_channels_fit_mask. */
    typedef char ecus_match_dids[sizeof ecus == sizeof dids ? 1 : -1];
    typedef char alts_match_dids[sizeof alt_dids / BD_MAX_ALTS == sizeof dids ? 1 : -1];
    (void)sizeof(ecus_match_dids); (void)sizeof(alts_match_dids);
    memset(alt_next, 0, sizeof alt_next);
    /* A failed read ends the scan, so under contention the DIDs below the first failure are
     * never attempted and the temperatures, which sit at the bottom, get no reading at all.
     * Once scans keep ending early, lead with the temperatures instead.
     * Ambient stays immediately before boost in both orders: boost rejects an ambient
     * reading older than 1800 ms. */
    static const unsigned fast_first[]  = {0,1,2,3,4,5,6,7,8};
    static const unsigned temps_first[] = {3,4,5,8,0,1,2,6,7};
    unsigned order_buf[sizeof dids/sizeof dids[0]];
    unsigned misses = 0, slot, rotate = 0;
    enum { SCAN_DEGRADED_MISSES = 6, SCAN_MISS_CAP = 12, SCAN_TEMPS = 4 };
    const unsigned periods[] = {1000,0,0,2000,2000,2000,0,0,2000};
    const unsigned first_delay[] = {900,0,0,1400,500,1150,0,0,1700};
    uint64_t due[sizeof dids/sizeof dids[0]] = {0};
    uint64_t failed_until[sizeof dids/sizeof dids[0]] = {0};
    int ethanol=0, diesel=0, tyres=0, udp_port_given=0, cycles_given=0;
    unsigned tyre_period=TYRE_PERIOD_MS;
    int check_fuel_support=1, fuel_supported=1;
    uint64_t next_hud=0;
    unsigned selected=(1u << 8) - 1;
    uint64_t next_ethanol=0;
    uint64_t obd_due[sizeof obd_pids/sizeof obd_pids[0]] = {0};
    uint64_t obd_failed_until[sizeof obd_pids/sizeof obd_pids[0]] = {0};
    for (i = 1; i < (unsigned)argc; ++i) {
        if (!strcmp(argv[i], "--demo")) demo = 1;
        else if (!strcmp(argv[i], "--ethanol")) ethanol = 1;
        else if (!strcmp(argv[i], "--extended")) selected |= (1u << BD_OIL_TEMP) | (1u << BD_BATTERY);
        else if (!strcmp(argv[i], "--diesel")) diesel=1;
        else if (!strcmp(argv[i], "--signals") && i+1 < (unsigned)argc)
            selected=number(argv[++i],1,(1u << BD_FRAME_COUNT)-1);
        else if (!strcmp(argv[i], "--session")) session = 1;
        else if (!strcmp(argv[i], "--trace")) trace_reads = 1;
        else if (!strcmp(argv[i], "--ring")) ring_dump = 1;
        else if (!strcmp(argv[i], "--mfn") && i+1 < (unsigned)argc) mfn_spec = argv[++i];
        else if (!strcmp(argv[i], "--scan") && i+1 < (unsigned)argc) scan_spec = argv[++i];
        else if (!strcmp(argv[i], "--listen") && i+1 < (unsigned)argc) listen_spec = argv[++i];
        else if (!strcmp(argv[i], "--strings") && i+1 < (unsigned)argc) strings_spec = argv[++i];
        else if (!strcmp(argv[i], "--version")) {
            printf("boostdeck-collector built %s %s\n", __DATE__, __TIME__);
            return 0;
        }
        else if (!strcmp(argv[i], "--ecu-scan")) ecu_scan = 1;
        else if (!strcmp(argv[i], "--survey")) survey = 1;
        else if (!strcmp(argv[i], "--notify") && i+1 < (unsigned)argc) notify_spec = argv[++i];
        else if (!strcmp(argv[i], "--probe")) {
            probe_spec = i + 1 < (unsigned)argc && argv[i + 1][0] != '-' ? argv[++i] : "";
        }
        else if (!strcmp(argv[i], "--track") && i+1 < (unsigned)argc) track_spec = argv[++i];
        else if (!strcmp(argv[i], "--did-scan") && i+1 < (unsigned)argc) didscan_spec = argv[++i];
        else if (!strcmp(argv[i], "--dump-ring")) {
            dump_spec = i + 1 < (unsigned)argc && argv[i + 1][0] != '-' ? argv[++i] : "";
        }
        else if (!strcmp(argv[i], "--tyres")) {
            tyres = 1;
            if (i + 1 < (unsigned)argc && argv[i + 1][0] != '-')
                tyre_period = number(argv[++i], 200, 600000);
        }
        else if (!strcmp(argv[i], "--c02-order") && i+1 < (unsigned)argc) {
            /* Four digits: the C02 word index for FL, FR, RL, RR. Must be a permutation. */
            const char *o = argv[++i];
            unsigned c, used = 0;
            for (c = 0; c < 4 && o[c] >= '0' && o[c] <= '3' && !(used & (1u << (o[c] - '0'))); ++c) {
                used |= 1u << (o[c] - '0');
                c02_order[c] = (unsigned char)(o[c] - '0');
            }
            if (c != 4 || o[4]) { fprintf(stderr, "--c02-order needs a permutation of 0123, e.g. 0231\n"); return 2; }
        }
        else if (!strcmp(argv[i], "--no-trans")) no_trans = 1;
        else if (!strcmp(argv[i], "--host") && i+1 < (unsigned)argc) host = argv[++i];
        else if (!strcmp(argv[i], "--port") && i+1 < (unsigned)argc) port = number(argv[++i],1,65535);
        else if (!strcmp(argv[i], "--udp-port") && i+1 < (unsigned)argc) { udp_port = number(argv[++i],1,65535); udp_port_given = 1; }
        else if (!strcmp(argv[i], "--cycles") && i+1 < (unsigned)argc) { cycles = number(argv[++i],1,1000000); cycles_given = 1; }
        else if (!strcmp(argv[i], "--transport") && i+1 < (unsigned)argc && !strcmp(argv[i+1], "auto")) ++i;
        else if (!strcmp(argv[i], "--transport") && i+1 < (unsigned)argc && !strcmp(argv[i+1], "hsfz")) { transport = DIAG_HSFZ; ++i; }
        else if (!strcmp(argv[i], "--transport") && i+1 < (unsigned)argc && !strcmp(argv[i+1], "most")) { transport = DIAG_MOST; ++i; }
        else { fprintf(stderr, "Usage: %s (--host IPv4 | --demo) [--transport auto|hsfz|most] [--port 6801] [--udp-port 42860] [--cycles N] [--no-trans] [--trace] [--session] [--scan FB.INST] [--dump-ring [SECS]] [--track FB.INST.FKT[,...][:SECS]] [--strings PATH[:MINLEN]] [--version] [--survey] [--probe ECU:DID[:N]] [--notify FB.INST:FKT[,FKT...][:SECS]] [--ecu-scan] [--did-scan ECU[,ECU...]:LO-HI] [--mfn FB.INST.FKT.OP[:hex]] [--listen FB.INST[:SECS]] [--tyres [PERIOD_MS]] [--c02-order FL,FR,RL,RR word indices e.g. 0231]\n", argv[0]); return 2; }
    }
    /* Reads a file and nothing else: no vehicle link, so it runs before the link is set up
       and without --host or --demo. */
    if (strings_spec) { diag_link_signals(); return run_strings(strings_spec); }
    /* Its own port unless --udp-port names one, and no gateway, host or session: the tyre
       worker is a ring client only. */
    if (tyres) {
        diag_link_signals();
        return run_tyres(tyre_period, udp_port_given ? udp_port : BD_TYRE_PORT, cycles_given ? cycles : 0, c02_order);
    }
    if (host && demo) { fprintf(stderr, "Choose --host or --demo, never both.\n"); return 2; }
    if (!host && !demo && transport == DIAG_HSFZ) { fprintf(stderr, "--transport hsfz needs --host.\n"); return 2; }
    if (native_android_auto_installed()) transport = DIAG_HSFZ;
    if (transport == DIAG_MOST) host = 0;
    memset(&cfg, 0, sizeof cfg);
    cfg.host = host; cfg.port = port; cfg.transport = transport; cfg.kind = DIAG_LOOP;
    cfg.dsi_name = "boostdeck"; cfg.session = session;
    diag_link_signals();
    if (trace_reads) most_log_level(MOST_LOG_I);
    if (ring_dump) most_log_level(MOST_LOG_D);
    if (survey) return run_survey(host);
    if (notify_spec) return run_notify(notify_spec);
    if (probe_spec) return run_probe(probe_spec, host);
    if (ecu_scan) return run_ecu_scan(host);
    if (didscan_spec) return run_did_scan(didscan_spec, host);
    if (mfn_spec) return run_mfn(mfn_spec);
    if (scan_spec) return run_scan(scan_spec);
    if (dump_spec) return run_dump_ring(dump_spec);
    if (track_spec) return run_track(track_spec);
    if (listen_spec) return run_listen(listen_spec);
    if (session && (parent <= 1 || demo)) return 2;
    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) { perror("UDP socket"); return 1; }
    if (!demo) {
        active = gauge_bind(BOOST_ACTIVE_PORT);
        if (active < 0) {
            if (errno != EADDRINUSE) { perror("BoostDeck HUD sharing socket"); close(sock); return 1; }
            fputs("BoostDeck HUD sharing port already in use. Collecting gauges without HUD sharing.\n", stderr);
            session = cfg.session = 1; /* arbitrate diagnostic traffic even without the HUD marker */
        }
    }
    diag_link_init(&link, &cfg);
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
            f.valid=(1u<<BD_FRAME_COUNT)-1;
            for (i=0;i<BD_FRAME_COUNT;++i) observed[i]=bd_mono_ms();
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
                i = order[slot];
                /* Check the alternate too: dids[i] can swap with alt_dids[i], so matching
                 * only the primary would silently stop recognising the slot if TRANS ever
                 * gains an alternate. TRANS has none today, so this changes nothing now. */
                if (diesel && dids[i] != DID_TRANS && !slot_has_did(alt_dids[i], DID_TRANS)) continue;
                if (!(selected & (1u << (i ? i-1 : BD_BOOST)))) continue;
                /* DID_TRANS is the EGS read now (0x18/0x6000), not the DME's 0x4650. This
                 * comment used to claim the opposite. --no-trans exists precisely so a car
                 * whose gearbox does not answer can drop the tile and keep the rest. */
                if (no_trans && (dids[i] == DID_TRANS || slot_has_did(alt_dids[i], DID_TRANS))) continue;
                if (start < failed_until[i]) continue;
                if (ecu_parked(ecus[i], start)) continue;
                if (!full_scan && periods[i] && start < due[i]) continue;
                if (full_scan) due[i]=start+first_delay[i];
                else if (periods[i]) {
                    due[i]+=periods[i];
                    if (due[i]<=start) due[i]=start+periods[i];
                }
                /* Preserve values supplied by OBD while retrying the preferred DID. */
                kept = i ? f.valid & did_values & (1u << (i-1)) : 0;
                f.valid &= ~kept;
                rc = read_did(&link, ecus[i], dids[i], &v);
                if (rc == 0) {
                    unsigned n = 0;
                    while (n < BD_MAX_ALTS && alt_dids[i][n]) ++n;
                    if (n) {
                        /* One alternate this cycle, rotating. The swap promotes whichever
                         * answered so the next cycle asks it first; self-correcting, since a
                         * new primary that starts failing swaps back at the cost of one read. */
                        const unsigned a = alt_next[i] % n;
                        alt_next[i] = (alt_next[i] + 1u) % n;
                        rc = read_did(&link, ecus[i], alt_dids[i][a], &v);
                        if (rc > 0) {
                            const unsigned was = dids[i];
                            dids[i] = alt_dids[i][a];
                            alt_dids[i][a] = was;
                        }
                    }
                }
                ecu_outcome(ecus[i], rc, link.last_kind);
                if (rc == -3 || rc == -4) { /* skip it for a while; a value still fresh stays shown */
                    failed_until[i] = bd_mono_ms()+read_retry_ms;
                    if (kept) {
                        uint64_t age = bd_mono_ms()-observed[i-1];
                        f.age_ms[i-1] = age > 999999 ? 999999 : (unsigned)age;
                        f.valid |= kept;
                        if (!bd_is_fresh(&f, i-1, 0)) f.valid &= ~kept;
                    }
                    continue;
                }
                if (rc < 0) {
                    diag_link_drop(&link);
                    if (diag_link_lost(&link)) { most_lost = 1; diag_running = 0; }
                    else if (session) failed_until[i]=bd_mono_ms()+read_retry_ms;
                    else {
                        f.valid=0;
                        have_ambient=0;
                    }
                    stopped = 1;
                    break;
                }
                if (!rc) failed_until[i]=bd_mono_ms()+read_retry_ms;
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
                did_values |= 1u << (i-1);
                f.value[i-1]=v; observed[i-1]=bd_mono_ms(); f.valid |= 1u << (i-1);
                /* A tunnel read is slow, so each new value goes out at once. */
                if (diag_link_on_most(&link) && !send_frame(sock,&dest,&f,observed)) { perror("send frame"); diag_running=0; }
            }
            /* A scan that ended early means the DIDs below the failure were not attempted.
               Decay rather than reset, so one complete scan between refusals does not flip
               the order back and forth. */
            if (stopped) { if (misses < SCAN_MISS_CAP) ++misses; }
            else if (misses) --misses;
            for (i=0; up && !stopped && diag_running &&
                      i < sizeof obd_pids / sizeof obd_pids[0]; ++i) {
                const unsigned k = obd_pids[i].slot;
                double v = 0;
                int rc;
                const unsigned wanted = selected | (diesel && (selected & (1u<<BD_BOOST)) ?
                                                         (1u<<BD_BARO) : 0);
                if (!(wanted & (1u<<k)) || (obd_pids[i].diesel_only && !diesel)) continue;
                const int fallback = !diesel && (k == BD_COOLANT || k == BD_RAIL);
                if (fallback && (did_values & f.valid & (1u<<k)) &&
                    bd_mono_ms()-observed[k] < (k == BD_RAIL ? BD_STALE_MS : BD_TEMP_STALE_MS)) continue;
                if (start < obd_due[i] || start < obd_failed_until[i]) continue;
                if (ecu_parked(0x12, start)) continue;   /* read_pid and read_fuel_rate ask the DME */
                if (full_scan && i && !obd_due[i] && !fallback) {
                    obd_due[i]=start+100+i*65;
                    continue;
                }
                obd_due[i]=start+2000;
                rc = k == BD_FUEL_RATE ? read_fuel_rate(&link,&check_fuel_support,&fuel_supported,&v) :
                                         read_pid(&link,obd_pids[i].pid,&v);
                ecu_outcome(0x12, rc, link.last_kind);
                if (rc == -3 || rc == -4) { obd_failed_until[i]=bd_mono_ms()+read_retry_ms; continue; }
                if (rc < 0) {
                    diag_link_drop(&link);
                    if (diag_link_lost(&link)) { most_lost = 1; diag_running = 0; }
                    else if (session) obd_failed_until[i]=bd_mono_ms()+read_retry_ms;
                    else {
                        f.valid=0;
                        have_ambient=0;
                    }
                    break;
                }
                if (!rc) { f.valid &= ~(1u<<k); continue; }
                did_values &= ~(1u << k);
                if (k == BD_BOOST) {
                    if (!(f.valid & (1u<<BD_BARO)) || bd_mono_ms()-observed[BD_BARO]>=BD_TEMP_STALE_MS)
                        continue;
                    v=(v-f.value[BD_BARO])*.145037738;
                }
                f.value[k]=v; observed[k]=bd_mono_ms(); f.valid |= 1u << k;
                if (diag_link_on_most(&link) && !send_frame(sock,&dest,&f,observed)) { perror("send frame"); diag_running=0; }
            }
            // Supply RPM over the existing HSFZ connection only while HUD needs it.
            // Boost is shared from the dashboard's selected signals, with the same freshness rule.
            if (active >= 0 && start >= next_hud) {
                next_hud = bd_mono_ms() + 150;
                if (link.fd >= 0 && diag_running && gauge_active(HUD_TELEMETRY_PORT)) {
                    double rpm;
                    int read = read_pid(&link, 0x0c, &rpm);
                    struct hud_telemetry sample = { bd_mono_ms(), BOOST_ACTIVE_PORT, 0, 0, 0 };
                    if (read == 1) {
                        sample.rpm = (unsigned)rpm;
                        sample.valid = HUD_SAMPLE_RPM;
                    } else if (read == -1) diag_link_drop(&link);
                    if ((f.valid & (1u << BD_BOOST)) && sample.sampled_ms - observed[BD_BOOST] < 1100) {
                        sample.boost_tenths = (int)round(f.value[BD_BOOST] * 10);
                        sample.valid |= HUD_SAMPLE_BOOST;
                    }
                    gauge_publish(active, &sample);
                }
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
    if (active >= 0) close(active);
    return most_lost ? 1 : 0;
}
