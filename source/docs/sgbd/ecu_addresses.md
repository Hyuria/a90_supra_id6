# ECU diagnostic address map — A90 Supra (BMW series J29)

Built entirely offline from BMW's own data on the user's Windows machine. The car was not touched: no
UDS request was sent, no tunnel opened, `deploy.ps1` not run, nothing SSH'd.

Machine-readable companion: `ecu_addresses.json` in this directory.

---

## 1. Headline answers

| What you asked for | Address | Confidence | Independent sources that say so |
|---|---|---|---|
| Tyre pressure (RDC / TPM) | **0x20** | High | 3 of 3 |
| Gearbox (EGS / GS) | **0x18** | High | 3 of 3 |
| Chassis / stability (DSC) | **0x29** (plus **0x39** for the VIP partner ECU where fitted) | High for 0x29 | 3 of 3 |
| Instrument cluster (KOMBI) | **0x60** | Highest — the only J29-specific row in the whole corpus | 3 of 3, one of them Supra-specific |
| 0x01, observed answering | Airbag / crash safety electronics (ACSM) | High | 3 of 3 |
| 0x06, observed answering | Reversing / surround-view camera module (TRSVC / ICAM) | High for the address's identity | 3 of 3 |
| 0xDF, observed answering | **Not an ECU.** Functional broadcast = "all control units" | High | 1 source, unambiguous; and absent from all address tables |
| Engine ECU at 0x12 (the control) | **0x12 = DME/DDE. Control PASSED.** | — | 3 of 3 |

145 distinct occupied addresses were recovered, not just the ones asked about. The full table is in the
JSON under `addresses`.

---

## 2. Method

### 2.1 Decoding

EDIABAS `.prg` / `.grp` objects are obfuscated with a single-byte XOR. Key **0xF7**, applied with a
256-byte `bytes.translate` table (per the reference decoder at
`/home/claude/fork/source/tools/decode_sgbd.py`), not a per-byte generator.

### 2.2 The three sources that worked

**Source A — `ZuordnungsTabelleUDS` inside `C:\EC-APPS\ISTA\Ecu\t_grtb.prg`.** This is the decisive
one. `t_grtb.prg` is a table-only SGBD holding seven assignment tables. The modern (UDS / BN2020) one
has columns:

```
ADR_INDEX | SGBD | GRUPPE | BAUREIHE | STEUERGERAET | VERANTWORTUNG
```

and rows that look verbatim like this:

```
60 0F27B0 | KOMB_J29 | G_KOMBI | J29 | Instrumentenkombi (APIX) | BMW EE-263 Cogiel
12 0F26B4 | DME8FF_R | G_MOTOR | G05 | Motorelektronik DME-86T0 B58TUE1 SP2018 | ...
20 0F1760 | RDCUDS   | G_RDC   | F25 | Reifen Druck Control Low Cost BN2020    | ...
```

`ADR_INDEX` is **the diagnostic address byte in hex, then the 3-byte SGBD index** that the ECU returns
to UDS `$22 F150`. 621 car-relevant UDS rows were parsed (1177 rows across all seven tables).

**Source B — `ADR | GROBNAME` tables inside vehicle-level SGBDs.** A plain address → short-name lookup.
`security.prg` and `rr1_2020.prg` carry 144 rows each; `messemod.prg` 115; `zgw_01.prg` 110; and
notably `dme8ff_r.prg` — the DME SGBD family that serves the Supra's B58 — carries its own 117-row
copy. 35 of the 1243 `.prg` files hold such a table; 14 of those are BN2020-era, 21 are legacy.

**Source C — PSdZ coding/flash sequences**, `C:\EC-APPS\ISTA\PSdZ\data\psdzdata\mainseries\*\*\mapping\*seq*.xml`:

```xml
<ECU><baseVariantName name="DME8"/><diagnosticAddress physicalOffset="18"/></ECU>
<ECU><baseVariantName name="EGS9"/><diagnosticAddress physicalOffset="24"/></ECU>
<ECU><baseVariantName name="DSC_BRS2"/><diagnosticAddress physicalOffset="41"/></ECU>
<ECU><baseVariantName name="DKOMBI7"/><diagnosticAddress physicalOffset="96"/></ECU>
```

