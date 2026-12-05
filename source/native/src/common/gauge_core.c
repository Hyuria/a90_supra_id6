#define _POSIX_C_SOURCE 200809L
#include "gauge_core.h"
#include <ctype.h>
#include <errno.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

uint64_t bd_mono_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

/* Payload bytes only, after the 62 DID prefix. Formula provenance: SIGNALS.md.
   This car answered these DIDs; calibration/meaning still requires validation. */
int bd_decode_did(unsigned did, const unsigned char *p, size_t n, double *out) {
    unsigned r;
    double x, lo, hi;
    /* CAUTION: this table is keyed by DID alone, while BMW's own scaling is keyed by
       (ECU, DID). 2,353 of the 5,279 DIDs in the SGBD catalogue are claimed by more than
       one ECU and 78 of those disagree on the scaling, so a DID added here is only safe
       while every caller reads it from one ECU. 0x6000 is the live example: transmission
       oil temperature on gszfbce (0x18), but steering rack travel on eps_g05 (0x30).
       The gauge loop reads it on 0x18 only -- see the ecus[] table in the worker. */
    const int one_byte = did == 0x580f || did == 0x581e || did == 0x4650 || did == 0x6000;
    if (!p || !out || n != (one_byte ? 1u : 2u)) return 0;
    r = one_byte ? p[0] : ((unsigned)p[0] << 8) | p[1];
    switch (did) {
    case 0x4201: x = r / 256.0; lo = 40; hi = 115; break; /* ambient kPa */
    case 0x4205: x = r / 128.0; lo = 20; hi = 450; break; /* absolute kPa */
    case 0x5889: x = r * 16.0 / 65535.0; lo = .5; hi = 2; break; /* lambda */
    case 0x4a49:
        /* This car returned FFFF. It can represent signed -0.1 or an unavailable
           value: do not display a precise number until independently validated.
           Other signed negatives remain valid, including FFFE (-0.2). */
        if (r == 65535) return 0;
        x = (r & 0x8000 ? (int)r - 65536 : (int)r) / 10.0;
        lo = -64; hi = 64; break;
    case 0x580f: if (r == 255) return 0; x = r * .75 - 48; lo = -48; hi = 143.25; break;
    /* 0x581E carries the same intake air temperature on the same scale as 0x580F, and it
       answered 6 of 10 reads with the OBD dongle fitted while 0x580F only answered once the
       dongle went quiet. Measured raw 0x57 -> 17.25 C (63.1 F on the tile), and raw 0x59 ->
       18.75 C (65.8 F) two minutes later as the sensor heat-soaked. */
    case 0x581e: if (r == 255) return 0; x = r * .75 - 48; lo = -48; hi = 143.25; break;
    /* Both read 0.75 C/bit with a -48 C offset, like the intake sensor above. 0x4402 held
       00D4 (111.0 C) for six minutes while coolant drifted, and tracked a hot-to-cool
       restart twice; 0x4650 climbed 57.75 -> 75.0 C over an idle. See source/docs/A90.md. */
    case 0x4402: x = r * .75 - 48; lo = -48; hi = 143.25; break; /* engine oil temp, DME */
    case 0x4650: if (r == 255) return 0; x = r * .75 - 48; lo = -48; hi = 143.25; break;
    /* GETRIEBEOELTEMPERATUR on gszfbce (ECU 0x18): unsigned char, mul 1.0, add -40.0, per
       the SGBD catalogue. Measured raw 0x3D -> 21 C on a cold box, which is the reading the
       0x4650 note above asked for. 0x4650's 0.75/-48 scale was inherited from the DME's
       temperature block and never confirmed against a known gearbox temperature, so this
       DID supersedes it for the TRANS tile. ONLY valid on 0x18 (see the caution above). */
    case 0x6000: if (r == 255) return 0; x = (double)r - 40; lo = -40; hi = 180; break;
    case 0xda12: x = (double)r - 48; lo = -48; hi = 180; break;
    case 0x56d7: if (r == 65535) return 0; x = r / 50.0; lo = 0; hi = 500; break; /* rail bar */
    case 0x586f: if (r == 65535) return 0; x = r / 1000.0; lo = 0; hi = 20; break; /* oil bar */
    case 0x4300: if (r == 65535) return 0; x = r / 10.0 - 273.15; lo = -48; hi = 150; break;
    default: return 0;
    }
    if (!isfinite(x) || x < lo || x > hi) return 0;
    *out = x;
    return 1;
}

