# Merged BMW SGBD DataIdentifier index

Generated 2026-11-25. Built entirely offline from BMW EDIABAS SGBD files on the Windows
machine (`C:\EC-APPS\ISTA\Ecu`). **Nothing here was read from the car.** The car was not
touched, no deploy script was run, nothing was flashed or written.

This file is the readable overview of three machine-readable outputs in this directory:

| File | What it holds |
|---|---|
| `catalogue_by_did.json` | Every DID any source mentions, keyed `<ECU shortname>\|<0xDID>` |
| `catalogue_by_domain.json` | The same content grouped by vehicle subject |
| `MASTER.md` | This overview: method, controls, totals, conflicts, caveats |

---

## 1. Why the key is (ECU, DID) and never DID alone

`catalogue_by_did.json` keys every entry as `<ECU shortname>|<0xDID>` — for example
`dme8ff_r|0x4650`. It is never keyed by DID alone, and never by signal name. A DID-only map
would be actively dangerous, and the data says so in three ways:

- **2,353** of the 5,279 distinct DIDs are claimed by more than one ECU.
- **78** of those have scaling rules that *disagree* between ECUs.
- Worked example, scaling: raw byte `97` at DID `0x4650` is **24.75 °C** under the DME rule
  (MUL 0.75, DIV 1.0, ADD −48.0). Apply the gearbox ATF rule from `0x6000`
  (MUL 1.0, DIV 1.0, ADD −40.0) to the same raw byte and you get **57.0 °C**. Both rules are
  real; only one belongs to that identifier on that ECU.
- Worked example, *meaning*, which is sharper still: DID **`0x6000`** is
  `GETRIEBEOELTEMPERATUR` (gearbox oil temperature, °C) in `gszfbce`, and
  `Ausgabe des Zahnstangenhub` (steering rack stroke / pinion angle, mm and °) in `eps_g05`.
  Same identifier, different physical quantity, different ECU, no overlap in units.

Signal *names* are no safer as a key: the driveline source found
`STAT_EINGANGSDREHZAHL_WERT` at two DIDs inside one file (`gszfbce`), 32 rpm per count at
`0xD9D0` and 1 rpm per count at `0xDA2A` — identical names, identical unit string, 32× apart.

Every entry carries `did_also_in_other_ecus` and `scaling_diverges_across_ecus` so a reader
can see the collision without going looking for it. `diverging_scaling_by_did` in the same
file lists all 78 with the competing formulas per ECU.

**Conversion, everywhere:** `physical = raw * (MUL / DIV) + ADD`, using BMW's own MUL, DIV
and ADD columns.

---

## 2. Method

The six source files were produced by five domain agents reading SGBDs directly. This merge
re-reads none of their conclusions on faith where they conflict (§4), but it does not re-derive
their signal tables either; it normalises them into one shape and cross-links them.

An SGBD is an EDIABAS `.prg`: compiled BEST/2 bytecode plus a string and table payload
obfuscated with a **single-byte XOR, key 0xF7**. The key is empirical, not documented. The
structure that matters is a **table directory**: an array of 80-byte records,
`char[64] name; u32 data_offset; u32 zero; u32 cols; u32 rows` (little-endian), each pointing
at `cols` NUL-terminated column names followed by `cols × rows` cells. Reading that directory
gives every table *by name and shape* with BMW's own column headers, so no row layout has to
be guessed per ECU family.

The tables that carry the vocabulary:

- **`SG_FUNKTIONEN`** — the ECU's DID catalogue. 16 columns: `ARG` (logical job name), `ID`
  (the DID), `RESULTNAME`, `INFO` (German description), `EINHEIT`, `LABEL` (ECU-internal
  signal label), `L/H` (byte order), `DATENTYP`, `NAME` (lookup table), `MUL`, `DIV`, `ADD`,
  `SG_ADR`, `SERVICE` (the UDS service byte), `ARG_TABELLE`, `RES_TABELLE`.
- **`RES_0x<DID>` / `ARG_0x<DID>`** — the result rows that DID returns: `RESULTNAME`,
  `EINHEIT`, `L/H`, `DATENTYP`, `MASKE`, `NAME`, `MUL`, `DIV`, `ADD`, `INFO`.
  `SG_FUNKTIONEN` points at these by name, so a DID whose own row carries no scaling may
  still have scaling — in the table it points at.
