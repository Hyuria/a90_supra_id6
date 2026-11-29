# A90 / NBT Evo — confirmed facts

Single reference for this fork. Every statement here is either measured on this car, read out of
this tree's source, or computed from data in `docs/`. Each carries its evidence. Where something
is **not** confirmed it is marked so explicitly and is confined to section 13.

Measurements are dated because several were taken on different days and one stale document
previously caused a wrong conclusion.

**How this file is maintained.** It is the central knowledge base for this car, and the only
one. Every new finding lands here. A finding that contradicts something already written
replaces it in place — the wrong statement is corrected or deleted, never left standing beside
the right one. A finding that extends existing knowledge is folded into the section that already
covers it rather than appended as a new note. Nothing stale stays: if a value is version- or
branch-dependent, it says which. The point is that nothing here has to be rediscovered, so a
fact learned and not written down is a fact that will cost the same work twice.

---

## 1. The open problem

Every DID-backed tile reads `--`. Only oil temp and coolant show values. This holds with the OBD
dongle connected or disconnected, across engine restarts and iDrive restarts. Observed
2026-11-28.

Oil temp and coolant are the only two tiles fed by CDS, the in-process push API on
`bmw::PluginApp`; they do not cross the diagnostic gateway. So the failing set is exactly "reads
that go through the gateway", not a particular pair of signals.

**The collector process is not running while the gauges are visible.** Observed 2026-11-29 with
BoostDeck open: `on -f hu-omap pidin ar | grep -i collector` returned nothing. So nothing in the
diagnostic path — the gateway, the dongle, the NRCs, the transport — is reached at all, and no
explanation that depends on them can be the cause. Whether the collector never launches or
launches and dies inside the 2-second retry window is not yet distinguished; a single snapshot
cannot tell those apart.

`startVisibleCollector()` returns without launching anything when `gauges_visible_` is false,
when a collector is already recorded, when `fd_ < 0`, or inside the retry back-off.

**For the 2026-11-29 observation there is a simpler account: the plugin installed that day does
not launch a collector by design.** `libBoostDeck.so` on the unit is 100,111 bytes, written
17:32, SHA-256 `621520ec55c8f893067513dce840e7e3a7a64b48d4cc124345dc73a145b2e483`, and matches
`_install_work/native-candidate/`. That candidate is a CDS-only telemetry trial built with
`A90_NATIVE_ONLY=1`: it consumes CDS change events for oil and coolant, skips the diagnostic
collector and its socket entirely, and leaves the other seven tiles without a source. Its own
runbook instructs the tester to confirm that opening the screen launches no collector. So "no
collector process" and "only oil and coolant" is that build meeting its specification, and says
nothing about this branch.

It does not account for the 2026-11-28 report of the same symptom, when the installed plugin was
this branch's 101,266-byte build and did launch the collector. **That one is explained by a defect
in the transport fallback, fixed in this branch on 2026-11-29.**

The plugin passes `--host` from `gateway-ip.txt` (`169.254.34.18`) and `--transport auto`
(`transport.txt` is absent, so `auto` is the default). With those arguments the collector tries
HSFZ before MOST. Before the fix, `diag_link_up` set `hsfz_seen` the moment the HSFZ socket
connected, and the MOST fallback is gated on `!hsfz_seen`. The gauge loop drops the link after
any request that gets no reply, and every reconnect that succeeds resets `hsfz_fails` to 0. So a
gateway that accepts the socket and answers nothing keeps the collector on HSFZ for the life of
the process: no read ever decodes, MOST is never tried, and every DID tile dashes while the CDS
tiles keep working.

Evidence, on the car 2026-11-29, same collector binary (85,933 bytes):
- `--host 169.254.34.18 --transport auto --signals 255 --trace --cycles 200` printed the banner
  and nothing else — no decoded read, no `NRC` line, no `[dsi]` line.
- `--transport most --signals 255 --trace --cycles 60` printed `[dsi] connected`,
  `[dsi] target up, device 0x1002`, `transport: MOST`, and decoded reads, among them
  `ecu=12 did=4402 payload=00D1 decoded=108.75`.

The only difference between the two runs is the transport. The absence of `[dsi]` lines in the
first rules out the connect-failure path, because five failed connects would have opened MOST
well inside 200 cycles; the absence of `NRC` lines rules out the gateway answering negatively.
**The one link not directly observed is the HSFZ connect itself** — the old code did not report
it. The fixed build does (section 6), so the next run under the plugin shows it in the log.

The collector on the unit is this branch's 85,933-byte build of 2026-11-28 and the plugin is the
native candidate, so the two installed halves come from different builds.

**The CDS-only candidate also blanks its two working tiles, measured.** It expires an unchanged
value after 10 s, and on this car the CDS change intervals exceed that routinely: coolant
changed at 35.000 s and 46.297 s apart, oil at 59.997 s and 71.990 s apart. A 35-second coolant
interval yields 25 s of blank tile. Change frequency is therefore not a usable freshness
criterion, which is a property of the car's CDS cadence rather than of the implementation.

Confirmed about it:

- The plugin runs and renders — the CDS values prove it.
- The collector's arguments are well-formed. `gateway-ip.txt` holds `169.254.34.18`, which is
  the gateway. `transport.txt` is absent, and that is harmless: `DiagnosticTransport` seeds
  `mode_` with `"auto"` and only overwrites it when a settings file reads, so `mode()` cannot
  return null and the argv cannot be truncated by it. Do not chase the missing file.
- The collector binary works. Run from a shell with the plugin's own arguments it reaches MOST
  and reads correctly: `transport: MOST`, then
  `RAW ecu=18 did=6000 payload=74 decoded=76.000000`. 2026-11-28.
