# Passive reading from the vehicle bus — B58 / G-platform / A90

Scope: the vehicle bus only. Can the signals BoostDeck is missing be *received* rather than
*requested*? Head-unit software paths (CDS, MOST, SOME/IP) and UDS request technique are
other documents' subjects.

Written 2026-11-27. Every claim carries a source. Inferences are labelled `INFERENCE:`.

---

## 0. Answer first

**The missing signals are not broadcast anywhere on this car.** Three independent sources
derived from BMW's own signal database agree: on the F/G-series powertrain bus the DME
broadcasts only coolant temperature, engine oil temperature, engine (ambient/barometric)
air pressure, RPM, torque, pedal, fuel-volume counter, gear-select and a handful of state
nibbles. Intake air temperature, MAP/boost, lambda, oil pressure, rail pressure, ethanol %,
ignition timing, fuel trims, catalyst temperature, MAF and ATF temperature are **not on the
bus in any of them**. They exist only as diagnostic reads.

Of the eleven missing signals, exactly one is broadcast — barometric pressure. Two more we
already read by DID are broadcast too, which makes them free:

| Signal | Frame | Where | Rate measured |
| --- | --- | --- | --- |
| **Barometric / ambient pressure** | `0x3FB` byte 0 | PT-CAN, K-CAN | 0.7–1.4 Hz |
| Engine oil temperature (we already have it by DID) | `0x3F9` byte 5 | PT-CAN, K-CAN, K-CAN2 | 1.2–1.3 Hz |
| Coolant (we already have it) | `0x3F9` byte 4 | PT-CAN, K-CAN, K-CAN2 | 1.2–1.3 Hz |

Plus, free and currently unused: engine torque and torque-without-EGS-intervention, max
allowed RPM, idle-target RPM, engine/clutch/idle/warm-up state, fuel consumption in l/h,
brake pressure front and rear, four wheel angular speeds, yaw, both accelerations,
shift-advice and suggested gear. See §1.2.

**Whether our code can see raw CAN: almost certainly not.** The powertrain bus on the A90
is not on the OBD connector (§3.3), the G-platform head unit is not listed as a node on any
CAN bus (§3.2), and although the NBT Evo board carries a CAN transceiver it hangs off a
Renesas V850 I/O controller that reaches the QNX side only over SPI (§3.4).

**But the head unit does not need raw CAN, because something inside it already decodes that
bus and republishes it.** `bryanmishkin/supra-native-hud` reads engine RPM on this exact car
and head unit from **MOST DSI FBlock `05` instance `00`, function `0x0CD0`, provider device
`0x5000`** — as *"unsigned big-endian quarter RPM"*, which is CAN `0x0A5`'s own `×0.25`
encoding arriving over the ring (§3.5). Device `0x5000` is the head unit itself. So the head
unit holds a Vehicle function block carrying CAN broadcast signals in their CAN scaling,
`0x0500` is the DSI key that arms its notifications, and that block advertises **113
functions** on our car of which we have identified almost none. That — not a physical tap —
is where the broadcast set is most likely reachable from where our code already runs (§6).

---

## 1. Published CAN signal data for B58 / G-platform

### 1.1 The sources, and what each is worth

