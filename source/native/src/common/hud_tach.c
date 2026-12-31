#include "hud_tach.h"

#include <string.h>

typedef struct { uint8_t r, g, b; } rgb;

static const rgb WHITE = {0xF0, 0xF4, 0xFF}, WHITE_DIM = {0x19, 0x1B, 0x22};
static const rgb AMBER = {0xFF, 0xA8, 0x1E}, AMBER_DIM = {0x24, 0x18, 0x04};
static const rgb RED   = {0xFF, 0x38, 0x28}, RED_DIM   = {0x24, 0x06, 0x04};

int ht_segment_rpm(int segment) {
    if (segment <= 0) return 1;
    /* Linear over the redline, except that amber and red start at their own thresholds. */
    if (segment == HT_AMBER_SEG) return HT_AMBER_RPM;
    if (segment == HT_RED_SEG) return HT_RED_RPM;
    return segment * HT_REDLINE_RPM / HT_SEGMENTS;
}

/* 5x7, one byte per row, bit 4 leftmost. */
static const struct { char label; uint8_t row[7]; } GLYPHS[] = {
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}}, {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}}, {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}}, {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}}, {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}}, {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'N', {0x11, 0x19, 0x19, 0x15, 0x13, 0x13, 0x11}}, {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}}
};

char ht_gear_label(int raw) {
    if (raw < 1 || raw > 12) return '-';
    return "NRPD12345678"[raw - 1];
}

ht_state ht_evaluate(const ht_input *in, uint64_t now_ms, uint64_t *shift_since, int steady_shift) {
    ht_state s = {0, 0, HT_BAND_FILL, '-'};
    uint64_t since = *shift_since;
    *shift_since = 0;
    if (!in->mode_valid || in->mode != HT_MODE_SPORT) return s;
    /* Written so that NaN fails the range check. */
    if (!in->rpm_valid || !(in->rpm >= 0 && in->rpm <= HT_MAX_RPM)) return s;
    if (in->rpm_ms > now_ms || now_ms - in->rpm_ms > HT_RPM_STALE_MS) return s;

    s.visible = 1;
    while (s.lit < HT_SEGMENTS && in->rpm >= ht_segment_rpm(s.lit)) ++s.lit;
    if (in->gear_valid && in->gear_ms <= now_ms && now_ms - in->gear_ms <= HT_GEAR_STALE_MS)
        s.gear = ht_gear_label(in->gear);
    if (in->rpm >= HT_SHIFT_RPM) {
        if (since == 0 || since > now_ms) since = now_ms;
        *shift_since = since;
        s.band = !steady_shift && (now_ms - since) / HT_FLASH_PHASE_MS % 2 ? HT_BAND_SHIFT_OFF : HT_BAND_SHIFT_ON;
    }
    return s;
}

unsigned ht_key(const ht_state *s) {
    if (!s->visible) return 0;
    return 1u << 24 | (unsigned)s->band << 16 | (unsigned)(uint8_t)s->gear << 8 |
           (s->band == HT_BAND_FILL ? (unsigned)s->lit : 0u);
}

static rgb segment_colour(const ht_state *s, int i) {
    int lit = i < s->lit;
    if (s->band == HT_BAND_SHIFT_ON) return RED;
    if (s->band == HT_BAND_SHIFT_OFF) return RED_DIM;
    if (i >= HT_RED_SEG) return lit ? RED : RED_DIM;
    if (i >= HT_AMBER_SEG) return lit ? AMBER : AMBER_DIM;
    return lit ? WHITE : WHITE_DIM;
}

static void put_rect(uint8_t *out, int x0, int y0, int w, int h, rgb c) {
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x) {
            uint8_t *px = out + (y * HT_WIDTH + x) * 4;
            px[0] = c.b; px[1] = c.g; px[2] = c.r;
        }
}

static void put_gear(uint8_t *out, char gear) {
    for (size_t g = 0; g < sizeof GLYPHS / sizeof *GLYPHS; ++g) {
        if (GLYPHS[g].label != gear) continue;
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (GLYPHS[g].row[row] & 0x10 >> col)
                    put_rect(out, HT_GEAR_X0 + col * HT_GEAR_SCALE, HT_GEAR_Y0 + row * HT_GEAR_SCALE,
                             HT_GEAR_SCALE, HT_GEAR_SCALE, WHITE);
        return;
    }
}

int ht_render(const ht_state *state, uint8_t out[HT_BGRA_BYTES]) {
    if (!state->visible) return 0;
    memset(out, 0, HT_BGRA_BYTES);
    for (int p = 0; p < HT_PIXELS; ++p) out[p * 4 + 3] = 0xFF;
    for (int i = 0; i < HT_SEGMENTS; ++i)
        put_rect(out, HT_SEG_X0 + i * HT_SEG_PITCH, HT_BAND_Y0, HT_SEG_W, HT_BAND_H, segment_colour(state, i));
    put_gear(out, state->gear);
    return 1;
}

static int same_pixel(const uint8_t *bgra, size_t a, size_t b) {
    return memcmp(bgra + a * 4, bgra + b * 4, 4) == 0;
}

/* Tuple pixels go out as A,R,G,B. */
static void put_pixel(uint8_t *out, const uint8_t *px, int swap_rb) {
    out[0] = px[3];
    out[1] = swap_rb ? px[0] : px[2];
    out[2] = px[1];
    out[3] = swap_rb ? px[2] : px[0];
}

/* Tuples are a count byte then pixels: 0x80|n repeats one pixel n times, plain n is
   followed by n pixels, n is 1..127. Runs cross rows. The factory encoder emits a lone
   final pixel as its own tuple and always pads with 1..8 zero bytes to a multiple of 8. */
size_t ht_encode(const uint8_t *bgra, size_t pixels, int swap_rb, uint8_t *out, size_t cap) {
    size_t i = 0, n = 0, pad;
    if (!bgra || !out || pixels == 0 || pixels > HT_PIXELS) return 0;
    while (i < pixels) {
        size_t run = 1, count;
        while (run < 127 && i + run < pixels && same_pixel(bgra, i, i + run)) ++run;
        if (run > 1) {
            if (cap - n < 5) return 0;
            out[n] = (uint8_t)(0x80 | run);
            put_pixel(out + n + 1, bgra + i * 4, swap_rb);
            n += 5;
            i += run;
            continue;
        }
        count = 1;
        while (count < 127 && i + count + 1 < pixels && !same_pixel(bgra, i + count, i + count + 1)) ++count;
        if (cap - n < 1 + count * 4) return 0;
        out[n++] = (uint8_t)count;
        for (; count; --count, ++i, n += 4) put_pixel(out + n, bgra + i * 4, swap_rb);
    }
    pad = 8 - n % 8;
    if (cap - n < pad) return 0;
    memset(out + n, 0, pad);
    return n + pad;
}
