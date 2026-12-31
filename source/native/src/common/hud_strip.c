#include "hud_strip.h"

#include <string.h>

enum {
    SERVICE = 0xB006, CLIENT = 0x4854, HANDLE = 200, HEADER = 16, MODEL = 17,
    M_CHECK = 2, M_UPLOAD = 3, M_INIT = 4, M_DISPOSE = 8, M_STATE = 9, M_DESCRIPTION = 10,
    M_DETAIL = 11, M_LIST = 12, M_ROAD = 14,
    T_DETAIL = 10, T_DESCRIPTION = 15, T_DESTINATION = 17, T_DISTANCE = 29, T_LIST = 32,
    T_STATE = 33, T_THRESHOLDS = 34, T_ROAD = 40,
    BITMAP_TYPE = 1, ROAD_RESOURCE_AT = 32
};
#define SLOT0 0x01000008u
#define ID_DETAIL 0x0A000004u
#define ID_DESCRIPTION 0x0F000004u
#define ID_DESTINATION 0x11000000u
#define ID_DISTANCE 0x1D00001Du
#define ID_LIST 0x20000000u
#define ID_STATE 0x21000000u
#define ID_THRESHOLDS 0x22000004u
#define ID_ROAD 0x27000004u
#define ABSENT 0xFFFFFFFFu

static const struct { const char *name; uint32_t id; uint8_t type, tag; uint8_t len; } PROFILE[HS_P_COUNT] = {
    {"state", ID_THRESHOLDS, T_THRESHOLDS, 0, 0}, {"distance", ID_DISTANCE, T_DISTANCE, 0, 0},
    {"destination", ID_DESTINATION, T_DESTINATION, 0, 0}, {"clear", ID_DESTINATION, T_DESTINATION, 0, 0},
    {"road", ID_ROAD, T_ROAD, 2, 38}
};

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* ---- private profile ---- */

static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int profile_valid(const hs_profile *p) {
    static const uint8_t zero[8];
    for (int i = 0; i < HS_P_COUNT; ++i) {
        const uint8_t *b = p->body[i];
        const size_t n = p->len[i];
        if (n < MODEL + 5 || get32(b) != HANDLE || get32(b + 4) != PROFILE[i].id || b[8] != PROFILE[i].type ||
            get32(b + 9) != n - MODEL || memcmp(b + 4, b + MODEL, 5)) return 0;
        if (PROFILE[i].tag && get32(b + 13) != PROFILE[i].tag) return 0;
        if (PROFILE[i].len && n != PROFILE[i].len) return 0;
    }
    /* The route length is a binary64 right after the model identity. */
    if (p->len[HS_P_DESTINATION] < 30 || p->len[HS_P_CLEAR] < 30) return 0;
    if ((p->body[HS_P_DESTINATION][22] & 0x80) || !memcmp(p->body[HS_P_DESTINATION] + 22, zero, 8)) return 0;
    if (memcmp(p->body[HS_P_CLEAR] + 22, zero, 8)) return 0;
    /* One four-byte resource entry in a ten-byte list. */
    return get32(p->body[HS_P_ROAD] + 24) == 10 && get32(p->body[HS_P_ROAD] + 28) == 4;
}

int hs_profile_parse(const char *t, hs_profile *out) {
    memset(out, 0, sizeof *out);
    while (*t) {
        size_t name = strcspn(t, " \t\r\n"), n = 0;
        int which = -1;
        if (*t == '#' || name == 0) {
            if (*t == '#') t += strcspn(t, "\n");
            if (*t) ++t;
            continue;
        }
        for (int i = 0; i < HS_P_COUNT; ++i)
            if (strlen(PROFILE[i].name) == name && !memcmp(t, PROFILE[i].name, name)) which = i;
        if (which < 0 || out->len[which]) return 0;
        t += name;
        t += strspn(t, " \t");
        while (hex(t[0]) >= 0) {
            if (hex(t[1]) < 0 || n == HS_P_MAX) return 0;
            out->body[which][n++] = (uint8_t)(hex(t[0]) << 4 | hex(t[1]));
            t += 2;
        }
        t += strspn(t, " \t\r");
        if (*t && *t != '\n') return 0;
        out->len[which] = n;
    }
    return profile_valid(out);
}

/* ---- one request, one correlated reply ---- */

static uint8_t *body(hud_strip *s) { return s->tx + HEADER; }

