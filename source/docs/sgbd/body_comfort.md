# Body, comfort, lighting, energy, steering, restraints and assistance

Diagnostic vocabulary of the non-powertrain, non-chassis ECUs, extracted offline from the
EDIABAS SGBD files in `C:\EC-APPS\ISTA\Ecu` (1637 files in the folder).
Target vehicle: 2020 Toyota GR Supra (A90), BMW internal series code **J29**.

**Nothing here was read from the car.** No ECU was contacted, nothing was written, `deploy.ps1`
was not run. Every value below is a description of what BMW wrote into the SGBD, so each signal
still needs validating against the vehicle before you build on it.

Machine-readable companion: [body_comfort.json](body_comfort.json) (45 ECUs, 25,897 read signals, 4,298 catalogue DIDs).

---

## 1. How this was extracted

XOR key **0xF7**, applied through a single 256-byte translate table.

The important structural finding is that an SGBD is not just a bag of strings. It carries a
**table directory**, and reading it is what makes the scalings and DataIdentifiers trustworthy:

```
directory record (80 bytes):
    char[64] name (NUL-padded) | u32 data_offset | u32 zero | u32 cols | u32 rows

table body at data_offset:
    NUL-separated cells - one header row naming `cols` columns, then `rows` data rows
    an empty cell is written "-"
```

Because `cols` and `rows` come from the directory, the reader cannot over-run a table, and short
numeric cells such as `1.0` or `128.0` survive. That last point matters: a reader that requires
printable runs of 4 or more characters silently drops exactly those cells, and the scalings come
out blank.

Two table shapes carry the vocabulary:

| Table | Columns |
| --- | --- |
| `SG_FUNKTIONEN` (per-ECU DID catalogue) | `ARG ID RESULTNAME INFO EINHEIT LABEL L/H DATENTYP NAME MUL DIV ADD SG_ADR SERVICE ARG_TABELLE RES_TABELLE` |
| `RES_0x....` (one per multi-value DID) | `RESULTNAME EINHEIT L/H DATENTYP MASKE NAME MUL DIV ADD INFO` |

    physical = raw * MUL / DIV + ADD

A single-value DID carries its unit and scaling in its own `SG_FUNKTIONEN` row. A multi-value DID
leaves those cells `-` and names a `RES_*` table instead; that table is then resolved **through the
directory by name**. Since the table name embeds the identifier (`RES_0xDB99_D` belongs to DID
`0xDB99`), every sub-signal in this report carries a DID read out of the file rather than guessed.

That detail is load-bearing. The obvious shortcut - assume the `RES_*` tables sit in the same order
as the rows referencing them - was tested and **does not hold**: `eps_g11` has 20 `RES_TABELLE`
references against 16 tables matching the sub-table row shape. Had I used ordering, roughly a fifth
of the attributions would have been silently wrong.

Field conventions used throughout:

| Field | Meaning |
| --- | --- |
| `german_verbatim` | the INFO column, copied verbatim out of the decoded file |
| `english_reading` | hand-written by the analyst; present only on the curated priority signals |
| `english_gloss` | MECHANICAL term substitution, not a translation - a convenience index only, and it may be wrong or incomplete; never cite it as what the file says |
| `mul / div / add` | verbatim MUL, DIV, ADD cells; "-" means the SGBD does not write a scaling for that signal (typically an enumerated or bit-coded value) |
| `invalid` | invalid-value sentinels quoted from the enum table or the German text |
| `via` | SG_FUNKTIONEN if the signal is a single-value catalogue row, otherwise the RES_* table name |

- A missing DID, unit or scaling means "not written down in this SGBD", never "does not exist".
- This is a string/table-level extraction, not a bytecode decompilation. It recovers what an ECU can be asked and what comes back; it does not recover the job logic that turns an argument into request bytes.
- Nothing here was read from the car. No ECU was contacted. Every value is a description of what BMW wrote in the SGBD, so each signal still needs validation against the vehicle before use.

---

## 2. Which variants are plausible, and why

### The headline: ISTA has almost nothing J29-specific

Every one of the 1637 .prg/.grp files in the folder was de-obfuscated and searched for the strings J29 and G29.

> J29 appears in only 12 files. Excluding diesel DDE files whose G29 hits are unrelated, the J29-bearing files are: bcp_sp21, flm02_l, flm02_r, flm02x_l, flm02x_r, flm2_1_l, flm2_1_r, rlm2_1l, rlm2_1r, rlm2_2l, rlm2_2r, t_grtb.

`t_grtb.prg` turned out to be the EDIABAS **ZuordnungsTabelle** - the authoritative map of ECU
diagnostic address to SGBD, functional group, vehicle series and German ECU name. 672 rows parsed.
Its J29 and G29 coverage is the whole answer to question 1:

| | |
| --- | --- |
| J29 rows | EXACTLY TWO, both the instrument cluster: KOMB_J29 at address 0x60, group G_KOMBI, "Instrumentenkombi (APIX)" and "Instrumentenkombi (OABR)". |
| G29 rows | EXACTLY ONE: CVM_G29 at address 0x24, group G_CVM, "Cabrio Verdeck Modul". |

ISTA ships NO J29-specific SGBD for any domain in this report. The only J29-native SGBD in the whole folder is the cluster, which belongs to another agent. The only G29-named SGBD is the folding-roof module, which a coupe does not have. Therefore every ECU mapped here is either an ECU whose own vehicle-series coding table lists J29, or an explicitly labelled proxy.

So the variants here fall into three tiers, and the tier is recorded on every ECU.

### Tier 1 - the SGBD's own vehicle-series table lists J29

`bcp_sp21`, `flm02_l`, `flm02_r`, `flm02x_l`, `flm2_1_l`, `rlm2_1l`, `rlm2_2l`

These SGBDs carry J29 inside their own vehicle-type coding enumeration. In the front light modules the table reads value 0x54 = G29 and 0x5E = J29; BCP_SP21 carries a combined code 0x12 = G29_J29.

**This is BMW light-module and base-platform software that knows the Supra exists. It is NOT proof that this exact part is fitted to this car - a coding enumeration lists what the software can be coded for, nothing more.**

### Tier 2 - G29 mentioned

`bdc_g05`, `cvm_g29` - bdc_g05 contains G29 in a vehicle-type table; cvm_g29 is G29-named outright.

### Tier 3 - labelled proxies

For each ECU functional group, the SGBD that t_grtb assigns to the nearest contemporary G-series - the SP18 generation (G05, G11, G20, G30, G01) that the A90 belongs to. BDC_G05 is described in t_grtb as "Body Domain Controller BDC-03 ab SP18", which is the right generation.

**Every ECU in this report not in tier 1 or tier 2 is a PROXY. Addresses, DIDs and scalings are real for the series named, and must be confirmed against the A90 before use.**

### The ECUs covered

Address, series and German name are read from `t_grtb.prg`. "NA" marks an ECU whose data decoded
fine but which this car does not have - see section 5.

| SGBD | Addr | Series | Group | German name | Domain | Tier | Catalogue DIDs | Read signals | Write-capable | NA |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `bdc_g05` | 0x41 | G05 | G_CAS | Body Domain Controller BDC-03 ab SP18 | body electronics + central gateway + 12 V energy management | 2 (G29) | 401 | 2519 | 775 |  |
| `bdc_g11` | 0x40 | G11 | G_CAS | Body Domain Controller | body electronics + central gateway | 3 (proxy) | 403 | 1120 | 306 |  |
| `bdc` | 0x40 | F15 | G_CAS | Body Domain Controller | body electronics + central gateway | 3 (proxy) | 405 | 1198 | 276 |  |
| `ihka_g05` | 0x78 | G05 | G_KLIMA | Klimaautomatik | climate | 3 (proxy) | 88 | 388 | 261 |  |
| `ihka_g11` | 0x78 | G11 | G_KLIMA | Klimaautomatik | climate | 3 (proxy) | 62 | 144 | 211 |  |
| `eps_g05` | 0x30 | G05 | G_EPS | Elektrische Lenkung | steering | 3 (proxy) | 30 | 112 | 29 |  |
| `eps_g11` | 0x30 | G11 | G_EPS | Elektrische Lenkung | steering | 3 (proxy) | 29 | 65 | 8 |  |
| `eps_g01` | 0x30 | G01 | G_EPS | Elektrische Lenkung | steering | 3 (proxy) | 46 | 88 | 56 |  |
| `acsm5` | 0x01 | G11 | G_AIRBAG | Airbag-Elektronik 35up | airbag / restraints + inertial sensing | 3 (proxy) | 88 | 560 | 49 |  |
| `acsm6` | 0x02 | I20 | G_AIRBAG | Airbag-Elektronik | airbag / restraints + inertial sensing | 3 (proxy) | 156 | 668 | 53 |  |
| `fzd_g11` | 0x56 | G11 | G_FZD | Funktionszentrum Dach | roof function centre (lighting, roof, sensors) | 3 (proxy) | 101 | 341 | 202 |  |
| `uss_g05` | 0x2C | G05 | G_PMA | Ultraschallsensor Steuergerät | parking sensors / ultrasonic | 3 (proxy) | 45 | 258 | 0 |  |
| `uss_g11` | 0x2C | G11 | G_PMA | Ultraschallsensor Steuergerät | parking sensors / ultrasonic | 3 (proxy) | 46 | 250 | 7 |  |
| `chc01` | 0x39 | G05 | G_EHC | Combined Height Control | suspension / ride height | 3 (proxy) | 35 | 286 | 19 | NA |
| `lem_g11` | 0x50 | G11 | G_LEM | Light Effect Manager | lighting (light effect manager) | 3 (proxy) | 25 | 524 | 2 |  |
| `fas_g11` | 0x6D | G11 | G_FAS | Sitzmodul Fahrer | seats (driver) | 3 (proxy) | 45 | 402 | 304 |  |
| `bfs_g11` | 0x6E | G11 | G_BFS | Sitzmodul Beifahrer | seats (passenger) | 3 (proxy) | 45 | 402 | 304 |  |
| `hkfm_g11` | 0x0D | G11 | G_HKFM | Heck- Funktionsmodul | tailgate / rear function | 3 (proxy) | 98 | 328 | 36 |  |
| `vdp_g11` | 0x76 | G11 | G_VDC | Virtuelle Dynamik Plattform | virtual dynamics platform | 3 (proxy) | 66 | 537 | 10 |  |
| `sas_g11` | 0x22 | G11 | G_SAS | Sonderausstattung-Steuergerät | special-equipment ECU | 3 (proxy) | 42 | 123 | 18 |  |
| `gws_g11` | 0x5E | G11 | G_GWS | Gangwahlschalter | gear selector | 3 (proxy) | 28 | 94 | 0 |  |
| `gws_g05` | 0x5E | G05 | G_GWS | Bedienzentrale Mittelkonsole Gangwahlschalter | gear selector / centre-console control | 3 (proxy) | 18 | 33 | 0 |  |
| `zbe7` | 0x67 | G05 | G_ZBE | Zentrale Bedieneinheit | central controller (iDrive input) | 3 (proxy) | 30 | 123 | 17 |  |
| `atm02` | 0x61 | G20 | G_ECALL | Advanced Telematic Module 2 | telematics | 3 (proxy) | 63 | 173 | 80 |  |
| `frr_g11` | 0x21 | G11 | G_ACC | Full Range Radar | driver assistance (long-range radar) | 3 (proxy) | 49 | 508 | 15 |  |
| `kafasg11` | 0x5D | G11 | G_KAFAS | Kamerabasiertes Fahrerassistenzsystem | driver assistance (camera) | 3 (proxy) | 121 | 903 | 32 |  |
| `flm01_l` | 0x43 | G11 | G_LHM_L | Frontlichtmodul links | lighting (front light module) | 3 (proxy) | 66 | 792 | 138 |  |
| `flm02_l` | 0x43 | G05 | G_LHM_L | Frontlichtmodul links | lighting (front light module) | 1 (J29) | 67 | 654 | 98 |  |
| `flm02_r` | 0x44 | G05 | G_LHM_R | Frontlichtmodul rechts | lighting (front light module) | 1 (J29) | 67 | 654 | 98 |  |
| `flm2_1_l` | 0x43 | I20 | G_LHM_L | Frontlichtmodul links | lighting (front light module) | 1 (J29) | 101 | 751 | 185 |  |
| `flm02x_l` | 0x43 | G30 | G_LHM_L | Frontlichtmodul Max links | lighting (front light module) | 1 (J29) | 89 | 742 | 143 |  |
| `rlm_1l` | 0x17 | G05 | G_RLM_1L | Rücklichtmodul Seitenwand-(1) links | lighting (rear light module) | 3 (proxy) | 30 | 87 | 170 |  |
| `rlm_2l` | 0x1C | G05 | G_RLM_2L | Rücklichtmodul Heckklappe-(2) links | lighting (rear light module) | 3 (proxy) | 29 | 87 | 170 |  |
| `rlm2_1l` | 0x18 | I20 | G_RLM_1L | Rücklichtmodul 2 Seitenwand-(1) links | lighting (rear light module) | 1 (J29) | 65 | 471 | 28 |  |
| `rlm2_2l` | 0x1D | I20 | G_RLM_2L | Rücklichtmodul 2 Heckklappe-(2) links | lighting (rear light module) | 1 (J29) | 64 | 471 | 28 |  |
| `cvm_g29` | 0x24 | G29 | G_CVM | Cabrio Verdeck Modul | folding roof | 2 (G29) | 24 | 438 | 41 | NA |
| `bcp_sp21` | 0x11 | U06 | G_ZGW | Basis Central Platform ab SP2021 | body electronics (base central platform template) | 1 (J29) | 878 | 5742 | 1432 |  |
| `ens` | 0x11 | G11 | G_ENS | Ethernet-Switch | Ethernet switch | 3 (proxy) | 13 | 13 | 12 |  |
| `dwa_g14` | 0x51 | G14 | G_CANSIN | DWA mit Sirene / Neigungsgeber Cabrio | alarm / tilt sensor | 3 (proxy) | 28 | 84 | 243 |  |
| `sec1_g20` | 0x4A | G20 | G_SECUR1 | Sicherheitsfahrzeugmodul | security vehicle module | 3 (proxy) | 24 | 34 | 13 |  |
| `emars_v1` | 0x25 | G11 | G_ARS_V | Elektromechanische Aktive Rollstabilisierung vorne | active roll stabilisation | 3 (proxy) | 37 | 169 | 20 | NA |
| `batt48` | 0x02 | G30 | G_BATT48 | Batteriesteuergerät 48V | energy (48 V battery ECU) | 3 (proxy) | 42 | 329 | 10 | NA |
| `hc2_g11` | 0x08 | G11 | G_HC | Heading Control (Spurwechselwarnung) | driver assistance (heading control) | 3 (proxy) | 37 | 66 | 7 |  |
| `srr40_vl` | 0x29 | I20 | G_SRR_VL | Short Range Radar vorne links | driver assistance (short-range radar) | 3 (proxy) | 52 | 84 | 48 |  |
| `cpm_g30` | 0x1C | G30 | G_CPM | Car Pad Modul | car pad module (wireless charging) | 3 (proxy) | 20 | 2082 | 8 |  |

