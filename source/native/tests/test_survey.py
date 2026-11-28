"""--survey: the table's integrity, checked statically.

The survey table carries BMW's own names, units and scalings for 59 reads across 11 ECUs.
A wrong entry there does not fail loudly; it produces a confident number that is wrong,
which is the failure mode this project has been bitten by repeatedly. So the table is
checked as data: structure, ordering, safety, and no decoding that cannot be trusted.
"""
import os
import re
import subprocess
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[1] / "src" / "workers" / "boost_deck_worker.c"
BUILD = Path(__file__).resolve().parents[1] / "build" / "boost-deck"
TEXT = SRC.read_text()
ROW = re.compile(
    r'^\s*\{0x([0-9A-Fa-f]{2}),\s*0x([0-9A-Fa-f]{4}),\s*"([^"]*)",\s*"([^"]*)",\s*'
    r'(U|[-\d.]+\s*,\s*[-\d.]+\s*,\s*[-\d.]+)\s*,\s*(\d+)\s*,',
    re.M)


def rows():
    block = TEXT[TEXT.index("static const struct survey_item g_survey[]"):]
    block = block[:block.index("};")]
    out = []
    for m in ROW.finditer(block):
        ecu, did, name, unit, scale, width = m.groups()
        out.append({"ecu": int(ecu, 16), "did": int(did, 16), "name": name,
                    "unit": unit, "scaled": scale != "U", "width": int(width)})
    return out


class SurveyTable(unittest.TestCase):
    def setUp(self):
        self.rows = rows()

    def test_the_table_parses_and_is_the_expected_size(self):
        self.assertGreaterEqual(len(self.rows), 55, "table did not parse; the regex or the table changed")

    def test_every_ecu_is_asked_for_f150_before_anything_else(self):
        """A diagnostic address does not identify a module. 0x20 is the tyre ECU here and a
        front-right radar on other cars, so reading one as the other yields plausible
        nonsense. F150 first, per ECU, is what prevents that."""
        seen = {}
        for r in self.rows:
            seen.setdefault(r["ecu"], []).append(r["did"])
        for ecu, dids in seen.items():
            self.assertEqual(dids[0], 0xF150,
                             "ecu %02X does not ask F150 first" % ecu)

    def test_no_duplicate_ecu_did_pairs(self):
        pairs = [(r["ecu"], r["did"]) for r in self.rows]
        dupes = {p for p in pairs if pairs.count(p) > 1}
        self.assertEqual(dupes, set(), "duplicate reads waste a 2s timeout each on a sick bus")

    def test_nothing_is_decoded_without_a_width(self):
        """mul >= 0 with width 0 would silently skip decoding and look like missing data."""
        for r in self.rows:
            if r["scaled"]:
                self.assertGreater(r["width"], 0,
                                   "%04X has scaling but no width" % r["did"])

    def test_a_unit_without_a_scaling_is_explained(self):
        """Knowing BMW's unit while BMW left MUL/DIV blank is a real state -- 0x586F is in hPa
        with no scaling written down in the DME8 files. That is allowed, but it must carry a
        note, so nobody reads the unit as implying a conversion we do not have."""
        block = TEXT[TEXT.index("static const struct survey_item g_survey[]"):]
        block = block[:block.index("};")]
        for r in self.rows:
            if not r["scaled"] and r["unit"]:
                line = next(l for l in block.splitlines()
                            if ("0x%04X" % r["did"]).lower() in l.lower())
                self.assertRegex(line, r'"[^"]{10,}"\}',
                                 "%04X has a unit but no scaling and no explaining note" % r["did"])

    def test_widths_are_sane(self):
        for r in self.rows:
            self.assertIn(r["width"], (0, 1, 2, 4), "%04X odd width" % r["did"])

    def test_the_bdc_is_probed_only_at_the_resolved_address(self):
        """0x40 versus 0x41 was resolved offline, so the car should not be asked twice.
        ZUORDNUNGSTABELLEUDS puts all three BDC variants at ADR_INDEX 40; 0x41 holds one row,
        a left headlamp driver module. The disagreement was a systematic off-by-one in one
        source -- eleven unrelated ECUs each reading exactly +1 -- not two readings."""
        ecus = {r["ecu"] for r in self.rows}
        self.assertIn(0x40, ecus)
        self.assertNotIn(0x41, ecus, "0x41 cannot answer about the BDC and each dead read "
                                     "costs a 2s timeout plus a tunnel reopen")

    def test_the_imu_is_in_the_table(self):
        """ACSM 0x4101 is the six-axis IMU, at an address already proven to answer."""
        self.assertTrue(any(r["ecu"] == 0x01 and r["did"] == 0x4101 for r in self.rows))


class SurveySafety(unittest.TestCase):
    def test_the_request_is_built_in_code_not_taken_from_the_table(self):
        """Many identifiers carry both 0x22 and 0x2E in one SGBD cell: the same identifier
        reads or WRITES depending only on the service byte. The write side of these ECUs sets
        odometer offsets, recalibrates steering sensors and fires airbag circuits. So the
        service byte must be a literal in survey_read and never a table field."""
        fn = TEXT[TEXT.index("static int survey_read("):]
        fn = fn[:fn.index("\n}")]
        self.assertIn("request[3] = {0x22", fn.replace(" ", "").replace("unsignedchar", "unsigned char")
                      if False else fn)
        for bad in ("0x2E", "0x2F", "0x31", "it->service", "service"):
            self.assertNotIn(bad, fn, "survey_read must not reference %s" % bad)

    def test_no_write_service_appears_anywhere_in_the_survey_code(self):
        block = TEXT[TEXT.index("static const struct survey_item g_survey[]"):]
        block = block[:block.index("static int run_survey")]
        for bad in ("0x2E", "0x2F", "0x34", "0x36", "0x37"):
            self.assertNotIn(bad, block)


class SurveyRun(unittest.TestCase):
    def run_survey(self, fake="up", timeout=400):
        env = dict(os.environ)
        if fake:
            env["ID6_FAKE_MOST"] = fake
        else:
            env.pop("ID6_FAKE_MOST", None)
        return subprocess.run([str(BUILD), "--survey"], capture_output=True, text=True,
                              env=env, timeout=timeout)

    def test_it_reports_a_length_for_every_answer(self):
        """No RES_ sub-table carries byte offsets, so a multi-field response's boundaries are
        unproven until its length is measured. The length is the measurement."""
        r = self.run_survey()
        self.assertTrue(re.search(r"OK\s+[0-9A-F]{4} len=\d+", r.stderr), r.stderr[-400:])
        self.assertIn("SURVEY done:", r.stderr)

    def test_no_link_is_void_not_an_empty_result(self):
        r = self.run_survey(fake=None)
        self.assertIn("VOID", r.stderr)
        self.assertNotIn("SURVEY done:", r.stderr)


if __name__ == "__main__":
    unittest.main()