- **`TAB_*`** — value→text enumerations, needed to read an enumerated signal.

A note on method, because it bit more than one agent: a string-level scan with a
**4-character minimum** for printable runs silently drops the short scalar cells — `"V"`,
`"-"`, `"1.0"`, `"20"` — which are exactly the cells holding the unit and the scaling. A
parse that uses the 4-character minimum yields names without physics. The table directory
avoids the problem entirely by reading cells positionally against named columns.

Two independent routes to the same directory agreed, which is itself a check: the head
unit/cluster agent located it from the plain (non-XORed) section-pointer header at file
offset `0x68`; I located it by seeding on any structurally valid 80-byte record and walking
the stride in both directions. Both produce the same tables for `t_grtb.prg`.

---

## 3. Controls that passed, per source

Every source agent ran the same two baseline controls — the readable-string count must rise
from a handful to thousands after decoding, and plausible German domain terms must be findable
in each file reported on — plus its own.

| Source | Subject | Controls reported |
|---|---|---|
| `dme.json` | Engine, 5 DME variants | String count PASS (`dme8ff_l` 2 → 153,314; `dme8ff_r` 2 → 153,352; `dme9ff_r` 18 → 138,661; `dme_bx8` 2 → 80,009; `s55` 2 → 81,128). German terms PASS (52 KUEHLMITTEL, 60 OELTEMPERATUR, 93 LADEDRUCK, 45 ETHANOL hits in `dme8ff_l`). **Observed-value consistency PASS**: `0x4300` "Motor-Temperatur" predicts 86.36 °C from raw 3595 against 86.35 observed at warm idle; `0x580F` "Ansaugluft-Temperatur" lands exactly on its 0.75 grid at 9.75 on a cold morning. |
| `rdc_tpm.json` | Tyres, `rdcuds` | String count 2 → 13,667 PASS. Anchors PASS: `REIFENDRUCK` and `SOLLDRUCK` both found. Unit control PASS: pressure unit is `bar`. |
| `driveline.json` | Gearbox, chassis, steering | String count PASS (`gszfbce` 2 → 60,354; `gszfb1` 2 → 46,164; `gsb231` 2 → 37,842). German terms PASS (626 hits in `gszfbce`, 344 in `gszfb1`). **Structural control PASS**: every `SG_FUNKTIONEN` row read back exactly 16 fields against the 16-column header, with valid UDS service values. Negatives explicitly declared reportable. |
| `headunit_cluster.json` | Head unit, cluster, 18 files | Per-file controls, 7 each. Key verification: XOR against all 255 candidates scoring JOBNAME/RESULT/STAT_/ARG_ hits gave **0xF7 = 120, next best 0xD7 = 2**. `komb_j29` 2 → 23,780 strings, German terms found. |
| `body_comfort.json` | 45 body/comfort/energy/steering/restraint/assistance ECUs | String count PASS for all 45 (before 2–47, after 10,621–148,177; none below 1,000). German terms PASS for all 45. |
| `ecu_addresses.json` | 154 diagnostic addresses | XOR decode PASS across all 394 `.grp` files (1,472 → 27,987 strings, 19.0×; `t_grtb.prg` alone 2 → 7,639). **Ground-truth control PASS**: the map places the engine ECU at `0x12`, which had been measured directly on the car. Read-vs-inferred rule: every address tagged as read from BMW data, nothing filled from memory. |

My own additional control, used to settle §4: `t_grtb.prg` re-read via the table directory.
For all 7 tables the **declared** row count and the number of rows **actually readable**
agree exactly — 617, 615, 9, 6, 8, 36, 59 — which is a strong internal-consistency signal,
because a mis-located directory or a wrong cell delimiter would not reproduce seven declared
counts in a row.

---

## 4. Conflicts between sources — both resolved

### 4.1 The BDC address: 0x40, not 0x41 — and a systematic off-by-one in `body_comfort.json`

`body_comfort.json` placed `bdc_g05` at **0x41**; `ecu_addresses.json` placed the body/access
controller at **0x40**. Both derived it from `t_grtb.prg`.