- The collector's stdout and stderr are discarded. `diagnostic_worker.h` `launch()` is called as
  `launch(args, -1)`, and with `output < 0` the descriptor array is `{null, null, null}`, all
  three `/dev/null`. No diagnostic output from the collector under the plugin has ever been
  captured.
- The collector is spawned with one environment variable:
  `LD_LIBRARY_PATH=/lib:/usr/lib:/boot/lib:/opt/sys/lib`. The comment in `launch()` states
  `/opt/sys/lib` holds the DSI libraries the MOST fallback opens.

---

## 2. Measured decodes — gateway DIDs

| ECU | DID | quantity | formula | evidence |
|---|---|---|---|---|
| `0x18` | `0x6000` | transmission oil temp | `°C = raw − 40` | raw `0x3d` → 21 °C cold, raw `0x74` → 76 °C warm; 3 of 3 answered at 48–57 ms. 2026-11-28 |
| `0x12` | `0x581E` | intake air temp | `°C = raw × 0.75 − 48` | raw `0x57` → 63.1 °F, raw `0x59` → 65.8 °F two minutes later. 2026-11-27 |
| `0x12` | `0x580F` | intake air temp | `°C = raw × 0.75 − 48` | answers when the dongle is quiet |
| `0x12` | `0x4402` | DME oil temp | `°C = raw × 0.75 − 48` | in service, validated before this work |

`0x4650` on the DME was the transmission DID until 2026-11-28. It tracked a warm-up —
57.75 → 66.75 → 69.75 → 75.0 °C over four reads across one idle — which establishes that it
is a rising temperature, but its `0.75/−48` scaling was inherited from the DME temperature
block and never compared against a known gearbox temperature, so the absolute value was never
confirmed. Superseded by `0x18/0x6000`, which is measured against both a cold and a warm
reference.

**What the collector asks for now, read from `boost_deck_worker.c:1270-1297`. Position in
`dids[]` fixes the tile — index `i` feeds `f.value[i-1]`, so an entry can be swapped but never
inserted — and each DID carries the ECU it must be asked on:

| i | DID | ECU | tile | alternate |
|---|---|---|---|---|
| 0 | `0x4201` | `0x12` | ambient, used with `0x4205` for boost | — |
| 1 | `0x4205` | `0x12` | Boost | — |
| 2 | `0x5889` | `0x12` | AFR | — |
| 3 | `0x4402` | `0x12` | Oil temp | — |
| 4 | `0x581E` | `0x12` | Intake air | `0x580F` |
| 5 | `0x6000` | `0x18` | Trans temp | — |
| 6 | `0x56D7` | `0x12` | Rail pressure | — |
| 7 | `0x586F` | `0x12` | Oil pressure | — |
| 8 | `0x4300` | `0x12` | Coolant | — |

An alternate is tried only when the primary is answered-but-unavailable (`rc == 0`); a busy or
lost link is left to the back-off rather than spending another request on a loaded gateway.
One alternate per cycle, rotating, and the one that answers becomes the new primary.

Two reference DIDs from the 340i profile do not work here. `0x4A49` ignition timing answers
`FFFF`, which is ambiguous between −0.1 and unavailable, so it never decoded; its slot carries
`0x4402` instead, which is why the stored tile order still resolves. `0xDA12`, the reference
EGS transmission temperature, is refused by this car's EGS over HSFZ.

`bd_decode_did` is keyed by DID alone; BMW's scaling is keyed by (ECU, DID).** 2,353 of the
5,279 DIDs in `sgbd/catalogue_by_did.json` are claimed by more than one ECU and 78 disagree on
scaling. `0x6000` is the live case: transmission oil temp on `gszfbce` (0x18), steering rack
travel on `eps_g05` (0x30). A DID in that table is safe only while every caller reads it from one
ECU; the gauge loop's `ecus[]` table is what enforces that.

Not available on this DME: `0xF400–0xF4FF` (`OBDDataIdentifier` in ISO 14229-1 Annex C.1) answer
`nrc=31`. `0x12:0x550D` answers `nrc=31`. `0x20:0xDCD5-8` return no module answer, 0 of 24.

---

## 3. Measured decodes — MOST ring, FBlock `05.00`

The head unit republishes the vehicle bus on FBlock 05 instance 00, so these reads do not cross
the diagnostic gateway. Decoders are in `gauge_core.c` with unit tests; **no production caller
reads them yet** (see section 6 for why).

| fkt | quantity | formula | evidence |
|---|---|---|---|
| `CB8` | coolant then oil temp, 1 byte each | `°C = raw − 48` | `999f` → 105/111 °C, matching a CDS reading of `{"engine":105,"oil":111}` byte for byte. 2026-11-25. Re-confirmed on the car 2026-11-29 across many Gets: `767b` `777b` `777c` → 70/75, 71/75, 71/76 °C; `8087` → 80/87; `838b` → 83/91; `848b` → 84/91. Ten consecutive Gets from fresh MOST clients each returned exactly one Status report (op `C`, len 2), so the service answers every Get reliably |
| `C09` | tyre temp ×4, FL/FR/RL/RR | `°C = raw − 40` | `0063 005e 005c 0058` → 59/54/52/48 °C, four of four against the HMI tyre page, all values distinct. 2026-11-25 |
| `C02` | tyre pressure ×4 | `psi = raw / 10` | `0154 0168 0168 0154` → 34.0/36.0/36.0/34.0 psi, same moment, exact. 2026-11-27 |
| `CFA` | target tyre pressure ×4 | `psi = raw / 10` | `0172` ×4 → 37.0 psi on all corners. 2026-11-27 |
| `CD0` | engine RPM | `rpm = raw / 4`, unsigned big-endian | 672–689 rpm at idle across 31 reports returned from a single Get; to 2982 rpm revving. 2026-11-27 |
| `CD1` | torque, units unestablished | `raw − 2048`, signed | raw `2342` at 1725 rpm, `2057` at idle, `1950` on overrun. The 2048 zero point and the sign are measured — load positive, overrun negative, idle just above zero. **The per-bit unit is not established**: reading it as 0.5 Nm/bit gives +147 / +4.5 / −49 Nm, but that scale is carried over from CAN frame `0x0A5` and has never been checked against a torque reference on this car, so the Nm figures are arithmetic, not measurements |
| `52.00.440` | GPS position and UTC | `deg = int32 / (2³²/360)`, then u16 year, u8 month/day/hour/min/sec | the timestamp matched the capture window to the second |
| `40.01.C2D` | tuner | ASCII station URL | — |

