#!/usr/bin/env python3
"""Offline correlation for a --dump-ring capture.

The dump holds, on one clock: the ring's FBlock registry, every function each block
advertises with whatever it answered, and repeated passes over the DIDs the gauges already
decode. This reads the two against each other, so an unknown payload is matched to a known
value by arithmetic rather than by eye.

  python3 decode_ring_dump.py dump.txt [--expect tyre_temp_f=66,66,64,64] [--tol 1.5]

Every match it prints is a candidate, not a finding: a byte that happens to equal a
temperature is common. Two captures taken at different temperatures are what settle it,
so pass both files and only the matches that hold in each are worth chasing.
"""
import argparse
import re
import sys
from collections import OrderedDict

RE_REG = re.compile(r"^REG dev=([0-9A-Fa-f]{4}) blk=([0-9A-Fa-f]{2})\.([0-9A-Fa-f]{2})")
RE_BLK = re.compile(r"^BLK t=(\d+) dev=([0-9A-Fa-f]{4}) blk=([0-9A-Fa-f]{2})\.([0-9A-Fa-f]{2})")
RE_FAIL = re.compile(r"^BLKFAIL blk=([0-9A-Fa-f]{2})\.([0-9A-Fa-f]{2}) reason=(\S+)")
RE_LIST = re.compile(r"^FNLIST blk=([0-9A-Fa-f]{2})\.([0-9A-Fa-f]{2}) count=(\d+)")
RE_FN = re.compile(r"^FN t=(\d+) blk=([0-9A-Fa-f]{2})\.([0-9A-Fa-f]{2}) fkt=([0-9A-Fa-f]{3})")
RE_PROBE = re.compile(r"^\[probe\] fkt=([0-9A-Fa-f]{3}) op=([0-9A-Fa-f]) len=(\d+) p=([0-9a-fA-F]*)")
RE_DID = re.compile(r"^DID t=(\d+) tag=(\w+) did=([0-9A-Fa-f]{4}) (.*)$")
RE_RUN = re.compile(r"^RUN t=(\d+) budget_s=(\d+) pairs=(-?\d+)")
RE_END = re.compile(r"^END t=(\d+) truncated=(\d)")

# What each DID in the dump means, for the report.
DID_NAME = {
    0x4201: "ambient/baro reference", 0x4205: "manifold pressure (abs)",
    0x5889: "lambda", 0x4402: "oil temp (DME)", 0x580f: "intake air temp",
    0x4650: "transmission temp", 0x56d7: "fuel rail pressure",
    0x586f: "oil temp", 0x4300: "coolant temp",
}


# Pressure, in the units a car actually stores it in. Every transform in this file used to be
# temperature-shaped -- no pressure unit appeared anywhere -- so a kPa or bar field could not be
# converted to psi and a pressure search could not have succeeded whatever the data held. The
# same blind spot, in the other table, once hid C09 from the tool written to find C09.
PSI_PER_KPA = 0.14503773773


def pressure_transforms(v):
    yield "kPa->psi", v * PSI_PER_KPA
    yield "kPa/2->psi", v * PSI_PER_KPA * 2.0
    yield "2.5kPa->psi", v * PSI_PER_KPA * 2.5
    yield "0.1bar->psi", v * PSI_PER_KPA * 10.0
    yield "0.01bar->psi", v * PSI_PER_KPA
    yield "mbar->psi", v * PSI_PER_KPA / 10.0
    yield "raw/4", v / 4.0
    yield "raw/8", v / 8.0
    yield "raw/20", v / 20.0


def transforms_u8(v):
    yield "raw", float(v)
    yield "raw-40", v - 40.0
    yield "(raw-40)F->C", ((v - 40.0) - 32.0) * 5.0 / 9.0
    yield "raw/2", v / 2.0
    yield "raw*0.75-48", v * 0.75 - 48.0
    yield "raw-50", v - 50.0
    for t in pressure_transforms(v):
        yield t


