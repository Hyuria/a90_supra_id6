#include "gauge_core.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static void check(unsigned did, const unsigned char *p, size_t len, double expected) {
    double x=0; assert(bd_decode_did(did,p,len,&x)); assert(fabs(x-expected)<.00001);
}
static int parse_field(unsigned field, const char *replacement, bd_frame *out) {
    const char *tokens[]={"NBG2","1","0","31","1","18","0","14.7","0","-5","0","40","0","90","0"};
    char packet[BD_MAX_PACKET];
    size_t used=0;
    unsigned i;
    assert(field < sizeof tokens / sizeof tokens[0]);
    tokens[field]=replacement;
    for (i=0;i<sizeof tokens / sizeof tokens[0];++i) {
        int n=snprintf(packet+used,sizeof packet-used,"%s%s",i ? " " : "",tokens[i]);
        assert(n>0 && (size_t)n<sizeof packet-used);
        used+=(size_t)n;
    }
    return bd_parse(packet,used,out);
}
static void test_parser_boundaries(void) {
    const unsigned unsigned_fields[]={1,2,3,4,6,8,10,12,14};
    const char *bad_unsigned[]={"-1","+1","-4294967296","18446744073709551616","99999999999999999999999999999999999","1x",""};
    bd_frame out;
    unsigned i,j;
    for (i=0;i<sizeof unsigned_fields / sizeof unsigned_fields[0];++i)
        for (j=0;j<sizeof bad_unsigned / sizeof bad_unsigned[0];++j)
            assert(!parse_field(unsigned_fields[i],bad_unsigned[j],&out));
    assert(!parse_field(2,"-4294967296",&out));
    assert(!parse_field(3,"-4294967265",&out));
    assert(!parse_field(3,"4294967327",&out));
    assert(parse_field(1,"4294967295",&out) && out.seq==UINT32_MAX);
    assert(!parse_field(1,"4294967296",&out));
    assert(parse_field(2,"1",&out) && out.demo==1);
    assert(!parse_field(2,"2",&out));
    assert(parse_field(3,"31",&out) && out.valid==31);
    assert(!parse_field(3,"32",&out));
    assert(parse_field(4,"18446744073709551615",&out) && out.sent_ms==UINT64_MAX);
    for (i=6;i<=14;i+=2) {
        assert(parse_field(i,"999999",&out));
        assert(!parse_field(i,"1000000",&out));
    }
    assert(parse_field(1,"\t 123\r\n",&out) && out.seq==123);
    assert(!parse_field(1,"1 2",&out));
    assert(!parse_field(5,"inf",&out));
    assert(!parse_field(5,"1e999",&out));
    assert(!parse_field(5,"20000.1",&out));
    assert(parse_field(5,"-10000",&out) && out.value[0]==-10000);
    { const char embedded_nul[]="NBG2 1 0 31 1 18 0 14 0 0 0 40 0 90 0\0junk";
      assert(!bd_parse(embedded_nul,sizeof embedded_nul-1,&out)); }
}
/* Helper: assert a ring decode is refused AND that out[] is left untouched, which callers
   rely on to keep a last-good reading across a bad frame. */
