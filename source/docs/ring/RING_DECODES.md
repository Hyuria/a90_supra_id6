# MOST ring decodes — confirmed on the car, dongle fitted

All of the below was measured on 2026-11-25 with the Zestek OBD dongle plugged in and the
engine running, i.e. under the contention that reduces UDS tunnel reads to the DME to 0/200.
The ring is a separate channel and was unaffected.

Ring function calls cost ~370 ms each, measured from `--track` cycle timing
(C09 at t=5049422, C80 at t=5049802, C85 at t=5050172). That caps a ring-fed tile at
roughly 2.7 reads/second total across all functions.

## CONFIRMED — tyre temperature

    FBlock 05, instance 00, function C09, op 1   (`--mfn 05.00.C09.1`)
    reply: op=C len=8, four big-endian uint16

    physical °C = raw - 40

    slot 0 = FL   slot 1 = FR   slot 2 = RL   slot 3 = RR

Evidence. Three reads against the HMI's own tyre display:

| time  | raw                      | decoded     | HMI screen  |
|-------|--------------------------|-------------|-------------|
| 17:57 | 0065 005f 005e 005c      | 61 55 54 52 | (not read)  |
| 18:03 | (not read)               | —           | 59 55 52 52 |
| 18:06 | 0063 005e 005c 0058      | 59 54 52 48 | 59 54 52 48 |

The 18:06 pair is an exact four-of-four match with all four values distinct, so the slot
order is established rather than guessed — a permuted order would have shown as a visible
mismatch. Corner identity confirmed by the user reading the HMI graphic FL/FR/RL/RR.
An earlier dongle-out read of `005c005c005c005c` against a screen showing 52 on all four
corners independently fixes the -40 offset.

Cross-check: all three reads cool monotonically on every corner over nine minutes
(61/55/54/52 → 59/55/52/52 → 59/54/52/48), and fronts run hotter than rears, as expected.

This supersedes the earlier guidance to key the car diagram off `STAT_RAD_POSITION_NR`
for this vehicle. That remains the safer route for an unknown variant, but for the A90 the
slot order is now known by direct observation.

## CONFIRMED — tyre pressure and target pressure

    FBlock 05, instance 00, function C02, op 1   -- current pressure
    FBlock 05, instance 00, function CFA, op 1   -- target pressure
    reply: op=C len=8, four big-endian uint16 each

    psi = raw / 10
    slot 0 = FL   slot 1 = FR   slot 2 = RL   slot 3 = RR   (same order as C09)

Measured 2026-11-27 with the dongle fitted:

    C02  0154 0168 0168 0154  ->  34.0  36.0  36.0  34.0 psi
    CFA  0172 0172 0172 0172  ->  37.0  37.0  37.0  37.0 psi

Confirmed same-moment against the HMI's own tyre screen on 2026-11-27: the screen read
34.0 / 36.0 / 36.0 / 34.0, matching all four corners exactly. (An earlier comparison against
a reading from several days before had matched three of four, the fourth a psi low after days
of standing.) Both the divisor and the FL/FR/RL/RR slot order are therefore measured, not
inferred. CFA reading identical on all four corners is how
a setpoint behaves rather than a measurement, so it is the car's own target pressure -- which
means threshold colouring can reference the vehicle's target instead of a hardcoded number.

Neither C02 nor CFA is among the 113 functions this car advertises on `05.00`, so the
advertised list is not exhaustive and a named function is worth probing regardless.

Adjacent, probed in the same pass: `C01` returns `ff02a0a0a0` (5 bytes, unidentified -- likely
status), `C04` returns `08` (1 byte, possibly sensor count), `C00` and `C03` NAK with `04 0c`
(OPTypeNotAvailable for a Get).

### Tyre data is NOT reachable over the gateway on this car

`0xDCD5`-`0xDCD8` (`rdcuds`, `STATUS_MESSDATENBLOCK_GEN3_1..4`, 15 signals each) are real
identifiers but the catalogue entry is `ecu_applicability: proxy`, a generic BN2020 SGBD
rather than anything A90-specific. Probed at `0x20`: 0 of 24 reads answered, with no
module-level NRC ever returned and a mechanically regular 2060/680 ms alternation. INFERENCE:
nothing answers at `0x20` on this car. Probed at `0x29`: the module answers but returns
`nrc=31` requestOutOfRange -- because `0x29` is `dsc_g20`, the DSC, not the tyre controller.

Useful by-product: **`0x29` DSC is reachable**, and it carries four wheel speeds, yaw rate and
brake pressure.

