#!/usr/bin/env python3
"""Render one caption image per signal for BoostDeck's tiles.

v0.7.4 moved the tile captions out of the baked 56300 artwork into Richtext labels,
which render at the head unit's default size -- too large for a 40 px caption box.
This platform's Richtext accepts no markup (nine syntaxes were probed on the car and
every one showed its own tags), and no shipped plugin XML carries a font attribute,
so text size is not reachable from the plugin side.

Image IDs are, though: the 513 bar fills already prove the HMI will swap an image at
runtime when the plugin writes bmw::ImageID to an imageIdModel.  Rendering each caption
once, at the size the original artwork used, buys back the old look without giving up
the configurable tiles v0.7.4 added -- the caption follows the assignment because the
image ID is chosen from the signal, exactly as the bar fill is.

Geometry and typeface are measured from the pre-0.7.4 56300, not chosen:
  cap height 19 px, baseline 27 px below the box top, 3 px left pad, colour #BAC8D8.
  DejaVu Sans Condensed at 25 px with +0.1 px tracking reproduces nine sampled word
  widths (45-209 px) to an RMS of 2.8 px; the next closest face is 4.7.
"""
import os, re, sys
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf"
SIZE, TRACK, BASELINE, PAD = 25, 0.1, 27, 3
COLOUR = (186, 200, 216, 255)
HORIZ = (216, 40)   # label 260-267 geometry
VERT = (120, 46)    # label 268 geometry
HORIZ_FIRST, VERT_FIRST = 56400, 56500

def signals(defpath):
    """Slot order is the enum order, PERF_LAB included: the car build defines it."""
    out = []
    for line in open(defpath, encoding="utf-8"):
        m = re.match(r'\s*SIGNAL\(\s*(\w+)\s*,\s*"([^"]*)"', line)
        if m:
            out.append((m.group(1), m.group(2)))
    return out

def caption(ident, name, vertical):
    """Mirror BoostDeck::updateAssignments exactly, so the artwork says what the
       Richtext said: TRANS reads Transmission anywhere, ETHANOL reads Active E only
       in the vertical slot."""
    if ident == "TRANS":
        return "TRANSMISSION"
    if ident == "ETHANOL" and vertical:
        return "ACTIVE E"
    return name.upper()

def draw_line(d, text, font, x, y, track):
    for ch in text:
        d.text((x, y), ch, COLOUR, font=font, anchor="ls")
        x += d.textlength(ch, font=font) + track

def line_width(d, text, font, track):
    return sum(d.textlength(ch, font=font) + track for ch in text) - track if text else 0

def render(text, box, centred, prefer_wrap=False):
    w, h = box
    img = Image.new("RGBA", box, (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    avail = w - 2 * PAD
    # One line at the measured size whenever it fits.  Failing that the narrow vertical
    # tile wraps before it shrinks -- two lines at 17 px read better at a glance than one
    # at 13 -- while a wide tile just shrinks, since a wrapped caption there would sit
    # oddly against its single-line neighbours.
    wrapped = text.rsplit(" ", 1) if " " in text else None
    attempts = [([text], SIZE, SIZE)]
    if prefer_wrap and wrapped:
        attempts.append((wrapped, SIZE, 15))
    attempts.append(([text], SIZE - 1, 9))
    for lines, hi, lo in attempts:
        for size in range(hi, lo - 1, -1):
            font = ImageFont.truetype(FONT, size)
            track = TRACK * size / SIZE
            if max(line_width(d, l, font, track) for l in lines) > avail:
                continue
            if len(lines) == 1:
                y = BASELINE if size == SIZE else BASELINE - (SIZE - size) // 2
                x = PAD if not centred else (w - line_width(d, lines[0], font, track)) / 2
                draw_line(d, lines[0], font, x, y, track)
            else:
                step = size + 2
                if step * 2 > h:
                    continue
                top = (h - step * 2) / 2 + size
                for i, l in enumerate(lines):
                    x = PAD if not centred else (w - line_width(d, l, font, track)) / 2
                    draw_line(d, l, font, x, top + i * step, track)
            return img, size, len(lines)
    return img, 0, 0

def main(defpath, outdir):
    os.makedirs(outdir, exist_ok=True)
    rows = signals(defpath)
    for idx, (ident, name) in enumerate(rows):
        for first, box, centred, vertical in ((HORIZ_FIRST, HORIZ, False, False),
                                              (VERT_FIRST, VERT, True, True)):
            text = caption(ident, name, vertical)
            img, size, lines = render(text, box, centred, prefer_wrap=vertical)
            if not size:
                sys.exit("cannot fit %r in %dx%d" % (text, *box))
            img.save(os.path.join(outdir, "%d.png" % (first + idx)))
            if size != SIZE or lines != 1:
                print("  %-16s %-14s %dpx %d line(s)" % (ident, "vertical" if vertical else "horizontal", size, lines))
    print("%d signals -> %d images in %s" % (len(rows), 2 * len(rows), outdir))

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
