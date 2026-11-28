# Where the data actually is — consolidated state, 2026-11-27

Five parallel research passes plus our own car measurements. Detail and citations live in
`headunit_data_access.md`, `vehicle_bus.md`, `id6_projects.md`, `id7_someip.md` and
`uds_technique.md`. This file is the reconciled summary and the plan.

## 1. The central discovery: the head unit already has the engine data

The NBT Evo decodes the vehicle bus and republishes it on **MOST FBlock `0x05` instance `00`
("Vehicle")**. The firmware defines **179 functions** there; our car advertises **113**. We
had measured exactly one of them (`C09`, tyre temperature) and had written the block off.

Nothing on this path is asked of the diagnostic gateway, so **nothing contends with the
dongle.**

### Proven, from data we already had

`05.00` fkt `CB8` (`CEngineTemperature`) returned `999f` on 2026-11-25 **with the dongle
fitted**:

    0x99 = 153 -> 153 - 48 = 105 °C   coolant
    0x9F = 159 -> 159 - 48 = 111 °C   oil

CDS reported `{"engine":105,"oil":111}` in the same session. Exact agreement on both bytes.
Independently, CDS's `engine.temperature` was traced to CAN frame `0x3F9` bytes 4 and 5 with
a -48 offset, which is the same encoding. **Three-way verified.**

Also already captured on `05.00`, dongle fitted:

| fkt | name | payload | reading |
|-----|------|---------|---------|
| `CB8` | EngineTemperature | `999f` | 105 / 111 °C |
| `CD3` | AngleAcceleratorPedal2 | `000000` | pedal at rest, car parked |
| `620` | SteeringAngleDriver | `7fd602ffff` | ~ -42 off centre if 0x8000 is zero |
| `628` | GradientRoadway | `020502` | |
| `22B` | EngineStatus | `02` | |
| `22F` | OilDipstick2 | `01000000100d` | |
| `C7A` | VehicleDynamicEngineScaling | `0404ffffffffffff` | `ff` tail: Sport Display closed |
| `CDC` | VehicleMass | `0058ffff...` | |

NAK (`op=F`, `p=03`): `CE8`, `CB2`, `627`, `CD5`, `22E`.

### Precedent on this exact hardware

`bryanmishkin/supra-native-hud` drives an **A90 Supra's factory HUD** with live RPM from
`05.00` fkt `0x0CD0`, provider device `0x5000`, unsigned big-endian **quarter-RPM**, on an
`NBTevo_T24081I` QNX unit. It polls with an explicit Get every **100 ms** — which also means
our measured ~370 ms per ring call is not a hard floor.

Separately, iDrive's own Sport Display was byte-traced: `CDevCarInstrumentsOfSport` subscribes
Vehicle attributes 3194 / 3195 / 3304 = `0xC7A` / `0xC7B` / `0xCE8`, with `0xC7B` the needle
carrier (power and torque adjacent, `0xFF` = invalid, x0.01). MGU twins suggest scalings:
`statusEngineSpeed2` x0.25 rpm, torque raw 4095 = invalid.

## 2. Closed directions — do not spend car sessions here

