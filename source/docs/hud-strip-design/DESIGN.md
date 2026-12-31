> **LOCKED NUMBERS (2026-12-31, from Henry's bootmod3 logs):** tuned B58 makes ~553 whp, flat 6250–6750 rpm; ideal upshift **~6,900 rpm** (crossover across 3→4/4→5/5→6 steps); fuel cut ~7,200. Tach: white→**amber at 6,000**→**red at 6,700**→**full-band shift flash at 6,900**, **redline 7,200**. These supersede the 7000/6500 placeholders below.
>
> **AS BUILT (2026-12-31, Henry's choice):** tach plus gear, shown only in confirmed Sport; any other or unknown mode leaves the factory HUD alone. **Amber now starts at 5,500**, not 6,000. This supersedes the cyan band, RPM/boost cells, Comfort view and Sport default below, and the two `sport-tach*.svg` mockups. Code: `native/src/common/hud_tach.c`; details in `A90-NBTEVO.md`, "Sport tach: renderer and sender".

# HUD Strip Design — "G8X Rev Ribbon" for the A90 Supra windshield HUD

A compact performance ribbon for the factory windshield HUD, rendered as a single
**230 × 36** opaque bitmap uploaded into the navigation road-icon resource over
SOME/IP service **0xB006** (bitmap slots `0x01000008/09`), shown alongside — never
replacing — the factory speed/nav content the cluster draws itself.

Design goals, in priority order: **(1)** glanceable at speed on track, **(2)** a BMW
G8X rev-band + shift-light feel, **(3)** content that switches with drive mode,
**(4)** graceful degradation when gear or drive-mode isn't available.

All geometry below is in **source pixels** on the literal 230 × 36 canvas. Mockups
ship at **3× (690 × 108)**, exact aspect, one `<rect>` per source pixel/region.

---

## 0. Established facts this design is built on (from the knowledge base)

- **Canvas:** proven stock custom area is **230 × 36**. The full HUD raster is
  480 × 240, but only the 230-wide "performance row" is an admitted stock upload;
  full-area (408 × 132) worked only in a *modified emulator receiver* and is **not**
  a deployment route. This design therefore lives entirely within 230 × 36.
- **Encoding:** RLE32, 32-bit pixels, **alpha = 255 on every pixel**. On the car the
  buffer is BGRA and the road-icon path needs a **red/blue channel swap**
  (`--swap-red-blue`); colors in this doc are plain **RGB** — the swap is an encode
  step, not a design concern.
- **Additive HUD:** the projector *adds* light to the scene. A black (0,0,0) opaque
  pixel emits no light and is **invisible**; only lit pixels glow. This is why a
  fully-opaque black background is correct and why we never need alpha.
- **RPM:** factory `EngineSpeed2` — MOST `05.00:CD0`, provider `0x5000`, `rpm = raw/4`,
  **cable-free**, fast path (10 ms request spacing). Primary and always-available.
- **Other cable-free channels:** boost (psi), oil temp, oil pressure, coolant temp,
  intake-air temp. Stale/invalid values are withheld and shown as a dash.
- **Redline/shift:** engine is a tuned **B58**; `REDLINE_RPM = 7000` (single named
  constant). Reference A90 proven shift behavior: first orange ~5500, mostly red by
  ~6200, full red by ~6500 → `SHIFT_RPM = 6500`.
- **Gear:** N/R/1–6 via factory diagnostics — proven on the *reference* car, **not yet
  confirmed** on this car (`NBTevo_T20454I`; "manual gear is disabled," DME `5940`
  lever candidate unanswered). Treat as **optional**.
- **Drive mode:** J29 CDS `driving.mode` reports **COMFORT = 3, SPORT = 4** only
  (SPORT+ = 5 is F32-specific, not on the A90). The property is advertised
  (`driving.mode35up`) but **no payload has been captured on this car** — treat as
  **available-if-confirmed**.

---

## 1. Element inventory & pixel budget (must literally fit 230 × 36)

Two horizontal tiers:

```
 x:0                                                                       229
 y0  ┌──────────────────────────────────────────────────────────────────────┐
 y1  │                      (2px top safety margin)                          │
 y2  │ ▟▟▟▟▟▟▟▟▟▟▟▟▟▟▟▟▟▟  rev band: 24 segments  ░░░░░░░░ (ghost) ░░░░        │  12px
 y13 │                                                                        │
 y14 │  (1px dark gap)                                                        │
 y15 │   ███      │        █████        │        █████                        │  values
 y29 │   GEAR     │         5900        │        +16.4                        │  (15px)
 y31 │  (self-ID) │         RPM         │        BOOST            labels      │  5px
 y35 └──────────────────────────────────────────────────────────────────────┘
```

### Rev band (tier 1)
| Property | Value | Arithmetic |
| --- | --- | --- |
| Segment count | 24 | proven-legible density (ref Wave uses 24 bars @ ~7–8px) |
| Segment i left x | `4 + 9·i` | pitch 9 = 8px lit + 1px dark gap |
| Segment width × height | 8 × 12 | |
| Band y-span | y2 … y13 | top margin y0–1 keeps it off the edge |
| Right edge of seg 23 | x = 4+9·23+8 = **219** | ≤ 229 ✓ (x220–229 free) |
| Cyan zone | segs 0–17 | up to `18/24·7000 = 5250` rpm |
| Amber zone | segs 18–20 | `5250 … 6125` rpm |
| Red zone | segs 21–23 | `6125 … 7000` rpm; `SHIFT_RPM 6500` → seg 22 |

### Readout row (tier 2) — three cells split by 1px separators
| Cell | Center x | Content | Value glyph box | Fits? |
| --- | --- | --- | --- | --- |
| Gear | 24 | big gear digit, `sx=sy=4` (12×20) | x18–29, y15–34 | ✓ |
| — sep — | 48 | `SEP` 1px, y15–33 | | |
| Middle | 95 | value `sx=2,sy=3` (6×15) + label | "5900"→x80–109; "RPM"→x90–100 | ✓ |
| — sep — | 142 | `SEP` 1px, y15–33 | | |
| Right | 186 | value + label | "+16.4"→x167–204; "BOOST"→… | ✓ (cell 144–228) |

Value glyphs: 3×5 base font, `sx=2 sy=3` → 6×15 px, 8px pitch, centering identical to
the reference renderer's `textV2`. Labels: same font `sx=sy=1` → 3×5 px. The big gear
digit carries **no label** — N/R/1–6 is self-identifying (same choice the reference
renderer made to avoid a cramped "G1" pair).

Everything above fits with the widest string on each row; nothing exceeds x=219 (band)
or its cell bounds (readout). **No element requires a larger surface than the proven
230 × 36.** (The one thing that would: showing the RPM number *and* boost *and* two
temps simultaneously at legible size — that needs a second value row the 36px height
can't give. It is deliberately *not* in this design; see §3.)

---

## 2. Drive-mode content map

The A90 exposes exactly two drive modes, so the strip has two drive-mode-driven views
plus one manually-pinned focus view.

| | **COMFORT** (mode 3) | **SPORT** (mode 4) | **FOCUS** (manual, menu-pinned) |
| --- | --- | --- | --- |
| Rev band | same 24-seg geometry; cyan body, top 3 segments **soft white** (no red), **no flash** | cyan→amber→red zones, **shift flash** armed | tall band (y2–21, 20px), full zones + flash |
| Gear cell | gear digit (calm white) | gear digit (bold white) | gear digit, far right (x213) |
| Middle cell | **OIL F** | **RPM** number | — (band only) |
| Right cell | **CLT F** (coolant) | **BOOST** (+psi) | — |
| Shift lights | off | on (steady or flash) | on |
| Feel | calm daily health view | performance now | zero-clutter track view |

**Rationale:** Comfort = *vehicle health* a daily driver watches (warm-up temps),
with a restrained band that never throws red at you in traffic. Sport = *what you act
on at the limit* — gear, revs, boost — with the full G8X shift behavior. Focus is for
hot laps when even the three readouts are noise: just the band + gear.

**Switching:** read CDS `driving.mode` (3/4) and select Comfort/Sport automatically,
with ~250 ms debounce so a mid-corner mode blip doesn't flicker the content. FOCUS is
never auto-selected (no signal maps to it); it's chosen in the iDrive **My Vehicle →
Performance HUD → View** menu, exactly like the existing app's View selector.

**Degradation (drive mode):** if the `driving.mode` payload isn't confirmed on this
car, the auto-switch is simply disabled and the strip shows a single **default view =
Sport**, manually switchable in the menu. No view depends on the signal existing.

**Degradation (gear):** if gear is unavailable/stale, the gear cell shows a dim gray
"**–**" in place — **no reflow** (reflowing content under braking is worse than a
steady dash). If gear is *confirmed* unavailable on this car, the owner can reassign
that cell to another channel (e.g. intake-air temp, or the RPM number) in the menu,
mirroring the existing app's configurable fields.

---

## 3. Rev-band / shift-light scheme

One unified element does both jobs — it *is* the tachometer and it *is* the shift
light, the way a sequential-LED / G8X shift display reads. 24 segments fill
left→right; color tells you the zone; a full-band flash tells you to shift.

| RPM | What it looks like |
| --- | --- |
| idle … 5250 | cyan segments fill left→right; unlit segments are near-black ghosts |
| 5250 (seg 18) | first **amber** segment lights — "caution, approaching" |
| 5250 … 6125 | amber segments 18–20 build |
| 6125 (seg 21) | first **red** segment — redline zone |
| **6500 (SHIFT_RPM)** | band goes **solid red and flashes** at ~4 Hz (125 ms phase, same cadence/`steady` option as the reference) — **SHIFT NOW** |
| ≥ 7000 | all red, held |

- **Scale start/end in pixels:** empty = no lit segments (x4); full = seg 23 right
  edge (x219). Leading-edge rule: segment `i` lit when `rpm ≥ (i+1)·7000/24`.
- **Last ~1500 rpm at a glance:** from ~5500 the band is visibly *leaving cyan* — the
  color change from a 100%-cyan bar to amber-tipped to red-tipped is a peripheral-
  vision cue that needs no reading. At the shift point the *whole* bar flashing red is
  unmissable even out of the corner of your eye. The owner never has to find a number.
- **Color stops (RPM → color):** `[0,5250) cyan` · `[5250,6125) amber` ·
  `[6125,7000] red`. `SHIFT_RPM 6500` sits inside red; the flash is a *separate*
  trigger at 6500 so you can set a shift point short of the red-zone start if desired.
- **Shift-light progression** mirrors the real-car evidence (orange ~5500, red ~6500)
  and HUD-Plus's "build inward before the point": amber at ~5500, red tip by ~6200,
  full flash at 6500. Mockups `mock-shift-1…4.svg` show exactly these four states.
- **Comfort band** uses the same geometry but swaps the amber/red zone for soft white
  and disables the flash — a tachometer without aggression.

All of `REDLINE_RPM`, `SHIFT_RPM`, `N_SEG`, and the two zone fractions
(`0.75`, `0.875`) are named constants; moving the shift point never rescales the band.

---

## 4. Data → pixel mapping (every element)

| Element | Source channel | Range / units | Maps to |
| --- | --- | --- | --- |
| Rev band fill | `EngineSpeed2` (MOST CD0, rpm=raw/4) | 0 … `REDLINE_RPM` 7000 rpm | # lit segments = `floor(rpm·24/7000)`; position = fill length |
| Rev band color | same | zone thresholds 5250 / 6125 rpm | cyan / amber / red per segment index |
| Shift flash | same | ≥ `SHIFT_RPM` 6500 rpm | whole band → red, 4 Hz flash (or steady) |
| Gear digit | factory diagnostic gear (optional) | N, R, 1–6 | glyph at cell-Gear; invalid → gray "–" |
| RPM number (Sport) | `EngineSpeed2` | 0–7000, integer | 4-digit value, middle cell |
| Boost (Sport) | boost psi | −30 … +60 psi, `%+.1f` | signed value, right cell; stale → "--.-" |
| Oil temp (Comfort) | oil temp °F | plausibility-gated | integer value, middle cell; stale → "---" |
| Coolant (Comfort) | coolant temp °F | plausibility-gated | integer value, right cell; stale → "---" |
| (reassignable cell) | intake-air °F / oil pressure | — | optional menu choice if gear is dropped |

Freshness: every non-RPM channel carries its own stale window (the project already
enforces this); an expired sample shows a dash, never a frozen number. RPM is the only
channel fast/always-fresh enough to drive motion, which is why *motion* (band) is RPM
and the slower channels are *numbers*.

---

## 5. RLE32 rendering notes

**Palette** (RGB; encode swaps R/B for the road-icon path):

| Role | Hex | RGB | Why it survives a projected HUD |
| --- | --- | --- | --- |
| Base rev / info | `#30C8FF` cyan | 48,200,255 | very high luminance; reads on bright sky/road; distinct hue from amber/red |
| Caution | `#FFA81E` amber | 255,168,30 | high luma, warm; unambiguous "getting close" |
| Shift / redline | `#FF2A1E` red | 255,42,30 | lower luma by design — reserved for the *flashing whole band*, where motion + area beat raw brightness, and so "info" is never confused with "shift" |
| Values | `#E8F0FF` white | 232,240,255 | max luma for small digits |
| Labels | `#8C96A0` gray | 140,150,160 | dim; identifiers you learn once, not read each glance |
| Separators | `#232323` | 35,35,35 | barely-there structure |
| Background | `#000000` | 0,0,0 | **opaque but invisible** on an additive HUD |

**No reliance on transparency.** Every pixel is opaque; the black background projects
as nothing, so the strip appears as floating glowing graphics regardless of what's
behind it. We assume we know nothing about the scene behind the strip.

**Edges without anti-aliasing.** Primary shapes are **hard-edged solid fills**:
8px-wide band segments separated by 1px black gaps; digit strokes ≥2px so no stroke is
a single fragile sub-pixel; cells separated by solid 1px lines. Legibility never
depends on a soft edge. *Optional refinement:* the reference renderer softens rounded
corners by **ramping a bright pixel's RGB toward the strip's own opaque black**
(lower luminance = fainter glow) — this is a *luminance* ramp against our own fill,
**not** alpha and **not** against the unknown scene, so it stays projection-safe. This
design's readability is specified without it; it can be added purely for polish.

**Contrast strategy.** Three cues are stacked so no single failure blinds the driver:
*hue* (cyan/amber/red), *position* (fill length), and *motion* (flash). Even a washed-
out daylight scene that crushes one cue leaves the other two.

---

## 6. Glance-readability analysis (at real projected size)

The 230-wide strip maps into a 480 × 240-class HUD raster; projected, it's a narrow
band at the virtual-image distance ahead of the driver. Judged against what the
reference app has *already shown legible* on this exact hardware:

**Legible, instantly (peripheral, <0.3 s):**
- Band fill position and color zone — large, high-contrast, motion-driven. This is the
  primary instrument and needs no foveation.
- The shift flash — a full-width red flash is unmissable even in peripheral vision.
- The big gear digit — 20px tall ≈ 55% of strip height; large single glyph.

**Legible when briefly foveated (~0.3–0.5 s):**
- The 6×15 value digits (RPM / boost / temps). The reference confirmed digits of this
  class legible on the car (e.g. its "34 / 39 °F" tile and the rpm readout).

**Marginal by design:**
- 3×5 1px labels ("RPM", "BOOST", "CLT F"). These are *identifiers you learn once*,
  not glance targets — the same compromise the reference app makes. Values are
  positionally fixed, so after a day you read the number without the label.

**Trade-offs made:**
- **Segmented band over a continuous sweep** — segments give an instant countable
  "how many lights until shift," closer to the G8X/sequential-LED feel.
- **No numeric RPM in Sport** — the band *is* the tach; dropping the number let gear
  and boost stay large. (RPM returns as a number in a non-flashing context: the Sport
  middle cell *is* RPM here because track drivers still like the exact number on
  straights; if the owner prefers, Boost can move to the middle and RPM drop — a
  one-line config, mirroring the app's configurable fields.)
- **Three readout cells, not four** — a fourth cell would push value glyphs below
  ~11px and hurt legibility; the 36px height is the hard limit.
- **Red reserved for shift only** — no "info" element is red, so a red strip always
  and only means "shift."
- **No reflow on missing data** — a steady dash beats content that jumps position
  under braking.
