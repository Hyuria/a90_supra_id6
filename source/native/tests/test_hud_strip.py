"""hud-tach against a strict fake cluster: what reaches the HUD, and that it always comes off again."""
from pathlib import Path
import os
import signal
import socket
import struct
import subprocess
import tempfile
import threading
import time
import unittest

BUILD = Path(__file__).resolve().parents[1] / "build"
ABSENT = 0xFFFFFFFF
SPORT, COMFORT = 4, 3
PARK, THIRD, FOURTH = 3, 7, 8
WHITE, AMBER, RED = (0xF0, 0xF4, 0xFF), (0xFF, 0xA8, 0x1E), (0xFF, 0x38, 0x28)


def model(method_type, ident, tag, payload):
    inner = struct.pack(">IB", ident, method_type) + payload
    return struct.pack(">IIBII", 200, ident, method_type, len(inner), tag) + inner


# Made-up values in the documented shapes; nothing here comes from a car.
PROFILE = {
    "state": model(34, 0x22000004, 1, bytes(8)),
    "distance": model(29, 0x1D00001D, 1, bytes(12)),
    "destination": model(17, 0x11000000, 1, struct.pack(">d", 1000.0) + bytes(4)),
    "clear": model(17, 0x11000000, 1, struct.pack(">d", 0.0) + bytes(4)),
    "road": model(40, 0x27000004, 2, struct.pack(">HIIIH", 0, 10, 4, 0x01000009, 0)),
}


def profile_text(**changes):
    return "# test\n" + "".join(f"{k} {v.hex()}\n" for k, v in {**PROFILE, **changes}.items())


def decode_rle(data):
    out, i = [], 0
    while len(out) < 230 * 36:
        tag = data[i]
        n = tag & 127
        assert n
        if tag & 128:
            out += [tuple(data[i + 1:i + 5])] * n
            i += 5
        else:
            out += [tuple(data[i + 1 + 4 * k:i + 5 + 4 * k]) for k in range(n)]
            i += 1 + 4 * n
    assert len(out) == 230 * 36 and not any(data[i:]) and len(data) % 8 == 0
    return out