**CDS is a closed namespace.** 269 names total, confirmed four independent ways (two separate
`libhmiremoting.so` extractions, BimmerGestalt's set, an on-car enumeration). The `engine`
domain holds exactly **8** names. Intake air temp, MAP/boost, lambda, oil pressure, rail
pressure, ATF temp, ethanol, ignition timing, fuel trims, catalyst temp, barometric pressure
and MAF **do not exist in CDS at all**. Only three names have never been tested and none is
engine data. Stop guessing property names.

**The missing signals are not broadcast on any bus.** Four independent sources agree they are
diagnostic reads or nothing. The single exception is **barometric pressure**: CAN `0x3FB`
byte 0, `x2 + 598` hPa.

**SOME/IP is real on our car but carries nothing we need.** NBT Evo does run
`someip_sddaemon` on the G-platform backbone (cluster answers at `160.48.199.96:30502/3`) —
correcting an earlier claim that its only Ethernet use is ENET diagnostics. But the ID6
service list is complete at 25 services and holds no powertrain, chassis or CDS service.
MGU has those; ID6 does not. Every MGU app showing boost or IAT reads them by `$22` to
`0x12` — our exact request.

**`0x2A` ReadDataByPeriodicIdentifier is dead on this transport.** A periodic response
carries no service identifier and no A_PCI, while our tunnel validates on `71 01` + routine
then service byte + DID echo, and drops anything with no outstanding request. There is no
return path. Also: zero occurrences of service `2A` in 9,457 SGBD entries, no `F2xx` DIDs,
ISO forbids it in the default session, and this gateway already refuses `$2C`.

**A diagnostic session is not the missing piece.** ISO allows `$22` in the default session
and requires no TesterPresent there. Empirically `$22 F190`, `4201` and `4205` have all
answered with no `0x10`/`0x3E`/`0x27` ever sent. Adding a session would make things worse:
session state is shared across protocols, and a higher-priority client forces a return to
default.

**FlexRay carries the same signals as PT-CAN.** The B58 DME is a FlexRay node, but the only
serious decode shows its powertrain content duplicating CAN `0x0A5`/`0x0D9`/`0x3F9`.

**ATF / gearbox temperature has no route.** `DA12` reads on the EGS, which the MOST tunnel
does not carry; `0x4650` was a driveline-SGBD keying error; no standard mode 01 PID exists.
Open, not solved.

## 3. Why the gateway refuses us, and what the NRCs mean

Our failures are negative responses to the **outer RoutineControl**, intercepted at
`most_link.c:290-294` before `uds_check` runs. So for every one of them the inner request
was never interpreted, and **no choice of inner service byte — `$22`, mode 01, `$2A` —
can change the outcome.**

Re-reading the 2026-11-25 trace:

    read 1: 78            read 4: 21 x5
    read 2: 21 x5         read 5: 25, 78, 21 x4
    read 3: 21, 25, 78

- `0x21` busyRepeatRequest — the **gateway itself** is busy. ISO's own example for this code
  is a multi-client environment where one client is blocked while another finishes.
- `0x25` noResponseFromSubnetComponent — ISO mandates this for gateways: it forwarded the
  request and the target stayed silent. Not congestion, and backing off does not address it.
- `0x78` responsePending — accepted, working on it.

**ISO 14229-1 Annex J describes our topology by name.** An on-board client alongside an OBD
scan tool is Use Case 3, marked `T`: test equipment has higher priority than an additional
test tool. The dongle wins by design. Table J.2 names the consequence as a known drawback:
whether the on-board client can collect data at all depends on the external tool's request
frequency.

## 4. Corrections to earlier conclusions in this project

- **`A90.md` is wrong** where it calls `05.00` the tuner and says nothing on it resembles
  engine data. `40.01` is the tuner (`fkt C2D` is ASCII of a station URL). `05.00` is the
  Vehicle block and holds the engine data.
- **`RING_DECODES.md`'s "no engine telemetry on the ring"** is retracted. It covered 42 of
  111 blocks, and the coolant/oil payload was in the dump unrecognised because we had no
  function-name map.
- **`EntryNav-Apps` is this repo's own upstream**, not independent corroboration. Our
  `0x4300` probe most likely came from its table, which is self-admittedly unvalidated.
- **`0x4300` is probably not on this car.** Absent from the A90-specific signal set while
  `4201`, `4205` and `580F` are present. Compounding it: upstream decodes it as two bytes
  `r/10 - 273.15` while the A90 source says one byte `x0.75 - 48`, and `gauge_core.c:21-23`
  rejects a one-byte reply outright — so a length mismatch is a second way it looks dead.
- **`engine.RPMSpeed` needs no scaling** (plain 1/min), and **CDS values arrive as UTF-16**.
- The `unsigned` in `cdsAddPropertyChangedEventHandler(name, N, cb)` is a **debounce interval
  in ms**, not an ident. We pass `1000`; every surveyed project passes `0`.

## 5. Better identifiers for the gateway path

`$22 F4xx` is the **ISO 14229-1 Annex C.1 `OBDDataIdentifier` range**, conventionality M,
"reserved for OBD/EOBD PIDs as defined in ISO 15031-5" — i.e. `0xF400 | PID`. Twelve shipped
entries were verified against the ISO formulas, and the Zestek dongle's own discovery matrix
issues `03 22 F4 <pid>`, which is independent commercial confirmation. This is the only route
to **MAF (`F410`) and fuel trims (`F406`-`F409`)**, the two missing signals with no
proprietary DID.

    F40F IAT (A-40) · F40B MAP (1 kPa) · F487 MAP (x0.03125 kPa) · F40E timing (A/2-64)
    F433 barometric · F423 rail (x10 kPa) · F410 MAF · F406-F409 fuel trims

Verified from BMW's own DME SGBD: **ethanol `22 550D`** on `0x12`, one byte, x100/255,
"Prozent Alkohol im Kraftstoff". (`0x40CB`, previously noted, is the Body Domain Controller.)

A shipping gauge product's B58/S58 G-series table, whose other identifiers match our
`SIGNALS.md` exactly, offers alternates worth trying: IAT `0x581E` (x0.75 -48), lambda
`0x582C`, rail `0x5658` (x0.02 bar), MAF `0x5818`, EGT `0x582F`, wastegate duty `0x4651`,
LTFT `0x4A85`, STFT `0x5807`, per-cylinder timing `0x4A49`/`4A4A`/`4A4C`-`4A4F` signed x0.1.

## 6. The plan

### On the car, in this order

1. **`--probe 12:4205:5 --trace`, dongle out, engine running.** Fixes two variables at once:
   an identifier that has answered on this car, and the outer NRCs made visible. Decides
   whether the dongle is the cause at all.
2. **The unadvertised ring functions**, engine running: `CD0` `CD1` `C7B` `CC3` `C77` via
   `--mfn 05.00.<fkt>.1`. Never probed because they are not in the advertised 113, but they
   carry the strongest outside evidence, and `CD0` is read live on an A90 elsewhere.
3. **One frame `22 F40F`** (IAT) — the highest-value single gateway read available.
4. **The `NbtAad` filesystem check**, still outstanding: if that plugin is present, the gauge
   loop has been forced to HSFZ with no host since the deploy, which would explain blank
   tiles independently of everything else.
5. **Pull `libhmiremoting.so` and `HmiMain3D`** off the head unit. Offline afterwards, and it
   yields the per-property JSON formatters, so the byte layouts of the `05.00` functions come
   from a static read instead of per-function guessing.

### In the code

- Wire the proven `05.00` functions into BoostDeck as the primary source for coolant, oil
  temperature and throttle, with the gateway as fallback rather than the other way round.
- Re-key the gateway signal table onto the `F4xx` set plus the verified B58 alternates.
- Back off on `0x21` only, not on `0x25` — they are different conditions and backing off does
  not address a silent target. Suggested shape: `busyMs x (attempt+1)`, four attempts.
- Split failure counters by `route_nrc` (already captured at `most_link.c:292`) so outer
  refusals stop being reported as generic `rc=-3`.
- Add `uds_check` cases for `0x31` and `0x21`; both currently fall through to `echo = 0`,
  which cannot fake an NRC but can accept a wrong value.
- Fix the one-byte reply rejection at `gauge_core.c:21-23`.
- Drop the CDS debounce from `1000` to `0`.
- Three-state tiles: live, unavailable-on-this-channel, stale. A tile that cannot be read
  currently looks the same as one reading zero.
