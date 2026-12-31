/* Host workers only: decides what the fake DSI does when a worker falls back to MOST.
 * ID6_FAKE_MOST unset: no library, as on a unit without DSI. "up": a DME answering the gauge DIDs, OBD
 * 01 0C / 01 0D, the MHD slot selector, and the fault code read and clear. "no-server": the library loads
 * but no server answers. "drop": the link is lost at the fifth read. "mhd-refuse": "up", but 2F gets
 * 7F 2F 31. "codes-512" and "codes-513": "up", but 19 02 returns 127 codes in 512 or 513 bytes.
 * "clear-refuse": "up", but every 14 FF FF FF gets 7F 14 22.
 * "clear-silent": "up", but the first tunnel request (the clear, with no gateway) gets no reply.
 * ID6_FAKE_MOST_DELAY_MS (0-2000) slows each reply and the close by that much.
 * Each bind prints a marker the tests look for. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include "most/dsi_abi.h"
#include "fake_dme.h"

int fake_most_binds;   /* most_fake_bind calls in this process */

static void report(void)
{
    fprintf(stderr, "FAKE-MOST exit unregister_target=%d unregister_client=%d free=%d\n",
            fake_dsi_req_count(0x05), fake_dsi_req_count(0x10), fake_free_calls);
}

/* 59 02, the status mask, 127 codes of four bytes, then padding to n bytes. */
static void long_codes(size_t n)
{
    uint8_t b[513];
    size_t i;
    memset(b, 0, sizeof b);
    b[0] = 0x59; b[1] = 0x02; b[2] = 0xFF;
    for (i = 0; i < 127; ++i) {
        b[3 + 4 * i] = 0x01; b[4 + 4 * i] = (uint8_t)(i >> 8); b[5 + 4 * i] = (uint8_t)i; b[6 + 4 * i] = 0x08;
    }
    fake_dme_raw("1902", b, n);
}

/* "ring-walk": a ring that enumerates itself and keeps answering registers, so a walk that
   retargets from block to block can be exercised off the car. The blocks stay silent to
   function sends, which is the common case on the ring and the one a walk must not stall on. */
static volatile int g_ring_walk;

static void ring_sleep_us(long us)
{
    struct timespec ts;
    ts.tv_sec = us / 1000000L;
    ts.tv_nsec = (us % 1000000L) * 1000L;
    nanosleep(&ts, NULL);
}

static void *ring_walk_server(void *arg)
{
    int seen = 1;
    (void)arg;
    while (__atomic_load_n(&g_ring_walk, __ATOMIC_ACQUIRE)) {
        int now = fake_dsi_req_count(0x01);
        if (now > seen) {
            seen = now;
            fake_dme_give_target_up();
        }
        ring_sleep_us(500);
    }
    return NULL;
}

/* "tyres" / "tyres-crossed": the Vehicle block answers Gets of C02 (pressures 34.0, 36.0, 36.0,
   34.0 psi) and C09 (temperatures 59, 54, 52, 48 F) -- the values measured on the car. In
   "tyres-crossed" every C02 Get is answered by a C09 report first and the C02 report second,
   both 8 bytes, which is what a reader that takes "the first report" gets wrong. Replies go
   out from this thread, never from the send hook, which runs under the client's send lock. */
static volatile int g_tyres, g_tyres_crossed;
static volatile unsigned g_tyre_pending;   /* 0x1000 | fkt of the last Get, 0 when answered */
static int g_tyre_gets_c02, g_tyre_gets_c09;

static void tyre_send(const fake_req_t *r)
{
    /* dsi_send_fn writes: client, transport, kind, flags, tgt, src, fblock, inst, fkt, op, ... */
    if (r->id != 0x02 || r->n < 10) return;
    if (r->w[6].size != 1 || r->w[8].size != 2 || r->w[9].size != 1) return;
    if (r->w[6].bytes[0] != 0x05 || r->w[7].bytes[0] != 0x00 || r->w[9].bytes[0] != 0x01) return;
    {
        uint16_t fkt;
        memcpy(&fkt, r->w[8].bytes, 2);
        if (fkt == 0xC02) __atomic_add_fetch(&g_tyre_gets_c02, 1, __ATOMIC_RELAXED);
        if (fkt == 0xC09) __atomic_add_fetch(&g_tyre_gets_c09, 1, __ATOMIC_RELAXED);
        __atomic_store_n(&g_tyre_pending, 0x1000u | fkt, __ATOMIC_RELEASE);
    }
}

