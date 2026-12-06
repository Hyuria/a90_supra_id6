#!/usr/bin/env python3
"""Transport failover (DIAG_AUTO): a request the active transport leaves unanswered is retried once on
the other one, and an answer there makes it the active transport. Henry's car, 2026-12-05: the
Ethernet (HSFZ) gateway accepted the connection and answered nothing, so Engine Fault Codes read and
clear failed even though the MOST tunnel was available."""
import os
import socket
import struct
import subprocess
import threading
import time
import unittest

BUILD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build")


def hsfz_frame(body):
    return struct.pack(">IH", len(body), 1) + body


ANSWERS = {  # what an answering gateway's DME says, by request
    "3e00": "7e00", "14ffffff": "54", "1902af": "5902ff1234562f", "1003": "5003003201f4", "1001": "5001003201f4",
}


class SilentGateway:
    """Accepts every HSFZ connection and never answers, like the A90's gateway. With
    silent_connections=N, connections after the first N answer (the gateway coming back).
    answers overrides what an answering connection says; a request missing from it is swallowed."""
    def __init__(self, silent_connections=None, answers=None, close_on=None):
        self.silent_connections = silent_connections
        self.close_on = close_on    # on this request: drop the connection and stop listening
        self.answers = ANSWERS if answers is None else answers
        self.answered = []
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen()
        self.port = self.listener.getsockname()[1]
        self.connections = []
        self.received = 0
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        self.listener.settimeout(0.2)
        while self.listener.fileno() >= 0:
            try:
                conn, _ = self.listener.accept()
            except OSError:
                if self.listener.fileno() < 0:
                    return
                continue
            conn.settimeout(0.1)
            self.connections.append(conn)
            answering = (self.silent_connections is not None and
                         len(self.connections) > self.silent_connections)
            threading.Thread(target=self.answer if answering else self.drain, args=(conn,),
                             daemon=True).start()

    def answer(self, conn):
        buffer = b""
        while True:
            try:
                data = conn.recv(4096)
            except socket.timeout:
                continue
            except OSError:
                return
            if not data:
                return
            buffer += data
            while len(buffer) >= 6:
                size = struct.unpack(">I", buffer[:4])[0]
                if len(buffer) < 6 + size:
                    break
                body, buffer = buffer[6:6 + size], buffer[6 + size:]
                request = body[2:].hex()
                self.answered.append(request)
                if request == self.close_on:
                    try:
                        self.listener.shutdown(socket.SHUT_RDWR)   # refuse at once, even mid-accept
                    except OSError:
                        pass
                    self.listener.close()
                    conn.close()
                    return
                reply = self.answers.get(request)
                if isinstance(reply, list):      # successive replies, then the last one again
                    reply = reply.pop(0) if len(reply) > 1 else reply[0]
                if reply:
                    conn.sendall(hsfz_frame(bytes.fromhex("12f4" + reply)))

    def drain(self, conn):
        while True:
            try:
                data = conn.recv(4096)
            except socket.timeout:
                continue
            except OSError:
                return
            if not data:
                return
            self.received += len(data)

    def close(self):
        self.listener.close()
        for conn in self.connections:
            conn.close()


def run_codes(args, fake="up", gateway=None, timeout=20):
    env = dict(os.environ, ID6_FAKE_MOST=fake)
    command = [os.path.join(BUILD, "engine-codes"), *args]
    if gateway:
        command += ["--host", "127.0.0.1", "--port", str(gateway.port)]
    start = time.monotonic()
    proc = subprocess.run(command, capture_output=True, text=True, timeout=timeout, env=env)
    return proc, time.monotonic() - start


