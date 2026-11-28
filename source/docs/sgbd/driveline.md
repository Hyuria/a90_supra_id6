# Gearbox and chassis diagnostic vocabulary — BMW/ZF SGBD extraction

Target: 2020 Toyota GR Supra (A90 / J29), ZF 8HP automatic, B58, NBT Evo ID6.
Source: `C:\EC-APPS\ISTA\Ecu` (1637 entries, 1243 `.prg`). Offline only; nothing here was tried on the car.
Machine-readable companion: `driveline.json`.

## Read this first

**The A90 is not an ISTA-supported vehicle.** No SGBD in that folder names the A90, J29 or DB platform, and no SGBD
examined contains a BMW series code at all. So **no file here can be confirmed as the A90 variant.** Everything below
is from the closest G-series equivalent and is a **proxy**. Where a field is written `-` the SGBD states nothing and
nothing has been substituted.

Conversion, for every entry: `physical = raw * MUL / DIV + ADD`. The exception is datatype `motorola float`, where the
payload is already an IEEE float in big-endian order and MUL/DIV/ADD are 1/1/0.

## Method

EDIABAS `.prg` files were XOR-decoded with key `0xF7`, then the PRG **table section** was parsed directly: an 80-byte
directory entry per table (`name[64]`, uint32 data offset, uint32 reserved, uint32 columns, uint32 rows) pointing at
NUL-separated rows.

| Table | Columns | Holds |
|---|---|---|
| `SG_FUNKTIONEN` | 16: ARG, ID, RESULTNAME, INFO, EINHEIT, LABEL, L/H, DATENTYP, NAME, MUL, DIV, ADD, SG_ADR, SERVICE, ARG_TABELLE, RES_TABELLE | one row per diagnostic function; `ID` is the DataIdentifier, `SERVICE` the UDS service |
| `RES_<DID>_D` / `_R` | 10: RESULTNAME, EINHEIT, L/H, DATENTYP, MASKE, NAME, MUL, DIV, ADD, INFO | per-result breakdown of a multi-value DID |
| `TAB_*`, `UWB_*`, `BF_*` | WERT, TEXT | enum texts, bit masks, and the invalid-value sentinels |

A note relayed mid-task from the DME agent describes the same nine-field row shape; this extraction found the same
structure independently and parsed it one level up, so the table **names** and column headers are recovered too.

**`tools/decode_sgbd.py` must not be used to read scalings.** Its `PRINTABLE` regex requires runs of 4+ characters, so
`1.0`, `0.0`, `32.0`, `high`, `0x0F` and every empty field are dropped or misaligned, and MUL/DIV/ADD come back
silently blank. It was used here only for the XOR and for the two controls. All scalings were read from raw decoded
bytes split on NUL, preserving empty fields.

## Controls

| Control | Result | Evidence |
|---|---|---|
| (a) readable-string count rises from a handful to thousands | **PASS** | `gszfbce` 2 → 60354, `gszfb1` 2 → 46164, `gsb231` 2 → 37842, `dsc_g20` 2 → 24279, `dsc_g11` 2 → 29494, `dsc_g30n` 2 → 24924, `eps_g01` 2 → 14930, `dme8ff_l` 2 → 153314. The only small group — `gs832/836/851/855/870` at ~1500 — are 70–80 KB files, so proportionate, not a failure. |
| (b) German terms findable in the relevant files | **PASS** | `GETRIEBE\|RADDREHZAHL\|GIERRATE\|QUERBESCHL\|LENKWINKEL\|BREMSDRUCK\|OELTEMPERATUR\|WANDLER\|KUPPLUNG` → 626 hits in `gszfbce`, 344 in `gszfb1`, 245 in `dsc_g11`, 113 in `dsc_g20`, 30 in `eps_g01`. Whole strings read back, e.g. `ECU:Getriebesteuergerät 8HP TÜ 2018`. |
| (c) structural self-check (self-imposed) | **PASS** | Every `SG_FUNKTIONEN` row read back exactly 16 fields against the 16-column header, with valid UDS services (0x22/0x2E/0x2F/0x31) and well-formed 4-hex-digit IDs. Every `RES_TABELLE` name referenced resolved in the directory. The `0xDAxx` set returned identical names and identical MUL/DIV/ADD from three independently authored gearbox SGBDs; `0xDBE4`/`0xDBE5` likewise from six DSC SGBDs. |

**The negatives in this report are findings, not instrument failures.** No yaw/lateral/longitudinal DID in `dsc_g20`,
and no live clutch or converter temperature in `gszfbce`, were produced by a decoder that passed all three controls on
those same files — and in `dsc_g20` the same grep *did* find those quantities in fault text. Per the decoder's own
docstring, a missing DID means "not written down", never "does not exist".

## 1. Gearbox variant: `gszfbce.prg`

```
ECU:Getriebesteuergerät 8HP TÜ 2018
ORIGIN:BMW EA-511 Burger
REVISION:20.001
AUTHOR:ZF-FRIEDRICHSHAFEN-AG EA-511 Blahnik
```

(`TÜ 2018` = *Technische Überarbeitung 2018*, the 2018 technical update.)

Why:

- Its own header names the 8HP family and dates the variant to the 2018 update — the generation in production for
  2019–2020 G-series cars, the A90's model years.
- Newest of the ZF candidates by revision: 20.001, against 11.000 (`gszfb1`) and 9.003 (`gszfbhy1`).
- Authored by ZF Friedrichshafen; string table credits `ZF Friedrichshafen AG`.
- Its `UWB_TAB_KRAFTSCHLUSS` enum names 8HP hardware outright:
  `schlupfendes Schaltelement (8HP/8P: Bremse B) vorwärts`.
