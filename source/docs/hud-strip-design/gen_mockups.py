#!/usr/bin/env python3
# -I safe. Generates pixel-accurate 3x (690x108) SVG mockups of the 230x36
# "G8X Rev Ribbon" HUD strip. Every drawn element maps 1:1 to the DESIGN.md spec.
# Background is opaque black (invisible on an additive HUD); only lit pixels glow.

import os

W, H = 230, 36
SCALE = 3

# ---- named design constants (mirror DESIGN.md) ----
REDLINE_RPM   = 7000      # B58 tuned; single source of truth for the scale
SHIFT_RPM     = 6500      # proven shift point on the reference A90
N_SEG         = 24        # rev-band segments
SEG_X0        = 4         # first segment left edge
SEG_PITCH     = 9         # per-segment horizontal stride
SEG_W         = 8         # lit width of each segment (1px dark gap)
BAND_Y0       = 2         # rev-band top row (Sport/Comfort full-dash views)
BAND_H        = 12        # rev-band height
CAUTION_SEG   = 18        # first amber segment  (>= 0.75 * redline ~ 5250 rpm)
RED_SEG       = 21        # first red segment    (>= 0.875* redline ~ 6125 rpm)

# ---- palette (RGB; see DESIGN.md "RLE32 rendering notes") ----
CYAN   = (48, 200, 255)   # #30C8FF  base rev zone / always-on info
AMBER  = (255, 168, 30)   # #FFA81E  caution zone
RED    = (255, 42, 30)    # #FF2A1E  shift / redline (reserved for the flash)
WHITE  = (232, 240, 255)  # #E8F0FF  numeric values, Comfort top segments
GRAY   = (140, 150, 160)  # #8C96A0  labels
SEP    = (35, 35, 35)     # #232323  cell separators
def ghost(c):             # unlit segment: low-luma so it barely glows
    return (c[0] // 7, c[1] // 7, c[2] // 7)

def hx(c):
    return "#%02X%02X%02X" % c

# ---- 3x5 pixel font (row-major, 15 chars). Digits/letters from the reference
#      renderer glyph tables; 'B' added. Unknown -> blank. ----
FONT = {
 '0':"111101101101111",'1':"010110010010111",'2':"111001111100111",
 '3':"111001111001111",'4':"101101111001001",'5':"111100111001111",
 '6':"111100111101111",'7':"111001001001001",'8':"111101111101111",
 '9':"111101111001111",
 'N':"101111111111101",'G':"111100101101111",'R':"110101110101101",
 'P':"110101110100100",'M':"101111111101101",'S':"111100111001111",
 'I':"111010010010111",'H':"101101111101101",'T':"111010010010010",
 'Q':"111101101111001",'F':"111100110100100",'L':"100100100100111",
 'A':"010101111101101",'E':"111100110100111",'D':"110101101101110",
 'Y':"101101010010010",'C':"111100100100111",'O':"111101101101111",
 'V':"101101101101010",'K':"101101110101101",'B':"110101110101110",
 'U':"101101101101111",
 '+':"000010111010000",'-':"000000111000000",'.':"000000000000010",
 ' ':"000000000000000",'/':"001001010100100",
}

class Strip:
    def __init__(self):
        self.rects = []   # (x,y,w,h,color) in SOURCE pixels

    def rect(self, x, y, w, h, c):
        if w <= 0 or h <= 0:
            return
        self.rects.append((x, y, w, h, c))

    def px(self, x, y, c):
        self.rects.append((x, y, 1, 1, c))

    def text(self, s, center, y, sx, sy, c):
        # replicates reference textV2 centering exactly
        n = len(s)
        width = n * (4 * sx) - sx if n else 0
        x0 = center - width // 2
        for i, ch in enumerate(s):
            pat = FONT.get(ch, FONT[' '])
            for r in range(5):
                for col in range(3):
                    if pat[r * 3 + col] == '1':
                        self.rect(x0 + i * 4 * sx + col * sx, y + r * sy, sx, sy, c)

    def band(self, rpm, y0, h, comfort=False, flash_red=False):
        lit_to = int(rpm * N_SEG / REDLINE_RPM)  # leading-edge count
        for i in range(N_SEG):
            if flash_red:
                col = RED
                lit = True
            else:
                if i < CAUTION_SEG:
                    base = CYAN
                elif comfort:
                    base = WHITE if i >= RED_SEG else CYAN
                elif i < RED_SEG:
                    base = AMBER
                else:
                    base = RED
                lit = i < lit_to
                col = base if lit else ghost(base)
            self.rect(SEG_X0 + i * SEG_PITCH, y0, SEG_W, h, col)

    def vsep(self, x, y0, y1):
        self.rect(x, y0, 1, y1 - y0, SEP)

    def svg(self):
        out = [
          '<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" '
          'viewBox="0 0 %d %d" shape-rendering="crispEdges">'
          % (W * SCALE, H * SCALE, W * SCALE, H * SCALE),
          '<rect x="0" y="0" width="%d" height="%d" fill="#000000"/>'
          % (W * SCALE, H * SCALE),
        ]
        for (x, y, w, h, c) in self.rects:
            out.append('<rect x="%d" y="%d" width="%d" height="%d" fill="%s"/>'
                       % (x * SCALE, y * SCALE, w * SCALE, h * SCALE, hx(c)))
        out.append('</svg>')
        return "\n".join(out)

OUT = os.path.dirname(os.path.abspath(__file__))

def save(name, strip):
    with open(os.path.join(OUT, name), "w") as f:
        f.write(strip.svg())
    print("wrote", name)

# geometry for the full-dashboard readout row
VAL_Y  = 15          # value glyph top (6x15 glyph: sx=2,sy=3)
LAB_Y  = 31          # label top (3x5 glyph: sx=1,sy=1)
C_GEAR = 24          # gear cell center
C_MID  = 95          # middle cell center
C_RIGHT= 186         # right cell center
SEP_A  = 48
SEP_B  = 142

def gear_glyph(strip, ch, center, valid=True):
    c = WHITE if valid else GRAY
    strip.text(ch, center, 15, 4, 4, c)   # 12x20 px big gear (self-identifying)

def full_dash(strip, comfort, gear, rpm, midval, midlab, rightval, rightlab,
              gear_valid=True, flash_red=False):
    strip.band(rpm, BAND_Y0, BAND_H, comfort=comfort, flash_red=flash_red)
    strip.vsep(SEP_A, VAL_Y, 34)
    strip.vsep(SEP_B, VAL_Y, 34)
    gear_glyph(strip, gear, C_GEAR, gear_valid)   # no label: N/R/1-6 self-ID
    strip.text(midval,   C_MID,   VAL_Y, 2, 3, WHITE)
    strip.text(midlab,   C_MID,   LAB_Y, 1, 1, GRAY)
    strip.text(rightval, C_RIGHT, VAL_Y, 2, 3, WHITE)
    strip.text(rightlab, C_RIGHT, LAB_Y, 1, 1, GRAY)

# ---- 1. SPORT (hero): gear 3, 5200 rpm (amber building), boost +16.4 ----
s = Strip(); full_dash(s, False, "3", 5900, "5900", "RPM", "+16.4", "BOOST")
save("mock-sport.svg", s)

# ---- 2. COMFORT: gear 4, 2200 rpm, oil 212 F, coolant 190 F ----
s = Strip(); full_dash(s, True, "4", 2200, "212", "OIL F", "190", "CLT F")
save("mock-comfort.svg", s)

# ---- 3. SPORT with gear unavailable (graceful degradation) ----
s = Strip(); full_dash(s, False, "-", 5200, "5200", "RPM", "+16.4", "BOOST",
                        gear_valid=False); save("mock-sport-nogear.svg", s)

# ---- 4. MINIMAL / shift-focus view (menu-selected, not drive-mode) ----
s = Strip()
s.band(5900, 2, 20)                       # tall full-width band
s.vsep(196, 2, 22)
gear = "3"
s.text(gear, 213, 2, 4, 4, WHITE)         # big gear far right
save("mock-minimal.svg", s)

# ---- 5-8. Shift-light progression (4 frames) ----
def shift_frame(name, rpm, flash=False):
    s = Strip()
    full_dash(s, False, "4", rpm, "%d" % rpm, "RPM", "+16.4", "BOOST",
              flash_red=flash)
    save(name, s)

shift_frame("mock-shift-1.svg", 4800)            # cyan, building
shift_frame("mock-shift-2.svg", 5600)            # first amber
shift_frame("mock-shift-3.svg", 6200)            # amber full, red next
shift_frame("mock-shift-4.svg", 6600, flash=True)# SHIFT: full-band red flash

print("done")
