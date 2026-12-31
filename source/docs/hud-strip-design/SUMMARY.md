# HUD Strip — handoff summary

**Recommended default: the "G8X Rev Ribbon."** A 230 × 36 opaque ribbon whose top tier
is a 24-segment rev-band tachometer that fills left→right and shifts cyan → amber → red,
with the whole band flashing red at the 6500-rpm shift point (redline constant 7000);
the bottom tier is three readout cells. Content switches with drive mode — **Comfort**
shows gear + oil/coolant temps with a calm no-red band, **Sport** shows gear + RPM +
boost with the full shift flash — and a manually-pinned **Focus** view strips it to just
the band + gear for hot laps.

**Files (all under `/home/claude/ref/hud-strip-design/`):**
- `DESIGN.md` — full spec: pixel budget with arithmetic, drive-mode map, shift scheme,
  data→pixel mapping, palette/RLE32 notes, glance analysis.
- `gen_mockups.py` — pixel-accurate SVG generator (run `python3 -I gen_mockups.py`).
- `mock-sport.svg` — hero Sport view (gear 3, 5900 rpm into amber, +16.4 boost).
- `mock-comfort.svg` — Comfort view (gear 4, 2200 rpm, oil 212 / coolant 190 °F).
- `mock-sport-nogear.svg` — Sport with gear unavailable (dim "–", graceful).
- `mock-minimal.svg` — Focus / shift-only view.
- `mock-shift-1.svg … mock-shift-4.svg` — shift-light progression: building cyan →
  first amber → red approaching → full-band shift flash.

**Open questions that need a car session (none block the design; they pick the config):**
1. **Is `driving.mode` readable on this car?** Needs one owner-labelled, timestamped CDS
   capture Comfort→Sport→Comfort on this VIN. If no → auto-switch disabled, default to
   Sport, switch views by menu. (A90 only has modes 3/4; no SPORT+.)
2. **Does gear decode on this car (`NBTevo_T20454I`)?** Proven on the reference car,
   "disabled" here; DME `5940` lever candidate unanswered. If no → gear cell shows "–"
   or is reassigned to another channel in the menu.
3. **Exact redline / shift point for the tuned B58.** Spec uses 7000 redline / 6500
   shift as named constants; confirm against the tune and set in the menu's existing
   1000–7000 rpm shift slider.
4. **Boost freshness cable-free.** Boost is proven cable-free on the reference route but
   shares the diagnostic owner; confirm it stays fresh enough on this car (stale → "--.-").

**Needs a larger surface than proven (flagged, intentionally excluded):** showing the RPM
number *and* boost *and* two temperatures at legible size at the same time needs a second
value row that 36px height can't provide. Everything in this design fits 230 × 36; the
full-area 408 × 132 route is unverified on a stock receiver, so nothing here depends on it.

**Note on the upstream project:** the `supra-native-hud` repo is already present locally as
`/home/claude/ref/nativehud-v2.2.0` (public 2.2.0 = internal 2.4.6-rpm-display) and
`/home/claude/ref/nhud_xcheck`. I did not pull from GitHub (no repo access was exercised,
per the task's no-git constraint) — checking `bryanmishkin/supra-native-hud` for updates
beyond the local 2.2.0 clone is a task for the coordinator session.
