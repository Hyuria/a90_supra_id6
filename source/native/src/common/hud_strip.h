#ifndef HUD_STRIP_H
#define HUD_STRIP_H

/* Shows one 230x36 picture on the factory HUD through the cluster's guidance service (SOME/IP
   0xB006), and takes it away again. Transport is the caller's; no sockets and no clocks here.

   It borrows the factory guidance session: guidance must be stopped, and nothing here detects or
   yields to it. It never creates or disposes the session, touches only picture slots 8 and 9, and
   never overwrites or removes a picture it did not upload. IDs are the 2026 Supra's (receiver 008)
   and are unconfirmed on this car. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    HS_WIDTH = 230, HS_HEIGHT = 36,
    HS_IMAGE_MAX = 48000,
    HS_TX_MAX = HS_IMAGE_MAX + 46,
    HS_RX_MAX = 64
};

/* HS_REJECTED: the cluster answered and said no; the session is still usable.
   HS_BUSY:     one of our two slots already holds someone else's picture.
   HS_LOST:     a reply is missing or wrong. What the cluster holds is unknown, so nothing more is
                ever sent on this strip, not even cleanup. */
enum hs_rc { HS_OK = 0, HS_REJECTED = -1, HS_BUSY = -2, HS_LOST = -3 };

/* Messages whose contents are only known from a factory capture. The file is private: it is
   never committed. Text, one "name hex" per line, '#' comments:
     state        method 10 type 34
     distance     method 10 type 29
     destination  method 9 type 17, positive route length
     clear        method 9 type 17, zero route length
     road         method 14 type 40, one entry */
enum { HS_P_STATE, HS_P_DISTANCE, HS_P_DESTINATION, HS_P_CLEAR, HS_P_ROAD, HS_P_COUNT };
enum { HS_P_MAX = 128 };
typedef struct { uint8_t body[HS_P_COUNT][HS_P_MAX]; size_t len[HS_P_COUNT]; } hs_profile;

/* 1 when all five messages are present and well formed for the expected IDs, else 0. */
int hs_profile_parse(const char *text, hs_profile *out);

/* Sends one request and returns its one reply, keepalives already skipped. 0 on success. */
typedef int (*hs_exchange)(void *user, const uint8_t *req, size_t n, uint8_t *resp, size_t cap, size_t *resp_len);

typedef struct {
    hs_exchange exchange;
    void *user;
    const hs_profile *profile;
    uint16_t sequence;
    int lost, graph, shown;            /* shown: slot index on display, -1 when none */
    struct { int used; unsigned key; } slot[2];
    uint8_t tx[HS_TX_MAX];
} hud_strip;

void hs_init(hud_strip *s, hs_exchange exchange, void *user, const hs_profile *profile);
int hs_visible(const hud_strip *s);
/* Nonzero when the picture with this key is already on the cluster, so hs_show needs no image. */
int hs_has(const hud_strip *s, unsigned key);
/* Shows a picture. key is nonzero and names its contents. The picture goes into the slot that is not
   on display and is then switched to, so the old one stays up until the new one is ready.
   After any failure the caller should call hs_withdraw. */
enum hs_rc hs_show(hud_strip *s, unsigned key, const uint8_t *image, size_t n);
/* Takes the strip down and confirms our pictures are gone. HS_OK only when every step was
   acknowledged. Safe with nothing shown. */
enum hs_rc hs_withdraw(hud_strip *s);

#ifdef __cplusplus
}
#endif
#endif