/* Mode 01 data bytes only, after the 41 <pid> prefix. SAE J1979 formulas.
   Read at idle on an F22 M240i (B58 Gen 1, NBTevo_S19322I): 5C 94 -> 108 C,
   42 39 F8 -> 14.840 V, both agreeing with the car. */
int bd_decode_obd(unsigned pid, const unsigned char *p, size_t n, double *out) {
    double x, lo, hi;
    if (!p || !out) return 0;
    switch (pid) {
    case 0x04: case 0x11: case 0x2f: case 0x49: case 0x4c:
        if (n != 1) return 0;
        x = p[0] * (100.0 / 255); lo = 0; hi = 100; break;
    case 0x06: case 0x07: case 0x08: case 0x09:
        if (n != 1) return 0;
        x = ((int)p[0] - 128) * (100.0 / 128); lo = -100; hi = 100; break;
    case 0x0e:
        if (n != 1) return 0;
        x = p[0] / 2.0 - 64; lo = -64; hi = 63.5; break;
    case 0x3c: case 0x43: case 0x44:
        if (n != 2) return 0;
        x = ((unsigned)p[0] << 8) | p[1];
        if (pid == 0x3c) { x = x / 10 - 40; lo = -40; hi = 6513.5; }
        else if (pid == 0x43) { x *= 100.0 / 255; lo = 0; hi = 25700; }
        else { x /= 32768; lo = 0; hi = 2; }
        break;
    case 0x05: case 0x0f: case 0x46:
        if (n != 1) return 0;
        x = (double)p[0] - 40; lo = -40; hi = 215; break;
    case 0x0b: case 0x0d: case 0x33:
        if (n != 1) return 0;
        x = p[0]; lo = 0; hi = 255; break;
    case 0x0c: case 0x10: case 0x23: case 0x5e:
        if (n != 2) return 0;
        x = ((unsigned)p[0] << 8) | p[1];
        x *= pid == 0x0c ? .25 : pid == 0x10 ? .01 : pid == 0x23 ? .1 : .05;
        lo = 0; hi = 65535; break;
    case 0x5c: /* engine oil temperature, A - 40 C; the top of the raw range is implausible */
        if (n != 1) return 0;
        x = (double)p[0] - 40; lo = -40; hi = 170; break;
    case 0x42: /* control module voltage, (256 A + B) / 1000 V */
        if (n != 2) return 0;
        x = (((unsigned)p[0] << 8) | p[1]) / 1000.0; lo = 6; hi = 18; break;
    default: return 0;
    }
    if (!isfinite(x) || x < lo || x > hi) return 0;
    *out = x;
    return 1;
}