## CONFIRMED — GPS position and UTC clock

    FBlock 52, instance 00 (dev=2021), function 440
    reply: op=C len=23

    cba812d9 1ced68b6 0408 0800 0002 0002 07ea 0b 19 16 2e 0e
    |lon i32| |lat i32|                   |yr | M  D  h  m  s

    degrees = int32 / (2**32 / 360)        signed, two's complement
    UTC     = uint16 year, then uint8 month, day, hour, minute, second

Decoded: 40.679 N, -73.608 W, 2026-11-25 22:46:14 UTC (17:46:14 local).
The dump ran 17:40-17:53 local, so the timestamp falls inside the capture window to the
second. That time agreement is what establishes the field layout; the coordinates alone
would only have been plausible.

`fkt=243` (len=13) carries the same position in a shorter frame:
`8000 cba81378 1ced67db 790000`.

Significance: position plus a synchronised clock, from the head unit, on a dongle-immune
channel. This is the basis for lap timing and track mapping with no external GPS hardware.
Sample rate is not yet measured.

## IDENTIFIED — tuner

`40.01` (dev=101A) is the radio tuner. `fkt=C2D` len=15 is ASCII: `WWW.FM877.NYC`.

## CONFIRMED — engine temperature, from data already in the dump

`FBlock 05`, instance `00`, function `CB8` (`CEngineTemperature`), op 1 — 2 bytes:

    °C = raw - 48          byte 0 = coolant, byte 1 = oil

Measured `999f` on 2026-11-25 **with the dongle fitted**: 0x99 = 153 -> 105 °C coolant,
0x9F = 159 -> 111 °C oil. CDS reported `{"engine":105,"oil":111}` in the same session —
exact agreement on both bytes. The same encoding appears on CAN frame `0x3F9` bytes 4 and 5
with a -48 offset, which is independently what CDS's `engine.temperature` was traced to.
Three-way verified.

Also captured on `05.00` in the same dongle-fitted pass, now named:

| fkt | name | payload | reading |
|-----|------|---------|---------|
| `CD3` | `CAngleAcceleratorPedal2` | `000000` | pedal at rest; car was parked |
| `620` | `CSteeringAngleDriver` | `7fd602ffff` | ~ -42 off centre if 0x8000 is zero |
| `628` | `CGradientRoadway` | `020502` | |
| `22B` | `CEngineStatus` | `02` | |
| `22F` | `COilDipstick2` | `01000000100d` | |
| `C7A` | `CVehicleDynamicEngineScaling` | `0404ffffffffffff` | `ff` tail: Sport Display closed |
| `CDC` | `CVehicleMass` | `0058ffff...` | |

NAK (`op=F`, `p=03`): `CE8`, `CB2`, `627`, `CD5`, `22E`, `C77`.

### SUPERSEDED 2026-11-27 — four of these were probed and answered

This paragraph said `CD0`, `CD1`, `C7B`, `CC3` and `C77` were "still unprobed because they
are not among our car's advertised 113, but carrying the strongest outside evidence". The
first four were probed later that day and answered, with the dongle fitted; only `C77` is
still unprobed (it NAKs, `op=F p=03`). Not being among the 113 advertised functions turned
out not to mean unreadable. Leaving the paragraph standing caused a later review to conclude
these formulas had never been measured on this car, so the correction is recorded here rather
than by deleting the claim.

| fkt | name | measured | decode |
|---|---|---|---|
| `CD0` | `CEngineSpeed2` | `0aa8` and 30 more from one Get; 672-689 idle, to 2982 revving | `rpm = raw / 4`, unsigned BE. Agrees with the outside evidence (`bryanmishkin/supra-native-hud`, firmware `NBTevo_T24081I`) and with this car. **Streams**: one Get yielded 31 reports. |
| `CD1` | `CActualValueTorque2` | `+147 Nm` at 1725 rpm, `+4.5` idle, `-49` on overrun | `Nm = (raw - 2048) x 0.5`. The 2048 offset is measured; the 0.5 Nm/bit scale is still INHERITED from the CAN `0x0A5` torque fields, so the sign and shape are measured and the absolute magnitude is provisional. |
| `CC3` | `CInjectionVolume` | deltas 1609-2904, wrap `f9dc` -> `0534` | An accumulator, not a reading. Differentiating it needs two samples and their interval, so it is deliberately not decoded. |
| `C7B` | `CVehicleDynamicEngine` | 2 bytes; `lo/hi` tracked `rpm/~6500` | **STRUCTURE UNRESOLVED, deliberately not decoded.** The `HmiMain3D` extraction gives x0.01, which over a 16-bit field is ONE value spanning 0..655.35 rather than the two percentages the byte pattern suggested. Correlation with rpm was only +0.31/+0.55, which cannot separate the two readings: both bytes of the same drivetrain state correlate with rpm. Guessing also bets the range gate -- a scale finer than 1%/bit would make a 0..100 gate discard exactly the WOT data a tile would exist to show. Needs a logged wide-open-throttle pull. The adjacent `C7A` `CVehicleDynamicEngineScaling` returning 8 bytes (`0404ffffffffffff`) is a lot of scaling for a single 2-byte block, which argues against the one-value reading but does not settle it. |