static void ring_rejects(unsigned fkt, const unsigned char *p, size_t n, size_t cap) {
    double v[4] = {123,123,123,123};
    unsigned i;
    assert(!bd_decode_ring(fkt,p,n,v,cap));
    for (i=0;i<4;++i) assert(v[i]==123);
}
static void test_ring_decodes(void) {
    /* Payloads marked "measured" are bytes this car returned from FBlock 05 instance 00; see
       the provenance block in gauge_core.c for which date each came from and which scale is
       still inherited rather than measured. Boundary payloads are constructed on purpose. */
    double v[4];

    /* CB8 CEngineTemperature, measured: 999f -> 105 C coolant / 111 C oil, which matched an
       independent CDS reading in the same session. */
    assert(bd_decode_ring(0xCB8,(const unsigned char[]){0x99,0x9f},2,v,4)==2);
    assert(v[0]==105 && v[1]==111);
    assert(bd_decode_ring(0xCB8,(const unsigned char[]){0xe4,0xf8},2,v,4)==2);
    assert(v[0]==180 && v[1]==200);                          /* both gates, inclusive */
    ring_rejects(0xCB8,(const unsigned char[]){0xe5,0xf8},2,4);   /* coolant 181 */
    ring_rejects(0xCB8,(const unsigned char[]){0xe4,0xf9},2,4);   /* oil 201 */
    ring_rejects(0xCB8,(const unsigned char[]){0xFF,0x9f},2,4);   /* FF in byte 0 */
    ring_rejects(0xCB8,(const unsigned char[]){0x99,0xFF},2,4);   /* FF in byte 1 */
    ring_rejects(0xCB8,(const unsigned char[]){0x00,0x9f},2,4);   /* no data, byte 0 */
    ring_rejects(0xCB8,(const unsigned char[]){0x99,0x00},2,4);   /* no data, byte 1 */
    ring_rejects(0xCB8,(const unsigned char[]){0x00,0x00},2,4);   /* all zero */
    ring_rejects(0xCB8,(const unsigned char[]){0x99},1,4);        /* wrong length */
    ring_rejects(0xCB8,(const unsigned char[]){0x99,0x9f},2,1);   /* cap too small */

    /* CD0 CEngineSpeed2, measured: 0aa8 -> 682 rpm, within the 672-689 idle band seen across
       the 31 reports a single Get streamed back. 2e98 is the top of that run's revving range,
       2982 rpm; the raw is the rpm times four, which is the bit this vector used to get wrong
       by carrying the decoded rpm as though it were the payload. */
    assert(bd_decode_ring(0xCD0,(const unsigned char[]){0x0a,0xa8},2,v,4)==1 && v[0]==682);
    assert(bd_decode_ring(0xCD0,(const unsigned char[]){0x2e,0x98},2,v,4)==1 && v[0]==2982);
    assert(bd_decode_ring(0xCD0,(const unsigned char[]){0x00,0x00},2,v,4)==1 && v[0]==0);
    assert(bd_decode_ring(0xCD0,(const unsigned char[]){0x75,0x30},2,v,4)==1 && v[0]==7500);
    { double one[1]={123};                                   /* a 1-value arm at cap 1 */
      assert(bd_decode_ring(0xCD0,(const unsigned char[]){0x0a,0xa8},2,one,1)==1);
      assert(one[0]==682); }
    ring_rejects(0xCD0,(const unsigned char[]){0x75,0x31},2,4);   /* 7500.25, over the gate */
    ring_rejects(0xCD0,(const unsigned char[]){0x80,0x00},2,4);   /* invalid marker, not 8192 */
    ring_rejects(0xCD0,(const unsigned char[]){0xff,0xff},2,4);

    /* CD1 CActualValueTorque2, measured: idle, a mid-pull sample at 1725 rpm, and overrun. */
    assert(bd_decode_ring(0xCD1,(const unsigned char[]){0x08,0x09},2,v,4)==1 && v[0]==4.5);
    assert(bd_decode_ring(0xCD1,(const unsigned char[]){0x09,0x26},2,v,4)==1 && v[0]==147);
    assert(bd_decode_ring(0xCD1,(const unsigned char[]){0x07,0x9e},2,v,4)==1 && v[0]==-49);
    assert(bd_decode_ring(0xCD1,(const unsigned char[]){0x0e,0x40},2,v,4)==1 && v[0]==800);
    assert(bd_decode_ring(0xCD1,(const unsigned char[]){0x06,0x70},2,v,4)==1 && v[0]==-200);
    ring_rejects(0xCD1,(const unsigned char[]){0x0e,0x41},2,4);   /* 800.5 */
    ring_rejects(0xCD1,(const unsigned char[]){0x06,0x6f},2,4);   /* -200.5 */
    ring_rejects(0xCD1,(const unsigned char[]){0x0f,0xff},2,4);   /* 4095 invalid */
    ring_rejects(0xCD1,(const unsigned char[]){0x00,0x00},2,4);   /* no-data floor */

    /* C02 CTyrePressure, measured: this payload read 34.0/36.0/36.0/34.0 on the HMI at the
       same moment, all four corners exact. Compared with a tolerance, not ==: raw/10 is only
       binary-exact for some tenths (raw 333 gives 33.300000000000004). */
    assert(bd_decode_ring(0xC02,(const unsigned char[]){0x01,0x54,0x01,0x68,
                                                        0x01,0x68,0x01,0x54},8,v,4)==4);
    assert(fabs(v[0]-34)<1e-9 && fabs(v[1]-36)<1e-9);
    assert(fabs(v[2]-36)<1e-9 && fabs(v[3]-34)<1e-9);
    assert(bd_decode_ring(0xC02,(const unsigned char[]){0x03,0x20,0x00,0x0a,
                                                        0x01,0x68,0x01,0x54},8,v,4)==4);
    assert(fabs(v[0]-80)<1e-9 && fabs(v[1]-1)<1e-9);         /* both gates, inclusive */
    ring_rejects(0xC02,(const unsigned char[]){0x03,0x21,0x01,0x68,
                                               0x01,0x68,0x01,0x54},8,4);   /* 80.1 psi */
    ring_rejects(0xC02,(const unsigned char[]){0x00,0x09,0x01,0x68,
                                               0x01,0x68,0x01,0x54},8,4);   /* 0.9 psi */
    ring_rejects(0xC02,(const unsigned char[]){0,0,0,0,0,0,0,0},8,4);       /* all zero */
    /* A single unlearned or missing TPMS sensor discards all four corners. That is the
       documented all-or-nothing contract, not an oversight -- see gauge_core.h. */
    ring_rejects(0xC02,(const unsigned char[]){0xff,0xff,0x01,0x68,
                                               0x01,0x68,0x01,0x54},8,4);   /* corner 0 */
    ring_rejects(0xC02,(const unsigned char[]){0x01,0x54,0x01,0x68,
                                               0x01,0x68,0xff,0xff},8,4);   /* corner 3 */
    ring_rejects(0xC02,(const unsigned char[]){0x01,0x54,0x01,0x68},4,4);   /* short */
    ring_rejects(0xC02,(const unsigned char[]){0x01,0x54,0x01,0x68,
                                               0x01,0x68,0x01,0x54},8,3);   /* cap 3 */

    /* CFA CTargetTyrePressure, measured: uniform across the four corners, which is how a
       setpoint behaves rather than a measurement. */
    assert(bd_decode_ring(0xCFA,(const unsigned char[]){0x01,0x72,0x01,0x72,
                                                        0x01,0x72,0x01,0x72},8,v,4)==4);
    assert(fabs(v[0]-37)<1e-9 && fabs(v[3]-37)<1e-9);

    /* C09 CTyreTemperature, measured: four of four against the HMI, all four distinct, which
       is what rules out a slot or byte-order error that identical corners could not. The HMI
       shows raw - 40 in degrees F (59/54/52/48 F on 2026-11-25; 43 F for raw 83 on 2026-12-02). */
    assert(bd_decode_ring(0xC09,(const unsigned char[]){0x00,0x63,0x00,0x5e,
                                                        0x00,0x5c,0x00,0x58},8,v,4)==4);
    assert(fabs(v[0]-15.0)<1e-9 && fabs(v[1]-(22/1.8))<1e-9 &&
           fabs(v[2]-(20/1.8))<1e-9 && fabs(v[3]-(16/1.8))<1e-9);   /* 59/54/52/48 F */
    assert(bd_decode_ring(0xC09,(const unsigned char[]){0x00,0x53,0,0x53,0,0x53,0,0x51},8,v,4)==4);
    assert(fabs(v[0]*1.8+32-43)<1e-9 && fabs(v[3]*1.8+32-41)<1e-9);     /* 2026-12-02: 43/41 F */
    assert(bd_decode_ring(0xC09,(const unsigned char[]){0x01,0x56,0x00,0x01,
                                                        0x00,0x5c,0x00,0x58},8,v,4)==4);
    assert(fabs(v[0]-150)<1e-9 && v[1] > -39.5 && v[1] < -39.4);  /* both gates, inclusive */
    ring_rejects(0xC09,(const unsigned char[]){0x01,0x57,0x00,0x5e,
                                               0x00,0x5c,0x00,0x58},8,4);   /* 150.6 C */
    ring_rejects(0xC09,(const unsigned char[]){0xff,0xff,0x00,0x5e,
                                               0x00,0x5c,0x00,0x58},8,4);
    ring_rejects(0xC09,(const unsigned char[]){0,0,0,0,0,0,0,0},8,4);       /* all zero */

    /* Functions with no measured or unambiguous scaling must stay undecoded rather than guess.
       C7B's structure is unresolved: the published x0.01 would make the 2-byte payload one
       value, not the two percentages the byte pattern suggested. CD3 was only seen at rest
       and CC3 is a wrapping accumulator, not a reading. */
    ring_rejects(0xC7B,(const unsigned char[]){0x2d,0x0c},2,4);
    ring_rejects(0xCD3,(const unsigned char[]){0x00,0x00,0x00},3,4);
    ring_rejects(0xCC3,(const unsigned char[]){0xf9,0xdc},2,4);
    ring_rejects(0x000,(const unsigned char[]){0x00,0x00},2,4);

    /* Guards the mutation run showed were never exercised. */
    assert(!bd_decode_ring(0xCD0,(const unsigned char[]){0x0a,0xa8},2,v,0));   /* cap 0 */
    assert(!bd_decode_ring(0xCD0,NULL,2,v,4));
    assert(!bd_decode_ring(0xCD0,(const unsigned char[]){0x0a,0xa8},2,NULL,4));
}