- Richest vocabulary by a wide margin: 366 `SG_FUNKTIONEN` entries / 306 tables / 4732 resolved results, against
  147/238/3527 (`gszfb1`) and 196/233/3452 (`gsb231`).

Rejected, with the header that rules each out:

| File | Header | Why not |
|---|---|---|
| `gszfb1.prg` | `Getriebesteuergerät 8HPxx`, rev 11.000 | generic/earlier 8HP; defines none of the `0x6xxx` internals, and its `0x6000` row has no unit, datatype or scaling |
| `gszfbhy1.prg` | `Getriebesteuergerät 8P75H Gen3 Hybrid` | hybrid transmission, wrong hardware |
| `gsb231.prg` | `Elektronische Getriebesteuerung Elektrische-Schaltung`, rev 23.000 | earlier 8HP-with-e-shifter; useful only as a third cross-check on the `0xDAxx` set |
| `gs8600`–`gs8604` | `Getriebesteuerung GS8.60.x fuer E38, E39, E46, E85` | 1990s/2000s 5-speeds. They decode cleanly but contain **zero** DataIdentifiers (pre-UDS). The `gs8*` naming is a red herring — not the 8HP family. |
| `gsaw01`, `gsaw02fh` | `Automatikgetriebe 6/8-Gang Front/Quer`, `8-Gang-Wandlerautomatikgetriebe mit E-Schaltung` | Aisin-Warner; wrong supplier |
| `gsge01qw`, `gsma02qz` | `7-Gang-Doppelkupplungsgetriebe mit E-Schaltung`, `Doppelkupplungsgetriebe` | dual-clutch, wrong type |
| `gsd_f90.prg` | `Geregeltes Sperrdifferential` | F90 M5 active differential, not a gearbox |
| `gs1912.prg` | `6L45 Transmission controller GS19.12 for E83, E87, E9x` | GM 6-speed |
| `gsf21a.prg` | `EGS_AISIN_AW` | wrong supplier |

## 2. Gearbox DataIdentifier map

All UDS service `0x22` (ReadDataByIdentifier) unless noted. Source `gszfbce.prg`.

### ATF / oil temperature — the headline channel

| DID | German (verbatim) | English reading | Result | Unit | Type | Scaling | Sentinel |
|---|---|---|---|---|---|---|---|
| `0x6000` | `GETRIEBEOELTEMPERATUR` | transmission oil (ATF) temperature | `STAT_GETRIEBEOELTEMPERATUR_WERT` | °C | unsigned char | `raw * 1.0 / 1.0 + (-40.0)` | none written |
| `0xD9D0` | `Sensorwerte vom Getriebe` → `Öltemperatursensor` | sensor values from the gearbox → oil temperature sensor | `STAT_OEL_TEMP_WERT` | °C | unsigned char | `raw * 1.0 / 1.0 + (-40.0)` | none written |
| `0xD9D0` | `EGS-Temperatursensor` | gearbox-ECU temperature sensor | `STAT_EGS_TEMP_WERT` | °C | unsigned char | `raw * 1.0 / 1.0 + (-40.0)` | none written |

`0xD9D0` is the **best single request on the gearbox**: ATF temperature, ECU temperature and both shaft speeds in one read.

### Shaft speeds

| DID | German (verbatim) | English reading | Result | Unit | Type | Scaling |
|---|---|---|---|---|---|---|
| `0xDA2A` | `Getriebeeingangsdrehzahl der ersten Welle Bereich von 0 [1/min] bis 10000 [1/min]` | gearbox input speed, first shaft, range 0–10000 rpm | `STAT_EINGANGSDREHZAHL_WERT` | 1/min | signed int | `raw * 1.0 / 1.0 + 0.0` |
| `0xDA2A` | `Getriebeausgangsdrehzahl Bereich von 0 [1/min] bis 10000 [1/min]` | gearbox output speed, range 0–10000 rpm | `STAT_AUSGANGSDREHZAHL_WERT` | 1/min | signed int | `raw * 1.0 / 1.0 + 0.0` |
| `0xD9D0` | `Eingangsdrehzahlsensor` | input (turbine) shaft speed sensor | `STAT_EINGANGSDREHZAHL_WERT` | 1/min | unsigned int | `raw * 32.0 / 1.0 + 0.0` |
| `0xD9D0` | `Ausgangsdrehzahlsensor` | output shaft speed sensor | `STAT_AUSGANGSDREHZAHL_WERT` | 1/min | unsigned int | `raw * 32.0 / 1.0 + 0.0` |
| `0x6009` | `TURBINENDREHZAHL` | turbine speed | `STAT_TURBINENDREHZAHL_WERT` | 1/min | unsigned char | `raw * 32.0 / 1.0 + 0.0` |
| `0x6008` | `ABTRIEBSDREHZAHL` | output (driveline) speed | `STAT_ABTRIEBSDREHZAHL_WERT` | 1/min | unsigned char | `raw * 32.0 / 1.0 + 0.0` |

⚠️ **Same result names, 32× apart** — see the divergent-scaling section below.

### Selected gear

