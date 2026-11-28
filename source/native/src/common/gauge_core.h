#ifndef BOOSTDECK_CORE_H
#define BOOSTDECK_CORE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {
#define SIGNAL(id, name, lo, hi, unit, wide, narrow) BD_##id,
#include "boost_signals.def"
#undef SIGNAL
    BD_COUNT
};
typedef char bd_channels_fit_mask[BD_COUNT < 32 ? 1 : -1];
const char *bd_name(unsigned i);
/* Alternate DIDs per tile: a second (third, fourth) identifier for the same physical
   quantity on the same ECU, so a refused read has another chance in the same cycle.
   Only one is tried per cycle -- see the alt_dids table in the gauge loop. */
enum { BD_MAX_ALTS = 3 };
enum { BD_MAX_PACKET = 768, BD_STALE_MS = 2500,
       /* On track a temperature that is 30 s old is still worth reading, and with a dongle
          on the K-CAN a temp read may only land that often. Boost and AFR keep the short
          window: a stale pressure reading misleads. */
       BD_TEMP_STALE_MS = 45000,
       BD_UDP_PORT = 42860 };
typedef struct {
    uint32_t seq;
    unsigned demo, valid;
    uint64_t sent_ms; /* sender CLOCK_MONOTONIC, shared by processes on the same QNX node */
    double value[BD_COUNT]; /* psi, gasoline-equivalent AFR, degrees, C, C, bar, bar, C
                               extended channels: ethanol %, oil temperature C, battery V */
    unsigned age_ms[BD_COUNT];
} bd_frame;
uint64_t bd_mono_ms(void);
int bd_decode_did(unsigned did, const unsigned char *data, size_t len, double *out);
/* Standard OBD-II mode 01 PIDs (SAE J1979): data bytes after the "41 <pid>" prefix. */
int bd_decode_obd(unsigned pid, const unsigned char *data, size_t len, double *out);
/* MOST ring FBlock 05.00 functions. Returns the number of values written, or 0 -- which
   means the reply length was wrong, cap was too small, the fkt is not decoded, or a value
   failed validation; the caller cannot distinguish these and should treat 0 as no reading.
   All or nothing: on 0 nothing is written, so a rejected frame leaves a last-good value
   in out[] intact. Multi-value order is per function -- CB8 is coolant then oil; C02, CFA
   and C09 are FL/FR/RL/RR and need cap >= 4. */
int bd_decode_ring(unsigned fkt, const unsigned char *data, size_t len, double *out, size_t cap);
int bd_encode(const bd_frame *f, char *out, size_t len);
int bd_parse(const char *data, size_t len, bd_frame *out);
int bd_is_fresh(const bd_frame *f, unsigned i, uint64_t elapsed_ms);
int bd_is_pressure(unsigned i);
double bd_display_selected(unsigned i, double value, unsigned selection);
const char *bd_unit_selected(unsigned i, unsigned selection);
double bd_display_value(unsigned i, double value, int metric);
int bd_bar(unsigned i, double value); /* normalized 0..1000, independent of units */
const char *bd_unit(unsigned i, int metric);
#ifdef __cplusplus
}
#endif
#endif
