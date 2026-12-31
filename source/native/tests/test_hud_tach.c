#include "hud_tach.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0, checks = 0;
#define CHECK(cond) do { ++checks; if (!(cond)) { \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static uint8_t frame[HT_BGRA_BYTES], back[HT_BGRA_BYTES], rle[HT_RLE_MAX];

static ht_input sport(double rpm) {
    ht_input in = {1, HT_MODE_SPORT, 1, 0, 1000, 1, 7, 1000};   /* raw 7 is third gear */
    in.rpm = rpm;
    return in;
}

static ht_state eval(const ht_input *in, uint64_t now) {
    uint64_t since = 0;
    return ht_evaluate(in, now, &since, 0);
}

static ht_state at(double rpm) {
    ht_input in = sport(rpm);
    return eval(&in, 1000);
}

static unsigned pixel(int x, int y) {   /* 0xAARRGGBB */
    const uint8_t *p = frame + (y * HT_WIDTH + x) * 4;
    return (unsigned)p[3] << 24 | (unsigned)p[2] << 16 | (unsigned)p[1] << 8 | p[0];
}
static unsigned seg(int i) { return pixel(HT_SEG_X0 + i * HT_SEG_PITCH, HT_BAND_Y0); }

/* Independent strict decoder: rejects bad counts, truncation and wrong padding. */
static int decode(const uint8_t *in, size_t len, uint8_t *out, size_t pixels) {
    size_t i = 0, n = 0;
    while (n < pixels) {
        size_t count, k;
        int repeat;
        if (i >= len) return 0;
        repeat = in[i] & 0x80; count = in[i++] & 0x7F;
        if (!count || n + count > pixels) return 0;
        for (k = 0; k < count; ++k, ++n) {
            if (i + 4 > len) return 0;
            out[n * 4] = in[i + 3]; out[n * 4 + 1] = in[i + 2];
            out[n * 4 + 2] = in[i + 1]; out[n * 4 + 3] = in[i];
            if (!repeat || k + 1 == count) i += 4;
        }
    }
    if (len % 8 || len - i < 1 || len - i > 8) return 0;
    for (; i < len; ++i) if (in[i]) return 0;
    return 1;
}

static void test_sport_only(void) {
    ht_input in = sport(3000);
    CHECK(eval(&in, 1000).visible);
    for (int mode = -1; mode < 256; ++mode) {
        in.mode = mode;
        CHECK(eval(&in, 1000).visible == (mode == 4));
    }
    in.mode = 4; in.mode_valid = 0;
    CHECK(!eval(&in, 1000).visible);
}

static void test_bad_rpm_hides(void) {
    ht_input in = sport(3000);
    CHECK(eval(&in, 1000 + HT_RPM_STALE_MS).visible);
    CHECK(!eval(&in, 1001 + HT_RPM_STALE_MS).visible);
    CHECK(!eval(&in, 999).visible);
    in.rpm_valid = 0;
    CHECK(!eval(&in, 1000).visible);
    CHECK(!at(-1).visible);
    CHECK(!at(7500.25).visible);
    CHECK(!at(NAN).visible);
    CHECK(at(0).visible && at(0).lit == 0);
}

static void test_locked_thresholds(void) {
    CHECK(at(5499.75).lit == 18 && at(5500).lit == 19);
    CHECK(at(6699.75).lit == 22 && at(6700).lit == 23);
    CHECK(at(6899.75).band == HT_BAND_FILL && at(6900).band != HT_BAND_FILL);
    CHECK(at(7200).band != HT_BAND_FILL && at(7500).band != HT_BAND_FILL);
    for (int i = 1; i < HT_SEGMENTS; ++i) CHECK(ht_segment_rpm(i) > ht_segment_rpm(i - 1));
    for (int r = 1; r <= 7500; ++r) CHECK(at(r).lit >= at(r - 1).lit);
}

static void test_flash(void) {
    ht_input in = sport(7000);
    uint64_t since = 0;
    for (uint64_t start = 1000; start < 1250; start += 25) {   /* bright first, whenever it starts */
        since = 0;
        in.rpm_ms = start;
        CHECK(ht_evaluate(&in, start, &since, 0).band == HT_BAND_SHIFT_ON);
        CHECK(ht_evaluate(&in, start + 124, &since, 0).band == HT_BAND_SHIFT_ON);
        CHECK(ht_evaluate(&in, start + 125, &since, 0).band == HT_BAND_SHIFT_OFF);
        CHECK(ht_evaluate(&in, start + 250, &since, 0).band == HT_BAND_SHIFT_ON);
        CHECK(ht_evaluate(&in, start + 125, &since, 1).band == HT_BAND_SHIFT_ON);
    }
    in.rpm = 6000;
    CHECK(ht_evaluate(&in, in.rpm_ms, &since, 0).band == HT_BAND_FILL && since == 0);
}

static void test_gear(void) {
    static const char want[] = "-NRPD12345678-";
    ht_input in = sport(3000);
    for (int raw = 0; raw < 14; ++raw) CHECK(ht_gear_label(raw) == want[raw]);
    CHECK(ht_gear_label(-1) == '-' && ht_gear_label(255) == '-');
    CHECK(eval(&in, 1000).gear == '3');
    in.rpm_ms = 2000;
    CHECK(eval(&in, 2000).gear == '3');
    CHECK(eval(&in, 2001).gear == '-' && eval(&in, 2001).visible);
    in.gear_ms = 2000; in.gear_valid = 0;
    CHECK(eval(&in, 2000).gear == '-');
}

