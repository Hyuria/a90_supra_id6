/* The MOST UDS tunnel: one request to an ECU in, its UDS reply out. One DSI client per process; the DSI
 * loop runs on its own thread, the calls below on one caller thread. */
#ifndef MOST_LINK_H
#define MOST_LINK_H

#include <signal.h>
#include <stddef.h>
#include <stdint.h>

/* MOST_REPLY:   *resp holds the ECU's final reply, positive or negative.
   MOST_TIMEOUT: the tunnel is up but the ECU stayed silent (or pending past the 5 s cap).
   MOST_CLOSED:  DSI is down or closed; close and give up on this link.
   MOST_NOROUTE: the tunnel refused this request (outer 7F 31); the next request starts clean.
   MOST_BUSY:    the refusal was busyRepeatRequest or noResponseFromSubnetComponent, so the
                 same request may succeed shortly; the caller decides whether to retry. */
enum most_rc { MOST_REPLY = 0, MOST_TIMEOUT = -1, MOST_CLOSED = -2, MOST_NOROUTE = -3,
               MOST_BUSY = -4 };

/* MOST_UP:         informationConnect seen for key 0x06F0.
   MOST_NO_TARGET:  the wait timed out after a registry without the key.
   MOST_NO_SERVER:  no client, a dropped link, or a timeout with no registry.
   MOST_NO_LIBRARY: the DSI library or one of its functions is missing; nothing was started. */
enum most_open_rc { MOST_UP = 0, MOST_NO_TARGET = -1, MOST_NO_SERVER = -2, MOST_NO_LIBRARY = -3 };

#define MOST_ECU_DME 0x12
#define MOST_INNER_MAX 512   /* longest inner reply taken off the wire */

/* Waits for the MOST client, registers the key, then waits for the target, each phase bounded by
   timeout_ms. timeout_ms is also most_request's wait. A failed open leaves the close to the caller. */
/* Register for a different FBlock before most_open. A reply only reaches us if we hold
   that block's key, so probing anything but the tunnel's 06.F0 needs this first. */
void most_set_target(uint8_t fblock, uint8_t inst);

enum most_open_rc most_open(int timeout_ms);
/* Optional: once *running reads 0, most_open and most_request_wait stop waiting within 100 ms, as a
   timeout. NULL, the default, waits the full time. */
void most_set_running(const volatile sig_atomic_t *running);
/* uds_len is 1..16. An inner reply over min(resp_cap, 512) bytes is dropped as malformed, so that request
   times out. Waits timeout_ms for the first reply; a pending reply extends that up to the 5 s cap. */
enum most_rc most_request_wait(uint8_t ecu, const uint8_t *uds, size_t uds_len,
                               uint8_t *resp, size_t resp_cap, size_t *resp_len, unsigned timeout_ms);
/* The route-level NRC of the last refused request (0x21 busy, 0x25 no response from the target
   module, or another code), 0 if the last request was not refused at the route. MOST_BUSY covers
   both 0x21 and 0x25 for retry purposes; this lets a caller tell them apart. */
unsigned most_last_route_nrc(void);
/* most_request_wait with the open's timeout and a reply cap of 64. */
enum most_rc most_request(uint8_t ecu, const uint8_t *uds, size_t uds_len,
                          uint8_t *resp, size_t resp_cap, size_t *resp_len);
/* Unregisters the target, then the client, stops the DSI loop and joins its thread. The join is bounded
   (3 s); the unregisters are library sends without a timeout, so callers bound this with alarm().
   Safe twice and with nothing open. 0 when no DSI thread is left; -1 when it never stopped, and then
   later opens are refused. */
/* Send one arbitrary MOST function call on the open link and print every report that
   arrives within wait_ms, whatever its FktID. The ring's FBlocks answer here without the
   gateway crossing that the UDS tunnel needs, so this is how we find out what else on the
   ring will talk to us. Returns reports seen, or -1 if the send failed. */
/* Wait on the open link without sending anything, printing every report that arrives.
   Truly passive: no request is made, so nothing can be refused. Returns reports seen. */
int most_listen(unsigned wait_ms);

/* Our own client and device address on the ring, as the DSI reported them at connect.
   The device address is what MOST Notification's Set must be given as the destination for
   pushes. 1 when known, 0 before the client is up. */
int most_own_ids(uint32_t *client, uint16_t *device);

/* The ring's (device, key) enumeration captured at connect; key = fblock<<8 | inst.
   Returns pairs written, which is 0 until the DSI server has sent it. */
int most_registry(uint16_t *dev, uint16_t *key, int max);

/* Re-register the open link against another FBlock instance. 0 when it is up. */
int most_retarget(uint8_t fblock, uint8_t inst, int timeout_ms);

int most_probe_fn(uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op,
                  const uint8_t *payload, size_t n, unsigned wait_ms,
                  uint8_t *first_out, size_t first_cap, size_t *first_len);

/* One Get (op 1, no payload) of fblock.inst.fkt, returning as soon as that function's Status
   report arrives: 1 with its payload in out, 0 if none came within wait_ms, -1 if the send
   failed. Reports of other functions in the window are ignored. Silent on stderr. */
int most_get_fn(uint8_t fblock, uint8_t inst, uint16_t fkt, unsigned wait_ms,
                uint8_t *out, size_t cap, size_t *out_len);

int most_close(void);

#endif