/* MOST ring FBlock 05 ("Vehicle") instance 00. The head unit decodes the vehicle bus and
   republishes it here, so these reads never cross the diagnostic gateway and are unaffected
   by an OBD dongle contending for the DME.

   PROVENANCE, per function, because it differs and the difference matters:
     CB8, C09   measured 2026-11-25. CB8's 105/111 C agreed with an independent CDS reading;
                C09 matched the HMI's own tyre display on all four corners -- in DEGREES F:
                raw - 40 equals the number the HMI shows with its unit set to F. It was
                recorded as C until 2026-12-02, when the tiles read 109 F against the HMI's
                43 F (raw 83) on a cold night; corrected to C = (raw - 72) / 1.8.
     C02, CFA   measured 2026-11-27, same-moment exact against the HMI (34.0/36.0/36.0/34.0).
     CD0, CD1   measured 2026-11-27 on this car: CD0 streamed 31 reports from a single Get,
                672-689 rpm at idle and up to 2982 rpm revving; CD1 read +147 Nm mid-pull,
                +4.5 Nm at idle and -49 Nm on the overrun. The function NAMES come from an
                NBT Evo HmiMain3D symbol extraction and CD0's quarter-RPM encoding was first
                published by bryanmishkin/supra-native-hud on a different firmware build
                (NBTevo_T24081I); this car's readings agree with both.
                CD1's 0.5 Nm/bit scale is still INHERITED from the CAN 0x0A5 torque fields.
                Only the 2048 offset is measured here, so a systematic factor-of-two error in
                the magnitude would not have been caught -- treat the sign and the shape as
                measured and the absolute Nm as provisional.
   See source/docs/ring/RING_DECODES.md.

   Writes nothing unless it returns non-zero: values are computed into scratch and validated
   before anything reaches out[], so a rejected frame cannot corrupt a caller's last-good
   reading. That matches bd_decode_did and bd_decode_obd, whose callers rely on it.
   Returns the number of values written, or 0 if the reply length, the caller's cap, or any
   value is wrong -- all or nothing, never a partial fill.

   Deliberately absent:
     C7B  CVehicleDynamicEngine. Its STRUCTURE is unresolved, not just its labels. The
          HmiMain3D extraction gives x0.01, which over a 16-bit field is ONE value spanning
          0..655.35, not the two percentages the measured byte pattern suggested. Correlation
          with rpm was only +0.31/+0.55, which cannot distinguish the two readings -- both
          bytes of the same drivetrain state correlate with rpm. Guessing here would also bet
          the range gate: if the true scale is finer than 1%/bit, a 0..100 gate would discard
          exactly the wide-open-throttle data the tile exists to show. Needs a logged WOT pull.
     CD3  CAngleAcceleratorPedal2, only ever seen as 000000 with the pedal at rest, which
          fixes no scaling.
     CC3  CInjectionVolume, an accumulator that wraps (observed f9dc -> 0534), so a rate needs
          two samples and their interval -- the caller's job, not a decode. */
static int ring_u16x4(const unsigned char *p, size_t n, double *out, size_t cap,
                      double mul, double add, double lo, double hi) {
    double scratch[4];
    unsigned i;
    if (n != 8 || cap < 4) return 0;
    for (i = 0; i < 4; ++i) {
        const unsigned r = ((unsigned)p[i*2] << 8) | p[i*2+1];
        /* 0 and FFFF are this bus's no-data markers. Without rejecting 0 explicitly the
           lower bounds below would be dead code, because every one of these formulas maps
           raw 0 onto exactly its own minimum: an all-zero frame used to decode to a
           displayable 0.0 psi or -40 C rather than being refused. */
        if (r == 0 || r == 0xFFFF) return 0;   /* redundant with the gates below, kept so a
                                                  future widening of lo/hi cannot silently
                                                  turn a no-data marker into a reading */
        scratch[i] = (double)r * mul + add;
        if (scratch[i] < lo || scratch[i] > hi) return 0;
    }
    for (i = 0; i < 4; ++i) out[i] = scratch[i];
    return 4;
}