| DID | German (verbatim) | English reading | Result | Encoding | Sentinel |
|---|---|---|---|---|---|
| `0xDA2E` | `Aktuell eingelegter Gang` / `Eingelegter Gang im Getriebe: P, R, N, 0-8` | gear currently engaged | `STAT_ISTGANG` | `TAB_ISTGANG`: 0x00 P, 0x01 R, 0x02 N, 0x03–0x09 gears 1–7, **0x10 gear 8** | `0xFF` = `ungültiger Wert` |
| `0xDA2E` | `Eingelegte Fahrstufe: P, R, N, D, M` | selected range | `STAT_FAHRSTUFE` | `TAB_FAHRSTUFE`: 0x00 P, 0x01 R, 0x02 N, 0x03 `D - dauer`, 0x04 `M - manuelle Schaltgasse` | `0xFF` |
| `0x600C` | `AKTUELLER_GANG` | current gear (ZF-internal coding) | `STAT_AKTUELLER_GANG` | `UWB_TAB_600C`: 0x01–0x08 gears 1–8, **0xFF = `Rückwärtsgang`** | `0xFE` = `ungültig` |
| `0x602E` | `Anzeige von Ist und Zielgang` | display of actual and target gear | `STAT_TAB_ISTGANG` (mask `0x0F`), `STAT_TAB_ZIELGANG` (mask `0xF0`) | low nibble 0x00 R … 0x08 gear 8, `0x0A` `kein Gang`; high nibble ×16 | `0x0F` / `0xF0` = `undefiniert` |

`0x602E` is what a shift-light or gear-target display wants. Note the three encodings disagree — see below.

### Torque converter

| DID | German (verbatim) | English reading | Result | Encoding | Sentinel |
|---|---|---|---|---|---|
| `0xDA22` | `Status der Wandlerkupplung  Siehe Tabelle TAB_WANDLERKUPPLUNG` | torque-converter lock-up clutch state | `STAT_WANDLERKUPPLUNG` (signed int) | `0x0000` `geöffnet` (open) · `0x0001/0x0002` `geregelt low/high` (slip-controlled) · `0x0003/0x0004` `geschlossen low/high` (locked) · `0x0008` `Übergang nach auf` · `0x0009/0x000A` `Übergang nach geregelt low/high` · `0x000B/0x000C` `Übergang nach zu low/high` | `0xFFFF` = `Signal ungültig` |
| `0x6030` | `Kraftschlussinformation und Drehrichtungsinformation` | power-flow and rotation-direction info | `STAT_KRAFTSCHLUSSINFO` (mask `0x0F`), `STAT_DREHRICHTUNG_ABTRIEB` (`0x20`), `STAT_DREHRICHTUNG_TURBINE` (`0x40`) | `UWB_TAB_KRAFTSCHLUSS`: 0x00 no power flow, 0x02 forward, 0x04 reverse, 0x05/0x06 `schlupfendes Schaltelement (8HP/8P: Bremse B)` | `0x0F` = `undefiniert` |

### Clutch temperature — only this, and it is not live

| DID | German (verbatim) | English reading | Result | Encoding | Sentinel |
|---|---|---|---|---|---|
| `0x6210` | `Ausgabe der Kupplung, welche den KFCx_CLUTCHOVERHEAT erzeugt hat und der zugehörigen Temperatur` | reports which clutch raised the CLUTCHOVERHEAT fault, and that clutch's temperature | `STAT_KUPPLUNG_BIT0_2` (mask `0x07`) | `TAB_UWB_6210_KUPPLUNG`: 0x00 `Default (keine Kupplung über Schwelle)`, 0x01–0x06 clutches A–F, 0x07 `WK/K0` | `0xFF` = `Wert ungültig` |
| `0x6210` | `Bit 3-7: Temperatur der Kupplung, welche den Eintrag erzeugt hat` | bits 3–7: temperature of that clutch | `STAT_TEMPERATUR_BIT3_7` (mask `0xF8`) | `TAB_UWB_6210_TEMPERATUR`, **16 °C bands**: 0x00 = 0 °C, 0x08 = 16 °C, 0x28 = 80 °C, 0x40 = 128 °C, … 0xF8 = 496 °C | `0xFF` = `Wert ungültig` |

This only populates when a clutch crosses the overheat threshold, and resolves to 16 °C. It is **not** a live
per-clutch temperature channel. See *What has no source*.

### Vehicle-state channels the gearbox ECU also serves