def transforms_u16(v):
    yield "raw", float(v)
    yield "raw/10", v / 10.0
    yield "raw/100", v / 100.0
    yield "raw/16-50", v / 16.0 - 50.0
    yield "raw*0.1-40", v * 0.1 - 40.0
    yield "(raw-2731)/10 K->C", (v - 2731) / 10.0
    yield "raw/32", v / 32.0
    # The offsets below were only in the u8 table at first, and their absence here meant the
    # one channel already confirmed on the car -- 05.00 fkt C09, four u16 holding degF+40 --
    # could not be found by the tool that was built to find it. Any width a value can be stored
    # in needs the same candidate offsets, or a miss says nothing.
    yield "raw-40", v - 40.0
    yield "raw-50", v - 50.0
    yield "raw/2", v / 2.0
    yield "(raw-40)F->C", ((v - 40.0) - 32.0) * 5.0 / 9.0
    yield "raw/10-40", v / 10.0 - 40.0
    for t in pressure_transforms(v):
        yield t


def fields(payload):
    """Every single- and two-byte field in a payload, with where it sits."""
    out = []
    for i, b in enumerate(payload):
        out.append(("u8", i, b, transforms_u8(b)))
    for i in range(len(payload) - 1):
        be = (payload[i] << 8) | payload[i + 1]
        le = (payload[i + 1] << 8) | payload[i]
        out.append(("u16be", i, be, transforms_u16(be)))
        if le != be:
            out.append(("u16le", i, le, transforms_u16(le)))
    return out


def quadruplets(payload):
    """Runs of four equal-width fields whose values sit close together: the shape a
    per-wheel channel has, which is what makes C09 recognisable at a glance."""
    hits = []
    for width in (1, 2):
        step = width
        for start in range(0, max(0, len(payload) - 4 * step + 1)):
            vals = []
            for k in range(4):
                off = start + k * step
                vals.append(payload[off] if width == 1 else (payload[off] << 8) | payload[off + 1])
            lo, hi = min(vals), max(vals)
            if hi == 0 or hi == lo and lo in (0, 0xFF, 0xFFFF):
                continue
            spread = hi - lo
            if spread <= max(8, hi * 0.15):
                hits.append((width, start, vals, spread))
    return hits



RECORD_STARTS = ("RUN t=", "REG dev=", "BLK t=", "BLKFAIL ", "FNLIST ", "FN t=",
                 "DID t=", "END t=", "[probe] ")


def unsplice(lines):
    """The dump is written by two threads to one unbuffered stream, and the probe print emits
    its payload a byte at a time, so a line can be cut in half by another thread's line landing
    inside it. Split any line that has a second record starting inside it, then give a bare-hex
    orphan back to the probe line above it when that line's declared len says bytes are missing.
    Repairs are counted and reported: a silently patched capture is worse than a short one."""
    out, repairs = [], 0
    for line in lines:
        rest = line
        while True:
            cut = min((rest.find(tok, 1) for tok in RECORD_STARTS
                       if rest.find(tok, 1) > 0), default=-1)
            if cut < 0:
                break
            out.append(rest[:cut])
            repairs += 1
            rest = rest[cut:]
        out.append(rest)
    merged, i = [], 0
    while i < len(out):
        line = out[i]
        m = RE_PROBE.match(line)
        if m and i + 1 < len(out):
            want, have = int(m.group(3)), len(m.group(4)) // 2
            nxt = out[i + 1].strip()
            if have < want and nxt and len(nxt) % 2 == 0 \
                    and all(c in "0123456789abcdefABCDEF" for c in nxt) \
                    and have + len(nxt) // 2 == want:
                line = line + nxt
                i += 1
                repairs += 1
        merged.append(line)
        i += 1
    return merged, repairs


