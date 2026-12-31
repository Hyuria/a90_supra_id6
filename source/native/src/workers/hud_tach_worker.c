/* hud-tach: the Sport tach on the factory HUD, as a bounded parked trial.
 *
 * Reads RPM, gear and drive mode from the MOST Vehicle block (05.00: CD0, 228, C73; Gets only, no
 * diagnostics, no cable) and shows the tach through the cluster's guidance service while the car is in
 * Sport. Leaving Sport, losing RPM, the time limit or a signal takes it down again.
 *
 *   hud-tach --inputs [--seconds N]
 *       Print the three readings. Never contacts the cluster.
 *   hud-tach --guidance-stopped --profile FILE [--seconds N] [--steady]
 *       Draw. N is 1-30, default 10.
 *
 * It cannot tell when factory navigation starts and does not yield to it, so it is not for driving and
 * must not be started automatically. --guidance-stopped is the operator's word that guidance is off.
 *
 * Exit: 0 clean, 1 stopped early but clean, 2 usage, 3 the cluster's state is unknown.
 */
#ifdef __QNX__
#define _QNX_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#endif
#include "diag_link.h"
#include "gauge_core.h"
#include "hud_strip.h"
#include "hud_tach.h"
#include "most/most_link.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum {
    REPLY_MS = 500,
    UPLOAD_MIN_MS = 250,       /* 4 new pictures a second: the rate shown to work on the 2026 Supra */
    RPM_WAIT_MS = 60, SLOW_WAIT_MS = 40, SLOW_EVERY_MS = 200, MODE_STALE_MS = 1000,
    LOOP_MS = 15
};

typedef struct { ht_input in; uint64_t mode_ms, slow_ms; int slow_turn; } inputs;

static uint64_t clock_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static void nap(unsigned ms) {
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&t, 0);
}

/* ---- car data ---- */

static int get(uint16_t fkt, unsigned wait_ms, uint8_t *out, size_t cap, size_t *n) {
    return most_get_fn(0x05, 0x00, fkt, wait_ms, out, cap, n) == 1;
}

static void poll_inputs(inputs *v) {
    uint8_t b[16];
    size_t n = 0;
    double rpm;
    uint64_t asked = clock_ms();
    if (get(0xCD0, RPM_WAIT_MS, b, sizeof b, &n)) {
        /* A malformed or out-of-range answer is a reason to hide, not to keep the last value. */
        v->in.rpm_valid = bd_decode_ring(0xCD0, b, n, &rpm, 1) == 1;
        if (v->in.rpm_valid) { v->in.rpm = rpm; v->in.rpm_ms = asked; }
    }
    if (asked - v->slow_ms >= SLOW_EVERY_MS / 2) {   /* gear and mode take turns */
        v->slow_ms = asked;
        v->slow_turn = !v->slow_turn;
        if (v->slow_turn) {
            if (get(0xC73, SLOW_WAIT_MS, b, sizeof b, &n)) {
                v->in.mode_valid = n == 4;
                v->in.mode = b[0];
                v->mode_ms = asked;
            }
        } else if (get(0x228, SLOW_WAIT_MS, b, sizeof b, &n)) {
            v->in.gear_valid = n == 1;
            v->in.gear = b[0];
            v->in.gear_ms = asked;
        }
    }
    if (clock_ms() - v->mode_ms > MODE_STALE_MS) v->in.mode_valid = 0;
}

static int show_inputs(unsigned seconds) {
    inputs v;
    const uint64_t end = clock_ms() + seconds * 1000u;
    memset(&v, 0, sizeof v);
    while (diag_running && clock_ms() < end) {
        const uint64_t round = clock_ms() + 500;
        while (diag_running && clock_ms() < round) { poll_inputs(&v); nap(LOOP_MS); }
        printf("rpm ");
        if (v.in.rpm_valid && clock_ms() - v.in.rpm_ms <= HT_RPM_STALE_MS) printf("%.0f", v.in.rpm); else printf("--");
        printf("  gear raw ");
        if (v.in.gear_valid && clock_ms() - v.in.gear_ms <= HT_GEAR_STALE_MS)
            printf("%d (%c)", v.in.gear, ht_gear_label(v.in.gear)); else printf("--");
        printf("  mode raw ");
        if (v.in.mode_valid) printf("%d%s\n", v.in.mode, v.in.mode == HT_MODE_SPORT ? " (Sport)" : "");
        else printf("--\n");
    }
    return 0;
}