/* The tyre tiles: their message codec, their freshness, and the guard that keeps tyre IDs out
   of the collector frame (whose arrays and 32-bit masks end at BD_FRAME_COUNT). */
static void test_tyres(void) {
    bd_tyre_frame f, g;
    char b[BD_TYRE_MAX_PACKET];
    int n;
    bd_frame frame;
    memset(&f, 0, sizeof f);
    f.seq = 7; f.valid = 3; f.sent_ms = 1234567;
    f.psi[0] = 34.0; f.psi[1] = 36.0; f.psi[2] = 36.0; f.psi[3] = 34.0;
    f.celsius[0] = 59; f.celsius[1] = 54; f.celsius[2] = 52; f.celsius[3] = 48;
    f.age_ms[0] = 120; f.age_ms[1] = 999999;
    n = bd_tyre_encode(&f, b, sizeof b);
    assert(n > 0 && !strcmp(b, "NBT1 7 3 1234567 34.0 36.0 36.0 34.0 59.0 54.0 52.0 48.0 120 999999\n"));
    assert(bd_tyre_parse(b, (size_t)n, &g));
    assert(g.seq == 7 && g.valid == 3 && g.sent_ms == 1234567 && g.psi[1] == 36.0 &&
           g.celsius[3] == 48.0 && g.age_ms[0] == 120 && g.age_ms[1] == 999999);
    /* Freshness: per set, from age at send plus time since receipt. */
    assert(bd_tyre_fresh(&g, 0, 0) && bd_tyre_fresh(&g, 0, BD_TYRE_STALE_MS - 121));
    assert(!bd_tyre_fresh(&g, 0, BD_TYRE_STALE_MS - 120) && !bd_tyre_fresh(&g, 1, 0));
    assert(!bd_tyre_fresh(&g, 2, 0) && !bd_tyre_fresh(NULL, 0, 0));
    g.valid = 2;
    assert(!bd_tyre_fresh(&g, 0, 0));
    /* Refusals leave *out untouched. */
    g.seq = 99;
#define REFUSE(text) assert(!bd_tyre_parse(text, strlen(text), &g) && g.seq == 99)
    REFUSE("NBT2 1 3 5 34 36 36 34 59 54 52 48 0 0\n");                /* version */
    REFUSE("NBT1 1 4 5 34 36 36 34 59 54 52 48 0 0\n");                /* valid > 3 */
    REFUSE("NBT1 1 3 5 34 36 36 34 59 54 52 48 0\n");                  /* short */
    REFUSE("NBT1 1 3 5 34 36 36 34 59 54 52 48 0 0 9\n");              /* trailing */
    REFUSE("NBT1 1 3 5 34 36 36 81 59 54 52 48 0 0\n");                /* psi > 80 */
    REFUSE("NBT1 1 3 5 34 36 36 34 59 54 52 151 0 0\n");               /* C > 150 */
    REFUSE("NBT1 1 1 5 34 36 0.5 34 0 0 0 0 0 0\n");                   /* valid psi < 1 */
    REFUSE("NBT1 1 3 5 34 36 36 nan 59 54 52 48 0 0\n");               /* not finite */
    REFUSE("NBT1 1 3 5 34 36 36 34 59 54 52 48 0 1000000\n");          /* age cap */
    REFUSE("NBT1 1 3 5 34 36 36+34 59 54 52 48 0 0\n");                /* fields run together */
    REFUSE("NBT1 1 3 5 34 36 36 34 59 54 52-48 0 0\n");                /* fields run together */
    REFUSE("NBT1 1 3 5 34 36 36 +34 59 54 52 48 0 0\n");               /* explicit plus */
    REFUSE("NBT1 1 3 5 34 36 36 3e1 59 54 52 48 0 0\n");               /* exponent */
    REFUSE("NBT1 1 3 5 34 36 36 0x22 59 54 52 48 0 0\n");              /* hex */
    REFUSE("NBT1 1 3 5 34 36 36 . 59 54 52 48 0 0\n");                 /* no digits */
    REFUSE("NBT1 1 3 5x 34 36 36 34 59 54 52 48 0 0\n");               /* junk after uint */
    REFUSE("NBT11 3 5 34 36 36 34 59 54 52 48 0 0\n");                 /* no gap after tag */
    REFUSE("NBT1 1 1 9 30 30 30 30 0 0 0 0 10 999999\n");              /* psi age > sent */
    REFUSE("NBT1 1 2 9 0 0 0 0 59 54 52 48 999999 10\n");              /* temp age > sent */
    REFUSE("NBT1");
#undef REFUSE
    /* A set the worker never read travels as zeros with its bit clear: accepted. */
    assert(bd_tyre_parse("NBT1 2 1 90000 30 30 30 30 0 0 0 0 10 999999", 43, &g) && g.valid == 1);
    /* Tyre IDs: last, contiguous, never fresh in a collector frame, pressure units. */
    assert((unsigned)BD_FRAME_COUNT == (unsigned)BD_TIRE_FL && (unsigned)BD_COUNT == (unsigned)BD_FRAME_COUNT + 4u && (unsigned)BD_FRAME_COUNT < 32u);
    assert(bd_is_tyre(BD_TIRE_FL) && bd_is_tyre(BD_TIRE_RR) && !bd_is_tyre(BD_THROTTLE_TARGET) &&
           !bd_is_tyre(BD_COUNT));
    assert(bd_tyre_corner(BD_TIRE_FL) == 0 && bd_tyre_corner(BD_TIRE_RR) == 3);
    memset(&frame, 0xFF, sizeof frame);   /* every bit set: still no tyre reading */
    frame.age_ms[0] = 0;
    assert(!bd_is_fresh(&frame, BD_TIRE_FL, 0) && !bd_is_fresh(&frame, BD_TIRE_RR, 0));
    assert(bd_is_pressure(BD_TIRE_RL) && !strcmp(bd_unit_selected(BD_TIRE_RL, 1), "bar"));
    assert(!strcmp(bd_name(BD_TIRE_FR), "FR tire") && bd_bar(BD_TIRE_FL, 25.0) == 500);
}