`CD0` returned 31 reports from one Get: that function streams.

Not decoded, and why:

- `C7B` — field count unresolved. The symbol extraction gives ×0.01, which over a 16-bit field
  is one value spanning 0–655.35, not two percentages. Correlation with rpm was +0.31 and +0.55,
  which cannot separate the two readings because both bytes of the same drivetrain state
  correlate with rpm. Needs a logged wide-open-throttle pull.
- `CD3` — only ever returned `000000`, with the pedal at rest. Fixes no scaling.
- `CC3` — an accumulator that wraps (`f9dc` → `0534`), not a reading.

NAK, `op=F p=03`: `CE8` (`COilTemperature`), `CB2`, `627`, `CD5`, `22E`, `C77`. NAK `040c`:
`C00`, `C03`.

**The twelve ids adjacent to the confirmed engine signals are dead, measured 2026-11-29.** A
30-second on-car survey Get every one of `CB6` `CB7` `CB9` `CBE` `CC1` `CC7` `CC9` `CCB` `CCD`
`CCE` `CD2` `CF4`, and all twelve returned `op F` payload `03` to every logged Get. None yielded
data. They were previously listed here as the cheapest thing to try next, on the strength of
numeric adjacency to `CB8` and `CD1`; that reasoning produced nothing and the batch is retired
from the Get sweep. `CB8` was the positive control in the same run and answered normally, so the
survey method was sound and the result is the functions', not the tool's.

Reference data: `ring/fblock05_functions.json` holds 230 distinct function names from an NBT Evo
`HmiMain3D` symbol extraction — names only, since the firmware carries no scalings. The
extraction table has 241 rows covering those 230 ids, 11 of them duplicates.

`ring/ring_map.json` is the ring dump, interrupted at 12.6 minutes. It holds **111 FBlock
registry entries** and **50 probed functions on `05.00`**, each with its reply. `CD0`, `CD1`,
`C02` and `CFA` are not among those 50: they were measured in later sessions.

**There is no advertised function count for `05.00`, and the two figures that have been quoted
are both arithmetic on data that does not support either.** `run_scan` decodes a `FktID 000`
reply as 12-bit ids packed three nibbles each, zero-padded to a byte boundary, with
`count = bytes × 2 / 3` and a hard `ids[340]` cap. Applying that decoder to what is stored
under `05.00|000`:

- the key holds **25 separate reports**, not one segmented reply;
- 24 of the 25 decode as well-formed strictly ascending id lists, so the decoding is not in
  doubt;
- one of them is 170 bytes — exactly **113 ids**. That is the number `run_scan` printed;
- the union of all 25 is **438 distinct ids**, which is where that figure came from;
- the reports are not truncations of a common list. Only 1 of 25 is a subset of the largest,
  mean pairwise overlap is 0.245, and the 113-id report holds 58 ids that appear in no other
  report while missing 325 that do;
- 438 ids could not arrive in one reply regardless: at 1.5 bytes each that is 657 bytes against
  a 512-byte reply limit, and the decoder would cap at 340.

So 113 is the content of one report and 438 is the union of 25 mutually inconsistent ones.
Neither is what the block advertises, and the stored capture cannot settle it — `--scan 05.00`
repeated on the car, reading the printed count, is what would.

**Membership in those lists predicts nothing, and this is measured, not argued:** `CFA` appears
in none of the 25 reports, and it answered on demand with a correct target pressure on all four
corners. A function missing from every `000` reply can still be read.

---

## 4. The dongle saturates the DME, not the gateway

Measured 2026-11-28, engine running, dongle fitted:

| target | result |
|---|---|
| `12:581E`, `12:562A`, `12:59D4`, `12:578C` | 0 of 3 each — 0 of 12 — all `rc=-3` |
| `18:6000` | 3 of 3, 48–57 ms |
| `18:D9D0` | 0 of 3 |

The gateway routes correctly; it reaches the gearbox in under 60 ms. The DME is what refuses.
The dongle's own measured output is 8 OBD mode 01 PIDs at 41.3 requests/sec, five of the eight
on the engine (section 8). Whether that traffic is what the DME is refusing over has not been
tested; the refusal pattern above is what was measured.

Consequence: **additional DME DIDs cannot serve as alternates for a DME signal.** The module
refuses all of them together.

`18:D9D0` is not supported on this car, despite `0x18` answering `0x6000` instantly in the same
session.

---

## 5. busyRepeatRequest discarded tile values (fixed)

`read_did` returned `0` for any negative response regardless of NRC. `rc == 0` is the only path
in the gauge loop that does not restore a tile's valid bit — `f.valid &= ~kept` runs before the
read and is restored only on `rc == -3`. One transient busy therefore discarded the tile until
the next successful read.

Measured 2026-11-28: `18:6000` probed alone answered 3 of 3. With one DME DID added to the same
scan it returned `ECU 18 DID 6000 NRC 21`.

