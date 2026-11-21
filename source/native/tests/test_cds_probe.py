"""The CDS probe has two invariants that fail silently rather than loudly.

invokeCDSUpdate is virtual slot 30: the framework delivers every CDS update through
it and its own implementation is what routes them to the handlers registered by
cdsAddPropertyChangedEventHandler.  An override that does not chain to the base
swallows those updates -- the delegates simply never fire, with no error anywhere.

And the probe must not log from a framework callback the way the MOST registry work
did; 113 stderr writes on the DSI callback thread starved the target-up wait and
broke the link.  The probe writes to a file, and this checks it stays that way.
"""
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = open(os.path.join(ROOT, "src", "plugin.cpp"), encoding="utf-8").read()

def body_of(signature):
    i = src.index(signature)
    return src[i:src.index("\n}", i)]

override = body_of("bool BoostDeck::invokeCDSUpdate(")
assert "bmw::PluginApp::invokeCDSUpdate(property, value)" in override, \
    "invokeCDSUpdate must chain to the base or registered CDS delegates stop firing"

probe = body_of("void BoostDeck::cdsProbe()")
# snprintf into a buffer is fine -- it is writing to the console that starved the
# link -- so match printf only as a whole word, not inside snprintf.
for noisy in (r"\bstderr\b", r"\bstdout\b", r"\bfprintf\s*\(", r"\bprintf\s*\(", r"\bputs\s*\("):
    for where, name in ((probe, "cdsProbe"), (override, "invokeCDSUpdate"),
                        (body_of("void BoostDeck::cdsPoll()"), "cdsPoll"),
                        (body_of("bool BoostDeck::onCdsPollValue("), "onCdsPollValue")):
        assert not re.search(noisy, where), \
            "%s writes to the console (%s); that starved the DSI link before" % (name, noisy)

# every name in the .def is a bare CDS key, and the one that matters is present
names = re.findall(r"^CDS\(([^)]+)\)", open(os.path.join(ROOT, "src", "cds_properties.def"),
                                            encoding="utf-8").read(), re.M)
assert names, "no CDS property names found"
for n in names:
    assert re.match(r"^[a-z]+\.[a-z0-9]+$", n), "malformed CDS key: %r" % n
assert "engine.temperature" in names, "the property carrying oil and coolant is missing"
assert len(set(names)) == len(names), "duplicate CDS keys"

# the probe is bounded: a subscription fires indefinitely
assert re.search(r"kCdsProbeMaxLines\s*=\s*\d+", src), "probe output is unbounded"
assert "cds_lines_ >= kCdsProbeMaxLines" in src, "the line cap is declared but not enforced"

# the timed sampler must terminate: RepeatingTask reposts itself
poll = body_of("void BoostDeck::cdsProbe()")
assert "RepeatingTask" in poll, "the timed CDS sample is not started"
assert re.search(r"RepeatingTask\([^)]*,\s*\d+u,\s*\d+u\)", poll), \
    "RepeatingTask needs a finite repeat count or it reposts forever"

print("cds probe: %d properties, chains to base, bounded sampler, file-bound output" % len(names))
