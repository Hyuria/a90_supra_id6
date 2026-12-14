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

#include <fcntl.h>

/* The result is out: end the plugin's pipe now, before the link's bounded close. */
static void result_done(void) {
    int null;
    fflush(stdout);
    null = open("/dev/null", O_WRONLY);
    if (null >= 0) { dup2(null, 1); close(null); }
}

#include "most/most_link.h"

static void code_wait(unsigned ms) {
    const uint64_t until=bd_mono_ms()+ms;
    uint64_t now;
    while (diag_running && (now=bd_mono_ms())<until) poll(0,0,(int)(until-now));
}

static void restore_code_session(struct diag_link *link) {
    const unsigned char request[]={0x10,0x01}, prefix[]={0x50,0x01};
    unsigned char response[16];
    unsigned negative;
    (void)diag_link_request(link,0x12,request,sizeof request,prefix,sizeof prefix,
                            response,sizeof response,2000,&negative);
    diag_link_pin(link,0);
}

/* Include active, pending, confirmed and historical failure bits, plus warnings. */
/* 0x0C (pending/confirmed) is upstream 0.7.20's fallback when the DME refuses the 0xAF mask with NRC 31. */
enum { fault_status = 0xaf, bmw_fault_status = 0x0c };

static int read_codes(struct diag_link *link, unsigned char *reply, unsigned capacity,
                      unsigned *negative, int trace, unsigned mask) {
    const unsigned char request[]={0x19,0x02,(unsigned char)mask}, prefix[]={0x59,0x02};
    const int count=diag_link_request(link,0x12,request,sizeof request,prefix,sizeof prefix,
                                      reply,capacity,3500,negative);   /* upstream 0.7.20 */
    if (trace) {
        if (count<0) {
            if (count==-2) fprintf(stderr,"DME 12 19 02 %02X rejected (NRC %02X)\n",mask,*negative);
            else fprintf(stderr,"DME 12 19 02 %02X returned no matching reply\n",mask);
        } else {
            fprintf(stderr,"DME 12 19 02 %02X reply:",mask);
            for (int i=0;i<count;++i) fprintf(stderr," %02X",reply[i]);
            fputc('\n',stderr);
        }
    }
    return count;
}

/* One clear attempt on the active transport: default session, one retry when busy, then the
   extended session for a refusal that may be session-related. 1 cleared; -2 refused (*negative);
   any other negative value unconfirmed (sent, no matching reply: -1 HSFZ, -3 MOST);
   session_refused when the extended session was refused and reported. *extended is set when it is open. */
enum { session_refused = -10 };

static int send_clear(struct diag_link *link, unsigned char *reply, unsigned capacity,
                      unsigned *negative, int *extended) {
    enum { clear_timeout = 15000 };
    const unsigned char clear_request[]={0x14,0xff,0xff,0xff}, clear_reply[]={0x54};
    int n=diag_link_request(link,0x12,clear_request,4,clear_reply,1,reply,capacity,clear_timeout,negative);
    *extended=0;
    if (n==-2 && *negative==0x21) {
        // The ECU explicitly refused because it was busy. A timeout is never retried.
        code_wait(350);
        n=diag_link_request(link,0x12,clear_request,4,clear_reply,1,reply,capacity,clear_timeout,negative);
    }
    if (n==-2 && (*negative==0x22 || *negative==0x31 || *negative==0x7e || *negative==0x7f)) {
        const unsigned original_nrc=*negative;
        const unsigned char request[]={0x10,0x03}, prefix[]={0x50,0x03};
        unsigned session_nrc;
        const int session=diag_link_request(link,0x12,request,2,prefix,2,reply,capacity,2000,&session_nrc);
        if (session>=2) {
            *extended=1;
            /* Everything until the restore stays on this route (Codex, 2026-12-06). */
            diag_link_pin(link,1);
            n=diag_link_request(link,0x12,clear_request,4,clear_reply,1,reply,capacity,clear_timeout,negative);
        } else if (session==-2 && original_nrc!=0x22) {
            printf("Clear refused (NRC %02X)\nExtended session refused (%02X)\n",original_nrc,session_nrc);
            return session_refused;
        } else *negative=original_nrc;
    }
    return n==1 ? 1 : n;
}

/* Clear-all: one functional ClearDiagnosticInformation to every module (HSFZ target 0xDF), as the
   workshop tester and idrive7-apps' dtc_scanner clear. That scanner's comment says the engine,
   e-motor and brake units refuse the physical request with 7F 14 22 when the engine is off but
   take the functional one; unverified on the A90 (2026-12-14). It clears EVERY module's fault
   memory, not only the DME's. HSFZ only: the MOST tunnel addresses one module. */
struct functional_tally { int dme, dme_nrc, ok, refused; };

/* "All units: N ok, M refused": a row after the header line once a functional clear was sent. */
static char tally_line[40];
static void tally_row(void) { if (tally_line[0]) puts(tally_line); }

