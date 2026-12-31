#ifndef HUD_TACH_H
#define HUD_TACH_H

/* Sport-only 230x36 HUD tach: gate, renderer and RLE32 encoder.
   Pure logic: no I/O, no clocks, no allocation. It sends nothing to the car. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    HT_WIDTH = 230, HT_HEIGHT = 36,
    HT_PIXELS = HT_WIDTH * HT_HEIGHT,
    HT_BGRA_BYTES = HT_PIXELS * 4,
    /* Every pixel its own tuple, plus 8 bytes of padding. */
    HT_RLE_MAX = HT_PIXELS * 5 + 8,

    HT_SEGMENTS = 24, HT_SEG_X0 = 4, HT_SEG_PITCH = 8, HT_SEG_W = 7,
    HT_BAND_Y0 = 2, HT_BAND_H = 32,
    /* 5x7 gear glyph drawn 4x, in the cell right of the band. */
    HT_GEAR_X0 = 205, HT_GEAR_Y0 = 4, HT_GEAR_SCALE = 4,

    HT_AMBER_RPM = 5500, HT_RED_RPM = 6700, HT_SHIFT_RPM = 6900, HT_REDLINE_RPM = 7200,
    HT_AMBER_SEG = 18, HT_RED_SEG = 22,

    HT_MAX_RPM = 7500,         /* same plausibility gate as the CD0 decoder */
    HT_RPM_STALE_MS = 500,     /* design choice, not measured on the car */
    HT_GEAR_STALE_MS = 1000,
    HT_FLASH_PHASE_MS = 125,   /* 4 Hz */

    /* driving.mode value reported for Sport on J29; not yet captured on this car. */
    HT_MODE_SPORT = 4
};

typedef struct {
    int mode_valid;    /* nonzero only while the drive-mode source is known good */
    int mode;          /* raw driving.mode value */
    int rpm_valid;
    double rpm;
    uint64_t rpm_ms;   /* monotonic time of the RPM sample */
    int gear_valid;
    int gear;          /* raw MOST 05.00:228 value */
    uint64_t gear_ms;
} ht_input;

enum ht_band { HT_BAND_FILL, HT_BAND_SHIFT_ON, HT_BAND_SHIFT_OFF };

typedef struct {
    int visible;       /* 0: draw nothing and leave the factory HUD alone */
    int lit;           /* leading segments lit, 0..HT_SEGMENTS */
    enum ht_band band;
    char gear;         /* 'P' 'R' 'N' 'D' '1'..'8', or '-' when unknown */
} ht_state;

/* RPM at which a segment lights. Segment 0 lights as soon as the engine turns. */
int ht_segment_rpm(int segment);
/* Raw gear to its label. 1-3 are N, R, P; 5-12 are gears 1-8. Only Park (3) has been seen on
   this car; the rest is another car's mapping. */
char ht_gear_label(int raw);
/* Visible only in confirmed Sport with a fresh, plausible RPM. An unknown gear shows '-' and
   does not hide the tach. *shift_since belongs to the caller, starts at 0, and makes every
   shift flash begin with its bright phase. */
ht_state ht_evaluate(const ht_input *in, uint64_t now_ms, uint64_t *shift_since, int steady_shift);
/* Identifies the picture a state draws: equal keys, equal pictures. 0 when hidden. */
unsigned ht_key(const ht_state *state);
/* Renders canonical BGRA, alpha 255. Returns 0 without touching `out` when hidden. */
int ht_render(const ht_state *state, uint8_t out[HT_BGRA_BYTES]);
/* RLE32-encodes BGRA pixels. swap_rb applies the road-icon red/blue correction.
   Returns the encoded length, or 0 on bad arguments or a short buffer. */
size_t ht_encode(const uint8_t *bgra, size_t pixels, int swap_rb, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