/* ---- cluster connection ---- */

typedef struct { struct sockaddr_in peer; int fd; } cluster;

static int wait_fd(int fd, short events, uint64_t deadline) {
    for (;;) {
        struct pollfd p = {fd, events, 0};
        const uint64_t now = clock_ms();
        int r;
        if (now >= deadline) return 0;
        r = poll(&p, 1, (int)(deadline - now));
        if (r > 0) return 1;
        if (r < 0 && errno != EINTR) return 0;
    }
}

static int cluster_connect(cluster *c) {
    int e = 0;
    socklen_t n = sizeof e;
    c->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (c->fd < 0) return 0;
    if (fcntl(c->fd, F_SETFL, O_NONBLOCK) == 0 &&
        (connect(c->fd, (struct sockaddr *)&c->peer, sizeof c->peer) == 0 ||
         (errno == EINPROGRESS && wait_fd(c->fd, POLLOUT, clock_ms() + 2000) &&
          getsockopt(c->fd, SOL_SOCKET, SO_ERROR, &e, &n) == 0 && e == 0))) return 1;
    close(c->fd);
    c->fd = -1;
    return 0;
}

static int read_all(int fd, uint8_t *b, size_t n, uint64_t deadline) {
    while (n) {
        ssize_t r;
        if (!wait_fd(fd, POLLIN, deadline)) return 0;
        r = recv(fd, b, n, 0);
        if (r > 0) { b += r; n -= (size_t)r; }
        else if (r == 0 || (errno != EINTR && errno != EAGAIN)) return 0;
    }
    return 1;
}

static int exchange(void *user, const uint8_t *req, size_t n, uint8_t *resp, size_t cap, size_t *resp_len) {
    static const uint8_t keepalive[] = {0xFF, 0xFF, 0x80, 0, 0, 0, 0, 8, 0xDE, 0xAD, 0xBE, 0xEF, 1, 1};
    cluster *c = user;
    const uint64_t deadline = clock_ms() + REPLY_MS;
    while (n) {
        ssize_t w;
        if (!wait_fd(c->fd, POLLOUT, deadline)) return -1;
        w = send(c->fd, req, n, 0);
        if (w > 0) { req += w; n -= (size_t)w; }
        else if (w == 0 || (errno != EINTR && errno != EAGAIN)) return -1;
    }
    for (;;) {
        size_t len;
        if (!read_all(c->fd, resp, 16, deadline)) return -1;
        if (!memcmp(resp, keepalive, sizeof keepalive)) continue;
        len = (size_t)resp[4] << 24 | (size_t)resp[5] << 16 | (size_t)resp[6] << 8 | resp[7];
        if (len < 8 || len > cap - 8 || !read_all(c->fd, resp + 16, len - 8, deadline)) return -1;
        *resp_len = len + 8;
        return 0;
    }
}

/* ---- drawing ---- */