Function NAMES throughout this document come from an NBT Evo `HmiMain3D` symbol extraction,
not from this car; the payloads and formulas are this car's unless a row says otherwise.

## HOW THIS WAS GOT WRONG — the dump covered 42 of 111 blocks, and the names were missing

The dump was INTERRUPTED, not completed. `pairs=111` on line 1 but only 42 `BLK` lines,
ending at `BE.01`, which is registry entry 47 of 111. The `END truncated=0` line reports
only that the deadline was not hit; it does not report an interrupt
(`boost_deck_worker.c:1189-1190`). Everything from `C0.01` onward is UNMEASURED, not absent.

The original claim here — that none of the 393 data-bearing functions resembled engine data —
was wrong twice over. The dump covered 42 of 111 blocks, and within those 42 the coolant and
oil temperature were present as `999f` under a bare function number. 393 payloads were
classified by shape without once asking what any function *was*. The missing piece was never
the measurement; it was the FktID-to-name map. Whether engine telemetry exists in the remaining 64 blocks is OPEN, and it is
the most valuable open question we have, because the ring is dongle-immune.

A second blind spot: `--dump-ring` skips FBlock 06 entirely
(`boost_deck_worker.c:1154`, "the tunnel itself: the DID passes cover it"), so `06.F0`,
`06.F2`, `06.FA`, `06.37` and `06.63` were never enumerated. They appear in the dump only
as registry lines.

Re-running `--dump-ring` to completion takes ~15 minutes unattended and closes both gaps.
Consistent with MOST being the infotainment bus: engine data reaches the head unit only
through the gateway (which the dongle saturates) or through CDS in-process.

The fifteen `24.xx` instances (dev 2024-2035, sequential) return identical payloads and are
a bank of like devices, not vehicle data.

## METHODOLOGICAL LIMIT — the dump cannot prove a function is static

Exactly one function changed value during the 12.6-minute pass (`05.00` `50C`,
`010503`/`010504`/`010505`). This is NOT evidence the other 392 are constants:
`--dump-ring` probes each function once, and C09 — known live from comparing separate runs —
appears static in the same dump. Separating configuration from telemetry needs a
repeat-probe pass over the candidates, not another full ring walk.

## Channel availability with the dongle fitted

| channel                          | result        |
|----------------------------------|---------------|
| UDS tunnel -> DME 0x12           | 0 / 200       |
| UDS tunnel -> head unit 0x63     | 5 / 5, 67-76 ms |
| UDS tunnel -> 0x37               | 3 / 3, 103-107 ms |
| ring function calls (05.00)      | working, 113 functions advertised |
| ring passive listen, no subscribe| 0 reports in 15 s |
| CDS (in-process)                 | working |

Only `0x37` and `0x63` have registered `06.<ecu>` FBlock instances, and both are on the ring
itself. Re-keying the collector to route each ECU through its own `06.<ecu>` instance was
considered and rejected: no other instances exist, and the DME has none.

IMPORTANT, and it undercuts the instance idea further: the `0x37` and `0x63` reads succeeded
through the EXISTING `0xF0` instance, with the ECU in `out[6]`. If those reads are served on
the ring and never reach K-CAN, then the choice of FBlock-06 instance cannot help the DME at
all, since the DME has no ring presence. Settling that needs a K-CAN capture during an
`0x63` read.

Note also that `0xF0` is set in TWO independent places and nothing requires them to match:
the DSI addressing instance (`most_link.c:430`) and the `tgt` byte inside the payload
(`most_link.c:429` -> `most_proto.c:8`).

On dynamic block reads (`$2C`): packing DIDs raises values-per-successful-transaction, NOT
success-rate-per-attempt. At 0/200 it multiplies zero and changes nothing, and it discards
the partial-success behaviour the scan rotation was built around. It is a second-order
optimisation that only pays once the v13 retry fix restores a non-zero success rate.
Two further constraints: `REQ_MAX` is 16 bytes (`most_link.c:45`), so a sub-01 define at
4 + 4k bytes fits at most 3 DIDs per call; and `0xF301` is already used by the Bootmod3
worker, which clears before defining, so two processes sharing it on ECU 0x12 would destroy
each other's definitions.