| DID | German (verbatim) | English reading | Result | Unit | Scaling |
|---|---|---|---|---|---|
| `0xDA1C` | `Fahrzeuggeschwindigkeit M-Fahrzeug: Bereich von -305 [km/h] bis 305 [km/h]` | road speed (M-vehicle signal) | `STAT_GESCHWINDIGKEIT_WERT` (signed int) | km/h | `raw * 1.0 / 16.0 + 0.0` |
| `0xDA1D` | `Radgeschwindigkeit vorne links M-Fahrzeug: Bereich von -512 [rad/s] bis 512 [rad/s]` (and VR / HL / HR) | all four wheel speeds | `STAT_RADGESCHWINDIGKEIT_VL/VR/HL/HR_WERT` (unsigned int) | rad/s | `raw * 1.0 / 64.0 + (-512.0)` |
| `0x6021`–`0x6024` | `Raddrehzahl vorne links` / `vorne rechts` / `hinten links` / `hinten rechts` | FL / FR / RL / RR wheel speed | `STAT_Raddrehzahl_*_WERT` (unsigned char) | rad/s | `raw * 1.0 / 1.0 + (-40.0)` |
| `0xDA34` | `Die über CAN von der Motorsteuerung empfangenen Motordrehzahl (Ist_Drehzahl_Motor_Kurbelwelle). Bereich von 0 [U/min] bis 12000 [U/min]` | engine speed received over CAN from the DME | `STAT_BUS_IN_MOTORDREHZAHL_WERT` (unsigned int) | U/min | `raw * 1.0 / 1.0 + 0.0` |
| `0x600A` | `MOTORDREHZAHL` | engine speed, ZF-internal | `STAT_MOTORDREHZAHL_WERT` (unsigned char) | 1/min | `raw * 32.0 / 1.0 + 0.0` |
| `0x6007` | `Fahrpedalwinkel` | accelerator pedal angle | `STAT_FAHRPEDALWINKEL_WERT` (unsigned char) | % | `raw * 39.21 / 100.0 + 0.0` |
| `0xDA2C` | `Fahrpedalwert (von 0% bis 100%)` | accelerator pedal value | `STAT_FAHRPEDAL_WERT` (signed int) | % | `raw * 1.0 / 1.0 + 0.0` |
| `0xDA28` | `0 = Bremslichtschalter nicht betätigt 1 = Bremslichtschalter betätigt` | brake light switch | `STAT_BREMSLICHTSCHALTER_EIN` | 0/1 | enum |
| `0x63EE` | `Fahrgeschwindigkeit` | road speed | `STAT_Fahrgeschwindigkeit_WERT` (unsigned int) | **`-` — no unit stated** | `raw * 1.0 / 16.0 + 0.0` |
| `0x65DF` | `Heißabschaltung:_Substrattemperatur_(LM71)` | hot-shutdown protection: substrate temperature | `STAT_UEBERHITZUNGSSCHUTZ_LM71_WERT` | °C | `raw * 1.0 / 1.0 + (-40.0)` |

Four wheel speeds *and* road speed from the gearbox ECU alone is worth noting: for a time-attack logger it may be
cheaper to poll one ECU than two. `0xDA1C`, `0xDA1D`, `0xDA22`, `0xDA2E` and `0xDA34` are identical in name and
scaling across `gszfbce`, `gszfb1` and `gsb231` — the generation-independent BMW-standard set, and the safest bet on
an unsupported car.

## 3. Chassis variant

**Primary: `dsc_g20.prg`** — the G20 3-series is the closest G-series relative of the A90 by platform generation and
model year.

**Secondary: `dsc_g11.prg`**, and this matters. `dsc_g20` and `dsc_g30n` define **no DataIdentifier at all** for yaw
rate, lateral acceleration, longitudinal acceleration or steering angle. In `dsc_g20` those quantities appear only
inside fault-memory text, e.g.:

```
DOBD - VIP - QDM-SBS - Gierratensensor Modellfehler Sensor 1
DOBD - VIP - QDM-SBS - Querbeschleunigungssensor Signalqualitaet Sensor 1
Botschaft(Querbeschleunigung Schwerpunkt, ID: ACLNY_MASSCNTR) fehlt
Botschaft(Ist Lenkwinkel Vorderachse, ID: AVL_STEA_FTAX) fehlt
```

The sensors plainly exist and the ECU monitors them; the *read* is not written down. `dsc_g11` (G11/G12 7-series) does
define them, so the inertial channels below are a **second-order proxy: the right generation of signal, from the wrong
car.** Whether a G20/G29-generation DSC answers `0xDBD9`, `0xDBDA` or `0xDBDB` is **untested** and must not be assumed.

Also checked: `dsc_g30n`, `dsc_01`, `dsc_10`, `dsc_25` — all have `0xDBE4` and `0xDBE5`, none has yaw/lateral/
longitudinal. `dsc_60`, `dsc_60pp`, `dsc_85`, `dsc_87` are older job-based SGBDs with no `SG_FUNKTIONEN` table; what
they expose (`LENKWINKEL_DSC_ABGLEICHEN`, `QUERBESCHLEUNIGUNG_DSC_ABGLEICHEN`, …) are sensor-**calibration** routines,
not measurement reads.

## 4. Chassis DataIdentifier map

### `0xDBE4` — the best chassis read there is (from `dsc_g20`)

`GESCHWINDIGKEIT_RAD` / `Auslesen Raddrehzahlfühler` — "read the wheel speed sensors". One `0x22` request returns
four wheel speeds, road speed, five direction flags and four per-sensor quality figures.

| Result | German (verbatim) | English reading | Unit | Type | Scaling |
|---|---|---|---|---|---|
| `STAT_GESCHWINDIGKEIT_RAD_VL_WERT` | `Radgeschwindigkeit vorne links` | front-left wheel speed | km/h | signed int | `raw * 1.0 / 100.0 + 0.0` |
| `STAT_GESCHWINDIGKEIT_RAD_VR_WERT` | `Radgeschwindigkeit vorne rechts` | front-right wheel speed | km/h | signed int | `raw * 1.0 / 100.0 + 0.0` |
| `STAT_GESCHWINDIGKEIT_RAD_HL_WERT` | `Radgeschwindigkeit hinten links` | rear-left wheel speed | km/h | signed int | `raw * 1.0 / 100.0 + 0.0` |
| `STAT_GESCHWINDIGKEIT_RAD_HR_WERT` | `Radgeschwindigkeit hinten rechts` | rear-right wheel speed | km/h | signed int | `raw * 1.0 / 100.0 + 0.0` |
| `STAT_GESCHWINDIGKEIT_FZG_WERT` | `Fahrzeuggeschwindigkeit` | vehicle road speed | km/h | signed int | `raw * 1.0 / 100.0 + 0.0` |
| `STAT_DREHRICHTUNG_VL/VR/HL/HR` | `Raddrehrichtung vorne links` etc. | per-wheel rotation direction | enum | unsigned char | `TAB_DREHRICHTUNG`: 0x00 `Stand`, 0x01 `Vorwaerts`, 0x02 `Rueckwaerts` — sentinel `0x03` `nicht definiert` |
| `STAT_DREHRICHTUNG_REF` | `Fahrrichtung` | vehicle travel direction | enum | unsigned char | same table |
| `STAT_SIGNALQUALITAET_VL_WERT` … `_HR_WERT` | `Signalqualität vorne links x < 10 % = kein Signal;  10 % <= x <= 50 % schwaches Signal;  x > 50 % Signal in Ordnung` | per-sensor signal quality: <10 % no signal, 10–50 % weak, >50 % good | % | unsigned char | `raw * 1.0 / 1.0 + 0.0` |

