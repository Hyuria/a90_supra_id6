# Head unit and instrument cluster diagnostic map for BoostDeck (A90 / NBT Evo)

Offline reverse-engineering of BMW ISTA SGBD files. **No vehicle was touched, nothing was
deployed, no SSH, `deploy.ps1` was not run.** Source: `C:\EC-APPS\ISTA\Ecu\` (1,637 files on
disk, ISTA build dated 2021-10-12), decoded with the single-byte XOR key `0xF7`.

Machine-readable companion: `headunit_cluster.json` (same directory).

Throughout, **German strings are quoted verbatim from the SGBD**; any English wording is my
reading of them and is marked as such. A DID absent here means "not written into these
SGBDs", never "does not exist on the bus". This project **reads only** — section 7 lists
every write/actuate surface found, so it can be avoided.

---

## 0. Controls (read this before trusting anything below)

| Control | Requirement | Result |
|---|---|---|
| (d) XOR key re-verified, not assumed | key established, not taken on faith | **PASS** — scoring `JOBNAME`/`RESULT`/`STAT_`/`ARG_`/`GESCHWINDIGKEIT` hits across all 255 candidate keys: `0xF7` scores **120**, runner-up `0xD7` scores **2**, everything else 0. Same winner and same margin on `nbtevo.prg`, `komb_j29.prg`, `komb_g11.prg`, `hu_mgu.prg`, `nbt.prg`. |
| (a) Readable-string count rises from a handful to hundreds/thousands | else the decode failed and the file's result is void | **PASS** — `nbtevo.prg` 9,052 → **90,548**; `komb_j29.prg` **2 → 23,780**; `komb_g11.prg` 2 → 25,679; `hu_mgu.prg` 3 → 30,430; `nbt.prg` 35 → 34,551 |
| (b) Plausible German terms present in each reported file | else void | **PASS** — `komb_j29.prg`: 26×`verbrauch`, 18×`Kilometerstand`, 9×`Geschwindigkeit`, 7×`Reichweite`, 7×`Drehzahl`, 4×`UHRZEIT_DATUM`. `nbtevo.prg`: 31×`Kilometerstand`, 8×`Geschwindigkeit`, 3×`Drehzahl`, `GESCHWINDIGKEIT`, `KM_STAND` |
| (e) Scaling not silently blank | see §1.2 | **PASS** — 689 of 774 `komb_j29` sub-table rows and 1,008 of 1,175 `nbtevo` sub-table rows carry a numeric `MUL`. The known failure mode yields zero. |
| (f) Independent corroboration of the headline scalings | three or more unrelated files agree | **PASS** — see §4, the cross-check table: five modern cluster SGBDs by the same supplier but different revisions (3.001 / 17.002 / 5.001 / 11.002 / 10.002) carry byte-identical DIDs **and** byte-identical `MUL`/`DIV`/`ADD` for speed, rpm, odometer, outside temperature, fuel level, clock and BC |
| (g) Variant choice testable against the car, not just asserted | a runtime check exists | **PASS** — §2.3: every one of these SGBDs documents `$F150 Sub-Parameter SGBD-Index` on its `IDENT` job, and `t_grtb.prg` (controls: **2 → 6,388** readable strings, same key) carries BMW's own 615-row `ZuordnungsTabelleUDS` giving the expected index per variant. Cluster `0x60`/`0x0F27B0`\|`0x0F2820`, head unit `0x63`/`0x0F2230`. |

No control failed. Nothing below is reported from a file whose controls did not pass.

---

## 1. Method

### 1.1 File structure (this is read, not guessed)

An EDIABAS `.prg` begins `@EDIABAS OBJECT`. The **string and table payload is XOR `0xF7`;
the file header, the BEST/2 bytecode and the section pointers are not.** Ten little-endian
`uint32` section pointers sit at file offset `0x68`.

The **table directory** was the key to this extraction:

- directory header: one XORed `uint32` = table count (`komb_j29`: 150; `nbtevo`: 439)
- then one 80-byte record per table: `char[64]` name (XORed, NUL-padded), then XORed
  `uint32 data_offset`, `uint32` (zero), `uint32 columns`, `uint32 rows`
- at `data_offset`: `columns` NUL-terminated column names, then `columns × rows`
  NUL-terminated cells

Verified by reading the same row two ways — through the directory, and byte-by-byte straight
out of the decoded image at plaintext offset 1,219,534 in `komb_j29.prg`:

```
ARG|ID|RESULTNAME|INFO|EINHEIT|LABEL|L/H|DATENTYP|NAME|MUL|DIV|ADD|SG_ADR|SERVICE|ARG_TABELLE|RES_TABELLE
TACHO_WERT|0xD107|STAT_GESCHWINDIGKEIT_WERT|Effektiver Geschwindigkeitswert Veff ohne Kombitoleranz.|km/h|GESCHWINDIGKEIT|High|unsigned int|-|1.0|10.0|0.0|-|22|-|-
```

### 1.2 The short-scalar pitfall (and why this map is not affected)

`tools/decode_sgbd.py` matches printable runs of **4 or more** characters
(`[\x20-\x7e]{4,}`), which **hides three-character scalars such as `1.0` and `2.0`**. Read
from that string list, `MUL`/`DIV`/`ADD` come out silently blank. Every number in this
document was instead obtained by splitting on NUL boundaries out of the XOR-decoded bytes,
addressed through the table directory. Control (e) above is the check on that.

### 1.3 How a measurement is actually requested

These ECUs do **not** expose one job per measurement. They expose a generic job and a table:

```
JOBNAME:STATUS_LESEN
JOBCOMMENT:Lesen eines oder mehrerer Stati
JOBCOMMENT:UDS  : $22 ReadDataByIdentifier
ARG:ARGUMENT_SPALTE   ARGCOMMENT:'ARG', 'ID', 'LABEL'
ARG:STATUS            ARGCOMMENT:table SG_Funktionen ARG ID RESULTNAME RES_TABELLE ARG_TABELLE
```

So: pick a row of `SG_Funktionen`, pass its `ARG` (or its `ID`, or its `LABEL`, per
`ARGUMENT_SPALTE`), and the job raises the named results. `ID` **is** the UDS
DataIdentifier. For a single-valued DID the scaling is on the `SG_Funktionen` row itself;
for a multi-field DID the row names a `RES_TABELLE` whose rows (`RESULTNAME`, `EINHEIT`,
`L/H`, `DATENTYP`, `MASKE`, `NAME`, `MUL`, `DIV`, `ADD`, `INFO`) describe each field.

**Conversion, as the tables define it:**

> `physical = raw × MUL / DIV + ADD`

`SERVICE` column values: `22` = ReadDataByIdentifier (read), `2E` = WriteDataByIdentifier
(**WRITE**), `2F` = InputOutputControlByIdentifier (**ACTUATE**), `31` = RoutineControl
(**RUN ROUTINE**). A row reading `22;2E` is readable *and* writable — read it, never write it.

`nbtevo.prg` additionally offers `_STATUS_READDATABYIDENTIFIER` (arguments `BYTE0`, `BYTE1`
= DID MSB/LSB) and `STATUS_BLOCK_LESEN` (UDS `$2C` DynamicallyDefineDataIdentifier,
`$F300-$F3FF`), which packs several DIDs into one dynamic block — useful for a polling app
that wants several values per round trip. `komb_j29.prg` carries the same raw-DID job
`_STATUS_READDATABYIDENTIFIER` (marked `Entwicklungsjob`).

### 1.4 On the nine-field row shape

A nine-field row shape (`id`, `name_de`, `unit`, byte order, ctype, unused, `MUL`, `DIV`,
`ADD`) does occur in these files, but **here it is not the live measurement table.** In
`nbtevo` and the cluster files it is the **DTC freeze-frame descriptor set**, carried in
tables `FUMWELTTEXTE`, `IUMWELTTEXTE` and `DTCSNAPSHOTIDENTIFIER`, whose first column is
`UWNR` (*Umweltbedingungs-Nummer*, my reading: snapshot-field number) and not a readable
DataIdentifier. `komb_j29` has 56 / 13 / 9 such rows, `nbtevo` has 205. These are read
through `FS_LESEN_DETAIL`, not `STATUS_LESEN`.

That path is still worth having. `komb_j29`'s `DTCSNAPSHOTIDENTIFIER` carries verbatim:

| UWNR | UWTEXT (verbatim) | mask | MUL/DIV/ADD | My reading |
|---|---|---|---|---|
| `0x1700` | `KM_STAND` | `0xFFFFFF` | 1/1/0 | odometer at the moment the fault was stored |
| `0x1701` | `ABS_ZEIT` | `0xFFFFFFFF` | 1/1/0 | absolute time stamp |
| `0x1768` | `KM_STAND_SUP` | `0xFFFFFFFF` | 1/1/0 | odometer, wide form |
| `0x1769` | `ABS_ZEIT_SUP` | `0xFFFFFFFFFFFF` | 1/1/0 | time stamp, wide form |
| `0x1750` | `PWF_Basisnetz` | `0xFF` | 1/1/0 | vehicle power state, base network |

And `0x170C` `Batteriespannung` / `mV` / `unsigned int` / `1.0 / 1.0 / 0.0` appears in
**both** `komb_j29`'s freeze-frame table and its `SG_Funktionen` (as
`VERSORGUNGSSPANNUNG` → `STAT_VERSORGUNGSSPANNUNG_WERT`, same unit and same scaling) — two
independent tables in the same file agreeing on one DID.

---

## 2. Which cluster variant applies

### 2.1 The candidate list, filtered by what the files say about themselves

Most of the supplied candidate list is eliminated by each file's own `ECU:` line.

| File | `ECU:` line (verbatim) | Rev | Built | Verdict |
|---|---|---|---|---|
| **`komb_j29.prg`** | **`Instrumentenkombi`** | 3.001 | 2020-10-08 | **primary — see §2.2** |
| `komb_g11.prg` | `Kombinstrument` | 17.002 | 2020-08-14 | G11/G12-era proxy, near-identical vocabulary |
| `kombsp21.prg` | `Instrumentenkombination SP2021` | 10.002 | 2021-09-03 | later-platform proxy |
| `kombsp18.prg` | `Instrumentenkombination` | 11.002 | 2021-06-28 | proxy |
| `kombrdct.prg` | `Instrumentenkombi` | 5.001 | 2019-12-18 | proxy |
| `komb01.prg` | `Instrumentenkombi` | 32.005 | 2018-11-15 | F-series era; lacks `0xD122`, `0x3006`, `0x2540`, `0x401C` |
| `kombi36.prg` / `kombi361` / `kombi36c` | `Kombi E36` / `KOMBI E36C` | 2.4–2.6 | 1999 | **excluded — E36** |
| `kombi39.prg` / `kombi39c` | `KOMBI E39 (Basis)` / `KOMBI E39C, E53` | 2.10 / 2.19 | 2004 | **excluded — E39/E53** |
| `kombi46.prg` / `kombi46r` | `KOMBI E46` / `KOMBI E46 Redesign` | 2.41 / 2.10 | 2004 | **excluded — E46** |
| `kombi52.prg` | `KOMBI E52` | 2.10 | 2004 | **excluded — E52** |
| `kombi65.prg` | `Instrumenten-Kombination fuer Basis Bordnetz E65` | 2.09 | 2005 | **excluded — E65** |
| `kombi85.prg` | `KOMBI E85 ` | 2.210 | 2007 | **excluded — E85** |
| `kombi50f.prg` / `kombir50.prg` | `KOMBI R50` / `KOMBIR50` | 2.300 / 1.05 | 2004–07 | **excluded — R50 Mini** |
| `komb87.prg` | `KOMBI PL2 E8x und E9x` | 5.002 | 2013 | **excluded — E8x/E9x** |
| `x_komb17` / `x_komb18` / `x_komb50` / `x_komb53` / `x_kombhi` / `x_kombi` | `Motorrad Instrumentenkombi K17` / `K18MIU` / `K50` / `K53` / `Baukasten High` / (base) | 1.000–7.003 | 2013–21 | **excluded — motorcycle clusters** |

Every `kombi3x`–`kombi8x` candidate is a 1999–2007 E-platform cluster and every `x_komb*`
candidate is a BMW **Motorrad** cluster. None can be the cluster of a 2019–2020 G-platform
car; they also carry **zero** `SG_Funktionen` rows, which is a real property of those
pre-UDS files, not a decode failure (their string counts rise normally under the same key).

### 2.2 Why `komb_j29.prg`, and exactly how strong that is

**Evidence for it (read from the files):**

1. **Naming.** This tree names cluster and chassis SGBDs by BMW series code — `komb_g11`
   → G11, `dsc_g20` → G20, `dsc_g11`, `eps_g05`, `eps_g11`, `eps_g01`, `gws_g05`,
   `gws_g11`, `bdc_g05`, `bdc_g11`, `sas_g05`, `sas_g11`, `gsd_f90`. On that convention
   `komb_j29` reads as *instrument cluster, series J29*. It is the **only** file in all
   1,637 whose name carries `j29`.
2. **Date.** Built 2020-10-08, revision 3.001 — a young SGBD, consistent with a model line
   introduced for 2020 rather than a long-running BMW series (contrast `komb_g11` at
   revision 17.002).
3. **HUD is a cluster-hosted function in it.** `komb_j29`'s `SG_Funktionen` carries
   `HUD_AKTIVIERUNG` `0xD090`, `HUD_BILDHOEHE` `0xD08D`, `HUD_BILDROTATION` `0xD08E`,
   `STEUERN_WARPING` `0xA103`, `HUD_LOGBUCH` `0x4800`, `HUD_SW_VERSION_LESEN` `0xDA44`,
   `KOMBI_HUD_AKTIVE_WARPLISTE` `0xDA00`, `STATUS_HUD_BILDPOSITION_SCHRITTE` `0xDA0A` —
   there is no separate HUD ECU anywhere in its vocabulary. That matches a car whose HUD
   hangs off the cluster, and the Supra in question has the factory HUD.

**What is *not* evidence, stated plainly:** that `J29` is BMW's internal series code for the
Toyota A90 Supra is **outside knowledge, not a reading from these files.** `komb_j29.prg`
contains no occurrence of `J29`, `Supra`, `SUPRA`, `Toyota`, `A90`, `G29` or `Z4`. I checked.
And `psdzdata\mainseries` on this machine lists only `F001 F010 F020 F025 F056 I001 I020
K001 KE01 KS01 RR21 S15A S15C S18A U006` — **no J29 entry**, consistent with the A90 not
being an ISTA-supported vehicle. So there is no vehicle-to-SGBD mapping in this tree that
confirms the assignment. `DiagDocDb.sqlite` is not a readable SQLite database (it is in
ISTA's own container format), so it could not be cross-checked either.

**Update — see §2.3.** BMW's own series-to-SGBD assignment table (`t_grtb.prg`, table
`ZuordnungsTabelleUDS`) was located after this section was written and does assign
`KOMB_J29` to a series `J29`, separately from `G29`, with two SGBD indices. That moves the
variant choice off the filename and onto BMW's own table, and gives a runtime check.
The step from "series J29" to "A90 Supra" is still outside knowledge.

**Why the residual uncertainty does not matter for the numbers.** See §4: the DIDs and the scalings
for every priority signal are byte-identical across `komb_j29`, `komb_g11`, `kombrdct`,
`kombsp18` and `kombsp21`. Whichever of these the car actually answers as, speed is still
`0xD107` at 0.1 km/h.

---

### 2.3 Variant verification at runtime — DID `0xF150`, and what it settles

**Every one of these SGBDs documents the check.** The `IDENT` job in `nbtevo.prg`,
`komb_j29.prg`, `komb_g11.prg`, `kombsp18.prg`, `kombsp21.prg`, `kombrdct.prg` and
`komb01.prg` carries, verbatim and identically:

```
JOBNAME:IDENT
JOBCOMMENT:Identdaten
JOBCOMMENT:UDS  : $22   ReadDataByIdentifier
JOBCOMMENT:UDS  : $F150 Sub-Parameter SGBD-Index
JOBCOMMENT:Modus: Default
RESULT:ID_SG_ADR      RESULTCOMMENT:Steuergeraeteadresse
RESULT:ID_SGBD_INDEX  RESULTCOMMENT:Index zur Erkennung der SG-Variante
```

My reading: read DID `0xF150` and you get back the ECU's diagnostic address and an **SGBD
index** whose purpose is stated outright — *index for recognising the ECU variant*. So the
collector can verify it is talking to the variant we think it is before trusting any other
DID. **Do this first in BoostDeck's start-up sequence.** It is service `22`, read-only.

### The index-to-variant table

The group files say where the mapping lives. `g_kombi.grp`'s `ECUCOMMENT` reads verbatim
`table ZuordnungsTabelleUDS in T_GRTB.PRG` (and `d_kombi.grp`'s reads
`table ZuordnungsTabelle in T_GRTB.PRG`). `t_grtb.prg` is a table-only SGBD — no ECU, no
jobs — carrying seven assignment tables. Controls on it: **2 → 6,388** readable strings
under the same `0xF7` key, `ZuordnungsTabelleUDS` 615 rows, columns
`ADR_INDEX | SGBD | GRUPPE | BAUREIHE | STEUERGERAET | VERANTWORTUNG`. `ADR_INDEX` holds
two fields: the diagnostic address, then the SGBD index.

Expected `0xF150` values for the ECUs in this report (verbatim rows):

| Address | SGBD index | SGBD | `BAUREIHE` | `STEUERGERAET` (verbatim) |
|---|---|---|---|---|
| `0x60` | **`0x0F27B0`** | `KOMB_J29` | **`J29`** | `Instrumentenkombi (APIX)` |
| `0x60` | **`0x0F2820`** | `KOMB_J29` | **`J29`** | `Instrumentenkombi (OABR)` |
| `0x63` | **`0x0F2230`** | `NBTEVO` | `F23` | `Next Big Thing Evolution NBTevo (NBT Nachfolger)` |
| `0x60` | `0x0F2270` | `KOMB_G11` | `G11` | `Instrumentenkombi Bosch High` |
| `0x60` | `0x0F2280` | `KOMB_G11` | `G11` | `Instrumentenkombi JCI Mid (APIX)` |
| `0x60` | `0x0F2360` | `KOMB_G11` | `G11` | `Instrumentenkombi Basis` |
| `0x60` | `0x0F24C0` | `KOMB_G11` | `G30` | `Instrumentenkombi JCI Mid (OABR)` |
| `0x60` | `0x0F2540` | `KOMB_G11` | `F90` | `Instrumentenkombi Bosch M-Variante` |
| `0x60` | `0x0F2390` | `KOMB_G11` | `RR11` | `Instrumentenkombi RR` |
| `0x60` | `0x0F2800` | `KOMBSP18` | `G20` | `Instrumentenkombi Basis ServicePack 2018` |
| `0x60` | `0x0F2710` | `KOMBSP18` | `G15` | `Instrumentenkombi High Gen 4.1` |
| `0x60` | `0x0F1160` | `KOMB01` | `F01` | `Instrumentenkombi` |
| `0x63` | `0x0F1A30` | `NBT` | `F10` | `Next Big Thing NBT (CIC Nachfolger)` |
| `0x63` | `0x0F25B0` | `HU_MGU` | `G05` | `Head Unit - Media Graphics Unit` |
| `0x63` | `0x0F2330` | `ENAVEVO` | `G30` | `Entry Nav Evolution ENAVevo (Entry Nav Nachfolger)` |

So: **cluster at diagnostic address `0x60`, head unit at `0x63`.** If `0xF150` on the
cluster returns `0x0F27B0` or `0x0F2820`, it is `KOMB_J29` and §4's scaling applies exactly.
All 34 rows for the ECUs in this report are in the JSON at
`variant_verification_f150.expected_for_our_ecus`.

### This substantially settles §2.2

`ZuordnungsTabelleUDS` is BMW's own series-to-SGBD assignment table, and in it:

- **`J29` is a real series code**, one of 74 in the table, listed alongside `G01 G05 G07
  G11 G12 G14 G15 G20 G23 G29 G30 …` — and listed **separately from `G29`**.
- **`KOMB_J29` is assigned to `J29` and to nothing else**, and it is the **only ECU of any
  kind** assigned to `J29` anywhere in the table. No other cluster is assigned to `J29`, and
  `KOMB_J29` is not assigned to any other series.
- For contrast the only `G29` row in the whole table is
  `24 0F27A0 | CVM_G29 | G_CVM | G29 | Cabrio Verdeck Modul` — **SGBD index `0x0F27A0`,
  adjacent to `KOMB_J29`'s `0x0F27B0`**, i.e. the two series were indexed side by side in
  the same development window.

That is the data-internal answer to "is this the right cluster": the file is BMW's cluster
for a series `J29` whose index sits immediately beside the Z4's, and ISTA ships no other
`J29` ECU at all — consistent with a single-ECU series footprint for a car BMW builds the
cluster for but does not sell. **It still does not name Toyota, Supra or A90 anywhere**, so
the final step from "series J29" to "A90 Supra" remains outside knowledge, not a reading.
But the variant choice no longer rests on the filename: it rests on BMW's own assignment
table, and §2.3 gives the collector a way to confirm it against the car in one read.

---

## 3. `nbtevo.prg` — the head unit our code runs on

```
ECU:Next Big Thing Evolution
ORIGIN:BMW EI60 Hr.Weber
REVISION:24.002
AUTHOR:TelemotiveAG EI60 Hr.Ramdedovic, TelemotiveAG EI60 Hr.Schmidt
built Wed Dec 18 16:50:09 2019
```

6,594,033 bytes · **128 jobs** · **439 tables** · **197 `SG_Funktionen` rows**.

### 3.1 What is genuinely useful to an app running on this box

**Vehicle motion — `STATUS_SPEED`, DID `0xD030`, service `22` (read only).**
`INFO` verbatim: `Liest die die Geschwindigkeitssignale vom Bus und vom GPS Empänger.`
(my reading: reads the speed signals from the bus and from the GPS receiver). All seven
fields are `signed int`, `MUL/DIV/ADD = 1.0/1.0/0.0`, i.e. **1 km/h per bit, no offset**:

| Result name | Unit | `INFO` verbatim | My reading |
|---|---|---|---|
| `STAT_WHEEL1_SENSOR_SPEED_WERT` | `km/h` | `Geschwindigkeit am Rad 1` | wheel 1 speed |
| `STAT_WHEEL2_SENSOR_SPEED_WERT` | `km/h` | `Geschwindigkeit am Rad 2` | wheel 2 speed |
| `STAT_WHEEL3_SENSOR_SPEED_WERT` | `km/h` | `Geschwindigkeit am Rad 3` | wheel 3 speed |
| `STAT_WHEEL4_SENSOR_SPEED_WERT` | `km/h` | `Geschwindigkeit am Rad 4` | wheel 4 speed |
| `STAT_COMBINED_SENSOR_SPEED_WERT` | `km/h` | `Kombinierte Geschwindigkeit der Radsensoren` | combined wheel-sensor speed |
| `STAT_GPS_SPEED_WERT` | `km/h` | `Geschwindigkeit basierend auf das GPS-Signal.` | GPS-derived speed |
| `STAT_SPEED_DIFFERENCE_PERCENT_WERT` | `%` | `Abweichung in Prozent zwischen den Geschwindigkeiten, die mit den Radsensoren bzw. mittels GPS erfasst wurden` | wheel-vs-GPS disagreement |

No invalid-value sentinel is documented for any of these seven. **Per-wheel speed from the
head unit itself is the single most valuable thing in this file** for a track app — it is
four-corner wheel speed without going to the DSC, on the ECU the code already runs on.

**Gear — `STATUS_DIRECTION`, DID `0xD031`, service `22`.** `INFO`:
`Ausgabe der aktuellen Gang-Position`. Two `unsigned char` fields, `1.0/1.0/0.0`:
`STAT_DIRECTION` via table `TGearType` (`0x00` `Rückwärts-Gang`, `0x01` `Vorwärts-Gang`,
`0x02` `Leerlauf`, **`0xFF` `Nicht definiert`** = the sentinel), and `STAT_DIRECTION_SOURCE`
via `TDirectionSource` (`0x00` `Getriebe`, `0xFF` `nicht definiert`). My reading:
direction of travel only — reverse / forward / neutral — **not the selected gear number**.

**GPS.** Dedicated jobs rather than table rows:
`STATUS_GPS_POSITION` → `STAT_GPS_POSITION_LATITUDE`, `..._LONGITUDE`, `..._HEIGHT` (all
`string`), plus `STAT_GPS_POSITION_VALIDITY` with table `TGpsPositionValidity`
(`0x00` `GPS Position ist gueltig`, `0x01` `GPS Position ist nicht gueltig`, `0xFF`
`Nicht definiert`). `STATUS_GPS_TIME` → `STAT_GPS_TIME_DATE` (`string`, `GPS date and time`)
with `TGpsTimeValidity` (`0x00` `Zeit ist gueltig`, `0x01` `Zeit ist nicht gueltig`, `0xFF`).
Supporting table rows: `STATUS_GPS_DILUTION_OF_POSITION` `0xD032`
(`STAT_GPS_PDOP_WERT` / `HDOP` / `VDOP`, `unsigned char`, `1.0/1.0/0.0`),
`STATUS_GPS_SATINFO` `0xD034` (`STAT_NUMBER_VISIBLE_SATS_WERT`,
`STAT_NUMBER_TRACKED_SATS_WERT`, then per-satellite ID / status / SNR / azimuth / elevation
/ ephemeris for 16 satellites), `STATUS_GPS` `0xD038`, `STATUS_EXT_GYROSIGNAL` `0xD03E`,
`STATUS_NAVI_CALIBRATION` `0xD03D`.

**Head-unit health and environment — all service `22`:**

| ARG | DID | Field (verbatim) | Unit | MUL/DIV/ADD | Sentinel (verbatim) |
|---|---|---|---|---|---|
| `STATUS_ANALOG_TEMPERATUR` | `0xD026` | `STAT_TEMP_FOT_WERT` `liefert die Temperatur des Fibre Optical Transceivers (FOT). Bereich: -127,&,127` | `°C` | 1.0/1.0/0.0 | — |
| | | `STAT_TEMP_ENDSTU_WERT` (amplifier stage) | `°C` | 1.0/1.0/0.0 | — |
| | | `STAT_TEMP_GYRO_WERT`, `STAT_TEMP_MOD_WERT` (`normalerweise prozessornah`), `STAT_TEMP_HDD_WERT`, `STAT_TEMP_DVD_WERT` | `°C` | 1.0/1.0/0.0 | — |
| `STATUS_SENSOR_WERTE` | `0x400A` | `STAT_AMB_SENSOR_WERT` `Ambient brightness of the local CID sensor (Lux). Range: [0x0000…0x03E8] 0…1000 Lux` | `lx` | 1.0/1.0/0.0 | **`0xFFFF invalid or sensor not implemented`** |
| | | `STAT_BL_TEMP_WERT` `Currently measured temperature of the backlight temperature sensor. Range: [0xD8…0x78] -40°C bis 120°C` | `°C` | 1.0/1.0/0.0 | **`0x80 -128°C Sensor Failure`** |
| | | `STAT_VCC_VOLTAGE_WERT` `Vcc voltage of the CID in steps of 1/10 V` | — (tenths of a volt per the `INFO`) | 1.0/1.0/0.0 | **`0xFFFF invalid`** |
| `CID_PHOTOSENSOR` | `0xD5CB` | `STAT_PHOTOSENSOR_CID_WERT` | `lx` | 1.0/1.0/0.0 | — |
| `CID_TEMP_BACKLIGHT` | `0xD5CC` | `STAT_TEMP_BACKLIGHT_WERT` | `°C` | 1.0/1.0/0.0 | — |
| `CID_HELLIGKEIT_SOLLWERT` | `0xD5CD` | `STAT_HELLIGKEIT_SOLL_WERT` | `%` | 1.0/1.0/0.0 | — |
| `CID_HELLIGKEIT_ISTWERT` | `0xD5CE` | `STAT_HELLIGKEIT_IST_WERT` | `%` | 1.0/1.0/0.0 | — |
| `CID_EINGANGSWERTE_LESEN` | `0xD5CF` | `STAT_DIMMRAD_WERT` `Dimmrad-Stellung [uint8, 0..254 = 0-100%, …] (Signal CTR_ILUM_SW)` | — | 1.0/1.0/0.0 | **`255 = FF = Ungültig, Fehlerwert`** |
| | | `STAT_HELLIGKEIT_KOMBI_WERT` `Helligkeitswert I-Kombi-Helligkeits-Sensor [uint8, 0..254 = 0-100%, …] (Signal DSTN_LCD_LUM)` | — | 1.0/1.0/0.0 | **`255 = FF = Ungültig, Fehlerwert`** |
| | | `STAT_OFFSET_HELLIGKEIT_WERT` `Offset Helligkeit [sint8, -127..+127 = -100..+100%, …] (Signal OFFS_BRIG_FRT von Head Unit)` | — | 1.0/1.0/0.0 | **`128 = Ungültig, Fehlerwert`** |
| | | `STAT_DAEMPFUNG_LCD_WERT` `Dämpfung LCD Leuchtdichte [uint8, 0..240 = schnell..langsam, 241..254 = sprunghaft …] (Signal DMPNG_LCD_LUM)` | — | 1.0/1.0/0.0 | **`255 = FF = Ungültig, Fehlerwert`** |
| `STATUS_TIME_AFTER_STARTUP` | `0xD092` | `STAT_TIME_AFTER_START_UP_WERT` `Werte von 0-255 [s] … seit dem Hochstarten (Aufwecken)` | `s` | 1.0/1.0/0.0 | — |
| | | `STAT_TIME_AFTER_POWER_DOWN_AVAILABLE_WERT`, `STAT_TIME_AFTER_FULLY_OPERATIONAL_WERT` | `s` | 1.0/1.0/0.0 | **`-1 bedeutet 'noch nicht erreicht'`** |
| `STATUS_DRIVE_HDD` | `0xD007` | `STAT_FREE_DISKSPACE_HDD_PERCENT_WERT` + per-partition (16 partitions) | `%` / MByte | 1.0/1.0/0.0 | — |
| `STATUS_MEMORY_USAGE` | `0xD00A` | `STAT_MEMORYSPACE_FLASH_KBYTE_WERT`, `STAT_FREE_MEMORYSPACE_RAM_KBYTE_WERT`, `…_PERCENT_WERT` | kByte / `%` | 1.0/1.0/0.0 | — |
| `STATUS_LIFECYCLE` | `0x1735` | `STAT_LIFECYCLE` | `0-n` | — | — |
| `STATUS_ADAS` | `0xD067` | `STAT_LIFECYCLE_DURATION_WERT` `Dauer des Lifecycles in Minuten`, plus resync counters per driver-assistance ECU (ACC, Night Vision, LDM, ICM Q/L, KAFAS, FLA, FRMFA) and NavGraph message counters | — | 1.0/1.0/0.0 | — |
| `STATUS_SWUP_INSTALLATION_HISTORY` | `0xD01E` | `STAT_HISTORY_1..8_KILOMETER_WERT` `Kilometerstand bei der Operation N. Historyeintrag` | `km` | 1.0/1.0/0.0 | **`0xFFFFFFFF für ungültig`** |

Dedicated read jobs worth noting (not table rows): `STATUS_VERSORGUNGSSPANNUNG` →
`STAT_MILLI_VOLT_WERT` (`Spannung in milliVolt`) with a companion `STAT_MILLI_VOLT_EINH`
unit string; `STATUS_FOT_TEMPERATUR` → `STAT_FOT_TEMP_CELSIUS` `Temperatur am FOT des SG in
Celsius -128 C bis +127 C` with the sentinel stated verbatim as `hierbei -128 C bedeutet
ungültig (0xFF)`, plus `STAT_FOT_TEMP_FAHRENHEIT` which the SGBD computes itself
(`Fahrenheit = (( Celsius × 9 ) / 5 ) + 32`); `STATUS_CPU_AUSLASTUNG` →
`STAT_CPU1_WERT` / `STAT_CPU2_WERT` `Current load of CPUn in percent`;
`STATUS_SENSOR_TEMP` (read side; its `STEUERN_` twin simulates a temperature — do not use);
`STATUS_SOFTWARENAME` → `STAT_NAME` `The actual flashed Build on the HeadUnit`;
`STATUS_HW_VARIANTE`, `STATUS_HWVARIANTE_NAME`, `STATUS_HMI_VERSION`,
`STATUS_IP_CONFIGURATION`, `STATUS_ETH_SIGNAL_QUALITY`, `STATUS_RAW_HDD_STATISTIK`
(S.M.A.R.T.), `STATUS_STATISTIC_COUNTERS`, `SERIENNUMMER_LESEN`, `HERSTELLINFO_LESEN`,
`SVK_LESEN`, `IDENT` (→ `ID_SG_ADR`, `ID_SGBD_INDEX`).

### 3.2 What `nbtevo.prg` does **not** expose

No fuel level, no fuel consumption, no range, no outside air temperature, no odometer as a
live value, no coolant or oil temperature, no engine rpm, no throttle, no steering angle, no
lateral acceleration. Its only distance figures are the service-history kilometre stamps at
`0xD01E`. **For all of those the cluster (or the DME) is the source, not the head unit.**

The full 128-job list with every argument and result, and all 197 `SG_Funktionen` rows with
their sub-tables, are in `headunit_cluster.json` under `ecus["nbtevo.prg"]` at
`detail_level: "full"`.

### 3.3 Sibling infotainment SGBDs (surveyed, kept as summary)

| File | `ECU:` line (verbatim) | Rev | Jobs | `SG_Funktionen` rows | Note |
|---|---|---|---|---|---|
| `nbt.prg` | `Next Big Thing` | 39.000 | 112 | 164 | the pre-Evo NBT; useful for comparison only |
| `hu_mgu.prg` | `Head Unit - Media Graphics Unit` | 17.001 | 92 | 181 | the iDrive 7 generation — **not** this car |
| `enavevo.prg` | `Entry Nav Evo` | 15.002 | 89 | 147 | entry trim of the same generation |
| `rseevo.prg` | `Rear Seat Entertainment NBT Evolution RSE` | 9.000 | 79 | 83 | rear screens |
| `cid_90.prg` | `CID_90 Zentrales Info Display` | 3.000 | 59 | **0** | 2008 pre-UDS display; zero DID rows is a real property of the file, not a decode failure |
| `zbe7.prg` | `Zentrale Bedieneinheit` | 2.001 | 30 | 30 | iDrive controller |
| `gws_g05.prg` | `Bedienzentrale Mittelkonsole Gangwahlschalter` | 1.008 | 31 | 18 | gear selector |
| `hud_01.prg` | `Head-Up-Display` | 1.110 | 38 | 20 | standalone HUD ECU — **the J29 cluster has no such ECU**; HUD lives in the cluster |
| `tcb4g.prg` | `Telematic Communication Board 4G` | 1.003 | 34 | 27 | telematics |
| `cecall.prg` | `COMBOX Emergency Call` | 3.000 | 45 | 13 | eCall |

---

## 4. The cluster map — priority signals

All from `komb_j29.prg` (`ECU:Instrumentenkombi`, rev 3.001, built 2020-10-08), reached by
`STATUS_LESEN` with the given `ARG`. **`physical = raw × MUL / DIV + ADD`.**

### 4.1 Road speed — DID `0xD107`

| Field | Value |
|---|---|
| `ARG` | `TACHO_WERT` |
| `RESULTNAME` | `STAT_GESCHWINDIGKEIT_WERT` |
| `LABEL` | `GESCHWINDIGKEIT` |
| `INFO` verbatim | `Effektiver Geschwindigkeitswert Veff ohne Kombitoleranz.` |
| My reading | effective speed value V-eff, **without** the cluster's display tolerance — i.e. true road speed, not the optimistic speedo reading |
| `EINHEIT` / `DATENTYP` / `L/H` | `km/h` / `unsigned int` / `High` (big-endian) |
| `MUL` / `DIV` / `ADD` | `1.0` / `10.0` / `0.0` → **0.1 km/h per bit** |
| `SERVICE` | `22` — **read only** |
| Sentinel | none documented |

### 4.2 Engine rpm — DID `0xD106`

`ARG` `DREHZAHL_WERT` → `STAT_DREHZAHL_WERT`. `INFO`: `Ausgabe der im Kombi angezeigten
Motordrehzahl in 1/min.` (my reading: the engine speed **as displayed by the cluster**, so
it is the cluster's filtered value, not the DME's raw figure). `EINHEIT` `1/min`,
`unsigned int`, `High`, `1.0 / 1.0 / 0.0` → **1 rpm per bit**. Service `22`. No sentinel.

### 4.3 Fuel level — DID `0xD11F`

`ARG` `TANKINHALT`, service `22`, `RES_TABELLE` `RES_0xD11F_D`. `INFO` verbatim:
`Rückgabe der Literwerte der Tank-Hebelgeber 1 und 2, Summenwert ungedämpft und gedämpft
sowie Tankphase.`

| `RESULTNAME` | `EINHEIT` | `DATENTYP` | MUL/DIV/ADD | `INFO` verbatim | My reading |
|---|---|---|---|---|---|
| `STAT_TANKKAMMER_RECHTS_WERT` | `l` | `unsigned int` | 1.0 / **128.0** / 0.0 | `Inhalt rechte Tankkammer in Liter` | right tank chamber, **1/128 litre per bit** |
| `STAT_TANKKAMMER_LINKS_WERT` | `l` | `unsigned int` | 1.0 / 128.0 / 0.0 | `Inhalt linke Tankkammer in Liter` | left tank chamber |
| `STAT_SUMMENWERT_WERT` | `l` | `unsigned int` | 1.0 / 128.0 / 0.0 | `Ungedämpfte Summe der Literwerte der Tank-Hebelgeber rechts und links in Liter` | **undamped** total — the one to use for a live gauge |
| `STAT_GEDAEMPFT_ANZ_WERT` | `l` | `unsigned int` | 1.0 / 128.0 / 0.0 | `Zahlenwert gedämpfter Summenwert aus Hebelgeber links und rechts in Liter` | **damped** total — what the dash needle shows |
| `STAT_TANKPHASE` | `0-n` | `unsigned char` | 1.0 / 1.0 / 0.0 | `Tankphase: 1= i.O; 2= mind. 1 Hebelgeber n.i.O.; 3= wie 2 und zusaetzlich kein Verbrauchssignal` | validity flag, table `TAB_KOMBI_TANKPHASE`: `0x01` `i.O`, `0x02` `mind. 1 Hebelgeber n.i.O`, `0x03` `mind. 1 Hebelgeber n.i.O und zusätzlich kein Verbrauchssignal` |

`STAT_TANKPHASE` **is the invalid-value indicator for this DID** — a value other than
`0x01` means at least one sender is faulty and the litre figures should not be trusted.

Tank capacity, for turning litres into a percentage: `ARG` `_TANK_VOLUMEN_LESEN`, DID
`0x3006`, service `22`, `INFO` `Block 3006 (Tank) lesen`. Field
`STAT_TANK_VOLUMEN_WERT`, `EINHEIT` `l`, `unsigned char`, `1.0 / 2.0 / 0.0` →
**0.5 litre per bit**, `INFO` `Ausgabe des maximalen Tankvolumens`. (The same DID also
returns `STAT_TANK_BLOCK_1_DATA` `data[75]` and `STAT_TANK_BLOCK_2_DATA` `data[52]` —
`Block 3006 Tank aus dem CAF lesen` — i.e. the coding block itself.)

### 4.4 Fuel consumption, range, trip data

**`KOMBI_BC_BCW_L_KM`, DID `0xD126`, service `22`.** `INFO`:
`Bordcomputerwerte lesen (schreiben nicht möglich)` — my reading: read the on-board computer
values; writing is not possible. All `unsigned int`, `high`:

| `RESULTNAME` | `EINHEIT` | MUL/DIV/ADD | `INFO` verbatim | My reading |
|---|---|---|---|---|
| `STAT_BC_MVERB_L_KM_WERT` | `l/100km` | 1.0 / **100.0** / 0.0 | `Bordcomputer Momentanverbrauch in 0,01 [l/100km]` | **instantaneous consumption**, 0.01 l/100 km per bit |
| `STAT_BC_DSV_L_KM_WERT` | `l/100km` | 1.0 / 100.0 / 0.0 | `Bordcomputer Durchschnittsverbrauch in 0,01 [l/100km]` | average consumption |
| `STAT_BC_DSG_L_KM_WERT` | `km/h` | 1.0 / 100.0 / 0.0 | `Bordcomputer Durchschnittsgeschwindigkeit in 0,01 [km/h]` | average speed, 0.01 km/h per bit |
| `STAT_BC_RW_L_KM_WERT` | `km` | 1.0 / **10.0** / 0.0 | `Bordcomputer Reichweite in 0,1 [km]` | **range**, 0.1 km per bit |

No sentinel documented for these four.

**`KOMBI_BC_RBC_L_KM`, DID `0xD127`, service `22`** — `Reise-Bordcomputerwerte lesen
(schreiben nicht möglich)`, my reading: trip-computer ("journey") values:
`STAT_RBC_DSV_L_KM_WERT` (`l/100km`, 1.0/100.0/0.0),
`STAT_RBC_DSG_L_KM_WERT` (`km/h`, 1.0/100.0/0.0),
`STAT_RBC_ABFAHRT_L_KM_TEXT` (`string[2]`, `Reisebordcomputer Abfahrtszeit in [hh,mm]`),
`STAT_RBC_DAUER_L_KM_TEXT` (`string[2]`, `… Dauer in [hh,mm]`),
`STAT_RBC_STRECKE_L_KM_WERT` (`km`, `unsigned int`, 1.0/1.0/0.0, `… Strecke in 1 [km]`).

**`KOMBI_BC_DSV_L_KM`, DID `0xD125`, service `22;2E`** — long-run averages:
`STAT_EWIGER_DSV_L_KM_WERT` (`Ewiger Durchschnittsverbrauch in 0,01 [L/100km]`),
`STAT_10000KM_DSV_L_KM_WERT`, `STAT_33KM_DSV_L_KM_WERT`, all `l/100km` at 1.0/100.0/0.0.
**This DID is also writable (`2E`) — read it, never write it.**

Range for electrified variants, `KOMBI_REICHWEITE_BEV_PHEV`, DID `0xD111`, service `22`,
`INFO` `Reichweitenanzeige aus Kombiinstrument`. Fields are all `unsigned int`:
`STAT_ELECTRIC_RANGE_CURRENT_WERT` / `..._MAXIMUM_WERT` (`km`, 1.0/10.0/0.0),
`STAT_FUEL_RANGE_CURRENT_WERT` / `..._MAXIMUM_WERT` (`km`, 1.0/10.0/0.0, with the sentinel
stated verbatim: **`0xFFFF if no REX is available`**),
`STAT_RANGE_CONSUMPTION_ELECTRIC_WERT` (`kWh/100km`, 1.0/1000.0/0.0, **`0xFFFF if not
used`**), `STAT_NEBENVERBRAUCHERLEISTUNG_WERT` (`kW`, 1.0/100.0/0.0, **`0xFFFF if not
used`**). On a petrol car expect the sentinels; `0xD126` is the DID to use for range.

Related, all service `22`: `REICHWEITE_GEWONNENER_KRAFTSTOFF` `0xD1D0`,
`VERBRAUCHSERHOEHUNG_PI` `0xD1D2`, `MEHRVERBRAUCH_MV_REF` `0xD1D3`, `ECO_MODE_AUSTRITT`
`0xD1D4`, and the consumption-characteristic blocks `VERBRAUCH_CHARAKTERISTIK_ECO` `0x4230`
through `_WIRKUNGSGRAD_EV` `0x4237`.

### 4.5 Outside air temperature — DID `0xD112`

`ARG` `A_TEMP_WERT`, service `22`, `RES_TABELLE` `RES_0xD112_D`. `INFO` verbatim:
`Liefert die Außentemperatur in Grad Celsius.`

| `RESULTNAME` | `EINHEIT` | `DATENTYP` | MUL / DIV / **ADD** | `INFO` verbatim | My reading |
|---|---|---|---|---|---|
| `STAT_A_TEMP_ANZEIGE_WERT` | `°C` | `unsigned char` | 1.0 / 2.0 / **-40.0** | `Anzeigewert Außentemperatur` | **displayed** outside temp: `raw/2 − 40`, so 0.5 °C per bit from −40 °C |
| `STAT_A_TEMP_ROHWERT_WERT` | `°C` | `unsigned char` | 1.0 / 2.0 / **-40.0** | `Rohwert Außentemperatur` | **raw** sensor value, same scaling (the displayed one is damped/heat-soak-corrected) |

No sentinel documented. Note the non-zero `ADD` — this is the one priority signal where
dropping the offset would give a plausible-looking but wrong number.

### 4.6 Odometer — three different DIDs, three different meanings

| `ARG` | DID | `RESULTNAME` | Unit | MUL/DIV/ADD | `INFO` verbatim | My reading |
|---|---|---|---|---|---|---|
| `GWSZ_ANZEIGE_WERT` | `0xD122` | `STAT_GWSZ_ANZEIGE_WERT` | `km` | 1.0/1.0/0.0, `unsigned long`, `High` | `Aufruf liefert den angezeigten Gesamtwegstreckenzähler` | **the odometer as displayed**, 1 km per bit — use this one |
| `GWSZ_ABSOLUT_WERT` | `0xD10D` | `STAT_ABSOLUT_GWSZ_RAM_WERT` | `km` | 1.0/1.0/0.0 | `Liefert den absoluten Gesamtwegstreckenzähler aus dem RAM.` | absolute total from RAM |
| | | `STAT_ABSOLUT_GWSZ_EEP_WERT` | `km` | 1.0/1.0/0.0 | `Liefert den absoluten Gesamtwegstreckenzähler aus dem EEPROM.` | absolute total from EEPROM |
| `MILE_KM_EEPROM` | `0x2540` | `STAT_MILE_KM_EEPROM_DATA` | `DATA` | 1.0/1.0/0.0, `data[3]` | `Im EEPROM abgelegter Kilometerstand.` | the stored odometer as a **raw 3-byte blob** — needs unpacking, no unit given |

Trip meter: `ARG` `_TWSZ`, DID `0x4010`, `INFO` `Tageswegstreckenzähler` (my reading: daily
trip meter). Read field `STAT_TWSZ_WERT`, `km`, `unsigned long`, **`1.0 / 10.0 / 0.0` →
0.1 km per bit**, `INFO` `Liefert den angezeigten TWSZ zurück`. ⚠ `SERVICE` is `2E;22` —
see §7, its write side resets the trip meter.

Second distance counter: `ARG` `_DISTANZ_2`, DID `0x401C`, `STAT_DISTANZ_2_WERT`, `km`,
`unsigned long`, `1.0/1.0/0.0`, service `22`, `INFO`
`Mit diesem Service wird die Distanz 2 gelesen.`

Also: `GWSZ_RESET` `0xD114` → `STAT_GWSZ_OFFSET_WERT`, `km`, 1.0/1.0/0.0, service `22` —
reading the stored odometer **offset** (read-only on this DID; the *writing* job is a
separate `STEUERN_` job, see §7).

### 4.7 Clock and date — DID `0xD113`

`ARG` `KOMBI_UHRZEIT_DATUM`, `RES_TABELLE` `RES_0xD113_D`. `INFO` verbatim:
`Status: Aufruf liefert die Uhrzeit und das Datum zurück.  Steuern: Uhrzeit und Datum
stellen; Für Service- und Testzwecke; Daten werden vom PC bzw. Tester uebernommen`
The `SERVICE` column on this row reads `22`, but the `INFO` documents a `Steuern` (set)
behaviour and the SGBD carries a separate job `STEUERN_UHRZEIT_DATUM` — **read only**.

All fields `1.0 / 1.0 / 0.0`:
`STAT_KOMBI_STUNDE_WERT` (`Rückgabe der aktuellen Stunde.`, `unsigned char`),
`STAT_KOMBI_MINUTE_WERT`, `STAT_KOMBI_SEKUNDE_WERT`, `STAT_KOMBI_TAG_WERT`,
`STAT_KOMBI_MONAT_WERT` (all `unsigned char`), `STAT_KOMBI_JAHR_WERT` (`unsigned int`), and
`STAT_KOMBI_ZEIT_FORMAT` (`0-n`, table `TAB_KOMBI_FORMAT_UHRZEIT`):
`0x00` `24h, dd.mm.yyyy` · `0x01` `12h, dd.mm.yyyy` · `0x08` `keine Vorgabe Uhrzeitformat
(beibehalten), dd.mm.yyyy` · `0x10` `24h, mm/dd/yyyy` · `0x11` `12h, mm/dd/yyyy` ·
`0x18` `keine Vorgabe Uhrzeitformat (beibehalten),  mm/dd/yyyy` ·
`0x80` `Datumsformat beibehalten, 24h` · `0x81` `Datumsformat beibehalten, 12h` ·
`0x88` `keine Vorgabe Uhrzeitformat (beibehalten), allgemein`.

No sentinel documented. There are also two time counters: `SYSTEMZEIT` `0x1701` →
`STAT_SYSTEMZEIT_WERT` (`s`, `unsigned long`, 1.0/1.0/0.0, `Systemzeit`) and
`STATUS_SYSTIME` `0x1725` → `STAT_SEKUNDEN_SEIT_INIT_WERT` (`s`, `unsigned long`).

### 4.8 What the cluster knows about engine and electrical state

Beyond rpm (§4.2) the cluster's own vocabulary is thin on engine data — it has **no**
coolant temperature, **no** oil temperature, **no** boost, **no** throttle. What it does have:

| `ARG` | DID | `RESULTNAME` | Unit | MUL/DIV/ADD | `INFO` verbatim |
|---|---|---|---|---|---|
| `VERSORGUNGSSPANNUNG` | `0x170C` | `STAT_VERSORGUNGSSPANNUNG_WERT` | `mV` | 1.0/1.0/0.0 | `Versorgungsspannung am Steuergerät` |
| `LSS_TASTE` | `0xD10E` | `STAT_KOMBI_LSS_TASTE_GEDRUECKT` | `0-n` | 1.0/1.0/0.0 | (BC stalk button state) |
| `ACTIVE_DIAGNOSTIC_SESSION` | `0xF186` | `STAT_ACTIVE_DIAGNOSTIC_SESSION` | `0-n` | — | — |
| `BMW_CC_DATENSAETZE` | `0xD12D` | `STAT_CC_ID_1..23_WERT`, `STAT_GWSZ_n_DATA`, `STAT_SEKUNDENZAEHLER_n_WERT`, `STAT_HAEUFIGKEIT_n_WERT` | — / `DATA` / `s` | 1.0/1.0/0.0 | `Lesen aller CC-Meldungs-Datensätze`; per message: `Enthält die ID der zurückgemeldeten CC Meldung`, `Enthält den Gesamtwegstreckenzähler, zum Zeitpunkt des Abspeicherns der CC Meldung n in km`, `… die Relativzeit …`, `… die Häufigkeit des Auftrettens des CCM n` |
| `SEGMENTDATEN_SPEICHER` | `0xD12F` | 160-row block | — | — | — |
| `CBS_DATEN_LESEN` (job) | — | condition-based-service data | — | — | service intervals, remaining distance/time |

`0xD12D` is the **check-control message log with the odometer and a relative-time stamp on
each entry** — a cheap way to surface "what has the car complained about, and when".

The engine data the project actually wants (coolant, oil temperature, charge air, knock,
ethanol, torque) is in the DME, not here; see the DME map in this directory.

### 4.9 Cross-check of the headline DIDs across every modern cluster SGBD

Identical `ARG`, identical `RESULTNAME`, identical `EINHEIT`, identical `MUL`/`DIV`/`ADD`
in all five, and the same field lists in each `RES_TABELLE`:

| DID | `ARG` | `komb_j29` | `komb_g11` | `kombrdct` | `kombsp18` | `kombsp21` | `komb01` |
|---|---|---|---|---|---|---|---|
| `0xD106` | `DREHZAHL_WERT` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ |
| `0xD107` | `TACHO_WERT` 1.0/10.0/0.0 `km/h` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ (scaling cells `-`/`10`/`-`) |
| `0xD10D` | `GWSZ_ABSOLUT_WERT` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ |
| `0xD112` | `A_TEMP_WERT` 1.0/2.0/−40.0 `°C` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ |
| `0xD113` | `KOMBI_UHRZEIT_DATUM` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ |
| `0xD11F` | `TANKINHALT` 1.0/128.0/0.0 `l` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ |
| `0xD122` | `GWSZ_ANZEIGE_WERT` | ✔ | ✔ | ✔ | ✔ | ✔ | — |
| `0xD126` | `KOMBI_BC_BCW_L_KM` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ |
| `0xD127` | `KOMBI_BC_RBC_L_KM` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ |
| `0x4010` | `_TWSZ` | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ |
| `0x3006` | `_TANK_VOLUMEN_LESEN` | ✔ | ✔ | — | ✔ | — | — |
| `0x2540` | `MILE_KM_EEPROM` | ✔ | ✔ | ✔ | ✔ | ✔ | — |
| `0x401C` | `_DISTANZ_2` | ✔ | ✔ | ✔ | ✔ | — | — |

Five independent revisions agree. The scaling in §4 does not depend on settling §2.2.

---

## 5. Quick reference — the DIDs to implement first

| Signal | ECU | DID | `ARG` | Result | Convert | Validity |
|---|---|---|---|---|---|---|
| Road speed | cluster | `0xD107` | `TACHO_WERT` | `STAT_GESCHWINDIGKEIT_WERT` | `raw / 10` km/h | none documented |
| Engine rpm (cluster's) | cluster | `0xD106` | `DREHZAHL_WERT` | `STAT_DREHZAHL_WERT` | `raw` rpm | none documented |
| Fuel level | cluster | `0xD11F` | `TANKINHALT` | `STAT_SUMMENWERT_WERT` (live) / `STAT_GEDAEMPFT_ANZ_WERT` (dash) | `raw / 128` litres | `STAT_TANKPHASE == 0x01` |
| Tank capacity | cluster | `0x3006` | `_TANK_VOLUMEN_LESEN` | `STAT_TANK_VOLUMEN_WERT` | `raw / 2` litres | none documented |
| Outside air temp | cluster | `0xD112` | `A_TEMP_WERT` | `STAT_A_TEMP_ANZEIGE_WERT` | `raw / 2 − 40` °C | none documented |
| Odometer (displayed) | cluster | `0xD122` | `GWSZ_ANZEIGE_WERT` | `STAT_GWSZ_ANZEIGE_WERT` | `raw` km | none documented |
| Trip meter | cluster | `0x4010` | `_TWSZ` | `STAT_TWSZ_WERT` | `raw / 10` km | ⚠ DID is also writable |
| Instant consumption | cluster | `0xD126` | `KOMBI_BC_BCW_L_KM` | `STAT_BC_MVERB_L_KM_WERT` | `raw / 100` l/100 km | none documented |
| Range | cluster | `0xD126` | `KOMBI_BC_BCW_L_KM` | `STAT_BC_RW_L_KM_WERT` | `raw / 10` km | none documented |
| Clock + date | cluster | `0xD113` | `KOMBI_UHRZEIT_DATUM` | `STAT_KOMBI_{STUNDE,MINUTE,SEKUNDE,TAG,MONAT,JAHR}_WERT` | `raw` | none documented |
| Per-wheel speed | **head unit** | `0xD030` | `STATUS_SPEED` | `STAT_WHEEL1..4_SENSOR_SPEED_WERT` | `raw` km/h | none documented |
| GPS speed | **head unit** | `0xD030` | `STATUS_SPEED` | `STAT_GPS_SPEED_WERT` | `raw` km/h | none documented |
| Direction of travel | **head unit** | `0xD031` | `STATUS_DIRECTION` | `STAT_DIRECTION` | `TGearType` | `0xFF` = undefined |
| HU module temps | **head unit** | `0xD026` | `STATUS_ANALOG_TEMPERATUR` | `STAT_TEMP_{FOT,ENDSTU,GYRO,MOD,HDD,DVD}_WERT` | `raw` °C | — |
| CID ambient light | **head unit** | `0x400A` | `STATUS_SENSOR_WERTE` | `STAT_AMB_SENSOR_WERT` | `raw` lx | `0xFFFF` invalid |
| HU supply voltage | **head unit** | — (job) | `STATUS_VERSORGUNGSSPANNUNG` | `STAT_MILLI_VOLT_WERT` | `raw` mV | — |
| Cluster supply voltage | cluster | `0x170C` | `VERSORGUNGSSPANNUNG` | `STAT_VERSORGUNGSSPANNUNG_WERT` | `raw` mV | — |
| **Variant check (do this first)** | either | `0xF150` | job `IDENT` | `ID_SG_ADR`, `ID_SGBD_INDEX` | compare with §2.3 | cluster `0x60`/`0x0F27B0`\|`0x0F2820`; HU `0x63`/`0x0F2230` |

Every one of these is `SERVICE 22` (ReadDataByIdentifier) except `0x4010`, which is
`2E;22` — read it with `STATUS_LESEN` and never touch `STEUERN`.

---

## 6. What could not be found

- **No confirmation that `komb_j29` is specifically the *Supra* cluster from inside the
  data.** `komb_j29.prg` names no series itself and there is no J29 entry in
  `psdzdata\mainseries`. **Partly resolved:** §2.3 — BMW's `ZuordnungsTabelleUDS` assigns
  `KOMB_J29` to series `J29` and nothing else, and `J29` is listed separately from `G29`.
  What is still missing is any string anywhere in this tree tying `J29` to Toyota/Supra/A90.
- **No gear *number*.** `STATUS_DIRECTION` `0xD031` gives forward/reverse/neutral only. No
  selected-gear or actual-gear result exists in the head unit or the cluster vocabulary;
  that lives in the transmission ECU (`gszfbce.prg` / `gsaw02fh.prg` in this tree).
- **No lateral/longitudinal acceleration, no yaw rate, no steering angle** in either ECU.
  Those are DSC / ICM signals.
- **No coolant, oil or intake temperature in the cluster.** Only the cluster's own supply
  voltage. Engine thermals come from the DME.
- **No fuel *flow* rate** anywhere here — only consumption expressed as l/100 km
  (`0xD125`/`0xD126`/`0xD127`). There is no `l/h` result in the cluster SGBD.
- **Sub-table names are resolvable but a few referenced tables are absent** from the
  directory of the file that references them (e.g. `RES_BYTE`, `EXPECTED_RESPONSE_LENGTH`),
  so a handful of multi-field DIDs have a named `RES_TABELLE` with no table to resolve. Each
  such case is left as `fields: null` in the JSON rather than guessed at.
- **No invalid-value sentinel is documented for most cluster signals** — speed, rpm,
  outside temperature, odometer and the BC values carry none in their `INFO`. Where one
  exists it is quoted verbatim above. I have not invented any.
- **`DiagDocDb.sqlite`** (in `C:\...\SQLiteDBs`) is not a readable SQLite file — ISTA keeps
  it in its own container format — so the DID descriptions could not be cross-checked
  against ISTA's own diagnostic database.

---

## 7. ⚠ Write and actuate surface — DO NOT USE

This project reads only. Everything in this section is catalogued **so that it can be
avoided**. Nothing here should appear in BoostDeck.

### 7.1 `komb_j29.prg` — 18 jobs that write, erase, actuate or run a routine

```
CBS_RESET                        ENERGIESPARMODE                  FS_LOESCHEN
FS_SPERREN                       IS_LOESCHEN                      PRUEFSTEMPEL_SCHREIBEN
SLEEP_MODE                       STEUERGERAETE_RESET              STEUERN
STEUERN_BETRIEBSMODE             STEUERN_CC_MELDUNG_TRIGGERN      STEUERN_GWSZ_OFFSET_SETZEN
STEUERN_GWSZ_OFFSET_SETZEN_1KM   STEUERN_IO                       STEUERN_ROE_PERSISTENT_START
STEUERN_ROE_PERSISTENT_STOP      STEUERN_ROUTINE                  STEUERN_UHRZEIT_DATUM
```

**The three to be most careful about:**

- **`STEUERN_GWSZ_OFFSET_SETZEN` and `STEUERN_GWSZ_OFFSET_SETZEN_1KM`** — these set the
  **odometer offset**. Altering recorded mileage is both irreversible in the cluster and a
  serious legal matter. Never call these. Read `0xD122` / `0xD10D` instead.
- **`STEUERN_UHRZEIT_DATUM`** — sets the vehicle clock and date. Read `0xD113` instead.
- **`CBS_RESET` / `CBS_RESET_DETAIL`** — resets condition-based-service counters, i.e.
  destroys the service history the car is keeping. Read `CBS_DATEN_LESEN` instead.

Also destructive: `FS_LOESCHEN` / `IS_LOESCHEN` (erase the fault and info memories — this
throws away diagnostic history, including the odometer-stamped snapshots of §1.4),
`PRUEFSTEMPEL_SCHREIBEN` (writes the test stamp), `STEUERGERAETE_RESET` (hard ECU reset),
`SLEEP_MODE` / `ENERGIESPARMODE` / `STEUERN_BETRIEBSMODE` (change the ECU's operating
state), `FS_SPERREN` (locks the fault memory), `STEUERN_CC_MELDUNG_TRIGGERN` (raises a fake
check-control message on the dash).

**30 cluster DIDs carry a write or actuate service.** The full list is in the JSON at
`do_not_use_write_surface["komb_j29.prg"]`. The ones most easily reached by accident,
because their read side is useful and the same `ARG` serves both:

| `ARG` | DID | `SERVICE` | What the write side does |
|---|---|---|---|
| `_TWSZ` | `0x4010` | `2E;22` | **resets the trip meter.** `ARG_0x4010_D` says verbatim: `0x00000000 = Nur ein Rücksetzen auf 0km möglich. Eine Vorgabe auf einen bestimmten Wert nicht zulässig.` |
| `KOMBI_BC_DSV_L_KM` | `0xD125` | `22;2E` | overwrites the long-run average-consumption memories |
| `KOMBI_BC_DSV_KWH_KM` | `0xD128` | `22;2E` | as above, electric |
| `CBS_KM_PRO_JAHR` | `0xD10A` | `22;2E` | changes the assumed annual mileage used for service calculations (`MIN 1.0`, `MAX 254.0`) |
| `CBS_SERVICE_AKTIVIERUNG` | `0xD120` | `22;2E` | enables/disables service items |
| `_KORREKTURFAKTOR_VERBRAUCH` | `0x4012` | `2E;22` | **changes the consumption correction factor** (`MIN 750.0`, `MAX 1250.0`) — would falsify every consumption and range reading |
| `_HW_AENDERUNGSINDEX` | `0x4400` | `2E;22` | writes the hardware change index |
| `KLIMA_TIMER_SCHREIBEN` | `0xD12E` | `2E` | write-only |
| `HUD_SYSTEMDATENEINBLENDUNG` | `0x4802` | `2E` | write-only |
| `KOMBI_LEUCHTEN` `0xD11B`, `HUD_BILDHOEHE` `0xD08D`, `HUD_BILDROTATION` `0xD08E`, `HUD_BILDPOSITION_MIKROSCHRITTE` `0x4808`, `STEUERN_HUD_HELLIGKEIT` `0xDA0C` | | `2F` | **actuate** cluster lamps and physically move/dim the HUD image |
| `SELBSTTEST` `0x0F04`, `SELBSTTEST_HUD` `0xA104`, `KOMBI_BLINKER` `0xA105`, `KOMBI_TESTBITMAP_HUD` `0xA102`, `STEUERN_WARPING` `0xA103`, `KOMBI_HUD_WARPLISTE` `0xA106`, `STEUERN_HUD_BILDPOSITION_RELATIV` `0xA107`, `HUD_SHOWMODE` `0xAA00`, `HUD_LOGBUCH_RESET` `0xAA01`, `CC_MELDUNGSSPEICHER_LOESCHEN` `0xF010`, `A_TEMP_BERECHNUNG_RESET` `0xF013`, `VERBRAUCHSCHARAKTERISTIK_BERECHNUNG_ZURUECKSETZEN` `0xF014`, `FLASHDATEN_APIX_DOWNLOAD` `0xF120`, `START_SYSTIME` `0x1005`, `RAM_DATEN_SCHREIBEN` `0x4006` | | `31` | **run routines**, including self-tests, log/memory erasures and a flash download |

### 7.2 `nbtevo.prg` — 49 jobs that write, erase, actuate or run a routine

```
ENERGIESPARMODE  FS_LOESCHEN  FS_SPERREN  IS_LOESCHEN  PRUEFSTEMPEL_SCHREIBEN
SCHREIBEN_TELEFONNUMMERN  SLEEP_MODE  STEUERGERAETE_RESET  STEUERN  STEUERN_ARCHIVETRACE
STEUERN_BETRIEBSMODE  STEUERN_CID_CODIERDATEN  STEUERN_CID_GENERISCH
STEUERN_DELETE_NAVI_CALIBRATION  STEUERN_ETH_LEARN_PORT_CONFIGURATION
STEUERN_ETH_PHY_SWITCH_ENGINE_RESET  STEUERN_ETH_WRITE_PHY_REGISTER
STEUERN_FIX_SPEECH_TEMP_FILES  STEUERN_FIX_STARTER_CONFIG_HDD  STEUERN_IO
STEUERN_IOC_TABLE_FIX_PART1  STEUERN_IOC_TABLE_FIX_PART2  STEUERN_JOB_POLL
STEUERN_MOST_TELEGRAMM  STEUERN_NWM_CONFIG_NOTOK  STEUERN_PIA_04_CHANGE_PROFILE
STEUERN_PIA_06_CHANGE_ACTIVE_USERNAME  STEUERN_PROVISIONING_DATA
STEUERN_RECREATE_ALL_NAV_DIRS  STEUERN_RINGBRUCH_DIAGNOSE  STEUERN_ROE_PERSISTENT_START
STEUERN_ROE_PERSISTENT_STOP  STEUERN_ROE_START  STEUERN_ROE_STOP  STEUERN_ROUTINE
STEUERN_SENSOR_TEMP  STEUERN_SERVICEHISTORY_ADD  STEUERN_SERVICEHISTORY_ERASE
STEUERN_WATCHDOG_TRIGGER_STOP  STEUERN_ZENTRALE_REGISTRY_SOLLKONFIGURATION
STEUERN_ZIN_GENERISCH  _HU_SWT_GET_STATUS  _STEUERN_BACKUP_PERSISTENCY
_STEUERN_CHECK_MAIN_BOARD_HW_DTC  _STEUERN_DELETE_PERSISTENCY_INTEL
_STEUERN_DELETE_PERSISTENCY_INTEL_PLUS_SWT  _STEUERN_DELETE_PERSISTENCY_JACINTO
_STEUERN_RESTORE_PERSISTENCY  _STEUERN_TRANSITION_1115
```

**Because this is the box the code runs on, several of these can brick or wipe the head
unit outright:**

- **`_STEUERN_DELETE_PERSISTENCY_INTEL`, `_STEUERN_DELETE_PERSISTENCY_INTEL_PLUS_SWT`,
  `_STEUERN_DELETE_PERSISTENCY_JACINTO`** (DIDs `0xFDE3`, `0xFDE2`, `0xFDE1`, service `31`)
  — `Löschen der Persistenzdaten des Intel` / `des Jacinto`. These erase the head unit's
  persistence store. The `_PLUS_SWT` variant also takes the software-token state with it.
- **`STEUERN_CID_CODIERDATEN`** (25 arguments) — `Overwrites CID coding data in RAM.`
- **`STEUERN_ZENTRALE_REGISTRY_SOLLKONFIGURATION`** —
  `Die aktuelle Registry wird als Default Registry gespeichert`, i.e. freezes whatever the
  current MOST registry happens to be as the target configuration.
- **`STEUERN_WATCHDOG_TRIGGER_STOP`** —
  `Unterbindet das regelmäßige Rücksetzen des Applikations-Watchdogs`: stops the application
  watchdog from being serviced, which will cause a reset.
- **`STEUERN_SERVICEHISTORY_ERASE`** (`Gesamte Servicehistorie auf der HU löschen`) and
  **`STEUERN_SERVICEHISTORY_ADD`** (61 arguments) — destroy or forge service history.
- **`STEUERN_SENSOR_TEMP`** — `Simulates the temperature of a definite sensor.` Feeding a
  fake temperature to a thermally-managed head unit is a good way to cook it.
- `STEUERN_FIX_*`, `STEUERN_IOC_TABLE_FIX_*`, `_STEUERN_TRANSITION_1115` —
  `Test job based on repair.sh`; factory repair scripts, not diagnostics.
- `_STEUERN_BACKUP_PERSISTENCY` / `_STEUERN_RESTORE_PERSISTENCY`, `STEUERN_RECREATE_ALL_NAV_DIRS`,
  `STEUERN_DELETE_NAVI_CALIBRATION`, `STEUERN_RESCUE_MODE` `0xA03B`, `SAFEMODE_HDD` `0xA07C`,
  `RESET_DATABASES` `0xA082`, `RESET_PIA_SETTINGS` `0xA083`, `STEUERN_DELETE_COOKIES` `0xA030`,
  `UPDATE_ZERTIFIKATE` `0xA0A9`, `HU_VIN_PROTECTION` `0xA0F6`, `HU_FSC_REFURBISH_VIN` `0xA0FB`,
  `SWUP_REMOVE_CUSTOMER_UPDATES` `0xA05A`, `TELNET_ZUGANG_AUS` `0xA0B0`.

**118 head-unit DIDs carry a write or actuate service** — every `0xA0xx` routine, the whole
`ZIN_*` and `CID_*` `2E` group (`ZIN_TESTBILD`, `ZIN_RESET`, `CID_TESTBILD`, `CID_BACKLIGHT`,
`CID_TOUCHINDICATOR`, …), and the `22;2E` dual-mode settings (`AUDIOKANAELE` `0xD003`,
`FREQUENZ` `0xD00D`, `RDS` `0xD00E`, `TMC` `0xD011`, `DEMUTE` `0xD014`,
`BT_GERAETEADRESSE` `0xD01A`, `BT_GERAETENAME` `0xD01C`, `WLAN_*`, `SDARS_SXM_CHANNEL`
`0xD0DE`, `SERVICE_PARTNER_DATEN` `0xD0D5`, `TEMPERATUPROFIL` `0x400D`). Full list in the
JSON at `do_not_use_write_surface["nbtevo.prg"]`.

**Rule for BoostDeck: only `STATUS_LESEN` / `STATUS_BLOCK_LESEN` /
`_STATUS_READDATABYIDENTIFIER` on rows whose `SERVICE` column is exactly `22`.** Any row
containing `2E`, `2F` or `31` is read-only-by-discipline, and no `STEUERN_*` job is ever
called.

---

## 8. Files

| File | What |
|---|---|
| `docs/sgbd/headunit_cluster.json` | machine-readable map: method, per-file controls, every job with args/results, every `SG_Funktionen` row with resolved sub-tables, enum tables, DTC freeze-frame tables, priority-signal index, five-way cross-check, and the full write/actuate inventory. `nbtevo.prg` and `komb_j29.prg` at `detail_level: "full"`; the other 15 as summary. |
| `docs/sgbd/headunit_cluster.md` | this report |
| (in the JSON) `variant_verification_f150` | expected `0xF150` SGBD-index and diagnostic address per SGBD, from `t_grtb.prg`; plus `ecus_for_series_J29` / `ecus_for_series_G29` and all seven `t_grtb.prg` assignment tables |

Source files read (all under `C:\EC-APPS\ISTA\Ecu\`, none modified): `nbtevo.prg`,
`nbt.prg`, `hu_mgu.prg`, `enavevo.prg`, `rseevo.prg`, `komb_j29.prg`, `komb_g11.prg`,
`komb01.prg`, `kombrdct.prg`, `kombsp18.prg`, `kombsp21.prg`, `komb87.prg`, `kombi36.prg`,
`kombi361.prg`, `kombi36c.prg`, `kombi39.prg`, `kombi39c.prg`, `kombi46.prg`,
`kombi46r.prg`, `kombi50f.prg`, `kombi52.prg`, `kombi65.prg`, `kombi85.prg`,
`kombir50.prg`, `x_komb17.prg`, `x_komb18.prg`, `x_komb50.prg`, `x_komb53.prg`,
`x_kombhi.prg`, `x_kombi.prg`, `cid_90.prg`, `gws_g05.prg`, `hud_01.prg`, `tcb4g.prg`,
`cecall.prg`, `zbe7.prg`, `d_kombi.grp`, `g_kombi.grp`, `t_grtb.prg`.
