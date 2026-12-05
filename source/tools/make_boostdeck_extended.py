"""Generate BoostDeck settings, dashboard XML, and circular dial resources."""
import argparse
from io import BytesIO
import math
from pathlib import Path
import re
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from make_bars import COLORS, MULTICOLOR, THEMES

ROOT = Path(__file__).resolve().parents[1] / "native"
XML = ROOT / "manifests/BoostDeck.xml"
SIGNALS = re.findall(r'^SIGNAL\(\w+, "([^"]+)"',
                     (ROOT / "src/common/boost_signals.def").read_text(), re.M)
SLOTS = 9


def _plugin_const(name):
    """Read a constant from the plugin source rather than restating it here.

    The caption models and the plugin have to agree on three numbers, and when they did not
    the failure was invisible on the bench: this generator emitted model 370+i as a Richtext
    model bound to a `label`, while BoostDeck::updateAssignments wrote a bmw::ImageID to it.
    An ImageID into a Richtext model renders nothing, so every tile caption was blank with
    no error anywhere. tests/test_captions.py catches it, but only because it reads these
    same constants out of the C++ -- so take them from the same place it does.
    """
    src = (ROOT / "src/plugins/boost_deck.cpp").read_text()
    m = re.search(r"const unsigned %s = (\d+);" % name, src)
    if not m:
        raise SystemExit("make_boostdeck_extended: %s not found in boost_deck.cpp" % name)
    return int(m.group(1))


CAPTION_FIRST = _plugin_const("kCaptionFirst")
CAPTION_VERTICAL_FIRST = _plugin_const("kCaptionVerticalFirst")
VERTICAL_SLOT = _plugin_const("kVerticalSlot")
BACKGROUND = 56300
BAR_EMPTY = 55000
VERTICAL_EMPTY = 56100
ALERT_BACKGROUND = 56999
TRANSPARENT = 57000
DIAL_FIRST = 57001
DIAL_STEPS = 12
DIAL_SIZE = 96
WIDTH, HEIGHT = 1172, 400
SETTINGS = (
    ("Pressure", 3), ("Speed", 2), ("Temperature", 2), ("Gauge style", 2),
    ("Alert mode", 2), ("Coolant high", 10), ("Oil temp high", 10),
    ("Oil pressure low", 6), ("Intake air high", 10), ("Tire pressure low", 10),
    ("Tire pressure high", 10), ("Tire temp high", 10),
)
# Rows from this one on use the next 20-ID block: slot 10's block collides with the gauge
# colour and engine profile IDs. The plugin's settingSlot() applies the same rule.
SETTING_SLOT_SKIP = _plugin_const("kSettingSlotSkip")


def setting_slot(row):
    return row if row < SETTING_SLOT_SKIP else row + 1


