# BMW RDC (TPMS) diagnostic map - A90 GR Supra / BoostDeck

**Scope.** Offline reverse-engineering of BMW's EDIABAS SGBD files to find tyre
**pressures** for the BoostDeck iDrive app. Nothing here was read from the car; every
value below comes from files on disk at `C:\EC-APPS\ISTA\Ecu`. This project is
**read-only** - write jobs are catalogued only so they can be avoided.

Machine-readable companion: `rdc_tpm.json` (same directory).

---

## 0. Controls - run before trusting anything below

The brief required three controls plus a key re-verification. All passed.

| Control | Requirement | Result |
|---|---|---|
| (d) XOR key | key re-verified, not assumed | **PASS** - `0xF7` on all 15 `.prg` files, by a wide margin: `rdcuds.prg` scores 1540 for `0xF7` vs 48 for the runner-up `0xD7`; the weakest file still scores 1077 vs 10 |
| (a) Decode worked | readable-string count rises from ~2 to thousands | **PASS** - `rdcuds.prg`: **2 -> 13,667** readable strings |
| (b) Vocabulary present | `REIFENDRUCK` and `SOLLDRUCK` found | **PASS** - both present; `STAT_REIFENDRUCK_RE0..RE7_WERT`, `STAT_SOLLDRUCK_WERT`, `STAT_LETZTER_REIFENDRUCKWERT_WERT` |
| (c) Unit | pressures described in bar | **PASS** - `EINHEIT` column reads `bar` for every pressure result; descriptions say `-9.999 bar => ungueltig` |

The `.grp` group files score only 8 on the key test. That is **not** a decode failure:
they are ~6 KB dispatch stubs containing two jobs and no RDC vocabulary, and they
decode to fully readable text under the same key.

**Independent corroboration of the scaling.** `rdc_01.prg` and `rdc_03.prg` are
different SGBDs by different suppliers (Vector/Beru, vs Huf for `rdcuds.prg`), with a
*different* DID range. They nevertheless carry the identical result names
(`STAT_LETZTER_REIFENDRUCKWERT_WERT`, `STAT_SOLLDRUCK_WERT`) with the identical
`bar / int / MUL 1.0 / DIV 1000.0` scaling. Three independent files agree.

### How the scaling was established (method, not guesswork)

The decoder in `tools/decode_sgbd.py` is a *string* extractor; its printable-run regex
(`[\x20-\x7e]{4,}`) splits German text at umlauts and cannot show column structure. So
the numbers here were not taken from loose strings. The SGBD turns out to carry an
explicit **table directory**, which was parsed instead:

- Directory entry = 80 bytes: `char[64]` name (NUL-padded), then little-endian
  `u32 data_offset`, `u32 (zero)`, `u32 columns`, `u32 rows`.
- The data offset points at NUL-separated cells: one header row, then `rows` data rows.
- Verified two ways: of the 72 recovered tables, the 71 at or after `0x000DF150` have
  **contiguous data offsets with no gaps** through `0x000EC212` (the 72nd,
  `SA_response`, sits earlier at `0x00003053`) - so no table was missed or
  mis-sized; and the row that matters was also read byte-by-byte straight out of the
  decoded image:

```
RESULTNAME|EINHEIT|L/H|DATENTYP|MASKE|NAME|MUL|DIV|ADD|INFO
STAT_REIFENDRUCK_RE0_WERT|bar|high|int|-|-|1.0|1000.0|0.0|Reifendruckwert Radelektronik RE0 (-9.999 bar => ungueltig)
```

So `EINHEIT=bar`, `DATENTYP=int`, `MUL=1.0`, `DIV=1000.0`, `ADD=0.0` are **read
values**, not inferences. The conversion is `physical = raw * MUL / DIV + ADD`.

**Scaling columns are populated for every pressure row.** All 31 rows across this SGBD
whose `EINHEIT` is `bar` carry non-blank `MUL`/`DIV`/`ADD`. None had to be guessed and
none came out silently blank - worth stating, because a blank scaling column is exactly
the failure mode this method can hide.

**Independent arrival at the same structure.** A parallel effort on the DME SGBDs found
the same principle - a structured, NUL-separated description table carrying
`mul`/`div`/`offset`, with the caveat that the shipped decoder's 4-character minimum
printable run hides short cells like `1.0`. That caveat is real and is why the parser
above splits NULs out of the decoded bytes rather than reading the decoder's string
list. One difference worth recording: the row *shape* is not identical across ECU
families. In the DME files the row reportedly begins with the DID itself (nine fields:
`0xDID, name, unit, byte_order, ctype, unused, mul, div, offset`). In these RDC files
the DID is **not** in the same row as the scaling - a 16-column table `SG_FUNKTIONEN`
maps `ARG -> ID -> RES_TABELLE`, and the 10-column `RES_*` table it points at holds the
per-result scaling (`RESULTNAME, EINHEIT, L/H, DATENTYP, MASKE, NAME, MUL, DIV, ADD,
INFO`). Anyone reusing a DME-shaped nine-field row matcher here will find nothing. The
column names are read from each table's own header row, so the parser does not depend
on a fixed shape.

---

## 1. Which variant applies

`rdcuds.prg` is the correct SGBD for a BN2020 car.