static void *tyre_server(void *arg)
{
    static const uint8_t c02[] = {0x01,0x54, 0x01,0x68, 0x01,0x68, 0x01,0x54};
    static const uint8_t c09[] = {0x00,0x63, 0x00,0x5e, 0x00,0x5c, 0x00,0x58};
    (void)arg;
    while (__atomic_load_n(&g_tyres, __ATOMIC_ACQUIRE)) {
        unsigned pend = __atomic_exchange_n(&g_tyre_pending, 0u, __ATOMIC_ACQ_REL);
        if (pend == (0x1000u | 0xC02)) {
            ring_sleep_us(2000);
            if (g_tyres_crossed) fake_dme_deliver_ring(0x05, 0x00, 0xC09, c09, sizeof c09);
            fake_dme_deliver_ring(0x05, 0x00, 0xC02, c02, sizeof c02);
        } else if (pend == (0x1000u | 0xC09)) {
            ring_sleep_us(2000);
            fake_dme_deliver_ring(0x05, 0x00, 0xC09, c09, sizeof c09);
        }
        ring_sleep_us(500);
    }
    return NULL;
}

static void tyre_report(void)
{
    fprintf(stderr, "FAKE-MOST tyre gets c02=%d c09=%d\n", g_tyre_gets_c02, g_tyre_gets_c09);
}

/* "hud": the Vehicle block answers Gets of CD0 (RPM), 228 (gear) and C73 (drive mode) from the file
   named by ID6_FAKE_HUD, read afresh each time: "rpm gear mode", where -1 means no answer. */
static volatile unsigned g_hud_pending;

static void hud_send(const fake_req_t *r)
{
    uint16_t fkt;
    if (r->id != 0x02 || r->n < 10 || r->w[6].size != 1 || r->w[8].size != 2 || r->w[9].size != 1) return;
    if (r->w[6].bytes[0] != 0x05 || r->w[7].bytes[0] != 0x00 || r->w[9].bytes[0] != 0x01) return;
    memcpy(&fkt, r->w[8].bytes, 2);
    __atomic_store_n(&g_hud_pending, 0x1000u | fkt, __ATOMIC_RELEASE);
}

static void *hud_server(void *path)
{
    for (;;) {
        unsigned pend = __atomic_exchange_n(&g_hud_pending, 0u, __ATOMIC_ACQ_REL);
        int rpm = -1, gear = -1, mode = -1;
        FILE *f = pend ? fopen(path, "r") : NULL;
        if (f) {
            if (fscanf(f, "%d %d %d", &rpm, &gear, &mode) != 3) rpm = gear = mode = -1;
            fclose(f);
        }
        if (pend == (0x1000u | 0xCD0) && rpm >= 0) {
            uint8_t b[2];
            b[0] = (uint8_t)(rpm * 4 >> 8); b[1] = (uint8_t)(rpm * 4);
            fake_dme_deliver_ring(0x05, 0x00, 0xCD0, b, 2);
        } else if (pend == (0x1000u | 0x228) && gear >= 0) {
            uint8_t b = (uint8_t)gear;
            fake_dme_deliver_ring(0x05, 0x00, 0x228, &b, 1);
        } else if (pend == (0x1000u | 0xC73) && mode >= 0) {
            uint8_t b[4] = {0, 0, 0, 0};
            b[0] = (uint8_t)mode;
            fake_dme_deliver_ring(0x05, 0x00, 0xC73, b, 4);
        }
        ring_sleep_us(500);
    }
    return NULL;
}