---

## 3. The signals worth building on

66 curated signals. All are plain UDS service `22` reads - verified, none of them is a
dual-service identifier. `german_verbatim` is copied out of the file; the English reading is mine
and is kept in a separate column so the two are never confused.

### 3.1 Inertial data - the single best find

The airbag ECU exposes a **full 6-axis IMU** on one DID: three accelerations and three angular
rates, each with its own validity qualifier, all with real scalings. For a track car this is the
most valuable thing in these domains by a wide margin - lateral and longitudinal g, yaw rate for
oversteer/understeer, roll and pitch rate for platform behaviour. One `22 4101` read returns the
whole set, which is exactly what you want for a logging loop.

Note the offsets: these are unsigned raw values with a large negative `ADD`, so the zero point
sits mid-scale. Treat the `_QUAL` qualifiers as gates.

| ECU | Addr | DID | Result name | German source string (verbatim) | English reading | Unit | Type | Conversion | Invalid value |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `acsm6` | 0x02 | `0x4101` | `STAT_X_ACC_SCAL_WERT` | acceleration longitudinal scaled value | Longitudinal acceleration, scaled value | m/s² | unsigned long | `raw * 0.02 / 1.0 + -41.0` | - |
| `acsm6` | 0x02 | `0x4101` | `STAT_Y_ACC_SCAL_WERT` | acceleration lateral scaled value | Lateral acceleration, scaled value | m/s² | unsigned long | `raw * 0.02 / 1.0 + -41.0` | - |
| `acsm6` | 0x02 | `0x4101` | `STAT_Z_ACC_SCAL_WERT` | acceleration vertical scaled value | Vertical acceleration, scaled value | m/s² | unsigned long | `raw * 0.02 / 1.0 + -20.92` | - |
| `acsm6` | 0x02 | `0x4101` | `STAT_X_RATE_SCAL_WERT` | roll angular velocity scaled value | Roll angular velocity, scaled value | °/s | unsigned long | `raw * 0.01 / 1.0 + -328.0` | - |
| `acsm6` | 0x02 | `0x4101` | `STAT_Y_RATE_SCAL_WERT` | pitch angular velocity scaled value | Pitch angular velocity, scaled value | °/s | unsigned long | `raw * 0.05 / 1.0 + -102.5` | - |
| `acsm6` | 0x02 | `0x4101` | `STAT_Z_RATE_SCAL_WERT` | yaw angular velocity scaled value | Yaw angular velocity, scaled value | °/s | unsigned long | `raw * 0.005 / 1.0 + -163.84` | - |
| `acsm6` | 0x02 | `0x4101` | `STAT_X_ACC_SCAL_QUAL` | qualifier acceleration longitudinal scaled value | Qualifier for longitudinal acceleration | 0-n | unsigned char | `no scaling written in the SGBD (enumerated or bit-coded value)` | 6 = signal invalid; 15 = Invalid |
| `acsm5` | 0x01 | `0x4101` | `STAT_X_RATE_SCAL_WERT` | roll angular velocity scaled value | Roll angular velocity, scaled value | °/s | unsigned long | `raw * 0.01 / 1.0 + -328.0` | - |
| `acsm6` | 0x02 | `0x4007` | `STAT_SG_SPANNUNG_WERT` | Spannung am Steuergerät in mV 0xFFFF = kein Wert vorhande | Supply voltage at the ECU | mV | unsigned int | `raw * 1.0 / 1.0 + 0.0` | 0xFFFF = kein Wert vorhande |
| `acsm6` | 0x02 | `0x4003` | `STAT_SG_INNENTEMPERATUR_WERT` | Steuergeräte-Innen-Temperatur in 0,1°C 0xFFFF = Wert nicht vorhanden | ECU internal temperature | °C | signed int | `raw * 1.0 / 10.0 + 0.0` | 0xFFFF = Wert nicht vorhanden |

### 3.2 Battery, current and state of charge

The 12 V energy picture comes from the intelligent battery sensor via the body controller.
`0x482F` is the one to use: terminal voltage, **signed** current and battery temperature in a
single read, with a validity flag. Signed current is effectively the alternator balance - positive
and negative tell you charge versus discharge.

There is no separate alternator-load signal in these domains. The closest thing is this IBS
current plus the terminal rail voltages at `0xDAB3` and `0xE371`. An `TAB_ENTLASTUNG_GENERATOR`
enumeration does exist in the EPS (alternator load-relief reasons, including `0x04 Rennstart`),
but it is a reason code, not a load measurement.

The SOC and capacity rows at `0x4054`/`0x4055` carry **no MUL/DIV/ADD** - the SGBD does not write
a scaling for them. The unit cell says `%` and `Ah`, so they are most likely direct, but the data
does not say that and I am not going to claim it.