**Resolution: `0x40`.** I enumerated `t_grtb.prg`'s table directory independently. The UDS
assignment table `ZUORDNUNGSTABELLEUDS` (6 columns `ADR_INDEX, SGBD, GRUPPE, BAUREIHE,
STEUERGERAET, VERANTWORTUNG`; data at offset 38315; 615 rows) holds exactly six rows with
`ADR_INDEX = 40`, and all three BDC variants are among them:

```
40 0F1000 | CAS4     | G_CAS | F01 | Car Access System 4
40 0F1001 | CAS4_2   | G_CAS | F01 | Car Access System 4
40 0F16B0 | FEM_20   | G_CAS | F20 | Front Electronic Module
40 0F19C0 | BDC      | G_CAS | F15 | Body Domain Controller
40 0F2050 | BDC_G11  | G_CAS | G11 | Body Domain Controller
40 0F2680 | BDC_G05  | G_CAS | G05 | Body Domain Controller BDC-03 ab SP18
```

Address `0x41` holds exactly **one** row, and it is not a body controller:

```
41 0F1B00 | TMS3_L | G_TMS_L | F01 | TreiberModulScheinwerfer 3 links, CAN-Variante
```

— a left headlamp driver module.

**This is not an isolated disagreement, and that is the more important finding.** Of the 45
ECUs in `body_comfort.json`, 11 carry an address that differs from `ecu_addresses.json`, and
in **every one of the 11 the `body_comfort.json` value is exactly one higher**. I checked all
11 directly against `ZUORDNUNGSTABELLEUDS`; my own read agreed with `ecu_addresses.json` in
**11 of 11**:

| ECU | `body_comfort.json` | `ecu_addresses.json` | My direct read of `t_grtb.prg` |
|---|---|---|---|
| `acsm6` | 0x02 | 0x01 | **0x01** |
| `bcp_sp21` | 0x11 | 0x10 | **0x10** |
| `bdc_g05` | 0x41 | 0x40 | **0x40** |
| `chc01` | 0x39 | 0x38 | **0x38** |
| `cpm_g30` | 0x1C | 0x1B | **0x1B** |
| `dwa_g14` | 0x51 | 0x50 | **0x50** |
| `lem_g11` | 0x50 | 0x4F | **0x4F** |
| `rlm2_1l` | 0x18 | 0x17 | **0x17** |
| `rlm2_2l` | 0x1D | 0x1C | **0x1C** |
| `sec1_g20` | 0x4A | 0x49 | **0x49** |
| `srr40_vl` | 0x29 | 0x28 | **0x28** |

A uniform +1 across eleven unrelated ECUs is a **parsing off-by-one in the source that
produced `body_comfort.json`**, not eleven independent readings that happen to differ.

**Therefore: treat the `ecu_address` column of `body_comfort.json` as unreliable.** Use
`ecu_addresses.json`, or `t_grtb.prg` itself. `catalogue_by_did.json` resolves every entry to
the lower (correct) address and records the disagreement per ECU under
`ecus.<ecu>.ecu_address_conflict`, so the wrong column cannot be picked up silently later.

**Consequence for the collector.** `--survey` carries three probes at `0x41` (`0xF150`,
`0x482F`, `0xE2E6`), added with the comment that `0x40` vs `0x41` was "unresolved between two
sources". It is now resolved: `0x40`. The `0x41` probes are not dangerous — they are
service-`0x22` reads — but they cannot answer anything about the BDC. On an F01 that address
is a headlamp driver module; on this car it is most likely simply absent, and the survey's own
liveness check will skip it after `0xF150` goes unanswered.

### 4.2 `t_grtb.prg` row count: 672 vs 615

**Resolution: neither number describes the file as a whole.** `615` is correct for
`ZUORDNUNGSTABELLEUDS`; the legacy table `ZUORDNUNGSTABELLE` has `617`. Full directory:

| Table | Columns | Data offset | Rows declared | Rows read |
|---|---|---|---|---|
| `ZUORDNUNGSTABELLE` | 5 | 736 | 617 | 617 |
| `ZUORDNUNGSTABELLEUDS` | 6 | 38315 | **615** | 615 |
| `ZUORDNUNGSTABELLEHYBRID` | 6 | 87076 | 9 | 9 |
| `ZUORDNUNGSTABELLEMOTORRADURALT` | 4 | 87750 | 6 | 6 |
| `ZUORDNUNGSTABELLEMOTORRADALT` | 4 | 88138 | 8 | 8 |
| `ZUORDNUNGSTABELLEMOTORRAD` | 4 | 88638 | 36 | 36 |
| `ZUORDNUNGSTABELLEMOTORRADUDS` | 4 | 90827 | 59 | 59 |