NRC `0x21` is busyRepeatRequest, `0x78` is responsePending; both mean the request was understood
and cannot be served yet. `0x25` is noResponseFromSubnetComponent. All three now return `-3`.
Pinned by `test_busy_repeat_request_keeps_the_last_value`; reverting the change makes that test
fail with `mask=0`.

`bootmod3`'s `exchange()` had the same behaviour and reported "could not be confirmed" for a busy
gateway, which is why the exhaust flap stopped responding. It now retries a transient NRC 4 times
at 120 ms.

**This fix did not resolve section 1:** the tiles are blank with the dongle disconnected, when
the gateway is not busy.

---

## 6. Architecture, read from this tree

- **One FBlock registration per process.** `dsi_client.c` holds a single global `g_fb`/`g_inst`
  and filters reports with `match = fb == g_fb && inst == g_inst`. The gauge loop holds `06.F0`
  for the UDS tunnel, so reading the `05.00` ring requires a separate process publishing over
  UDP. This is why section 3's decoders have no caller.
- **No signal slot is free.** `BD_COUNT` is 31; `bd_frame.valid` is a 32-bit `unsigned`;
  `bd_channels_fit_mask[BD_COUNT < 32 ? 1 : -1]` fails the build at 32. Verified by appending a
  signal: `error: size of array 'bd_channels_fit_mask' is negative`.
- **Wire format** is ASCII and versioned: `NBG7 <seq> <demo> <valid> <sent_ms>` then one
  `value age_ms` pair per signal, on UDP port 42860. `bd_parse` accepts `NBG2` (5 fields)
  through `NBG7` (31), so a new plugin reads an old collector; an old plugin rejects an `NBG8`
  packet entirely. Adding a signal requires deploying collector and plugin together.
- **Tile assignments are stored by signal index.** `boost_signals.def` carries the warning, so
  new signals must be appended. The file is unchanged since 2026-11-20 (`d1a32c3`), identical on
  `origin/main` and this branch, so current assignments are intact.
- **The collector only reads assigned signals.** The plugin passes `--signals <mask>` built from
  `signals_[diesel_][i]` over the 9 tiles, and the gauge loop skips anything absent from it.
  `BD_TRANS` is bit 4, so the mask must include 16.
- **Tile hold windows follow the signal's unit.** The 7 `TEMPERATURE` signals hold
  `BD_TEMP_STALE_MS`; ethanol holds 6500 ms; everything else holds `BD_STALE_MS` = 2500 ms.
  `BD_TEMP_STALE_MS` is **branch-dependent and a frequent source of confusion**: upstream has
  always used **3500 ms**, and this branch raised it to **45000 ms** in `e15ff2e`, because oil
  temp moved to a staggered 2-second read and a 3.5-second window cannot survive the gap
  between samples on a channel that slow. Quote the number with its branch or not at all.
  Either limit counts the sample's own age, not just time since receipt: the test is
  `elapsed < limit && age_ms[i] < limit - elapsed`, so a frame that arrives already 2 s old
  expires 2 s sooner. A tile therefore blanks on a slow collector even when packets keep
  arriving.
- **Transport selection.** With `--host` set the collector tries HSFZ first and reaches MOST only
  after `LOOP_FAILS_TO_MOST` = 5 failed attempts, each gated by `DIAGNOSTIC_RETRY_MS` = 300 ms,
  then up to `MOST_OPEN_MS` = 2000 ms to open. A failed MOST open sets `MOST_RETRY_MS` = 30000 ms.
  Once HSFZ has **answered a request** — positive or negative — that process stays on it. Before
  2026-11-29 this latched on the connect instead, which is the section 1 defect. A gateway that
  accepts the socket and answers none of `HSFZ_MUTE_LIMIT` = 5 requests is now written off: the
  collector stops reconnecting to it and opens MOST, and prints
  `transport: HSFZ accepted the connection but answered none of 5 requests; trying MOST`. It also
  prints `transport: HSFZ connected to <host>, not yet answered` on the first connect. If MOST then
  fails to open, the mute count resets so HSFZ is retried during the 30 s MOST back-off. Pinned by
  `test_mute_gateway_reaches_most`, which drives the real loop sequence against a fake gateway that
  accepts every connection and never replies; it fails on the pre-fix code. A cycle is 55 ms while
  the link is down in session mode, so about 64 cycles pass before MOST can appear after connect
  failures. The HSFZ attempt itself is bounded and
  cannot hang: `connect_ipv4` arms a 1-second deadline with
  `ready(fd, POLLOUT, bd_mono_ms() + 1000)`, so a stalled gateway costs about 1 s per attempt,
  not an indefinite block.
- **`--session` does not break a hand-run** under `on -f hu-omap sh -c`. The loop does test
  `getppid() == parent`, and an earlier revision of this file claimed the shell's exit reparents
  the collector and skips the loop. That was refuted on the car 2026-11-29: a run with
  `--transport most --session ... --cycles 60` under exactly that wrapper looped and decoded
  normally. The banner-only runs were the section 1 HSFZ defect, not the parent check.
- **Reply frames carry the target ECU** at `p[4]`, the byte `most_tunnel_build` writes at
  `out[6]`. It is reported and logged, not enforced: every frame captured from this car carries
  `0x12` and every request captured went to `0x12`, so an echo and a constant are
  indistinguishable in the available evidence.
- `0x18` is reachable through the tunnel: `0xF190` returned the VIN 9 of 10, `0x6000` answered
  3 of 3. `0x37` answered `0xF190` 3 of 3. The guard that refused any ECU but `0x12` has been
  removed.