int bd_decode_ring(unsigned fkt, const unsigned char *p, size_t n, double *out, size_t cap) {
    double a, b;
    unsigned r;
    if (!p || !out || !cap) return 0;
    switch (fkt) {
    case 0xCB8:   /* CEngineTemperature: coolant then oil, 1 byte each, C = raw - 48. */
        if (n != 2 || cap < 2) return 0;
        if (p[0] == 0x00 || p[0] == 0xFF || p[1] == 0x00 || p[1] == 0xFF) return 0;
        a = (double)p[0] - 48.0;
        b = (double)p[1] - 48.0;
        if (a < -40 || a > 180 || b < -40 || b > 200) return 0;
        out[0] = a; out[1] = b;
        return 2;
    case 0xCD0:   /* CEngineSpeed2: unsigned big-endian quarter-RPM. 0 is kept: a stopped
                     engine is a real reading. 0x8000 is the platform's invalid marker --
                     bd_decode_did rejects it for 0x4a49 for the same reason -- and without
                     that check it decoded to a plausible-looking 8192 rpm that sat under a
                     9000 gate. The gate is now 7500: the B58's fuel cut is near 6800. */
        if (n != 2) return 0;
        r = ((unsigned)p[0] << 8) | p[1];
        if (r == 0x8000 || r == 0xFFFF) return 0;
        a = (double)r / 4.0;
        if (a > 7500) return 0;
        out[0] = a;
        return 1;
    case 0xCD1:   /* CActualValueTorque2: 12-bit centred on 2048. 4095 is the documented
                     invalid marker; raw 0 (-1024 Nm) is the no-data floor. */
        if (n != 2) return 0;
        r = ((unsigned)p[0] << 8) | p[1];
        if (r == 0 || r >= 4095) return 0;
        a = ((double)r - 2048.0) * 0.5;
        if (a < -200 || a > 800) return 0;
        out[0] = a;
        return 1;
    case 0xC02:   /* CTyrePressure, four corners, psi = raw / 10. */
        return ring_u16x4(p, n, out, cap, 0.1, 0.0, 1.0, 80.0);
    case 0xCFA:   /* CTargetTyrePressure, same encoding. Reads identically on all four
                     corners, which is how a setpoint behaves rather than a measurement. */
        return ring_u16x4(p, n, out, cap, 0.1, 0.0, 1.0, 80.0);
    case 0xC09:   /* CTyreTemperature, four corners FL/FR/RL/RR, F = raw - 40, so
                     C = (raw - 72) / 1.8 = raw / 1.8 - 40. raw 1 = -39.4 C. */
        return ring_u16x4(p, n, out, cap, 1.0 / 1.8, -40.0, -40.0, 150.0);
    default:
        return 0;
    }
}

enum { NUMERIC_RADIX_SIZE = 32 };

/* Use libc's conversion/rounding without changing the HMI's global locale.
   A bounded snapshot also supports multibyte decimal separators. */
static int numeric_radix(char radix[NUMERIC_RADIX_SIZE]) {
    const struct lconv *locale=localeconv();
    const char *point=locale ? locale->decimal_point : NULL;
    size_t n=0;
    if (!point) return 0;
    while (point[n] && n+1<NUMERIC_RADIX_SIZE) { radix[n]=point[n]; ++n; }
    if (!n || point[n]) return 0;
    radix[n]=0;
    return 1;
}

static int fixed_decimal(double value, const char *radix, char *out, size_t size) {
    char *p;
    const size_t width=strlen(radix);
    int n=snprintf(out,size,"%.6f",value);
    if (n<0 || (size_t)n>=size) return 0;
    p=out;
    if (*p=='-') ++p;
    if (*p<'0' || *p>'9') return 0; /* includes nonfinite input */
    while (*p>='0' && *p<='9') ++p;
    if (strncmp(p,radix,width) || strlen(p+width)!=6) return 0;
    for (unsigned i=0;i<6;++i)
        if (p[width+i]<'0' || p[width+i]>'9') return 0;
    memmove(p+1,p+width,7); /* six fractional digits and terminator */
    *p='.';
    return 1;
}