Total across all seven: **1,350**. So `615` is confirmed independently for the UDS table,
`617` is the legacy table — the two agents were very likely counting different tables, as
suspected — and `672` reproduces neither a single table nor any sum of them.

---

## 5. Totals

| Measure | Count |
|---|---|
| (ECU, DID) entries | **9,457** |
| Distinct ECUs | 84 |
| Signals (result rows) under those entries | 31,969 |
| Distinct DIDs — *for reference only, never as a key* | **5,279** |
| Entries with machine-readable scaling | 5,987 (63%) |
| Entries with a unit | 5,641 |
| Entries reachable by a writing/actuating service | 783 |
| DIDs claimed by more than one ECU | 2,353 |
| DIDs whose scaling disagrees between ECUs | 78 |
| Entries already covered by the collector `--survey` | 91 |

By subject (`catalogue_by_domain.json`):

| Domain | Entries | Signals | With scaling | In survey | ECUs |
|---|---|---|---|---|---|
| Engine (DME) | 5,469 | 5,469 | 3,818 | 36 | 5 |
| Body, doors, lighting, seats, roof | 1,719 | 20,046 | 1,322 | 2 | 23 |
| Head unit and iDrive | 801 | 265 | 127 | 2 | 6 |
| Instrument cluster | 681 | 117 | 88 | 29 | 7 |
| Driver assistance | 204 | 2,069 | 181 | 0 | 6 |
| Restraints and inertial sensing | 161 | 1,228 | 119 | 2 | 2 |
| Chassis, brakes and stability | 95 | 1,031 | 87 | 4 | 4 |
| Telematics | 72 | 187 | 32 | 0 | 3 |
| Steering (EPS) | 68 | 275 | 61 | 6 | 3 |
| Gearbox and driveline | 67 | 169 | 47 | 3 | 3 |
| Climate | 61 | 532 | 54 | 2 | 2 |
| Tyres (RDC / TPMS) | 31 | 239 | 28 | 5 | 1 |
| Energy and battery | 22 | 329 | 19 | 0 | 1 |
| Network, gateway and Ethernet | 6 | 13 | 4 | 0 | 1 |

Thin, and worth knowing it is thin: **energy** (one ECU), **network**, **telematics** and
**climate**. Rich but shallow per entry: **body** carries 20,046 signals across only 1,719
DIDs, i.e. many multi-field DIDs — exactly the case where the missing byte offsets bite
(§6.2). **Engine** is the deepest and the best scaled. **Assistance** and **telematics** have
no survey coverage at all.

Steering is kept as its own subject rather than folded into chassis, because the sources treat
it separately and the EPS has its own diagnostic address (`0x30`).

---

## 6. Caveats — these apply to every entry

Each entry carries a `caveats` list of codes; `_meta.caveat_codes` in
`catalogue_by_did.json` holds the full text. Three apply to essentially everything.

### 6.1 A missing scaling means BMW did not write it down

A null or `"-"` MUL/DIV/ADD means **BMW did not write a conversion into this SGBD string
table**. It never means the signal is absent, and it never means the raw value is already
physical. 37% of entries are in this state. Establish the scaling against a known reference
before trusting any number derived from such a DID.

The same asymmetry applies to the catalogue as a whole: **a DID absent from an SGBD means BMW
did not write it into that string table, never that the signal does not exist.** And a DID
*present* here is declared by the SGBD for some ECU variant; whether a given car answers it
depends on that car's ECU and software level, which an SGBD cannot tell you.

### 6.2 `RES_*` sub-tables give field order but no byte offsets

A `RES_*` sub-table gives each field's name, type and scaling **in order** — but no byte
offsets and no widths. For any multi-value DID the field boundaries are **unproven** until a
real response length is measured against the expected field count. Three of the source agents
hit this same wall independently, and only the car settles it. The collector's own survey
output says the same thing in its closing note: `len=` matters as much as the value.