static void tally_reply(void *ctx, unsigned module, const unsigned char *r, unsigned len) {
    struct functional_tally *t=ctx;
    const int ok = len>=1 && r[0]==0x54;
    if (ok) ++t->ok; else ++t->refused;
    if (module==0x12) {
        t->dme = ok ? 1 : (len>=3 && r[0]==0x7f && r[1]==0x14) ? -2 : -1;
        if (t->dme==-2) t->dme_nrc=r[2];
    }
}

static int send_clear_all(struct diag_link *link, unsigned *negative, struct functional_tally *t) {
    const unsigned char request[]={0x14,0xff,0xff,0xff};
    int replies;
    memset(t,0,sizeof *t);
    if (diag_link_on_most(link) && !diag_link_switch_transport(link)) return -4;   /* no HSFZ route */
    replies=diag_link_functional(link,0xdf,request,sizeof request,5000,20000,tally_reply,t);
    if (replies<0) return -4;
    if (t->dme==-2) *negative=(unsigned)t->dme_nrc;
    return t->dme==1 ? 1 : t->dme==-2 ? -2 : -1;
}

static void fault_codes(struct diag_link *link, int clear, int trace) {
    unsigned char reply[4094];
    unsigned negative;
    unsigned supported_fault_status, mask=fault_status;
    int n, i, count=0, shown=0, full, extended=0, unconfirmed=0;
    if (!diag_link_up(link)) { puts("Diagnostic gateway unavailable"); return; }
    if (clear==2) {
        struct functional_tally t;
        n=send_clear_all(link,&negative,&t);
        if (n==-4) { puts("Clear all needs the Ethernet route\nNothing was sent"); return; }
        snprintf(tally_line,sizeof tally_line,"All units: %d ok, %d refused",t.ok,t.refused);
        if (n==-1) {   /* no DME reply: the request was sent, it may have run */
            unconfirmed=1;
            diag_link_drop(link);
            if (!diag_link_up(link)) { puts("Clear unconfirmed\nRead codes before retrying"); tally_row(); return; }
        } else if (n==-2) {
            if (negative==0x22 || negative==0x83 || negative==0x88)
                printf("Clear refused (NRC %02X)\nEngine off, ignition on, parked\n",negative);
            else printf("Clear rejected by DME (NRC %02X)\n",negative);
            tally_row();
            return;
        } else code_wait(350);
    } else if (clear) {
        n=send_clear(link,reply,sizeof reply,&negative,&extended);
        if (n==session_refused) return;                       /* already reported */
        /* NRC 22 over the MOST tunnel while the Ethernet path is untried: upstream clears over
           HSFZ, and on the A90 the refusal may be the tunnel's, not the DME's (2026-12-05).
           Try the clear once over the other transport before reporting it refused. */
        if (n==-2 && negative==0x22 && diag_link_on_most(link)) {
            /* The session was opened on MOST: close it there before trying the other route. */
            if (extended) { restore_code_session(link); extended=0; }
        }
        if (n==-2 && negative==0x22 && diag_link_on_most(link) && diag_link_switch_transport(link)) {
            unsigned other_negative=0;
            int other_extended=0, other;
            other=send_clear(link,reply,sizeof reply,&other_negative,&other_extended);
            if (other==session_refused) return;
            /* The HSFZ answer stands, including no answer: a clear sent there may have run. */
            n=other; negative=other_negative; extended=other_extended;
        }
        if (n==-2 && negative==0x22 && diag_running) {
            /* Both physical routes refused for conditions. A workshop tester clears with one
               functional request to every unit; idrive7-apps reports the engine unit takes that
               with the engine off while refusing the physical one (unverified on the A90). HSFZ
               only; this clears every unit's fault memory, and the reply row says so. */
            struct functional_tally t;
            unsigned all_negative=0;
            int all;
            if (extended) { restore_code_session(link); extended=0; }
            all=send_clear_all(link,&all_negative,&t);
            if (all!=-4) {
                snprintf(tally_line,sizeof tally_line,"All units: %d ok, %d refused",t.ok,t.refused);
                n=all;
                if (all==-2) negative=all_negative;
            }
        }
        if (n<0 && n!=-2) {
            /* The clear was sent and no reply matched: it may or may not have run. Never resend
               it; close the session on the route it was opened on, then read what the DME holds
               now without claiming the read proves anything about the clear (Codex, 2026-12-05). */
            if (extended) { restore_code_session(link); extended=0; }
            unconfirmed=1;
            /* A fresh connection, so a late clear reply cannot be mistaken for the read's. */
            if (!diag_link_on_most(link)) diag_link_drop(link);
            if (!diag_link_up(link)) { puts("Clear unconfirmed\nRead codes before retrying"); return; }
        } else if (n!=1) {
            /* The plugin shows the first line as the header and each later line as a row, in a
               fixed font: one line ran past the screen edge ("Park with igni...", 2026-12-05),
               so each message is a short header plus a short row. */
            if (extended) restore_code_session(link);
            if (n==-2 && (negative==0x22 || negative==0x83 || negative==0x88))
                printf("Clear refused (NRC %02X)\nEngine off, ignition on, parked\n",negative);
            else if (n==-2 && negative==0x33)
                puts("Clear refused (NRC 33)\nDME needs authorized diagnostics");
            else if (n==-2) printf("Clear rejected by DME (NRC %02X)\n",negative);
            else puts("Clear unconfirmed\nRead codes before retrying");
            tally_row();
            return;
        }
        // The acknowledgement confirms the request. Allow fault memory to settle
        // and verify in the same session before restoring its default.
        if (!unconfirmed) code_wait(350);
    }
    n=read_codes(link,reply,sizeof reply,&negative,trace,mask);
    if (n==-2 && negative==0x31 && diag_running) {
        mask=bmw_fault_status;
        n=read_codes(link,reply,sizeof reply,&negative,trace,mask);
    }
    if (clear && !unconfirmed && n<3 && diag_running) {
        // Recheck is read-only. Reconnect on a lost HSFZ link without issuing another clear.
        if (n==-1 && !diag_link_on_most(link)) diag_link_drop(link);
        if (diag_link_up(link))
            n=read_codes(link,reply,sizeof reply,&negative,trace,mask);
    }
    if (extended) restore_code_session(link);
    if (unconfirmed && (n<3 || (n-3)%4!=0)) { puts("Clear unconfirmed\nRead codes before retrying"); tally_row(); return; }
    if (n==-2) {
        printf(clear ? "Clear accepted; recheck refused (NRC %02X)\n" : "Read rejected (NRC %02X)\n",negative);
        tally_row();
        return;
    }
    full = diag_link_on_most(link) && n==MOST_INNER_MAX;   /* the tunnel reply filled its cap */
    if (full) n-=(n-3)%4;   /* it may end mid-record */
    if (n<3 || (n-3)%4!=0) { puts(clear ? "Clear acknowledged; recheck unavailable" : "No valid code response"); tally_row(); return; }
    supported_fault_status=reply[2] & mask;
    for (i=3;i<n;i+=4)
        if (reply[i+3] & supported_fault_status) ++count;
    if (unconfirmed) printf("Clear unconfirmed; %d %s now\n",count,count==1 ? "code" : "codes");
    else if (clear) printf("Clear accepted; %d engine %s remain%s\n",count,
                      count==1 ? "code" : "codes",count==1 ? "s" : "");
    else printf("Engine: %d %s\n",count,count==1 ? "code" : "codes");
    for (i=3;i<n && shown<128;i+=4) {
        if (!(reply[i+3] & supported_fault_status)) continue;
        printf("%02X%02X%02X  status %02X\n",reply[i],reply[i+1],reply[i+2],reply[i+3]);
        ++shown;
    }
    if (count>128) puts("More codes returned; first 128 shown");
    if (full) puts("More codes may exist");
    if (mask==bmw_fault_status) puts("Pending/confirmed codes only");
    tally_row();
}