This is genuinely independent: different BMW product, different file format, addresses in **decimal**,
and keyed on PSdZ base-variant names rather than EDIABAS SGBD names. 58 files carried hits, 428
distinct base variants. 18 = 0x12, 24 = 0x18, 41 = 0x29, 96 = 0x60 — it agrees with A and B everywhere
it overlaps.

### 2.3 Where the address actually lives (and the two sources that gave nothing)

The coordinator's relayed finding from the RDC work — that `SG_ADR` is `-` for every entry in
`rdcuds.prg`, so the variant SGBD does not carry its own address — matches what I found from the other
direction, and it is the reason this map is built from group/assignment tables rather than from the
variant SGBDs:

- `SG_ADR` appears exactly once in each variant SGBD, as a **column header** in the job table
  (`... NAME | MUL | DIV | ADD | SG_ADR | SERVICE | ARG_TABELLE | RES_TABELLE`). Verified present in
  `rdcuds.prg`, `dsc_g20.prg`, `gszfbce.prg`, `komb_j29.prg`, `kombsp18.prg`, `dme8ff_r.prg`.
- Independently: **none** of the variant SGBDs for the four target modules contains an `ADR | GROBNAME`
  table. `rdcuds.prg`, `dsc_g20.prg`, `gszfbce.prg` and `komb_j29.prg` are not among the 35 files that
  do. So there is no address anywhere in them.

`g_rdc.grp` spells out the real mechanism in its own job comments:

```
ECU:Reifen Druck Control
ECUCOMMENT:table ZuordnungsTabelleUDS in T_GRTB.PRG
JOBCOMMENT:Zuordnung von ADR_INDEX
JOBCOMMENT:Steuergeraeteadresse ADR   XX      (Hex)
JOBCOMMENT:SGBD-Index 22 F150  INDEX XXXXXX  (Hex)
JOBCOMMENT:zu  Steuergeraetebeschreibungsdatei SGBD
JOBCOMMENT:Gruppendatei                   GRUPPE
JOBCOMMENT:Steuergeraeteklartext           STEUERGERAET
JOBCOMMENT:UDS: $22   ReadDataByIdentifier
JOBCOMMENT:$F150 Sub-Parameter SGBD-Index
```

So: the group file dispatches on (address, `$22 F150` index), and that pair is looked up in
`ZuordnungsTabelleUDS`. The address is a property of the *group* (the function), not of the variant.

**On the `d_*.grp` files.** The brief's hypothesis was right but one generation out of date. The
`d_XXXX.grp` files really are keyed by diagnostic address in the filename, and their `ECUCOMMENT` lists
the variants reachable there:

```
d_0012: ECU=D_0012  ECUCOMMENT=DM338DS0,MS410DS0,...,MSS54DS0,ME9_4N,DDE50,...   (engine ECUs)
d_0070: ECU=D_0070  ECUCOMMENT=RDC, DWS, RDC_53, RDC_KBUS                        (tyre pressure)
d_0080: ECU=D_0080  ECUCOMMENT=IKE, KOMBI39, KOMBI46, KOMBI52, ...               (cluster)
d_0056: ECU=D_0056  ECUCOMMENT=ABSMK20, ABS5, ASC5, DSC5, DSC3, DSC57, DSC_E46   (DSC)
d_0032: ECU=DS2-Getriebesteuerung  ECUCOMMENT=AGS732, GS20, GS832, ..., SMG, SMG2 (gearbox)
```

But those are the **pre-UDS DS2/K-bus generation**. Note `d_0070` for RDC and `d_0080` for the cluster —
different from the modern 0x20 and 0x60. The `d_*` files are therefore only a historical cross-check,
useful because they show which addresses *did not move* between eras (0x12 engine, 0x20 RDC, 0x29 DSC,
0x60 KOMBI, 0x01 airbag family) and which did. The modern equivalents are the `g_*.grp` files, which
carry no address in the filename and delegate to `t_grtb.prg`. 

