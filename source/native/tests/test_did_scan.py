"""--did-scan: the ECU list, the transport, and the two kinds of answer.

Three of these guard mistakes already made on the car rather than hypotheticals:

  * --did-scan demanded --host and forced HSFZ, which does not work from the head unit.
    An eighteen-ECU sweep therefore printed "needs --host" eighteen times and read as a
    protocol limit. The transport must be auto, and --host must be optional.
  * One process per ECU paid the tunnel bring-up and the oneshot reservation every time.
    One invocation must cover the whole list on one link.
  * A refusal is a module answering. Collapsing "refused" into "silent" is what hid the
    DME from --ecu-scan, which probes F190 -- a DID the DME does not serve.
"""
from pathlib import Path
import os
import re
import subprocess
import unittest

BUILD = Path(__file__).resolve().parents[1] / "build"
WORKER = BUILD / "boost-deck"


def run(args, fake="up", timeout=60):
    env = dict(os.environ)
    env.pop("ID6_FAKE_MOST_DELAY_MS", None)
    if fake:
        env["ID6_FAKE_MOST"] = fake
    else:
        env.pop("ID6_FAKE_MOST", None)
    return subprocess.run([str(WORKER), *args], capture_output=True, text=True,
                          env=env, timeout=timeout)


class DidScanSpec(unittest.TestCase):
    def test_rejects_a_spec_with_no_range(self):
        r = run(["--did-scan", "bogus"])
        self.assertEqual(r.returncode, 2)
        self.assertIn("Usage: --did-scan", r.stderr)

    def test_rejects_an_inverted_range(self):
        r = run(["--did-scan", "12:F19F-F190"])
        self.assertEqual(r.returncode, 2)

    def test_rejects_a_bad_ecu_in_the_list(self):
        r = run(["--did-scan", "12,zz:F190-F191"])
        self.assertEqual(r.returncode, 2)
        self.assertIn("bad ECU address", r.stderr)

    def test_rejects_an_ecu_wider_than_a_byte(self):
        r = run(["--did-scan", "100:F190-F191"])
        self.assertEqual(r.returncode, 2)


class DidScanTransport(unittest.TestCase):
    def test_runs_without_host_over_the_tunnel(self):
        """The bug that read as a protocol limit: HSFZ forced, --host demanded."""
        r = run(["--did-scan", "12:4300-4300"])
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("needs --host", r.stderr)
        self.assertIn("DIDSCAN link=MOST tunnel", r.stderr)

    def test_reports_no_link_rather_than_an_empty_result(self):
        """Without a DSI library there is no transport; that must not read as 'nothing answered'."""
        r = run(["--did-scan", "12:4300-4300"], fake=None)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no diagnostic link", r.stderr)


class DidScanSweep(unittest.TestCase):
    def test_one_process_covers_the_whole_list_on_one_link(self):
        r = run(["--did-scan", "12,01,E0:4300-4300"])
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(r.stderr.count("DIDSCAN link="), 1, "one link, not one per ECU")
        for ecu in ("12", "01", "E0"):
            self.assertIn("DIDECU %s begin" % ecu, r.stderr)
            self.assertIn("DIDECU %s end" % ecu, r.stderr)
        self.assertIn("ecus=3", r.stderr)

    def test_keeps_the_order_the_list_was_given_in(self):
        r = run(["--did-scan", "E0,12,01:4300-4300"])
        order = [l.split()[1] for l in r.stderr.splitlines() if l.startswith("DIDECU ")
                 and l.endswith("begin")]
        self.assertEqual(order, ["E0", "12", "01"])

    def test_a_refusal_counts_as_an_answer_from_the_module(self):
        """F190 is refused by the fake DME, as by the real one. NRC must be printed, not dropped."""
        r = run(["--did-scan", "12:F190-F190"])
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertRegex(r.stderr, r"DIDN\s+t=\d+ ecu=12 did=F190 nrc=[0-9A-F]{2}")
        self.assertIn("refused=1", r.stderr)

    def test_a_payload_comes_back_raw_and_as_text(self):
        """The identification block is text by definition; rendering it is the point of the sweep."""
        r = run(["--did-scan", "12:4300-4300"])
        self.assertRegex(r.stderr, r'DIDR\s+t=\d+ ecu=12 did=4300 raw=[0-9a-f]+ txt="')

    def test_nothing_is_scaled(self):
        """The DME's scaling does not apply to another module, so no decoded= may appear."""
        r = run(["--did-scan", "12:4300-4300"])
        self.assertNotIn("decoded=", r.stderr)