This is why the body domain's 20,046 signals across 1,719 DIDs need care: an average of ~12
fields per DID, none of them with a proven boundary.

### 6.3 No J29-specific SGBD exists except the cluster

`komb_j29.prg` — the A90 instrument cluster, diagnostic address `0x60` — is the **only**
J29-specific SGBD in the ISTA set. Its entries carry `j29_native`.

**Every other ECU in this index is a labelled proxy** from the nearest BMW variant, and
carries `proxy_not_j29`: the DME from `dme8ff_r` (MDG1 DME8.x.x, B58 generation), the gearbox
from `gszfbce` (8HP TÜ 2018), the chassis from `dsc_g20`, the steering from `eps_g01`, the
tyres from `rdcuds` (BN2020), the head unit from `nbtevo`. The vocabulary is indicative. Each
DID must be confirmed against the actual car before it is relied on.

A fourth caveat, `write_service`, marks the 783 entries reachable by a writing or actuating
service (2E, 2F, 31, 3D, 11, 14, 27, 28, 85). Many SGBD cells carry both `22` and `2E` for one
identifier — the service byte alone decides whether it reads or writes, and the write side of
these ECUs sets odometer offsets, recalibrates steering sensors and fires airbag circuits.
This index is for reading.

---

## 7. Cross-reference to the collector's `--survey`

`in_survey` on each entry marks the `(ECU address, DID)` pairs that `--survey` already asks:
**59 compiled-in reads** across addresses `0x01, 0x12, 0x18, 0x20, 0x29, 0x30, 0x40, 0x41,
0x60, 0x63, 0x78`. Because the collector addresses an ECU by *diagnostic address* while this
catalogue is keyed by *SGBD shortname*, coverage is matched by address — which is why 59 survey
reads flag 91 entries: one address can map to several catalogued SGBD variants (`0x12` reaches
`dme8ff_r`, `dme_bx8` and `s55`).

`survey_cross_reference` in `catalogue_by_did.json` lists all 59 with `in_catalogue` and
`catalogued_under`. **46 of 59 are catalogued. The 13 that are not break down cleanly:**

- **10 are `0xF150` (SGBD-Index)**, one per address. This is the standard UDS identity
  identifier, which the survey asks first of every ECU precisely because an address does not
  identify a module. The source agents did not catalogue it as a data DID. Not a coverage
  gap — a deliberate omission.
- **3 are the `0x41` probes** (`0xF150`, `0x482F`, `0xE2E6`). They have no catalogued ECU
  behind them because nothing in this index sits at `0x41` — see §4.1.

Coverage by address, catalogued/total: `0x01` 1/2, `0x12` 22/23, `0x18` 3/4, `0x20` 5/6,
`0x29` 4/5, `0x30` 2/3, `0x40` 2/3, `0x41` 0/3, `0x60` 5/6, `0x63` 1/2, `0x78` 1/2.

Twelve of the 84 ECUs have no diagnostic address in `ecu_addresses.json` and so cannot be
survey-matched at all: `cid_90`, `med17_2`, `med17_2n`, `mevd174k`, `mevd176k`, `mevd17kw`,
`msd80`, `msd85`, `t_grtb`, and the three group files `g_motor.grp`, `g_motor2.grp`,
`g_re_dme.grp`. No address was invented for them.

---

## 8. Whole-range sweep — run, complete, and deliberately not merged here

Before the scope narrowed, a sweep of **all 1,243 `.prg` files** was run on the Windows
machine with the table-directory method described in §2. It completed, and its controls
passed. Headline numbers, recorded here because they are a useful independent cross-check on
the six domain files and on the generational divide:

- **1,243** files processed; **1,241** decoded (both baseline controls passed);
  **2** are not EDIABAS objects at all and were listed as unprocessed, not as empty —
  `enc_cne_1.prg` (6,832 bytes, no `@EDIABAS OBJECT` header, no XOR key scores above noise)
  and `sig_gis_1.prg` (128 bytes).
- Readable strings after decoding: median **11,394**, maximum **207,962**; the smallest rise
  was 10×. Six tiny stub SGBDs (2–5 KB: `ads`, `mradwa`, `mrafgr`, `mrarad`, `mrarfh`,
  `t_scod`) rise only to 64–99 strings — they decode correctly under key 0xF7, they are
  simply tiny, and they are reported as such rather than as failures.