int bd_encode(const bd_frame *f, char *out, size_t len) {
    int n;
    size_t used;
    unsigned i;
    char radix[NUMERIC_RADIX_SIZE], number[BD_MAX_PACKET];
    if (!f || !out || !len || !numeric_radix(radix)) return -1;
    const char *version = "NBG7";
    n = snprintf(out, len, "%s %lu %u %u %llu", version,
                 (unsigned long)f->seq, f->demo, f->valid,
                 (unsigned long long)f->sent_ms);
    if (n < 0 || (size_t)n >= len) return -1;
    used = (size_t)n;
    for (i = 0; i < BD_FRAME_COUNT; ++i) {
        if (!fixed_decimal(f->value[i],radix,number,sizeof number)) return -1;
        n = snprintf(out+used, len-used, " %s %u", number, f->age_ms[i]);
        if (n < 0 || (size_t)n >= len-used) return -1;
        used += (size_t)n;
    }
    if (len-used < 2) return -1;
    out[used++] = '\n';
    out[used] = 0;
    return (int)used;
}

static int unsigned_field(char **cursor, uint64_t max, uint64_t *out) {
    char *p=*cursor, *end;
    unsigned long long value;
    while (isspace((unsigned char)*p)) ++p;
    /* scanf unsigned conversions accept negatives and wrap oversized values. */
    if (!isdigit((unsigned char)*p)) return 0;
    errno=0; value=strtoull(p,&end,10);
    if (errno==ERANGE || end==p || (*end && !isspace((unsigned char)*end)) || value>max) return 0;
    *cursor=end; *out=(uint64_t)value; return 1;
}
static int double_field(char **cursor, double *out, double limit, const char *radix) {
    char number[BD_MAX_PACKET+NUMERIC_RADIX_SIZE];
    char *p=*cursor, *end;
    size_t used=0, width=strlen(radix);
    unsigned points=0;
    double value;
    while (isspace((unsigned char)*p)) ++p;
    while (*p && !isspace((unsigned char)*p)) {
        /* Preserve decimal/exponent/hex grammar, but never accept a localized
           separator or grouping in the ASCII wire format. */
        if (!strchr("0123456789abcdefABCDEFxXpP+-.",*p)) return 0;
        if (*p=='.') {
            if (++points>1 || used+width>=sizeof number) return 0;
            memcpy(number+used,radix,width); used+=width;
        } else {
            if (used+1>=sizeof number) return 0;
            number[used++]=*p;
        }
        ++p;
    }
    number[used]=0;
    errno=0; value=strtod(number,&end);
    if (errno==ERANGE || end==number || *end ||
        !isfinite(value) || fabs(value)>limit) return 0;
    *cursor=p; *out=value; return 1;
}

int bd_parse(const char *data, size_t len, bd_frame *out) {
    char b[BD_MAX_PACKET];
    char radix[NUMERIC_RADIX_SIZE];
    char *cursor;
    bd_frame f;
    uint64_t integer;
    unsigned i, fields;
    if (!data || !out || len == 0 || len >= sizeof b || memchr(data, 0, len) ||
        !numeric_radix(radix)) return 0;
    memcpy(b, data, len); b[len] = 0;
    memset(&f, 0, sizeof f);
    if (len<5 || !isspace((unsigned char)b[4])) return 0;
    if (!memcmp(b,"NBG7",4)) fields=BD_FRAME_COUNT;
    else if (!memcmp(b,"NBG6",4)) fields=22;
    else if (!memcmp(b,"NBG5",4)) fields=11;
    else if (!memcmp(b,"NBG4",4)) fields=9;
    else
    if (!memcmp(b,"NBG3",4)) fields=8;
    else if (!memcmp(b,"NBG2",4)) fields=5;
    else return 0;
    cursor=b+4;
    if (!unsigned_field(&cursor,UINT32_MAX,&integer)) return 0;
    f.seq=(uint32_t)integer;
    if (!unsigned_field(&cursor,1,&integer)) return 0;
    f.demo=(unsigned)integer;
    if (!unsigned_field(&cursor,(1u<<fields)-1,&integer)) return 0;
    f.valid=(unsigned)integer;
    if (!unsigned_field(&cursor,UINT64_MAX,&f.sent_ms)) return 0;
    for (i = 0; i < fields; ++i) {
        double limit=20000;
        if (i==BD_ABS_LOAD) limit=25700;
        if (!double_field(&cursor,&f.value[i],limit,radix) || !unsigned_field(&cursor,999999,&integer)) return 0;
        f.age_ms[i]=(unsigned)integer;
    }
    while (isspace((unsigned char)*cursor)) ++cursor;
    if (*cursor) return 0;
    *out=f;
    return 1;
}