| File | ECU self-description (verbatim) | Rev | UDS DID table | Verdict |
|---|---|---|---|---|
| **`rdcuds.prg`** | **`Reifen Druck Control Low Cost BN2020`** | 3.001 | yes | **USE THIS** |
| `rdckwp.prg` | `Reifen Druck Control Low Cost BN2000` | 2.001 | no | wrong era (BN2000, KWP2000) |
| `rdc_01.prg` | `RDC-SGBD` | 3.014 | yes | UDS but different DID range (`0xDCC1-0xDCD3`) |
| `rdc_03.prg` | `RDC-SGBD` | 1.000 | yes | as above |
| `rdc.prg` | `Reifendruckkontrolle` | 1.2 | no | legacy |
| `rdc_53.prg` | `Reifendruck Control (RDC)` | 4.000 | no | legacy |
| `rdc_60.prg` | `Reifendruck Control (RDC)` | 4.000 | no | E65/E6x/E9x/E88/E70/E71/RR01/R56 |
| `rdc_can.prg` | `Reifendruck Control (RDC)` | 1.002 | no | E65-R60 |
| `rdc_kbus.prg` | `Reifendruck Control (RDC)` | 2.001 | no | E83/E85/R52 |
| `rdc_e65.prg` | `Reifendruck Control` | 1.4 | no | E65 |
| `x_tpm.prg` | `Motorrad Telematik Plattform Modul` | 4.001 | yes | motorcycle - irrelevant |
| `x_tpm4g.prg` | `Motorrad TelematicPlatform für 4G` | 1.000 | yes | motorcycle - irrelevant |
| `x_rdc.prg` | `Motorrad Reifendruckkontrolle` | 2.000 | yes | motorcycle - irrelevant |
| `mrrdc.prg` | `MRRDC` | 1.100 | no | motorcycle standalone - irrelevant |
| `kombrdct.prg` | `Instrumentenkombi` | 5.001 | yes | instrument cluster, not the RDC ECU |

Authorship supports this: `rdcuds.prg` is credited to
`Huf_Electronics_Bretten_GmbH ENTS4 Rapp`, the supplier for this TPMS generation,
whereas `rdc_01/rdc_03` are credited to `Vector PSF2` / `Beru BES`.

**Group files.** `g_rdc.grp` is the UDS dispatcher. Verbatim from its job comments:
`UDS: $22 ReadDataByIdentifier` and `$F150 Sub-Parameter SGBD-Index` - i.e. the
variant is resolved by reading DID `0xF150`. `d_rdc.grp` is the older KWP2000
dispatcher (`KWP2000: $1A ReadECUIdentification`). `g_mrrdc.grp` and `g_mrtpm.grp`
dispatch the *motorcycle* tables (`ZuordnungsTabelleMotorradUDS`) and are irrelevant.

> **Recommended for the collector:** read `0xF150` once at startup and confirm the
> ECU resolves to `rdcuds` before applying this map. The DID numbering is
> variant-specific, so applying `rdcuds` DIDs to an `rdc_01`-family ECU would silently
> read the wrong data.

---

## 2. How these DIDs are invoked

The DIDs are **not** separate jobs. They are arguments to two generic jobs, read
verbatim from the job definitions:

**Read path (use this):**
```
JOBNAME:STATUS_LESEN
JOBCOMMENT:Lesen eines oder mehrerer Stati
JOBCOMMENT:UDS  : $22 ReadDataByIdentifier
ARG:ARGUMENT_SPALTE   ARGCOMMENT:'ARG', 'ID', 'LABEL'
ARG:STATUS            ARGCOMMENT:table SG_Funktionen ARG ID RESULTNAME RES_TABELLE ARG_TABELLE
RESULT:JOB_STATUS / _REQUEST / _RESPONSE
```

**Write path (never use):**
```
JOBNAME:STEUERN
JOBCOMMENT:Vorgeben eines Status
JOBCOMMENT:UDS  : $2E WriteDataByIdentifier
```

The `SERVICE` column of table `SG_FUNKTIONEN` says, per DID, which one applies:
`22` = `ReadDataByIdentifier`, `2E` = `WriteDataByIdentifier`. 28 of the 31 entries are
reads; 3 are writes.

**Two result-definition styles.** Most DIDs point at a `RES_*` table via the
`RES_TABELLE` column. Four (`0xDD4D`, `0xDD4F`, `0xDD54`, `0xDD55`) have
`RES_TABELLE = -` and instead carry their single result **inline** in `SG_FUNKTIONEN`'s
own `RESULTNAME`/`EINHEIT`/`L/H`/`DATENTYP`/`MUL`/`DIV`/`ADD` columns - the
DME-style shape. A parser that only follows `RES_TABELLE` silently drops these four
(they are all event counters / flags with `MUL 1.0, DIV 1.0`, so no pressure is
affected, but `rdc_tpm.json` now includes them, flagged
`defined_inline_in_SG_FUNKTIONEN`).

---

## 3. RECOMMENDED: live per-wheel pressure

Read the four GEN3 measurement blocks:

| DID | STATUS_LESEN argument |
|---|---|
| `0xDCD5` | `STATUS_MESSDATENBLOCK_GEN3_1` |
| `0xDCD6` | `STATUS_MESSDATENBLOCK_GEN3_2` |
| `0xDCD7` | `STATUS_MESSDATENBLOCK_GEN3_3` |
| `0xDCD8` | `STATUS_MESSDATENBLOCK_GEN3_4` |

All four have byte-identical result layouts (verified by comparing the parsed tables
field-for-field). Each block yields one wheel and carries everything BoostDeck needs:

| Result | Unit | Type | MUL | DIV | ADD | Conversion (reading) |
|---|---|---|---|---|---|---|
| `STAT_LETZTER_REIFENDRUCKWERT_WERT` | `bar` | `int` | 1.0 | 1000.0 | 0.0 | **`bar = raw / 1000`** |
| `STAT_SOLLDRUCK_WERT` | `bar` | `int` | 1.0 | 1000.0 | 0.0 | **`bar = raw / 1000`** (target) |
| `STAT_LETZTER_REIFENTEMPERATURWERT_WERT` | `°C` | `char` | 1.0 | 1.0 | 0.0 | `°C = raw` (signed 8-bit) |
| `STAT_RAD_POSITION_NR` | `0-n` | `unsigned char` | 1.0 | 1.0 | 0.0 | corner, via `TAB_RDC_RAD_POSITION_NR` |
| `STAT_RESTLEBENSDAUER` | - | `int` | 1.0 | 1.0 | 0.0 | sensor battery, months |
| `STAT_RSSI_PEGEL` | - | `int` | 1.0 | 1.0 | 0.0 | `RSSI - Pegel der ID [Einheit: AD Wandler-Einheiten]` |
| `STAT_FOLGEAUSFALL` | - | `unsigned char` | 1.0 | 1.0 | 0.0 | intervals (~60 s) since last telegram - **staleness** |

German verbatim, for the two that carry the scaling:

> `STAT_LETZTER_REIFENDRUCKWERT_WERT` - `EINHEIT bar`, `DATENTYP int`, `MUL 1.0`,
> `DIV 1000.0`, `ADD 0.0` - *"Letzer gültiger Reifendruckwert der vom ausgewählten Rad
> zurückgeliefert wird"*
>
> `STAT_SOLLDRUCK_WERT` - `EINHEIT bar`, `DATENTYP int`, `MUL 1.0`, `DIV 1000.0`,
> `ADD 0.0` - *"Vorgegebener Solldruck des ausgewählten Rads"*

English reading (mine, kept separate from the quotes above): the last *valid* tyre
pressure returned for the selected wheel, and the target pressure set for the selected
wheel. "Letzter" matters - this is a held last-good value, not an instantaneous
sample; a sensor only transmits periodically, so pair it with `STAT_FOLGEAUSFALL` to
detect staleness.

**Scaling:** `bar = signed_int16 * 1.0 / 1000.0`, i.e. the raw integer is **millibar**.
**Invalid sentinel:** raw `-9999` = `0xD8F1` -> `-9.999 bar`. The sentinel arithmetic is
self-consistent with `DIV 1000.0` (`-9999 / 1000 = -9.999`), which is a second,
independent check on the divisor.

### Caveat I am flagging explicitly

For `0xDCD5-0xDCD8` the `L/H` (byte-order) column reads `-`, not `high`. For the
`0xDCD9` and `0xDD53` pressure results it reads `high`. **Big-endian is therefore a
reading for `0xDCD9`/`0xDD53` but an inference for `0xDCD5-0xDCD8`** - supported by
UDS being big-endian by convention and by the already-confirmed big-endian MOST C09
temperatures, but not stated in the file. If a block returns an implausible pressure,
byte-swap before suspecting anything else.

### Fallback: all eight sensor slots in one read

`0xDCD9` (`STATUS_RE_LESEN_DRUCKCODIERUNG`, *"Auslesen Druckcodierung"*) returns 32
results - `STAT_RE_IDENTIFIER_RE<n>_WERT`, `STAT_REIFENDRUCK_RE<n>_WERT`,
`STAT_RESTLEBENSDAUER_RE<n>_WERT`, `STAT_EMPFANGSZAEHLER_RE<n>_WERT` for `n = 0..7` -
with the same `bar / int / MUL 1.0 / DIV 1000.0` scaling and `L/H = high` stated. One
request instead of four. **But** it carries no `RADPOSITION`, so on its own it cannot
tell you which corner each pressure belongs to (see section 4).

---

## 4. Sensor index vs corner - this is the trap

**Reading.** `RE0..RE7` are *wheel-electronics slots*, not corners. The corner comes
from a separate result. Values, verbatim from `TAB_RDC_RAD_POSITION_NR` and
`TAB_RE_RADPOSITION`:

| WERT | TEXT (verbatim) | English |
|---|---|---|
| `0` | `vorne links` | front left |
| `1` | `vorne rechts` | front right |
| `2` | `hinten links` | rear left |
| `3` | `hinten rechts` | rear right |

**Reading.** The block-to-corner assignment is explicitly *not* fixed. Verbatim, from
each of the four GEN3 block descriptions:

> *"Mit dem Job STATUS_MESSDATENBLOCK_GEN3_1 werden die Daten aus dem Messdatenblock 1
> gelesen. **Die Zuordnung der Blöcke zu den Radpositionen variiert und wird vom SG
> zugewiesen.**"*

English reading: block 1 is not front-left. The ECU assigns blocks to wheel positions
and the assignment varies. And from `STAT_RAD_POSITION_NR` itself:

> *"Ausgelesene Radposition des Identifiers (Messblock) wurde vom SG der jeweiligen
> Position zugewiesen. Position der Radelektronik: 0 = vorne links,  1 = vorne rechts,
> 2 = hinten links, 3 = hinten rechts"*

**Therefore:** always key the display off `STAT_RAD_POSITION_NR` returned *in the same
block*. Never off the block number, and never off the `RE<n>` index. If you use
`0xDCD9` for its one-shot convenience, you must additionally resolve corners - either
read `0xDCD5-0xDCD8` for the position mapping, or match `STAT_RE_IDENTIFIER_RE<n>_WERT`
against the `STAT_RE_IDENTIFIER` returned by each measurement block.

**Minor inconsistency, noted for completeness.** The two position tables disagree above
code 3: `TAB_RDC_RAD_POSITION_NR` has `4 = Reserverad (nur RDC Gen2)`, `5 = unbekannt 1`,
whereas `TAB_RE_RADPOSITION` has `4 = unbekannt 1`, `5 = Reserverad (nur RDC Gen2)`.
Codes 0-3 - the only ones a four-wheel car needs - are identical in both. Treat
anything >= 4 as "no valid corner" rather than trusting either table.

**Inference (clearly labelled).** The `VL/VR/HL/HR` suffixes on the warning flags in
`0xDCD4` (`STAT_HARTE_WARNUNG_VL_AKTIV` etc.) are German abbreviations for
*vorne links / vorne rechts / hinten links / hinten rechts*. The file spells each out
in its description (*"Harte Warnung vorne links, aktiv"*), so the expansion is a
reading; that these flags are indexed in the same `0,1,2,3` order as the position codes
is my inference, not stated.

---

## 5. Pressure results that are NOT live pressure

Easy to mistake for what you want:

| Result | DID | What it actually is |
|---|---|---|
| `STAT_BEFUELLDRUCK_RE<n>_WERT` | `0xDCDE`, `0xDD53` | **Fill** pressure recorded at a calibration / warning-withdrawal *event* in the history memory - a historical snapshot, not live. Same `bar / int / DIV 1000.0` scaling. |
| `STAT_BEFUELLTEMPERATUR_RE<n>_WERT` | `0xDCDE`, `0xDD53` | fill temperature at that event; `°C`, `char`, invalid `-99` |
| `STAT_REIFENDRUCK_PANNENRAD_WERT` | history events | pressure of the wheel that triggered the puncture warning |
| `STAT_MIN_RCP_FA_WERT`, `STAT_C_MIN_RCP_RA_WERT`, `STAT_DELTA_P_L_R_WERT`, `STAT_P_DIST_PREWARN_MIN_WERT`, `STAT_P_INIT_RANGE_MAX_WERT` | `0x4000` | **Coding thresholds**, not measurements |