0.01 km/h resolution, and the quality figures let the app mark a corner as untrustworthy rather than plot a dropout as
data. Present with identical name and scaling in `dsc_g20`, `dsc_g30n`, `dsc_g11`, `dsc_01`, `dsc_10`, `dsc_25` — the
most generation-stable chassis read found.

### `0xDBE5` — brake pressure (from `dsc_g20`)

`DSC_DRUCKSENSOREN` / `Auslesen Drucksensoren`. All six results are signed int, bar, `raw * 1.0 / 10.0 + 0.0`
(0.1 bar). **The SGBD warns in its own text that slot assignment is platform-dependent:**

| Result | German (verbatim) | English reading |
|---|---|---|
| `STAT_DRUCK_KREIS1_WERT` | `Druck Kreis 1 LG, 35up, LG-X: Bremsvordruck;  LU/LI: Bremsvordruck (THZ-Tandem-Hauptbremszylinder)` | circuit 1 pressure; brake pre-pressure, from the tandem master cylinder on LU/LI |
| `STAT_DRUCK_KREIS2_WERT` | `Druck Kreis 2` | circuit 2 pressure |
| `STAT_DRUCK_VL_WERT` | `Druck vorne links LG, 35up, LG-X: Kreis1 (VA);  I12/F4xPHEV Kreis1 (VL/HR);  UKL/I01 unbelegt` | front-left slot; on LG/35up/LG-X it carries circuit 1 (front axle); **unused** on UKL/I01 |
| `STAT_DRUCK_VR_WERT` | `Druck vorne rechts LG, 35up, LG-X, LU/LI: unbelegt` | front-right slot; **unused** on those platforms |
| `STAT_DRUCK_HL_WERT` | `Druck hinten links LG, 35up, LG-X: Kreis2 (HA);  I12/F4xPHEV Kreis2 (VR/HL);  UKL/I01 unbelegt` | rear-left slot; on LG/35up/LG-X it carries circuit 2 (rear axle) |
| `STAT_DRUCK_HR_WERT` | `Druck hinten rechts LG, 35up, LG-X, LU/LI: unbelegt` | rear-right slot; **unused** |

Treat the per-corner names as **slots, not corners**, until measured. Circuit 1 and circuit 2 are the dependable pair.
`0xE2FE` (`DSC_DRUCKSENSOREN_ROHWERTE`, "raw values of the pressure sensors") has the same six slots and the same
scaling, uncompensated; it exists in `dsc_g20` but not `dsc_g11`.

### `0xDBF5` — brake pedal travel (from `dsc_g20`)

`BREMSPEDALWEGSENSOR` / `Auslesen Bremspedalwegsensor`. All signed int, mm, `raw * 1.0 / 100.0 + 0.0`.

| Result | German (verbatim) | English reading |
|---|---|---|
| `STAT_WEG_IST_WERT` | `aktueller Pedalweg (bezogen auf WEG_NULLPUNKT_IST)` | current pedal travel, referenced to the current zero point |
| `STAT_WEG_NULLPUNKT_INIT_WERT` | `Initialisierung Pedal Nullpunkt` | pedal zero point at initialisation |
| `STAT_WEG_NULLPUNKT_IST_WERT` | `aktueller Pedal Nullpunkt` | current pedal zero point |
| `STAT_WEG_LEERWEG_IST_WERT` | `aktueller Pedal Leerweg (Einsatz Hydraulik bezogen auf WEG_NULLPUNKT_IST)` | current free travel before the hydraulics engage |

0.01 mm resolution — a usable brake-application trace if the pressure slots turn out to be unpopulated.

Also in `dsc_g20`: `0xDC1E` `DSC_BREMSLICHTSCHALTER` / `Auslesen Bremslichtschalter 1= ein (leuchtet); 0= aus`
(brake light switch), and `0xDBDF` `BREMSBELAGSSENSOR` / `Auslesen Bremsbelagssensor` (pad wear, front and rear axle,
enum).

### Inertial channels — `dsc_g11` only, proxy of a proxy

All are datatype `motorola float`: the payload is already an IEEE big-endian float, MUL/DIV/ADD are 1/1/0, **no integer
scaling applies**. Each pairs with a qualifier whose table is `TAB_SBS_GUELTIGKEIT_UINT`:
`0` Initialisierung · `1` `Signalwert ist gültig und abgesichert` · `2` `Signalwert ist gültig` ·
`3` `Signalwert ist nicht vertrauenswürdig` · `4` `Ersatzwert ist im Nutzsignal gesetzt` ·
`5` `Signal zu oft entprellt` · `6` `Signalwert ist ungültig`. **Treat 3, 4 and 6 as sentinels.**