enum signal_unit { NUMBER, PRESSURE_PSI, PRESSURE_BAR, PRESSURE_KPA, DEGREES,
                   TEMPERATURE, PERCENT, VOLTS, RPM, SPEED, MASS_FLOW, FUEL_FLOW };
static const struct { const char *name; double lo, hi; enum signal_unit unit; } signals[] = {
#define SIGNAL(id, name, lo, hi, unit, wide, narrow) {name, lo, hi, unit},
#include "boost_signals.def"
#undef SIGNAL
};

/* How long a tile keeps its last reading before it blanks.
 *
 * Keyed on the signal's UNIT, not on its index. It used to be three overlapping index tests
 * ending in `if (i >= BD_OIL_TEMP) limit = BD_TEMP_STALE_MS`, a blanket threshold that got
 * both ends wrong:
 *   - Oil temp at slot 2 held only BD_STALE_MS. That slot once carried ignition timing
 *     (0x4a49, which answers FFFF on this car); when it was repurposed to the validated DME
 *     oil-temp DID 0x4402 the freshness rule never followed it, so a temperature blanked
 *     after 2.5 s while the coloumn of coolant beside it held for 45.
 *   - Engine RPM, speed, manifold pressure, throttle and pedal angle all held for 45 s,
 *     because they sit above that index. A 45-second-old engine speed on a track display is
 *     exactly the "stale reading misleads" case the window is meant to prevent.
 * Every TEMPERATURE signal now gets the long window and nothing else does, which is what the
 * BD_TEMP_STALE_MS comment always described. Ethanol keeps its own: the sensor is slow, but
 * 45 s of it would be wrong after a fill.
 *
 * The bounds check comes FIRST now. It used to sit in the return expression, after the limit
 * was computed -- safe only because the old limit was pure comparisons; reading
 * signals[i].unit for an out-of-range i would not be. */
int bd_is_fresh(const bd_frame *f, unsigned i, uint64_t elapsed) {
    unsigned limit;
    if (!f || i >= BD_FRAME_COUNT) return 0;   /* tyre tiles are never in a bd_frame */
    limit = signals[i].unit == TEMPERATURE ? BD_TEMP_STALE_MS : BD_STALE_MS;
    if (i == BD_ETHANOL) limit = 6500;
    return (f->valid & (1u << i)) &&
        elapsed < limit && f->age_ms[i] < limit - elapsed;
}


const char *bd_name(unsigned i) { return i < BD_COUNT ? signals[i].name : ""; }

double bd_display_value(unsigned i, double x, int metric) {
    if (i >= BD_COUNT) return x;
    switch (signals[i].unit) {
    case PRESSURE_PSI: return metric ? x / 14.5037738 : x;
    case PRESSURE_BAR: return metric ? x : x * 14.5037738;
    case PRESSURE_KPA: return metric ? x : x * .145037738;
    case TEMPERATURE: return metric ? x : x * 1.8 + 32;
    case SPEED: return metric ? x : x / 1.609344;
    default: return x;
    }
}

const char *bd_unit(unsigned i, int metric) {
    if (i >= BD_COUNT) return "";
    switch (signals[i].unit) {
    case PRESSURE_PSI: case PRESSURE_BAR: return metric ? "bar" : "psi";
    case PRESSURE_KPA: return metric ? "kPa" : "psi";
    case DEGREES: return "deg";
    case TEMPERATURE: return metric ? "\260C" : "\260F";
    case PERCENT: return "%";
    case VOLTS: return "V";
    case RPM: return "rpm";
    case SPEED: return metric ? "km/h" : "mph";
    case MASS_FLOW: return "g/s";
    case FUEL_FLOW: return "L/h";
    default: return "";
    }
}