**`C:\EC-APPS\ISTA\ECUFunctions` — gave nothing.** All 26 files were checked: no address field of any
kind. The tag set is job/result metadata only (`Title_*`, `AdapterPath`, `Name`,
`FunctionNameResult`, `Format`, `Phase`, `EcuJobId`, …). There is no `DiagAddress`, `Adresse`,
`EcuAddress`, `DiagnosticAddress` or `physicalOffset` tag in any of them. Stating this plainly because
the brief expected it to be useful: it is not, for addresses.

**`C:\EC-APPS\ISTA\SQLiteDBs` — gave nothing usable.** The one database that most likely held an
authoritative ECU table, `DiagDocDb.sqlite` (6.4 GB), **is not a SQLite file**. Its first bytes are
`8E 9D 09 41 4F 37 D0 04 B3 1D 37 41 …`, high-entropy, and `sqlite3` rejects it with *"file is not a
database"*. ISTA encrypts or packs it. The other six (`streamdataprimitive_*.sqlite`,
`xmlvalueprimitive_*.sqlite`, 109 GB together) open fine but their schemas hold only
`(id, modified, deleted, blob)` document stores plus an FTS5 index over repair documentation — no ECU
table, no address column, nothing resembling one. `sqlite3` CLI is absent on that machine; Python 3
with `sqlite3` 3.37.2 is present and was used, read-only (`file:…?mode=ro&immutable=1`), schema-first,
with no table scans.

So the honest ranking of authority is: **`t_grtb.prg` first, the `GROBNAME` tables second, PSdZ third,
and the 109 GB of SQLite and the ECUFunctions XML contributed nothing.**

---

## 3. Controls

### (a) XOR decode — PASS

Readable-string count before vs after XOR 0xF7:

| Scope | Before | After | Ratio |
|---|---|---|---|
| All 394 `.grp` files | 1 472 | 27 987 | 19.0× |
| `t_grtb.prg` alone | 2 | 7 639 | 3 820× |
| `d_0012.grp` | 2 | 486 | 243× |
| `d_0010.grp` | 2 | 493 | 247× |

A handful before, thousands after, and the output is coherent German engineering text with structured
table headers. Decode is sound.

### (b) Engine ECU at 0x12 — PASS

This is the control that decides whether anything here is trustworthy, so all three sources were
checked separately:

- **Source A:** 62 rows at 0x12, all in group `G_MOTOR`, all labelled *Motorelektronik* or
  *Dieselelektronik*. Includes `12 0F26B4 | DME8FF_R | G_MOTOR | G05 | Motorelektronik DME-86T0
  B58TUE1 SP2018` — the B58 DME family of the Supra's generation. 0x13 holds `G_MOTOR2`, the V8/V12
  slave bank and the DME8 second channel. Nothing else is at 0x12 in the car tables.
- **Source B:** `0x12 → DME/DDE` in **all 14** BN2020-era `GROBNAME` tables, including the engine ECU's
  own SGBD `dme8ff_r.prg`.
- **Source C:** `DME`, `DME2`, `DME7`–`DME14`, `DME_BAC*`, `DME_IK`, `EDME`, `EDME2`, `FCCU` — every one
  carries `physicalOffset="18"` = 0x12.

The map agrees with the measurement on the car. No source disagrees. The method is not being quietly
preferred over the measurement — it independently reproduced it.

As a bonus consistency check with no bearing on the control: the legacy DS2 table and even the two
motorcycle tables also put the engine ECU at 0x12 (`d_0012.grp`; `X_BMSX`, `MRBMSK` etc. at 0x12). The
engine has been at 0x12 across every BMW generation in this dataset.

### (c) Read vs inferred

Everything in the JSON `addresses` block is **read from BMW's data**, with the source tagged per entry
in the `evidence` field. Nothing was filled in from general BMW knowledge or memory. The two places
where I am short of data say so rather than guessing:

1. **Which modules the Supra physically has.** The data gives the address of each *function*; it is not
   a build list for this car. Exactly one J29 row exists in the entire EDIABAS corpus (the cluster, at
   0x60). Every other module's address is the address of its group, which is series-independent —
   strong for "where to ask", silent on "whether it is there".
2. **Whether the A90's DSC is split across 0x29 and 0x39.** Both configurations exist in BMW's data for
   this platform generation; the offline files cannot tell which the Supra uses. Both addresses are
   *read* values, not guesses, and are reported as such.

### An extra structural check worth stating

Across all 621 BN2020 car rows, 178 distinct EDIABAS groups map to **exactly one address each — zero
exceptions**. That is the structural reason an address can be trusted as the address of a function. The
converse does happen: one address can host two *mutually exclusive* roles (0x20 is RDC on a car with a
tyre-pressure module and SRR_VR on one with a front-right short-range radar), which is why the table
lists both occupants.

---

## 4. The specific answers, with evidence

### 4.1 Tyre pressure (RDC / TPM) → **0x20**

```
20 0F13A0 | RDC_01  | G_RDC | F01 | Reifen Druck Control
20 0F1670 | RDC_03  | G_RDC | F03 | Reifen Druck Control Sicherheitsfahrzeug
20 0F1760 | RDCUDS  | G_RDC | F25 | Reifen Druck Control Low Cost BN2020
```

- `GROBNAME`: `0x20 → RDC/SRR_VR` in `security.prg`, `rr1_2020.prg`, `messemod.prg`; `0x20 → RDC` in
  `dme8ff_r.prg` and the other DME tables.
- PSdZ: base variants `RDC` and `X_RDC` both `physicalOffset="32"` = 0x20, in series groups
  F001 F010 F020 F025 RR21 S15A S18A.
- Legacy cross-check: the DS2 table also has 0x20 = `D_RDC` (`RDC_E65`, `RDC_60`, `RDC_CAN`, `RDCKWP`).
  The address did not move.

**Two warnings.** 0x20 is shared with `G_SRR_VR` (front-right short-range radar, G05/I20) — a car has
one or the other. And "TPM" in BMW's vocabulary is **not** tyre pressure: `X_TPM` / `X_TPM2` / `X_TPM4G`
at 0x61 are the motorcycle *Telematik Plattform Modul*, sitting in group `G_MRTPM` alongside
`X_WAVE`. 0x61 on a car is `G_ECALL` (telematics / emergency call). Do not chase 0x61 for tyre pressure.

### 4.2 Gearbox (EGS / GS) → **0x18**

24 rows at 0x18, all `G_EGS`, all *Getriebesteuergerät*:

```
18 0F25D0 | GSZFBCE  | G_EGS | G05 | Getriebesteuergeraet 8HP T 2018
18 0F21D0 | GSZFB1   | G_EGS | G11 | Getriebesteuergeraet 8HPxx
18 0F2D60 | GSZF04GA | G_EGS | G14 | Getriebesteuergeraet ZF Generation 04 GA SP18
```

- `GROBNAME`: `0x18 → EGS` in every BN2020-era table including `dme8ff_r.prg`.
- PSdZ: `EGS`, `EGS2`…`EGS10` all `physicalOffset="24"` = 0x18. `EGS8` and `EGS9` appear in the **S18A**
  (ServicePack 2018) series group, the generation the Supra belongs to.
- Legacy note: the DS2-era gearbox was at 0x32 (`d_0032.grp`: AGS732, GS8xx, SMG). The modern answer
  is 0x18. The E72 hybrid table also has `TCM_72` at 0x18.

The A90's ZF 8HP should report an index in the `GSZFBCE` / `GSZFB1` family.

### 4.3 Chassis / stability (DSC) → **0x29**, with **0x39** as the VIP partner

16 rows at 0x29, all `G_DSC`:

```
29 0F2510 | DSC_G20  | G_DSC | G20    | Dynamische Stabilitaetskontrolle
29 0F2500 | IB_G05   | G_DSC | G05    | Integriertes Bremssystem (Bremsregelsystem)
29 0F2100 | DSC_G11  | G_DSC | G11    | Dynamische Stabilitaetskontrolle
29 0F2850 | DSC_G30N | G_DSC | G30    | Dynamische Stabilitaetskontrolle EBC460 SP2018
```

- `GROBNAME`: `0x29 → DSC` in **every** table, modern and legacy alike — one of the most stable
  assignments in the whole dataset.
- PSdZ: `DSC`, `DSC2`, `DSC3`, `DSC4`, `DSC_BRS`, `DSC_BRS2`, `DSC_BRS_IB`, `DSC_BRS_IB3`, `IB_BRS`,
  `IB_BRS2` all `physicalOffset="41"` = 0x29.

**The 0x39 caveat, read from the data not inferred.** On SP2015/SP2018 platforms the brake/stability
function can be split in two: the brake-regulation ECU at 0x29 and a *virtual integration platform*
partner at 0x39 (= 57 decimal):

```
39 0F2530 | VIP_G05 | G_VIP | G20 | Dynamische Stabilitaetskontrolle (Virtuelle Integrationsplattform)
39 0F2520 | VIP_G05 | G_VIP | G05 | Integriertes Bremssystem (Virtuelle Integrationsplattform)
```

PSdZ confirms: `DSC_VIP`, `DSC_VIP2`, `DSC_VIP_IB`…`DSC_VIP_IB4`, `IB_VIP`, `IB_VIP2` all at
`physicalOffset="57"` = 0x39, and both `DSC_BRS*` (0x29) and `DSC_VIP*` (0x39) are present in the S15A
and S18A series groups. Note the G20 row at 0x39 — the Supra's closest sibling platform. The offline
data cannot say whether the A90 has the VIP partner. Start at 0x29; if it answers but a signal you
expect is absent, 0x39 is the next address to read.

### 4.4 Instrument cluster (KOMBI) → **0x60** — the one Supra-specific result

Verbatim, the only two J29 rows in the entire EDIABAS corpus:

```
60 0F27B0 | KOMB_J29 | G_KOMBI | J29 | Instrumentenkombi (APIX) | BMW EE-263 Cogiel
60 0F2820 | KOMB_J29 | G_KOMBI | J29 | Instrumentenkombi (OABR) | BMW EE-263 Cogiel
```

`J29` is the Toyota Supra in BMW's series list (it sits in the same `BAUREIHE` column as E46…G70, I20,
RR21, U06). And `komb_j29.prg` exists as a real SGBD in the `Ecu` folder.

- 31 rows at 0x60 overall, all `G_KOMBI`, F01 through U26.
- `GROBNAME`: `0x60 → KOMBI` in every table, modern and legacy.
- PSdZ: `KOMBI`, `KOMBI2`, `BKOMBI`, `BKOMBI2`, `DKOMBI`…`DKOMBI8`, `X_KOMBI`…`X_KOMBI6` all
  `physicalOffset="96"` = 0x60.

This is the highest-confidence entry in the document: three independent sources plus a row that names
this exact car.

### 4.5 0x01 → Airbag / crash safety electronics (ACSM)

```
01 0F1020 | ACSM3  | G_AIRBAG | F01 | Airbag-Elektronik
01 0F16E0 | ACSM4  | G_AIRBAG | F20 | Airbag-Elektronik (Bosch)
01 0F16E5 | ACSM4  | G_AIRBAG | F25 | Airbag-Elektronik (Conti)
01 0F2040 | ACSM5  | G_AIRBAG | G11 | Airbag-Elektronik 35up
01 0F28C0 | ACSM6  | G_AIRBAG | I20 | Airbag-Elektronik
```

- `GROBNAME`: `0x01 → AIRBAG` in all 14 BN2020-era tables.
- PSdZ: `ACSM`, `ACSM2`, `ACSM5`, `ACSM6` all `physicalOffset="1"`.
- Legacy: 0x01 = `D_SIM` (`SIM` *Sicherheits-Informationsmodul*, `MRS5`, `MRS7`, `ACSM60`, `ACSM2`) —
  same function, older names.