| DID | German (verbatim) | English reading | Result | Unit |
|---|---|---|---|---|
| `0xDBD9` | `Auslesen Gierrate` → `Gierrate. Gemittelter Wert aus SBS für Sensor 1 und 2.` | read the yaw rate → yaw rate, averaged from sensors 1 and 2 in the signal-provision layer | `STAT_GIERRATE_SENSOR_WERT` / `_NR` | °/s |
| `0xDBDA` | `Auslesen Querbeschleunigung` → `Querbeschleunigung (Gemittelter Wert Sensor 1 und 2)` | read the lateral acceleration → lateral acceleration, averaged from sensors 1 and 2 | `STAT_QUERBESCHLEUNIGUNG_SENSOR_WERT` / `_NR` | m/s² |
| `0xDBDB` | `Auslesen Laengsbeschleunigung` → `Längsbeschleunigung Sensor 1` | read the longitudinal acceleration → longitudinal acceleration, sensor 1 | `STAT_LAENGSBESCHLEUNIGUNG_SENSOR1_WERT` / `_NR` | m/s² |
| `0xDC2A` | `Auslesen Nickrate` → `Nickrate` | read the pitch rate | `STAT_NICKRATE_WERT` / `_NR` | °/s |
| `0xDC33` | `Auslesen Wankrate` → `Wankrate` | read the roll rate | `STAT_WANKRATE_WERT` / `_NR` | °/s |

Divide m/s² by 9.80665 for g. Pitch and roll rate were not on the wanted list but are genuine extra channels for
chassis work — and for a car with aero development under way, roll rate against lateral acceleration is a real
diagnostic.

## 5. Steering: `eps_g01.prg`

There is no `eps_g20` or `eps_g29` in the folder. `eps_g01`, `eps_g05` and `eps_g11` define the same pinion-angle,
rack and torque DIDs with the same scaling, which makes the set generation-stable across G-series EPS; `eps_g01` is the
richest of the three. (`sas_g05` / `sas_g11` were also decoded and are **not** steering-angle sensors — they are
*Spurwechselassistent* lane-change-assist radar ECUs, nothing relevant.)

`L/H` byte order is written `-` for every EPS result, i.e. **not stated**.

| DID | German (verbatim) | English reading | Result | Unit | Type | Scaling |
|---|---|---|---|---|---|---|
| `0xDB57` | `Auslesen Daten EPS Ritzelwinkel` → `Ritzelwinkel` | read the EPS pinion angle data → pinion angle | `STAT_RITZELWINKEL_WERT` | ° | signed long | `raw * 1.0 / 100.0 + 0.0` |
| `0xDB57` | `Ritzelwinkel Winkelgeschwindigkeit` | pinion angular velocity | `STAT_RITZELWINKELGESCHWINDIGKEIT_WERT` | °/s | signed int | `raw * 1.0 / 1.0 + 0.0` |
| `0xDB57` | `Zustand Sensor Ritzelwinkelsensor` | pinion angle sensor state | `STAT_SENSOR_ZUSTAND_NR` | enum | unsigned char | `TAB_EPS_SENSOR_ZUSTAND` (below) |
| `0xDB9A` | `Gesamtritzelwinkel` | total (multi-turn) pinion angle | `STAT_GESAMTRITZELWINKEL_WERT` | ° | signed int | `raw * 1.0 / 32.0 + 0.0` |
| `0xDB99` | `Auslesen Daten Sensor Lenkmoment` → `Aktuelles Moment` | read the steering torque sensor → current torque | `STAT_MOMENT_WERT` | Nm | signed int | `raw * 1.0 / 128.0 + 0.0` |
| `0xDB6E` | `Auslesen Daten EPS Zahnstangenhub` → `Zahnstangenhub` | read the EPS rack travel → rack travel | `STAT_HUB_ZAHNSTANGE_WERT` | mm | signed int | `raw * 1.0 / 10.0 + 0.0` |
| `0xDB6E` | `Zahnstangengeschwindigkeit` | rack velocity | `STAT_GESCHWINDIGKEIT_ZAHNSTANGE_WERT` | m/s | signed int | `raw * 1.0 / 10000.0 + 0.0` |
| `0xDB5A` (`0x22`/`0x2E`) | `Auslesen bzw. Vorgeben Offset Lenkwinkel` | read or write the steering angle offset | `STAT_LW_OFFSET_WERT` | ° | signed int | `raw * 1.0 / 100.0 + 0.0` |

`TAB_EPS_SENSOR_ZUSTAND`: `0x00` `Geradeausfahrt-Position nicht bekannt und Lenkgetriebemitte nicht gefunden` ·
`0x01` straight-ahead unknown, rack centre found · `0x02` straight-ahead known, rack centre not found ·
`0x03` **both known** · `0x04` `Kalibrierung EPS-Position abgeschlossen, Multiturnverlust liegt vor` ·
sentinel `0xFF` `Wert ungültig`. The angle is only meaningful at `0x03`.
`TAB_EPS_MOMENTENSENSOR`: `0x00` OK, `0x01` NOK.

⚠️ `0xDB5A` is **writable** (service `0x2E`) and holds a calibration constant, not a live angle. Read-only use is
strongly advised; writing it would mis-centre the steering angle the whole car's stability systems depend on.

## 6. `0x4650` cross-check — **agreement, on both meaning and scaling**

The assumption under test: BoostDeck reads DID `0x4650` from the DME as a transmission temperature; observed 24.75
while coolant read 86.35 at the same moment.