int bd_is_pressure(unsigned i) {
    return i < BD_COUNT && (signals[i].unit==PRESSURE_PSI ||
                            signals[i].unit==PRESSURE_BAR || signals[i].unit==PRESSURE_KPA);
}

double bd_display_selected(unsigned i, double x, unsigned selection) {
    if (!bd_is_pressure(i)) return bd_display_value(i, x, selection != 0);
    double bar = signals[i].unit==PRESSURE_PSI ? x / 14.5037738 :
                 signals[i].unit==PRESSURE_KPA ? x / 100.0 : x;
    return selection==2 ? bar * 100.0 : selection==1 ? bar : bar * 14.5037738;
}

const char *bd_unit_selected(unsigned i, unsigned selection) {
    if (!bd_is_pressure(i)) return bd_unit(i, selection != 0);
    return selection==2 ? "kPa" : selection==1 ? "bar" : "psi";
}

int bd_bar(unsigned i, double x) {
    if (i >= BD_COUNT || !isfinite(x)) return 0;
    double y = (x - signals[i].lo) * 1000 / (signals[i].hi - signals[i].lo);
    if (y < 0) y = 0;
    if (y > 1000) y = 1000;
    return (int)(y + .5);
}

int bd_is_tyre(unsigned i) { return i >= BD_TIRE_FL && i <= BD_TIRE_RR; }

/* One decimal with an ASCII point whatever the process locale, like bd_encode's
   fixed_decimal: the plugin runs inside the HMI, whose numeric locale is not ours to assume. */
static int tyre_decimal(double value, const char *radix, char *out, size_t size) {
    char *p;
    const size_t width = strlen(radix);
    int n = snprintf(out, size, "%.1f", value);
    if (n < 0 || (size_t)n >= size) return 0;
    p = out + (*out == '-');
    if (*p < '0' || *p > '9') return 0;            /* includes nonfinite input */
    while (*p >= '0' && *p <= '9') ++p;
    if (strncmp(p, radix, width) || p[width] < '0' || p[width] > '9' || p[width+1]) return 0;
    memmove(p + 1, p + width, 2);                  /* one fractional digit and terminator */
    *p = '.';
    return 1;
}

int bd_tyre_encode(const bd_tyre_frame *f, char *out, size_t len) {
    char radix[NUMERIC_RADIX_SIZE], v[8][32];
    unsigned i;
    int n;
    if (!f || !out || !len || !numeric_radix(radix)) return -1;
    for (i = 0; i < 4; ++i)
        if (!tyre_decimal(f->psi[i], radix, v[i], sizeof v[i]) ||
            !tyre_decimal(f->celsius[i], radix, v[4+i], sizeof v[4+i])) return -1;
    n = snprintf(out, len, "NBT1 %lu %u %llu %s %s %s %s %s %s %s %s %u %u\n",
                 (unsigned long)f->seq, f->valid & 3u, (unsigned long long)f->sent_ms,
                 v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7],
                 f->age_ms[0], f->age_ms[1]);
    return n < 0 || (size_t)n >= len ? -1 : n;
}

/* Same discipline as bd_parse: a bounded copy, every field range-checked, nothing trailing,
   and *out untouched unless the whole message is good. Ranges match bd_decode_ring's gates
   (psi 1..80, C -39..150) so a value the decoder would refuse cannot arrive by this route;
   0 is accepted for a set that is not valid, which is what the worker sends then. */
/* Each numeric field needs at least one whitespace before it, so two fields cannot run
   together ("34+36", "34-1"), and is plain decimal: no sign but a leading '-' on reals, no
   exponent, hex, inf or nan. */
static int tyre_gap(char **cursor) {
    char *p = *cursor;
    if (!isspace((unsigned char)*p)) return 0;
    while (isspace((unsigned char)*p)) ++p;
    *cursor = p;
    return 1;
}