The coding thresholds use a **different scaling** - do not cross-apply it:
`EINHEIT kPa`, `DATENTYP unsigned char`, `MUL 2.5`, `DIV 1.0`, `L/H low`, invalid `255`.
So `kPa = raw * 2.5` with an 8-bit raw, e.g. *"Mindestdruck für die Vorderachse
(200 kPa - 350 kPa): 255 = ungültiger Wert"*. Live pressures are `int16 / 1000` in bar;
coding thresholds are `uint8 * 2.5` in kPa. Different width, different unit, different
byte order.

---

## 6. WRITE jobs - do not use

BoostDeck only reads. All three writers use UDS `$2E WriteDataByIdentifier` via job
`STEUERN`:

| DID | ARG | What it would do | Risk |
|---|---|---|---|
| `0xDCC0` | `STEUERN_RADELEKTRONIK_VORGEBEN` | Assigns a sensor ID to a wheel position. Args `RE_ID`, `RE_POS`. | Corrupts the wheel-position map; TPMS mislabels corners until re-learned |
| `0xDCC6` | `STEUERN_DIGITAL_RDC` | Triggers control functions by number, incl. `7 = SOLLDRUCK_SCHREIBEN` (*"aktuelle Reifendruckwerte als Sollwert"*), `8 = CAL_REQUEST`, `1 = BANDMODE`, `2/3 = ER_FAHRT/ER_STAND`, `6 = RDCBUS_DIAG`. Args `FUNKTIONSNR`, `AKTIONSNR` (`1 - SET; 0 - RESET`). | Overwrites target pressures with whatever is in the tyres now; forces calibration; `BANDMODE` is a factory mode |
| `0xDCEE` | `STEUERN_SOLLDRUCK_VORGEBEN` | Writes a target pressure. Args `SOLLDRUCK` (`bar`, `MUL 1000.0`, `MIN 3.0`, `MAX 4.8`), `RADPOS`. | Sets a bogus target pressure -> spurious or suppressed warnings |

Note `0xDCEE`'s `SOLLDRUCK` argument inverts the scaling direction - `MUL 1000.0`,
`DIV 1.0` - because it converts bar *into* raw for transmission. Do not mistake that
for the read scaling.

Also avoid, though not pressure-related: `FS_LOESCHEN` (clear fault memory),
`PRUEFSTEMPEL_SCHREIBEN`, `STEUERGERAETE_RESET`, `STEUERN_IO`, `STEUERN_ROUTINE`,
`IS_LOESCHEN`, and the `STEUERN_ROE_*` family (response-on-event, which makes the ECU
transmit unsolicited).

---

## 7. Ground-truth prediction

Observed on the car: TPMS screen read **34 / 36 / 36 / 35 psi** = 2.34 / 2.48 / 2.48 /
2.41 bar.

**Prediction.** DID `0xDCD5`-`0xDCD8`, result `STAT_LETZTER_REIFENDRUCKWERT_WERT`,
decoded as `signed_int16_be / 1000`:

| Screen | bar | Predicted raw (decimal) | Predicted raw (hex, big-endian) |
|---|---|---|---|
| 34 psi | 2.3442 | `2344` | `0x09 0x28` |
| 36 psi | 2.4821 | `2482` | `0x09 0xB2` |
| 36 psi | 2.4821 | `2482` | `0x09 0xB2` |
| 35 psi | 2.4132 | `2413` | `0x09 0x6D` |

Expect raws in the `0x0920`-`0x09C0` window, each dividing by 1000 to the bar value and
rounding back to the displayed psi. Tolerance of a few mbar is normal: the cluster
rounds to whole psi, so raw `2337`-`2379` all display as 34 psi. Any raw near `2340` on
a nominally 34 psi corner confirms the map; a raw near `937` would mean 2.5 kPa units,
and `0x2809` would mean the byte order is little-endian.

`STAT_SOLLDRUCK_WERT` in the same blocks should return the placard target (A90 placard
is typically ~2.4-2.5 bar front) under the same `/1000` scaling - **not** verified
against anything observed, so treat the specific expected value as unknown.

**Temperature cross-check.** MOST `C09` returned `0x0058, 0x005C, 0x005C, 0x005C` under
`raw - 40 = °F`, i.e. 48, 52, 52, 52 °F. (Note the first corner computes to 48 °F, not
the 52 °F recorded for all four in the brief - worth a second look at that reading.)
The SGBD path reports temperature in **°C as a signed 8-bit integer, unscaled**, so
`STAT_LETZTER_REIFENTEMPERATURWERT_WERT` should return roughly `9, 11, 11, 11`. If it
does, the two independent paths agree and the whole map is corroborated against live
data. This is a genuinely useful one-variable test: same quantity, two transports.

---

## 8. Full DID map

28 readable DIDs, 3 write DIDs, from table `SG_FUNKTIONEN` in `rdcuds.prg`.