| ECU | Addr | DID | Result name | German source string (verbatim) | English reading | Unit | Type | Conversion | Invalid value |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `bdc_g05` | 0x41 | `0x482F` | `STAT_SPANNUNG_IBS2015_WERT` | momentane Klemmenspannung des Speichers | Present terminal voltage of the battery, from the intelligent battery sensor | V | unsigned int | `raw * 0.001 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0x482F` | `STAT_STROM_IBS2015_WERT` | momentaner Strom des Speichers | Present battery current, from the intelligent battery sensor | A | signed int | `raw * 0.05 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0x482F` | `STAT_TEMPERATUR_IBS2015_WERT` | momentane Temperatur des Speichers | Present battery temperature, from the intelligent battery sensor | °C | signed char | `no scaling written in the SGBD (enumerated or bit-coded value)` | - |
| `bdc_g05` | 0x41 | `0x482F` | `STAT_VALOK_IBS2015_WERT` | Gueltigkeitssignal IBS-Werte | Validity signal for the IBS values | - | unsigned char | `no scaling written in the SGBD (enumerated or bit-coded value)` | - |
| `bdc_g05` | 0x41 | `0x4055` | `STAT_LADUNGSZUSTAND_AKTUELL_WERT` | SOC aktuell | State of charge, present value | % | signed char | `no scaling written in the SGBD (enumerated or bit-coded value)` | - |
| `bdc_g05` | 0x41 | `0x4055` | `STAT_Q_LADEZUSTAND_AKTUELL_WERT` | Qualitaetswert SOC aktuell | Quality value for the present state of charge | % | signed char | `no scaling written in the SGBD (enumerated or bit-coded value)` | - |
| `bdc_g05` | 0x41 | `0x4054` | `STAT_BATTERIEKAPAZITAET_AKTUELL_WERT` | Istkapazitaet aktuell | Present actual battery capacity | Ah | unsigned char | `no scaling written in the SGBD (enumerated or bit-coded value)` | - |
| `bdc_g05` | 0x41 | `0xDAB3` | `STAT_KLEMMEN_SPANNUNG_30B_1_WERT` | Das Result enthält den Spannungswert Klemme 30B_1 am ZSG-Ausgang. Bei Codierung LIN-Stromverteiler oder nicht bestücktem Klemmen-Treiber bzw. -Relais  | Voltage on terminal 30B_1 at the central-gateway output | V | unsigned int | `raw * 1.0 / 1000.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xDAB3` | `STAT_KLEMMEN_SPANNUNG_15_WERT` | Das Result enthält den Spannungswert Klemme 15 am ZSG-Ausgang. | Voltage on terminal 15 (ignition) at the central-gateway output | V | unsigned int | `raw * 1.0 / 1000.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xDAB3` | `STAT_KLEMMEN_STROM_15_50_WERT` | Das Result enthält den Stromwert an Klemme 15 und 50 am ZSG-Ausgang. | Current on terminals 15 and 50 at the central-gateway output | A | unsigned int | `raw * 1.0 / 1000.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xDAB3` | `STAT_KLEMMEN_SPANNUNG_50_WERT` | Das Result enthält den Spannungswert Klemme 50 am ZSG-Ausgang. | Voltage on terminal 50 at the central-gateway output | V | unsigned int | `raw * 1.0 / 1000.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xE371` | `STAT_SPANNUNG_KLEMME_30L1_WERT` | Spannungswert am Steuergerät an Klemme 30L1. | Voltage at the ECU on terminal 30L1 | mV | signed int | `raw * 1.0 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xD601` | `STAT_HOEHENSTAND_VORN_WERT` | Ausgabe Höhenstand  vorn | Ride height, front, as output | mm | signed int | `raw * 1000.0 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xD601` | `STAT_HOEHENSTAND_HINTEN_WERT` | Ausgabe Höhenstand hinten | Ride height, rear, as output | mm | signed int | `raw * 1000.0 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xD601` | `STAT_HOEHENSTAND_ROHWERT_VORN_WERT` | Spannung Sensor vorne | Front height-sensor voltage | V | signed int | `raw * 1.0 / 1000.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xD601` | `STAT_HOEHENSTAND_ROHWERT_HINTEN_WERT` | Spannung Sensor hinten | Rear height-sensor voltage | V | signed int | `raw * 1.0 / 1000.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xE4B0` | `STAT_REGENSENSOR_WERT` | Auslesen der Regenintensität des Regensensors. | Rain intensity read from the rain sensor | % | unsigned char | `raw * 1.0 / 2.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xE4B0` | `STAT_UMGEBUNGSLICHT_WERT` | Auslesen des ungefiltern Umgebungslichts des Fahrlichtsensors. | Unfiltered ambient light from the driving-light sensor | Lux | unsigned char | `raw * 100.0 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xE4B0` | `STAT_FRONTLICHT_WERT` | Auslesen des ungefiltertern Frontlichtwerts des Fahrlichtsensors. | Unfiltered forward light value from the driving-light sensor | mW/m² | unsigned char | `raw * 6.7 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xE4B0` | `STAT_SOLARSENSOR_FA_WERT` | Auslesen der Solarsensorwert der Fahrerseite. | Solar sensor value, driver side | W/m² | unsigned char | `raw * 4.0158 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xE4B0` | `STAT_BESCHLAGSENSOR_WERT` | Auslesen der relative Feuchte des Beschlagssensors. | Relative humidity read from the fogging sensor | % | unsigned char | `raw * 1.0 / 2.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xE4B0` | `STAT_BESCHLAGSENSOR_TEMP_WERT` | Auslesen des Temperaturs des Beschlagsensors. | Temperature read from the fogging sensor | °C | unsigned char | `raw * 1.0 / 2.0 + -40.0` | - |
| `bdc_g05` | 0x41 | `0xD1B5` | `STAT_FH_FA_AUSSENTEMPERATUR_WERT` | Fahrzeugaussentemperatur (über CAN) | Vehicle outside temperature, received over CAN | °C | unsigned char | `raw * 1.0 / 2.0 + -40.0` | - |
| `bdc_g05` | 0x41 | `0xE2E6` | `STAT_TEMP_S3_WERT` | Kühlmitteltemperatur in °C von Sensor S3 vor Kühler | Coolant temperature in degC from sensor S3 ahead of the radiator | °C | signed char | `raw * 1.0 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xD130` | `STAT_HANDBREMSE_KONTAKT_EIN` | 0: Handbremse gelöst; 1: Handbremse angezogen | Handbrake contact closed | 0/1 | unsigned char | `raw * 1.0 / 1.0 + 0.0` | - |
| `bdc_g05` | 0x41 | `0xD57E` | `STAT_BLS` | Bremslichtschalter | Brake-light switch | 0/1 | signed char | `no scaling written in the SGBD (enumerated or bit-coded value)` | - |
| `bdc_g05` | 0x41 | `0xD9B8` | `STAT_DRUCK_WERT` | Wertebereich: 0.00 bar - 40.00 bar; Fehlercodes: 40,90 (0xFFA) = Kurzschluss nach Masse; 40,91 (0xFFB) = Leitungsunterbrechung oder Kurzschluss nach B | High-resolution pressure-sensor value | bar | unsigned int | `raw * 1.0 / 100.0 + 0.0` | - |
| `bdc` | 0x40 | `0xDABD` | `STAT_BUS_IN_BREMSPEDAL` | Das Result enthält den aktuellen Wert (über CAN empfangen) für die Stellung des Bremspedals. Hinweise: - CAN-Signal Status_Bremsung_Fahrer (ST_BRG_DV) | Brake-pedal value received over CAN | 0-n | unsigned char | `raw * 1.0 / 1.0 + 0.0` | 2 = nicht verbaut / Status nicht verfügbar; 255 = ungültig / Fehler erkannt |
| `batt48` **NA** | 0x02 | `0xD08C` | `STAT_SPEICHER_SOC_WERT` | SOC Aktuell | Present state of charge of the store | % | unsigned char | `raw * 1.0 / 1.0 + 0.0` | - |
| `batt48` **NA** | 0x02 | `0xD08C` | `STAT_STROM_WERT` | Aktueller Strom des 48V Speicher:  negativ = laden;  positiv = entladen | Present current of the 48 V store; negative is charging, positive discharging | A | signed int | `raw * 1.0 / 10.0 + 0.0` | - |

### 3.3 Steering angle, torque and rack force

There is **no steering-angle-sensor ECU** in these domains (see section 5). Steering angle comes
from the EPS as pinion angle.

The two EPS generations differ in a way that matters. `eps_g05` puts everything on one DID
`0x6000` - and that block includes **estimated steering rack force in newtons** and actual
steering-wheel torque, which is unusual and genuinely useful for understanding front-axle load.
`eps_g11` splits the same ground across `0xDB57`, `0xDB6E`, `0xDB99` and `0xDB9A` with finer
scalings. Both are proxies, so try both DID layouts on the car and see which answers.

| ECU | Addr | DID | Result name | German source string (verbatim) | English reading | Unit | Type | Conversion | Invalid value |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `eps_g05` | 0x30 | `0x6000` | `STAT_GESAMTRITZELWINKEL_WERT` | Ausgabe des Gesamtritzelwinkels | Total pinion angle, as output | ° | signed long | `raw * 1.0 / 100.0 + 0.0` | - |
| `eps_g05` | 0x30 | `0x6000` | `STAT_RITZELWINKEL_WERT` | Ausgabe des Ritzelwinkels | Pinion angle, as output | ° | signed long | `raw * 1.0 / 100.0 + 0.0` | - |
| `eps_g05` | 0x30 | `0x6000` | `STAT_ISTHANDMOMENT_WERT` | Ausgabe des Ist Handmomentes (AVL_STMOM_DV) | Actual steering-wheel torque, as output | Nm | motorola float | `raw * 1.0 / 1.0 + 0.0` | - |
| `eps_g05` | 0x30 | `0x6000` | `STAT_ZAHNSTANGENKRAFT_WERT` | Ausgabe der geschätzten Zahnstangenkraft | Estimated steering-rack force, as output | N | motorola float | `raw * 1.0 / 1.0 + 0.0` | - |
| `eps_g05` | 0x30 | `0x6000` | `STAT_IST_MOTOR_MOMENT_WERT` | Ausgabe des Ist Motor Momentes | Actual assist-motor torque, as output | Nm | motorola float | `raw * 1.0 / 1.0 + 0.0` | - |
| `eps_g05` | 0x30 | `0x6000` | `STAT_ZAHNSTANGENHUB_WERT` | Ausgabe des Zahnstangenhub | Steering-rack travel, as output | mm | motorola float | `raw * 1.0 / 1.0 + 0.0` | - |
| `eps_g11` | 0x30 | `0xDB9A` | `STAT_GESAMTRITZELWINKEL_WERT` | Gesamtritzelwinkel | Total pinion angle | ° | unsigned int | `raw * 1.0 / 32.0 + 0.0` | - |
| `eps_g11` | 0x30 | `0xDB57` | `STAT_RITZELWINKEL_WERT` | Ritzelwinkel | Pinion angle | ° | signed long | `raw * 1.0 / 100.0 + 0.0` | - |
| `eps_g11` | 0x30 | `0xDB57` | `STAT_RITZELWINKELGESCHWINDIGKEIT_WERT` | Ritzelwinkel Winkelgeschwindigkeit | Pinion angular velocity | °/s | signed int | `raw * 1.0 / 1.0 + 0.0` | - |
| `eps_g11` | 0x30 | `0xDB99` | `STAT_MOMENT_WERT` | Aktuelles Moment | Present torque | Nm | signed int | `raw * 1.0 / 128.0 + 0.0` | - |
| `eps_g11` | 0x30 | `0xDB6E` | `STAT_HUB_ZAHNSTANGE_WERT` | Zahnstangenhub | Steering-rack travel | mm | signed int | `raw * 1.0 / 10.0 + 0.0` | - |
| `eps_g11` | 0x30 | `0xDB6E` | `STAT_GESCHWINDIGKEIT_ZAHNSTANGE_WERT` | Zahnstangengeschwindigkeit | Steering-rack speed | m/s | signed int | `raw * 1.0 / 10000.0 + 0.0` | - |

### 3.4 Interior and exterior temperature

Outside temperature appears in a great many ECUs because it is broadcast on CAN and each ECU
stores its own copy. **The scalings are not all the same** - most use 0.5 degC per bit with a -40
offset, but `hkfm_g11` `0xD241` uses 1/256 and several history copies use 1.0 with no offset.
Do not assume one conversion across ECUs.

Cabin temperature and the A/C sensor set come from the climate ECU. `0xD8D9` is a particularly
good single read: outside temperature, humidity, windscreen temperature, refrigerant pressure and
**engine coolant temperature** all in one block.

