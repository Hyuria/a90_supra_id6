"""Exercise the real C collector against a loopback HSFZ gateway; no car needed."""
import os
import re
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

BIN = str(Path(__file__).resolve().parents[1] / "build/boost-deck")
# 0x4402 oil temp is DME-side, 0.75 C/bit with a -48 C offset, two bytes.
# Intake air is read from 0x581E (primary) with 0x580F as the alternate on the same ECU;
# both are one byte on the same 0.75/-48 scale, so the fixture gives them the same raw.
# Transmission moved to the gearbox's own 0x6000 on ECU 0x18, one byte, raw - 40.
VALUES = {0x4201: bytes.fromhex("63ca"), 0x4205: bytes.fromhex("31e5"),
          0x5889: bytes.fromhex("104e"), 0x4402: bytes.fromhex("00c8"),
          0x580F: bytes.fromhex("82"), 0x581E: bytes.fromhex("82"),
          0x6000: bytes.fromhex("6d")}
VALUES.update({0x56D7: bytes.fromhex("1169"), 0x586F: bytes.fromhex("09c1"), 0x4300: bytes.fromhex("0bf8")})
# What the car actually answered: oil temp 111.0 C, transmission 75.0 C.
CAR_VALUES = {0x4201: bytes.fromhex("6589"), 0x4205: bytes.fromhex("32dd"),
              0x5889: bytes.fromhex("1015"), 0x4402: bytes.fromhex("00d4"),
              0x580F: bytes.fromhex("8c"), 0x581E: bytes.fromhex("8c"),
              0x6000: bytes.fromhex("73")}
CAR_VALUES.update({did: VALUES[did] for did in (0x56D7, 0x586F, 0x4300)})


def frame(ctrl, body):
    return struct.pack(">IH", len(body), ctrl) + body


def exact(conn, n):
    out = b""
    while len(out) < n:
        data = conn.recv(n - len(out))
        if not data:
            raise EOFError
        out += data
    return out


# Keep real-time latency tests on the real clock. Long scheduler scenarios use an
# accelerated monotonic clock in the Linux host worker only, including its waits.
# The fake gateway still performs real I/O and all production deadlines are unchanged.
SCHEDULER_CLOCK = r"""
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>

/* Scale the fake DME's mailbox delay less aggressively. Scaling both waits
 * equally changed the request pattern in the contention fixture. */
enum { rate = 24, fixture_sleep_rate = 4 };
static const int64_t billion = 1000000000;
static int64_t origin;
static int (*real_clock_gettime)(clockid_t, struct timespec *);
static int (*real_poll)(struct pollfd *, nfds_t, int);
static int (*real_nanosleep)(const struct timespec *, struct timespec *);
static int (*real_cond_init)(pthread_cond_t *, const pthread_condattr_t *);
static int (*real_cond_wait)(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
static pthread_cond_t *monotonic_condition;

static int64_t ns(const struct timespec *t) {
    return (int64_t)t->tv_sec * billion + t->tv_nsec;
}

static struct timespec timespec_from_ns(int64_t t) {
    return (struct timespec){t / billion, t % billion};
}

__attribute__((constructor)) static void setup_clock(void) {
    struct timespec now;
    real_clock_gettime = dlsym(RTLD_NEXT, "clock_gettime");
    real_poll = dlsym(RTLD_NEXT, "poll");
    real_nanosleep = dlsym(RTLD_NEXT, "nanosleep");
    real_cond_init = dlsym(RTLD_NEXT, "pthread_cond_init");
    real_cond_wait = dlsym(RTLD_NEXT, "pthread_cond_timedwait");
    real_clock_gettime(CLOCK_MONOTONIC, &now);
    origin = ns(&now);
}

int clock_gettime(clockid_t id, struct timespec *t) {
    int rc = real_clock_gettime(id, t);
    if (rc == 0 && id == CLOCK_MONOTONIC)
        *t = timespec_from_ns(origin + (ns(t) - origin) * rate);
    return rc;
}

int poll(struct pollfd *fds, nfds_t count, int timeout) {
    return real_poll(fds, count, timeout > 0 ? 1 + (timeout - 1) / rate : timeout);
}

int nanosleep(const struct timespec *delay, struct timespec *remaining) {
    struct timespec scaled = timespec_from_ns((ns(delay) + fixture_sleep_rate - 1) / fixture_sleep_rate);
    int rc = real_nanosleep(&scaled, remaining);
    if (rc && errno == EINTR && remaining) *remaining = timespec_from_ns(ns(remaining) * fixture_sleep_rate);
    return rc;
}

int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr) {
    clockid_t id;
    int rc = real_cond_init(cond, attr);
    if (!rc && attr && !pthread_condattr_getclock(attr, &id) && id == CLOCK_MONOTONIC)
        monotonic_condition = cond;  /* the single MOST condition; fake DME uses realtime */
    return rc;
}

int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           const struct timespec *deadline) {
    if (cond != monotonic_condition) return real_cond_wait(cond, mutex, deadline);
    struct timespec real_deadline = timespec_from_ns(origin + (ns(deadline) - origin) / rate);
    return real_cond_wait(cond, mutex, &real_deadline);
}
"""