static void ring_walk_handshake(void)
{
    fake_dsi_connect();
    fake_dme_give_client();
    while (fake_dsi_req_count(0x01) == 0) ring_sleep_us(200);
    fake_dme_give_registry();
    fake_dme_give_target_up();
}

int most_fake_bind(void)
{
    static const struct { uint16_t did; uint8_t n, b[2]; } dids[] = {
        {0x4201,2,{0x63,0xca}}, {0x4205,2,{0x31,0xe5}}, {0x5889,2,{0x10,0x4e}}, {0x4402,2,{0x00,0xc8}},
        {0x580f,1,{0x82,0}}, {0x581e,1,{0x82,0}}, {0x6000,1,{0x6d,0}},
        {0x4650,1,{0x9c,0}}, {0x56d7,2,{0x11,0x69}}, {0x586f,2,{0x09,0xc1}},
        {0x4300,2,{0x0b,0xf8}}
    };
    static const uint8_t rpm[] = {0x41,0x0C,0x1A,0xF8}, kph[] = {0x41,0x0D,0x3C}, cleared[] = {0x54};
    static const uint8_t unmatched[] = {0x62,0x00,0x00};
    static const uint8_t codes[] = {0x59,0x02,0xFF,0x12,0x34,0x56,0x2F,0x0A,0xBC,0xDE,0x08};
    const char *mode = getenv("ID6_FAKE_MOST"), *delay = getenv("ID6_FAKE_MOST_DELAY_MS");
    unsigned i;
    ++fake_most_binds;
    fprintf(stderr, "FAKE-MOST bind %s\n", mode ? mode : "unset");
    if (!mode) return -1;
    fake_dsi_reset();
    atexit(report);
    if (!strcmp(mode, "no-server")) { fake_dme_start(FAKE_NO_SERVER); return 0; }
    /* The ring reports its (device, key) registry and our key is not in it: the one path
       that exercises the registry listing, which is how we enumerate the ring's FBlocks. */
    if (!strcmp(mode, "ring")) { fake_dme_start(FAKE_NO_TARGET); return 0; }
    if (strcmp(mode, "up") && strcmp(mode, "drop") && strcmp(mode, "mhd-refuse") &&
        strcmp(mode, "codes-512") && strcmp(mode, "codes-513") && strcmp(mode, "ring-walk") &&
        strcmp(mode, "bm3-unknown") && strcmp(mode, "contended") &&
        strcmp(mode, "contended-hard") &&
        strcmp(mode, "gauge-mismatch") && strcmp(mode, "tyres") &&
        strcmp(mode, "tyres-crossed") && strcmp(mode, "clear-refuse") &&
        strcmp(mode, "clear-silent") && strcmp(mode, "hud")) return -1;
    fake_dme_start(FAKE_UP);
    if (!strcmp(mode, "hud")) {
        pthread_t t;
        fake_dsi_set_send_hook(hud_send);
        if (getenv("ID6_FAKE_HUD") && pthread_create(&t, NULL, hud_server, getenv("ID6_FAKE_HUD")) == 0)
            pthread_detach(t);
        return 0;
    }
    if (!strcmp(mode, "tyres") || !strcmp(mode, "tyres-crossed")) {
        pthread_t t;
        g_tyres_crossed = !strcmp(mode, "tyres-crossed");
        fake_dsi_set_send_hook(tyre_send);
        __atomic_store_n(&g_tyres, 1, __ATOMIC_RELEASE);
        atexit(tyre_report);
        if (pthread_create(&t, NULL, tyre_server, NULL) == 0) pthread_detach(t);
        return 0;
    }
    if (!strcmp(mode, "ring-walk")) {
        pthread_t t;
        fake_dme_set_handshake(ring_walk_handshake);
        __atomic_store_n(&g_ring_walk, 1, __ATOMIC_RELEASE);
        if (pthread_create(&t, NULL, ring_walk_server, NULL) == 0) pthread_detach(t);
    }
    if (delay && atoi(delay) > 0 && atoi(delay) <= 2000) fake_dme_hold_ms(atoi(delay));
    if (!strcmp(mode, "drop")) fake_dme_drop_link_after(5);
    if (!strcmp(mode, "mhd-refuse")) fake_dme_refuse("2F", 0x31, 0);
    /* The car on 2026-12-05: the DME clear through the tunnel drew 7F 14 22 every time. */
    if (!strcmp(mode, "clear-refuse")) fake_dme_refuse("14", 0x22, 0);
    if (!strcmp(mode, "clear-silent")) fake_dme_silent_window(1, 1);
    /* Nine of every ten tunnel requests refused as busy. With the dongle in, the car's
       read rate fell from about 8/s to 0.04/s, so this is the severity that matters. */
    if (!strcmp(mode, "contended")) fake_dme_tunnel_busy_every(10);
    /* The rate actually measured on the car with the steering-wheel hub fitted: 3 of 50
       reads answered, i.e. about 94% busy. "contended" at 90% is too generous to
       reproduce the lockout the real rate provokes. */
    if (!strcmp(mode, "contended-hard")) fake_dme_tunnel_busy_every(17);
    if (!strcmp(mode, "codes-512")) long_codes(512);
    if (!strcmp(mode, "codes-513")) long_codes(513);
    for (i = 0; i < sizeof dids / sizeof dids[0]; ++i) {
        if (!strcmp(mode, "gauge-mismatch") && dids[i].did == 0x5889)
            fake_dme_raw("225889", unmatched, sizeof unmatched);
        else
            fake_dme_plain(dids[i].did, dids[i].b, dids[i].n);
    }
    fake_dme_raw("010C", rpm, sizeof rpm);
    fake_dme_raw("010D", kph, sizeof kph);
    for (i = 0; i < 4; ++i) {   /* 2F 01 <slot> echoes the slot */
        char hex[7];
        uint8_t echo[3] = {0x6F, 0x01, 0};
        echo[2] = (uint8_t)i;
        snprintf(hex, sizeof hex, "2F01%02X", i);
        fake_dme_raw(hex, echo, sizeof echo);
    }
    {
        static const uint8_t clear[] = {0x6c, 0x03, 0xf3, 0x01}, define[] = {0x6c, 0x02, 0xf3, 0x01};
        static const uint8_t map[] = {0x7d}, map_read[] = {0x63, 1};
        static const uint8_t sound[] = {0x6e, 0x5f, 0xfd};
        static const uint8_t flap_auto[] = {0x6f, 0x60, 0xfd, 0};
        static const uint8_t flap_adjust[] = {0x6f, 0x60, 0xfd, 3};
        uint8_t rom[258] = {0x62, 0xf3, 0x01};
        const char *profile = !strcmp(mode, "bm3-unknown") ? "BM3_R #UNKNOWN" : "BM3_R #011000";
        memcpy(rom + 3, profile, strlen(profile));
        fake_dme_raw("2C03F301", clear, sizeof clear);
        fake_dme_raw("2C02F30124807FFE5000FF", define, sizeof define);
        fake_dme_raw("22F301", rom, sizeof rom);
        fake_dme_raw("3D14D001D006020101", map, sizeof map);
        fake_dme_raw("2314D001D00601", map_read, sizeof map_read);
        fake_dme_raw("2E5FFD00", sound, sizeof sound);
        fake_dme_raw("2F60FD00", flap_auto, sizeof flap_auto);
        fake_dme_raw("2F60FD0303E8", flap_adjust, sizeof flap_adjust);   /* this car's open value */
        fake_dme_raw("2F60FD032328", flap_adjust, sizeof flap_adjust);
    }
    fake_dme_raw("1902AF", codes, sizeof codes);
    fake_dme_raw("14FFFFFF", cleared, sizeof cleared);
    {   /* TesterPresent, the transport probe's request */
        static const uint8_t present[] = {0x7E, 0x00};
        fake_dme_raw("3E00", present, sizeof present);
    }
    return 0;
}