From the DME SGBDs:

| DID | Service | ARG | German (verbatim) | English reading | Result | Unit | Type | Scaling |
|---|---|---|---|---|---|---|---|---|
| `0x4650` | `0x22`, also `0x2C` | `TEMP_GETRIEBE` | `Getriebetemperatur` | transmission temperature | `STAT_TEMP_GETRIEBE_WERT` | °C | unsigned char | `raw * 0.75 / 1.0 + (-48.0)` |

Found with identical German comment and identical scaling in `dme8ff_l.prg`, `dme8ff_r.prg` and `dme_bx8.prg`
(`dme_bx8` names the result generically as `STAT_0X4650_WERT`).

**Arithmetic check.** Inverting the stated scaling on 24.75 gives `raw = (24.75 + 48) / 0.75 = 97` — exactly, an
integer that fits an unsigned char. A wrong factor or offset would not normally land on an integer, so this is
independent support for both the 0.75 step and the −48 offset. A DME agent working in parallel reached the same
`0.75` / `−48` conclusion from the DME side; the two extractions agree.

**No conflict from the gearbox side, because there is nothing to conflict with.** No gearbox SGBD defines `0x4650` at
all. The `0x46xx` DIDs the gearbox SGBDs do define are `0x4600`–`0x4647`, and none of them is a temperature. `0x4650`
is a DME-side DID.

**One thing the check does not settle, flagged as an observation and not a reading.** The scaling is confirmed; what
the DME *means* by `Getriebetemperatur` is not. 24.75 °C gearbox against 86.35 °C coolant at the same moment is not
what a warmed-up car should show, which is consistent with the DME holding a bus-relayed, substitute or default value
rather than a live ATF measurement. The way to settle it is to read the gearbox ECU's own channels — `0x6000` and
`0xD9D0` — at the same moment and compare. Note that those use offset **−40** with a **1.0** step, not −48/0.75.

## 7. Divergent scaling — the trap, scanned for and found

A warning relayed from the DME agent: the same physical quantity can appear at two DIDs with different scalings. A scan
over every result in every file decoded here found real collisions, **including two inside a single file and two for a
single DID across SGBD variants.**

> **Any decoder that keys its scaling by result *name* rather than by (file, DID, result) will be wrong by the factors
> below.** This is the single most actionable finding in this report for BoostDeck.

| Severity | Quantity | The collision | What to do |
|---|---|---|---|
| **HIGH** | gearbox input/output shaft speed | In **one file** (`gszfbce`), `STAT_EINGANGSDREHZAHL_WERT` and `STAT_AUSGANGSDREHZAHL_WERT` each appear at two DIDs: `0xD9D0` at MUL **32.0** (32 rpm/count, unsigned int) and `0xDA2A` at MUL **1.0** (1 rpm/count, signed int). Same names, same unit string `1/min`, **32× apart.** | Key on the DID. `0xDA2A` for resolution; `0xD9D0` when you want the temperatures in the same request. |
| **HIGH** | DME engine speed and road speed | **Same DID, different SGBD variant.** `0x4807` (`INMOT`, `Motordrehzahl`): MUL 1.0/DIV 2.0 in `dme8ff_l`/`dme8ff_r`, MUL 0.25 in `dme_bx8` — **factor 2.** `0x4AB1` (`IVKMH`, `Fahrzeuggeschwindigkeit`): MUL 0.01 in `dme8ff_l/r`, 512.0/65536.0 = 0.0078125 in `dme_bx8` — **factor 1.28.** | The most dangerous class: the DID alone does not disambiguate it. Establish which DME variant the car answers as, and record the variant alongside every DME channel. |
| **HIGH** | wheel speed | Four scalings. `0xDA1D` (gearbox): rad/s, 1/64, offset −512. `0x6021`–`0x6024` (gearbox): rad/s, 1.0, offset −40. `0x4419` (`gsb231`): rad/s, **1/16** — a further 4× divergence inside the same ECU family. `0xDBE4` (DSC): km/h, 1/100. | Use DSC `0xDBE4` as the reference. Never mix a rad/s and a km/h channel without the rolling radius. |
| **MEDIUM** | road speed | `0xDA1C` km/h 1/16 · `0xDBE4` km/h 1/100 · `0x63EE` **EINHEIT `-`, no unit stated**, DIV 16.0. | Use `0xDBE4` or `0xDA1C`. Do **not** assume `0x63EE` is km/h — that would be an inference, not a reading. |
| **MEDIUM** | engine speed at the gearbox | `0x600A` MUL 32.0 vs `0xDA34` MUL 1.0 (and unit written `U/min`, not `1/min`) — 32×. | Use `0xDA34`. |
| **INFO** | transmission temperature across ECUs | DME `0x4650`: step **0.75**, offset **−48**. Gearbox `0x6000` and `0xD9D0`: step **1.0**, offset **−40**. A raw 97 reads 24.75 °C under the DME rule and **57 °C** under the gearbox rule — both plausible, one wrong. | Tag each temperature channel with its source **ECU**, not just its DID. |
| **INFO** | why the `0x4650` check is trustworthy | Unlike `0x4807` and `0x4AB1`, `0x4650` does **not** diverge between DME variants — identical 0.75/−48 in all three that define it. The raw-97 check holds whichever variant the car matches. | Nothing. Noted so the agreement is not mistaken for luck. |
| **LOW** | engaged gear (enums, same class of hazard) | Three encodings in `gszfbce`: `0xDA2E` puts gear 8 at `0x10`, `0xFF` = invalid; `0x600C` puts gear 8 at `0x08`, **`0xFF` = reverse**, `0xFE` = invalid; `0x602E` packs actual in the low nibble and target in the high. | Pick one and hard-code its table. Reading `0xFF` as "invalid" when the source is `0x600C` would silently hide reverse. |