| Source | Chassis | Provenance | Weight |
| --- | --- | --- | --- |
| [`superwofy/E9X-M-CAN-Integration-Module` → `CAN messages/dbc files/FXX-BN2010.dbc`](https://github.com/superwofy/E9X-M-CAN-Integration-Module/blob/master/CAN%20messages/dbc%20files/FXX-BN2010.dbc) | F-series (BN2010/BN2020) | A DBC with **BMW's own signal mnemonics, transmitter node names and `CM_` comment strings** (`TEMP_EOI_DRV` → `"Oil_Temperature"`). 70 messages. Clearly transcribed from a BMW signal database, not guessed. | **Highest.** But curated for one project — it is not the whole bus. |
| [`dalathegreat/EV-CANlogs` → `BMW i3/BMW-i3-PT-CAN2.dbc`](https://github.com/dalathegreat/EV-CANlogs/blob/main/BMW%20i3/BMW-i3-PT-CAN2.dbc) | I01 (i3, BN2020) | 91 messages, same BMW mnemonics, with BMW's expanded comment text (`"temperature_engine-oil_drive"`). Independent of superwofy. | **High**, but an i3: its DME is an EDME and much of the file is EV-specific. |
| [`handmade0octopus/gauge.s-sorek.uk` → `definitions/1-Chassis/F-series-BN2020.json`](https://github.com/handmade0octopus/gauge.s-sorek.uk/blob/main/definitions/1-Chassis/F-series-BN2020.json) | F-series, labelled BN2020 | A working gauge product's receive definitions, with [a sourcing note](https://github.com/handmade0octopus/gauge.s-sorek.uk/blob/main/definitions/BMW-CHASSIS-NOTES.md) citing physical page numbers in the `MEVD17.2.X_F_series` Funktionsrahmen and an EGS/LP-CAN document, and cross-checked against the F11 traces below. | **High** for the fields it cites; it flags its own unsourced ones. |
| [`superwofy/.../Traces/F11 525d 2010 traces/`](https://github.com/superwofy/E9X-M-CAN-Integration-Module/tree/master/CAN%20messages/Traces/F11%20525d%202010%20traces) | F11 525d, 01/2011 | Three real captures — `F11 PTCAN.csv`, `F11 KCAN.csv`, `F11 KCAN2.csv`, 262 s / 161 s / 239 s. | **Ground truth for presence and rate**, on a diesel F-series. I decoded them myself; results in §1.3. |
| [`handmade0octopus/.../2-CAN-2007-up/MG1-B58.json`](https://github.com/handmade0octopus/gauge.s-sorek.uk/blob/main/definitions/2-CAN-2007-up/MG1-B58.json) | "BMW MG1 (B58 / S58, G-series)" | A **request** definition, not broadcast — but see §1.4, it is the most useful negative evidence in this document. | High. |
| [`rwense/A90-Supra-CANShiftLights`](https://github.com/rwense/A90-Supra-CANShiftLights) | **A90** | Working DIY hardware on this exact car. §2.1. | High for the one frame it uses. |
| [AiM InfoTech, *TOYOTA Supra from 2020*, rel. 1.00](https://support.aimshop.com/downloads/stockEcu/car/toyota/Toyota_Supra_ECU_100_eng.pdf) | **A90** | Commercial vendor's verified channel list and tap instructions. §2.2. | High. |
| [`ohgeeceee/beemuu` → `docs/validation/can-broadcast.md`](https://github.com/ohgeeceee/beemuu/blob/main/docs/validation/can-broadcast.md) | E46/E9x/E6x | Lists `0x0AA`, `0x1D0`, `0x545`, `0x0CE`, `0x130`, `0x316`. | **Do not use.** Those are E-series (BN2000) IDs, and the doc says of its own decoder: *"They have not been verified against a real car."* Different ID space from ours. |

### 1.2 The DME's broadcast set — PT-CAN, F/G-series

Bit positions are DBC-style: `start_bit|length@1+` means little-endian (Intel), unsigned,
bit numbered from byte 0 bit 0. `bit 40` = byte 5. Scale/offset as `(factor,offset)`.

**`0x0A5` `TORQ_CRSH_1`, transmitter `DME_DDE`** — [FXX-BN2010.dbc L116-121](https://github.com/superwofy/E9X-M-CAN-Integration-Module/blob/master/CAN%20messages/dbc%20files/FXX-BN2010.dbc)

| Signal | Bits | Scale | Unit |
| --- | --- | --- | --- |
| `AVL_RPM_ENG_CRSH` — engine speed | `40\|16@1+` (bytes 5–6 LE) | `(0.25, 0)` | rpm |
| `AVL_TORQ_CRSH` — actual torque | `16\|12@1+` | `(1, -2048)` | Nm |
| `AVL_TORQ_CRSH_DMEE` — torque w/o EGS intervention | `28\|12@1+` | `(1, -2048)` | Nm |
| `QU_AVL_RPM_ENG_CRSH` — qualifier | `56\|4@1+` | — | — |

Note the torque scaling disagrees between sources: the DBC says `(1, -2048)` with range
`[-1023.5|1023.5]`, which is internally inconsistent; `F-series-BN2020.json` uses
`(x & 0x0FFF)*0.5 - 1023.5`, and the F11 FlexRay table (§4.2) independently gives
`(0.5, -1023.5)`. **Use `0.5` per bit.** The DBC's factor is a transcription slip.

**`0x3F9` `DT_PT_2`, transmitter `DME_DDE`** — the important one

| Signal | Bits | Scale | Unit | DBC comment |
| --- | --- | --- | --- | --- |
| `ST_ENG_RUN_DRV` | `24\|2@1+` | — | — | engine running |
| `ST_SW_CLT_DRV` | `26\|2@1+` | — | — | clutch switch |
| `ST_IDLG_ENG_DRV` | `30\|2@1+` | — | — | idling |
| `TEMP_ENG_DRV` | `32\|8@1+` (byte 4) | `(1, -48)` `[-48..148]` | °C | `"Coolant_Temperature"` |
| `TEMP_EOI_DRV` | `40\|8@1+` (byte 5) | `(1, -48)` `[-48..170]` | °C | `"Oil_Temperature"` |
| `ST_GRSEL_DRV` | `48\|4@1+` | — | — | gear select |
| `RPM_ENG_MAX_ALW` | `56\|8@1+` (byte 7) | `(50, 0)` | rpm | max allowed RPM |

**`0x3FB` `DT_PT_1`, transmitter `DME_DDE`** — barometric pressure

| Signal | Bits | Scale | Unit | DBC comment |
| --- | --- | --- | --- | --- |
| `AIP_ENG_DRV` | `0\|8@1+` (byte 0) | `(2, 598)` `[600..1106]` | **hPa** | `"Engine_Air_Pressure"` |
| `TAR_RPM_IDLG_DRV` | `8\|8@1+` | `(5, 0)` | rpm | idle target |
| `ST_SW_WAUP_DRV` | `16\|2@1+` | — | — | warm-up state |
| `ST_CAT_HT` | `36\|2@1+` | — | — | `"Status_catalytic_heating"` — a 2-bit status, **not** a catalyst temperature |
| `TAR_RPM_IDLG_DRV_EXT` | `40\|8@1+` | `(10, 0)` | rpm | extended idle target |

`F-series-BN2020.json` expresses the same field as `0.002 × x + 0.598` bar, i.e. identical.

**`0x0F3` `DISP_RPM_PT`** — `DISP_RPM_ENG_CRSH` at `12|12@1+`, `(10, 0)` rpm; plus
`DISP_TARG_DRV` (suggested gear, `bit 24`, 4 bits) and `DISP_GSI_DRV` (shift advice,
`bit 28`, 2 bits). This is the *displayed* RPM the cluster uses — coarser than `0x0A5`.

**`0x0D9` `ANG_ACPD`** — `AVL_ANG_ACPD` at `16|12@1+`, `(0.025, 0)` %; virtual pedal at
`32|12@1+`, same scale; pedal gradient at `44|12@1+`, `(4, -8188)` %/s.

**`0x2C4`** — `Fuel Volume Counter`, bytes 0–1 LE, cumulative **microlitres**, `0xFFFF`
invalid. Not in the DBC; from `F-series-BN2020.json`, which cites `MEVD17.2.X_F_series`
pp. 1533–1534 and 5124–5125 and names the BMW signal `IJV_FU_ENG`. Converting to l/h needs
the rollover-and-interval state machine that file implements; the maths is
`delta_uL × 0.0036 / elapsed_s`.

**`0x253` `DISP_SW_DRDY_S`** — `DISP_S_ENG_TORQ` and `DISP_S_ENG_PWR`, byte 0 and byte 2,
`0..100 %` of maximum, with a 4-bit unit selector each. A free "% of power" gauge.

### 1.3 Presence and rate per bus — measured, not claimed

I decoded the three F11 captures directly. Frame counts over the capture window:

| Frame | PT-CAN | K-CAN | K-CAN2 |
| --- | --- | --- | --- |
| `0x0A5` RPM/torque | 12789 — **48.8 Hz** | 1612 — **10.0 Hz** | 11911 — **50.0 Hz** |
| `0x0D9` pedal | 9907 — 37.8 Hz | absent | 9885 — 41.5 Hz |
| `0x0F3` displayed RPM | 7445 — 28.4 Hz | absent | absent |
| `0x3F9` coolant + oil | 335 — **1.3 Hz** | 210 — **1.3 Hz** | 288 — **1.2 Hz** |
| `0x3FB` barometric | 172 — **0.7 Hz** | 226 — **1.4 Hz** | **absent** |
| `0x2C4` fuel counter | 2464 — 9.4 Hz | 323 — 2.0 Hz | absent |
| `0x3A7` drive mode | 49 — 0.2 Hz | absent | 242 — 1.0 Hz |
| `0x39A` EGS oil temp | **absent** | absent | absent |
| `0x3FD` EGS display | **absent** | absent | absent |

Two things follow. First, **the gateway forwards a filtered and rate-reduced subset**:
`0x0A5` drops from 48.8 Hz on PT-CAN to 10 Hz on K-CAN, and `0x2C4` from 9.4 Hz to 2 Hz.
Second, **`0x3F9` reaches all three buses** — so coolant and oil temperature are available
on a body bus, not only on PT-CAN. `0x3FB` reaches K-CAN but not K-CAN2.
`handmade0octopus` independently records the same gap: *"`0x2C4` is absent on K-CAN2 in the
examined F11 logs; use PT-CAN there"*, and *"Its K-CAN2 log has `0xA5` RPM but neither
`0xF3` indicated RPM nor `0x2C4` fuel consumption."*

Decoded values, as a sanity check on the scalings above (my own decode of the PT-CAN file):

- `0x3F9` sample `6D 16 82 36 87 89 0F 47` → coolant `0x87-48 = 87 °C`, oil `0x89-48 = 89 °C`,
  max RPM `0x47 × 50 = 3550`. Coolant held 87–90 °C and oil 89–93 °C across the capture.
  Raw `0x30` (= 0 °C) appears at the start of each file — **`raw 0x30` is the
  not-yet-available value, not a real 0 °C.** Reject it.
- `0x3FB` byte 0 = `0xC7` = 199 → `199×2+598 = 996 hPa`, constant across all three files and
  identical on PT-CAN and K-CAN. Plausible for a stationary car.
- `0x0A5` sample `BA F1 09 A8 80 38 0B F1` → `(0x0B38)×0.25 = 718 rpm`. Idle.
- `0x281` `(x & 0x0FFF) × 0.015` → 7.42–14.89 V on K-CAN, i.e. it catches the crank dip.
- `0x2CA` byte 0 `/2 − 40` = a rock-steady 11.0 °C; byte 1 `×0.5 − 40` wobbles 12–17 °C.
  `F-series-BN2020.json` calls byte 1 `Air Temp` and byte 0 `Ambient Temp ALT`.
  **INFERENCE: byte 0 is the filtered/displayed ambient and byte 1 is nearer the raw sensor.
  Neither is intake air temperature** — the CDS note in
  [iDriveDeck #130](https://github.com/inotbarnacle/iDriveDeck/issues/130) makes the same
  point about `sensors.temperatureExterior`.

Caveat on all of §1.3: **the F11 is a 525d — an N57 diesel with a DDE, on an F-series.**
The `DT_PT_1` / `DT_PT_2` / `TORQ_CRSH_1` frames are BMW platform messages shared by DME
and DDE (the DBC's transmitter node is literally `DME_DDE`), and §2.2 confirms the same set
on the A90. But the *rates* are this car's, and a byte that is "variant-dependent" on an
F11 may differ on a B58.

### 1.4 The strongest negative evidence: `MG1-B58.json`

[`definitions/2-CAN-2007-up/MG1-B58.json`](https://github.com/handmade0octopus/gauge.s-sorek.uk/blob/main/definitions/2-CAN-2007-up/MG1-B58.json)
is a UDS-over-CAN definition for *"BMW MG1 (B58 / S58, G-series)"*, 33 channels, which the
author says are *"Names + scaling verified against the tool's decoded export"*. Its file
header contains this:

> `skipIfExists: when bn2020 (passive PT-CAN) is loaded first, those DIDs are dropped from
> the request telegram (tighter pack).`

So the author built exactly the thing we want — a definition that prefers the passive bus
and falls back to requests — and then marked which channels the passive bus can supply.
**Only four carry `skipIfExists`: Engine Speed, Vehicle Speed, Throttle Position, Coolant
Temp.** Intake Air Temp (`0x581E`), MAP (`0x4A2D`), Lambda 1 (`0x582C`), Ambient Pressure
(`0x4201`), Target MAP, EGT (`0x582F`), Fuel Pressure (`0x5658`), Fuel Pressure Target,
Fuel Low Pressure (`0x58F3`), six per-cylinder ignition angles (`0x4A49`, `0x4A4A`,
`0x4A4C`–`0x4A4F`), Knock detected, Load, LTFT 1 (`0x4A85`), STFT 1 (`0x5807`), Mass
Airflow (`0x5818`), Wastegate Duty (`0x4651`), Oil Temp (`0x4402`) and MAP Sensor
(`0x4205`) are all request-only in his design.

That is a second, independent party with a working product reaching our conclusion. It is
also a cross-check on our own DID table: `0x4205`, `0x4201`, `0x4300`, `0x4402` and
`0x4A49` match [SIGNALS.md](../SIGNALS.md) exactly, while his IAT is `0x581E` (1 byte,
`×0.75 −48`) where we use `0x580F`, his lambda is `0x582C` (`×0.000244140625`) where we use
`0x5889`, and his rail pressure is `0x5658` (`×0.02 bar`) where we use `0x56D7` (`÷50 bar`
— the same 0.02). Those alternates are worth a try on the A90, but they belong to the UDS
agent's brief, not this one.

One cross-reference the UDS agent asked for, which I can corroborate from CAN-side evidence:
**BMW DMEs answer standard OBD-II PIDs as `$22` DIDs in the `0xF4xx` range.** Our own Zestek
disassembly found the dongle's ISO 15765-4 discovery matrix at VA `0x08018628`
([`docs/zestek/firmware_timing_v1.22_diff.md` §3](../zestek/firmware_timing_v1.22_diff.md)),
and three of its six records issue `UDS 03 22 F4 <pid>` — to `0x7DF`, `0x7E0` and
`0x18DB33F1`. The analysis labels it *"{11-bit, 29-bit} × {functional, physical} × {mode 01,
UDS `$22` with DID `0xF4<pid>`} — DIDs `0xF400`–`0xF4FF` being the ISO 14229 mirror of
OBD-II PIDs `0x00`–`0xFF`."* So `0xF40F` = IAT, `0xF40B` = MAP, `0xF410` = MAF,
`0xF433` = barometric. This is an independent commercial-firmware confirmation of the
iDrive 7 config finding, and it matters here for one reason: a `0xF4xx` read goes through
the same gateway and the same contention as any other `$22`, so **it is not a passive route
and does not change this document's conclusion.** Its value is that it may let one DID
request replace several where our BMW-specific DIDs are refused.

### 1.5 What I could not find

- **No DBC, signal table or frame documentation for G20, G29, G05 or G01 anywhere.**
  GitHub repository search returns nothing for `g80+can+bus`, `g82+can`, `s58+can+bus`,
  `bmw+can+dbc+g2x`, `supra+a90+dbc`, `supra+mk5+can` — all zero results. Code search for
  the BMW mnemonics `TEMP_EOI_DRV`, `AIP_ENG_DRV` and `AVL_RPM_ENG_CRSH` returns only the
  two DBCs in §1.1 plus SGBD text dumps. The G-platform has no published chassis DBC.
- **No AIM/MoTeC/Haltech file listing numeric G-platform CAN IDs.** AiM publishes channel
  *names* and wiring (§2.2) but no IDs; the
  [AiM ECU Protocols list](https://www.aim-sportline.com/aim-software-betas/ECUprots/ecudocu/ECUProtocolsUpdates.pdf)
  has `TOYOTA Supra Gen5` and `BMW F_Series` on bus `CAN`, and **no BMW G-series entry at
  all**. CANchecked's Supra preset is not public.
- **No public CANdevStudio or RaceChrono config for the A90.** The Autosport Labs thread
  *"A90/A91 Toyota Supra PT-CAN BUS Install"* (`forum.autosportlabs.com/viewtopic.php?t=6439`)
  is the one promising community source and **this session's egress proxy refuses that host**
  (HTTP 403, `connect_rejected`). Its title alone corroborates §2.2. Worth reading by hand.

---

## 2. What the A90 specifically broadcasts

### 2.1 `0x0A5` RPM — confirmed working on this car

[`rwense/A90-Supra-CANShiftLights`](https://github.com/rwense/A90-Supra-CANShiftLights),
`A90SupraShiftLight_RemoteXY_V1.2/A90SupraShiftLight_RemoteXY_V1.2.ino`:

- L85–86: `constexpr uint32_t RPM_CAN_ID = 0x0A5;` / `constexpr uint8_t RPM_DATA_OFFSET = 5;`
- L231: `TWAI_TIMING_CONFIG_500KBITS()` — **500 kbit/s**
- L232–235: a single acceptance filter, `acceptance_code = (RPM_CAN_ID << 21)`,
  `acceptance_mask = ~(0x7FF << 21)`, i.e. this ID only
- L287: `uint16_t rawValue = buf[RPM_DATA_OFFSET] | (buf[RPM_DATA_OFFSET + 1] << 8);`
- L291: `currentRPM = rawValue / 4;`
- **The file contains no `twai_transmit` call.** `grep -n "transmit" ` across both versions
  returns nothing. It is a pure receiver. (It is in `TWAI_MODE_NORMAL` rather than
  `TWAI_MODE_LISTEN_ONLY`, so it will still ACK frames — see §5.3.)

Byte 5–6 little-endian ÷ 4 at 500 kbit/s is bit-for-bit the DBC's
`AVL_RPM_ENG_CRSH : 40|16@1+ (0.25,0)`. **The A90 uses the BMW frame layout.** The version
history (`V1.0 - working`) says it runs on a car. Where it taps is not documented in the
repo; see §3.3.

### 2.2 AiM's A90 channel list — the best evidence of the whole set

[AiM InfoTech, *TOYOTA Supra from 2020*](https://support.aimshop.com/downloads/stockEcu/car/toyota/Toyota_Supra_ECU_100_eng.pdf)
documents two ways to read a 2020+ Supra and the channel list for each.

Protocol `TOYOTA / Supra Gen5 (RS3 Only)`, over *"Powertrain CAN twisted wires"* — 30
channels:

> RPM, Throttle, Gear Display, Speed, Wheel Speed RL, Wheel Speed RR, Wheel Speed FL,
> Wheel Speed FR, Long Acc, Lat Acc, Yaw Rate, Eng T, Oil T, Amb T, Brake P F, Brake P R,
> Steering Angle, Pedal Pos, Fuel Km, Battery Volt, Fuel used, Gbx Torque, Eng Torque,
> ABS Function, ASC Function, Brake Status, Fuel Raw ul, Indicator lights, Fuel lamp,
> Hi beam, Rpm MAX

Line that list up against `F-series-BN2020.json` and every single channel maps to a frame
in §1.2 or to its chassis siblings:

| AiM channel | Frame | AiM channel | Frame |
| --- | --- | --- | --- |
| RPM, Eng Torque, Gbx Torque | `0x0A5` | Steering Angle | `0x301` |
| Eng T, Oil T, Gear Display, Rpm MAX | `0x3F9` | Pedal Pos, Throttle | `0x0D9` |
| Amb T | `0x2CA` | Fuel Km, Fuel used, Fuel lamp | `0x330` |
| Brake P F, Brake P R, Brake Status | `0x0EF` | **Fuel Raw ul** | `0x2C4` |
| Speed | `0x1A1` | Battery Volt | `0x281` |
| Wheel Speed ×4 | `0x254` | Indicator lights | `0x1F6` |
| Long Acc / Lat Acc / Yaw Rate | `0x199` / `0x19A` / `0x19F` | Hi beam | `0x21A` |
| ABS Function, ASC Function | `0x173` | | |

A commercial vendor, verified on A90s, offers **exactly the BN2020 broadcast set and
nothing more**. "Fuel Raw ul" is `0x2C4`'s microlitre counter under a different name.

The negative is as informative: AiM's A90 list has **no boost, no MAP, no IAT, no lambda,
no oil pressure, no rail pressure, no ethanol, no ignition timing, no fuel trims, no
catalyst temperature, no MAF and no gearbox oil temperature.** AiM's *other* protocol on
this car, `OBD_II / CAN` on OBD pins 6 and 14, offers nine channels — `OBDII_RPM`,
`OBDII_SPD`, `OBDII_TPS`, `OBDII_PPS`, `OBDII_ECT`, `OBDII_IAT`, `OBDII_FuelLev`,
`OBDII_MAP`, `OBDII_MAF` — which are SAE J1979 PIDs, i.e. **requests**. AiM gets IAT, MAP
and MAF only by asking. So do we.

### 2.3 Why the Toyota badge changes nothing

The A90 is BMW-framed, not Toyota-framed. Besides §2.1, our own Zestek analysis makes the
point from the vendor's side: [`docs/zestek/firmware_timing.md:616`](../zestek/firmware_timing.md)
records that the dongle's Supra profile is **not** given the `0x551` filter, *"worth stating
explicitly because `0x551` is a well-known Toyota broadcast [ID]"* — the vendor deliberately
did not treat the Supra as a Toyota. Nothing in any source suggests Toyota-specific frames
on this car.

### 2.4 Gearbox / ATF temperature: a dead end on the bus

- `F-series-BN2020.json` has `Transmission Oil Temp` at `0x39A` byte 1, `(1, -40)` °C, and
  comments *"EGS variant; absent in the examined F11 captures."* I confirmed that: **`0x39A`
  appears in none of the three F11 traces.** `handmade0octopus` further notes the `0x39A`
  EGS temperature is *"supported by the later CAT catalogue, not established for every
  F-series module."*
- `0x3FD` `DT_DISP_GRDT` (transmitter `EGS_DKG_EME`) carries only gear-program and position
  display nibbles, no temperature — and is also absent from all three F11 traces.
- AiM's A90 list has no gearbox temperature channel.
- Our own SGBD work already found the same thing from the other direction:
  [iDriveDeck #130](https://github.com/inotbarnacle/iDriveDeck/issues/130) records that the
  claim `0x4650` returns gearbox fluid temperature was withdrawn, and *"No gearbox SGBD
  defines it."*

**Conclusion: ATF temperature is not broadcast and the `0x39A` mapping is not established
for any G-platform car. Do not build on it.**

---

## 3. Topology, and what the head unit can reach

### 3.1 G-platform buses

The closest BMW-official document is
[*ST1501 G12 Complete Vehicle*, §03 *Voltage Supply and Bus Systems*](https://ia600902.us.archive.org/26/items/BMWTechnicalTrainingDocuments/ST1501%20G12%20Complete%20Vehicle/03_G12%20Voltage%20Supply%20and%20Bus%20Systems_djvu.txt).
G12 is the first CLAR G-series car, so it is the right generation, but it is a 7 Series, not
a G29.

| Bus | Rate | Modules named |
| --- | --- | --- |
| PT-CAN | 500 kbit/s | DME, DME2, FLA, KOMBI, NVE |
| PT-CAN2 | 500 kbit/s | EGS, GWS, PCU |
| K-CAN2 | 500 kbit/s | FZD, HKFM, seat modules |
| K-CAN3 | 500 kbit/s | FLER, FLEL, RFK, PMA, SWW |
| K-CAN4 | 500 kbit/s | ASD, CON, IHKA, LEM, TCB |
| K-CAN5 | 500 kbit/s | FBD, NFC, WCA |
| **FlexRay** | **10 Mbit/s** | DSC, **DME (6-cyl)**, VTG, EPS, EARSV, EARSH, **BDC**, VDP, HSR, ACSM, SAS |
| Ethernet OABR | up to 2×100 Mbit/s | ACC, KAFAS, TRSVC, **HEADUNIT**, RSE, SAS, TCB |
| Ethernet 5-line | — | BDC, from the OBD2 interface |
| MOST | — | **HEADUNIT**, AMPT, RSE, high-end amplifier |
| D-CAN | 500 kbit/s | diagnosis via the OBD2 interface |

Two architectural facts that matter here:

1. **The central gateway (ZGM) is integrated in the Body Domain Controller (BDC)**, and
   bridges every bus. The BDC also terminates the OBD Ethernet.
2. **The DME is itself a gateway**, bridging PT-CAN and PT-CAN2.

EcuTek says the same about the A90's DME from the connector side, and adds a third channel:
*"the BMW ECU has three CAN channels: PT-CAN, PT-CAN2 and K-CAN5"*, at ECU connector
`A46*1B` — **PT-CAN pins 41/42, PT-CAN2 pins 35/36, K-CAN5 pins 33/34**
([B58 / A90 Supra RaceROM Supplement](https://ecutek.atlassian.net/wiki/spaces/SUPPORT/pages/382468112/B58%20A90%20Supra%20RaceROM%20Supplement)).

### 3.2 Is the head unit on a CAN bus?

**On G12, no.** The HEADUNIT appears in the G12 bus list twice — under MOST and under
Ethernet OABR — and in none of the five K-CAN lists or either PT-CAN list. The document is
internally inconsistent about MOST vs Ethernet for the head unit but consistent in not
putting it on CAN.

**On F-series, yes — the NBT does have a CAN pair.** The
[FXX NBT Retrofit Adapter schematic](https://www.bmwcustomretrofit.com/Manuals/FXX%20NBT%20Retrofit%20Adapter%20Brief%20Overview%20and%20Schematic%20Diagrams%20edition%202.pdf),
Table 3a, gives the NBT head-unit connector as **pin 9 = CAN LOW, pin 11 = CAN HIGH**, and
the text says the head unit connects to the *"K-CAN bus"* through the adapter. The same
table shows the OBD Ethernet landing on the head-unit connector directly — pin 29 `ETH_A`
(OBD 8), 31 `ETH_TX+` (OBD 12), 32 `ETH_TX−` (OBD 13), 37 `ETH_RX+` (OBD 3), 38 `ETH_RX−`
(OBD 11) — which is exactly why our unit answers on `169.254.199.99` through the OBD port.

Corroborating that the F-series head unit really is a CAN node: `FXX-BN2010.dbc` lists `HU`
as the **transmitter** of `0x2FB` `RQ_VSW`, `0x291` `CONF_UNITS`, `0x42F` `CONF_MDRV_2`,
`0x45B` `CONF_INT_AMB_LIGHT`, `0x3AE` `RQ_ACTVN_FN_PKG` and `0x34E` `NAV_SYS_INF`.

**I could not establish which it is on the A90.** No G29 or A90 head-unit pinout is
published that I could find, and the two generations disagree. It matters less than it first
appeared, because even on F-series that pair is a body bus and because §3.5 shows the head
unit already holds decoded bus signals — but a K-CAN pair at the head-unit connector would
be the cleanest possible tap point, so it is worth a continuity check behind the unit.

### 3.3 Where the OBD connector lands — and a real conflict in the evidence

Three sources say the A90's powertrain bus is **not** on the OBD connector:

1. **EcuTek**, of the A90's ECU: *"None are on the OBD port, so CAN sensors must be wired
   directly to one of these buses"* — tap near the ECU in the engine bay, or at the Front
   Electronic Module in the passenger footwell.
2. **AiM** offers the 30-channel Supra protocol only on the *"Powertrain CAN twisted
   wires"*, reachable at *"the `A46* 1B 54` connector on the ECU"* or at the BCM — CAN High
   is **yellow/white**, CAN Low **yellow/black**. On OBD pins 6/14 AiM offers only generic
   OBD-II.
3. **CANchecked**'s
   [Supra MK5 MFD32 installation instructions](https://www.canchecked.de/wp-content/uploads/Installation-instruction-Supra-MK5-1.pdf)
   tap the **junction box below the passenger footwell carpet, connector 8: pin 48 = CAN
   High (yellow/white), pin 47 = CAN Low (yellow/black)** — the same wire colours AiM names,
   at the location EcuTek names. Not the OBD port.

Against that, our own Zestek firmware analysis found that the dongle's Supra profile in
v1.22 **passively receives broadcast frame `0x130`** and gates all polling on it
([`docs/zestek/firmware_timing_v1.22_diff.md` §4](../zestek/firmware_timing_v1.22_diff.md)):

```
index 0: FilterType=2 (MASK),  RXFIFO0, ID1=0x7E0, ID2(mask)=0x7F0
index 1: FilterType=1 (DUAL),  RXFIFO0, ID1=0x130, ID2=0x130
```

with `StdFiltersNbr` raised from 1 to 2 for profile 14 specifically so that frame can
arrive, and the gate byte defaulting to 0 so that **the dongle transmits nothing until it
sees `0x130`**. The dongle is an OBD-port device. A vendor does not ship that unless
`0x130` arrives on pins 6/14.

Possible reconciliations, in order of my confidence:

- **INFERENCE (most likely):** the gateway forwards a *tiny* set of frames onto the
  OBD/D-CAN segment — terminal/ignition status and little else — while the powertrain and
  body traffic stays behind the gateway. `0x130` is the legacy BMW terminal-status frame;
  `F-series-BN2020.json` uses it for exactly that purpose and the F11 traces show it on
  K-CAN and K-CAN2 but **not** on PT-CAN. A one-frame ignition hint is cheap for a gateway
  to publish and useless for gauges.
- **INFERENCE (possible):** the A90's OBD connector carries a body-CAN segment with a
  wider forwarded set. If so `0x3F9` would be there, since it reaches all three buses on
  the F11. This would be the best possible outcome for us.
- **INFERENCE (possible):** the shift light in §2.1 is *not* an OBD-port device and taps the
  junction box like CANchecked does, in which case there is no conflict at all.

**This is one 60-second test with the hardware we already have.** Put a CAN interface on OBD
pins 6/14, engine running, and capture with no transmission at all. If `0x0A5` and `0x3F9`
appear, the passive route is open at the OBD port. If only `0x130` appears, or nothing, the
tap has to be the junction box. Nothing else in this document is worth acting on before that
answer exists. Note that the ENET and CAN pins are disjoint — our own
[A90.md](../A90.md) already establishes that BMW ENET is on 3/11/12/13 with 8 as activation
while a CAN tester uses 6 and 14 — so a splitter can carry a sniffer on 6/14 and the ENET
shell at the same time, which is how to run the capture and watch it over SSH.

### 3.4 The head unit's CAN hardware, and what CDS probably is

The [HAKSTUFF teardown of the NBT EVO HU (B211)](https://www.hakstuff.net/blog/teardown-the-bmw-harman-nbt-evo-hu-infotainment-unit)
identifies, on the Layer 1 PCB, an **NXP TJA1043T high-speed CAN transceiver** and a
**Renesas V850 (D70F3558AM1(A))** that *"handles vehicle I/O and talks to the application
processor, reportedly over SPI"*, alongside an **SMSC OS81060AM MOST25 INIC**, a Broadcom
BCM89200 BroadR-Reach switch, the **TI Jacinto 5 (DRA655)** and the **TI OMAP5432**
daughter board. Those last two are our `hu-jacinto` and `hu-omap`.

So the unit has CAN silicon — but it is two hops from our code: transceiver → V850 →
SPI → Jacinto → QNX. Raw frames would have to be exposed by the V850's firmware and by a
QNX resource manager, neither of which we have evidence of.

**INFERENCE, and §3.5 now makes it close to certain: CDS *is* this path's output.** CDS is in-process,
push-based, request-free, survives OBD contention, and carries eight engine-domain
properties — including `engine.temperature` returning `{"temperature":{"engine":105,"oil":111}}`
([iDriveDeck #130](https://github.com/inotbarnacle/iDriveDeck/issues/130)), which is
*precisely* `0x3F9` bytes 4 and 5 as a pair. The same issue records that oil *"reads 0 and
-48 intermittently, and -48 is an invalid-signal sentinel"* — `raw 0x00 → −48 °C` and
`raw 0x30 → 0 °C` are exactly the two not-available encodings I found at the start of every
F11 `0x3F9` sequence in §1.3. CDS's engine properties are the broadcast bus, already decoded
for us.

If that is right, two consequences:

- **CDS has no boost, IAT, lambda or pressures because the bus does not carry them.** No
  amount of property probing will find them. The 266-property sweep that tripped the HMI
  watchdog was never going to succeed for those four.
- **CDS is probably not complete for the broadcast set either.** `0x3FB`'s barometric
  pressure, `0x0A5`'s torque, `0x3F9`'s max-allowed RPM and `0x2C4`'s fuel counter are all
  on the same bus the head unit already decodes, and are plausible CDS properties we have
  not found names for. `cds.apiRegistry` does not enumerate, so the only route is guessing
  names — sliced across ticks, per that issue's warning.

### 3.5 The head unit's real reach: a MOST Vehicle block, and vlan73

Two findings from parallel work change the picture in §3.2–§3.4, and both point the same way.

**(a) MOST DSI FBlock `05.00` function `0x0CD0` is engine RPM.**
[`bryanmishkin/supra-native-hud`](https://github.com/bryanmishkin/supra-native-hud),
`COMPATIBILITY.md:13`, states its RPM contract as:

> `Factory EngineSpeed2, DSI/MOST Vehicle 05/00 function 0x0cd0, provider 0x5000,
> big-endian quarter RPM`

and `src/factory_rpm.hpp:7` adds *"Reference-car EngineSpeed2: unsigned big-endian quarter
RPM, not a CAN ID."* The decode in `src/factory_rpm.hpp` accepts a message only when
`m.src==0x5000 && m.fblock==5 && !m.inst && m.fkt==0xcd0 && m.op==kOpStatus && m.len==2`,
then `raw=(data[0]<<8)|data[1]`, rejects `raw>30800`, and returns `raw/4.0`. That car is an
`NBTevo_T24081I` A90 — our chassis and our head unit.

Four things follow, and they matter more than anything else in this document:

1. **It is `0x0A5`'s own encoding.** Quarter-RPM is `AVL_RPM_ENG_CRSH`'s `(0.25, 0)` scale
   (§1.2). The ceiling `30800/4 = 7700 rpm` is a B58 plausibility bound. Whatever sits
   behind `05.00` is republishing the PT-CAN broadcast value, not a re-measurement.
   **INFERENCE, strong: FBlock `05.00` is the head unit's own view of the vehicle bus** —
   the far end of the V850→SPI→QNX path in §3.4, and the same source CDS draws on.
2. **Provider `0x5000` is the head unit itself.** Our own ring dump
   ([A90.md](../A90.md)) records device `0x5000` as *"the head unit itself: owns ~22
   FBlocks"*. Nothing has to be asked of the gateway, so **nothing contends with the
   dongle.**
3. **This corrects [A90.md](../A90.md).** That file calls FBlock `0x05` instance `0x00`
   *"the head unit's tuner"* and says *"Nothing on it resembles engine data"* — on the
   evidence of 87 Gets whose two busiest functions answered `01 05 XX`/`02 05 XX`. But
   `0x0CD0` is one of the **113 functions** that block advertises, and it is engine speed.
   `COMPATIBILITY.md` names the block *Vehicle*. The tuner reading was wrong, or `05.00`
   hosts both, and either way **the richest block on the ring is the one we wrote off.**
4. **It also answers A90.md's open question about arming notifications.** A90.md records
   that `--listen` heard nothing and concludes *"a subscription has to be armed with a Set,
   so an unarmed listener hears nothing. Working out that payload is the open lead for a
   push channel."* The arming is not a MOST Set: `src/factory_rpm.cpp` registers the client,
   calls `setNotification` for each of `kClientSubscriptions`
   (`vendor/nbt/src/most/ids.hpp:54-56` — `kAttrDeviceId`, `kAttrCommCtrlMode`,
   `kAttrRegistry`, `kInfoMessage`, `kInfoChangeInstId`), and then sends
   **`kReqRegisterDevCtrls = 0x1`** with payload *"u32 client, u32 count, u16 keys[count]"*
   (`ids.hpp:26`) carrying the single key `0x0500`. That is the missing step.

One honest correction to how this was relayed to me: **it is not purely a push.** Alongside
the notification arming, `Feed::poll` in `src/factory_rpm.cpp` sends an explicit
`kOpGet` to `05.00/0x0CD0` **every 100 ms** and `decodeFactoryRpm` accepts the `kOpStatus`
reply. INFERENCE: notification alone was not sufficient or not trusted, so the author polls.
That is still request-free *with respect to the diagnostic gateway* — which is the property
we need — but it is a poll on the ring, and two DSI clients polling the same block at once is
untested (our [MOST.md](../MOST.md) already flags that).

**(b) The head unit reaches other modules over Ethernet, not only the diagnostic gateway.**
A parallel agent established that the A90's NBT Evo runs `someip_sddaemon` with config at
`/etc/someip/someip.conf` on the `vlan73` backbone, with the instrument cluster answering at
`160.48.199.96:30502` and `:30503`. `supra-native-hud` corroborates this independently:
`COMPATIBILITY.md:13` gives its cluster interface as `160.48.199.96:30502, vlan73`, and
`PASSIVE-CAPTURE-KIT.md` describes a QNX 6.5 ARMv7 **libpcap recorder** doing
*"Non-promiscuous capture on one explicitly selected interface"* filtered to *"hosts
160.48.199.96 or .97, TCP/UDP ports 30501–30503"* — so the unit has **BPF devices** and the
backbone can be sniffed from inside the head unit. (That document also says BPF availability
was *"not yet tested against this car's BPF device"* and lists it as *"an explicit remaining
car-side blocker"*, so treat BPF as unproven on our car.)

So I retract the framing that the head unit reaches the car only through the diagnostic
gateway. It has three vehicle-facing paths: MOST (ring FBlocks, including `05.00`), the
`vlan73` Ethernet backbone with live SOME/IP, and the diagnostic route. **What I did not find
is any evidence that engine data travels on vlan73.** The G12 bus list puts KOMBI on PT-CAN
and the SOME/IP services identified so far — `0xB006`/`0xB00E` `BMW.IC.Guidance`, the RIC
guidance/list contracts in `supra-native-hud`'s `CLUSTER-SOURCE-REVIEW.md` — are cluster
*drawing* services, not signal services. **INFERENCE: the cluster gets coolant, oil
temperature and RPM from PT-CAN directly, so vlan73 is unlikely to carry them.** A 15-second
SOME/IP capture while blipping the throttle would settle it cheaply, and the capture kit for
it already exists; but `05.00` is the better bet and costs less.

---

## 4. FlexRay

### 4.1 Is the B58 DME a FlexRay node?

Yes, on both F- and G-series.

- The G12 bus list puts **`DME (6-cyl)`** on FlexRay alongside DSC, EPS, BDC, ACSM and SAS.
  (The same document also lists the DME under PT-CAN in §2.9.1 and does not reconcile the
  two — but a DME on both is exactly what a PT-CAN/PT-CAN2 gateway module would be.)
- Our own DME fault-code table, built from the 340i DME SGBD
  ([`native/src/plugins/dme_descriptions.h:316,334-335`](../../native/src/plugins/dme_descriptions.h),
  sourced from [`gediz/bmw-unified-db`](https://github.com/gediz/bmw-unified-db) `dme8ff_r`),
  contains `0x201020 "FlexRay hardware: defective"` and
  `0xCDA054/0xCDA055 "FlexRay, message (status distribution longitudinal...): Alive check /
  checksum incorrect"`. **A B58 DME has FlexRay hardware and FlexRay message monitors.**
- The A90's own DME SGBD in `docs/sgbd/dme.json` has **zero** occurrences of "FlexRay", so
  that file neither confirms nor denies it for this car.

### 4.2 Is there anything on FlexRay we don't already have on CAN? No.

The one serious public BMW FlexRay decode is
[`damienmaguire/BMW-F11-EV-Conversion` → `Software/FlexRay/dbc/`](https://github.com/damienmaguire/BMW-F11-EV-Conversion/tree/master/Software/FlexRay/dbc)
— *"12 DDE slots, 90 signals"*, with `f11_flexray_dde_signals.csv` carrying a `confidence`
and an `evidence` column per signal. Decoding credited to "Fred". Reading that table, the
DDE's FlexRay content is the **same powertrain signals already on PT-CAN**, and the evidence
column says so explicitly:

| FlexRay slot | Signal | Scale | Evidence column says |
| --- | --- | --- | --- |
| `0x28` c1 | `EngineSpeed` | `(0.25, 0)` rpm | `obd1 + obd2: OBD PID 0x0C r 0.9998` — confidence `confirmed` |
| `0x28` c1 | `EngineTorque1` | `(0.5, -1023.5)` Nm | `ptcan1: equal to CAN 0x0A5 bits16..27` |
| `0x28` c1 | `AccelPedal` | `(0.025, 0)` % | `ptcan1: = CAN 0x0D9 bits16..27` |
| `0x28` c3 | `GearEngagedCode` | — | `ptcan1 drive vs EGS 0x3FD; = CAN 0x0DC` |
| `0xE6` | `CoolantTemp` | `(1, -48)` °C | `obd1: PID 0x05 r 0.9968, 89.5 % exact` — `confirmed` |
| `0xE6` | `Temp2_Candidate` | `(1, -48)` °C | `obd1: NOT coolant (lags...)` — confidence `candidate` |
| `0xE6` | `GearCode` | — | `= CAN 0x3F9` |
| `0xFB` L7 | `SupplyVoltage` | `(0.001, 0)` V | `obd2: PID 0x42 r 0.9961` — `confirmed` |
| `0x26` | `TurbineSpeed` | `(1, -2000)` rpm | `ptcan1: equal to EGS PT-CAN2 0x1AF d3` |
| `0xBE` | `DiagTransport_Raw` | — | `DDE answers UDS 22 F101 here` |

`0xE6` byte 5 (`Temp2_Candidate`) is the one field that might be new — it sits beside
coolant with the same `−48` offset and lags it, which is how oil temperature behaves. But
`0xE6` is also noted as `= CAN 0x3F9 d2`-aligned, so **INFERENCE: `0xE6` is `DT_PT_2`
mirrored onto FlexRay and `Temp2_Candidate` is `TEMP_EOI_DRV`, which we already have.**
No boost, IAT, lambda, oil pressure, rail pressure, timing, trims, MAF or catalyst
temperature appears anywhere in the 90 signals.

For the G-platform specifically, [`dynm/opendbc-bmw-flexray`](https://github.com/dynm/opendbc-bmw-flexray)
(branch `bmw-flexray`, archived 2025-10-26) has `opendbc/dbc/bmw_sp2018.dbc` — "SP2018" is
the G-series FlexRay schedule, and the companion
[`gericho/pico-flexray`](https://github.com/gericho/pico-flexray) README shows it running on
a **G30**. It has 29 slots, and they are chassis and ADAS: `acclerations` (slot 3),
`wheel_odo` (25), `maybe_brake_pressure` (27), `wheel_speed` (46), `steer_torque` (49),
`EPS_Angle` (51), `vehicle_speed` (55), `ACC` (72, node `SAS`), the rest named
`NEW_MSG_xx`. A grep of the whole file for `rpm|engine|temp|coolant|oil|pressure|lambda|
boost|throttle` returns one hit of substance — `engine_start` at slot 71, a 4-bit enum.
`opendbc/car/bmw/carstate.py` consumes only `vehicle_speed`, `EPS_Angle`, `NEW_MSG_38`,
`steer_torque` and `maybe_gear_switch`. **No G-platform FlexRay powertrain decode exists
publicly.**

### 4.3 Can anything short of dedicated hardware read FlexRay?

Not from software, and not cheaply from the head unit — but the hardware floor is now very
low. [`gericho/pico-flexray`](https://github.com/gericho/pico-flexray) is a Raspberry Pi
Pico bit-banging FlexRay in PIO at 100 MHz with a **TJA1082** transceiver (TLE9222 and
NCV7383 are pin-compatible). Its README states: *"For read-only FlexRay frame capture,
connect a single transceiver to the vehicle's bus, attach its BP/BM lines to the FlexRay
lines in your vehicle."* So read-only sniffing is a ~$10 part plus a Pico, and the USB
interface is panda-compatible.

Two cautions from the same project's
[write-up](https://github.com/gericho/pico-flexray/blob/main/web/blog_post.md):

- FlexRay is **TDMA**, not arbitrated. *"Any minute delay could destroy the entire network's
  synchronization."* Read-only is safe; anything that transmits is not.
- The author's first MITM attempt created a transceiver echo feedback loop and *"caused the
  instrument cluster to light up with dozens of fault codes."* On a car with FlexRay-based
  EPS, DSC and ACSM, do not transmit.

**Verdict: FlexRay is a dead end for this project.** It costs a dedicated interface, a
splice into a 10 Mbit/s safety-critical bus, and a per-slot decode effort that nobody has
done for the G-platform — and the one platform where the work *has* been done shows FlexRay
carrying the same signals as PT-CAN. Everything we would gain from it is already in `0x3F9`,
`0x3FB` and `0x0A5`.

---

## 5. Practical hardware paths

### 5.1 Where to tap on an A90

Three vendors, three descriptions of one place. Highest confidence first:

1. **Junction box under the passenger footwell carpet, connector 8** — CANchecked's A90
   instructions: *pin 48 = CAN High (yellow/white), pin 47 = CAN Low (yellow/black)*. The
   MFD32 harness repins the car's wires into a pass-through so the bus is not broken. Power
   from an ignition-switched fuse-tap in the fuse box above the junction box.
2. **Same wires, named by AiM**: *"Powertrain CAN twisted wires... CAN High is the
   Yellow/White wire, CAN Low is the Yellow/Black wire"*, accessible at *"the `A46* 1B 54`
   connector on the ECU or the BMC (Body Control Module)"*.
3. **ECU connector `A46*1B`**, per EcuTek: PT-CAN on pins 41/42, PT-CAN2 on 35/36, K-CAN5
   on 33/34. Engine bay, or the Front Electronic Module in the passenger footwell.

The Autosport Labs community thread *"A90/A91 Toyota Supra PT-CAN BUS Install"* almost
certainly documents the same tap with photos; I could not read it (§1.5).

### 5.2 Getting frames into the head unit

Nothing I found does this on a BMW. No GitHub repository search hit for
`idrive+can+bridge+bmw+headunit` or `bmw+nbt+can+bridge+esp32`. Every project in §1 and §5.1
feeds a *separate* display. So this part is design, not research — but the constraints are
known:

- **The HU's OBD-side interface `dm0` is firewalled** to TCP 22, 23, 80, 81, 851, 3804,
  6801, 6811, 8000, SMB and DHCP, per [A90.md](../A90.md) reading `/etc/pf_OBD_dm0.conf`.
  A CAN-to-Ethernet bridge that **connects to** one of those ports from outside, or that the
  plugin dials out to, fits inside that policy. An ESP32 with an Ethernet PHY on the OBD
  ENET pins (3/11/12/13 + 8) and a CAN transceiver spliced at the junction box is the
  shortest path: it sees PT-CAN at 500 kbit/s passively and speaks TCP to
  `169.254.199.99:8000`.
- **ENET and CAN pins are disjoint**, so that bridge and a dongle on 6/14 can coexist
  through a passive splitter — already proven on this car ([A90.md](../A90.md)).
- The unit has WLAN (a Marvell part, per the teardown) if Ethernet is inconvenient, though
  that is a bigger software problem.
- Framing: do not reimplement a decoder in the bridge. Ship raw `(id, dlc, data,
  timestamp)` and decode in the plugin, so the scalings in §1.2 live in one place next to
  the DID conversions in `gauge_core.c`.

### 5.3 One safety note on the receiver

`rwense/A90-Supra-CANShiftLights` uses `TWAI_MODE_NORMAL`, which still drives the ACK slot
even when the firmware never calls `twai_transmit`. On a bus we do not own, prefer
**`TWAI_MODE_LISTEN_ONLY`** (or the equivalent silent/monitor mode on whatever controller is
used): it never acknowledges and never sends an error frame, so a bit-timing mistake cannot
disturb the DME. The cost is that a wrong bit rate fails silently instead of noisily. The
F11 evidence and §2.1 both give 500 kbit/s, so there is nothing to discover.

---

## 6. The three leads worth pursuing, in order

### 1. Re-scan MOST FBlock `05.00` — the broadcast set is probably already in the head unit

§3.5 is the finding that matters. `0x0CD0` on `05.00`/device `0x5000` returns engine RPM in
CAN `0x0A5`'s own quarter-RPM encoding, from a provider that is the head unit itself, with no
gateway in the path. That block advertises **113 functions** on our car and we have
identified one of them. Everything in §1.2 is a candidate to be sitting in the other 112:
coolant and oil temperature from `0x3F9`, barometric pressure from `0x3FB`, torque and
max-allowed RPM, the fuel counter, gear, engine/warm-up state.

Concretely:

- Arm notifications the way `supra-native-hud` does, not the way
  [A90.md](../A90.md) tried: register the DSI client, `setNotification` for `kAttrDeviceId`,
  `kAttrCommCtrlMode`, `kAttrRegistry`, `kInfoMessage`, `kInfoChangeInstId`, then
  `kReqRegisterDevCtrls` (`0x1`) with key `0x0500`. A90.md's conclusion that *"there is no
  passive push"* was reached without that step.
- Then sweep `05.00` with `kOpGet` across all 113 FktIDs and classify replies by shape
  rather than by expecting a name: a 2-byte big-endian value tracking `0x0CD0÷4` is a
  derived RPM; a 1-byte value near `raw−48` of a known coolant reading is `TEMP_ENG_DRV`;
  a 1-byte value a few counts higher and lagging is `TEMP_EOI_DRV`; a 1-byte value near
  `(1013−598)/2 = 207` is `AIP_ENG_DRV`. §1.2 gives the expected magnitude for every one.
  Our existing `--mfn` and `--ring` tooling already does the sending; what it lacked was a
  reason to look at `05.00` and the arming payload.
- Do it with the dongle **fitted**. If the values hold, this single lead replaces most of
  the DID scan and the contention problem goes away rather than being mitigated.
- One caution from [MOST.md](../MOST.md): two DSI clients on the ring at once is untested on
  a car, and `supra-native-hud` holds a 100 ms poll on this exact block. Do not run both.

### 2. Sniff OBD pins 6/14 passively, engine running

§3.3 contains a straight contradiction: EcuTek, AiM and CANchecked all say the A90's
powertrain bus is not on the OBD connector, while the Zestek firmware we disassembled filters
for broadcast `0x130` on a dongle that plugs into it. One capture settles it. Listen-only
mode, 500 kbit/s, no transmission, ENET on a splitter so the shell stays up. Look for
`0x0A5` (~50 Hz), `0x3F9` (~1.3 Hz), `0x3FB`, `0x130`, `0x12F`. If `0x3F9` and `0x3FB` are
there, a $10 interface at the connector we already use gets us barometric pressure and a
second oil-temperature source with no gateway, no session and no arbitration — and it also
tells us whether the shift-light project in §2.1 taps there or at the junction box. While
behind the trim, check continuity for a CAN pair at the head-unit connector (§3.2).

### 3. Barometric pressure from `0x3FB`, however it arrives

`AIP_ENG_DRV`, `0x3FB` byte 0, `hPa = raw × 2 + 598`, is the only genuinely missing signal
that is broadcast anywhere. BMW's own comment string names it `"Engine_Air_Pressure"`, and I
verified it myself against a real capture — `0xC7 → 996 hPa`, identical across three files
and two buses. It is on PT-CAN and K-CAN at 0.7–1.4 Hz and absent from K-CAN2.

Its real value is not a new gauge but a **cheaper boost gauge**: it replaces DID `0x4201`,
taking boost from two reads to one and halving the per-sample contention that the dongle
makes fatal. Chase it in this order — a `05.00` function (lead 1), then a CDS property name,
then OBD pin 6/14 (lead 2), then a junction-box tap (§5.1) — stopping at the first that
works.

### Honourable mention: the rest of the broadcast set, free of charge

Whichever path opens, these come with it and we use none of them today: engine torque and
torque-without-EGS-intervention (`0x0A5`), engine power and torque as % of maximum (`0x253`),
max allowed RPM (`0x3F9` byte 7 × 50 — a direct read of tune-imposed or protection-imposed
limiting), idle target (`0x3FB`), engine/clutch/idle/warm-up state nibbles, shift advice and
suggested gear (`0x0F3`), fuel consumption in l/h (`0x2C4`), front and rear brake pressure in
bar (`0x0EF`), four wheel angular speeds in rad/s (`0x254`), yaw rate (`0x19F`) and both
accelerations (`0x199`, `0x19A`). For a time-attack car the brake pressures, the wheel speeds
and max-allowed RPM are arguably worth more than the pressures we have been chasing.

### And the thing not to do

**Stop looking for intake air temperature, MAP/boost, lambda, oil pressure, rail pressure,
ethanol %, ignition timing, fuel trims, catalyst temperature, MAF and ATF temperature on any
bus.** Four independent sources — a BMW-derived F-series DBC, a BMW-derived i3 DBC, a
shipping gauge product's own explicit passive-versus-request split, and AiM's verified A90
channel list — agree they are not broadcast. They are diagnostic reads or nothing. The
`0xF4xx` PID-mirror DIDs in §1.4 are still requests and still contend. For those eleven
signals the work that matters is making the request path survive the dongle, not finding a
frame that does not exist.