def parse(path):
    run = {"path": path, "truncated": None}
    registry = []
    blocks = OrderedDict()          # "FB.INST" -> {"dev","fns":[],"fail":None,"count":None}
    did_passes = []                 # [{"tag","t","values":{did:(t,value,raw)}}]
    cur_pass = None
    cur_fn = None

    raw = open(path, "rb").read()
    text = raw.decode("utf-16" if raw[:2] in (b"\xff\xfe", b"\xfe\xff") else "utf-8",
                      errors="replace").replace("\r\n", "\n").lstrip("\ufeff")
    body, repairs = unsplice(text.split("\n"))
    run["repairs"] = repairs
    if True:
        for line in body:
            m = RE_RUN.match(line)
            if m:
                run["budget_s"] = int(m.group(2)); run["pairs"] = int(m.group(3)); continue
            m = RE_END.match(line)
            if m:
                run["truncated"] = m.group(2) == "1"; continue
            m = RE_REG.match(line)
            if m:
                registry.append((m.group(1).upper(), m.group(2).upper(), m.group(3).upper())); continue
            m = RE_DID.match(line)
            if m:
                t, tag, did, rest = int(m.group(1)), m.group(2), int(m.group(3), 16), m.group(4)
                if cur_pass is None or cur_pass["tag"] != tag or did in cur_pass["values"]:
                    cur_pass = {"tag": tag, "t": t, "values": {}}
                    did_passes.append(cur_pass)
                val, raw = None, None
                mr = re.search(r"raw=([0-9a-fA-F]*)", rest)
                if mr:
                    raw = mr.group(1)
                md = re.search(r"decoded=(-?[\d.]+)", rest)
                if md:
                    val = float(md.group(1))
                cur_pass["values"][did] = (t, val, raw)
                continue
            m = RE_BLK.match(line)
            if m:
                key = "%s.%s" % (m.group(3).upper(), m.group(4).upper())
                blocks.setdefault(key, {"dev": m.group(2).upper(), "fns": [], "fail": None, "count": None})
                cur_fn = None
                continue
            m = RE_FAIL.match(line)
            if m:
                key = "%s.%s" % (m.group(1).upper(), m.group(2).upper())
                blocks.setdefault(key, {"dev": "????", "fns": [], "fail": None, "count": None})
                blocks[key]["fail"] = m.group(3)
                continue
            m = RE_LIST.match(line)
            if m:
                key = "%s.%s" % (m.group(1).upper(), m.group(2).upper())
                blocks.setdefault(key, {"dev": "????", "fns": [], "fail": None, "count": None})
                blocks[key]["count"] = int(m.group(3))
                continue
            m = RE_FN.match(line)
            if m:
                key = "%s.%s" % (m.group(2).upper(), m.group(3).upper())
                blocks.setdefault(key, {"dev": "????", "fns": [], "fail": None, "count": None})
                cur_fn = {"t": int(m.group(1)), "fkt": m.group(4).upper(), "blk": key, "reports": []}
                blocks[key]["fns"].append(cur_fn)
                continue
            m = RE_PROBE.match(line)
            if m:
                rep = {"fkt": m.group(1).upper(), "op": m.group(2).upper(),
                       "len": int(m.group(3)), "hex": m.group(4).lower()}
                rep["bytes"] = bytes.fromhex(rep["hex"]) if rep["hex"] else b""
                if cur_fn is not None:
                    cur_fn["reports"].append(rep)
                continue
    return run, registry, blocks, did_passes