| ECU | Addr | DID | Result name | German source string (verbatim) | English reading | Unit | Type | Conversion | Invalid value |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ihka_g05` | 0x78 | `0xD8D7` | `STAT_TEMP_INNENRAUM_UNGEDAEMPFT_WERT` | Ungedämpfter Innenraumtemperatursensor | Undamped cabin-temperature sensor | °C | signed char | `raw * 1.0 / 1.0 + 0.0` | - |
| `ihka_g05` | 0x78 | `0xD8D7` | `STAT_TEMP_VERDAMPFER_WERT` | Verdampfertemperatursensor | Evaporator temperature sensor | °C | unsigned char | `raw * 1.0 / 5.0 + -10.0` | - |
| `ihka_g05` | 0x78 | `0xD8D9` | `STAT_BUS_IN_TEMP_AUSSEN_WERT` | Außentemperatur | Outside temperature, received over the bus | °C | unsigned char | `raw * 1.0 / 2.0 + -40.0` | - |
| `ihka_g05` | 0x78 | `0xD8D9` | `STAT_BUS_IN_KUEHLMITTEL_MOTOR_TEMP_WERT` | Kühlmitteltemperatur Motor | Engine coolant temperature, received over the bus | °C | signed int | `raw * 1.0 / 1.0 + 0.0` | - |
| `ihka_g05` | 0x78 | `0xD8D9` | `STAT_BUS_IN_KAELTEKREISLAUF_DRUCK_WERT` | Kältemitteldruck im Kältemittelkreislauf | Refrigerant pressure in the refrigerant circuit | bar | unsigned char | `raw * 1.0 / 1.0 + 0.0` | - |
| `ihka_g05` | 0x78 | `0xD8D9` | `STAT_BUS_IN_RLBS_LUFTFEUCHTIGKEIT_WERT` | Luftfeuchtigkeit | Humidity from the rain/light/fogging sensor | % | unsigned char | `raw * 1.0 / 2.0 + 0.0` | - |
| `ihka_g05` | 0x78 | `0xD8D9` | `STAT_BUS_IN_RLBS_TEMP_FRONTSCHEIBE_WERT` | Temperatur Frontscheibe | Windscreen temperature | °C | unsigned char | `raw * 1.0 / 2.0 + -40.0` | - |
| `fzd_g11` | 0x56 | `0xD1CF` | `STAT_AED_AUSSENTEMPERATUR_WERT` | Aussentemperatur (Codierung analog CAN-Signal) | Outside temperature, coded as the CAN signal | °C | unsigned char | `raw * 1.0 / 2.0 + -40.0` | - |
| `frr_g11` | 0x21 | `0x610B` | `STAT_AUSSENTEMPERATUR_WERT` | Aussentemperatur | Outside temperature | °C | signed char | `raw * 1.0 / 1.0 + 0.0` | - |
| `hkfm_g11` | 0x0D | `0xD241` | `STAT_BUS_IN_AUSSENTEMPERATUR_WERT` | Signal Aussentemperatur über BUS | Outside-temperature signal over the bus | °C | signed int | `raw * 1.0 / 256.0 + 0.0` | - |

### 3.5 Ride height

Two sources, both to be treated carefully.

`bdc_g05` `0xD601` gives front and rear height plus the **raw sensor voltages**, which is the more
interesting half - raw volts let you build your own calibration rather than trusting a factory
normalisation. Note the output rows read `MUL 1000.0 / DIV 1.0` against a unit of `mm`, which only
makes sense if the underlying value is in metres; I report the cells as they stand rather than
"correcting" them.

`chc01` is an air-suspension controller and is **not applicable** to this car. Listed for the
record only.

There is **no damper-state signal anywhere in these domains** - see section 5.

| ECU | Addr | DID | Result name | German source string (verbatim) | English reading | Unit | Type | Conversion | Invalid value |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `chc01` **NA** | 0x39 | `0xD7A5` | `STAT_NIVEAU_VORDERACHSE_WERT` | Aktuelles Höhenniveau Forderachse bezogen auf das Normalniveau | Present front-axle height level relative to normal level | mm | signed char | `raw * 1.0 / 1.0 + 0.0` | - |
| `chc01` **NA** | 0x39 | `0xD7A5` | `STAT_DRUCK_LUFTFEDER_VORN_LINKS_WERT` | Druck Luftfeder vorne links. Auflösung: 0,1 bar | Air-spring pressure, front left | bar | unsigned char | `raw * 0.1 / 1.0 + 0.0` | - |

### 3.6 Brake-related

Thin, and all of it binary. The body controller gives the brake-light switch, a CAN-received
brake-pedal value and the handbrake contact. There is no brake pressure, no pedal travel and no
pad or disc data in these domains - brake pressure lives with DSC, which is the chassis agent.
The one analogue pressure channel here, `0xD9B8`, is a generic 0-40 bar sensor whose German text
does not say what it is plumbed to, so I will not label it a brake sensor.

### 3.7 Light, rain, solar and humidity

The rain/light/solar/fogging sensor cluster on `0xE4B0` is one of the better-documented blocks in
the set - every channel has a real scaling and a sensible unit.

### 3.8 Parking sensors

Twelve ultrasonic channels, one DID each, in centimetres, with an explicit sentinel. Of limited
track value but cleanly documented, and a useful smoke test because the sentinel is unambiguous.

| ECU | Addr | DID | Result name | German source string (verbatim) | English reading | Unit | Type | Conversion | Invalid value |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `uss_g05` | 0x2C | `0xD644` | `STAT_PDC_VSL_ABSTAND_WERT` | Berechneter Abstand: 20 - 250,   253 = kein Objekt im Meßbereich 254 = kein Sensor verbaut 255 = ungültig Angezeigter Abstand ist Direktecho des Senso | Computed distance, front outer left ultrasonic sensor | cm | unsigned char | `raw * 1.0 / 1.0 + 0.0` | 253 = kein Objekt im Meßbereich 254 = kein Sensor; 255 = ungültig Angezeigter Abstand ist  |
| `uss_g05` | 0x2C | `0xD64F` | `STAT_PDC_HSR_ABSTAND_WERT` | Berechneter Abstand: 20 - 250,   253 = kein Objekt im Meßbereich 254 = kein Sensor verbaut 255 = ungültig Angezeigter Abstand ist Direktecho des Senso | Computed distance, rear outer right ultrasonic sensor | cm | unsigned char | `raw * 1.0 / 1.0 + 0.0` | 253 = kein Objekt im Meßbereich 254 = kein Sensor; 255 = ungültig Angezeigter Abstand ist  |

---

## 4. DO NOT USE - jobs that write, reset, code or actuate

> **DO NOT USE ANY OF THESE. This project reads only. These ECUs control central locking, window lifts, the tailgate, seat motors, climate flap motors, headlight actuators, steering calibration and airbag squib circuits. A write, reset, coding or actuation here can unlatch a door, drive a window, de-normalise a window lift, erase a calibration, or touch a restraint circuit.**

**1,040 write-capable identifiers across 42 ECUs, of which 343 are high-risk.**

### How they were identified

By the UDS service byte in the SERVICE column of SG_FUNKTIONEN. 22 = ReadDataByIdentifier is the only service this project should ever send. Treated as write/actuate: 2E WriteDataByIdentifier, 2F InputOutputControlByIdentifier, 31 RoutineControl, 11 EcuReset, 14 ClearDiagnosticInformation, 85 ControlDTCSetting, 27 SecurityAccess, 10 DiagnosticSessionControl, 34/36/37 download/transfer, 86 ResponseOnEvent. Note that many entries carry BOTH, e.g. "22;2E" or "2E;22" - such a DID is readable but the same identifier is writable, so read it with 22 explicitly and never let a helper default to 2E.

RoutineControl 31 with sub-function 03 (requestRoutineResults) is in principle a read, but reaching it generally requires 31/01 startRoutine first. Every 31 entry is therefore listed here as not-to-be-used rather than split into safe and unsafe halves.

### The dual-service trap

This is the part most likely to bite. Many identifiers carry **both** services in one cell, written
`22;2E` or `2E;22`. Such a DID is perfectly readable, but the *same identifier* is writable, and
whether you read or write it depends entirely on the service byte your code puts in the request.
A helper that defaults to `2E`, or that reuses a "set" code path, will write to the ECU while
looking like it is reading. Examples from the climate ECU alone: `0xD8C3 EKMV_DREHZAHL_GEN20`,
`0xD8CB EKMV_FREILAUF`, `0xD918 EINLAUFSCHUTZ_KOMPRESSOR`, `0xD9AD POSITION_VENTILE`.

**Send `22` explicitly on every request. Never let a service byte be inferred.**

### Write-capable identifier count per ECU

| ECU | Write-capable identifiers |
| --- | --- |
| `bcp_sp21` | 212 |
| `bdc_g05` | 130 |
| `bdc_g11` | 128 |
| `bdc` | 123 |
| `fzd_g11` | 38 |
| `ihka_g05` | 34 |
| `ihka_g11` | 26 |
| `atm02` | 24 |
| `acsm6` | 21 |
| `flm01_l` | 20 |
| `flm2_1_l` | 18 |
| `srr40_vl` | 18 |
| `hkfm_g11` | 17 |
| `flm02x_l` | 16 |
| `acsm5` | 14 |
| `fas_g11` | 14 |
| `bfs_g11` | 14 |
| `kafasg11` | 14 |
| `eps_g01` | 12 |
| `sas_g11` | 11 |
| `frr_g11` | 9 |
| `flm02_l` | 9 |
| `flm02_r` | 9 |
| `rlm_1l` | 9 |
| `rlm_2l` | 9 |
| `eps_g05` | 8 |
| `chc01` | 8 |
| `dwa_g14` | 8 |
| `vdp_g11` | 7 |
| `emars_v1` | 7 |
| `eps_g11` | 6 |
| `batt48` | 6 |
| `hc2_g11` | 6 |
| `rlm2_1l` | 5 |
| `rlm2_2l` | 5 |
| `cvm_g29` | 5 |
| `ens` | 5 |
| `sec1_g20` | 5 |
| `cpm_g30` | 4 |
| `zbe7` | 3 |
| `lem_g11` | 2 |
| `uss_g11` | 1 |

### The ones that can cause physical harm or an unrecoverable state

Grouped by what they touch. Every one of these is **off limits**.

#### Central locking - can unlatch the car

| ECU | DID | Service | Job / argument name | German description (verbatim) |
| --- | --- | --- | --- | --- |
| `acsm5` | `0xD482` | `22;2E` | `VERRIEGELUNG_SG` | 0 = verriegelt 1 = nicht verriegelt |
| `acsm6` | `0xE3B1` | `2E;22` | `VERRIEGELUNG_SG_SETZEN` | 0 = Verriegelt;  1 = nicht Verriegelt |
| `bcp_sp21` | `0xA113` | `31` | `SHZH_VERRIEGELUNG` | Zustand Heizgeräteverriegelung = 0 = nicht aktiv. Zustand Heizgeräteverriegelung = 1 = aktiv. |
| `bcp_sp21` | `0xA11B` | `31` | `EDH_VERRIEGELUNG` | Zustand der Verriegelung (aktiv = 1/nicht aktiv = 0. |
| `bcp_sp21` | `0xAC57` | `31` | `STEUERN_ZV_MASTER` | Das Ergebnis enthält den aktuell auf den Bus gesendeten Zentralverriegelungsstatus.  Hinweise: - Dieser wird a |
| `bdc` | `0xAA95` | `31` | `ZV_KURZSCHLUSSABSCHALTUNG_RESET` | Das Ergebnis enthält den Status des Rücksetzvorgangs. |
| `bdc` | `0xAC57` | `31` | `STEUERN_ZV_MASTER` | Das Ergebnis enthält den aktuell auf den Bus gesendeten Zentralverriegelungsstatus.  Hinweise: - Dieser wird a |
| `bdc` | `0xD8DA` | `22;2E` | `UMSCHALTVENTIL` | 0: Umschaltventil offen 1: Umschaltventil geschlossen |
| `bdc` | `0xD971` | `22;2E` | `KOMPRESSORKUPPLUNG` | 0: Kompressorkupplung offen 1: Kompressorkupplung geschlossen |
| `bdc` | `0xDA49` | `2F` | `ZV_BEDIENSTELLEN` | Das Result enthält den aktuellen Zustand der Bedienstelle im ZSG. |
| `bdc_g05` | `0xAC57` | `31` | `STEUERN_ZV_MASTER` | Das Ergebnis enthält den aktuell auf den Bus gesendeten Zentralverriegelungsstatus.  Hinweise: - Dieser wird a |
| `bdc_g05` | `0xD8DA` | `22;2E` | `UMSCHALTVENTIL` | 0: Umschaltventil offen 1: Umschaltventil geschlossen |
| `bdc_g05` | `0xD971` | `22;2E` | `KOMPRESSORKUPPLUNG` | 0: Kompressorkupplung offen 1: Kompressorkupplung geschlossen |
| `bdc_g11` | `0xAC57` | `31` | `STEUERN_ZV_MASTER` | Das Ergebnis enthält den aktuell auf den Bus gesendeten Zentralverriegelungsstatus.  Hinweise: - Dieser wird a |
| `bdc_g11` | `0xD8DA` | `22;2E` | `UMSCHALTVENTIL` | 0: Umschaltventil offen 1: Umschaltventil geschlossen |
| `bdc_g11` | `0xD971` | `22;2E` | `KOMPRESSORKUPPLUNG` | 0: Kompressorkupplung offen 1: Kompressorkupplung geschlossen |
| `cvm_g29` | `0xD2AE` | `22;2E` | `CV_VERRIEGELUNG` | Status der Verriegelung (siehe TAB_CV_VERRIEGELUNG) |
| `flm02x_l` | `0x1061` | `31` | `FEHLERSPEICHER_ENDE_WERKSABLAUF` | 0: Verriegelt (loeschen von Einzelfehlern und PDTCs wird unterbunden) 1: Entriegelt (loeschen von Einzelfehler |
| `ihka_g05` | `0xA113` | `31` | `SHZH_VERRIEGELUNG` | Zustand Heizgeräteverriegelung = 0 = nicht aktiv. Zustand Heizgeräteverriegelung = 1 = aktiv. |
| `ihka_g05` | `0xA11B` | `31` | `EDH_VERRIEGELUNG` | Zustand der Verriegelung (aktiv = 1/nicht aktiv = 0. |
| `ihka_g05` | `0xD918` | `2E;22` | `EINLAUFSCHUTZ_KOMPRESSOR` | Ausgabe Status Einlaufschutz: 0 = Einlaufschutz abgeschlossen 1 = Einlaufschutz noch gesetzt |
| `ihka_g11` | `0xA113` | `31` | `SHZH_VERRIEGELUNG` | Zustand Heizgeräteverriegelung = 0 = nicht aktiv. Zustand Heizgeräteverriegelung = 1 = aktiv. |
| `ihka_g11` | `0xA11B` | `31` | `EDH_VERRIEGELUNG` | Zustand der Verriegelung (aktiv = 1/nicht aktiv = 0. |
| `ihka_g11` | `0xD918` | `2E;22` | `EINLAUFSCHUTZ_KOMPRESSOR` | Ausgabe Status Einlaufschutz: 0 = Einlaufschutz abgeschlossen 1 = Einlaufschutz noch gesetzt |

#### Window lifts - can drive a window, or de-normalise it so it must be relearned

| ECU | DID | Service | Job / argument name | German description (verbatim) |
| --- | --- | --- | --- | --- |
| `bcp_sp21` | `0x6004` | `2E;22` | `_FH_FA_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bcp_sp21` | `0x6005` | `2E;22` | `_FH_BF_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bcp_sp21` | `0x6006` | `2E;22` | `_FH_FAH_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bcp_sp21` | `0x6007` | `2E;22` | `_FH_BFH_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bcp_sp21` | `0x6030` | `2E;22` | `_FH_FREIGABE_AKTIV` | Liest aktuellen Status der Fensterheberfreigabe Freigabe nicht aktiv 0x00 Freigabe aktiv 0x01 |
| `bcp_sp21` | `0x6031` | `2E;22` | `_FH_KURZHUB` | 0= Kurzhubfunktion gesperrt 1= Kurzhubfunktion freigeschaltet |
| `bcp_sp21` | `0xA17B` | `31` | `FH_EINLERNEN` | Ausführungsstatus. Siehe Table TAB_FH_SHD_ESH_STATUS_ROUTINE. |
| `bcp_sp21` | `0xA17E` | `31` | `FH_VERFAHREN_HALL` | Ausführungsstatus |
| `bcp_sp21` | `0xA17F` | `31` | `FH_VERFAHREN_PROZENT` | Ausführungsstatus |
| `bcp_sp21` | `0xD18C` | `22;2E` | `FH_KISI_TASTER` | 0: Taster Kindersicherung nicht gedrückt 1: Taster Kindersicherung gedrückt |
| `bdc` | `0x6004` | `22;2E` | `_FH_FA_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bdc` | `0x6005` | `22;2E` | `_FH_BF_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bdc` | `0x6006` | `22;2E` | `_FH_FAH_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bdc` | `0x6007` | `22;2E` | `_FH_BFH_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bdc` | `0x6030` | `22;2E` | `_FH_FREIGABE_AKTIV` | Liest aktuellen Status der Fensterheberfreigabe Freigabe nicht aktiv 0x00 Freigabe aktiv 0x01 |
| `bdc` | `0xA17B` | `31` | `FH_EINLERNEN` | Ausführungsstatus |
| `bdc` | `0xA17E` | `31` | `FH_VERFAHREN_HALL` | Ausführungsstatus |
| `bdc` | `0xA17F` | `31` | `FH_VERFAHREN_PROZENT` | Ausführungsstatus |
| `bdc` | `0xA180` | `31` | `FH_VERFAHREN_SONDERFUNKTION` | Ausführungsstatus |
| `bdc` | `0xA181` | `31` | `FH_TASTER_STEUERN` | Ausführungsstatus |
| `bdc` | `0xA182` | `31` | `FH_VERFAHREN_SERVICE_POSITION` | Ausführungsstatus |
| `bdc` | `0xD18C` | `22;2E` | `FH_KISI_TASTER` | 0: Taster Kindersicherung nicht gedrückt 1: Taster Kindersicherung gedrückt |
| `bdc` | `0xD18F` | `22;2E` | `FH_KURZHUB_AKTIV` | 0= Kurzhubfunktion gesperrt 1= Kurzhubfunktion freigeschaltet |
| `bdc` | `0xD1C2` | `22;2E` | `FH_TASTER_ALLE_FH` | Fahrerseite (Tastenblock): Taster alle FH siehe Tabelle |
| `bdc` | `0xF200` | `31` | `_FH_DEBUG_OUTPUT_KONF` | Ausführungsstatus |
| `bdc` | `0xF206` | `31` | `_FH_VERFAHREN_ZEIT_FRONT` | Ausführungsstatus |
| `bdc` | `0xF207` | `31` | `_FH_VERFAHREN_ZEIT_REAR` | Ausführungsstatus |
| `bdc` | `0xF208` | `31` | `_FH_DEBUG_OUTPUT_KONF_FRONT` | Ausführungsstatus |
| `bdc` | `0xF209` | `31` | `_FH_DEBUG_OUTPUT_KONF_REAR` | Ausführungsstatus |
| `bdc_g05` | `0x6004` | `22;2E` | `_FH_FA_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bdc_g05` | `0x6005` | `22;2E` | `_FH_BF_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bdc_g05` | `0x6006` | `22;2E` | `_FH_FAH_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bdc_g05` | `0x6007` | `22;2E` | `_FH_BFH_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |
| `bdc_g05` | `0x6030` | `22;2E` | `_FH_FREIGABE_AKTIV` | Liest aktuellen Status der Fensterheberfreigabe Freigabe nicht aktiv 0x00 Freigabe aktiv 0x01 |
| `bdc_g05` | `0x6031` | `22;2E` | `_FH_KURZHUB` | 0= Kurzhubfunktion gesperrt 1= Kurzhubfunktion freigeschaltet |
| `bdc_g05` | `0xA17B` | `31` | `FH_EINLERNEN` | Ausführungsstatus. Siehe Table TAB_FH_SHD_ESH_STATUS_ROUTINE. |
| `bdc_g05` | `0xA17E` | `31` | `FH_VERFAHREN_HALL` | Ausführungsstatus |
| `bdc_g05` | `0xA17F` | `31` | `FH_VERFAHREN_PROZENT` | Ausführungsstatus |
| `bdc_g05` | `0xD18C` | `22;2E` | `FH_KISI_TASTER` | 0: Taster Kindersicherung nicht gedrückt 1: Taster Kindersicherung gedrückt |
| `bdc_g11` | `0x6004` | `22;2E` | `_FH_FA_THERMOMONITOR_AKTIV` | Liest aktuellen Status des Thermomonitors |