class Cluster:
    """Keeps the cluster's side of the session and records every rule the sender breaks."""

    def __init__(self, pictures=(), refuse=None, silent_at=None, keepalive=False):
        self.slots = {i: None for i in range(0x01000000, 0x0100000A)}
        self.foreign = set(pictures)
        for i in self.foreign:
            self.slots[i] = "foreign"
        self.refuse, self.silent_at, self.keepalive = refuse, silent_at, keepalive
        self.road = None          # the picture the road list points at
        self.active = False       # guidance state 2 with our description
        self.listed = False
        self.methods, self.bad, self.frames, self.after_silence = [], [], [], 0
        self.connections = 0
        self.server = socket.create_server(("127.0.0.1", 0))
        self.port = self.server.getsockname()[1]
        threading.Thread(target=self.serve, daemon=True).start()

    def close(self):
        self.server.close()

    def visible(self):
        return self.active and self.listed and self.road is not None

    def serve(self):
        while True:
            try:
                sock, _ = self.server.accept()
            except OSError:
                return
            self.connections += 1
            with sock:
                try:
                    self.session(sock)
                except (EOFError, OSError):
                    pass
                except Exception as e:   # a malformed request must fail the test, not vanish
                    self.bad.append(repr(e))

    def session(self, sock):
        def read(n):
            data = b""
            while len(data) < n:
                part = sock.recv(n - len(data))
                if not part:
                    raise EOFError
                data += part
            return data
        last = 0
        while True:
            head = read(16)
            svc, method, n, client, seq, proto, iface, kind, code = struct.unpack(">HHIHHBBBB", head)
            body = read(n - 8)
            if (svc, client, proto, iface, kind, code) != (0xB006, 0x4854, 1, 1, 0, 0) or seq != last + 1:
                self.bad.append("header")
            last = seq
            if self.silent_at is not None and len(self.methods) >= self.silent_at:
                self.after_silence += 1
                continue
            self.methods.append(method)
            if self.keepalive:
                sock.sendall(bytes.fromhex("ffff800000000008deadbeef01010200"))
            if self.refuse and self.refuse(method, body, self):
                sock.sendall(struct.pack(">HHIHHBBBB", svc, method, 8, client, seq, 1, 1, 0x81, 1))
                continue
            reply = self.handle(method, body)
            sock.sendall(struct.pack(">HHIHHBBBB", svc, method, 8 + len(reply), client, seq, 1, 1, 0x80, 0) + reply)

    def handle(self, method, b):
        if struct.unpack_from(">I", b)[0] != 200:
            self.bad.append("handle")
        ident = struct.unpack_from(">I", b, 4)[0] if len(b) > 4 else None
        if method in (2, 3, 8) and ident not in (0x01000008, 0x01000009):
            self.bad.append(f"slot {ident:#x}")
        if method == 2:
            assert len(b) == 9 and b[8] == 1
            return bytes([self.slots[ident] is not None])
        if method == 3:
            size, tag, inner, typ, w, h, count = struct.unpack_from(">IIIBHHI", b, 9)
            assert (b[8], tag, inner, typ, w, h) == (1, 2, ident, 1, 230, 36)
            assert len(b) == 30 + count and size == 13 + count
            if self.slots[ident] is not None:
                self.bad.append("upload over a picture")
            self.slots[ident] = decode_rle(b[30:])
        elif method == 8:
            assert len(b) == 8
            if ident in self.foreign:
                self.bad.append("removed a foreign picture")
            if self.visible() and self.road == ident:
                self.bad.append("removed the picture on display")
            self.slots[ident] = None
        elif method == 4:
            assert len(b) == 4
        else:
            typ, size, tag = b[8], *struct.unpack_from(">II", b, 9)
            assert size == len(b) - 17 and (not size or b[4:9] == b[17:22])
            p = b[22:]
            if (method, typ) == (9, 33):
                assert ident == 0x21000000 and tag == 2 and len(p) == 37
                active, passive, state = struct.unpack_from(">IIB", p)
                assert passive == ABSENT and (active == 0x0F000004) == (state == 2)
                self.active = state == 2
            elif (method, typ) == (12, 32):
                assert ident == 0x20000000 and tag == 1
                count, extent = struct.unpack_from(">2xH2xI", p)
                assert extent == 4 * count and len(p) == 20 + extent
                self.listed = count == 1 and struct.unpack_from(">I", p, 10)[0] == 0x0F000004
            elif (method, typ) == (14, 40):
                assert ident == 0x27000004 and tag == 2
                extent = struct.unpack_from(">I", b, 24)[0]
                assert len(b) == 28 + extent
                self.road = struct.unpack_from(">I", b, 32)[0] if extent else None
                if self.road is not None and self.slots.get(self.road) is None:
                    self.bad.append("pointed at a missing picture")
            elif (method, typ) == (10, 15):
                assert ident == 0x0F000004 and tag == 1 and len(b) == 62 and b[33] == 0
                assert struct.unpack_from(">4I", b, 34) == (0x27000004, 0x22000004, 0x0A000004, 0x1D00001D)
            elif (method, typ) == (11, 10):
                assert ident == 0x0A000004 and len(b) == 17 and tag == 0
            else:
                assert b in PROFILE.values(), f"unexpected method {method} type {typ}"
        if self.visible() and (not self.frames or self.frames[-1][0] != self.road or method == 3):
            self.frames.append((self.road, time.monotonic(), self.slots[self.road]))
        return b""


def px(picture, x, y=10):
    """RGB as the HUD shows it: the road-icon path swaps red and blue."""
    a, r, g, b = picture[y * 230 + x]
    assert a == 255
    return b, g, r


def lit(picture):
    return sum(sum(px(picture, 4 + 8 * i)) > 255 for i in range(24))


