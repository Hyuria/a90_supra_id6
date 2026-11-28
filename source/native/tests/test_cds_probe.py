"""Guards on the Car Data Service fallback, each one earned on the car.

The watchdog killed the plugin -- and the head unit then emptied all three plugin
directories -- because cdsProbe walked 266 properties with synchronous
cdsIsPropertyAvailable calls on the HMI dispatcher thread.  The availability list
printed three times in the log, once per restart, each run dying straight after it.
So: no bulk availability walk, ever.  One key is all the fallback needs.

invokeCDSUpdate is virtual slot 30; the framework's own implementation routes updates
to the handlers registered by cdsAddPropertyChangedEventHandler, so an override that
does not chain silently stops the delegates firing.

Oil reported 0 and -48 on the car while coolant stayed plausible, so a sentinel filter
is not optional -- a gauge showing -48 is worse than a gauge showing dashes.

And CDS is the fallback, not the source: it gives whole degrees where the DID gives
0.05, so the gateway reading must be preferred whenever it is fresh.
"""
import os, re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = open(os.path.join(ROOT, "src", "plugins", "boost_deck.cpp"), encoding="utf-8").read()

def body_of(signature):
    i = src.index(signature)
    return src[i:src.index("\n}", i)]

start = body_of("void BoostDeck::cdsStart()")
assert start.count("cdsIsPropertyAvailable") <= 1, \
    "more than one availability call: a bulk walk is what the watchdog killed"
for loop in ("for (", "while ("):
    assert loop not in start, "cdsStart must not loop over properties"
assert "cds_properties.def" not in src, \
    "the 266-name table must not be compiled into the plugin again"

override = body_of("bool BoostDeck::invokeCDSUpdate(")
assert "bmw::PluginApp::invokeCDSUpdate(property, value)" in override, \
    "invokeCDSUpdate must chain or the registered CDS delegates stop firing"
for noisy in (r"\bstderr\b", r"\bstdout\b", r"\bprintf\s*\(", r"\bputs\s*\("):
    assert not re.search(noisy, override), \
        "writing to the console from a framework callback starved the DSI link before"
assert re.search(r"cds_lines_\s*>=\s*kCdsLogMaxLines", body_of("void BoostDeck::cdsAppend(")), \
    "the CDS log is unbounded"

# the candidate list is the shape that killed the plugin before: keep it short, keep it
# sliced across ticks, and never let it grow back into a full property survey
step = body_of("void BoostDeck::cdsProbeStep()")
assert re.search(r"n\s*<\s*\d+u\s*&&", step), "the candidate probe is not sliced per tick"
candidates = re.search(r"kCdsCandidates\[\]\s*=\s*\{(.*?)\};", src, re.S)
assert candidates, "no candidate list found"
names = re.findall(r'"([^"]+)"', candidates.group(1))
# cds.apiRegistry is kept first as a canary: it is known to answer, so a payload from it
# proves the probe path works before any negative result below carries weight. It is NOT the
# car's own registry -- it returns one entry naming startJSApp, and the CDS namespace is
# closed at 269 names from firmware extraction, not discoverable at runtime.
assert "cds.apiRegistry" in names, "keep the known-answering canary first in the probe list"

# What killed the plugin was 266 availability calls in ONE synchronous pass, not the length
# of a list: the watchdog measures how long the dispatcher thread is held, and that is calls
# per tick. This guarded list length, which let a safely-sliced sweep fail while an unsliced
# short list would have passed. Guard the real invariant instead.
per_tick = re.search(r"n\s*<\s*(\d+)u\s*&&", step)
assert per_tick and int(per_tick.group(1)) <= 8, \
    "probe does more than 8 availability calls per tick; that is what the watchdog kills"
ticks = re.search(r"cdsProbeEntry[^;]*?,\s*(\d+)u\s*,\s*([^)]*?)\)", src, re.S)
assert ticks, "the candidate probe is not posted as a bounded RepeatingTask"
assert int(ticks.group(1)) >= 1000, "probe ticks faster than 1 s"
assert "kCdsCandidateCount" in ticks.group(2), \
    "tick count must be derived from the list, or a longer list silently goes unprobed"

# sentinel filter: the car reported oil 0 and -48 as live values
assert "kCdsMinTemp" in src, "no sentinel filter on CDS temperatures"
assert override.count("kCdsMinTemp") >= 2, "both oil and coolant must be filtered"

# freshness, so a dead feed cannot masquerade as a steady one
fresh = body_of("bool BoostDeck::cdsTemperature(")
assert "kCdsStaleMs" in fresh, "CDS values are used without a freshness check"

# the gateway reading wins when it is fresh
refresh = body_of("void BoostDeck::refresh()")
did = refresh.index("bd_is_fresh")
cds = refresh.index("cdsTemperature")
assert did < cds, "CDS must be the fallback, not preferred over the DID reading"

print("cds fallback: single availability call, chains to base, sentinel-filtered, DID preferred")