_... and 12 more in this category; the full list of 52 is in `body_comfort.json` under `write_actuate_jobs.high_risk_entries`._

#### Airbag and restraints - squib circuits, belt tensioners, rollover actuators

| ECU | DID | Service | Job / argument name | German description (verbatim) |
| --- | --- | --- | --- | --- |
| `acsm5` | `0xA0D1` | `31` | `ZUENDKREIS` | Ausgabe der Konfiguration vom Zündkreis nach Tabelle TAB_ZUENDKREIS_ZUSTAND |
| `acsm5` | `0xA0D2` | `31` | `GURTKONTAKT` | Zustand vom Gurtkontakt siehe TAB_GK_ZUSTAND: Siehe TAB_GK_ZUSTAND. |
| `acsm5` | `0xA0D3` | `31` | `AIRBAG_SENSOR` | Zustand des gewählten Airbagsensors Siehe TAB_SENSOR_ZUSTAND |
| `acsm5` | `0xA0D5` | `31` | `AUSGABE_UNPLAUSIBLE_ZUENDKREIS_PINS` | Nummer vom Zündkreis |
| `acsm6` | `0xA0D2` | `31` | `GURTKONTAKT` | Zustand vom Gurtkontakt siehe TAB_GK_ZUSTAND: Siehe TAB_GK_ZUSTAND. |
| `acsm6` | `0xA0D3` | `31` | `AIRBAG_SENSOR` | Zustand des gewählten Airbagsensors Siehe TAB_SENSOR_ZUSTAND |
| `acsm6` | `0xA1D1` | `31` | `ZUENDKREIS_2` | Ausgabe der Konfiguration vom Zündkreis nach Tabelle TAB_ZUENDKREIS_ZUSTAND |
| `bdc` | `0xA71A` | `31` | `GURTZUBRINGER_INIT` | Aktueller Zustand der Routine Fahrer |

#### Tailgate, bonnet and flaps