class TransportTest(unittest.TestCase):
    def scheduler_env(self):
        if not sys.platform.startswith("linux") or os.getenv("A90_TEST_REAL_TIME") == "1":
            return os.environ.copy()
        cls = type(self)
        if not hasattr(cls, "scheduler_clock"):
            temp = tempfile.TemporaryDirectory(prefix="boostdeck-test-clock-")
            cls.addClassCleanup(temp.cleanup)
            library = str(Path(temp.name) / "clock.so")
            subprocess.run(["cc", "-x", "c", "-fPIC", "-shared", "-o", library,
                            "-", "-ldl", "-pthread"], input=SCHEDULER_CLOCK, text=True, check=True)
            cls.scheduler_clock = library
            cls.addClassCleanup(delattr, cls, "scheduler_clock")
        env = os.environ.copy()
        env["LD_PRELOAD"] = " ".join(filter(None, (cls.scheduler_clock, env.get("LD_PRELOAD"))))
        return env

    def run_collector(self, mode="normal", extra=(), cycles=1, env=None):
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        # Every cycle's frame is read back after the run, so the default ~200 KB receive buffer
        # silently dropped frames once a test needed more than about 150 cycles.
        udp.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
        udp.bind(("127.0.0.1", 0))
        udp.settimeout(4)
        server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        server.bind(("127.0.0.1", 0))
        server.listen(1)
        server.settimeout(4)
        requests, errors = [], []
        paced_delays = []

        def gateway_connection():
            seen = {}          # per-DID request count, for the busy_trans mode below
            try:
                conn, _ = server.accept()
                with conn:
                    conn.settimeout(3)
                    # The fixture fragments frames in every mode. Disable Nagle so
                    # delayed ACKs cannot consume the accelerated worker's deadline.
                    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                    while True:
                        first = conn.recv(1)
                        if not first:
                            break
                        length, ctrl = struct.unpack(">IH", first + exact(conn, 5))
                        self.assertEqual(ctrl, 1)
                        req = exact(conn, length)
                        requests.append(req)
                        self.assertEqual(req[0], 0xF4)
                        if mode == "dead_dme" and req[1:3] == b"\x12\x01":
                            conn.sendall(frame(1, bytes.fromhex("12f47f0125")))
                            continue
                        if req == bytes.fromhex("f4120105"):
                            self.assertEqual(mode, "s55_coolant")
                            conn.sendall(frame(1, bytes.fromhex("12f441057a")))
                            continue
                        if req == bytes.fromhex("f4120140"):
                            self.assertIn(mode, ("fuel_supported","fuel_unsupported"))
                            mask = "00000004" if mode == "fuel_supported" else "00000000"
                            conn.sendall(frame(1, bytes.fromhex("12f44140"+mask)))
                            continue
                        if req == bytes.fromhex("f412015e"):
                            self.assertEqual(mode,"fuel_supported")
                            conn.sendall(frame(1, bytes.fromhex("12f4415e0064")))
                            continue
                        if req == bytes.fromhex("f4120123"):
                            self.assertEqual(mode, "rail_fallback")
                            conn.sendall(frame(1, bytes.fromhex("12f4412303e8")))
                            continue
                        self.assertEqual(length, 5)
                        self.assertEqual(req[2], 0x22)  # read only
                        ecu, did = req[1], int.from_bytes(req[3:], "big")
                        # Exact, both directions: 0x6000 must go to the gearbox and every
                        # other DID must go to the DME. An assertIn(ecu, (0x12, 0x18)) here
                        # would let a DME DID be misrouted to 0x18 pass silently, which is
                        # the half this used to miss. The alternate read inherits the
                        # primary's ECU, so this covers 0x580F too.
                        self.assertEqual(ecu, 0x18 if did == 0x6000 else 0x12)
                        if mode == "silent_dme" and ecu == 0x12:
                            conn.sendall(frame(2, req))
                            continue  # Keep TCP open through the response deadline.
                        if mode == "timeout":
                            time.sleep(.8)
                            return
                        if mode == "oversized":
                            conn.sendall(struct.pack(">IH", 500000, 1))
                            return
                        if mode == "heartbeat":
                            conn.sendall(frame(0x12, bytes([0, 0xF4])))
                            # Read the full reply, including its declared body.
                            alive_header = exact(conn, 6)
                            alive_length, alive_ctrl = struct.unpack(">IH", alive_header)
                            self.assertEqual(alive_ctrl, 0x13)
                            self.assertEqual(alive_length, 2)
                            self.assertEqual(exact(conn, alive_length), bytes([0, 0xF4]))
                        conn.sendall(frame(2, req))  # ack
                        # Wrong source with a valid-looking payload must be ignored.
                        conn.sendall(frame(1, bytes([0x99, 0xF4, 0x62]) + req[3:] + b"\0\0"))
                        conn.sendall(frame(1, bytes([ecu, 0xF4, 0x7F, 0x22, 0x78])))
                        seen[did] = seen.get(did, 0) + 1
                        if mode == "busy_trans" and did == 0x6000 and seen[did] > 1:
                            # Answers once, then busyRepeatRequest forever. 0x21 means "ask
                            # again", not "I do not have this": read_did used to return 0 for
                            # it, and rc==0 is the one path that never restores the tile's
                            # valid bit, so a single transient busy blanked the tile. With an
                            # OBD dongle keeping the gateway busy that was most reads, which
                            # is why every DID tile went blank on the car while the two
                            # CDS-fed ones survived.
                            result = bytes([ecu, 0xF4, 0x7F, 0x22, 0x21])
                        elif mode == "dead_dme" and ecu == 0x12:
                            # The A90 on 2026-11-29: the DME stops answering while the gearbox
                            # answers normally. 0x25 noResponseFromSubnetComponent is the gateway
                            # saying the target did not answer -- what parking counts. (0x21 busy
                            # deliberately does not count; see the busy-gearbox test.)
                            result = bytes([ecu, 0xF4, 0x7F, req[2], 0x25])
                        elif ((mode == "rail_fallback" and did == 0x56D7) or
                                (mode == "no_trans" and did == 0x6000) or
                                (mode == "no_afr" and did == 0x5889)):
                            result = bytes([ecu, 0xF4, 0x7F, 0x22, 0x31])
                        else:
                            values = CAR_VALUES if mode == "car_snapshot" else VALUES
                            payload = values[did]
                            if mode == "extra_pressure" and did == 0x4205:
                                payload += b"\xaa"
                            # Both intake DIDs must be malformed: corrupting only the
                            # primary would let the 0x580F alternate supply a good reading.
                            if mode == "extra_iat" and did in (0x581E, 0x580F):
                                payload += b"\xaa"
                            if mode == "s55_coolant" and did == 0x4300:
                                payload = b"\xae"
                            result = bytes([ecu, 0xF4, 0x62]) + req[3:] + payload
                        if mode == "paced":
                            started = time.monotonic()
                            time.sleep(.030)
                            paced_delays.append((time.monotonic() - started) * 1000.0)
                        raw = frame(1, result)
                        # Fragment both header and body to catch partial-read bugs.
                        for part in (raw[:2], raw[2:7], raw[7:]):
                            conn.sendall(part)
            except socket.timeout as exc:
                if mode != "silent_dme":
                    errors.append(exc)
            except Exception as exc:
                errors.append(exc)

        stop = threading.Event()

        def gateway():
            if mode != "silent_dme":
                gateway_connection()
                return
            server.settimeout(.1)
            while not stop.is_set() and not errors:
                gateway_connection()

        t = threading.Thread(target=gateway, daemon=True)
        t.start()
        try:
            result = subprocess.run([BIN, "--host", "127.0.0.1", "--port", str(server.getsockname()[1]),
                                     "--udp-port", str(udp.getsockname()[1]), "--cycles", str(cycles), *extra],
                                    capture_output=True, text=True, timeout=10, env=env)
            self.assertEqual(result.returncode, 0, result.stderr)
            packets = [udp.recv(512).decode().split() for _ in range(cycles)]
            packet = packets[-1]
            self.assertEqual(packet[0], "NBG7")
            self.assertGreater(int(packet[4]), 0)
            stop.set()
            t.join(2)
            self.assertFalse(t.is_alive())
            if errors:
                raise errors[0]
            self.paced_delays = paced_delays
            return packet, requests, result.stderr
        finally:
            stop.set()
            udp.close()
            server.close()

    def test_recorded_values_and_fragmented_transport(self):
        p, requests, _ = self.run_collector()
        self.assertEqual(len(requests), 9)
        self.assertEqual(int(p[2]), 0)  # not demo
        self.assertEqual(int(p[3]), 255)
        values = [float(p[i]) for i in (5, 7, 9, 11, 13)]
        self.assertAlmostEqual(values[0], 0)
        self.assertAlmostEqual(values[1], 4174*16/65535*14.7, places=5)
        self.assertAlmostEqual(values[2], 102.0)   # oil temp, 0x4402 = 00C8
        self.assertAlmostEqual(values[3], 49.5)
        self.assertAlmostEqual(values[4], 69.0)    # transmission, 0x18/0x6000 = 6D
        self.assertAlmostEqual(float(p[15]), 89.14)
        self.assertAlmostEqual(float(p[17]), 2.497)
        self.assertAlmostEqual(float(p[19]), 33.25)

    def test_hsfz_silent_dme_aborts_initial_scan_before_gearbox(self):
        # Keep TCP alive and ACK the DME request without sending a UDS reply.
        # The same fixture will immediately answer the gearbox if reached.
        args = ("--transport", "hsfz", "--signals", "28", "--trace")
        control, control_requests, control_trace = self.run_collector(extra=args)
        silent, silent_requests, silent_trace = self.run_collector("silent_dme", args)
        gearbox = bytes.fromhex("f418226000")
        self.assertEqual(control_requests.count(gearbox), 1)
        self.assertRegex(control_trace, r"ecu=18 did=6000 .*decoded=69\.0+")
        self.assertTrue(int(control[3]) & 16)
        self.assertEqual(silent_requests, [bytes.fromhex("f412224402")])
        self.assertNotIn(gearbox, silent_requests)
        self.assertNotIn("ecu=18 did=6000", silent_trace)
        self.assertFalse(int(silent[3]) & 16)

    def test_fast_channels_and_staggered_slow_updates(self):
        packet, requests, trace = self.run_collector("paced", ("--trace",), cycles=32)
        self.assertEqual(int(packet[3]), 255)
        self.assertEqual(len(packet), 67)  # one value and age per signal
        self.assertNotIn(bytes.fromhex("f4120152"), requests)
        # Correct for host timer coalescing in the mock gateway. Keep the same
        # collector budget at the intended delay, including the slow DID reads.
        mean_delay = sum(self.paced_delays) / len(self.paced_delays)
        scheduling_budget = 215 + 6 * max(0, mean_delay - 30)
        for did in ("4205", "5889", "56D7", "586F"):
            samples = re.findall(rf"RAW mono_ms=(\d+) ecu=12 did={did}", trace)
            self.assertEqual(len(samples), 32)
            self.assertLess((int(samples[-1])-int(samples[1]))/30, scheduling_budget)
        for did in ("4402", "581E", "6000", "4300"):
            samples = re.findall(rf"RAW mono_ms=(\d+) ecu=\w+ did={did}", trace)
            gaps = [int(b)-int(a) for a,b in zip(samples[1:], samples[2:])]
            self.assertTrue(gaps)
            self.assertTrue(all(1700 < gap < 2300 for gap in gaps), (did,gaps))

    def test_busy_repeat_request_keeps_the_last_value(self):
        """NRC 0x21 is "ask again", not "I do not have this".

        read_did used to return 0 for a negative response whatever the code, and rc==0 is the
        one path in the gauge loop that never restores a tile's valid bit -- f.valid &= ~kept
        runs before the read and is only put back on rc==-3. So a single transient busy blanked
        the tile until the next successful read, and with an OBD dongle keeping the gateway busy
        that was most reads. Measured on the car on 2026-11-28: adding one DME DID to a scan
        turned a gearbox read that answered 3 of 3 alone into "ECU 18 DID 6000 NRC 21", and
        every DID-backed tile went blank while the two CDS-fed ones kept working.

        0x6000 here answers once and is busy from then on, so the transmission bit must stay set
        on the strength of that first value rather than being cleared by the refusals after it.
        """
        trans = 1 << 4
        # Enough cycles for the transmission slot's 2 s period to come round again: the first
        # read answers, every later one is busy. One cycle would never reach the busy branch.
        packet, requests, err = self.run_collector("busy_trans", cycles=90,
                                                   extra=("--signals", "16"), env=self.scheduler_env())
        reads = [r for r in requests if len(r) == 5 and r[1] == 0x18 and r[3:5] == b"\x60\x00"]
        self.assertGreater(len(reads), 1,
                           "need a second 0x6000 read to exercise the busy path: %s" % (requests,))
        self.assertIn("NRC 21", err)
        # The last frame, published after many busy refusals, must still carry the value the
        # first read produced. Before the fix the tile was cleared on the first NRC 21 and the
        # valid bit never came back, which is what the car showed as a blank tile.
        self.assertTrue(int(packet[3]) & trans,
                        "a busy module must not blank the tile; mask=%s" % packet[3])
        self.assertAlmostEqual(float(packet[13]), 69.0)   # 0x6d -> 109 - 40

    def test_dead_dme_does_not_starve_the_gearbox(self):
        """An ECU that stops answering is parked so it cannot monopolise the gateway.

        On the car the DME answered 0 of 5 isolated reads while the gearbox answered 5 of 5; in a
        full scan the gearbox then decoded nothing, because the dead DME was re-asked almost
        continuously and the gateway refused whatever came next as busy. Before parking, every
        DME DID came round again after its own 2 s back-off, so the DME request count grew with
        the run length. After it, the DME gets ECU_FAIL_LIMIT requests, then one probe per
        ECU_PARK_MS, and the gearbox keeps decoding.
        """
        trans = 1 << 4
        packet, requests, err = self.run_collector("dead_dme", cycles=120, env=self.scheduler_env())
        dme = [r for r in requests if len(r) >= 3 and r[1] == 0x12]
        gearbox = [r for r in requests if len(r) == 5 and r[1] == 0x18 and r[3:5] == b"\x60\x00"]
        self.assertIn("ECU 12 parked", err)
        self.assertLessEqual(len(dme), 6, "a dead DME must be left alone: %d requests" % len(dme))
        self.assertGreaterEqual(len(gearbox), 2, "the gearbox must keep being read")
        self.assertTrue(int(packet[3]) & trans, "mask=%s" % packet[3])

    def test_busy_gearbox_is_never_parked(self):
        """Busy is not unanswered: a module that keeps saying "busy" must not be parked.

        On the car on 2026-11-29, with the Zestek keeping the gateway saturated, 4a2e7c9 parked
        the gearbox after three NRC 21 refusals. Every 10 s probe then hit another busy window,
        the log showed "ECU 18 parked" and never "answering again", and the Trans temp tile
        expired for good. Busy says the gateway or module is occupied, which is no evidence that
        the module is unreachable. 0x6000 here answers once and is busy from then on: it must
        keep being asked, and must never be parked.
        """
        trans = 1 << 4
        packet, requests, err = self.run_collector("busy_trans", cycles=200,
                                                   extra=("--signals", "16"), env=self.scheduler_env())
        reads = [r for r in requests if len(r) == 5 and r[1] == 0x18 and r[3:5] == b"\x60\x00"]
        self.assertNotIn("ECU 18 parked", err)
        self.assertGreaterEqual(len(reads), 4,
                                "needs 1 answer + 3 busy to have reached the old park point: %d" % len(reads))
        self.assertTrue(int(packet[3]) & trans, "mask=%s" % packet[3])

    def test_rejected_transmission_is_missing(self):
        p, _, _ = self.run_collector("no_trans")
        self.assertEqual(int(p[3]), 239)

    def test_refused_fast_read_backs_off_without_holding_up_other_gauges(self):
        packet, requests, _ = self.run_collector("no_afr", cycles=4)
        self.assertEqual(int(packet[3]), 253)
        self.assertEqual(requests.count(bytes.fromhex("f412225889")), 1)
        self.assertEqual(requests.count(bytes.fromhex("f412224205")), 4)

    def test_one_byte_s55_coolant_reply_uses_standard_obd_coolant(self):
        packet, requests, _ = self.run_collector("s55_coolant", cycles=3)
        self.assertIn(bytes.fromhex("f412224300"), requests)
        self.assertEqual(requests.count(bytes.fromhex("f4120105")), 1)
        self.assertTrue(int(packet[3]) & (1 << 7))
        self.assertEqual(float(packet[19]), 82)

    def test_gasoline_rail_pressure_falls_back_to_obd_after_did_refusal(self):
        packet, requests, _ = self.run_collector("rail_fallback", cycles=4)
        self.assertEqual(requests.count(bytes.fromhex("f4120123")), 1)
        self.assertEqual(float(packet[15]), 100)
        self.assertEqual(int(packet[3]), 255)

    def test_fuel_rate_respects_advertised_support_and_keeps_boost_live(self):
        fuel_bit=1 << 19
        for mode, expected in (("fuel_supported", True), ("fuel_unsupported", False)):
            with self.subTest(mode=mode):
                packet, requests, _ = self.run_collector(mode, ("--signals",str(1|fuel_bit)),cycles=32)
                self.assertEqual(requests.count(bytes.fromhex("f4120140")),1)
                self.assertEqual(bytes.fromhex("f412015e") in requests,expected)
                self.assertTrue(int(packet[3]) & 1)
                self.assertEqual(bool(int(packet[3]) & fuel_bit),expected)

    def test_heartbeat_reply_uses_full_ediabaslib_shape(self):
        p, requests, _ = self.run_collector("heartbeat")
        self.assertEqual(len(requests), 9)
        self.assertEqual(int(p[3]), 255)

    def test_extra_did_bytes_do_not_become_valid_readings(self):
        # extra_iat corrupts both intake DIDs, so the scan spends one extra request on the
        # 0x580F alternate after the 0x581E primary decodes to nothing.
        for mode, expected_mask, reads in [("extra_pressure", 254, 9), ("extra_iat", 247, 10)]:
            with self.subTest(mode=mode):
                p, requests, _ = self.run_collector(mode)
                self.assertEqual(len(requests), reads)
                self.assertEqual(int(p[3]), expected_mask)

    def test_boostdeck_collects_when_hud_sharing_port_is_occupied(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as holder:
            holder.bind(("127.0.0.1", 42871))
            packet, _, trace = self.run_collector()
            self.assertEqual(int(packet[3]), 255)
            self.assertIn("without HUD sharing", trace)

    def test_timeout_is_bounded(self):
        start = time.monotonic()
        p, _, _ = self.run_collector("timeout")
        self.assertEqual(int(p[3]), 0)
        self.assertLess(time.monotonic()-start, 2)

    def test_oversized_frame_is_rejected(self):
        p, _, _ = self.run_collector("oversized")
        self.assertEqual(int(p[3]), 0)

    def test_this_cars_snapshot(self):
        """What the A90 answered, dongle out. Every base signal decodes: the slot that held
        the ambiguous timing DID now carries the DME oil temp."""
        p, requests, trace = self.run_collector("car_snapshot", ("--trace",))
        self.assertEqual(len(requests), 9)
        self.assertEqual(int(p[3]), 255)
        self.assertAlmostEqual(float(p[5]), .027761, places=5)
        self.assertAlmostEqual(float(p[7]), 14.775593, places=5)
        self.assertEqual(float(p[9]), 111)   # oil temp, 0x4402 = 00D4
        self.assertEqual(float(p[11]), 57)
        self.assertEqual(float(p[13]), 75)   # transmission, 0x18/0x6000 = 73
        self.assertNotIn("4A49", trace)
        self.assertEqual(trace.count("RAW mono_ms="), 9)

    def test_no_trans_flag_skips_the_transmission(self):
        p, requests, _ = self.run_collector(extra=("--no-trans",))
        self.assertEqual(int(p[3]), 239)
        self.assertEqual(len(requests), 8)
        self.assertTrue(all(r[1] == 0x12 for r in requests))

    def run_most(self, args, fake="up", cycles=12, timeout=20, *, accelerated=False):
        """Run with the in-process fake DSI; return every packet, the exit status and stderr."""
        env = self.scheduler_env() if accelerated else os.environ.copy()
        env.pop("ID6_FAKE_MOST", None)
        if fake:
            env["ID6_FAKE_MOST"] = fake
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.bind(("127.0.0.1", 0))
            r = subprocess.run([BIN, *args, "--udp-port", str(udp.getsockname()[1]), "--cycles", str(cycles)],
                               capture_output=True, text=True, timeout=timeout, env=env)
            udp.setblocking(False)  # The producer has exited, so every packet is already queued.
            packets = []
            try:
                while True:
                    packets.append(udp.recv(512).decode().split())
            except BlockingIOError:
                pass
        return packets, r.returncode, r.stderr

    @staticmethod
    def closed_port():
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
            s.bind(("127.0.0.1", 0))
            return s.getsockname()[1]

    def assert_most_values(self, p):
        self.assertEqual(int(p[3]), 255)
        self.assertAlmostEqual(float(p[7]), 4174*16/65535*14.7, places=5)
        self.assertAlmostEqual(float(p[9]), 102.0)   # oil temp, 0x4402
        self.assertAlmostEqual(float(p[11]), 49.5)
        self.assertAlmostEqual(float(p[13]), 69.0)   # transmission, 0x18/0x6000
        self.assertAlmostEqual(float(p[15]), 89.14)
        self.assertAlmostEqual(float(p[19]), 33.25)

    def test_unreachable_gateway_switches_to_most(self):
        packets, rc, err = self.run_most(["--host", "127.0.0.1", "--port", str(self.closed_port())])
        self.assertEqual(rc, 0, err)
        self.assertEqual([int(p[3]) for p in packets[:4]], [0]*4)  # the fifth failed connect opens MOST
        self.assertIn("transport: MOST", err)
        self.assert_most_values(packets[-1])
        self.assertIn("FAKE-MOST exit unregister_target=1 unregister_client=1 free=1", err)

    def test_failed_most_open_is_closed_and_hsfz_retried(self):
        start = time.monotonic()
        packets, rc, err = self.run_most(["--host", "127.0.0.1", "--port", str(self.closed_port())],
                                         fake="no-server", cycles=12)
        self.assertEqual(rc, 0, err)
        self.assertLess(time.monotonic()-start, 8)
        self.assertIn("MOST open failed: no server", err)
        self.assertEqual(err.count("MOST open failed"), 1)  # backed off, not retried every tick
        self.assertIn("free=1", err)  # the failed open's DSI client was freed
        self.assertTrue(all(int(p[3]) == 0 for p in packets))

    def test_missing_gateway_file_uses_most(self):
        packets, rc, err = self.run_most(["--trace"], cycles=3)
        self.assertEqual(rc, 0, err)
        self.assert_most_values(packets[-1])
        self.assertNotIn("did=DA12", err)
        self.assertIn("ecu=12 did=4205 payload=31E5", err)

    def test_boostdeck_keeps_transmission_on_most(self):
        """Transmission temperature comes from the gearbox's own 0x6000 on ECU 0x18, which
        this car answers through the MOST tunnel. The earlier version of this test asserted
        the opposite -- that no read needs ECU 0x18 and the DME's 0x4650 carries it -- which
        the car refuted on 2026-11-27: 0x18 returned the VIN for 0xF190 on 9 of 10 reads and
        the oil temperature for 0x6000, while 0x4650's 0.75/-48 scale was never confirmed
        against a known gearbox temperature. 0xDA12, the F/G-series EGS DID, is still unused."""
        packets, rc, err = self.run_most(["--transport", "most", "--trace"], cycles=4)
        self.assertEqual(rc, 0, err)
        self.assertNotIn("did=DA12", err)
        # A whitelist, not just an existence check: 0x18 is reachable, but 0x6000 must be the
        # only thing we ask it for. The assertNotIn("ecu=18") this replaces was necessarily
        # false once TRANS moved, but dropping it left nothing saying ONLY 0x6000 uses 0x18.
        self.assertEqual(set(re.findall(r"ecu=18 did=(\w+)", err)), {"6000"}, err[-2000:])
        self.assertTrue(any(int(p[3]) & (1 << 4) for p in packets))
        self.assertEqual(int(packets[-1][3]), 255)

    def test_unmatched_most_read_does_not_end_the_gauge_scan(self):
        packets, rc, err = self.run_most(["--transport", "most", "--trace"],
                                         fake="gauge-mismatch", cycles=1)
        self.assertEqual(rc, 0, err)
        self.assertTrue(int(packets[-1][3]) & (1 << 7))
        self.assertFalse(int(packets[-1][3]) & (1 << 1))
        self.assertIn("ecu=12 did=4300 payload=0BF8", err)

    @unittest.skipUnless(sys.platform.startswith("linux"), "needs ELF section garbage collection")
    def test_most_prefix_guard_does_not_count_as_an_unanswered_ecu(self):
        # h_report already filters a wrong DID. Inject at the defensive layer
        # so this checks the last_busy value that controls the parking counter.
        native = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as scratch:
            source = Path(scratch) / "prefix.c"
            binary = Path(scratch) / "prefix"
            source.write_text(r"""
#include <stdio.h>
#include <string.h>
#include "diag_link.h"
#include "most/most_link.h"

enum most_rc most_request_wait(uint8_t ecu, const uint8_t *uds, size_t uds_len,
                               uint8_t *resp, size_t cap, size_t *len, unsigned timeout)
{
    const unsigned char stale[] = {0x62,0x58,0x89,0x10,0x4e};
    (void)ecu; (void)uds; (void)uds_len; (void)timeout;
    if (cap < sizeof stale) return MOST_TIMEOUT;
    memcpy(resp,stale,sizeof stale);
    *len=sizeof stale;
    return MOST_REPLY;
}
unsigned most_last_route_nrc(void) { return 0; }  /* linked since 9563148; unused on this path */
int main(void)
{
    struct diag_link link = {0};
    const unsigned char uds[] = {0x22,0x60,0};
    const unsigned char expected[] = {0x62,0x60,0};
    unsigned char reply[64];
    unsigned negative;
    int rc;
    link.on_most=1;
    link.cfg.kind=DIAG_ONESHOT;
    rc=diag_link_request(&link,0x18,uds,3,expected,3,reply,sizeof reply,500,&negative);
    printf("rc=%d busy=%d nrc=%u\n",rc,link.last_busy,negative);
    return !(rc == -3 && link.last_busy && negative == 0);
}
""")
            subprocess.run(["cc", "-O2", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-Isrc/common", "-ffunction-sections", "-fdata-sections",
                            "-Wl,--gc-sections", str(source), "src/common/diag_link.c",
                            "src/common/gauge_core.c", "-lm", "-o", str(binary)],
                           check=True, cwd=native)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=2)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_working_gateway_never_touches_most(self):
        env = dict(os.environ, ID6_FAKE_MOST="up")
        p, requests, err = self.run_collector(cycles=3, env=env)
        self.assertEqual(int(p[3]), 255)
        self.assertNotIn("FAKE-MOST", err)
        _, rc, err = self.run_most(["--transport", "hsfz", "--host", "127.0.0.1",
                                    "--port", str(self.closed_port())], cycles=10)
        self.assertEqual(rc, 0, err)
        self.assertNotIn("FAKE-MOST", err)

    def test_missing_dsi_library_keeps_emitting_no_data(self):
        packets, rc, err = self.run_most(["--transport", "most"], fake=None, cycles=4)
        self.assertEqual(rc, 0, err)
        self.assertEqual(len(packets), 4)
        self.assertTrue(all(int(p[3]) == 0 for p in packets))
        self.assertIn("MOST open failed: no library", err)
        self.assertEqual(err.count("FAKE-MOST bind"), 1)  # not retried every tick

    def test_lost_most_link_exits_for_a_fresh_worker(self):
        packets, rc, err = self.run_most(["--transport", "most"], fake="drop", cycles=50)
        self.assertEqual(rc, 1, err)
        self.assertLess(len(packets), 50)

    def test_busy_tunnel_keeps_fresh_values(self):
        """A read skipped for a busy lease leaves a still-fresh gauge shown."""
        env = dict(os.environ, ID6_FAKE_MOST="up")
        env.pop("ID6_FAKE_MOST_DELAY_MS", None)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.bind(("127.0.0.1", 0))
            udp.settimeout(1)
            proc = subprocess.Popen([BIN, "--transport", "most", "--udp-port", str(udp.getsockname()[1]),
                                     "--cycles", "30"], stderr=subprocess.DEVNULL, env=env)
            masks, held = [], False
            try:
                while proc.poll() is None or len(masks) < 30:
                    try:
                        mask = int(udp.recv(512).decode().split()[3])
                    except socket.timeout:
                        break
                    masks.append(mask)
                    if mask == 255 and not held:
                        held = True
                        lock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                        lock.bind(("127.0.0.1", 42861))
                        threading.Timer(1.0, lock.close).start()
            finally:
                if proc.poll() is None:
                    proc.kill()
                proc.wait()
        self.assertTrue(held, masks)
        shown = masks[masks.index(255):]
        # Boost needs a fresh ambient read too, so only the other MOST gauges are checked.
        self.assertTrue(all(m & 254 == 254 for m in shown), shown)

    def test_iat_stays_fresh_when_other_dme_reads_go_unanswered(self):
        """T-012 baseline (Claude, fixture-first). On MOST at full mask, IAT must keep being
        sampled while the other DME DIDs never reply and the gearbox always answers 7F 22 21.
        Measured on the car 2026-11-30: a 56.7 s IAT sample gap at full mask (tile blanked by the
        45 s display rule) versus <= 22.5 s at mask 24. This pins the scheduler outcome, not a
        mechanism. Times come from the worker's own RAW trace (mono_ms, the shimmed clock),
        because on MOST a frame is sent only when a value decodes."""
        packets, rc, err = self.run_most(["--transport", "most", "--trace", "--session",
                                          "--signals", str((1 << 10) - 1)],
                                         fake="dme-selective", cycles=2500, timeout=300,
                                         accelerated=True)
        self.assertEqual(rc, 0, err[-3000:])
        raw = [(int(m.group(1)), m.group(2), m.group(3)) for m in
               re.finditer(r"RAW mono_ms=(\d+) ecu=([0-9A-F]{2}) did=([0-9A-F]{4})", err)]
        self.assertTrue(raw, err[-3000:])
        start, end = raw[0][0], raw[-1][0]
        iat = [t for t, ecu, did in raw if ecu == "12" and did in ("581E", "580F")]
        gaps = [b - a for a, b in zip(iat, iat[1:])]
        tail = end - iat[-1] if iat else end - start
        requests = int(re.search(r"FAKE-MOST requests=(\d+)", err).group(1))
        report = ("span=%d ms raw=%d iat_samples=%d first=%s max_gap=%s tail=%d requests=%d "
                  "(%.1f/min) egs_nrc21=%d dme_parks=%d" %
                  (end - start, len(raw), len(iat), iat[0] - start if iat else None,
                   max(gaps) if gaps else None, tail, requests,
                   requests * 60000.0 / max(end - start, 1),
                   err.count("ECU 18 DID 6000 NRC 21"), err.count("ECU 12 parked")))
        print("\nT-012 " + report, file=sys.stderr)
        self.assertGreater(end - start, 90000, report)              # long enough to see the tail
        self.assertGreaterEqual(len(iat), 3, report)                # repeated IAT samples
        self.assertLessEqual(max(gaps), 30000, report)              # no refresh gap near 45 s
        self.assertLessEqual(tail, 30000, report)                   # nor after the last sample
        masks = [int(p[3]) for p in packets if p and p[0] == "NBG7"]
        self.assertFalse(any(m & (1 << 4) for m in masks), report)  # EGS never shown as valid
        self.assertGreater(err.count("ECU 18 DID 6000 NRC 21"), 0, report)  # EGS still attempted

    def test_temperatures_survive_sustained_contention(self):
        """Each temperature must get through and share valid frames under sustained MOST busy."""
        # Real-clock runs still need a budget in minutes for refusals and their backoff.
        #
        # This was annotated KNOWN FAILING on 2026-11-27 with the diag_link_reopen path named
        # as the prime suspect. That was wrong, and wrong in a way that was checkable without
        # running anything: this test drives the GAUGE loop, and the gauge loop never calls
        # diag_link_reopen -- its only caller is scan_recover, reached solely from --survey,
        # --ecu-scan and --did-scan. The suspect was unreachable from the failing path.
        #
        # The actual cause was in the fake, not the transport: DSIClientSendRequest returned
        # -1 once fake_nreq hit FAKE_MAX_REQS (1024), the DSI client reported that as
        # MOST_CLOSED, diag_link latched `lost`, and the worker exited 1. fake_nreq is
        # monotonic and only fake_dsi_reset clears it, which runs once per process, so any
        # test busy enough to log 1024 requests failed for a reason unrelated to the code
        # under test. At ~90% refusal each read costs up to 1 + MOST_BUSY_RETRIES sends, so
        # this scenario needs several thousand. The fake now keeps sending past the cap and
        # only stops recording; see the comment in tests/fake_dsi.c.
        packets, rc, err = self.run_most(["--transport", "most", "--trace"],
                                         fake="contended", cycles=40, timeout=300,
                                         accelerated=True)
        self.assertEqual(rc, 0, err)
        reads = {did: err.count("did=%s payload" % did) for did in
                 ("4402", "581E", "6000", "4300", "4201", "4205")}
        for did in ("4402", "581E", "6000", "4300"):
            self.assertGreater(reads[did], 0, reads)       # every temperature gets through
        self.assertGreater(sum(reads[d] for d in ("4402", "581E", "6000", "4300")), 12, reads)
        temps = (1 << 2) | (1 << 3) | (1 << 4) | (1 << 7)  # oil, intake, trans, coolant
        # This used to require the LAST packet to carry all four temperatures, which asked for
        # luck in the final cycle rather than for correct behaviour. BD_TEMP_STALE_MS is 45 s,
        # so a tile whose last good read is older than that blanks -- and blanking is right:
        # a minute-old coolant number on a track display is worse than no number. Over a
        # ~140 s run at ~90% refusal the tail routinely has no successful temperature read, so
        # the old form could only ever have passed by chance. (It never got the chance: the
        # fake's request cap aborted the run long before this line.) Require repeated frames
        # where all four values are simultaneously valid.
        masks = [int(p[3]) for p in packets]
        together = sum(1 for m in masks if m & temps == temps)
        self.assertGreater(together, 5, masks)

    def test_hsfz_needs_host(self):
        r = subprocess.run([BIN, "--transport", "hsfz"], capture_output=True)
        self.assertEqual(r.returncode, 2)

    def test_sigterm_closes_most_session(self):
        env = dict(os.environ, ID6_FAKE_MOST="up")
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.bind(("127.0.0.1", 0))
            udp.settimeout(3)
            proc = subprocess.Popen([BIN, "--session", "--udp-port", str(udp.getsockname()[1])],
                                    stderr=subprocess.PIPE, text=True, env=env)
            try:
                deadline = time.monotonic() + 3
                while time.monotonic() < deadline:
                    if int(udp.recv(512).decode().split()[3]) == 255:
                        break
                else:
                    self.fail("no MOST values")
                start = time.monotonic()
                proc.send_signal(signal.SIGTERM)
                self.assertEqual(proc.wait(5), 0)
                self.assertLess(time.monotonic()-start, 3)
            finally:
                if proc.poll() is None:
                    proc.kill()
                _, err = proc.communicate()
        self.assertIn("FAKE-MOST exit unregister_target=1 unregister_client=1 free=1", err)

    def test_demo_never_uses_vehicle(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.bind(("127.0.0.1", 0))
            udp.settimeout(2)
            r = subprocess.run([BIN, "--demo", "--cycles", "1", "--udp-port", str(udp.getsockname()[1])],
                               capture_output=True, timeout=2)
            self.assertEqual(r.returncode, 0)
            self.assertEqual(udp.recv(512).decode().split()[2:4], ["1", str((1 << 31) - 1)])  # demo marks all 31 signals valid
        r = subprocess.run([BIN, "--demo", "--host", "127.0.0.1"], capture_output=True)
        self.assertEqual(r.returncode, 2)


if __name__ == "__main__":
    unittest.main()