**Checked and clean**, safe to treat as interchangeable: `0xDBE5` / `0xE2FE` in `dsc_g20` (0.1 bar on all six slots);
`0xDA1C`, `0xDA1D`, `0xDA22`, `0xDA2E`, `0xDA34` across `gszfbce` / `gszfb1` / `gsb231` (identical names and scalings,
except `gsb231` leaves `0xDA2A` and `0xDA34` unscaled); `0xDB57`, `0xDB99`, `0xDB5A` across the three EPS files.

Scan coverage, duplicate result names with divergent scaling per file: `gszfbce` 12, `gszfb1` 0, `dsc_g20` 1,
`dsc_g11` 3, `eps_g01` 0, `dme8ff_l` 30. Those outside the wanted channels are mostly adaptation counters and battery
statistics and are not listed.

## 8. What has no source

| Wanted channel | Status |
|---|---|
| **Yaw rate** from a G20/G29-generation DSC | **No source.** `dsc_g20` and `dsc_g30n` define no yaw-rate DID. `0xDBD9` exists only in `dsc_g11`. |
| **Lateral acceleration** from a G20/G29-generation DSC | **No source.** `0xDBDA` exists only in `dsc_g11`. |
| **Longitudinal acceleration** from a G20/G29-generation DSC | **No source.** `0xDBDB` exists only in `dsc_g11`. |
| **Steering wheel angle** (`Lenkwinkel`) as such | **No source in any file read.** The DSC SGBDs mention `Lenkwinkel` only in fault text and calibration routines. The EPS SGBDs offer `Ritzelwinkel` (pinion angle) and `Zahnstangenhub` (rack travel) instead — related to steering-wheel angle through the steering-box ratio, **which these files do not state**. `0xDB5A` is an offset constant, not an angle. |
| **Live per-clutch temperature** (clutches A–E) | **No source.** Only `0x6210` (16 °C bands, and only for whichever clutch crossed the overheat threshold) and the histogram job `STATUS_KUPPLTEMPAE_WKTEMPBELAG_PARKSPERRENANSTEUERUNG` (service `0x22`, identifier `0x48 0x0D`), which returns cumulative dwell times per band, not a current value. |
| **Live torque-converter temperature** | **No source.** Converter temperature appears only in the histogram job `STATUS_WKBELASTUNG_WANDLERTEMP_SUMPFTEMP` (service `0x22`, identifier `0x48 0x09`) as dwell times (`STAT_WANDLERTEMPERATUR_C_WANDLER1..8`, unit `s`). Converter *state* is available live at `0xDA22`. |
| **Brake pressure per corner, confirmed** | **Partial.** `0xDBE5` has six slots, but the SGBD says the corner slots are unused on several platforms and reassigned on others, and does not say which applies here. Circuit 1 / circuit 2 (front / rear axle on the LG family) are dependable; the four corner slots must be measured first. |
| Suspension position / damper state | **No source**, and not searched beyond the files listed — no VDM or EDC SGBD was examined. |

Per the decoder's docstring: a missing DID means **"not written down"**, never "does not exist". Several of these
quantities demonstrably reach the DSC over CAN — `dsc_g20` faults name the bus messages `ACLNY_MASSCNTR` and
`AVL_STEA_FTAX` — they are just not exposed through a `0x22` read in the SGBD BMW shipped.

## 9. Suggested next step, for a reader who wants certainty

The one measurement that would convert most of the above from proxy to fact: read `0x6000` and `0xD9D0` from the
gearbox ECU and `0x4650` from the DME **at the same moment, on a warmed-up car**, and compare the three temperatures.
That settles whether the DME's `Getriebetemperatur` is a live ATF value, confirms the −40 gearbox offset against the
−48 DME offset, and proves the gearbox ECU answers the `0x6xxx` block at all — which is the assumption the whole
`gszfbce` map rests on. One-variable-at-a-time, nothing written, no coding.

Then, separately: poll `0xDBE4` on the DSC. If it answers, the four wheel speeds and road speed are confirmed in one
shot, and `0xDBD9`/`0xDBDA`/`0xDBDB` become worth trying speculatively — a negative response there is cheap and would
close out the yaw/acceleration question for good.

## Files decoded

Gearbox: `gszfbce`, `gszfb1`, `gszfbhy1`, `gsb231`, `gsb233`, `gsd_f90`, `gsaw01`, `gsaw02fh`, `gsge01qw`, `gsma02qz`,
`gs8600`, `gs8602`, `gs8603`, `gs8604`, `gs832`, `gs832_m`, `gs834`, `gs836`, `gs851`, `gs855`, `gs870`, `gs100a`,
`gs1912`, `gs19d`, `gsf21a`.
Chassis: `dsc_g20`, `dsc_g11`, `dsc_g30n`, `dsc_01`, `dsc_10`, `dsc_25`, `dsc_60`, `dsc_60pp`, `dsc_85`, `dsc_87`.
Steering / radar: `eps_g01`, `eps_g05`, `eps_g11`, `sas_g05`, `sas_g11`.
DME (for the `0x4650` cross-check only): `dme8ff_l`, `dme8ff_r`, `dme9ff_r`, `dme_bx8`.