/* Sends the n body bytes already in tx. The reply must carry exactly `want` bytes, 0 or 1. */
static enum hs_rc call(hud_strip *s, unsigned method, size_t n, size_t want, uint8_t *value) {
    uint8_t rx[HS_RX_MAX];
    size_t got = 0;
    if (s->lost) return HS_LOST;
    if (++s->sequence == 0) s->sequence = 1;
    put16(s->tx, SERVICE);
    put16(s->tx + 2, method);
    put32(s->tx + 4, (uint32_t)n + 8);
    put16(s->tx + 8, CLIENT);
    put16(s->tx + 10, s->sequence);
    s->tx[12] = 1; s->tx[13] = 1; s->tx[14] = 0; s->tx[15] = 0;
    s->lost = 1;   /* until a reply proves otherwise */
    if (s->exchange(s->user, s->tx, HEADER + n, rx, sizeof rx, &got) != 0) return HS_LOST;
    if (got < HEADER || got > sizeof rx || memcmp(rx, s->tx, 4) || get32(rx + 4) != got - 8 ||
        memcmp(rx + 8, s->tx + 8, 6)) return HS_LOST;
    if ((rx[14] == 0x80 || rx[14] == 0x81) && rx[15] != 0) { s->lost = 0; return HS_REJECTED; }
    if (rx[14] != 0x80 || rx[15] != 0 || got != HEADER + want) return HS_LOST;
    if (want) {
        if (rx[HEADER] > 1) return HS_LOST;
        *value = rx[HEADER];
    }
    s->lost = 0;
    return HS_OK;
}

/* Handle, model identity, payload length and tag, then the identity again. Returns the payload. */
static uint8_t *model(hud_strip *s, uint32_t id, unsigned type, unsigned tag, size_t payload) {
    uint8_t *b = body(s);
    put32(b, HANDLE); put32(b + 4, id); b[8] = (uint8_t)type;
    put32(b + 9, (uint32_t)payload); put32(b + 13, tag);
    if (payload) { put32(b + MODEL, id); b[MODEL + 4] = (uint8_t)type; }
    return b + MODEL + 5;
}

static enum hs_rc send_profile(hud_strip *s, unsigned method, int which) {
    memcpy(body(s), s->profile->body[which], s->profile->len[which]);
    return call(s, method, s->profile->len[which], 0, 0);
}

static enum hs_rc send_init(hud_strip *s) {
    put32(body(s), HANDLE);
    return call(s, M_INIT, 4, 0, 0);
}

static enum hs_rc send_state(hud_strip *s, unsigned guidance, uint32_t active) {
    uint8_t *p = model(s, ID_STATE, T_STATE, 2, 42);
    put32(p, active); put32(p + 4, ABSENT);
    p[8] = (uint8_t)guidance;
    put32(p + 9, 0); put32(p + 13, 0x80000000u);     /* arrival */
    memset(p + 17, 0, 8);                            /* delay */
    p[25] = 0xFF; p[26] = 0xEF; memset(p + 27, 0xFF, 6);   /* route length: -DBL_MAX, not known */
    put32(p + 33, ABSENT);
    return call(s, M_STATE, MODEL + 42, 0, 0);
}

static enum hs_rc send_empty_detail(hud_strip *s) {
    model(s, ID_DETAIL, T_DETAIL, 0, 0);
    return call(s, M_DETAIL, MODEL, 0, 0);
}

static enum hs_rc send_description(hud_strip *s) {
    uint8_t *p = model(s, ID_DESCRIPTION, T_DESCRIPTION, 1, 45);
    memset(p, 0, 40);
    put32(p + 2, ABSENT); put32(p + 7, ABSENT);      /* no previous or next maneuver */
    /* p[11], the direction, stays 0: no factory arrow */
    put32(p + 12, ID_ROAD); put32(p + 16, ID_THRESHOLDS); put32(p + 20, ID_DETAIL); put32(p + 24, ID_DISTANCE);
    return call(s, M_DESCRIPTION, MODEL + 45, 0, 0);
}

static enum hs_rc send_list(hud_strip *s, int filled) {
    const size_t n = filled ? 4 : 0;
    uint8_t *p = model(s, ID_LIST, T_LIST, 1, 25 + n);
    memset(p, 0, 20 + n);
    if (filled) { put16(p + 2, 1); put16(p + 4, 1); put32(p + 6, 4); put32(p + 10, ID_DESCRIPTION); }
    return call(s, M_LIST, MODEL + 25 + n, 0, 0);
}

/* slot < 0 sends the list with no entry. */
static enum hs_rc send_road(hud_strip *s, int slot) {
    uint8_t *b = body(s);
    size_t n = s->profile->len[HS_P_ROAD];
    memcpy(b, s->profile->body[HS_P_ROAD], n);
    if (slot >= 0) put32(b + ROAD_RESOURCE_AT, SLOT0 + (uint32_t)slot);
    else { n = 28; put32(b + 9, (uint32_t)n - MODEL); put32(b + 24, 0); }
    return call(s, M_ROAD, n, 0, 0);
}

static enum hs_rc check_slot(hud_strip *s, int slot, uint8_t *present) {
    uint8_t *b = body(s);
    put32(b, HANDLE); put32(b + 4, SLOT0 + (uint32_t)slot); b[8] = BITMAP_TYPE;
    return call(s, M_CHECK, 9, 1, present);
}

/* ---- picture slots ---- */