def tile(i):
    return (258 * (i // 2), 208 * (i % 2)) if i < 8 else (1032, 0)


def placed(parent, tag, identifier, model, x, y, w, h):
    node = ET.SubElement(parent, tag, id=str(identifier), model=str(model))
    props = ET.SubElement(node, "properties")
    for prop, value in ((20, x + 24), (21, y + 13), (9, w), (10, h)):
        ET.SubElement(props, "property", id=str(prop), value=str(value))
    if tag == "image":
        for prop, value in ((2, "false"), (3, "true")):
            ET.SubElement(props, "property", id=str(prop), value=value)


def button(parent, identifier, action, text="", model=None):
    node = ET.SubElement(parent, "button", id=str(identifier), action=str(action), text=text)
    if model is not None:
        node.set("model", str(model))


def radio_model(models, identifier):
    ET.SubElement(models, "raBoolModel", id=str(identifier))


def radio(parent, identifier, action, selected, text="", text_model=None):
    node = ET.SubElement(parent, "radiobutton", id=str(identifier), action=str(action),
                         model=str(selected), text=text)
    if text_model is not None:
        node.set("textModel", str(text_model))


def goto(actions, number, target):
    ET.SubElement(actions, "hmiAction", id=str(number), target=str(target))


def choose(actions, number, callback, return_action, target):
    group = ET.SubElement(ET.SubElement(actions, "combinedAction", id=str(number)), "actions")
    ET.SubElement(group, "raAction", id=str(callback))
    goto(group, return_action, target)


def page(states, identifier, parent, title):
    state = ET.SubElement(states, "hmiState", id=str(identifier), parentId=str(parent), text=title)
    return ET.SubElement(state, "components")


def richtext(models, identifier):
    ET.SubElement(models, "raDataModel", id=str(identifier), modelType="Richtext")


def image_model(models, identifier, initial):
    ET.SubElement(models, "imageIdModel", id=str(identifier), imageId=str(initial))


def update_xml():
    tree = ET.parse(XML)
    app = tree.find("pluginApp")
    actions, models, states = (app.find(name) for name in ("actions", "models", "hmiStates"))
    actions.clear()
    models.clear()
    states.clear()
    goto(actions, 10, 100)
    gauges = ET.SubElement(states, "hmiState", id="100", text="BoostDeck")
    opts = ET.SubElement(gauges, "optionComponents")
    goto(actions, 520, 520)
    button(opts, 33, 520, "BoostDeck settings")
    components = ET.SubElement(gauges, "components")
    image_model(models, 69, BACKGROUND)
    placed(components, "image", 209, 69, 0, 0, WIDTH, HEIGHT)
    image_model(models, 68, TRANSPARENT)
    richtext(models, 119)
    placed(components, "image", 208, 68, 0, 421, WIDTH, 43)
    placed(components, "label", 218, 119, 14, 421, WIDTH - 28, 43)

    settings = page(states, 520, 100, "BoostDeck settings")
    ET.SubElement(actions, "raAction", id="5750")
    richtext(models, 1880)
    button(settings, 1880, 5750, model=1880)
    richtext(models, 118)
    ET.SubElement(settings, "label", id="118", model="118")
    for row, (name, count) in enumerate(SETTINGS):
        slot = setting_slot(row)
        target = 521 + slot
        goto(actions, target, target)
        richtext(models, 120 + slot)
        button(settings, 120 + slot, target, model=120 + slot)
        options = page(states, target, 520, name)
        for option in range(count):
            offset = slot * 20 + option
            richtext(models, 700 + offset)
            radio_model(models, 5000 + offset)
            choose(actions, 2000 + offset, 2400 + offset, 2800 + offset, 520)
            radio(options, 700 + offset, 2000 + offset, 5000 + offset,
                  text_model=700 + offset)
    for model, target, title in ((110, 104, "Gauge color"), (360, 501, "Engine profile"),
                                  (None, 500, "Configure gauges")):
        goto(actions, target, target)
        if model is not None:
            richtext(models, model)
        button(settings, 550 + target, target, "" if model else title, model)
    colors = page(states, 104, 520, "Gauge color")
    for i, name in enumerate(THEMES):
        radio_model(models, 5200 + i)
        choose(actions, 2200 + i, 40 + i, 3000 + i, 520)
        radio(colors, 390 + i, 2200 + i, 5200 + i, name)
    profile = page(states, 501, 520, "Engine profile")
    for i, caption in enumerate(("Gasoline", "Diesel (standard OBD PIDs)")):
        radio_model(models, 5210 + i)
        choose(actions, 2210 + i, 502 + i, 3010 + i, 520)
        radio(profile, 591 + i, 2210 + i, 5210 + i, caption)
    config = page(states, 500, 520, "Configure gauges")
    for signal in range(len(SIGNALS)):
        radio_model(models, 5300 + signal)
        choose(actions, 3500 + signal, 600 + signal, 4500 + signal, 500)
    for i in range(SLOTS):
        x, y = tile(i)
        for model in (300 + i, 340 + i):
            richtext(models, model)
        image_model(models, 320 + i, BAR_EMPTY if i < 8 else VERTICAL_EMPTY)
        image_model(models, 330 + i, TRANSPARENT)
        # caption: an image model defaulted to slot i showing signal i, and an `image`
        # widget to match what updateAssignments writes.
        image_model(models, 370 + i,
                    (CAPTION_VERTICAL_FIRST if i == VERTICAL_SLOT else CAPTION_FIRST) + i)
        if i < 8:
            placed(components, "image", 260+i, 370+i, x+15, y+16, 216, 40)
            placed(components, "label", 310+i, 300+i, x+15, y+55, 216, 48)
            placed(components, "image", 280+i, 320+i, x+15, y+140, 210, 15)
            placed(components, "image", 290+i, 330+i, x+67, y+94, DIAL_SIZE, DIAL_SIZE)
        else:
            placed(components, "image", 260+i, 370+i, x+10, y+10, 120, 46)
            placed(components, "image", 280+i, 320+i, x+50, y+58, 40, 250)
            placed(components, "image", 290+i, 330+i, x+22, y+128, DIAL_SIZE, DIAL_SIZE)
            placed(components, "label", 310+i, 300+i, x+24, y+322, 112, 63)
        target = 510 + i
        goto(actions, target, target)
        button(config, 540 + i, target, model=340+i)
        options = page(states, target, 500, f"Gauge {i+1}")
        for j, caption in enumerate(SIGNALS):
            radio(options, 3500 + i*40+j, 3500+j, 5300+j, caption)
    ET.indent(tree, space="  ")
    tree.write(XML, encoding="utf-8", xml_declaration=True)


def update_images(source, dest):
    from PIL import Image, ImageDraw
    with ZipFile(source) as original, ZipFile(dest, "w", ZIP_DEFLATED) as updated:
        background_name = f"{BACKGROUND}.png"
        background = Image.open(BytesIO(original.read(background_name))).convert("RGBA")
        if background.size != (WIDTH, HEIGHT):
            raise ValueError(f"Unexpected BoostDeck background size: {background.size}")
        draw = ImageDraw.Draw(background)
        for i in range(SLOTS):
            x, y = tile(i)
            right = 232 if i < 8 else 132
            draw.rectangle((x+8, y+13, x+right, y+51), fill=background.getpixel((x+24,y+65)))
        bitmap = BytesIO()
        background.save(bitmap, format="PNG", optimize=True)
        for entry in original.infolist():
            if entry.filename.removesuffix(".png").isdigit() and int(entry.filename[:-4]) >= ALERT_BACKGROUND:
                continue
            updated.writestr(entry, bitmap.getvalue() if entry.filename == background_name else original.read(entry))

        def write(identifier, image):
            bitmap = BytesIO()
            image.save(bitmap, format="PNG", optimize=True)
            updated.writestr(ZipInfo(f"{identifier}.png"), bitmap.getvalue(), ZIP_DEFLATED)

        warning = Image.new("RGBA", (WIDTH, 43))
        ImageDraw.Draw(warning).rounded_rectangle((0, 0, WIDTH-1, 42), radius=8, fill="#74252a")
        write(ALERT_BACKGROUND, warning)
        write(TRANSPARENT, Image.new("RGBA", (1, 1)))

        # The tile captions. make_captions.py renders one PNG per signal per shape into
        # plugin/captions/, but nothing used to put them in this archive -- so the manifest
        # referenced imageIds 564xx/565xx that the archive did not contain, and the only
        # reason captions ever appeared on the car is that an older hand-built archive
        # happened to carry them. Packaging them here is what makes the generated archive
        # complete; without it a fresh build silently blanks every caption.
        captions = ROOT / "plugin" / "captions"
        if captions.is_dir():
            for png in sorted(captions.glob("*.png")):
                if png.stem.isdigit():
                    updated.writestr(ZipInfo(f"{png.stem}.png"), png.read_bytes(), ZIP_DEFLATED)

        face = Image.new("RGBA", (DIAL_SIZE, DIAL_SIZE))
        draw = ImageDraw.Draw(face)
        draw.ellipse((3,3,92,92), fill="#18212b", outline="#354656", width=2)
        draw.arc((9,9,86,86), 135, 405, fill="#596c80", width=5)

        def point(angle, radius):
            radians = math.radians(angle)
            center = DIAL_SIZE / 2
            return center + radius * math.cos(radians), center + radius * math.sin(radians)

        for tick in range(5):
            angle = 135 + 270*tick/4
            draw.line((point(angle, 30), point(angle, 36)), fill="#c2ced9", width=2)
        write(DIAL_FIRST, face)
        for palette, color in enumerate(tuple(fill for _, fill in COLORS) + MULTICOLOR):
            for step in range(DIAL_STEPS + 1):
                image = face.copy()
                draw = ImageDraw.Draw(image)
                angle = 135 + 270*step/DIAL_STEPS
                if step:
                    draw.arc((9,9,86,86), 135, angle, fill=color, width=5)
                draw.line(((48,48), point(angle,33)), fill=color, width=3)
                draw.ellipse((44,44,52,52), fill=color)
                identifier = DIAL_FIRST + 1 + palette*(DIAL_STEPS+1) + step
                write(identifier, image)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--images", type=Path)
    parser.add_argument("--images-out", type=Path)
    args = parser.parse_args()
    if bool(args.images) != bool(args.images_out) or (args.images and args.images == args.images_out):
        parser.error("provide distinct --images and --images-out paths")
    update_xml()
    if args.images:
        update_images(args.images, args.images_out)
        # Raised from 850 kB when the captions moved into this archive: 62 rendered PNGs add
        # roughly 100 kB, and the head unit reads the archive from flash at plugin load.
        if args.images_out.stat().st_size>950_000:
            args.images_out.unlink()
            raise ValueError("Keep the BoostDeck image archive below 950 kB")