The ACSM stores the VIN, so a correct VIN from 0x01 is consistent with this being the real airbag
module rather than an artefact of the tunnel.

### 4.6 0x06 → Reversing / surround-view camera (TRSVC / ICAM)

```
06 0F11E0 | TRSVC01  | G_TRSVC | F01 | Top-, Rear, Sideview Kamera
06 0F1D00 | ICAM_F15 | G_TRSVC | F15 | Top-, Rear, Sideview Kamera ICAM
06 0F2120 | ICAM2    | G_TRSVC | G11 | ICAM2 Surround View System/Rueckfahrkamera Standalone
06 0F2128 | ICAM2    | G_TRSVC | G30 | ICAM2 Surround View System/Rueckfahrkamera Standalone
06 0F2AE0 | RVC_30   | G_TRSVC | I20 | Rear View Camera
```

- `GROBNAME`: `0x06 → TRSVC` in the BN2020-era tables (`TSVC` in two of them).
- PSdZ: `TRSVC`, `ICAM`, `ICAM2`, `ICAM3`, `ICAM4`, `RVC`, `UCAP` all `physicalOffset="6"`, in series
  groups F020 F025 F056 I001 RR21 S15A S15C S18A.
- Legacy: 0x06 was `D_STVR` (passenger-side door satellite) — a different, older assignment, so do not
  mix eras here.

A camera module answering a VIN read is plausible; on BN2020 cars most ECUs mirror the VIN. If you want
certainty about what is actually sitting there, read `$22 F150` at 0x06 and look the returned index up.

### 4.7 0xDF → not an ECU: the broadcast address

The `F_ADR` / `F_ADR_TEXT` table, present in seven SGBDs, has exactly one row:

```
NR | F_ADR | F_ADR_TEXT
0xDF | ALL  | alle Steuergeraete
```

Found in `security.prg`, `obd.prg`, `f01.prg`, `messemod.prg`, `rr1_2020.prg`, `x_k001.prg`,
`x_ks01.prg`. *"alle Steuergeräte"* = *all control units*.

Negative evidence to match: 0xDF appears as a diagnostic address in **none** of the seven assignment
tables in `t_grtb.prg` (1177 rows), **none** of the `ADR | GROBNAME` tables, and **none** of the 428
PSdZ base variants. It is not an ECU.

**What this means for the collector.** Addressing 0xDF is a functional broadcast: whichever reachable
ECU answers first gives you its data, so the VIN you saw from 0xDF says nothing about which module
replied, and any live value read there comes from an arbitrary ECU. It is also a plausible contributor
to the wedged diagnostic link — a broadcast can draw several concurrent responses into a tunnel built
for a single responder. Never use 0xDF for a deterministic read.

One lookalike to avoid: several KOMBI SGBDs carry
`JOBCOMMENT:Gueltiger Adressbereich: 0x10 - 0xDF (416 Bytes)`. That is the byte-offset range inside the
*Fahrzeugauftrag* (vehicle order) memory, not an ECU address range.

### 4.8 0x12 → engine ECU. Does BMW's data agree? Yes.

See §3(b). All three sources, plus the legacy and motorcycle tables, put the engine ECU at 0x12.

---

## 5. Read `$22 F150` before you trust any DID

The RDC investigation's recommendation is right and this data supports it directly. `$22 F150`
(ReadDataByIdentifier, SGBD-Index) returns a 3-byte value which, paired with the address, is the
`ADR_INDEX` key of `ZuordnungsTabelleUDS` — so it names the exact SGBD. This is how ISTA itself
resolves an ECU, and it is one bounded request rather than a scan. Because DID numbering is
variant-specific, a mismatch reads the wrong bytes **silently, with no negative response**.

Expected values (full lists in the JSON under `sgbd_index_f150`):

**0x20 — tyre pressure.** `0F1760` → `RDCUDS` ("Reifen Druck Control Low Cost BN2020"). This is the one
to expect if the collector is written against `rdcuds`. Also `0F13A0` → `RDC_01`, `0F1670` → `RDC_03`.
If instead you get `0F2600` or `0F2608`, that is `SRR01_VR` / `SRR40_VR` — a front-right radar, not
tyre pressure, and the read must be abandoned.