class DidScanLinkDeath(unittest.TestCase):
    """The failure that produced two incompatible bus maps from the same car.

    One unanswered target latches diag_link's `lost` flag, after which every request returns
    -1 without touching the car. The old scan printed `-- silent` for all of them, so a dead
    link was indistinguishable from a bus full of absent modules. These assert that silence is
    only ever claimed when the control read confirmed the link was still alive.
    """

    def test_a_dead_link_is_called_void_not_silent(self):
        r = run(["--did-scan", "12,12,12,12,12,12,12,12:4300-4300"], fake="drop")
        self.assertIn("LINK down", r.stderr)
        self.assertIn("VOID", r.stderr)

    def test_a_dead_link_never_reports_a_silent_module(self):
        r = run(["--did-scan", "12,12,12,12,12,12,12,12:4300-4300"], fake="drop")
        self.assertIn("0 noanswer", r.stderr)

    def test_the_return_code_of_a_non_answer_is_printed(self):
        """-1 (link lost) and -3 (request failed, link kept) are different facts."""
        r = run(["--did-scan", "12,12,12,12,12,12,12,12:4300-4300"], fake="drop")
        self.assertRegex(r.stderr, r"DIDX\s+t=\d+ ecu=12 did=4300 rc=-\d")

    def test_the_sweep_stops_rather_than_measuring_on_a_dead_link(self):
        r = run(["--did-scan", "12,12,12,12,12,12,12,12:4300-4300"], fake="drop")
        answered = r.stderr.count("DIDR ")
        begins = r.stderr.count("begin")
        self.assertLess(begins, 8, "the sweep carried on past a link it could not rebuild")
        self.assertGreater(answered, 0)

    def test_a_healthy_link_still_reports_a_full_sweep(self):
        """The guard must not fire on a good link: every request answered, no reopens."""
        r = run(["--did-scan", "12,12,12:4300-4300"])
        self.assertIn("0 reopens", r.stderr)
        self.assertNotIn("LINK down", r.stderr)
        self.assertNotIn("VOID", r.stderr)
        self.assertEqual(r.stderr.count("DIDR "), 3)


class ProbeMode(unittest.TestCase):
    """--probe exists to watch a sick bus without pushing on it.

    Every other diagnostic answers a failure with 8 control reads and 3 tunnel reopens -- 33
    abandoned requests per attempt. On a unit that is already refusing, that is the instrument
    changing what it measures. These tests pin the two properties that make --probe safe: it
    never reopens, and it reports elapsed time so a wait-floor timeout can be told apart from
    an active refusal.
    """

    def test_it_never_reopens_the_link(self):
        r = run(["--probe", "12:4300:8"], fake="drop")
        self.assertNotIn("LINK down", r.stderr)
        self.assertNotIn("reopening", r.stderr)
        self.assertNotIn("CTRL", r.stderr)

    def test_it_keeps_reading_after_a_failure(self):
        """A lost link must not end the run: the pattern of failures is the measurement."""
        r = run(["--probe", "12:4300:8"], fake="drop")
        self.assertEqual(r.stderr.count("PROBE 8/8"), 1)
        self.assertIn("PROBE done,", r.stderr)

    def test_it_names_the_lost_latch(self):
        r = run(["--probe", "12:4300:8"], fake="drop")
        self.assertIn("link lost", r.stderr)

    def test_a_refusal_is_reported_as_the_module_answering(self):
        r = run(["--probe", "12:F190"])
        self.assertIn("the module answered", r.stderr)
        self.assertIn("1 of 1 answered", r.stderr)

    def test_every_read_carries_an_elapsed_time(self):
        r = run(["--probe", "12:4300:3"])
        self.assertEqual(len(re.findall(r"PROBE \d+/3 \w+ \d+ ms", r.stderr)), 3)

    def test_no_link_is_not_reported_as_a_failed_read(self):
        r = run(["--probe"], fake=None)
        self.assertIn("no link at all", r.stderr)
        self.assertNotIn("PROBE 1/1", r.stderr)

    def test_a_bad_spec_is_rejected(self):
        r = run(["--probe", "zz"])
        self.assertEqual(r.returncode, 2)
        self.assertIn("Usage: --probe", r.stderr)