static void test_key(void) {
    ht_state hidden = {0, 5, HT_BAND_FILL, '3'}, a = at(3000), b = at(3100), c = at(3300);
    CHECK(ht_key(&hidden) == 0 && ht_key(&a) != 0);
    CHECK(ht_key(&a) == ht_key(&b) && ht_key(&a) != ht_key(&c));
    b.gear = '4';
    CHECK(ht_key(&a) != ht_key(&b));
    a = at(6900); b = at(7300);
    CHECK(ht_key(&a) == ht_key(&b));
}

static void test_pixels(void) {
    int lit = 0;
    ht_state s = at(6700), hidden = {0, 0, HT_BAND_FILL, '-'};
    CHECK(ht_render(&s, frame));
    CHECK(seg(0) == 0xFFF0F4FFu && seg(17) == 0xFFF0F4FFu);
    CHECK(seg(18) == 0xFFFFA81Eu && seg(21) == 0xFFFFA81Eu);
    CHECK(seg(22) == 0xFFFF3828u && seg(23) == 0xFF240604u);
    CHECK(pixel(205, 4) == 0xFFF0F4FFu && pixel(205, 8) == 0xFF000000u);   /* the 3's top bar */
    for (int y = 0; y < HT_HEIGHT; ++y)
        for (int x = 0; x < HT_WIDTH; ++x) {
            int i = (x - 4) / 8;
            int inside = y >= 2 && y < 34 && x >= 4 && i < 24 && (x - 4) % 8 < 7;
            CHECK(pixel(x, y) >> 24 == 0xFF);
            if (x >= 205 && x < 225 && y >= 4 && y < 32) { lit += pixel(x, y) == 0xFFF0F4FFu; continue; }
            CHECK(inside ? pixel(x, y) == seg(i) : pixel(x, y) == 0xFF000000u);
        }
    CHECK(lit == 14 * 16);   /* 14 lit cells of 4x4 */
    s = at(6900);
    CHECK(ht_render(&s, frame));
    for (int i = 0; i < HT_SEGMENTS; ++i) CHECK(seg(i) == 0xFFFF3828u);
    s.band = HT_BAND_SHIFT_OFF;
    CHECK(ht_render(&s, frame));
    for (int i = 0; i < HT_SEGMENTS; ++i) CHECK(seg(i) == 0xFF240604u);
    memset(frame, 0x5A, sizeof frame);
    CHECK(!ht_render(&hidden, frame));
    CHECK(frame[0] == 0x5A && frame[HT_BGRA_BYTES - 1] == 0x5A);
}

static void test_encoder_vectors(void) {
    /* B,G,R,A input: two alike, then two singles. */
    static const uint8_t in[] = {1,2,3,255, 1,2,3,255, 4,5,6,255, 7,8,9,255};
    static const uint8_t plain[] = {0x82,255,3,2,1, 1,255,6,5,4, 1,255,9,8,7, 0};
    static const uint8_t swapped[] = {0x82,255,1,2,3, 1,255,4,5,6, 1,255,7,8,9, 0};
    uint8_t alike[128 * 4];
    CHECK(ht_encode(in, 4, 0, rle, sizeof rle) == sizeof plain && !memcmp(rle, plain, sizeof plain));
    CHECK(ht_encode(in, 4, 1, rle, sizeof rle) == sizeof swapped && !memcmp(rle, swapped, sizeof swapped));
    memset(alike, 0xFF, sizeof alike);   /* 127 + 1: the limit splits the run */
    CHECK(ht_encode(alike, 128, 0, rle, sizeof rle) == 16 && rle[0] == 0xFF && rle[5] == 1);
    CHECK(ht_encode(in, 0, 0, rle, sizeof rle) == 0);
    CHECK(ht_encode(in, HT_PIXELS + 1, 0, rle, sizeof rle) == 0);
    for (size_t cap = 0; cap < sizeof plain; ++cap) CHECK(ht_encode(in, 4, 0, rle, cap) == 0);
}

static void test_round_trips(void) {
    size_t biggest = 0;
    unsigned seed = 1;
    for (int rpm = 0; rpm <= 7500; rpm += 50) {
        ht_state s = at(rpm);
        size_t n;
        ht_render(&s, frame);
        n = ht_encode(frame, HT_PIXELS, 0, rle, sizeof rle);
        CHECK(n && decode(rle, n, back, HT_PIXELS) && !memcmp(frame, back, sizeof frame));
        if (n > biggest) biggest = n;
    }
    for (int round = 0; round < 200; ++round) {   /* few colours, so runs and literals mix */
        size_t pixels = 1 + (size_t)round * 41, n;
        for (size_t p = 0; p < pixels * 4; ++p) {
            seed = seed * 1103515245u + 12345u;
            frame[p] = p % 4 ? 0xFF : (uint8_t)((seed >> 16) % (2 + round % 5));
        }
        n = ht_encode(frame, pixels, 0, rle, sizeof rle);
        CHECK(n && decode(rle, n, back, pixels) && !memcmp(frame, back, pixels * 4));
    }
    for (size_t p = 0; p < HT_PIXELS; ++p) {      /* no two neighbours alike */
        frame[p * 4] = (uint8_t)p; frame[p * 4 + 1] = (uint8_t)(p >> 8);
        frame[p * 4 + 2] = 0; frame[p * 4 + 3] = 0xFF;
    }
    CHECK(ht_encode(frame, HT_PIXELS, 0, rle, sizeof rle) > 0);
    printf("largest tach frame: %u bytes\n", (unsigned)biggest);
}

int main(void) {
    test_sport_only();
    test_bad_rpm_hides();
    test_locked_thresholds();
    test_flash();
    test_gear();
    test_key();
    test_pixels();
    test_encoder_vectors();
    test_round_trips();
    printf("test-hud-tach: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