static int tyre_uint(char **cursor, unsigned long long max, unsigned long long *out) {
    char *p = *cursor, *end;
    unsigned long long u;
    if (!tyre_gap(&p) || *p < '0' || *p > '9') return 0;
    errno = 0;
    u = strtoull(p, &end, 10);
    if (end == p || errno || u > max || (*end && !isspace((unsigned char)*end))) return 0;
    *out = u;
    *cursor = end;
    return 1;
}

static int tyre_real(char **cursor, double lo, double hi, double *out) {
    char *p = *cursor, *q, *end, radix[NUMERIC_RADIX_SIZE], number[64];
    double v;
    int digits = 0;
    size_t used = 0, width;
    if (!tyre_gap(&p) || !numeric_radix(radix)) return 0;
    width = strlen(radix);
    q = p + (*p == '-');
    while (*q >= '0' && *q <= '9') { ++q; ++digits; }
    if (*q == '.') for (++q; *q >= '0' && *q <= '9'; ++q) ++digits;
    if (!digits || (*q && !isspace((unsigned char)*q))) return 0;
    /* The wire always uses '.'; strtod reads the process locale's separator. */
    for (end = p; end < q; ++end) {
        if (*end == '.') {
            if (used + width >= sizeof number) return 0;
            memcpy(number + used, radix, width); used += width;
        } else {
            if (used + 1 >= sizeof number) return 0;
            number[used++] = *end;
        }
    }
    number[used] = 0;
    v = strtod(number, &end);
    if (*end || !isfinite(v) || v < lo || v > hi) return 0;
    *out = v;
    *cursor = q;
    return 1;
}

int bd_tyre_parse(const char *data, size_t len, bd_tyre_frame *out) {
    char b[BD_TYRE_MAX_PACKET];
    char *p;
    bd_tyre_frame f;
    unsigned long long u;
    unsigned i;
    if (!data || !out || len < 5 || len >= sizeof b || memchr(data, 0, len)) return 0;
    memcpy(b, data, len); b[len] = 0;
    if (memcmp(b, "NBT1", 4)) return 0;
    memset(&f, 0, sizeof f);
    p = b + 4;
    if (!tyre_uint(&p, UINT32_MAX, &u)) return 0;
    f.seq = (uint32_t)u;
    if (!tyre_uint(&p, 3u, &u)) return 0;
    f.valid = (unsigned)u;
    if (!tyre_uint(&p, UINT64_MAX, &u)) return 0;
    f.sent_ms = u;
    for (i = 0; i < 4; ++i) if (!tyre_real(&p, 0.0, 80.0, &f.psi[i])) return 0;
    for (i = 0; i < 4; ++i) if (!tyre_real(&p, -40.0, 150.0, &f.celsius[i])) return 0;
    for (i = 0; i < 2; ++i) {
        if (!tyre_uint(&p, 999999u, &u)) return 0;
        f.age_ms[i] = (unsigned)u;
    }
    while (isspace((unsigned char)*p)) ++p;
    if (*p) return 0;
    for (i = 0; i < 4; ++i) {
        if ((f.valid & 1u) && f.psi[i] < 1.0) return 0;
        if ((f.valid & 2u) && f.celsius[i] < -39.5) return 0;   /* C09 raw 1 = -39.4 C */
    }
    /* A read cannot predate the clock it is measured on: such an age is not a sample time. */
    for (i = 0; i < 2; ++i)
        if ((f.valid & (1u << i)) && f.age_ms[i] > f.sent_ms) return 0;
    *out = f;
    return 1;
}

int bd_tyre_fresh(const bd_tyre_frame *f, unsigned which, uint64_t elapsed) {
    if (!f || which > 1 || !(f->valid & (1u << which))) return 0;
    return elapsed < BD_TYRE_STALE_MS && f->age_ms[which] < BD_TYRE_STALE_MS - elapsed;
}