static enum hs_rc free_slot(hud_strip *s, int slot) {
    uint8_t present;
    enum hs_rc rc = check_slot(s, slot, &present);
    if (rc) return rc;
    if (present) {
        put32(body(s), HANDLE); put32(body(s) + 4, SLOT0 + (uint32_t)slot);
        if ((rc = call(s, M_DISPOSE, 8, 0, 0)) || (rc = check_slot(s, slot, &present))) return rc;
        if (present) return HS_REJECTED;
    }
    s->slot[slot].used = 0;
    return HS_OK;
}

static enum hs_rc upload(hud_strip *s, int slot, unsigned key, const uint8_t *image, size_t n) {
    const uint32_t id = SLOT0 + (uint32_t)slot;
    uint8_t *b = body(s), present;
    enum hs_rc rc;
    if (s->slot[slot].used && (rc = free_slot(s, slot))) return rc;
    if ((rc = check_slot(s, slot, &present))) return rc;
    if (present) return HS_BUSY;
    s->slot[slot].used = 1;      /* ours from here on, even if the reply never comes */
    s->slot[slot].key = 0;
    put32(b, HANDLE); put32(b + 4, id); b[8] = BITMAP_TYPE;
    put32(b + 9, (uint32_t)n + 13); put32(b + 13, 2);
    put32(b + 17, id); b[21] = BITMAP_TYPE;
    put16(b + 22, HS_WIDTH); put16(b + 24, HS_HEIGHT);
    put32(b + 26, (uint32_t)n);
    memcpy(b + 30, image, n);
    if ((rc = call(s, M_UPLOAD, 30 + n, 0, 0)) || (rc = check_slot(s, slot, &present))) return rc;
    if (!present) return HS_REJECTED;
    s->slot[slot].key = key;
    return HS_OK;
}

static enum hs_rc raise_graph(hud_strip *s, int slot) {
    enum hs_rc rc;
    s->graph = 1;
    if ((rc = send_state(s, 1, ABSENT)) || (rc = send_profile(s, M_DESCRIPTION, HS_P_STATE)) ||
        (rc = send_profile(s, M_DESCRIPTION, HS_P_DISTANCE)) || (rc = send_empty_detail(s)) ||
        (rc = send_road(s, slot)) || (rc = send_description(s)) || (rc = send_list(s, 1)) ||
        (rc = send_init(s)) || (rc = send_state(s, 2, ID_DESCRIPTION))) return rc;
    return send_profile(s, M_STATE, HS_P_DESTINATION);
}

void hs_init(hud_strip *s, hs_exchange exchange, void *user, const hs_profile *profile) {
    memset(s, 0, sizeof *s);
    s->exchange = exchange; s->user = user; s->profile = profile;
    s->shown = -1;
}

int hs_visible(const hud_strip *s) { return s->shown >= 0; }

static int find(const hud_strip *s, unsigned key) {
    for (int i = 0; i < 2; ++i) if (key && s->slot[i].used && s->slot[i].key == key) return i;
    return -1;
}

int hs_has(const hud_strip *s, unsigned key) { return find(s, key) >= 0; }

enum hs_rc hs_show(hud_strip *s, unsigned key, const uint8_t *image, size_t n) {
    int slot = find(s, key);
    uint8_t present;
    enum hs_rc rc;
    if (s->lost) return HS_LOST;
    if (!key || (slot < 0 && (!image || !n || n > HS_IMAGE_MAX))) return HS_REJECTED;
    if (slot >= 0 && slot == s->shown) return HS_OK;
    if (slot < 0) {
        slot = s->shown < 0 ? 1 : !s->shown;
        if (!s->graph) {   /* both slots must be free before anything is written */
            for (int i = 0; i < 2; ++i) {
                if (s->slot[i].used) continue;
                if ((rc = check_slot(s, i, &present))) return rc;
                if (present) return HS_BUSY;
            }
        }
        if ((rc = upload(s, slot, key, image, n))) return rc;
    }
    if ((rc = s->graph ? send_road(s, slot) : raise_graph(s, slot))) return rc;
    s->shown = slot;
    return HS_OK;
}

enum hs_rc hs_withdraw(hud_strip *s) {
    enum hs_rc worst = HS_OK, rc;
    /* Every step is tried even if an earlier one was refused; call() stops them all once lost. */
#define STEP(x) do { if ((rc = (x)) && worst != HS_LOST) worst = rc; } while (0)
    if (s->graph) {
        STEP(send_state(s, 5, ABSENT));      /* cancelled, then idle */
        STEP(send_state(s, 0, ABSENT));
        STEP(send_list(s, 0));
        STEP(send_empty_detail(s));
        STEP(send_init(s));
        STEP(send_road(s, -1));
        STEP(send_profile(s, M_STATE, HS_P_CLEAR));
        if (worst == HS_OK) { s->graph = 0; s->shown = -1; }
    }
    /* A picture the cluster may still be drawing stays put. */
    if (!s->graph) for (int i = 0; i < 2; ++i) if (s->slot[i].used) STEP(free_slot(s, i));
#undef STEP
    return s->lost ? HS_LOST : worst;
}