| ARG (STATUS_LESEN argument) | DID | Svc | Access | Result/Arg table | Description (German, verbatim) |
|---|---|---|---|---|---|
| `STATUS_CODIERDATEN_LESEN` | `0x4000` | 22 | read | `RES_0X4000` | Auslesen der vorhandenen Codierdaten. |
| `STEUERN_RADELEKTRONIK_VORGEBEN` | `0xDCC0` | 2E | **WRITE - DO NOT USE** | `ARG_0XDCC0` | Radelektronik vorgeben. Der Job weist der Radelektronik die durch das 1.Argument angewählt wurde, ihre... |
| `STEUERN_DIGITAL_RDC` | `0xDCC6` | 2E | **WRITE - DO NOT USE** | `ARG_0XDCC6` | Setzen diverser Bandmodi Achtung: Busdiagnose und Tests im Stand nur mit RDC Generation2 |
| `STATUS_HS_WARNUNGSZAEHLER_LESEN` | `0xDCC8` | 22 | read | `RES_0XDCC8` | Auslesen der Warnungszaehler des Historienspeichers |
| `STATUS_HS_ZAEHLER_WEICHE_WARNUNG_LESEN` | `0xDCD3` | 22 | read | `RES_0XDCD3` | Auslesen der Zaehler aus dem Historienspeicher, welche die Auftretenshaeufigkeit der weichen Warnung w... |
| `STATUS_RDC_GEN3_LESEN` | `0xDCD4` | 22 | read | `RES_0XDCD4` | Status Abfrage |
| `STATUS_MESSDATENBLOCK_GEN3_1` | `0xDCD5` | 22 | read | `RES_0XDCD5` | Mit dem Job STATUS_MESSDATENBLOCK_GEN3_1 werden die Daten aus dem Messdatenblock 1 gelesen. Die Zuordn... |
| `STATUS_MESSDATENBLOCK_GEN3_2` | `0xDCD6` | 22 | read | `RES_0XDCD6` | Mit dem Job STATUS_MESSDATENBLOCK_GEN3_2 werden die Daten aus dem Messdatenblock 2 gelesen. Die Zuordn... |
| `STATUS_MESSDATENBLOCK_GEN3_3` | `0xDCD7` | 22 | read | `RES_0XDCD7` | Mit dem Job STATUS_MESSDATENBLOCK_GEN3_3 werden die Daten aus dem Messdatenblock 3 gelesen. Die Zuordn... |
| `STATUS_MESSDATENBLOCK_GEN3_4` | `0xDCD8` | 22 | read | `RES_0XDCD8` | Mit dem Job STATUS_MESSDATENBLOCK_GEN3_4 werden die Daten aus dem Messdatenblock 4 gelesen. Die Zuordn... |
| `STATUS_RE_LESEN_DRUCKCODIERUNG` | `0xDCD9` | 22 | read | `RES_0XDCD9` | Auslesen Druckcodierung |
| `STATUS_HS_WARNEREIGNIS_GEN3_1` | `0xDCDA` | 22 | read | `RES_0XDCDA` | Auslesen eines Warnereignisses des Historienspeichers. Warnereignis 1 |
| `STATUS_HS_WARNEREIGNIS_GEN3_2` | `0xDCDB` | 22 | read | `RES_0XDCDB` | Auslesen eines Warnereignisses des Historienspeichers. Warnereignis 2 |
| `STATUS_HS_WARNEREIGNIS_GEN3_3` | `0xDCDC` | 22 | read | `RES_0XDCDC` | Auslesen eines Warnereignisses des Historienspeichers. Warnereignis 3 |
| `STATUS_HS_KALIBRIEREREIGNIS_GEN3` | `0xDCDE` | 22 | read | `RES_0XDCDE` | Auslesen eines Kalibrierereignisses des Historienspeichers. |
| `STATUS_HS_INAKTIVEREIGNIS_GEN3` | `0xDCDF` | 22 | read | `RES_0XDCDF` | Auslesen eines Inaktivereignisses des Historienspeichers. Inaktivereignis 1 |
| `STEUERN_SOLLDRUCK_VORGEBEN` | `0xDCEE` | 2E | **WRITE - DO NOT USE** | `ARG_0XDCEE` | Vorgabe Sollwert Reifendruck |
| `STATUS_HS_INAKTIVEREIGNIS_GEN3_DATUM` | `0xDD4C` | 22 | read | `RES_0XDD4C` | Ergaenzung zum Datum inaktives Ereignis |
| `STATUS_HS_INAKTIV_ZAEHLER_LESEN` | `0xDD4D` | 22 | read | `SG_FUNKTIONEN (inline)` | Zähler für Inaktiv-Ereignisse |
| `STATUS_HS_KALIBRIEREREIGNIS_GEN3_DATUM` | `0xDD4E` | 22 | read | `RES_0XDD4E` | Datum fuer Kalibrierereignisse |
| `STATUS_HS_KALIBRIER_ZAEHLER_LESEN` | `0xDD4F` | 22 | read | `SG_FUNKTIONEN (inline)` | Zähler für Kalibrierereignisse |
| `STATUS_HS_WARNEREIGNIS_GEN3_1_DATUM` | `0xDD50` | 22 | read | `RES_0XDD50` | Datum fuer Warnereignis 1 |
| `STATUS_HS_WARNEREIGNIS_GEN3_2_DATUM` | `0xDD51` | 22 | read | `RES_0XDD51` | Datum fuer Warnereignis 2 |
| `STATUS_HS_WARNEREIGNIS_GEN3_3_DATUM` | `0xDD52` | 22 | read | `RES_0XDD52` | Datum fuer Warnereignis 3 |
| `STATUS_HS_WARNEREIGNIS_RUECKNAHME` | `0xDD53` | 22 | read | `RES_0XDD53` | Rücknahme Warnung |
| `STATUS_HS_WARN_RUECKNAHME_ZAEHLER_LESEN` | `0xDD54` | 22 | read | `SG_FUNKTIONEN (inline)` | Zähler für Warnungsrücknahmen durch Luftnachfüllen oder Radtausch. |
| `STATUS_APPLBOTSCHAFT_AKTIV` | `0xDD55` | 22 | read | `SG_FUNKTIONEN (inline)` | Applikationsbotschaft 7D4 ein/ausgeschaltet |
| `STATUS_MESSDATENBLOCK_AK_1` | `0xDD56` | 22 | read | `RES_0XDD56` | Ergaenzung fuer Messdatenblock 1 wegen AK Protokoll |
| `STATUS_MESSDATENBLOCK_AK_2` | `0xDD57` | 22 | read | `RES_0XDD57` | Ergaenzung fuer Messdatenblock 2 wegen AK Protokoll |
| `STATUS_MESSDATENBLOCK_AK_3` | `0xDD58` | 22 | read | `RES_0XDD58` | Ergaenzung fuer Messdatenblock 3 wegen AK Protokoll |
| `STATUS_MESSDATENBLOCK_AK_4` | `0xDD59` | 22 | read | `RES_0XDD59` | Ergaenzung fuer Messdatenblock 4 wegen AK Protokoll |

### Per-result detail for the pressure-bearing DIDs

#### `0xDCD5` - `STATUS_MESSDATENBLOCK_GEN3_1` (svc 22)

