"""The --tyres worker: tyre pressures and temperatures from the MOST ring's Vehicle block
(05.00, C02 and C09) for BoostDeck's tyre tiles, sent on their own port.

Run from source/native after `make build/boost-deck`. Uses the fake DSI selected by
ID6_FAKE_MOST, so no car and no DSI library are involved."""
import os
import socket
import subprocess
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
BIN = os.path.join(HERE, "..", "build", "boost-deck")

# The values the fake ring returns, which are the ones measured on the car: C02
# 0154 0168 0168 0154, C09 0063 005e 005c 0058.
PSI = [34.0, 36.0, 36.0, 34.0]
# C09 is degrees F + 40 (59/54/52/48 F), so these are C to the one decimal NBT1 carries.
CELSIUS = [15.0, 12.2, 11.1, 8.9]


def run_tyres(mode, cycles=3, period_ms=300, extra=()):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    env = dict(os.environ)
    env.pop("ID6_FAKE_MOST", None)
    if mode:
        env["ID6_FAKE_MOST"] = mode
    try:
        proc = subprocess.run([BIN, "--tyres", str(period_ms), "--udp-port", str(port),
                               "--cycles", str(cycles), *extra],
                              capture_output=True, text=True, env=env, timeout=60)
        sock.settimeout(0.3)
        messages = []
        try:
            while True:
                messages.append(sock.recv(512).decode().split())
        except socket.timeout:
            pass
    finally:
        sock.close()
    return proc, messages


def fields(msg):
    """NBT1 seq valid sent_ms p0..p3 c0..c3 age_p age_c"""
    return {
        "seq": int(msg[1]), "valid": int(msg[2]), "sent": int(msg[3]),
        "psi": [float(x) for x in msg[4:8]], "celsius": [float(x) for x in msg[8:12]],
        "age": [int(msg[12]), int(msg[13])],
    }


class TyreWorker(unittest.TestCase):
    def test_reads_both_sets_every_round_in_corner_order(self):
        proc, messages = run_tyres("tyres", cycles=3)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(len(messages), 3, proc.stderr)
        for i, msg in enumerate(messages):
            self.assertEqual(msg[0], "NBT1")
            f = fields(msg)
            self.assertEqual(f["seq"], i + 1)
            self.assertEqual(f["valid"], 3)
            self.assertEqual(f["psi"], PSI)          # FL FR RL RR, as bd_decode_ring returns them
            self.assertEqual(f["celsius"], CELSIUS)
            self.assertLess(max(f["age"]), 1000)
        self.assertIn("FAKE-MOST tyre gets c02=3 c09=3", proc.stderr)
        # One registration of 05.00, released at exit; the tunnel is never used.
        self.assertIn("unregister_target=1 unregister_client=1", proc.stderr)
        self.assertNotIn("06F0", proc.stderr.upper().replace(".", ""))

    def test_a_temperature_reply_in_the_pressure_window_is_not_read_as_pressure(self):
        # Every C02 Get is answered by C09 first (same 8-byte length), then C02. Taking the
        # first report would show 9.9/9.4/9.2/8.8 psi.
        proc, messages = run_tyres("tyres-crossed", cycles=2)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(len(messages), 2, proc.stderr)
        for msg in messages:
            f = fields(msg)
            self.assertEqual(f["psi"], PSI)
            self.assertEqual(f["celsius"], CELSIUS)

    def test_without_a_ring_it_reports_nothing_valid_and_exits(self):
        proc, messages = run_tyres(None, cycles=1)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("open failed", proc.stderr)
        self.assertEqual(len(messages), 1)
        f = fields(messages[0])
        self.assertEqual(f["valid"], 0)
        self.assertEqual(f["age"], [999999, 999999])

    def test_c02_order_remaps_pressures_only(self):
        # FL=word 0, FR=word 2, RL=word 3, RR=word 1. Temperatures (C09) keep their order.
        proc, messages = run_tyres("tyres", cycles=1, extra=("--c02-order", "0231"))
        self.assertEqual(proc.returncode, 0, proc.stderr)
        f = fields(messages[0])
        self.assertEqual(f["psi"], [PSI[0], PSI[2], PSI[3], PSI[1]])
        self.assertEqual(f["celsius"], CELSIUS)

    def test_c02_order_must_be_a_permutation(self):
        for bad in ("0012", "012", "01234", "0124", "abcd"):
            proc = subprocess.run([BIN, "--tyres", "--c02-order", bad], capture_output=True,
                                  text=True, timeout=10)
            self.assertEqual(proc.returncode, 2, bad)

    def test_period_is_bounded(self):
        proc = subprocess.run([BIN, "--tyres", "50"], capture_output=True, text=True, timeout=10)
        self.assertEqual(proc.returncode, 2)   # below the 200 ms floor: usage


if __name__ == "__main__":
    unittest.main()