int main(int argc, char **argv) {
    const char *host=0;
    unsigned port=6801;
    int mode=0, transport=DIAG_AUTO, trace=0, i;
    struct diag_link link;
    struct diag_link_cfg cfg;
    for (i=1;i<argc;++i) {
        if (!strcmp(argv[i],"--host") && i+1<argc && !host) host=argv[++i];
        else if (!strcmp(argv[i],"--port") && i+1<argc) port=number(argv[++i],1,65535);
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"auto")) ++i;
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"hsfz")) { transport=DIAG_HSFZ; ++i; }
        else if (!strcmp(argv[i],"--transport") && i+1<argc && !strcmp(argv[i+1],"most")) { transport=DIAG_MOST; ++i; }
        else if (!strcmp(argv[i],"--trace")) trace=1;
        else if (!strcmp(argv[i],"--codes") && !mode) mode=1;
        else if (!strcmp(argv[i],"--clear") && !mode) mode=2;
        else if (!strcmp(argv[i],"--clear-all") && !mode) mode=3;
        else break;
    }
    if (i!=argc || !mode || (trace && mode!=1) || (transport==DIAG_HSFZ && !host)) {
        fprintf(stderr,"Usage: %s [--host IPv4] [--transport auto|hsfz|most] [--port 6801] (--codes [--trace] | --clear | --clear-all)\n",argv[0]);
        return 2;
    }
    diag_link_signals();
    memset(&cfg,0,sizeof cfg);
    cfg.host=host; cfg.port=port; cfg.transport=transport; cfg.kind=DIAG_ONESHOT; cfg.dsi_name="enginecodes";
    cfg.check_first=1;   /* a clear waits 15 s; do not send it into a gateway that never answers */
    diag_link_init(&link,&cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        puts(errno==EADDRINUSE ? "Diagnostics busy. Wait a moment and try again."
                               : "Could not reserve the diagnostics connection");
        return 0;
    }
    fault_codes(&link,mode==3 ? 2 : mode==2,trace);
    result_done();
    diag_link_close(&link);
    return 0;
}