| Result | Unit | L/H | Type | MUL | DIV | ADD | Enum | Invalid | Description (German, verbatim) |
|---|---|---|---|---|---|---|---|---|---|
| `STAT_RE_IDENTIFIER` | 0-n | - | unsigned long | 1.0 | 1.0 | 0.0 | - | - | Radelektronik Identifier |
| `STAT_RAD_POSITION_NR` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_RAD_POSITION_NR` | - | Ausgelesene Radposition des Identifiers (Messblock) wurde vom SG der jeweiligen Position ... |
| `STAT_LETZTER_REIFENDRUCKWERT_WERT` | bar | - | int | 1.0 | 1000.0 | 0.0 | - | - | Letzer gültiger Reifendruckwert der vom ausgewählten Rad zurückgeliefert wird |
| `STAT_LETZTER_REIFENTEMPERATURWERT_WERT` | °C | - | char | 1.0 | 1.0 | 0.0 | - | - | Letzte gültige Reifentemperatur des ausgewählten Rads |
| `STAT_SOLLDRUCK_WERT` | bar | - | int | 1.0 | 1000.0 | 0.0 | - | - | Vorgegebener Solldruck des ausgewählten Rads |
| `STAT_GUTEMPFAENGE` | 0-n | - | unsigned int | 1.0 | 1.0 | 0.0 | - | - | Anzahl korrekt empfangener Telegramme vom ausgewählten Rad |
| `STAT_AUSBEUTE` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | - | - | Telegrammausbeute vom ausgewählten Rad in Prozent |
| `STAT_RSSI_PEGEL` | 0-n | - | int | 1.0 | 1.0 | 0.0 | - | - | RSSI - Pegel der ID [Einheit: AD Wandler-Einheiten] |
| `STAT_RESTLEBENSDAUER` | 0-n | - | int | 1.0 | 1.0 | 0.0 | - | - | Verbleibende Restlebensdauer der Batterie am Radsensor in Monaten |
| `STAT_RADELEKTRONIK_STATUS` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | - | - | Status Meldung der Radelektronik des angewählten Rads. |
| `STAT_HARTE_WARNUNG_AKTIV` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_AKTIV_INAKTIV` | - | Pannen Warnung vom angewählten Rad, 0= Inaktiv, 1 = aktiv, FF = Signal unbekannt |
| `STAT_POS_CHANGED` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_CHANGED` | - | Radelektronik ID vom angewählten Rad hat sich geändert, 0 = nicht geändert, 1 = geändert,... |
| `STAT_RE_OVERHEAT_AKTIV` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_AKTIV_INAKTIV` | - | Überhitzungsmeldung der Radelektronik vom angewählten Rad, 0 = Inaktiv, 1 = aktiv, FF = S... |
| `STAT_DREHRICHTUNG` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_RAD_DREHRICHTUNG` | - | Drehrichtung des Rades  0=Stillstand 1=rechts 2=links 3=unbekannt 255=nicht definiert |
| `STAT_FOLGEAUSFALL` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | - | - | Anzahl Zeitintervalle (typ. 60s) seit letztem Telegrammempfang |

#### `0xDCD9` - `STATUS_RE_LESEN_DRUCKCODIERUNG` (svc 22)

| Result | Unit | L/H | Type | MUL | DIV | ADD | Enum | Invalid | Description (German, verbatim) |
|---|---|---|---|---|---|---|---|---|---|
| `STAT_RE_IDENTIFIER_RE0_WERT` | HEX | high | unsigned long | - | - | - | - | - | Identifier Radelektronik RE0 |
| `STAT_REIFENDRUCK_RE0_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Reifendruckwert Radelektronik RE0 (-9.999 bar => ungueltig) |
| `STAT_RESTLEBENSDAUER_RE0_WERT` | - | high | int | 1.0 | 1.0 | 0.0 | - | raw -999 | Restlebensdauer Radelektronik RE0 in Monaten (-999 Monate => ungueltig) |
| `STAT_EMPFANGSZAEHLER_RE0_WERT` | - | high | unsigned char | 1.0 | 1.0 | 0.0 | - | raw 255 | Empfangszaehler Radelektronik RE0 (255 => ungueltig) |
| `STAT_RE_IDENTIFIER_RE1_WERT` | HEX | high | unsigned long | - | - | - | - | - | Identifier Radelektronik RE1 |
| `STAT_REIFENDRUCK_RE1_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Reifendruckwert Radelektronik RE1 (-9.999 bar => ungueltig) |
| `STAT_RESTLEBENSDAUER_RE1_WERT` | - | high | int | 1.0 | 1.0 | 0.0 | - | raw -999 | Restlebensdauer Radelektronik RE1 in Monaten (-999 Monate => ungueltig) |
| `STAT_EMPFANGSZAEHLER_RE1_WERT` | - | high | unsigned char | 1.0 | 1.0 | 0.0 | - | raw 255 | Empfangszaehler Radelektronik RE1 (255 => ungueltig) |
| `STAT_RE_IDENTIFIER_RE2_WERT` | HEX | high | unsigned long | - | - | - | - | - | Identifier Radelektronik RE2 |
| `STAT_REIFENDRUCK_RE2_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Reifendruckwert Radelektronik RE2 (-9.999 bar => ungueltig) |
| `STAT_RESTLEBENSDAUER_RE2_WERT` | - | high | int | 1.0 | 1.0 | 0.0 | - | raw -999 | Restlebensdauer Radelektronik RE2 in Monaten (-999 Monate => ungueltig) |
| `STAT_EMPFANGSZAEHLER_RE2_WERT` | - | high | unsigned char | 1.0 | 1.0 | 0.0 | - | raw 255 | Empfangszaehler Radelektronik RE2 (255 => ungueltig) |
| `STAT_RE_IDENTIFIER_RE3_WERT` | HEX | high | unsigned long | - | - | - | - | - | Identifier Radelektronik RE3 |
| `STAT_REIFENDRUCK_RE3_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Reifendruckwert Radelektronik RE3 (-9.999 bar => ungueltig) |
| `STAT_RESTLEBENSDAUER_RE3_WERT` | - | high | int | 1.0 | 1.0 | 0.0 | - | raw -999 | Restlebensdauer Radelektronik RE3 in Monaten (-999 Monate => ungueltig) |
| `STAT_EMPFANGSZAEHLER_RE3_WERT` | - | high | unsigned char | 1.0 | 1.0 | 0.0 | - | raw 255 | Empfangszaehler Radelektronik RE3 (255 => ungueltig) |
| `STAT_RE_IDENTIFIER_RE4_WERT` | HEX | high | unsigned long | - | - | - | - | - | Identifier Radelektronik RE4 |
| `STAT_REIFENDRUCK_RE4_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Reifendruckwert Radelektronik RE4 (-9.999 bar => ungueltig) |
| `STAT_RESTLEBENSDAUER_RE4_WERT` | - | high | int | 1.0 | 1.0 | 0.0 | - | raw -999 | Restlebensdauer Radelektronik RE4 in Monaten (-999 Monate => ungueltig) |
| `STAT_EMPFANGSZAEHLER_RE4_WERT` | - | high | unsigned char | 1.0 | 1.0 | 0.0 | - | raw 255 | Empfangszaehler Radelektronik RE4 (255 => ungueltig) |
| `STAT_RE_IDENTIFIER_RE5_WERT` | HEX | high | unsigned long | - | - | - | - | - | Identifier Radelektronik RE5 |
| `STAT_REIFENDRUCK_RE5_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Reifendruckwert Radelektronik RE5 (-9.999 bar => ungueltig) |
| `STAT_RESTLEBENSDAUER_RE5_WERT` | - | high | int | 1.0 | 1.0 | 0.0 | - | raw -999 | Restlebensdauer Radelektronik RE5 in Monaten (-999 Monate => ungueltig) |
| `STAT_EMPFANGSZAEHLER_RE5_WERT` | - | high | unsigned char | 1.0 | 1.0 | 0.0 | - | raw 255 | Empfangszaehler Radelektronik RE5 (255 => ungueltig) |
| `STAT_RE_IDENTIFIER_RE6_WERT` | HEX | high | unsigned long | - | - | - | - | - | Identifier Radelektronik RE6 |
| `STAT_REIFENDRUCK_RE6_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Reifendruckwert Radelektronik RE6 (-9.999 bar => ungueltig) |
| `STAT_RESTLEBENSDAUER_RE6_WERT` | - | high | int | 1.0 | 1.0 | 0.0 | - | raw -999 | Restlebensdauer Radelektronik RE6 in Monaten (-999 Monate => ungueltig) |
| `STAT_EMPFANGSZAEHLER_RE6_WERT` | - | high | unsigned char | 1.0 | 1.0 | 0.0 | - | raw 255 | Empfangszaehler Radelektronik RE6 (255 => ungueltig) |
| `STAT_RE_IDENTIFIER_RE7_WERT` | HEX | high | unsigned long | - | - | - | - | - | Identifier Radelektronik RE7 |
| `STAT_REIFENDRUCK_RE7_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Reifendruckwert Radelektronik RE7 (-9.999 bar => ungueltig) |
| `STAT_RESTLEBENSDAUER_RE7_WERT` | - | high | int | 1.0 | 1.0 | 0.0 | - | raw -999 | Restlebensdauer Radelektronik RE7 in Monaten (-999 Monate => ungueltig) |
| `STAT_EMPFANGSZAEHLER_RE7_WERT` | - | high | unsigned char | 1.0 | 1.0 | 0.0 | - | raw 255 | Empfangszaehler Radelektronik RE7 (255 => ungueltig) |

#### `0xDCDE` - `STATUS_HS_KALIBRIEREREIGNIS_GEN3` (svc 22)

| Result | Unit | L/H | Type | MUL | DIV | ADD | Enum | Invalid | Description (German, verbatim) |
|---|---|---|---|---|---|---|---|---|---|
| `STAT_KILOMETERSTAND_WERT` | km | - | long | 1.0 | 1.0 | 0.0 | - | raw -999999 | Kilometerstand (-999999 km => ungueltig) |
| `STAT_SYSTEMFLAGS_WERT` | HEX | - | unsigned long | 1.0 | 1.0 | 0.0 | - | - | Systemflags |
| `STAT_RADPOSITION_RE0` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_RAD_POSITION_NR` | - | Radposition Radelektronik RE0 |
| `STAT_BEFUELLDRUCK_RE0_WERT` | bar | - | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Befuelldruckwert  Radelektronik RE0 (-9.999 bar => ungueltig) |
| `STAT_BEFUELLTEMPERATUR_RE0_WERT` | °C | - | char | 1.0 | 1.0 | 0.0 | - | raw -99 | Befuelltemperaturwert Radelektronik RE0 (-99 °C => ungueltig) |
| `STAT_RADPOSITION_RE1` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_RAD_POSITION_NR` | - | Radposition Radelektronik RE1 |
| `STAT_BEFUELLDRUCK_RE1_WERT` | bar | - | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Befuelldruckwert Radelektronik RE1 (-9.999 bar => ungueltig) |
| `STAT_BEFUELLTEMPERATUR_RE1_WERT` | °C | - | char | 1.0 | 1.0 | 0.0 | - | raw -99 | Befuelltemperaturwert Radelektronik RE1 (-99 °C => ungueltig) |
| `STAT_RADPOSITION_RE2` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_RAD_POSITION_NR` | - | Radposition Radelektronik RE2 |
| `STAT_BEFUELLDRUCK_RE2_WERT` | bar | - | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Befuelldruckwert Radelektronik RE2 (-9.999 bar => ungueltig) |
| `STAT_BEFUELLTEMPERATUR_RE2_WERT` | °C | - | char | 1.0 | 1.0 | 0.0 | - | raw -99 | Befuelltemperaturwert Radelektronik RE2 (-99 °C => ungueltig) |
| `STAT_RADPOSITION_RE3` | 0-n | - | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RDC_RAD_POSITION_NR` | - | Radposition Radelektronik RE3 |
| `STAT_BEFUELLDRUCK_RE3_WERT` | bar | - | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Befuelldruckwert Radelektronik RE3 (-9.999 bar => ungueltig) |
| `STAT_BEFUELLTEMPERATUR_RE3_WERT` | °C | - | char | 1.0 | 1.0 | 0.0 | - | raw -99 | Befuelltemperaturwert Radelektronik RE3 (-99 °C => ungueltig) |

#### `0xDD53` - `STATUS_HS_WARNEREIGNIS_RUECKNAHME` (svc 22)

| Result | Unit | L/H | Type | MUL | DIV | ADD | Enum | Invalid | Description (German, verbatim) |
|---|---|---|---|---|---|---|---|---|---|
| `STAT_DATUM_WERT` | d | high | string[9] | 1.0 | 1.0 | 0.0 | - | 99.99.99 | Datum zum Warnereignis_Ruecknahme. 99.99.99 => ungültig |
| `STAT_UHRZEIT_WERT` | h | high | string[9] | 1.0 | 1.0 | 0.0 | - | 99.99.99 | Uhrzeit zum Warnereignis_Ruecknahme. 99.99.99 => ungültig |
| `STAT_KILOMETERSTAND_WERT` | km | high | long | 1.0 | 1.0 | 0.0 | - | raw -999999 | Kilometerstand (-999999 km => ungueltig) |
| `STAT_SYSTEMFLAGS_WERT` | HEX | - | unsigned long | 1.0 | 1.0 | 0.0 | - | - | Systemflags |
| `STAT_RADPOSITION_RE0` | 0-n | high | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RE_RADPOSITION` | - | Radposition Radelektronik RE0 |
| `STAT_BEFUELLDRUCK_RE0_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Befuelldruckwert  Radelektronik RE0 (-9.999 bar => ungueltig) |
| `STAT_BEFUELLTEMPERATUR_RE0_WERT` | °C | high | char | 1.0 | 1.0 | 0.0 | - | raw -99 | Befuelltemperaturwert Radelektronik RE0 (-99 °C => ungueltig) |
| `STAT_RADPOSITION_RE1` | 0-n | high | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RE_RADPOSITION` | - | Radposition Radelektronik RE1 |
| `STAT_BEFUELLDRUCK_RE1_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Befuelldruckwert  Radelektronik RE1(-9.999 bar => ungueltig) |
| `STAT_BEFUELLTEMPERATUR_RE1_WERT` | °C | high | char | 1.0 | 1.0 | 0.0 | - | raw -99 | Befuelltemperaturwert Radelektronik RE1 (-99 °C => ungueltig) |
| `STAT_RADPOSITION_RE2` | 0-n | high | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RE_RADPOSITION` | - | Radposition Radelektronik RE2 |
| `STAT_BEFUELLDRUCK_RE2_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Befuelldruckwert  Radelektronik RE2 (-9.999 bar => ungueltig) |
| `STAT_BEFUELLTEMPERATUR_RE2_WERT` | °C | high | char | 1.0 | 1.0 | 0.0 | - | raw -99 | Befuelltemperaturwert Radelektronik RE2 (-99 °C => ungueltig) |
| `STAT_RADPOSITION_RE3` | 0-n | high | unsigned char | 1.0 | 1.0 | 0.0 | `TAB_RE_RADPOSITION` | - | Radposition Radelektronik RE3 |
| `STAT_BEFUELLDRUCK_RE3_WERT` | bar | high | int | 1.0 | 1000.0 | 0.0 | - | raw -9999 | Befuelldruckwert  Radelektronik RE3 (-9.999 bar => ungueltig) |
| `STAT_BEFUELLTEMPERATUR_RE3_WERT` | °C | high | char | 1.0 | 1.0 | 0.0 | - | raw -99 | Befuelltemperaturwert Radelektronik RE3 (-99 °C => ungueltig) |

#### `0xDCEE` - `STEUERN_SOLLDRUCK_VORGEBEN` (svc 2E) - **WRITE JOB, DO NOT USE**

| Result | Unit | L/H | Type | MUL | DIV | ADD | Enum | Invalid | Description (German, verbatim) |
|---|---|---|---|---|---|---|---|---|---|
| `SOLLDRUCK` | bar | high | unsigned int | 1000.0 | 1.0 | 0.0 | - | - | Sollwert Raddruck für Radelektronik |
| `RADPOS` | 0-n | high | unsigned char | - | - | - | `TAB_RDC_RAD_POSITION_NR` | - | Position Rad |
---

## 9. What could not be determined offline

1. **Byte order of `0xDCD5-0xDCD8`** - the `L/H` column is blank for these. Big-endian
   is an inference (see section 3).
2. **Request/response framing** - the SGBD is a string/table image; the BEST/2 bytecode
   that assembles request bytes and slices the response was not decompiled. So the
   **byte offset of each result within a block response is unknown**. The result *order*
   in each `RES_*` table is the natural candidate for the field order, but that is an
   inference. Byte offsets will have to come from `_RESPONSE` on a live read.
3. **Which of the four GEN3 blocks exist on this car** - the SGBD covers up to 8 sensor
   slots and 4-5 blocks across variants; how many are populated is runtime state.
4. **Whether this ECU is reachable from the head unit** at all, and on which bus. The
   SGBD says `SG_ADR` is `-` for every entry, so the diagnostic address is supplied by
   the group file / vehicle profile, not fixed here. The RDC function may also be
   integrated into another module rather than standalone.
5. **Expected `STAT_SOLLDRUCK_WERT` value** - no observed ground truth to compare.
6. **`STAT_RADELEKTRONIK_STATUS` bit meanings** - described only as *"Status Meldung der
   Radelektronik des angewählten Rads"* with no enum table.
7. **Whether the A90 resolves to `rdcuds` or an `rdc_01`-family variant** - decidable
   only by reading `0xF150` (section 1).

---

## 10. Provenance

- Source: `C:\EC-APPS\ISTA\Ecu` on the user's Windows machine, staged read-only. File
  mtimes 2021-10-12. 19 RDC/TPM-related SGBDs examined.
- Obfuscation: single-byte XOR, key `0xF7`, re-verified per file (section 0).
- `tools/decode_sgbd.py` was used for the controls and string-level greps. The
  structured map was produced by the table-directory parser described in section 0,
  because the shipped decoder cannot recover column structure or latin-1 text.
- The car was not contacted. No `deploy.ps1`, no SSH, no diagnostic session.