int main(void) {
    /* Actual payload examples in OBDb's 2016 3-Series captures (CC BY-SA 4.0). */
    const unsigned char baro[]={0x63,0xca}, pressure[]={0x31,0xe5}, timing[]={0,0x4e};
    const unsigned char iat[]={0x82}, lambda[]={0x10,0x4e}, trans[]={0,0x8e};
    const unsigned char negative_timing[]={0xff,0xce}, invalid[]={0xff,0xff};
    double x;
    bd_frame f, g;
    char packet[BD_MAX_PACKET];
    int n;
    check(0x4201,baro,2,99.7890625); check(0x4205,pressure,2,99.7890625);
    check(0x4a49,timing,2,7.8); check(0x4a49,negative_timing,2,-5);
    { const unsigned char near_zero[]={0xff,0xfe}, signed_min[]={0x80,0};
      check(0x4a49,near_zero,2,-.2);
      assert(!bd_decode_did(0x4a49,invalid,2,&x));
      assert(!bd_decode_did(0x4a49,signed_min,2,&x)); }
    check(0x580f,iat,1,49.5); check(0x5889,lambda,2,4174*16.0/65535);
    check(0xda12,trans,2,94);
    assert(!bd_decode_did(0x4205,baro,1,&x)); assert(!bd_decode_did(0xda12,invalid,2,&x));
    assert(!bd_decode_did(0x5889,invalid,2,&x)); assert(!bd_decode_did(0xffff,baro,2,&x));
    { const unsigned dids[]={0x4201,0x4205,0x5889,0x4a49,0x580f,0xda12};
      const unsigned char *payloads[]={baro,pressure,lambda,timing,iat,trans};
      unsigned i;
      for (i=0;i<sizeof dids / sizeof dids[0];++i) {
          unsigned char extra[3]={0,0,0xaa};
          size_t width=dids[i]==0x580f ? 1u : 2u;
          memcpy(extra,payloads[i],width);
          x=123;
          assert(!bd_decode_did(dids[i],payloads[i],width-1,&x) && x==123);
          assert(!bd_decode_did(dids[i],extra,width+1,&x) && x==123);
      } }
    { /* Standard OBD-II mode 01 replies read at idle on an F22 M240i (B58, NBTevo_S19322I). */
      const unsigned char oil[]={0x94}, volts[]={0x39,0xf8};
      const unsigned char oil_max[]={0xd2}, oil_hot[]={0xd3}, volts_low[]={0x17,0x67};
      assert(bd_decode_obd(0x5c,oil,1,&x) && fabs(x-108)<.00001);
      assert(bd_decode_obd(0x42,volts,2,&x) && fabs(x-14.84)<.00001);
      assert(bd_decode_obd(0x5c,oil_max,1,&x) && fabs(x-170)<.00001);
      x=123;
      assert(!bd_decode_obd(0x5c,oil_hot,1,&x) && x==123);    /* 171 C is not plausible */
      assert(!bd_decode_obd(0x42,volts_low,2,&x) && x==123);  /* 5.991 V */
      assert(!bd_decode_obd(0x5c,volts,2,&x) && x==123);      /* wrong length */
      assert(!bd_decode_obd(0x42,oil,1,&x) && x==123);
      assert(!bd_decode_obd(0xff,volts,2,&x) && x==123);      /* not decoded here */
      assert(!bd_decode_obd(0x5c,0,1,&x) && !bd_decode_obd(0x5c,oil,1,0)); }
    assert(bd_decode_obd(0x23, (const unsigned char[]){0x02,0x2d}, 2, &x));
    assert(fabs(x-55.7)<.001);
    assert(bd_decode_obd(0x05, (const unsigned char[]){125}, 1, &x) && x==85);
    assert(!bd_decode_obd(0x23, (const unsigned char[]){1}, 1, &x));
    assert(bd_decode_obd(0x06, (const unsigned char[]){0x90}, 1, &x) && x==12.5);
    assert(bd_decode_obd(0x0e, (const unsigned char[]){0x98}, 1, &x) && x==12);
    assert(bd_decode_obd(0x43, (const unsigned char[]){0x01,0xfe}, 2, &x) && x==200);
    assert(bd_decode_obd(0x44, (const unsigned char[]){0x80,0x00}, 2, &x) && x==1);
    assert(!bd_decode_obd(0x44, (const unsigned char[]){0x80}, 1, &x));
    test_parser_boundaries();
    test_ring_decodes();
    /* Intake air on 0x581E, measured on the car: raw 0x57 two minutes before raw 0x59. */
    check(0x581e,(const unsigned char[]){0x57},1,17.25);
    check(0x581e,(const unsigned char[]){0x59},1,18.75);
    { double x=0; assert(!bd_decode_did(0x581e,(const unsigned char[]){0xff},1,&x)); }
    { double x=0; assert(!bd_decode_did(0x581e,(const unsigned char[]){0x00,0x57},2,&x)); }
    /* Transmission oil on 0x18/0x6000: raw 0x3D measured 21 C on a cold gearbox. */
    check(0x6000,(const unsigned char[]){0x3d},1,21);
    check(0x6000,(const unsigned char[]){0x28},1,0);
    { double x=0; assert(!bd_decode_did(0x6000,(const unsigned char[]){0xff},1,&x)); }
    { double x=0; assert(!bd_decode_did(0x6000,(const unsigned char[]){0x00,0x3d},2,&x)); }
    memset(&f,0,sizeof f); f.seq=123; f.valid=31; f.sent_ms=1234567890123ULL;
    f.value[0]=18.25; f.value[1]=14.7;
    f.value[2]=-5; f.value[3]=49.5; f.value[4]=94;
    n=bd_encode(&f,packet,sizeof packet); assert(n>0); assert(bd_parse(packet,(size_t)n,&g));
    assert(g.seq==123 && g.valid==31 && fabs(g.value[0]-18.25)<.0001);
    assert(g.sent_ms==1234567890123ULL);
    assert(bd_is_fresh(&g,0,2499)); assert(!bd_is_fresh(&g,0,2500));
    g.age_ms[0]=2000; assert(bd_is_fresh(&g,0,499)); assert(!bd_is_fresh(&g,0,500));
    g.valid=0; assert(!bd_is_fresh(&g,0,0)); assert(!bd_is_fresh(&g,9,0));
    assert(!bd_parse("NBG2",4,&g)); assert(!bd_parse(packet,BD_MAX_PACKET,&g));
    { const char *bad="NBG2 1 0 31 1 nan 0 14 0 0 0 40 0 90 0";
      assert(!bd_parse(bad,strlen(bad),&g)); }
    packet[n-1]='x'; assert(!bd_parse(packet,(size_t)n,&g));
    assert(fabs(bd_display_value(BD_BOOST,14.5037738,1)-1)<.0001);
    assert(fabs(bd_display_value(BD_IAT,100,0)-212)<.0001);
    assert(bd_bar(BD_BOOST,0)==0 && bd_bar(BD_BOOST,-100)==0 && bd_bar(BD_BOOST,999)==1000);
    test_tyres();
    puts("Core: recorded signal payloads, OBD PIDs, MOST ring decodes, signed timing, sentinels, wire format and stale data passed.");
    return 0;
}