| ECU | DID | Service | Job / argument name | German description (verbatim) |
| --- | --- | --- | --- | --- |
| `bcp_sp21` | `0x5020` | `2F` | `_HECKKLAPPE_KONTAKT` | Das Result enthält den aktuellen Zustand des Frontklappe Kontakt. Siehe Table TAB_CA_DIGITAL_EINGANG. |
| `bcp_sp21` | `0x5021` | `2F` | `_HECKSCHEIBE_KONTAKT` | Das Result enthält den aktuellen Zustand des Heckscheibe Kontakt.   Siehe Table TAB_CA_DIGITAL_EINGANG. |
| `bcp_sp21` | `0x5031` | `2F` | `_FRONTKLAPPE_TASTER` | Das Result enthält den aktuellen Zustand des Frontklappe Taster.  Siehe Table TAB_CA_DIGITAL_EINGANG. |
| `bcp_sp21` | `0x5032` | `2F` | `_HECKSCHEIBE_TASTER` | The Result contains the current state of the input for the rear window button. See Table TAB_CA_DIGITAL_EINGAN |
| `bcp_sp21` | `0x5033` | `2F` | `_HECKKLAPPE_TASTER_AUSSEN` | Das Result enthält den aktuellen Zustand des Heckklappe-Taster Außen. Siehe Table TAB_CA_DIGITAL_EINGANG. |
| `bcp_sp21` | `0x5034` | `2F` | `_HECKKLAPPE_TASTER_OEFFNEN_INNEN` | Das Result enthält den aktuellen Zustand des Eingangs für den Taster zum Entriegeln der Heckklappe Innen (TOEH |
| `bcp_sp21` | `0xA11F` | `31` | `KLAPPENMOTOR_EINZELTEST` | Name des Klappenmotor (Siehe Tabelle TAB_KLAPPENMOTOR) |
| `bcp_sp21` | `0xA120` | `31` | `KLAPPENMOTOREN_SELBSTTEST` | Status vom Selbsttest der Klappenmotoren. Siehe Tabelle TAB_SELBSTTEST_KLAPPENMOTOREN |
| `bcp_sp21` | `0xA122` | `31` | `KLAPPENMOTOREN_POSITIONEN` | Name/Funktionsnummer des Klappenmotors Nr. <x> |
| `bcp_sp21` | `0xA124` | `31` | `KLAPPENMOTOR_KALIBRIERLAUF` | 0 = in diesem Klemmenzyklus noch nicht gestartet, 1 = Kalibrierlauf läuft gerade, 2 = Kalibrierlauf abgeschlos |
| `bcp_sp21` | `0xA2F9` | `31` | `HANDSCHUHKASTEN_SELBSTTEST` | Status vom Selbsttest des Schrittmotor des Handschuhkastens. |
| `bcp_sp21` | `0xA323` | `31` | `HANDSCHUHKASTEN_SCHRITTMOTOR_POSITION` | Istwert 0% bis 100 % |
| `bcp_sp21` | `0xA324` | `31` | `HANDSCHUHKASTEN_SCHRITTMOTOR_KALIBRIERLAUF` | 0 = in diesem Klemmenzyklus noch nicht gestartet, 1 = Kalibrierlauf läuft gerade, 2 = Kalibrierlauf abgeschlos |
| `bcp_sp21` | `0xD30A` | `22;2E` | `ROLLO_HECK_MOTOR` | Sonnenrollo Heckscheibe komplett ausgefahren:  0: Endpostion nicht erreicht;  1: Endposition erreicht |
| `bcp_sp21` | `0xD35F` | `22;2E` | `WISCHER_HECK` | 0: Ansteuerung Heckscheibenwischer nicht aktiv  1: Ansteuerung Heckscheibenwischer aktiv |
| `bcp_sp21` | `0xD507` | `22;2E` | `WISCHER_HECK_MOTOR_2` | 0: Ansteuerung des zweites Heckscheibenwischers nicht aktiv  1: Ansteuerung des zweites Heckscheibenwischer ak |
| `bcp_sp21` | `0xD970` | `22;2E` | `HECKSCHEIBENHEIZUNG` | Heckscheibenheizung:  0 = Aus;  1 = Ein. |
| `bcp_sp21` | `0xE4F3` | `2F` | `HECKKLAPPE_TASTER_SICHERN` | Das Result enthält den aktuellen Zustand des Eingangs für den Taster zum Zentralsichern der Heckklappe.  Siehe |
| `bdc` | `0xD30A` | `22;2E` | `ROLLO_HECK_MOTOR` | Heckscheibe: Sonnenrollo Heckscheibe komplett ausgefahren;  0= Endpostion nicht erreicht;  1= Endposition erre |
| `bdc` | `0xD356` | `22;2E` | `WISCHER_HECK_RSK` | Gibt an, ob der Heckscheibenwischer in Park-Position ist:  0= Heckscheibenwischer nicht in Park-Position;  1=  |
| `bdc` | `0xD642` | `22;2E` | `WISCHER_HECK_SERVICE` | 0: Heckscheibenwischer nicht in Service-Position  1: Heckscheibenwischer in Service-Position |
| `bdc` | `0xD8E0` | `22;2E` | `HK_WIPPE` | Status Heckklappen Wippe |
| `bdc` | `0xD970` | `22;2E` | `HECKSCHEIBENHEIZUNG` | Heckscheibenheizung: 0 = AUS, 1 = EIN |
| `bdc` | `0xDA7D` | `22;2F` | `HECKKLAPPE_TASTER_AUSSEN` | Ergebnis siehe Tabelle TAB_CAS_DIGITAL_EINGANG |
| `bdc` | `0xDA80` | `22;2F` | `HECKSCHEIBE_TASTER` | Ergebnis siehe Tabelle TAB_CAS_DIGITAL_EINGANG |
| `bdc` | `0xDA89` | `22;2F` | `FRONTKLAPPE_TASTER` | Ergebnis siehe Tabelle TAB_CAS_DIGITAL_EINGANG |
| `bdc` | `0xDA92` | `22;2F` | `HECKKLAPPE_KONTAKT` | Das Result enthält den aktuellen Zustand des HW-Eingang Heckklappen-Kontakt        0 = Offen  1 = Geschlossen  |
| `bdc` | `0xDA93` | `22;2F` | `HECKSCHEIBE_KONTAKT` | Ergebnis siehe Tabelle TAB_CAS_DIGITAL_EINGANG |
| `bdc` | `0xDC69` | `22;2F` | `HECKKLAPPE_TASTER_OEFFNEN_INNEN` | Das Result enthält den aktuellen Zustand des Eingangs für den Taster zum Entriegeln der Heckklappe Innen (TOEH |
| `bdc_g05` | `0x5020` | `2F` | `_HECKKLAPPE_KONTAKT` | Das Result enthält den aktuellen Zustand des Frontklappe Kontakt. Siehe Table TAB_CA_DIGITAL_EINGANG. |
| `bdc_g05` | `0x5021` | `2F` | `_HECKSCHEIBE_KONTAKT` | Das Result enthält den aktuellen Zustand des Heckscheibe Kontakt.   Siehe Table TAB_CA_DIGITAL_EINGANG. |
| `bdc_g05` | `0x5031` | `2F` | `_FRONTKLAPPE_TASTER` | Das Result enthält den aktuellen Zustand des Frontklappe Taster.  Siehe Table TAB_CA_DIGITAL_EINGANG. |
| `bdc_g05` | `0x5032` | `2F` | `_HECKSCHEIBE_TASTER` | The Result contains the current state of the input for the rear window button. See Table TAB_CA_DIGITAL_EINGAN |
| `bdc_g05` | `0x5033` | `2F` | `_HECKKLAPPE_TASTER_AUSSEN` | Das Result enthält den aktuellen Zustand des Heckklappe-Taster Außen. Siehe Table TAB_CA_DIGITAL_EINGANG. |
| `bdc_g05` | `0x5034` | `2F` | `_HECKKLAPPE_TASTER_OEFFNEN_INNEN` | Das Result enthält den aktuellen Zustand des Eingangs für den Taster zum Entriegeln der Heckklappe Innen (TOEH |
| `bdc_g05` | `0x5035` | `2F` | `_HECKKLAPPE_TASTER_SICHERN` | Das Result enthält den aktuellen Zustand des Eingangs für den Taster zum Zentralsichern der Heckklappe.  Siehe |
| `bdc_g05` | `0xD30A` | `22;2E` | `ROLLO_HECK_MOTOR` | Sonnenrollo Heckscheibe komplett ausgefahren:  0: Endpostion nicht erreicht;  1: Endposition erreicht |
| `bdc_g05` | `0xD35F` | `22;2E` | `WISCHER_HECK` | 0: Ansteuerung Heckscheibenwischer nicht aktiv  1: Ansteuerung Heckscheibenwischer aktiv |
| `bdc_g05` | `0xD507` | `22;2E` | `WISCHER_HECK_MOTOR_2` | 0: Ansteuerung des zweites Heckscheibenwischers nicht aktiv  1: Ansteuerung des zweites Heckscheibenwischer ak |
| `bdc_g05` | `0xD970` | `22;2E` | `HECKSCHEIBENHEIZUNG` | Heckscheibenheizung:  0 = Aus;  1 = Ein. |

_... and 32 more in this category; the full list of 72 is in `body_comfort.json` under `write_actuate_jobs.high_risk_entries`._

#### Steering - calibration and movement routines

| ECU | DID | Service | Job / argument name | German description (verbatim) |
| --- | --- | --- | --- | --- |
| `bcp_sp21` | `0xD074` | `22;2E` | `LENKRADHEIZUNG` | Liefert ob die Lenkradheizung ein- oder ausgeschaltet ist: 0: Lenkradheizung OFF;  1: Lenkradheizung ON |
| `bdc` | `0xD074` | `22;2E` | `LENKRADHEIZUNG` | 0: Lenkradheizung ist AUS; 1: Lenkradheizung ist EIN |
| `bdc_g05` | `0xD074` | `22;2E` | `LENKRADHEIZUNG` | Liefert ob die Lenkradheizung ein- oder ausgeschaltet ist: 0: Lenkradheizung OFF;  1: Lenkradheizung ON |
| `bdc_g11` | `0xD074` | `22;2E` | `LENKRADHEIZUNG` | 0: Lenkradheizung ist AUS; 1: Lenkradheizung ist EIN |
| `eps_g01` | `0xA3AA` | `31` | `EPS_DIAGNOSE_REIBUNG` | Ausführungsstatus |
| `eps_g01` | `0xAB56` | `31` | `EPS_PENDELN` | Ausführungsstatus |
| `eps_g01` | `0xAB6C` | `31` | `EPS_INITIALISIERUNG_SERVICE` | Ausführungsstatus |
| `eps_g01` | `0xAB71` | `31` | `EPS_VERFAHREN` | Ausführungsstatus |
| `eps_g01` | `0xAB72` | `31` | `EPS_INITIALISIERUNG_WERK` | Ausführungsstatus |
| `eps_g01` | `0xDB5A` | `2E;22` | `EPS_LENKWINKELSENSOR_KALIBRIERUNG` | Offset Lenkwinkel |
| `eps_g01` | `0xF783` | `31` | `EPS_INDEX_CALIBRATION` | - |
| `eps_g01` | `0xF785` | `31` | `EPS_TS_AUTOCALIBRATION` | EPS_TSM_OFFSET |
| `eps_g01` | `0xF787` | `31` | `EPS_FRICTION` | - |
| `eps_g01` | `0xF788` | `31` | `EPS_FRICTION_MEMORIZATION` | - |
| `eps_g01` | `0xF789` | `31` | `EPS_TORQUE` | - |
| `eps_g05` | `0xAB20` | `31` | `EPS_EIGENDIAGNOSE_REIBUNG` | Routine Status |
| `eps_g05` | `0xAB21` | `31` | `LENKMOMENTENSENSOR_OFFSET_LERNEN` | Routine Status |
| `eps_g05` | `0xAB22` | `31` | `EPS_INDEXSENSOR_KALIBRIERUNG` | Routine Status |
| `eps_g05` | `0xAB56` | `31` | `EPS_PENDELN` | Ausführungsstatus |
| `eps_g05` | `0xAB6C` | `31` | `EPS_INITIALISIERUNG_SERVICE` | Ausführungsstatus |
| `eps_g05` | `0xAB71` | `31` | `EPS_VERFAHREN` | Ausführungsstatus |
| `eps_g05` | `0xAB72` | `31` | `EPS_INITIALISIERUNG_WERK` | Ausführungsstatus |
| `eps_g05` | `0xDB5A` | `2E;22` | `EPS_LENKWINKELSENSOR_KALIBRIERUNG` | Offset Lenkwinkel |
| `eps_g11` | `0xAB56` | `31` | `EPS_PENDELN` | Ausführungsstatus |
| `eps_g11` | `0xAB6C` | `31` | `EPS_INITIALISIERUNG_SERVICE` | Ausführungsstatus |
| `eps_g11` | `0xAB71` | `31` | `EPS_VERFAHREN` | Ausführungsstatus |
| `eps_g11` | `0xAB72` | `31` | `EPS_INITIALISIERUNG_WERK` | Ausführungsstatus |
| `eps_g11` | `0xDB5A` | `22;2E` | `EPS_LENKWINKELSENSOR_KALIBRIERUNG` | Offset Lenkwinkel |
| `hc2_g11` | `0xA163` | `31` | `STEUERN_LENKRAD_VIBRATION` | Status routine |

#### Height-sensor and sensor calibration - erases factory calibration

| ECU | DID | Service | Job / argument name | German description (verbatim) |
| --- | --- | --- | --- | --- |
| `batt48` | `0x4140` | `2E;22` | `_KALIBRIERUNG_STROM` | Stromkalibrierungsfaktor |
| `batt48` | `0x4310` | `22;2E` | `_KALIBRIERUNG_LINKSPANNUNG` | Faktor für Linkspannungskalibrierung in 1/10% |
| `frr_g11` | `0xA371` | `31` | `FRR_KALIBRIERUNG` | Ausführungsstatus |
| `ihka_g05` | `0xA11D` | `31` | `EXP_VENTIL_KALIBRIEREN` | Status der Kalibrierung: 0x00 = Kalibrierung nicht aktiv 0x01 = Kalibrierung aktiv |
| `srr40_vl` | `0xAFE0` | `31` | `SRR_CALIBRATION` | Status der Kalibrierung |
| `srr40_vl` | `0xAFE3` | `31` | `SRR_CALIBRATION_COUNTER` | Anzahl ausgeführter Kalibrierungen |

#### Coding, flashing and ECU reset

| ECU | DID | Service | Job / argument name | German description (verbatim) |
| --- | --- | --- | --- | --- |
| `acsm6` | `0x37FE` | `31` | `CHECK_NCD` | Ergebnis der ausgeführten Prüfung der Nettocodierdaten. |
| `bcp_sp21` | `0x37FE` | `31` | `CHECK_NCD` | Ergebnis der ausgeführten Prüfung der Nettocodierdaten. |
| `bcp_sp21` | `0xA12A` | `31` | `SOLLWERT_TEMPERATUREN_KLIMA` | Sollwert-Temperatur. (255 = Zone nicht codiert) |
| `bcp_sp21` | `0xA252` | `31` | `INNENLICHT_CODING_IL_LIN_3` | Gesamtstatus der Codierung - Worst Case der Einzel Status (Größerer Wert gewinnt) |
| `bcp_sp21` | `0xA253` | `31` | `INNENLICHT_CODING_IL_LIN_4` | Gesamtstatus der Codierung - Worst Case der Einzel Status (Größerer Wert gewinnt) |
| `bcp_sp21` | `0xA5AF` | `31` | `IFE_CODIERUNG` | Fahrerseite Vorne codiert oder nicht.  Siehe table TAB_LIN_CODIERUNG. |
| `bcp_sp21` | `0xA5B0` | `31` | `LIN_CODIERUNG` | Das Ergebnis liefert zurück, ob die Routine erfolgreich durchgeführt wurde. Es überprüft insbesonders die Inte |
| `bcp_sp21` | `0xAA38` | `22;2E` | `INNENLICHT_AUTOMATIC_CODING_IL_LIN_3_4` | Aktueller Zustand der automatischen Codierung 0: deaktiviert 1: aktiviert |
| `bcp_sp21` | `0xDAB9` | `22;2E` | `CAS_MONTAGEMODUS` | Das Result enthält den Status der CAS Montagesperren KL50-Sperre/Fahrbereitschafts-Sperre und Präsentations-Mo |
| `bcp_sp21` | `0xE2E7` | `22;2E` | `WISCHER_FRONT_HECK_BEDIENUNG_UEBER_SZL_SPERREN` | 0x00: Wischersperre AUS 0x01: BWischersperre EIN |
| `bdc` | `0xDAB9` | `22;2E` | `CAS_MONTAGEMODUS` | Das Result enthält den Status der CAS Montagesperren ELV-Sperre, KL50-Sperre und Präsentations-Modus. Hinweise |
| `bdc_g05` | `0xA5AF` | `31` | `IFE_CODIERUNG` | Fahrerseite Vorne codiert oder nicht.  Siehe table TAB_LIN_CODIERUNG. |
| `bdc_g05` | `0xA5B0` | `31` | `LIN_CODIERUNG` | Das Ergebnis liefert zurück, ob die Routine erfolgreich durchgeführt wurde. Es überprüft insbesonders die Inte |
| `bdc_g05` | `0xDAB9` | `22;2E` | `CAS_MONTAGEMODUS` | Das Result enthält den Status der CAS Montagesperren KL50-Sperre/Fahrbereitschafts-Sperre und Präsentations-Mo |
| `bdc_g05` | `0xE2E7` | `22;2E` | `WISCHER_FRONT_HECK_BEDIENUNG_UEBER_SZL_SPERREN` | 0x00: Wischersperre AUS 0x01: BWischersperre EIN |
| `bdc_g11` | `0x100A` | `31` | `STEUERN_LIN_CODIERUNG` | Das Ergebnis liefert zurück, ob die Routine erfolgreich durchgeführt wurde. Es überprüft insbesonders die Inte |
| `bdc_g11` | `0xA5AF` | `31` | `IFE_CODIERUNG` | Fahrerseite Vorne codiert oder nicht.  Siehe table TAB_LIN_CODIERUNG. |
| `bdc_g11` | `0xDAB9` | `22;2E` | `CAS_MONTAGEMODUS` | Das Result enthält den Status der CAS Montagesperren KL50-Sperre/Fahrbereitschafts-Sperre und Präsentations-Mo |
| `bfs_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `bfs_g11` | `0xA703` | `31` | `INITIALISIERUNGSLAUF_CODIERT` | Status der Gesamtinitialisierung des Sitzes |
| `bfs_g11` | `0xD715` | `2E;22` | `SITZKLIMA` | Codierte Konfiguration Sitzklima (nur für SW vor 18-07) |
| `chc01` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `cpm_g30` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `eps_g01` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `eps_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `fas_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `fas_g11` | `0xA703` | `31` | `INITIALISIERUNGSLAUF_CODIERT` | Status der Gesamtinitialisierung des Sitzes |
| `fas_g11` | `0xD715` | `2E;22` | `SITZKLIMA` | Codierte Konfiguration Sitzklima (nur für SW vor 18-07) |
| `flm02x_l` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `frr_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `fzd_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `fzd_g11` | `0xF002` | `31` | `DWA_SINE_CODIERDATEN_SCHREIBEN` | Text |
| `hc2_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `hkfm_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `ihka_g05` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `ihka_g05` | `0xA12A` | `31` | `SOLLWERT_TEMPERATUREN_KLIMA` | Sollwert-Temperatur. (255 = Zone nicht codiert) |
| `ihka_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `ihka_g11` | `0xA12A` | `31` | `SOLLWERT_TEMPERATUREN_KLIMA` | Sollwert-Temperatur. (255 = Zone nicht codiert) |
| `lem_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |
| `sas_g11` | `0x4006` | `31` | `RAM_DATEN_SCHREIBEN` | Status RAM_DATEN_SCHREIBEN |

_... and 3 more in this category; the full list of 43 is in `body_comfort.json` under `write_actuate_jobs.high_risk_entries`._

A further 109 high-risk entries did not fall into those categories (counters, loggers, operating-mode
and self-test routines). All 343 are enumerated in the JSON.

---

## 5. Domains with no usable data

Stated explicitly, with the distinction that matters: **not applicable** means the extraction
worked and the car does not have the hardware; **sparse** means the extraction worked and there
genuinely is little there. No file in this report failed extraction, so nothing is listed as
unprocessed.

### Air / adaptive ride height (group G_EHC)

- **SGBD:** chc01 - CHC01, address 0x39, ISTA series G05, "Combined Height Control"
- **Extraction:** Succeeded. 88 tables, contiguity 87/87, strings 2 -> 15336, 35 catalogue DIDs.
- **What is in there:** Per-corner deviation from normal level in mm and per-corner air-spring pressure in bar at 0xD7A5, plus axle height levels; deviation per corner also at 0x4200.
- **Verdict:** NOT APPLICABLE - this is an air-suspension controller and the A90 has coil-over suspension. Recorded so the vocabulary is on file; it is not a usable signal source on this car.

### Active roll stabilisation (group G_ARS_V)

- **SGBD:** emars_v1 - EMARS_V1, address 0x25, G11
- **Extraction:** Succeeded. 63 tables, contiguity 62/62, strings 2 -> 12060, 37 catalogue DIDs.
- **What is in there:** 189 read signals, roll-actuator oriented.
- **Verdict:** NOT APPLICABLE - no electromechanical active roll bar on this car.

### 48 V energy storage (group G_BATT48)

- **SGBD:** batt48 - BATT48, address 0x02, G30, "Batteriesteuergeraet 48V"
- **Extraction:** Succeeded. 92 tables, contiguity 91/91, strings 2 -> 14230, 42 catalogue DIDs.
- **What is in there:** The best-documented battery data in the entire set: 0xAA56 and 0xD08C give pack and terminal voltage, signed current with an explicit sign convention, SOC, SOC quality, SOH, Ah balance and nominal/actual/present capacity; 0xD4CF gives 20 individual cell voltages.
- **Verdict:** NOT APPLICABLE - the A90 is not a 48 V mild hybrid. Included only because it documents BMW scaling conventions clearly; the car will not answer these DIDs.

### Folding roof (group G_CVM)

- **SGBD:** cvm_g29 - CVM_G29, address 0x24, G29
- **Extraction:** Succeeded. 80 tables, contiguity 79/79, strings 2 -> 13181, 24 catalogue DIDs.
- **Verdict:** NOT APPLICABLE - the A90 is a coupe. Significant only as evidence that ISTA covers the Z4 G29 while it does not cover the Supra.

### High-voltage and electric drive (groups G_SME, G_EME, G_TEE1/2, G_KLE, G_CCU, G_PCU48)

- **SGBD:** not scanned
- **Extraction:** Not attempted.
- **Verdict:** NOT APPLICABLE to a B58 Supra. t_grtb assigns every ECU in these groups to I01, I12, G08, U06 or J01 only - electric and hybrid series. Deliberately excluded rather than scanned and then reported as empty.

### Dedicated steering-angle-sensor ECU

- **SGBD:** none exists in these domains
- **Extraction:** sas_g11 was scanned in full and passes every control (95 tables, 94/94, 42 catalogue DIDs).
- **Verdict:** NO STEERING-ANGLE ECU here. "SAS" in G-series naming is Sonderausstattung-Steuergeraet, the special-equipment ECU at address 0x22, as t_grtb spells out - not a steering-angle sensor. Steering angle is available only as EPS pinion angle (0x6000, 0xDB57, 0xDB9A), or from DSC, which is another agent domain.

### Doors, windows and central locking as MEASUREMENTS

- **SGBD:** bdc_g05 / bdc_g11 / bdc / bcp_sp21
- **Extraction:** Succeeded, extensively.
- **What is in there:** The vocabulary is large but almost entirely switch states, contact states, position percentages and history/counter records, reached through service 2F or 31 rather than plain 22. The genuinely useful scalar readings in this area are the outside temperature copies stored with the window-lift reversing history (0xD1B5 to 0xD1B8).
- **Verdict:** PRESENT BUT MOSTLY NOT READ-ONLY SCALARS. Deliberately not promoted into the priority list, because reaching most of it means sending 2F or 31 to the ECU that drives the locks and windows.

### Decoded but genuinely sparse (NOT empty, NOT a failed read)

- **SGBD:** ens (13 catalogue DIDs), gws_g05 (18), zbe7 (30), sec1_g20 (24), hc2_g11 (37)
- **Extraction:** Succeeded. All pass every control - string counts rise into the thousands, German terms present, directory contiguous.
- **Verdict:** DECODED AND SPARSE. These carry mostly identification, port and switch-state vocabulary rather than measurements. Listed here so a thin result is not mistaken for a broken extraction.

### Seat position and backrest angle

- **SGBD:** fas_g11 / bfs_g11 - addresses 0x6D / 0x6E, G11
- **Extraction:** Succeeded. 45 catalogue DIDs and 706 read signals each.
- **Verdict:** PRESENT but a weak proxy - the A90 seat hardware is not the G11 luxury seat module with its pneumatics and massage. No seat signal is recommended.

### Damper state

- **SGBD:** none in these domains
- **Extraction:** n/a
- **Verdict:** NOT FOUND in my domains. No adaptive-damper ECU falls in this scope - the G-series variable damper control sits with DSC/VDM, which is the chassis agent. chc01 covers air-spring height, not damper valve current. If damper state is wanted, it has to come from the chassis agent.

---

## 6. Controls

Every control passed. Where one could have failed, the failing file would be listed as
*unprocessed*, not as *empty*.

### A readable string rise

- **Requirement:** The readable-string count must rise from a handful to hundreds or thousands per decoded file, else that file is void and must be listed as unprocessed.
- **Result:** PASS for all 45 files. Before XOR: 2 to 47 printable runs. After XOR: 10621 to 148177.
- **Files below 1000 after xor:** none

### B german terms present

- **Requirement:** Plausible German domain terms must be findable in every file reported on.
- **Result:** PASS for all 45 files. Counting TUER, FENSTER, SCHLOSS, KLIMA, GEBLAESE, TEMPERATUR, LICHT, SITZ, BATTERIE, SPANNUNG, STROM, LENKUNG, NIVEAU, AIRBAG, GURT, ABSTAND, REGENSENSOR, HELLIGKEIT and "Wert ungueltig": lowest gws_g05 with 16 hits and zbe7 with 17, highest bcp_sp21 with 7041. No file scored zero.

### C xor key margin

- **Requirement:** The key must win by a decisive margin, not be assumed.
- **Result:** PASS. Scoring JOBNAME, RESULT, STAT_, SGBD and ARG_ across all 255 candidate keys: on bdc_g05, 0xF7 scores 19120 against 24 for the next best key (0xD7) and 0 for the rest. On the smaller files 0xF7 scores 1540 to 3119 against 6 to 9.

### D table directory contiguity

- **Requirement:** Independent confirmation that the table directory is being read correctly.
- **Result:** PASS. For nearly every ECU, every table ends exactly where the next begins: eps_g11 72/72, bcp_sp21 1861/1861, bdc_g05 975/976, bdc 725/725. A single boundary mismatch in three of the largest files is the only exception.
- **Second check:** The join was validated semantically: SG_FUNKTIONEN row 0xDB99 "Auslesen Daten Sensor Lenkmoment" names RES_0xDB99_D, and the directory resolves that name to a table whose rows are STAT_MOMENT_WERT in Nm with MUL/DIV 1.0/128.0 and STAT_SENSOR_ZUSTAND_NR keyed to TAB_EPS_MOMENTENSENSOR. Name, content and enum reference all agree.

### E catalogue non empty

- **Requirement:** No file may be reported as empty on the back of a failed read.
- **Result:** PASS. All 45 files yielded an SG_FUNKTIONEN catalogue (13 to 878 rows).
- **Files without a catalogue:** none

### F reproduced independently

- **Requirement:** The extraction should not depend on one machine or one code path.
- **Result:** PASS. The whole pipeline was run twice - once on the Windows host against the live folder and once in the analysis container against staged copies, with independently written readers. Table counts, contiguity ratios, string counts, catalogue row counts and signal counts matched exactly for all 45 files.

### Per-file control evidence

| ECU | Tables | Directory contiguity | Printable runs before XOR | After XOR | Catalogue DIDs |
| --- | --- | --- | --- | --- | --- |
| `bdc_g05` | 977 | 975/976 | 47 | 79,530 | 401 |
| `bdc_g11` | 764 | 762/763 | 47 | 63,406 | 403 |
| `bdc` | 726 | 725/725 | 32 | 65,756 | 405 |
| `ihka_g05` | 202 | 201/201 | 2 | 20,854 | 88 |
| `ihka_g11` | 145 | 144/144 | 2 | 17,417 | 62 |
| `eps_g05` | 74 | 73/73 | 2 | 13,162 | 30 |
| `eps_g11` | 73 | 72/72 | 2 | 16,336 | 29 |
| `eps_g01` | 82 | 81/81 | 2 | 14,930 | 46 |
| `acsm5` | 156 | 155/155 | 2 | 24,044 | 88 |
| `acsm6` | 212 | 211/211 | 2 | 27,297 | 156 |
| `fzd_g11` | 207 | 206/206 | 2 | 22,205 | 101 |
| `uss_g05` | 47 | 46/46 | 2 | 14,583 | 45 |
| `uss_g11` | 41 | 40/40 | 2 | 12,465 | 46 |
| `chc01` | 88 | 87/87 | 2 | 15,336 | 35 |
| `lem_g11` | 50 | 49/49 | 2 | 14,263 | 25 |
| `fas_g11` | 139 | 138/138 | 2 | 19,621 | 45 |
| `bfs_g11` | 138 | 137/137 | 2 | 19,673 | 45 |
| `hkfm_g11` | 162 | 161/161 | 2 | 18,692 | 98 |
| `vdp_g11` | 131 | 130/130 | 2 | 21,180 | 66 |
| `sas_g11` | 95 | 94/94 | 2 | 15,265 | 42 |
| `gws_g11` | 51 | 50/50 | 2 | 10,621 | 28 |
| `gws_g05` | 39 | 38/38 | 2 | 12,696 | 18 |
| `zbe7` | 53 | 52/52 | 2 | 11,006 | 30 |
| `atm02` | 166 | 165/165 | 2 | 17,479 | 63 |
| `frr_g11` | 119 | 118/118 | 2 | 15,997 | 49 |
| `kafasg11` | 233 | 232/232 | 2 | 19,902 | 121 |
| `flm01_l` | 120 | 119/119 | 2 | 16,456 | 66 |
| `flm02_l` | 108 | 107/107 | 2 | 18,400 | 67 |
| `flm02_r` | 105 | 104/104 | 2 | 18,317 | 67 |
| `flm2_1_l` | 171 | 170/170 | 2 | 21,763 | 101 |
| `flm02x_l` | 146 | 145/145 | 2 | 23,117 | 89 |
| `rlm_1l` | 142 | 141/141 | 2 | 13,630 | 30 |
| `rlm_2l` | 141 | 140/140 | 2 | 13,671 | 29 |
| `rlm2_1l` | 120 | 119/119 | 2 | 15,434 | 65 |
| `rlm2_2l` | 117 | 116/116 | 2 | 15,388 | 64 |
| `cvm_g29` | 80 | 79/79 | 2 | 13,181 | 24 |
| `bcp_sp21` | 1862 | 1861/1861 | 47 | 148,177 | 878 |
| `ens` | 55 | 54/54 | 2 | 12,021 | 13 |
| `dwa_g14` | 81 | 80/80 | 2 | 17,126 | 28 |
| `sec1_g20` | 62 | 61/61 | 2 | 12,882 | 24 |
| `emars_v1` | 63 | 62/62 | 2 | 12,060 | 37 |
| `batt48` | 92 | 91/91 | 2 | 14,230 | 42 |
| `hc2_g11` | 68 | 67/67 | 2 | 12,488 | 37 |
| `srr40_vl` | 140 | 139/139 | 2 | 14,216 | 52 |
| `cpm_g30` | 71 | 70/70 | 2 | 20,844 | 20 |

**Unprocessed files: none. Failed controls: none.**

---

## 7. What this does not tell you

- **No J29 body ECU exists in ISTA.** Every ECU here except the light modules is a proxy from
  another series. Addresses and DIDs are real for the series named; on the A90 they are a
  hypothesis to test, one DID at a time.
- **A J29 entry in a coding table is not a fitted part.** The light modules list J29 among the
  vehicle types their software can be coded for. That is weaker evidence than it first looks.
- **Missing means unwritten.** Where `MUL`/`DIV`/`ADD` are `-`, the SGBD writes no scaling. For
  several battery SOC and capacity rows that is exactly the case, and I have not filled the gap.
- **`english_gloss` in the JSON is not a translation.** It is mechanical term substitution, present
  as a search aid. Only `english_reading` on the 66 curated signals is hand-written, and
  `german_verbatim` is always the file's own words.
- **No bytecode was decompiled.** This recovers what an ECU can be asked and what comes back, not
  how a job assembles its request bytes.
- **Sub-signal byte offsets are not recovered.** The `RES_*` tables give each sub-signal its name,
  unit, type and scaling in order, but not an explicit byte position within the response. Order is
  the only positional information, so multi-value DIDs need a length check against the real
  response before you trust the field boundaries.