- Other measured constants: `REQ_MAX` 16, `MOST_WAIT_MIN_MS` 2000, `MOST_BUSY_RETRIES` 4,
  `MOST_BUSY_PAUSE_MS` 120, `MOST_GAUGE_RETRY_MS` 250, `LOOP_WATCHDOG_S` 60, `STOP_WATCHDOG_S` 15,
  `SCAN_TEMPS` 4, `DIAGNOSTIC_PORT` 42861.

### The MOST UDS tunnel

FBlock `0x06` instance `0xF0`, RoutineControl `31 01`, routine `0x0F0B`, FktID `0x050`, source
byte `0x63`. Target ECU at `out[6]`, big-endian inner length at `out[7..8]`. Pinned by
`test_most.c` against the frame `63 F0 31 01 0F 0B 12 00 03 22 42 05`.

NRC meanings as used here: `0x21` gateway busy, `0x25` gateway forwarded and the target was
silent, `0x31` the module answered and does not implement the DID, `0x78` response pending.
Return codes: `-1` link lost, `-2` negative response, `-3` kept/busy/refused.

---

## 7. SGBD decoding

**EDIABAS obfuscates its `.prg` string table with a single-byte XOR; the key is `0xF7`.** Found
by testing all 256 keys against `gszfbce.prg` for BMW tokens. `strings` shows only two entries,
which is why these files appear empty. `tools-decode-sgbd.py` implements it; verified against
`gszfbce.prg` (9,509 tokens) and `dme8ff_r.prg` (22,365 tokens).

**This car's DME is `dme8ff_r.prg` at address `0x12`** — the only SGBD carrying `0x4402`,
`0x580F` and `0x581E` all at `0x12`, which is what the car answers. `komb_j29.prg` is the only
J29-specific SGBD in the ISTA set (J29 is the A90), so the DME is served by a generic BMW file.

The catalogue under `sgbd/` is a small subset of the `.prg` contents: 25 entries for `gszfbce`
against the 9,509 tokens decoded from the file. It holds 5,279 distinct DIDs across 67 SGBDs,
5,160 of them on DME variants.

Named but unmeasured, so the scalings are unknown — the catalogue records that BMW wrote one
without recording its value:

- Intake air on the DME beyond `0x580F`/`0x581E`: `0x562A` (bank 2), `0x59D4` (before the
  throttle), `0x578C` (sensor 3 raw), `0x583A` (latched at engine start).
- Gearbox beyond `0x6000`: `STAT_EGS_TEMP_WERT`, `STAT_WANDLERTEMPERATUR_C_WANDLER1..8`,
  `STAT_OEL_TEMP_WERT`, `STAT_IEP_TEMPERATUR_WERT`, and `MOTOROELTEMPERATUR_BUS` /
  `MOTORTEMPERATUR_BUS` — engine values the gearbox receives over the bus rather than measures.

These are in the survey table printing raw bytes only.

ISTA folders on the build machine: `psdzdata` 7.3 G, `Ecu` 1.1 G (the `.prg` files), `SQLiteDBs`
109 G, `ECUFunctions` 580 K. `psdzdata`'s ODX has no G-series mainseries, and `HU_NBTEVO.odx-d`
is a 1.6 K stub. Grepping `Ecu` and `ECUFunctions` for known ring function names returned
nothing: the ring is a MOST FBlock namespace, separate from the diagnostic one, so SGBD does not
name ring functions.

---

## 8. Zestek dongle

8 OBD-II mode 01 PIDs on two FreeRTOS tasks: 30 ms for `0C`, `0D`, `11`; 125 ms for `04`, `05`,
`0B`, `5C`, `0F`. Frames `02 01 <PID> 55 55 55 55 55` to `0x7DF`. 41.3 requests/sec, about 0.7%
bus load. No session, no keepalive, no retry. v1.22 adds an ignition gate on CAN `0x130` bit 2.
Profiles 8 and 12 are CAN-silent. The wheel buttons bypass the dongle entirely (hub → OEM
adapter → car), so removing the dongle does not disable them.

`0x0F` is intake air temperature: the dongle reads it every 125 ms.

---

## 9. Build, deploy, test

`~/id6-a90` on the build machine is an unpacked tarball, not a git clone, and uses the layout
`native/` with `plugin/BoostDeck.xml`. This branch uses `source/native/` with
`manifests/BoostDeck.xml`.

`_install_work/build-a90.sh` extracts a complete tree from `a90track-native.tar.gz` into a fresh
`~/id6-a90track`, builds for QNX and stages the artifacts. It carries the private frameworks, so
it reads nothing from the old tree. `deploy-all.ps1` invokes it **as a file path**: PowerShell
rewrites arguments passed to a native executable such as `wsl.exe` and mangles embedded double
quotes, which produced `find: -c: syntax error`.

```
powershell -ExecutionPolicy Bypass -File "C:\Users\Henry\Documents\ID6_apps_prerelease\_install_work\deploy-all.ps1"
```

Restart iDrive afterwards: the `.so` is mapped at HMI startup, so without a restart the previous
build stays live.

`deploy.ps1` pushes only the collector. `gauge_core.c` is linked into `libBoostDeck.so` as well,
so use `deploy-all.ps1`.

`BoostDeck_ALL_Images.zip` is generated and holds 968 images. `make_captions.py` renders the
caption PNGs into `plugin/captions/`, and `update_images` now packages them; before that the
manifest referenced imageIds `564xx`/`565xx` the generated archive did not contain. The archive
it replaced also lacked `56999`, `57000` and the `57001+` dial faces the plugin writes in
circular mode.

Caption models `370–378` are `imageIdModel`, matching the `bmw::ImageID` the plugin writes. The
generator reads `kCaptionFirst`, `kCaptionVerticalFirst` and `kVerticalSlot` from
`boost_deck.cpp` rather than restating them.