**0x60 — cluster.** `0F27B0` or `0F2820` → `KOMB_J29` (APIX / OABR respectively) → use `komb_j29.prg`.
`0F2800` → `KOMBSP18` (G20 Basis SP2018) → use `kombsp18.prg`. Those two SGBDs have different DID sets,
so this read genuinely matters.

**0x18 — gearbox.** `0F25D0` → `GSZFBCE` (8HP T 2018, G05) is the most likely for an A90 with the ZF
8HP; `0F21D0` → `GSZFB1` (8HPxx, G11) next.

**0x29 — DSC.** `0F2510` → `DSC_G20`, the closest sibling platform. `0F2500` → `IB_G05`,
`0F2100` → `DSC_G11`, `0F2850` → `DSC_G30N`.

**0x39 — DSC VIP (if present).** `0F2530` → `VIP_G05` as listed under G20.

**0x12 — engine.** Expect a value in the `DME8FF_R` block; `0F26B4` is "DME-86T0 B58TUE1 SP2018" (G05).
Neighbours: `0F242A` (DME-860 B58TUE0 SP2015), `0F2428`/`0F2429` (DME-861 / DME-86R B58TUE0 SP2011),
`0F26E8` (DME-86T0 S58TUE0 — the S58, i.e. the G8x M-car engine).

**Caveat on all of the above.** These indices are read verbatim from `ZuordnungsTabelleUDS`. No J29 row
exists at any address except 0x60, so for every other module the index your car returns may be one of
the listed siblings, or a value absent from this ISTA build. In that case record the raw value rather
than assuming the nearest match.

---

## 6. Things that will bite if ignored

1. **Do not mix the DS2 and UDS eras.** `t_grtb.prg` also holds the pre-UDS table (448 rows) and three
   motorcycle tables. Several addresses differ: 0x06 = door satellite (not camera), 0x32 = gearbox
   (not car-sharing), 0x56 = ABS/DSC5 (not roof module), 0x70 = RDC (nothing there in the UDS table),
   0x80 = cluster (not rear radar), 0xC0 = ZIS. The addresses that are the *same* in both eras are
   0x12 engine, 0x29 DSC, 0x20 RDC, 0x60 KOMBI and the 0x01 airbag family.
2. **One address can host two mutually exclusive roles.** 0x20 RDC / SRR_VR; 0x02 SZL / 48V battery;
   0x08 heading control / rear-right radar; 0x3D HUD / coach-door satellite; 0x54 48V PCU / radio.
   Resolve with `$22 F150`, never by assumption.
3. **0xA0 was reassigned.** Older BN2020 tables say `CIC_HD` (hard-disk head unit); the 2020-era ones
   say `LIDARVL`. Both are BMW data.
4. **0xB1–0xCD are contested.** `rr1_2020.prg` alone defines two blocks of bus-segment proxies
   (`FZM-Slave Body-CAN`, `Teilnetz-Slave FlexRay`, …) that overlap the lidar and Urban-Pilot addresses.
   They are not real modules. Listed in the JSON under `virtual_subnet_slave_addresses` so that a hit
   there is not mistaken for one.
5. **Do not blind-scan 0x00–0xFF.** The occupied set is the 145 addresses in the JSON, and on a
   two-seat coupe most of them are absent (no coach doors, no convertible module, no rear seat modules,
   no lidar, no 48V). Scanning is what has been wedging the link; the (address, `$22 F150`) lookup
   replaces it.
6. **The gateway is 0x10** (`ZGW` / `BDC_GW` / `FEM_GW` / `BCP`) and **0x40 is the body/access
   controller** (`CAS` / `BDC_BODY` / `FEM_BODY`). Worth knowing which one your tunnel terminates on.
7. **The head unit the app runs on is 0x63** (`G_MMI`, `NBTEVO` among its SGBDs).