class FailoverTest(unittest.TestCase):
    def setUp(self):
        self.gateway = SilentGateway()

    def tearDown(self):
        self.gateway.close()

    def test_read_fails_over_to_most_when_the_gateway_is_silent(self):
        proc, _ = run_codes(["--codes"], gateway=self.gateway)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("123456", proc.stdout, proc.stdout + proc.stderr)
        self.assertGreater(self.gateway.received, 0, "the read was not tried on HSFZ first")
        self.assertIn("transport: switched to MOST", proc.stderr)

    def test_clear_fails_over_to_most_when_the_gateway_is_silent(self):
        proc, _ = run_codes(["--clear"], gateway=self.gateway)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertTrue(proc.stdout.startswith("Clear accepted"), proc.stdout + proc.stderr)
        self.assertIn("transport: switched to MOST", proc.stderr)

    def test_fixed_hsfz_transport_never_fails_over(self):
        proc, _ = run_codes(["--codes", "--transport", "hsfz"], gateway=self.gateway)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("No valid code response", proc.stdout)
        self.assertNotIn("switched to", proc.stderr)
        self.assertNotIn("FAKE-MOST bind", proc.stderr)

    def test_clear_refused_on_most_is_retried_on_the_gateway(self):
        # The gateway is silent at first (so the clear goes over MOST and draws NRC 22), then
        # answers: the clear is sent once over Ethernet, the path upstream clears on.
        self.gateway.close()
        self.gateway = SilentGateway(silent_connections=1)
        proc, _ = run_codes(["--clear"], fake="clear-refuse", gateway=self.gateway)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertTrue(proc.stdout.startswith("Clear accepted"), proc.stdout + proc.stderr)
        self.assertIn("transport: trying HSFZ for a request MOST refused", proc.stderr)
        self.assertIn("14ffffff", self.gateway.answered)

    def test_clear_refused_on_most_with_a_silent_gateway_still_reports_nrc_22(self):
        proc, elapsed = run_codes(["--clear"], fake="clear-refuse", gateway=self.gateway)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(proc.stdout, "Clear refused (NRC 22)\nEngine off, ignition on, parked\n",
                         proc.stderr)
        self.assertLess(elapsed, 60)

    def test_clear_with_no_reply_is_never_resent_or_claimed(self):
        # Codex reproduction, 2026-12-05: the gateway proves itself, swallows the clear, and the old
        # code resent it over MOST and printed "Clear accepted". The clear may have run; it is sent
        # once, reported unconfirmed, and a fresh read shows what the DME holds now.
        self.gateway.close()
        answers = {k: v for k, v in ANSWERS.items() if k != "14ffffff"}
        self.gateway = SilentGateway(silent_connections=0, answers=answers)
        proc, _ = run_codes(["--clear"], gateway=self.gateway, timeout=40)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(self.gateway.answered.count("14ffffff"), 1, self.gateway.answered)
        self.assertTrue(proc.stdout.startswith("Clear unconfirmed; 1 code now\n"), proc.stdout + proc.stderr)
        self.assertIn("123456", proc.stdout)
        self.assertNotIn("Clear accepted", proc.stdout)
        self.assertNotIn("switched to MOST", proc.stderr)

    def test_clear_with_no_reply_over_most_is_reported_unconfirmed(self):
        # Codex, 2026-12-06: a MOST timeout (-3) was taken for "session refused, already
        # reported" and the worker exited with no output at all.
        proc, _ = run_codes(["--clear"], fake="clear-silent", timeout=40)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertTrue(proc.stdout.startswith("Clear unconfirmed; 2 codes now\n"), proc.stdout + proc.stderr)
        self.assertNotIn("Clear accepted", proc.stdout)

    def test_extended_session_keeps_its_route_through_the_verification_read(self):
        # Codex, 2026-12-06: after an acknowledged clear in the extended session, a swallowed
        # verification read failed over to MOST and the 10 01 restore followed it there.
        self.gateway.close()
        answers = dict(ANSWERS, **{"14ffffff": ["7f1422", "54"]})
        del answers["1902af"]
        self.gateway = SilentGateway(silent_connections=0, answers=answers)
        proc, _ = run_codes(["--clear"], gateway=self.gateway, timeout=40)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(proc.stdout, "Clear acknowledged; recheck unavailable\n", proc.stderr)
        sent = self.gateway.answered
        self.assertEqual(sent[:4], ["3e00", "14ffffff", "1003", "14ffffff"], sent)
        self.assertEqual(sent[-1], "1001", sent)
        self.assertNotIn("switched to MOST", proc.stderr)

    def test_extended_session_never_reconnects_onto_most(self):
        # Codex, 2026-12-06: the gateway takes the session and the clear, then drops the connection
        # and stops listening on the verification read. The pinned link must not reconnect onto
        # MOST (whose fake DME would report 2 codes and get the 10 01 restore).
        self.gateway.close()
        answers = dict(ANSWERS, **{"14ffffff": ["7f1422", "54"]})
        self.gateway = SilentGateway(silent_connections=0, answers=answers, close_on="1902af")
        proc, _ = run_codes(["--clear"], gateway=self.gateway, timeout=40)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(proc.stdout, "Clear acknowledged; recheck unavailable\n", proc.stderr)
        self.assertEqual(self.gateway.answered, ["3e00", "14ffffff", "1003", "14ffffff", "1902af"])
        self.assertNotIn("MOST", proc.stderr)

    def test_clear_session_is_closed_on_most_before_trying_the_gateway(self):
        # MOST refuses with NRC 22 in both sessions. The extended session it opened there is closed
        # there; the gateway sees TesterPresent and the default-session clear, never a session
        # change it did not open.
        self.gateway.close()
        self.gateway = SilentGateway(silent_connections=1)
        proc, _ = run_codes(["--clear"], fake="clear-refuse", gateway=self.gateway)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertTrue(proc.stdout.startswith("Clear accepted"), proc.stdout + proc.stderr)
        first_clear = self.gateway.answered.index("14ffffff")
        self.assertEqual(self.gateway.answered[:first_clear + 1], ["3e00", "14ffffff"],
                         self.gateway.answered)
        self.assertNotIn("1001", self.gateway.answered)

    def test_both_silent_reports_no_response_without_hanging(self):
        proc, elapsed = run_codes(["--codes"], fake="no-server", gateway=self.gateway)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("No valid code response", proc.stdout)
        self.assertNotIn("switched to", proc.stderr)
        self.assertLess(elapsed, 15)


if __name__ == "__main__":
    unittest.main()