**The collector's stderr goes to `/fs/ram5/boostdeck-collector.log` on the OMAP**, truncated at
each launch, in RAM so it is lost on restart and never touches flash. Before 2026-11-29 it went
to `/dev/null` and no run under the plugin had ever been readable. Read it with
`on -f hu-omap cat /fs/ram5/boostdeck-collector.log`. The host build falls back to `/dev/null`
because the path does not exist there.

The freshness behaviour alone can be checked without the full suite:
`make -C source/native build/test-core` then `./source/native/build/test-core`. The RPM fixture
carries 100 ms of age before receipt and checks both sides of the expiry boundary, which is the
case the age-inclusion rule above gets wrong if it regresses.

`make test` exits 0: 33 + 28 + 27 C tests, captions, CDS probe, and 40 in `test_did_scan.py` and
`test_survey.py`, two suites that were not in the target until 2026-11-28.

MOST-path tests cannot run concurrently with anything binding `DIAGNOSTIC_PORT` 42861. Under
contention a pristine `HEAD` shows the same 13 `test-diag-link` failures and 26 transport
failures, so such failures are environmental. Killed runs leave `boost-deck` processes holding
the lease.

---

## 10. Head unit access

Vehicle: 2020 Toyota GR Supra (A90), B58 Gen 1, Bootmod3 CustomROM, NBT Evo ID6 split node.

| What | Where |
|---|---|
| Head unit, OBD/ENET side (`dm0`) | `169.254.199.99`, MAC `38:0b:3c:db:85:94` |
| Head unit, Ethernet backbone (`vlan73`) | `160.48.199.99/25` |
| Head unit to HMI node (`vej50`, QNX Qnet) | `160.48.199.253/30`, peer `hu-omap` at `.254` |
| HSFZ diagnostic gateway | `169.254.34.18` TCP 6801 on the OBD side, `160.48.199.16` on vlan73, same MAC `f8:55:cd:03:67:6c` |
| Other nodes on vlan73 | `.6 .64 .93 .96 .97 .115 .119` |

`.119` is a separate node, not the head unit. An earlier revision of these notes had that
wrong.

The DSI client registers as device `0x2061`/`0x2076`; the tunnel target is device `0x1002`.

**Display: 1280 x 480**, read 2026-11-29 from
`on -f hu-omap /opt/sys/bin/LayerManagerControl get screen 0`, which reports screen 0 with
`resolution: x=1280, y=480` and a hardware layer count of 0.

**Firmware pair: `NBTevo_X20511I`, confirmed 2026-11-28.** The two framework libraries read off
this unit hash to

| library | bytes | SHA-256 |
|---|---|---|
| `libAppFramework.A.so` | 51,612 | `86afbba9f4b91b6b20c0765bcef1d4f1798ee8cf6bcff7f6765d8fa9e9d6ea2f` |
| `libCoreFramework.A.so` | 95,456 | `3130e897b9809347783f107010c85eb66a8cb348b33d6525fc11a482932b2f32` |

Both match the audited X20511I pair in `COMPATIBILITY.md` byte for byte, and X20511I is an
approved entry in `installer-profiles.json`, so this car matches an approved profile. Its
`libm.so.2`, `libsocket.so.3` and `libstdc++.so.6` are also recorded as byte-identical across
the X20511I group. The libraries themselves are kept at
`_install_work/libAppFramework.A.so` and `libCoreFramework.A.so` on the build machine, which is
what made this checkable without touching the car.

**ENET and the dongle can be fitted together.** A passive OBD splitter carrying pins 3, 11,
12, 13 and the pin-8 activation line brought the link up at 100 Mbps with the dongle fitted,
and SSH worked normally. The pins are disjoint: BMW puts ENET on 3/11/12/13 with 8 as
activation, an OBD dongle uses CAN on 6 and 14, so only ground and +12 V are shared. This is
what makes it possible to hold a shell while the contended state is in effect. An MHD adapter
and the Zestek cannot share a splitter: both are CAN testers on 6 and 14.

Two traps when the link looks dead:

- **Bind the source address.** Four interfaces on the laptop claimed `169.254.0.0/16`, and an
  unbound `ping` left via the WSL vEthernet and answered `Destination host unreachable` from
  `172.31.112.1`. Use `ping -S <addr>` and `ssh -b <addr>`; without `-b` the connection timed
  out rather than failing outright. `Get-NetIPAddress` shows which interfaces hold link-local
  addresses, and `Test-NetConnection` reporting `TcpTestSucceeded: True` with a `SourceAddress`
  is how the right bind address was found.
- **`dm0` is firewalled.** `/etc/pf_OBD_dm0.conf` blocks everything on the OBD interface
  except 22, 23, 80, 81, 851, 3804, 6801, 6811, 8000, SMB and DHCP, plus ICMP. UDP 13400 is
  not in that list, so a DoIP vehicle-identification probe gets no answer whatever the car's
  state — the silence means nothing. SOME/IP's ports are not open there either, so the
  backbone is reachable only from the unit itself.

SSH needs the legacy algorithms this image offers:

```
ssh -b 169.254.215.205 \
    -o HostKeyAlgorithms=+ssh-rsa \
    -o KexAlgorithms=+diffie-hellman-group14-sha1,diffie-hellman-group1-sha1 \
    -o Ciphers=+aes128-cbc,aes256-cbc,3des-cbc \
    -o MACs=+hmac-sha1,hmac-sha1-96 \
    root@169.254.199.99
```

The image is stripped. What is missing, and what to use instead:

| Missing | Use instead |
|---|---|
| `scp` | `cmd /c 'ssh <opts> root@HU "cat>/net/hu-omap/PATH" < C:\local'`. Use `cmd`, not PowerShell, which re-encodes bytes on a pipe and corrupts the file |
| `nohup` | `( trap '' HUP; CMD ) > /dev/shmem/log 2>&1 &` |
| `head` | `sed -n '1,20p'` |
| `chmod` on Jacinto | `on -f hu-omap chmod ...`; OMAP has `/bin/{cat,chmod,ls,mkdir,mv,sh}`. Same for `mv` and `mkdir` |
| Writable `/tmp` | `/dev/shmem` on Jacinto, `/fs/ram5` on OMAP — both RAM, nothing survives a restart |
| `env` on OMAP | there is none. `on -f hu-omap env -i VAR=x prog` fails with `on: No such file or directory (env)`. Set the variable inside the shell instead: `on -f hu-omap sh -c "VAR=x prog ..."` |

Cross-node commands run as `on -f hu-omap <cmd>`. `/dev/shmem` is per-node. The plugin
directory `/var/opt/hmi/data/ID5/Plugins` lives on the OMAP; on a split-node unit stage there
over the OMAP's own address or over the Qnet write path from the Jacinto, where `/var`
resolves under `/net/hu-omap/fs/sda1/...`. The Jacinto's filesystem is not the HMI. On the
Jacinto `/opt/hmi/ID5/lib` and `/opt/sys/etc` are empty or absent; read the HMI side
read-only over Qnet under `/net/hu-omap/fs/sda0/repository/istep/opt/hmi/ID5/lib` or
`/net/hu-omap/fs/sda0/opt/hmi/ID5/lib`.

Verify an install by hashing the files on the head unit and comparing the concatenated digest
against the build host, rather than trusting the copy. `cp -rf out merged-out` nests a
directory when the target already exists, which leaves a stale build at the obvious path.

## 11. Other confirmed car behaviour

**Exhaust flap.** Routine `0x60FD` takes a position argument, sent to ECU `0x12`. The 340i
open value `0x14FE` was acknowledged but the valve did not move. `0x03E8` moved it and held;
closed is `0x2328`. Command bytes are `2f 60 fd 03 03 E8` open and `2f 60 fd 03 23 28`
closed.

**Fault codes.** A clear that returns NRC `0x22` conditionsNotCorrect means the engine is
running. The message reads "ignition on, engine off", and ignition alone is not enough: retry
with the engine off, or with the dongle out.

**Head-up display: dead end on this car.** No `82`/`00` HUDTerminal answered on the ring, so
there is no HUD target to write to. The SOME/IP Ethernet cluster is reachable — service
`0xB006` BMW.IC.Guidance, instance `0xC8`, at `160.48.199.96:30502` on vlan73 — but nothing
there drives the HUD.

**Tunnel-level refusals are invisible in the collector's NRC lines.** The collector prints
`NRC` only for an inner `7F 22 xx`. A tunnel-level `7F 31 xx` does not appear as an NRC line,
so grep the raw `7f 31` frames. In one sample 48 of 58 refusals were `7F 31 21`
busyRepeatRequest rather than `7F 31 31`; one log held 121 tunnel-level `7F 31 xx` rejections.

**Earlier dongle measurement, before the fix in section 5.** With all nine DIDs on the DME,
read throughput fell from about 8/s to 0.04/s and all eight gauges went to dashes. The few
reads that landed clustered at the top of the scan, because a failed read ended the scan and
the DIDs below the first failure were never attempted. Widening the staleness window did
nothing: a window keeps an old value and cannot manufacture a first one.

**Services this gateway refuses, so do not build on them:** `0x2C` dynamically-defined DIDs
and `0x23` read-by-address both came back refused.

## 12. Where the work lives

**The fork is `https://github.com/Hyuria/a90_supra_id6`** — public, a fork of
`inotbarnacle/id6_apps_prerelease`. Changes go there; git bundles are no longer the delivery
path. Its branches as of 2026-11-29: `main` at `9ded391` and `a90-development` at `8a0f43c`.

**`a90-track` is on the fork, tip `40dcdcf`**, pushed 2026-11-29. It is the branch carrying this
car's work; `main` and `a90-development` were not touched.

A Claude session reads the fork anonymously — `git ls-remote` and `git fetch` over HTTPS work
with no credential. Pushing needs the repository in that session's authorized set: until it is
added, the git proxy declines to supply a credential and the push returns 403, and once added,
a normal `git push` works. A full local clone pushes cleanly; the shallow clone the tooling
suggests can be rejected as too large, so push from a full checkout.

**On the build machine (`zepherus`, Windows):**

- `C:\Users\Henry\Documents\ID6_apps_prerelease` is the working git repo — source under
  `source/native/src/`, plus `_install_work` with the deploy scripts and the head-unit
  restore points.
- `C:\Users\Henry\id6-a90` held nothing but two empty directories and has been removed. The
  WSL trees (`~/id6-a90`, `~/id6-a90track`) are build scratch and are not reachable from a
  Claude session; `build-a90.sh` recreates `~/id6-a90track` from a tarball on each run, so
  nothing there is worth preserving.
- **`_install_work/*.base` and `BoostDeck_ALL_Images.official-189855.zip` are not copies of the
  official package and cannot be rebuilt.** `BoostDeck.xml.base` is 9,294 bytes against 66,546
  in `packages/dashboard.zip`, `libBoostDeck.so.base` is 31,909 against 92,261, and the
  "official" image archive is 189,855 against 433,188. They came off this head unit and are the
  only copy. The same goes for `_install_work/restore/` and `id5-plugins-restore.tar`. Never
  delete these as "old builds".