- **457** files carry a `SG_FUNKTIONEN` DID table (**63,868** DID rows, **16,573** distinct
  DIDs, 38,481 with scaling). **778** files have a table directory but **no DID table at
  all** — the KWP generation, which addresses measurements by raw request telegram
  (`BETRIEBSWTAB`: `NAME`, `TELEGRAM`, `POS_ADR`, `DATA_TYPE`, `FACT_A`, `FACT_B`) instead.
  **This generational divide is a real property of those files, not a decode failure**: their
  string counts rise normally and their other tables parse cleanly. **8** files have no table
  directory (the 6 stubs plus the 2 non-objects).
- Anchor controls passed: `rdcuds.prg` yields `STAT_REIFENDRUCK_RE0_WERT`
  (unit `bar`, MUL 1.0 / DIV 1000.0 / ADD 0.0) and `STAT_SOLLDRUCK_WERT`; the DME yields
  `STAT_KUEHLMITTELTEMPERATUR_WERT` ("Motor-Temperatur", °C, `raw × 0.1 − 273.14`) and
  `STAT_OELTEMPERATUR_WERT` ("Oeltemperatur nach Filter", °C, `raw × 0.75 − 48`).
- Scaling control: DID `0x4205` "Druck vor Drosselklappe ( Wertebereich von 0...5120hPa )"
  carries MUL 20 / DIV 256, and `65536 × 20 / 256 = 5120` exactly — the scaling columns
  reproduce BMW's own stated range from BMW's own comment.
- Richest ECUs across the whole range, by DID count: `d83bx7c0` (DDE 8.32) 4,860;
  `d94bx7a0` (DDE 9.xx) 3,700; `dme9ff_r` 2,380; `dme8ff_l`/`dme8ff_r` 2,161 each.
  By distinct result names: `hvs_02` (Hochvoltspeicher) 7,593; `gszfbhy1` 6,611;
  `dme8ff_r` 6,541.

**Why it is not merged into these catalogues.** It is overwhelmingly other vehicles —
motorcycles, i3, Rolls-Royce, E36-era clusters, diesel DDEs — and adds noise rather than
signal for this car. One genuinely useful find from it is already reflected above:
`komb_j29.prg` is the A90's own cluster SGBD, and the whole-range description index is what
makes it visible that no other J29 file exists.

**Where it is.** Its per-file artefacts (1,243 per-ECU JSONs, a 16,573-DID global catalogue, a
111,407-signal domain catalogue) stayed on the Windows machine under the device shell's own
scratch directory. They could not be brought into this repository: files in the device shell's
scratch cannot be staged into the container, and writing them into one of the connected
folders — the only staging-eligible location — was refused by the permission classifier. The
numbers above are reported rather than the files. If those artefacts are wanted here, the
practical route is to grant a writable transfer folder on the device, or to re-run the sweep
container-side against staged `.prg` files.

---

## 9. What is in this directory but deliberately not in the merge

`cds_properties.json` / `cds_properties.md` appeared alongside this work and is **not** folded
into these catalogues, for a substantive reason rather than an oversight: it catalogues **CDS
(Car Data Service) property names** reachable from a `bmw::PluginApp` plugin on the NBT Evo,
each with a numeric **CDS ident**. Those are not UDS DataIdentifiers — the file contains no
DID field at all — so they cannot be keyed `(ECU, DID)` and would corrupt the index if forced
into it.

It is worth reading next to this one, though, because it describes the *other* route to many
of the same quantities: CDS is a head-unit-local API that needs no diagnostic session, no ECU
address and no service `0x22`, and 199 of its names were already reported available on this
car. Where a quantity is reachable both ways, CDS is the cheaper and safer read, and this
index is the fallback for what CDS does not expose.

## 10. German and English

Every `*_de` and `*_verbatim` field is BMW's own German source string, kept verbatim and never
translated in place. English readings live only in separate fields — `english_reading`,
`label_en` — and in this document. Where a source agent supplied an English gloss it is
carried in `english_reading`; where it did not, the field is null rather than machine-filled.