class HudTach(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.car_file = Path(self.dir.name) / "car"
        self.profile = Path(self.dir.name) / "profile"
        self.profile.write_text(profile_text())
        self.car(3000, THIRD, SPORT)

    def car(self, rpm, gear, mode):
        tmp = self.car_file.with_suffix(".new")
        tmp.write_text(f"{rpm} {gear} {mode}")
        tmp.replace(self.car_file)

    def start(self, cluster, *extra, seconds=2):
        env = {**os.environ, "ID6_FAKE_MOST": "hud", "ID6_FAKE_HUD": str(self.car_file)}
        proc = subprocess.Popen([BUILD / "hud-tach", "--guidance-stopped", "--profile", self.profile,
                                 "--seconds", str(seconds), "--cluster", f"127.0.0.1:{cluster.port}", *extra],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env)
        self.addCleanup(cluster.close)
        self.addCleanup(lambda: proc.poll() is None and proc.kill())
        return proc

    def finish(self, proc, cluster, code=0, clean=True):
        out, err = proc.communicate(timeout=15)
        self.assertEqual((proc.returncode, cluster.bad), (code, []), out + err)
        if clean:
            self.assertFalse(cluster.visible() or cluster.active or cluster.listed)
            self.assertIsNone(cluster.road)
            ours = {k: v for k, v in cluster.slots.items() if k not in cluster.foreign}
            self.assertFalse(any(ours.values()))
        return out, err

    def wait(self, condition, seconds=3):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if condition():
                return
            time.sleep(0.01)
        self.fail("condition not reached")

    def test_shows_rpm_and_gear_then_cleans_up(self):
        c = Cluster(keepalive=True)
        p = self.start(c)
        self.wait(lambda: c.frames and px(c.frames[-1][2], 206, 5) == WHITE)
        third = c.frames[-1][2]
        self.assertEqual((lit(third), px(third, 4)), (11, WHITE))
        self.car(5600, FOURTH, SPORT)
        self.wait(lambda: lit(c.frames[-1][2]) == 19 and c.frames[-1][2][5 * 230 + 206] != third[5 * 230 + 206])
        self.assertEqual(px(c.frames[-1][2], 4 + 8 * 18), AMBER)
        self.finish(p, c)

    def test_other_modes_never_contact_the_cluster(self):
        for mode in (COMFORT, 5, 15, 63, 0, -1):
            with self.subTest(mode=mode):
                c = Cluster()
                self.car(3000, THIRD, mode)
                self.finish(self.start(c, seconds=1), c)
                self.assertEqual(c.connections, 0)

    def test_leaving_sport_removes_it_and_sport_brings_it_back(self):
        c = Cluster()
        p = self.start(c, seconds=4)
        self.wait(c.visible)
        self.car(3000, THIRD, COMFORT)
        self.wait(lambda: not c.visible() and not any(c.slots.values()))
        self.car(3000, THIRD, SPORT)
        self.wait(c.visible)
        self.finish(p, c)

    def test_losing_rpm_or_mode_removes_it(self):
        for lost in ((-1, THIRD, SPORT), (3000, THIRD, -1), (8192, THIRD, SPORT)):
            with self.subTest(lost=lost):
                self.car(3000, THIRD, SPORT)
                c = Cluster()
                p = self.start(c, seconds=3)
                self.wait(c.visible)
                self.car(*lost)
                self.wait(lambda: not c.visible() and not any(c.slots.values()), 2)
                self.finish(p, c)

    def test_flash_switches_between_two_pictures_without_uploading(self):
        c = Cluster()
        self.car(7000, THIRD, SPORT)
        p = self.start(c, seconds=3)
        self.finish(p, c)
        self.assertLessEqual(c.methods.count(3), 4)     # on and off, perhaps once more before the gear is known
        phases = c.frames[4:]
        self.assertGreater(len(phases), 12)
        self.assertEqual({px(f[2], 4) for f in phases}, {RED, (0x24, 0x06, 0x04)})
        gaps = sorted(b[1] - a[1] for a, b in zip(phases, phases[1:]))
        self.assertAlmostEqual(gaps[len(gaps) // 2], 0.125, delta=0.04)

    def test_steady_shift_does_not_flash(self):
        c = Cluster()
        self.car(7000, THIRD, SPORT)
        self.finish(self.start(c, "--steady"), c)
        self.assertEqual({px(f[2], 4) for f in c.frames}, {RED})

    def test_upload_rate_is_limited(self):
        c = Cluster()
        p = self.start(c, seconds=2)
        for i in range(60):
            self.car(1000 + 300 * (i % 15), THIRD, SPORT)
            time.sleep(0.03)
        self.finish(p, c)
        self.assertGreater(c.methods.count(3), 4)
        self.assertLessEqual(c.methods.count(3), 10)

    def test_occupied_slot_is_left_alone(self):
        for slot in (0x01000008, 0x01000009):
            with self.subTest(slot=hex(slot)):
                c = Cluster(pictures=[slot])
                _, err = self.finish(self.start(c), c, code=1)
                self.assertIn("already in use", err)
                self.assertEqual(set(c.methods), {2})
                self.assertEqual(c.slots[slot], "foreign")

    def test_factory_pictures_in_other_slots_do_not_matter(self):
        c = Cluster(pictures=range(0x01000000, 0x01000008))
        self.finish(self.start(c), c)
        self.assertTrue(c.frames)

    def test_a_refused_step_is_cleaned_up(self):
        # Each distinct step of the first drawing, refused once.
        for step in range(3, 14):
            with self.subTest(step=step):
                c = Cluster(refuse=lambda m, b, me, step=step: len(me.methods) == step)
                self.finish(self.start(c, seconds=1), c, code=1)

    def test_a_refused_removal_is_retried(self):
        seen = []
        def refuse(method, body, _):
            if method == 12 and len(body) == 42 and not seen:   # the empty list
                seen.append(1)
                return True
        c = Cluster(refuse=refuse)
        self.finish(self.start(c, seconds=1), c)
        self.assertTrue(seen)

    def test_a_lost_reply_stops_all_traffic(self):
        for at in (0, 2, 9, 16):
            with self.subTest(at=at):
                c = Cluster(silent_at=at)
                _, err = self.finish(self.start(c, seconds=1), c, code=3, clean=False)
                self.assertIn("REMOVAL NOT CONFIRMED", err)
                self.assertEqual(c.after_silence, 1)

    def test_signal_cleans_up(self):
        c = Cluster()
        p = self.start(c, seconds=20)
        self.wait(c.visible)
        p.send_signal(signal.SIGTERM)
        self.finish(p, c, code=1)

    def test_refuses_to_start_without_a_valid_profile_or_consent(self):
        c = Cluster()
        self.addCleanup(c.close)
        road, clear = PROFILE["road"], PROFILE["clear"]
        bad = ["", profile_text(clear=PROFILE["destination"]), profile_text(destination=clear),
               profile_text(road=road[:-1]), profile_text(state=b"\0\0\0\1" + PROFILE["state"][4:]),
               profile_text(road=road[:4] + b"\x27\0\0\5" + road[8:]), profile_text() + "extra 00\n",
               profile_text() + f"road {road.hex()}\n", profile_text().replace("road ", "road zz")]
        for text in bad:
            with self.subTest(text=text[:60]):
                self.profile.write_text(text)
                p = self.start(c)
                self.assertEqual((p.wait(5), c.connections), (2, 0))
                p.communicate()
        self.profile.write_text(profile_text())
        for args in (["--profile", self.profile], ["--guidance-stopped"],
                     ["--guidance-stopped", "--profile", self.profile, "--seconds", "31"]):
            self.assertEqual(subprocess.run([BUILD / "hud-tach", *args], capture_output=True).returncode, 2)

    def test_inputs_only_prints(self):
        self.car(812, PARK, SPORT)
        c = Cluster()
        self.addCleanup(c.close)
        env = {**os.environ, "ID6_FAKE_MOST": "hud", "ID6_FAKE_HUD": str(self.car_file)}
        r = subprocess.run([BUILD / "hud-tach", "--inputs", "--seconds", "1", "--cluster", f"127.0.0.1:{c.port}"],
                           capture_output=True, text=True, env=env, timeout=10)
        self.assertEqual((r.returncode, c.connections), (0, 0))
        self.assertIn("rpm 812  gear raw 3 (P)  mode raw 4 (Sport)", r.stdout)


if __name__ == "__main__":
    unittest.main()