- **`device_commit_files` silently fails to overwrite an existing file.** It returns
  `{"written":[...]}` while the bytes on disk stay unchanged; only the mtime moves. Seen twice,
  on a tarball and on a git bundle. Always write to a new filename, then verify by hashing the
  file on the device and comparing — the reported success means nothing.

**Two divergent A90 lines exist on the fork, and `a90-development` is the shallower one.** It sits on
upstream v0.7.19 and carries exactly one A90 commit, `8a0f43c`, which cherry-picks this branch's
`bd_is_fresh` rewrite verbatim and adds a `test-core` fixture plus `source/docs/A90-SUPRA.md`.
It does **not** carry:

| missing from `a90-development` | why it matters |
|---|---|
| `df6b148` busyRepeatRequest as retryable | the root-cause fix. Without it one transient NRC `0x21` still discards a tile, which is the blank-gauge symptom in section 5 |
| the `0x18`/`0x6000` transmission read and the `ecus[]` table | without it transmission temp still comes from the DME, which the dongle saturates (section 4) |
| `alt_dids[]` rotation | no intake-air fallback to `0x580F` |
| `7dff9c5` caption packaging | the generated archive lacks every caption id |
| `7d0d13f`, `50e664c` the consolidated findings and the framework pair | — |

It also keeps upstream's `BD_TEMP_STALE_MS = 3500` while taking the unit-based `bd_is_fresh`, so
temperature tiles there expire 3.5 seconds after the sample was taken. Combined with the missing
busy fix, that branch will still blank tiles under contention.

`A90-SUPRA.md` on that branch was a second knowledge base covering the same ground as this
file, and its statement that temperatures use "the upstream 3.5-second limit" is right for that
branch and wrong for this one. **It has been collapsed into this file and should be deleted when
the branches unify.** Everything in it that was not already here is now recorded: the
age-inclusion rule and the `test-core` reproduce command, both in the sections above. Its
account of the blank gauges is superseded by section 1 — the collector never runs, so the CDS
fallback was not masking a diagnostic fault, it was the only thing left working. The RPM age
fixture from `8a0f43c` is worth keeping and should be carried over with the merge.

## 13. Not confirmed

Everything above is measured or read from source. These are not, and are listed separately so
they are not mistaken for findings.

**Section 1's 2026-11-28 cause is identified but its last link is unobserved** — that the HSFZ
gateway accepts the TCP connection. The fixed build reports both the connect and the mute
write-off, and routes the collector's stderr to `/fs/ram5/boostdeck-collector.log` instead of
`/dev/null`, so the first run under the plugin settles it: read that file after opening
BoostDeck. Expect either the two `transport: HSFZ` lines followed by `transport: MOST`, which
confirms the account in section 1, or something else, which refutes it.

`transport.txt` set to `most` bypasses HSFZ entirely (`--transport most` sets `host = 0` in both
`boost_deck_worker.c` and `diag_link_init`) and is a valid workaround independent of the fix.

**Open questions with a known way to settle them:**

- Whether the reply frame's `p[4]` echoes the requested ECU or is a constant `0x12`. Capture a
  reply to an `0x18` request. Until then the check stays reporting-only.
- Whether any unprobed `05.00` function carries intake air or transmission temperature.
  Neither appears among the 230 named functions, and CDS has neither. Of its 534 properties
  the `engine` domain is 8 names — `consumption`, `info`, `RPMSpeed`, `status`, `temperature`,
  `torque`, `rangeCalc`, `electricVehicleMode` — and the only other temperatures are tyre
  temperatures, `sensors.temperatureExterior` (ambient, not post-intercooler),
  `sensors.temperatureInterior` and `climate.ACSystemTemperatures`.
  Method: read a known-good reference and the candidate in one window and compare **raw bytes**,
  then change the quantity and confirm the candidate tracks it.
- `C7B`'s field count and scale: needs a logged WOT pull.
- Whether a repeated `--scan 05.00` returns a stable list, which is what the count above needs.
- The firmware code string in `/opt/sys/etc/nbt_version.txt` is unread. `COMPATIBILITY.md`
  states the label can differ while the framework pair matches, and it is the pair that governs,
  so this is a label rather than a gate. The pair and the display geometry are both confirmed in
  section 10.
- `CD1`'s per-bit unit. The zero point, sign and direction are measured; the 0.5 Nm/bit scale
  is carried from CAN `0x0A5` and unchecked here, so any Nm figure derived from it could be
  wrong by a constant factor. Settled by comparing one raw reading against a known torque.

**Ruled out by measurement, so not worth re-deriving:**

- `0x2A` ReadDataByPeriodicIdentifier as a push channel — no return path through this tunnel;
  `6A` carries no echo and the periodic frames begin with the periodicDID, which `h_report`
  drops.
- `F4xx` DIDs on this DME — `nrc=31`.
- Passive CAN reading from the head unit for the missing signals.
- HSFZ as the cause of section 1 — the symptom persists while driving without ENET, which forces
  MOST.
- Signal reordering as the cause of blank tiles — `boost_signals.def` unchanged since 2026-11-20.
- The exhaust flap fix being reverted — `FLAP_OPEN_VALUE` is `0x03E8` in this branch, the command
  bytes are `2f 60 fd 03 03 E8` open and `2f 60 fd 03 23 28` closed, and `Bootmod3Suite.xml` is
  byte-identical at 4,945 bytes.
- `test_temperatures_survive_sustained_contention` as a transport fault — it was the test fake's
  `FAKE_MAX_REQS` cap of 1024, after which `DSIClientSendRequest` returned `-1` and the DSI client
  reported `MOST_CLOSED`. The gauge loop never calls `diag_link_reopen`; its only caller is
  `scan_recover`, used by `--survey`, `--ecu-scan` and `--did-scan`.
