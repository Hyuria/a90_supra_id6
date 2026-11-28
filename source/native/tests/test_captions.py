"""The tile caption is artwork selected by signal, so four things have to agree: the
signal list, the rendered images, the XML that declares the caption models, and the
plugin constants that index them.  A mismatch is silent on the bench -- the tile simply
shows nothing, or the wrong word -- which is the same shape of bug as the argv slot that
emptied every gauge, so it is checked here rather than discovered in the car."""
import os, re, sys
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
XML = os.path.join(ROOT, "manifests", "BoostDeck.xml")
ART = os.path.join(ROOT, "plugin", "captions")

def signals():
    out = []
    for line in open(os.path.join(ROOT, "src", "common", "boost_signals.def"), encoding="utf-8"):
        m = re.match(r'\s*SIGNAL\(\s*(\w+)\s*,\s*"([^"]*)"', line)
        if m:
            out.append(m.group(1))
    return out

def plugin_constants():
    src = open(os.path.join(ROOT, "src", "plugins", "boost_deck.cpp"), encoding="utf-8").read()
    out = {}
    for name in ("kCaptionFirst", "kCaptionVerticalFirst", "kVerticalSlot", "kBarCount"):
        m = re.search(r'const unsigned %s = (\d+);' % name, src)
        assert m, "plugin.cpp no longer defines %s" % name
        out[name] = int(m.group(1))
    return out, src

def main():
    names = signals()
    const, src = plugin_constants()
    xml = open(XML, encoding="utf-8").read()
    horiz, vert = const["kCaptionFirst"], const["kCaptionVerticalFirst"]
    assert vert >= horiz + len(names), "caption ID ranges overlap: %d signals from %d collide with %d" % (
        len(names), horiz, vert)

    # 1. every signal has art in both tile shapes
    for i, ident in enumerate(names):
        for first in (horiz, vert):
            path = os.path.join(ART, "%d.png" % (first + i))
            assert os.path.exists(path), "no caption art for %s at %d" % (ident, first + i)

    # 2. the art is the exact size of the element it fills, so the head unit does not
    #    rescale text that was rendered to a measured cap height
    boxes = {}
    pat = re.compile(r'<image id="(26\d)" model="(37\d)">\s*<properties>(.*?)</properties>', re.S)
    found = pat.findall(xml)
    assert len(found) == const["kBarCount"], "expected %d caption images in the XML, found %d" % (
        const["kBarCount"], len(found))
    for eid, mid, props in found:
        p = dict(re.findall(r'<property id="(\d+)" value="([^"]*)"', props))
        slot = int(mid) - 370
        boxes[slot] = (int(p["9"]), int(p["10"]))
    for slot, box in boxes.items():
        first = vert if slot == const["kVerticalSlot"] else horiz
        for i in range(len(names)):
            path = os.path.join(ART, "%d.png" % (first + i))
            size = Image.open(path).size
            assert size == box, "%s is %dx%d but slot %d's element is %dx%d" % (
                os.path.basename(path), size[0], size[1], slot, box[0], box[1])

    # 3. the caption models are image models defaulted to the gasoline default
    #    assignment (slot i shows signal i), not Richtext left over from v0.7.4
    for slot in range(const["kBarCount"]):
        first = vert if slot == const["kVerticalSlot"] else horiz
        want = '<imageIdModel id="%d" imageId="%d" />' % (370 + slot, first + slot)
        assert want in xml, "BoostDeck.xml is missing %s" % want
        assert 'raDataModel id="%d"' % (370 + slot) not in xml, \
            "caption model %d is still Richtext" % (370 + slot)

    # 4. the plugin writes an image, not a string, to those models
    body = src[src.index("void BoostDeck::updateAssignments()"):]
    body = body[:body.index("\n}")]
    assert "bmw::ImageID" in body, "updateAssignments no longer sets the caption image"
    assert "370u+i,bmw::BasicString" not in body.replace(" ", ""), \
        "updateAssignments still writes caption text"

    print("captions: %d signals x 2 shapes, XML and plugin agree" % len(names))

main()