class NotifyMode(unittest.TestCase):
    """--notify arms a MOST Notification, which is how the car's own TPMS screen is fed.

    HmiMain3D says so directly: CDevCarTpmStatusImpl::setNotifications arms three MOST
    functions. Notification is FktID 0x001, OpType Set, parameters Control, DeviceID,
    FktIDList, Control 0x01 = SetFunction. The DeviceID is our own ring address, which the
    DSI reports at connect and which this code used to discard -- the single reason arming
    looked impossible.
    """

    def test_it_sends_control_then_our_device_then_the_fktids(self):
        r = run(["--notify", "05.00:C80,C85,CF7:1"])
        self.assertRegex(r.stderr, r"NOTIFY own client=\d+ device=[0-9A-F]{4}")
        m = re.search(r"NOTIFY set 05\.00\.001 op=0 p=([0-9a-f]+)", r.stderr)
        self.assertIsNotNone(m, r.stderr)
        p = m.group(1)
        self.assertTrue(p.startswith("01"), "Control must be 0x01 SetFunction, got " + p[:2])
        dev = re.search(r"device=([0-9A-F]{4})", r.stderr).group(1).lower()
        self.assertEqual(p[2:6], dev, "the DeviceID in the payload must be our own ring address")
        self.assertEqual(p[6:], "0c800c850cf7", "FktIDs, two bytes each, in the order given")

    def test_it_listens_after_arming(self):
        r = run(["--notify", "05.00:C80:1"])
        self.assertIn("NOTIFY listening", r.stderr)
        self.assertIn("report(s) while armed", r.stderr)

    def test_an_unanswered_set_does_not_abort_the_listen(self):
        """A Set needs no reply, so no answer is not a reason to stop waiting for pushes."""
        r = run(["--notify", "05.00:C80:1"])
        self.assertIn("no reply to the Set", r.stderr)
        self.assertIn("NOTIFY done,", r.stderr)

    def test_it_refuses_to_guess_a_destination(self):
        """Without our ring address there is no destination to register, so it must not send."""
        r = run(["--notify", "05.00:C80:1"], fake=None)
        self.assertNotIn("NOTIFY set", r.stderr)
        self.assertNotEqual(r.returncode, 0)

    def test_bad_specs_are_rejected(self):
        for spec in ("zz", "05.00:", "05.00:zz:5"):
            r = run(["--notify", spec])
            self.assertEqual(r.returncode, 2, spec)


class BusyBackoffNotCoveredHere(unittest.TestCase):
    """Deliberately empty: the fake cannot model this, and a test that passes for the wrong
    reason is worse than no test.

    What was measured on the car, with the Zestek steering-wheel hub fitted (it polls the DME
    continuously and cannot be unplugged): of 50 reads of one DID, 3 answered. All three fell
    in the first 16, while retries were live -- 19%. Reads 17 to 50 failed flat at about 40 ms
    each -- 0%. Those 34 reads took roughly 1.3 s in total, which fits inside ONE
    MOST_BUSY_QUIET_MS window of 5000 ms, so the data does NOT show the window being re-armed;
    it shows a run that ended before the window could expire. Whether the back-off latches
    under permanent contention is still unmeasured.

    The fake cannot settle it. fake_dme_tunnel_busy_every refuses by request COUNT
    (seq % k != 0), so on the fake a success depends on how many requests have been made and
    not on elapsed time -- a 120-read run answers at reads 5, 22, 39, 56, 73, 90 and 107,
    exactly every 17th, whether or not retries were enabled. The car's contention is
    time-based. Modelling it would need a time-based refusal mode in the fake; until then this
    belongs on the car, via a run long enough to span several windows.
    """


if __name__ == "__main__":
    unittest.main()
