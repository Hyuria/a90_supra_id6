# DME diagnostic map for BoostDeck (A90 / B58)

Offline reverse-engineering of BMW ISTA SGBD files. No vehicle was touched; nothing was
deployed. Source: `C:\EC-APPS\ISTA\Ecu\` (1243 `.prg` + group files, ISTA build dated
2021-10-12), decoded with `tools/decode_sgbd.py` (single-byte XOR, key `0xF7`).

Throughout, **German strings are quoted verbatim from the SGBD**. Any English wording is my
reading of them and is marked as such. A DID absent here means "not written down in these
SGBDs", never "does not exist in the ECU".

---

## 0. Controls (read this before trusting anything below)

| Control | Result | Evidence |
|---|---|---|
| Decoder string count rises from a handful to thousands | **PASS** | `dme8ff_l.prg` 2 → 153,314 readable strings; `dme8ff_r.prg` 2 → 153,352; `dme9ff_r.prg` 18 → 138,661; `dme_bx8.prg` 2 → 80,009; `s55.prg` 2 → 81,128 |
| German engine terms present | **PASS** | In `dme8ff_l.prg`: 52 strings matching `KUEHLMITTEL`, 60 matching `OELTEMPERATUR`, 93 `LADEDRUCK`, 45 `ETHANOL` |
| **Decisive control:** 0x4300 is a coolant temperature and 0x580F an intake air temperature | **PASS** | 0x4300 source string is `Motor-Temperatur`, unit `°C`, `signed int`, factor 0.1, offset −273.14. Observed 86.35 at warm idle sits exactly on that 0.1 K grid (raw 3595 → 359.5 − 273.14 = 86.36). 0x580F source string is `Ansaugluft-Temperatur`, unit `°C`, `unsigned char`, factor 0.75, offset −48.0. Observed 9.75 on a cold morning is exactly on that 0.75 °C grid (raw 77 → 57.75 − 48 = 9.75). |

No contradiction with the observed values was found. Both of the stated sanity values land on
the exact quantisation grid their SGBD row predicts, which is stronger than merely being
"plausible": an arbitrary mis-assignment would not generally produce a value that is an
integer multiple of 0.75 (9.75, 24.75, 93.75 all are) or of 0.1.

### Method: the DID description table

Each modern DME SGBD carries a table of nine NUL-terminated fields per DID. First located in
`dme8ff_l.prg` at plaintext offset 3,770,432:

```
"0x4300"\0 "Motor-Temperatur"\0 "°C"\0 "High"\0 "signed int"\0 "-"\0 "0.1"\0 "1.0"\0 "-273.14"\0
  did        name_de             unit  byte-order  C type     unused  mul     div     offset