static int draw(cluster *c, const hs_profile *profile, unsigned seconds, int steady) {
    static hud_strip strip;
    static uint8_t pixels[HT_BGRA_BYTES], image[HT_RLE_MAX];
    inputs v;
    uint64_t end = clock_ms() + seconds * 1000u, uploaded = 0, since = 0;
    unsigned pictures = 0;
    enum ht_band band = HT_BAND_FILL;
    enum hs_rc rc = HS_OK, clean = HS_OK;
    memset(&v, 0, sizeof v);
    hs_init(&strip, exchange, c, profile);
    while (diag_running && clock_ms() < end) {
        ht_state st;
        unsigned key;
        uint64_t now;
        poll_inputs(&v);
        now = clock_ms();
        st = ht_evaluate(&v.in, now, &since, steady);
        key = ht_key(&st);
        if (!key) {
            if (hs_visible(&strip)) {
                printf("hidden\n");
                if ((clean = hs_withdraw(&strip)) != HS_OK) break;
            }
        } else if (hs_has(&strip, key)) {
            if ((rc = hs_show(&strip, key, 0, 0)) != HS_OK) break;
            band = st.band;
        } else if (!hs_visible(&strip) || now - uploaded >= UPLOAD_MIN_MS ||
                   (band == HT_BAND_FILL && st.band != HT_BAND_FILL)) {   /* the shift cue does not wait */
            size_t n;
            ht_render(&st, pixels);
            n = ht_encode(pixels, HT_PIXELS, 1, image, sizeof image);
            if (c->fd < 0 && !cluster_connect(c)) { fprintf(stderr, "Cannot reach the cluster.\n"); return 1; }
            if (!hs_visible(&strip)) printf("showing\n");
            if ((rc = hs_show(&strip, key, image, n)) != HS_OK) break;
            uploaded = now;
            band = st.band;
            ++pictures;
        }
        nap(LOOP_MS);
    }
    if (rc == HS_BUSY) fprintf(stderr, "A HUD picture slot is already in use. Nothing was changed there.\n");
    if (rc == HS_REJECTED) fprintf(stderr, "The cluster refused a step.\n");
    /* One retry: a refused step may pass the second time. A lost link sends nothing. */
    if (clean != HS_OK || (clean = hs_withdraw(&strip)) != HS_OK) clean = hs_withdraw(&strip);
    printf("%u pictures sent\n", pictures);
    if (clean != HS_OK) {
        fprintf(stderr, "REMOVAL NOT CONFIRMED: the tach may still be on the HUD.\n");
        return 3;
    }
    printf("clean: our pictures are gone\n");
    return rc == HS_OK && diag_running ? 0 : 1;
}

static int load_profile(const char *path, hs_profile *out) {
    static char text[8192];
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f) return 0;
    n = fread(text, 1, sizeof text, f);
    fclose(f);
    if (n == sizeof text) return 0;
    text[n] = 0;
    return strlen(text) == n && hs_profile_parse(text, out);
}

static int parse_peer(const char *s, struct sockaddr_in *out) {
    char ip[16];
    const char *colon = strchr(s, ':');
    int port = colon ? atoi(colon + 1) : 0;
    if (!colon || (size_t)(colon - s) >= sizeof ip || port < 1 || port > 65535) return 0;
    memcpy(ip, s, (size_t)(colon - s));
    ip[colon - s] = 0;
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1;
}

int main(int argc, char **argv) {
    static hs_profile profile;
    cluster c;
    const char *path = 0;
    int only_inputs = 0, stopped = 0, steady = 0, seconds = 10, ok = 1, rc;
    c.fd = -1;
    parse_peer("160.48.199.96:30502", &c.peer);
    for (int i = 1; i < argc && ok; ++i) {
        if (!strcmp(argv[i], "--inputs")) only_inputs = 1;
        else if (!strcmp(argv[i], "--guidance-stopped")) stopped = 1;
        else if (!strcmp(argv[i], "--steady")) steady = 1;
        else if (!strcmp(argv[i], "--profile") && i + 1 < argc) path = argv[++i];
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--cluster") && i + 1 < argc) ok = parse_peer(argv[++i], &c.peer);
        else ok = 0;
    }
    if (!ok || seconds < 1 || seconds > 30 || (!only_inputs && (!stopped || !path))) {
        fprintf(stderr, "usage: hud-tach --inputs [--seconds 1-30]\n"
                        "       hud-tach --guidance-stopped --profile FILE [--seconds 1-30] [--steady]\n");
        return 2;
    }
    if (!only_inputs && !load_profile(path, &profile)) {
        fprintf(stderr, "The profile is missing or not valid for this layout.\n");
        return 2;
    }
    setvbuf(stdout, 0, _IOLBF, 0);
    diag_link_signals();
    most_set_running(&diag_running);
    most_set_target(0x05, 0x00);
    if (most_open(4000) == MOST_UP) rc = only_inputs ? show_inputs((unsigned)seconds) : draw(&c, &profile, (unsigned)seconds, steady);
    else { fprintf(stderr, "No car data: MOST Vehicle block not reached.\n"); rc = 1; }
    if (c.fd >= 0) close(c.fd);
    alarm(5);
    most_close();
    alarm(0);
    return rc;
}