def nearest_pass(did_passes, t, did):
    best = None
    for p in did_passes:
        if did in p["values"]:
            pt, val, _ = p["values"][did]
            if val is None:
                continue
            d = abs(pt - t)
            if best is None or d < best[0]:
                best = (d, val, p["tag"])
    return best


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dumps", nargs="+")
    ap.add_argument("--tol", type=float, default=1.5,
                    help="how close a transformed field must sit to a known value")
    ap.add_argument("--expect", action="append", default=[],
                    help="name=v1,v2,... values read off a stock screen, e.g. tyre_temp_f=66,66,64,64")
    ap.add_argument("--quiet-payloads", action="store_true",
                    help="skip the per-function payload listing")
    args = ap.parse_args()

    expectations = []
    for spec in args.expect:
        name, _, vals = spec.partition("=")
        try:
            expectations.append((name, [float(v) for v in vals.split(",") if v != ""]))
        except ValueError:
            sys.exit("bad --expect %r" % spec)

    for path in args.dumps:
        run, registry, blocks, did_passes = parse(path)
        print("=" * 78)
        print("%s  budget=%ss pairs=%s truncated=%s"
              % (path, run.get("budget_s", "?"), run.get("pairs", "?"), run.get("truncated")))
        if run.get("repairs"):
            print("%d line(s) repaired: two threads share one stream and a line was cut in half"
                  % run["repairs"])
        print("=" * 78)

        by_dev = OrderedDict()
        for dev, fb, inst in registry:
            by_dev.setdefault(dev, []).append("%s.%s" % (fb, inst))
        print("\nRING: %d instances across %d devices" % (len(registry), len(by_dev)))
        for dev, keys in by_dev.items():
            print("  dev %s: %s" % (dev, " ".join(keys)))

        print("\nDID GROUND TRUTH (%d passes)" % len(did_passes))
        dids = []
        for p in did_passes:
            for d in p["values"]:
                if d not in dids:
                    dids.append(d)
        for d in sorted(dids):
            seq = []
            for p in did_passes:
                if d in p["values"]:
                    _, v, raw = p["values"][d]
                    seq.append("%s" % ("%.2f" % v if v is not None else (raw or "-")))
            print("  %04X %-26s %s" % (d, DID_NAME.get(d, ""), " ".join(seq)))

        answered = [(k, v) for k, v in blocks.items() if v["fns"]]
        print("\nBLOCKS: %d walked, %d answered fkt 000, %d refused"
              % (len(blocks), len(answered), sum(1 for v in blocks.values() if v["fail"])))
        for k, v in blocks.items():
            if v["fail"]:
                print("  %s dev=%s  -- %s" % (k, v["dev"], v["fail"]))
        for k, v in answered:
            got = sum(1 for f in v["fns"] if f["reports"])
            print("  %s dev=%s advertises=%s probed=%d answered=%d"
                  % (k, v["dev"], v["count"], len(v["fns"]), got))

        # Everything that answered with bytes, and what those bytes could be.
        print("\nPAYLOADS THAT ANSWERED")
        n_any = 0
        for k, v in blocks.items():
            for f in v["fns"]:
                live = [r for r in f["reports"] if r["bytes"]]
                if not live:
                    continue
                n_any += 1
                if args.quiet_payloads:
                    continue
                for r in live:
                    # A report whose FktID is not the one we asked for landed late, in the next
                    # function's window. Its payload belongs to whatever asked for it, not here.
                    tag = "" if r["fkt"] == f["fkt"] else "   << LATE: belongs to fkt=%s" % r["fkt"]
                    print("  %s fkt=%s op=%s len=%d p=%s%s"
                          % (k, f["fkt"], r["op"], r["len"], r["hex"], tag))
                    for width, start, vals, spread in quadruplets(r["bytes"]):
                        print("      4x u%d at +%d: %s  (spread %d)"
                              % (width * 8, start, vals, spread))
        if n_any == 0:
            print("  (none)")

        print("\nMATCHES AGAINST THE DIDs  (tolerance %.2f)" % args.tol)
        hits = 0
        for k, v in blocks.items():
            for f in v["fns"]:
                for r in f["reports"]:
                    if not r["bytes"]:
                        continue
                    if r["fkt"] != f["fkt"]:
                        continue          # misattributed: correlating it would invent a finding
                    for kind, off, raw, tfs in fields(r["bytes"]):
                        for tname, got in tfs:
                            for did in dids:
                                near = nearest_pass(did_passes, f["t"], did)
                                if near is None:
                                    continue
                                dt, want, tag = near
                                if abs(got - want) <= args.tol and abs(want) > 0.5:
                                    hits += 1
                                    print("  %s fkt=%s %s+%d raw=%d %s -> %.2f  ~ %04X %s = %.2f"
                                          " (%s pass, %+dms)"
                                          % (k, f["fkt"], kind, off, raw, tname, got, did,
                                             DID_NAME.get(did, ""), want, tag,
                                             -dt))
        if hits == 0:
            print("  (none within tolerance)")

        for name, vals in expectations:
            print("\n--expect %s = %s" % (name, vals))
            print("  order is recovered, not assumed: a channel whose wheels are in another")
            print("  order than the screen still matches, and the order it used is reported.")
            hits = []
            slots = 0
            for k, v in blocks.items():
                for f in v["fns"]:
                    for r in f["reports"]:
                        if r["fkt"] != f["fkt"] or len(r["bytes"]) < len(vals):
                            continue
                        for width in (1, 2):
                            tf = transforms_u8 if width == 1 else transforms_u16
                            span = width * len(vals)
                            for start in range(0, len(r["bytes"]) - span + 1):
                                got = []
                                for idx in range(len(vals)):
                                    o = start + idx * width
                                    got.append(r["bytes"][o] if width == 1
                                               else (r["bytes"][o] << 8) | r["bytes"][o + 1])
                                for tname in [t for t, _ in tf(got[0])]:
                                    slots += 1
                                    conv = [dict(tf(g))[tname] for g in got]
                                    order = match_multiset(conv, vals, args.tol)
                                    if order is None:
                                        continue
                                    resid = max(abs(conv[order[i]] - vals[i])
                                                for i in range(len(vals)))
                                    hits.append({
                                        "blk": k, "fkt": f["fkt"], "width": width,
                                        "start": start, "tf": tname, "raw": got,
                                        "conv": conv, "order": order, "resid": resid,
                                        "hex": r["hex"], "chance": chance(width, vals, args.tol),
                                    })
            if not hits:
                print("  (no field matches those values in any order)")
                continue
            # Rank by how hard the hit is to get by accident: tightest residual first, then the
            # narrower field, then the rarer window.
            hits.sort(key=lambda h: (round(h["resid"], 3), -h["width"], h["chance"]))
            for h in hits:
                expected_false = slots * h["chance"]
                ident = "in screen order" if h["order"] == list(range(len(vals))) \
                        else "screen slot order " + "".join(str(o + 1) for o in h["order"])
                print("  %-7s fkt=%-3s u%-2d +%-2d %-18s raw=%s -> %s"
                      % (h["blk"], h["fkt"], h["width"] * 8, h["start"], h["tf"],
                         h["raw"], ["%.1f" % c for c in h["conv"]]))
                print("            %s, worst residual %.2f, ~%.3g such hits expected by chance"
                      % (ident, h["resid"], expected_false))
                print("            p=%s" % h["hex"])


def match_multiset(got, want, tol):
    """Can got be lined up with want within tol, in some order? Returns the order it took:
    order[i] is the index in got that supplies want[i]. Greedy on the tightest pair first,
    which is exact for the small, nearly-distinct sets a four-wheel channel gives."""
    if len(got) != len(want):
        return None
    free = list(range(len(got)))
    order = [None] * len(want)
    pairs = sorted(((abs(got[g] - want[w]), w, g)
                    for w in range(len(want)) for g in range(len(got))))
    for d, w, g in pairs:
        if d > tol:
            break
        if order[w] is None and g in free:
            order[w] = g
            free.remove(g)
    return None if any(o is None for o in order) else order


def chance(width, vals, tol):
    """Roughly how often one field of this width lands in the window every value needs, in
    any order, if its bytes were uniform. Payload bytes are not uniform -- small integers,
    00 and FF are over-represented -- so this understates the real rate. It is here to rank
    hits against each other, not to be believed as a probability."""
    span = 256 if width == 1 else 65536
    lo, hi = min(vals) - tol, max(vals) + tol
    per = max(1.0, hi - lo + 1) / span
    import math
    return (per ** len(vals)) * math.factorial(len(vals))


if __name__ == "__main__":
    main()