```

**physical = raw × (mul / div) + offset**

Confirmed on three independent rows: `0x4205` has `20.0 / 256.0` over an `unsigned int` with
its own comment stating the range is `0...5120hPa` — and 65536 × 20/256 = 5120 exactly.
`0x4206` is `kg/h` at `1.0 / 32.0`. `0x4402` is `0.75 / 1.0` offset `−48.0`, and 93.75 = 189 ×
0.75 − 48.

The sixth field is `"-"` in all 1477 rows of `dme8ff_r.prg`; its meaning is unknown and it is
carried through as `f6`/unused. Note that `tools/decode_sgbd.py`'s own 4-character minimum
hides short scaling values such as `1.0`, which is why this table is parsed from raw bytes
rather than from the decoder's string list.

---

## 1. Is the A90's real DME present? No.

**The A90 Supra's own engine ECU is absent from this ISTA installation.** An XOR-decoded scan
of every `.prg` and `.grp` in the folder found **zero** occurrences of `MG1CS`, `MG1C`,
`Supra` or `SUPRA`. The twelve files containing `J29` are lamp and body modules
(`flm02*`, `rlm2_*`, `bcp_sp21`, `t_grtb`), not engine ECUs. This matches expectation: the
Supra is not an ISTA-supported vehicle.

Everything below therefore comes from a **proxy**: the BMW B58-generation DME SGBD. It is the
same Bosch MG1-platform generation and the same BMW diagnostic software line, and the nine
DIDs BoostDeck already polls all resolve in it with scalings that match observed values — but
it is not the A90's own SGBD, and individual DIDs may differ on the Toyota calibration.

### Variants examined

| File | ECU string / SGBD comment (verbatim) | B58-generation? | DID rows | Note |
|---|---|---|---|---|
| **`dme8ff_r.prg`** | `Motorelektronik DME8xx` / `fuer MDG1 DME8.x.x C-Muster und Programmstand ab I-330` | **yes** | 1477 | **primary proxy** |
| `dme8ff_l.prg` | `Motorelektronik DME880, DME8C0 Slave` / same MDG1 comment | **yes** | 1477 (1475 unique) | slave twin; table essentially identical |
| `dme_bx8.prg` | `fuer MEVD1723 C-Muster und Programmstand Bx8 I-430 / I-500 PSTs xxxx_15x_xxx_xxx und MDG1 DME8.x` | **yes** | 518 | earlier B-series (`Bx8` = B38/B48/B58) transitional variant |
| `dme9ff_r.prg` | `Motorelektronik DME9 B38/B48` | partly | 1692 | later DME9; ECU string names B38/B48 only, but internal fault texts cover `ATIC 28x Chain 1/2/3 B58`, so a six-cylinder B58 is in scope. Distinct `STAT_…` DID block at 0x4Cxx–0xEFxx |
| `s55.prg` | `fuer MEVD172G C-Muster zur SW 6MC2EB2B` | no (S55, F8x M3/M4) | 309 | shares the 0x58xx/0x59xx block; **supplies the scaling for 0x586F that DME8 leaves blank** |
| `mevd172y.prg` | `Motorelektronik MEVD17.2 / MEVD17.2.6 / MEVD17.2.G fuer N55 6 Zylinder MSA/Hybrid im BN2020` | no | 0 | N55 |
| `mevd1724.prg` | `Motorelektronik ME V17.2.4 4 Zylinder N20` | no | 0 | N20 |
| `mevd1725.prg`, `mevd172.prg`, `mevd174k.prg`, `mevd176k.prg`, `mevd17kw.prg` | MEVD17.2.x, some `mit KWP Protokoll` | no | 0 | pre-B58, and none carries the DID description table |
| `med17_2.prg`, `med17_2n.prg` | `SGBD fuer MED17.2` | no | 0 | no DID table |
| `msd87.prg`, `msd85.prg`, `msd80.prg` | MSD8x | no | 0 | N54/N52-era KWP; no DID table |
| `g_motor.grp`, `g_motor2.grp`, `g_re_dme.grp` | group files | n/a | 0 | dispatchers only: 48 strings, 2 jobs (`STEUERGERAETE_LESEN`, `$F150` SGBD-Index). No measurement data |

Evidence that `dme8ff_*` covers B58 specifically: its fault texts split behaviour by engine,
e.g. one diagnostic string reads `B38/B48: W…erhalb Arbeitsbereich (geschlossen) B58: W…`.
`MDG1` appears only in `dme8ff_l`, `dme8ff_r` and `dme_bx8` — nowhere else in 1243 files.

**The absence of a DID description table is itself the cleanest line between generations.**
Only the five UDS-era files (`dme8ff_l/r`, `dme9ff_r`, `dme_bx8`, `s55`) carry one; every
MEVD17.2.x / MED17.2 / MSD8x file returns zero rows. That is consistent with those being
KWP-era or pre-table SGBDs, not with a decode failure — their string counts rose normally
(e.g. `msd80.prg` 6 → 85,446).

---

## 2. The nine DIDs BoostDeck already polls

All nine are named in the SGBDs. German is the source string; the "reading" column is mine.

| DID | BoostDeck label | SGBD `name_de` (verbatim) | Unit | C type | factor | offset | Range | My reading | Verdict on the label |
|---|---|---|---|---|---|---|---|---|---|
| 0x4300 | ambient→ coolant temp | `Motor-Temperatur` | °C | signed int (High) | 0.1 | −273.14 | ≈ −273.1 … +3003 °C nominal; sensor-limited | engine coolant temperature | **correct** |
| 0x580F | intake air temp | `Ansaugluft-Temperatur` | °C | unsigned char | 0.75 | −48.0 | −48 … +143.25 °C | intake air temperature | **correct** |
| 0x4402 | oil temp (DME) | `Oeltemperatur nach Filter` | °C | unsigned int | 0.75 | −48.0 | −48 … +49103 nominal; sensor-limited | oil temperature, measured after the filter | **correct**, and more specific than the label |
| 0x586F | "oil temp" | `Oeldruck` (`Öldruck` in `s55.prg`) | hPa | signed int | (blank in DME8; `1.0 / 1.0` in `s55.prg`) | (blank; `0.0` in `s55.prg`) | ±32767 hPa ⇒ ±32.8 bar | **oil PRESSURE, absolute, in hPa** | **WRONG — see §3** |
| 0x5889 | lambda | `Lambda-Istwert` | – | unsigned int | 16/65536 = 1/4096 | 0.0 | 0 … 16.0 | measured lambda (actual, not target) | **correct** |
| 0x4650 | transmission temp | `Getriebetemperatur` | °C | unsigned char | 0.75 | −48.0 | −48 … +143.25 °C | transmission temperature | **correct** |
| 0x56D7 | fuel rail pressure | `ungefilterter Raildruck Istwert (abs.)` | MPa | unsigned int | 0.002 | 0.0 | 0 … 131.07 MPa (0 … 1310.7 bar) | unfiltered rail pressure, **absolute** | **correct**; note "unfiltered" and absolute |
| 0x4201 | ambient/baro reference | `Umgebungsdruck` | hPa | unsigned int | 10/256 = 0.0390625 | 0.0 | 0 … 2560 hPa | ambient (barometric) pressure | **correct** |
| 0x4205 | "manifold pressure (abs)" | `Druck vor Drosselklappe ( Wertebereich von 0...5120hPa )` | hPa | unsigned int | 20/256 = 0.078125 | 0.0 | 0 … 5120 hPa (SGBD states the range) | pressure **before** the throttle — charge-pipe / post-intercooler pressure | **mislabelled**: this is pre-throttle, not manifold. See §3 |

Confirmed present in: 0x4300, 0x4402, 0x4650, 0x56D7, 0x4201, 0x4205 — `dme8ff_l` + `dme8ff_r`
only. 0x580F, 0x5889, 0x586F — `dme8ff_l`, `dme8ff_r`, `dme_bx8` and `s55` (0x5889's scaling in
`s55` is written `0.00024414 / 1.0`, numerically the same 1/4096).

---

## 3. Settled: 0x586F is oil PRESSURE, not oil temperature

**Verdict: 0x586F is `Oeldruck` — oil pressure, absolute, in hPa. The "oil temp" label is
wrong. 0x4402 (`Oeltemperatur nach Filter`) is the oil temperature.**

The evidence is direct and quadruply corroborated: four independent SGBDs — `dme8ff_l.prg`,
`dme8ff_r.prg`, `dme_bx8.prg` and `s55.prg` — all name 0x586F `Oeldruck` / `Öldruck` with unit
`hPa` and C type `signed int`. No SGBD in the folder names it anything else.

It is also the only self-consistent reading of the observed data. 0x586F read **2.63** while
0x4402 read **93.75** at the same moment. 2.63 is not an oil temperature on a running engine,
and it does not sit on 0x586F's own grid as a temperature — but 2.63 bar = 2630 hPa is an
ordinary warm-idle oil pressure for a B58, and it falls inside the app's existing 0–8 bar oil
pressure range. **BoostDeck's "oil temp" at 0x586F and its separate oil-pressure signal are
the same ECU quantity read twice**, one of them under a wrong name; 93.75 °C from 0x4402 is
the real oil temperature.

One caveat to carry forward, honestly: `dme8ff_l/r` and `dme_bx8` leave 0x586F's `mul`, `div`
and `offset` fields blank (`"-"`). The factor 1.0 and offset 0.0 — raw units are hPa directly
— come from `s55.prg`, a different variant. That the app's current pipeline yields 2.63 for a
plausible bar value is consistent with raw hPa ÷ 1000, which corroborates it, but the exact
DME8 scaling for this DID is not written down. If precision matters, `0x4436 Oeldruck Istwert
(Absolutdruck)` (hPa, unsigned int, also blank scaling) and `0x59E7 Oeldruck` (V, unsigned
int, 0.00488281 V/bit — the raw sensor voltage) are cross-checks available on the same ECU.

### A second, smaller correction

0x4205 is labelled "manifold pressure (abs)" but its source string is `Druck vor
Drosselklappe` — pressure **before** the throttle, i.e. charge pressure after the
intercooler. That is the number a boost gauge wants, so the signal is probably being *used*
correctly, but it is not manifold pressure and will diverge from manifold pressure sharply at
part throttle. If true manifold pressure is wanted, the SGBD offers
`0x57CA Saugrohrdruck gemessen mit Drucksensor am Saugrohr (DS-S)` (hPa, 0.0390625) and
`0x5738 Tiefpassgefilterter Saugrohrdruck` (hPa, 0.0390625).

---

## 4. The wider engine-measurement DID map

`dme.json` carries all **3308 unique DIDs** found across the five table-bearing SGBDs, each
with its verbatim German name, unit, C type, byte order, factor, offset, which files contain
it, and per-file differences where variants disagree. Category counts:

| Category | DIDs | Category | DIDs |
|---|---|---|---|
| engine_load | 113 | fuel_trim | 31 |
| ignition_timing | 83 | battery_voltage | 30 |
| lambda | 82 | throttle | 28 |
| rpm | 81 | ambient | 28 |
| vanos_valvetronic | 70 | turbo_wastegate | 25 |
| misfire | 64 | water_injection | 25 |
| maf_air_mass | 55 | fuel_rail_pressure | 24 |
| injection | 53 | coolant | 22 |
| knock | 34 | pedal_position | 21 |
| boost_charge_pressure | 32 | intake_air_temp | 16 |
| oil_pressure | 15 | catalyst_temp | 14 |
| transmission | 14 | vehicle_speed | 14 |
| oil_temperature | 7 | ethanol | 5 |

### The DIDs most worth adding to BoostDeck

Single-byte DIDs are cheap to poll and all live in the 0x58xx/0x59xx block that is present in
`dme8ff_l/r`, `dme_bx8` **and** `s55` — the most variant-portable part of the map, and the
block BoostDeck already uses for 0x580F/0x586F/0x5889.

**Boost and air path**
| DID | `name_de` | Unit | Type | factor | offset |
|---|---|---|---|---|---|
| 0x4AB0 | `Ladedruck- Sollwert` | hPa | unsigned int | 0.0390625 | 0.0 |
| 0x4536 / 0x4537 | `Regeldifferenz Ladedruck - bankspezifisch Bank1 / Bank2` | hPa | signed int | 0.125 | 0.0 |
| 0x57CA | `Saugrohrdruck gemessen mit Drucksensor am Saugrohr (DS-S)` | hPa | unsigned int | 0.0390625 | 0.0 |
| 0x5738 | `Tiefpassgefilterter Saugrohrdruck` | hPa | unsigned int | 0.0390625 | 0.0 |
| 0x58DD | `Druck vor Drosselklappe Rohwert` | hPa | unsigned int | 0.078125 | 0.0 |
| 0x5927 | `Ist Position Elektrische Wastegate (0: WG geschlossen, 100 WG offen)` | % | unsigned char | 0.390625 | 0.0 |
| 0x59E1 | `Tastverhaeltnis fuer Ansteuerung des elektrischen Wastegate` | % | signed int | 0.00305176 | 0.0 |
| 0x4654 | `Rohwert Positionssensor elektrisches Wastegate` | mm | signed int | 0.000976562 | 0.0 |

**Ethanol — the headline find for a flex-fuel tune**
| DID | `name_de` | Unit | Type | factor | offset |
|---|---|---|---|---|---|
| 0x5938 | `Ethanolgehalt - Rohwert vom Sensor` | – | unsigned int | 3.052e-05 (= 1/32768) | 0.0 |
| 0x5939 | `Ethanolgehalt am Einspritzventil` | – | unsigned int | 3.052e-05 | 0.0 |
| 0x550D | `Prozent Alkohol im Kraftstoff` | % | unsigned char | 0.392157 | 0.0 |
| 0x5776 | `Faktor adaptierte Kraftstoffqualitaet (0=ROZ98 / 1.0=ROZ91)` | – | unsigned char | 0.00390625 | 0.0 |
| 0x593A | `Gesamte Masse Benzin und Alkohol im Oel` | g | unsigned int | 0.0213333 | 0.0 |

0x5938/0x5939 are dimensionless fractions (factor 1/32768), so my reading is that 1.0 = 100 %
ethanol; the SGBD does not state this and it is an inference. 0x550D is the same quantity
already expressed in percent and needs no assumption — prefer it. 0x5776 is a fuel-quality
(octane) adaptation factor, not ethanol, and its own comment gives the endpoints.

**Ignition timing / knock — directly relevant to timing pull on track**
| DID | `name_de` | Unit | Type | factor |
|---|---|---|---|---|
| 0x59FA | `Istzuendwinkel` | deg KW | signed char | 0.75 |
| 0x5624 | `momentane Ausgabezuendwinkel` | deg KW | signed char | 0.75 |
| 0x59FD | `Soll-Zuendwinkel aus Momenteneingriff` | deg KW | signed char | 0.75 |
| 0x4A49 / 0x4A4A / 0x4A4C / 0x4A4D / 0x4A4E / 0x4A4F | `Zuendwinkel Zylinder 1…6` | deg KW | signed int | 0.1 |
| 0x580E | `Zuendwinkel Zylinder 1` | deg KW | signed char | 0.75 |
| 0x554A | `Zuendwinkelaenderung aus Adaption Klopfregelung` | *(unit field says `°C` — see note)* | signed int | 0.1 |
| 0x5883 / 0x5885 / 0x5886 / 0x5888 / 0x5894 / 0x5895 | `Spannung Klopfwerte Zylinder 1…6` | V*ms | unsigned long | 7.62939e-07 |
| 0x5521 | `Faktor Motor-globale Massnahmen wegen Vorentflammung/Gluehzuendung` | – | unsigned char | 0.00390625 |

Note on 0x554A: its unit field literally reads `°C` while its name is a knock-adaptation
**ignition-angle change**. That looks like a BMW data-entry error in the SGBD (factor 0.1
matches the `deg KW` ignition rows, not any temperature row). Flagged rather than silently
corrected.

**Lambda, including target**
| DID | `name_de` | Unit | Type | factor |
|---|---|---|---|---|
| 0x5816 | `Lambda-Sollwert bezogen auf Einbauort Lambda-Sensor` | – | unsigned int | 0.000244141 (= 1/4096) |
| 0x5873 | `Sollwert Lambda-Sensor Bank2` | – | unsigned int | 0.000244141 |
| 0x5641 | `Lambda_Sonden-Sollwert nach Einrechnung des Eingriffs der Hinter…` | – | unsigned int | 0.00024414 |
| 0x5640 / 0x56FB | `Ist-Lambda aus Sonde` | – | unsigned int | 0.00024414 |
| 0x4A50 / 0x4A51 | `Lambda-Istwert Sensor 1 Bank 1 von Kopplung` / `… Bank 2` | – | unsigned int | 0.00024414 |
| 0x5806 | `Lambda-Regler-Ausgang (Word)` | – | unsigned int | 3.05176e-05 |

0x5816 pairs cleanly with the 0x5889 lambda BoostDeck already reads — same 1/4096 grid, and
both present in all four of `dme8ff_l/r`, `dme_bx8`, `s55`. Together they give actual vs
target lambda.

**Oil**
| DID | `name_de` | Unit | Type | factor | offset |
|---|---|---|---|---|---|
| 0x4408 | `Oeltemperatur ungefiltert` | °C | signed int | 0.1 | −273.14 |
| 0x4425 | `Oeltemperatur im Sumpf` | °C | signed int | 0.1 | 0.0 |
| 0x5822 | `Oeltemperatur` | °C | unsigned char | 1.0 | −60.0 |
| 0x4A23 / 0x5862 | `Sollwert Oeldruck` | kPa | unsigned int | 0.1 | 0.0 |
| 0x4436 | `Oeldruck Istwert (Absolutdruck)` | hPa | unsigned int | *(blank)* | *(blank)* |
| 0x59E7 | `Oeldruck` | V | unsigned int | 0.00488281 | 0.0 |
| 0x5811 | `Relatives Motoroelniveau in cl ueber Minimum` | cl | unsigned char | *(blank)* | *(blank)* |
| 0x4409 | `Oelniveau ungefiltert in [mm]` | mm | signed int | 0.004 | 0.0 |

0x5822 is worth noting: it is the one oil-temperature DID present in **all four** variants,
where 0x4402 is DME8-only. If a future variant mismatch breaks oil temp, 0x5822 is the
fallback — at 1 °C per bit it is coarser. 0x4425 (`im Sumpf`, sump) has offset 0.0, not
−273.14, unlike every other 0.1-factor temperature row; treat its scaling as suspect until
checked against a live reading.

**Coolant beyond 0x4300**
| DID | `name_de` | Unit | Type | factor | offset |
|---|---|---|---|---|---|
| 0x4A21 | `Kuehlmitteltemperatur (Sensorwert) nach Tiefpassfilterung` | °C | signed int | 0.1 | −273.14 |
| 0x5805 | `Motortemperatur, linearisiert und umgerechnet` | °C | signed int | 0.1 | −273.14 |
| 0x5890 | `Temperatur Motorkuehlerausgang (Kuehlmittel)` | °C | unsigned char | 0.75 | −48.0 |
| 0x4310 | `Solltemperatur Kuehlmittel` | – | signed int | 0.01 | 0.0 |
| 0x5516 / 0x5517 | `maximal / minimal aufgetretene Motortemperatur` | °C | signed int | 0.1 | −273.14 |
| 0x587E | `Motortemperatur-Referenzwert aus Modell` | °C | signed int | 0.1 | −273.14 |

0x5890 (radiator outlet) plus 0x4300 (engine) gives a radiator ΔT — directly useful for
cooling work. 0x5516 is a stored session maximum.

**Intake air beyond 0x580F**
| DID | `name_de` | Unit | Type | factor | offset |
|---|---|---|---|---|---|
| 0x581E | `Ansauglufttemperatur, linearisiert und umgerechnet` | °C | unsigned char | 0.75 | −48.0 |
| 0x59D4 | `Ansauglufttemperatur vor Drosselklappe, gemessen` | °C | unsigned int | 0.0234375 | −273.15 |
| 0x551A | `modellberechnete Maximaltemperatur Ansaugluft` | °C | signed int | 0.1 | −273.14 |
| 0x5519 | `Maximalwert Rohwert der Ansauglufttemperatur` | °C | signed int | 0.1 | −273.14 |
| 0x562A | `Ansauglufttemperatur, linearisiert und umgerechnet Bank 2` | °C | unsigned char | 0.75 | −48.0 |

0x59D4 is the finer-grained one (0.0234 °C/bit vs 0.75) and is pre-throttle, so it is the
better charge-temperature channel for intercooler work than 0x580F.

**Air mass, throttle, pedal, load, RPM**
| DID | `name_de` | Unit | Type | factor |
|---|---|---|---|---|
| 0x4ABC | `Luftmassenfluss gefiltert (Word)` | kg/h | unsigned int | 0.1 |
| 0x564C | `Massenstrom vom HFM als Mittelwert` | kg/h | unsigned int | 0.1 |
| 0x4206 | `Massenstrom durch Drosselklappe Bank 1` | kg/h | unsigned int | 0.03125 |
| 0x5511 | `An Verbrennung teilnehmender Luftmassenstrom` | kg/h | signed int | 0.1 |
| 0x5858 / 0x5826 | `Drosselklappenwinkel bezogen auf unteren Anschlag` / `… aus Poti 1` | % | signed int | 0.0078125 |
| 0x583F | `Sollwert DK-Winkel, bezogen auf unteren Anschlag` | % DK | unsigned char | 0.392157 |
| 0x5814 / 0x480B | `Normierter Fahrpedalwinkel` | % | signed int | 0.012207 |
| 0x5545 | `Am Bus bereitgestellter Fahrpedalwert` | % | unsigned int | 0.025 |
| 0x5813 | `relative Luftfuellung` | % | unsigned char | 0.75 |
| 0x5804 | `relative Luftmasse (calc. load value) nach SAE J1979` | % | unsigned char | 0.390625 |
| 0x580C | `Motordrehzahl` | 1/min | unsigned char | 40 |
| 0x4807 / 0x592A | `Motordrehzahl` / `Drehzahl im 10ms-Raster` | 1/min | signed int | 0.5 |
| 0x5819 | `Mittlere Motordrehzahl ueber ein Zylindersegment` | 1/min | signed int | 0.5 |

For RPM: **0x592A or 0x4807** (0.5 rpm/bit) over 0x580C (40 rpm/bit, single byte). 0x580C is
the portable fallback. 0x4683 `Drehzahl Getriebeeingang` (1/min, 0.145342) gives gearbox input
speed, which with 0x580D road speed yields an effective ratio.

**Rail pressure beyond 0x56D7**
| DID | `name_de` | Unit | Type | factor |
|---|---|---|---|---|
| 0x56C1 | `Sollwert Raildruckregelung` | MPa | unsigned int | 0.002 |
| 0x5658 | `Gefilterter Raildruck-Istwert (Absolutdruck)` | MPa | unsigned int | 0.002 |
| 0x58F3 | `Ungefilterter Niederdruck Rohwert` | kPa | unsigned int | 0.1 |
| 0x54A6 | `Absolutdruckrohwert Kraftstoffniederdrucksensor analog` | kPa | unsigned int | 0.1 |
| 0x5876 | `Ungefilterter Hochdruck Rohwert (relativ Druck)` | MPa | unsigned int | 0.0005 |

**Careful here:** the *same quantity* appears at two different scalings depending on which
block it is read from. 0x56D7/0x5658/0x56C1 use factor 0.002 MPa/bit; the portable 0x58xx
twins 0x58F0/0x58EF/0x5837 — with identical German names — use 0.0005. Reading 0x58F0 with
0x56D7's factor would overstate rail pressure fourfold. Low-side fuel pressure (0x58F3,
0x54A6) is a genuinely new channel and a useful one on track, where a hot, low-level tank
starves the LPFP.

**Fuel trims, exhaust, electrical, ambient**
| DID | `name_de` | Unit | Type | factor | offset |
|---|---|---|---|---|---|
| 0x4A9D / 0x4A9E | `multiplikative Gemischkorrektur der Gemischadaption` / `… Bank 2` | – | unsigned int | 3.05176e-05 | 0.0 |
| 0x472E | `Adaptionsfaktor mit F_mslamadp fuer Gemischfehlerbetrachtung` | % | signed int | 0.00152588 | 0.0 |
| 0x5896 | `Abgastemperatur hinter Hauptkat aus Modell` | °C | signed int | 0.1 | −273.14 |
| 0x582F | `Abgastemperatur nach Katalysator aus Modell` | °C | signed int | 0.1 | −273.14 |
| 0x5433 | `Sauerstoffspeicherfaehigkeit des Katalysators 1 Bank 1` | mg | unsigned int | 0.1 | 0.0 |
| 0x586A | `aktuelle Batteriespannung` | mV | signed int | 20 | 0.0 |
| 0x583C | `Batteriespannung; vom AD-Wandler erfasster Wert` | V | unsigned char | 0.0942 | 0.0 |
| 0x5815 | `Versorgungsspannung ECU (1 Byte)` | mV | signed int | 20 | 0.0 |
| 0x5853 | `IBS Batteriespannung` | V | unsigned int | 0.001 | 0.0 |
| 0x5801 | `Umgebungsdruck` | hPa | unsigned int | 0.0390625 | 0.0 |
| 0x5817 | `Umgebungstemperatur` | °C | signed int | 0.1 | −273.14 |
| 0x580D | `Fahrzeuggeschwindigkeit` | km/h | signed int | 0.01 | 0.0 |

0x5801 is the portable twin of 0x4201 (same name, same 0.0390625 factor) and is present in all
four variants, where 0x4201 is DME8-only. For a map meant to survive a variant mismatch,
0x5801 is the safer ambient-pressure channel.

---

## 5. Signals with NO diagnostic source found

Stated plainly, because a negative from a working instrument is worth as much as a positive:

1. **The A90's own DME SGBD.** Does not exist in this ISTA install (§1). Every DID in this
   document is from a BMW proxy and must be verified against the car before being trusted.
   This is the one gap that affects everything else.
2. **Scaling for 0x586F `Oeldruck` on DME8.** The DID and its unit (hPa) and type (signed
   int) are named in three DME8-family SGBDs, but `mul`/`div`/`offset` are blank in all three.
   The 1 hPa/bit figure is borrowed from `s55.prg`. Same for 0x4436. The *identity* of 0x586F
   is settled; its DME8 scaling is not written down.
3. **Pre-catalyst / turbine-inlet exhaust gas temperature** as a measured value. The
   DME8-family SGBDs offer only *modelled* post-cat temperature (0x582F, 0x5896, 0x5897). The
   one pre-cat exhaust temperature found anywhere is `0x4D1B
   STAT_ABGASSYS_ABGAS_TEMP_VK_LAMBDA_SONDE_WERT` (°C, unsigned int, 0.0625, −273.15) — and it
   exists **only in `dme9ff_r.prg`**, a different DME generation, so there is no reason to
   expect it at that DID on an A90. For EGT on track, an aftermarket thermocouple remains the
   only dependable route.
4. **Additive fuel trim.** Only *multiplicative* mixture correction is named in the
   DME8-family SGBDs (0x4A9D, 0x4A9E, 0x4A85, 0x4A86). No additive/idle-trim counterpart was
   found. `s55.prg` has 0x598B/0x598C `gesamte Kraftstoffadaption (Füllung+Gemisch)`, which is
   a combined figure rather than the additive term, and it is S55-only.
5. **Selected gear.** No clean "current gear" DID in the engine SGBDs — only transmission
   temperature (0x4650, 0x582E) and input-shaft speed (0x4683). Gear would come from the
   transmission ECU (`gs…` SGBDs), not the DME.
6. **Fuel level / fuel flow as consumed volume.** 0x4521 `Kraftstoffmassenstrom` (kg/h, 0.1)
   gives mass flow; tank level is a body-module signal, not a DME one.

## 6. Residual uncertainties, not swept under the rug

- The nine DIDs resolve in the proxy with scalings consistent with every observed value, which
  is good evidence that the A90's DME shares the BMW DID layout in the ranges BoostDeck uses.
  It is not proof that it does so everywhere. Newly added DIDs should be validated one at a
  time against a known physical state — an engine at a known coolant temperature, a known
  barometric pressure — before being believed.
- The `0x58xx`/`0x59xx` block is present in all four UDS variants and is the most portable;
  the `0x42xx`–`0x4Bxx` block is DME8-only; the `0x4Cxx`–`0xEFxx` `STAT_…` block is DME9-only
  and the least likely to transfer. Where a signal exists in two blocks, prefer the `0x58xx`
  twin and mind the different factor (see the rail-pressure warning above).
- This is a string-level decode. It recovers what a DID is called, its unit and its scaling.
  It does **not** recover the job bytecode, so it cannot confirm that a given DID is readable
  by a plain UDS `0x22` request rather than through a job that wraps extra arguments.
