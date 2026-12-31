# A90 / NBT Evo engineering knowledge base

This is the project's shared engineering reference and **the only knowledge base**. The canonical
copy is `source/docs/A90-NBTEVO.md` on `a90-track`; the copy at the root of the Windows checkout is
its mirror and may briefly carry an agent's edits awaiting integration. `AGENT-LOG.md` records
coordination and handoffs.

**How this file is maintained (Henry's standing rule, 2026-11-29).** Every new finding lands here.
A finding that contradicts something already written replaces it in place — the wrong statement
is corrected or deleted, never left standing beside the right one. A finding that extends existing
knowledge is folded into the section that already covers it. Nothing stale stays: if a value is
version- or branch-dependent, it says which. Every statement is measured on this car, read from
this tree's source, or computed from data in `docs/`; anything not confirmed is marked as such
(owner report, hypothesis, inference) where it appears. The point is that nothing here has to be
rediscovered.

Apply findings to their documented build, profile and test conditions. Source references are
for `a90-track` unless a revision is named. Retain dated observations whose conditions explain
the outcome.

---

## 1. The open problem

**Owner drive observation, 2026-12-01.** With the hub initially attached, oil and coolant
were visible and other BoostDeck values flickered. Henry detached the wheel hub at a stop.
He reports all fields returned about 5–10 s later. He reattached the hub and reported that
all fields remained populated and updated for the remaining 5–10 minutes of the ride.
No physical OBD dongle removal or app restart was reported. No synchronized packet or
collector capture accompanies the report. The reported persistence exceeds the documented
45 s temperature hold, and the owner saw values update. This supports testing recovery that
persists after reattachment. It does not identify what changed or establish that a hub
cycle always restores access.

For a parked repeat, keep BoostDeck open and the OBD dongle inserted. Collect loopback
`NBG7` frames and collector PID/transport/log before detaching, while detached, and after
reattaching and leaving the display open for several minutes. Record the transition times.
Compare new sample timestamps per signal, including IAT and EGS oil, against the hub state
and any collector restart or ECU park/recovery. A hub/dongle transition, a gateway state
change, and a collector state change remain candidate explanations.

**Design goal: BoostDeck should work with the Zestek wheel hub attached to its quick-release
base and the Zestek OBD dongle plugged in.** Henry usually leaves the hub attached. Record hub
attachment and dongle insertion separately when testing (section 8). Henry's stated preference
(2026-11-29 ~18:53): he prefers to drive with the Zestek connected but can disconnect it while
driving, so running without it remains a valid fallback and test condition; a result that holds
only without it does not meet the goal.

**Drive report, 2026-11-29 ~18:50, build `4a2e7c9`, Zestek connected** (Henry; a symptom report,
not instrumented; after a long break, so the head unit had restarted since 14:20). IAT and Trans
temp showed for about 2–3 minutes and then disappeared. IAT and the other non-CDS tiles then
flickered with occasional values. Trans temp never came back during the drive.

- **The DME is answering tunnel requests again**, at least intermittently — the flickering
  DME-sourced tiles need decoded reads. The DME silence measured 13:48–14:20, which survived an
  ignition cycle, has cleared. Its cause is still unknown.
- **Why Trans temp did not come back is not established.** Two mechanisms fit, both visible in
  the collector log, neither yet observed:
  (a) **Per-ECU parking penalising the gearbox.** With the Zestek connected the gateway mostly
  answers `7F 31 21` busy (128 of 157 replies in the 13:48 trace). A DME that answers now and then
  is never parked and keeps the gateway busy; gearbox requests landing in busy windows return
  `-3`, three in a row park `0x18` for 10 s, and each probe is likely to land in another busy
  window, so trans gets no fresh read and the tile expires after its 45 s hold. A tunnel-level busy
  does not identify which ECU was at fault, so counting it toward parking the gearbox would be a
  design flaw if confirmed. Log signature: `ECU 18 parked`.
  (b) **The EGS refusing `0x6000` while driving** — a conditions-dependent DID, consistent with
  "fine for the first minutes, then gone". Log signature: `ECU 18 DID 6000 NRC xx`.
- **The collector log is lost on every head-unit restart**: it lives in RAM at `/fs/ram5`. Henry
  was asked to copy it to flash at his next stop, before shutting off:
  `on -f hu-omap sh -c "cat /fs/ram5/boostdeck-collector.log > $B/collector-drive.log"`. A
  persistent, size-capped log is a candidate change.

**Earlier state, 2026-11-29 ~14:15, build `4a2e7c9` installed.** After `deploy-all.ps1` and a full
ignition cycle (engine off, car asleep, restart; the head unit rebooted), steering wheel and
Zestek unplugged, `transport.txt` absent (`auto`): **Oil temp, Trans temp and Coolant show values;
the other six tiles show `--`** — as first seen after the restart. By 14:20 the Trans temp value
was gone again (see the open item in section 13; it is not settled whether that is a defect or the
collector's restart window). Trans temp comes from the gearbox (`18:6000`); oil temp and coolant
come from the CDS fallback, because the DME DIDs are parked. The six dashed tiles are
all DME-sourced, and **the DME does not answer through the diagnostic tunnel at all** (below).
Everything from here down to that result is the history of how the two collector faults were
found and fixed.

**Initial symptom, 2026-11-28.** Every DID-backed tile showed `--`, while oil and coolant
showed values. The symptom persisted across engine and iDrive restarts and was reported in
both Zestek conditions. The original labels do not establish both hardware states (section 8).

Oil temp and coolant are the only two tiles fed by CDS, the in-process push API on
`bmw::PluginApp`; they do not cross the diagnostic gateway. So the failing set is exactly "reads
that go through the gateway", not a particular pair of signals.

**CDS-only trial, 2026-11-29.** With BoostDeck open, `pidin ar` showed no collector at the
sample time. The installed library identity below explains that observation.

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
any request that gets no reply, and every reconnect that succeeds resets `hsfz_fails` to 0. So
whenever HSFZ requests go unanswered after a successful connect, the collector stays on HSFZ for
the life of the process: no read ever decodes, MOST is never tried, and every DID tile dashes while the CDS
tiles keep working.

Evidence, on the car 2026-11-29, same collector binary (85,933 bytes):
- `--host 169.254.34.18 --transport auto --signals 255 --trace --cycles 200` printed the banner
  and nothing else — no decoded read, no `NRC` line, no `[dsi]` line.
- `--transport most --signals 255 --trace --cycles 60` printed `[dsi] connected`,
  `[dsi] target up, device 0x1002`, `transport: MOST`, and decoded reads, among them
  `ecu=12 did=4402 payload=00D1 decoded=108.75`.

The first run supplied a host and selected auto; the second selected MOST. The logs show
successful reads only in the latter. The old client did not log the successful HSFZ connect
or expose all HSFZ control words and outer refusals. The missing `NRC` lines cannot establish
whether a gateway response arrived.

**Confirmed and fixed on the car, 2026-11-29 ~13:41, Zestek connected.** With `58cd926` deployed
(tarball sha256 `20822b10…`, iDrive restarted) and the per-app `transport.txt` moved aside, the
plugin launched `boostdeck-collector-qnx --host 169.254.34.18 --transport auto --session
--signals 511 --ethanol`, and `/fs/ram5/boostdeck-collector.log` read, verbatim:

```
READ ONLY / HSFZ: 2016 340i candidate profile; validate against ISTA/logger.
transport: HSFZ connected to 169.254.34.18, not yet answered
transport: HSFZ accepted the connection but answered none of 5 requests; trying MOST
transport: MOST
```

That observes the link the old code could not report: the HSFZ connection to `169.254.34.18:6801`
succeeded and five requests drew no reply. **Which component was silent was not distinguished.**
The DME was itself silent through the MOST tunnel during this same afternoon window (below), and
the temps-first scan order puts a DME DID first in 3 of 4 scans (`temps_first = {3,4,5,8,…}`
rotating over the first `SCAN_TEMPS` = 4: `0x4402` DME, `0x581E` DME, `0x6000` gearbox,
`0x4300` DME). On 2026-11-29 evening HSFZ answered both ECUs (section 1, "Evening"). So "the
gateway answers nothing" is not a property of the gateway; the defect (latching on connect) and
its fix stand regardless. The fixed `auto` path then falls
through to MOST, and the **Trans temp tile showed a value** in the same run — the first tile
value from the collector path with this build, so the gearbox read `0x18`/`0x6000` reaches the
screen end to end (collector → UDP → plugin → tile). No numeric reading was recorded.

**The Trans temp value then disappeared after a few seconds** (same run, 13:41). The plugin's
collector did not restart — `pidin` still showed pid 700491 and the log was unchanged, with no
`NRC` lines. Why it blanked is not established: a read that returns `-3` keeps a temperature for
45 s on this branch (section 6), so a few seconds is unexplained. Open item.

**What reaches the DME through the tunnel now — measured 2026-11-29 13:48–13:56, engine running
all day, the plugin's collector stopped** (`pidin ar` showed no collector, Bootmod3, EngineCodes
or survey worker, only `devb-ram` and `qnxcommd`). Hand-runs of 45 s each:

| run | Zestek | lines | decoded | `7F 31 21` | `7F 31 25` | `7F 31 78` |
|---|---|---|---|---|---|---|
| `--transport most --signals 511 --ethanol --trace` | connected | 165 | 0 | 128 | 14 | 15 |
| same | unplugged | 185 | 0 | 148 | 14 | 15 |
| `--transport most --session --signals 255 --trace` (the 13:01 arguments) | unplugged | — | 0 | — | — | — |

The first run held 157 tunnel replies and no positive reply at all. The 15 `78` responsePending
replies were never followed by a reply, and the `25`/`78` counts were identical across the two
runs. The 13:01 run with these same arguments decoded `5889`, `4402` and `4201` **with** the
Zestek reported connected; at 13:54 it decoded nothing in the condition logged as unplugged.
Identical arguments produced different outcomes. The comparison did not isolate hub attachment,
dongle insertion or vehicle state.

Isolation probes, Zestek unplugged:

| probe | path | result |
|---|---|---|
| `--mfn 05.00.CB8.1` | MOST, not the diagnostic tunnel | 3 Status reports `9a9f` → coolant 106 °C, oil 111 °C |
| `--probe 18:6000:5` | tunnel, gearbox | 5 of 5, 41–50 ms, raw `0x62` → 58 °C |
| `--probe 12:4402:5` | tunnel, DME | 0 of 5, all `rc=-3`, alternating ~2059–2386 ms and ~680 ms |

The CB8 service and the gearbox diagnostic route answered in this window. **The DME oil
read gave no positive response in the isolated test.** The ~2 s failures match the no-reply path
(`MOST_WAIT_MIN_MS` = 2000); the ~680 ms ones are busy retries exhausted (4 × 120 ms plus the
requests). The cause is unknown (section 13).

**Why a full scan decodes nothing while the gearbox answers alone — measured 2026-11-29, fixed in
the next build.** With the DME DIDs removed from the loop (`--signals 16 --trace`, 30 s, Zestek
out), the gearbox decoded 16 times, one read every ~2 s, payload `63`→`64`, 59→60 °C. With them in,
it decoded none. So an unanswering DME starves every other ECU in the scan. Two mechanisms in the
source both point that way, and the measurement does not separate them: the busy back-off in
`most_request_link` is one per link, not per ECU (`busy_streak` / `busy_quiet_until` in
`struct diag_link`); and refused DIDs were only deferred one at a time (`failed_until`, 2 s), so
with seven DME DIDs plus the OBD fallbacks the DME was re-asked almost continuously, and a request
still outstanding at the gateway gets the next tunnel request refused as busy — consistent with
157 tunnel replies, every one a refusal.

The fix parks an ECU, not a DID: after `ECU_FAIL_LIMIT` = 3 unanswered reads (`-3`) in a row, all
of that ECU's DIDs and OBD PIDs are skipped for `ECU_PARK_MS` = 10000 ms; the next read after that
is a probe that un-parks or re-parks it. A reply of any kind, including an NRC that means
"unavailable", proves the module reachable and resets the count. The collector logs
`ECU 12 parked: 3 reads in a row went unanswered; retrying every 10000 ms` and
`ECU 12 answering again`. Pinned by `test_dead_dme_does_not_starve_the_gearbox`, which fails on
the pre-fix code — there the collector cannot finish 120 cycles within the harness limit, because
it keeps re-asking the dead DME. Same build: `read_pid` now treats NRC `21` / `25` / `78` as
retryable like `read_did`; it returned `0` for every NRC, which blanked an OBD-sourced tile on one
transient busy. **Refined in `e650663`:** in `4a2e7c9` "unanswered" included busy refusals, which
parked the gearbox on the car (19:09, below). Busy is now a separate code (`-4`) that parking
ignores, and the dead-DME fake now answers NRC `0x25` (unanswered) rather than `0x21`.

**The isolated DME oil read still failed at ~14:04.** The record describes “Zestek out” and
the steering wheel disconnected. Physical removal of the OBD dongle is unconfirmed.
`--probe 12:4402:5` returned no positive result in five attempts with the same timing
(~2.06 s, 0.68 s, ~2.38 s, 0.68 s, ~2.38 s). Henry reports no MHD or bm3 adapter and no logging
app connected, and that the
aftermarket wheel hub only simulates the airbag resistance — so the diag_link.c comment claiming
the hub "polls the DME continuously" is unsupported and should not be relied on.

**After a full ignition cycle, Zestek and wheel unplugged — 2026-11-29 ~14:15, build `4a2e7c9`.**
`/fs/ram5/boostdeck-collector.log`, verbatim:

```
READ ONLY / HSFZ: 2016 340i candidate profile; validate against ISTA/logger.
transport: HSFZ connected to 169.254.34.18, not yet answered
transport: HSFZ accepted the connection but answered none of 5 requests; trying MOST
transport: MOST
ECU 12 parked: 3 reads in a row went unanswered; retrying every 10000 ms
```

- **Five HSFZ requests drew no reply without the Zestek too**, after a full power cycle, and the
  collector fell through to MOST. As above, the silent component was not identified, and the DME
  was silent through the tunnel at the time; on the evening of the same day HSFZ answered
  (section 1, "Evening"). The 2026-11-28 defect does not depend on the dongle.
- **Per-ECU parking engages on the car**: the DME is parked after 3 unanswered reads, and Trans
  temp showed a value after the restart. **Parking did not settle the tile blanking**: by 14:20
  the Trans temp value was gone again. Between the tile showing and that report, Henry left the
  BoostDeck screen to run hand probes, which makes the plugin SIGTERM its collector and — per
  `gaugeVisibility(false)` in `boost_deck.cpp` — clear its frame and reset `received_`. On
  re-entering, the collector restarts: about 5 s of unanswered HSFZ requests (`transport.txt.off`),
  then up to about 7 s of unanswered DME reads before parking, before the gearbox read is due. So
  the "gone" observation may be that restart window rather than a blanking defect. The two were
  not distinguished before the session ended (section 13).
- **The DME identity read also failed in this post-cycle window.** `--probe 12:F190:3` went 0 of 3
  with the same signature as the data reads (~2064 ms, 680 ms, ~2400 ms: an unanswered request,
  then busy while the gateway waits on it). The gearbox stays reachable through the same tunnel.
  The wheel was reported detached. No MHD or bm3 adapter or logging app was reported.
- A `pidin ar` sample every 2 s for 20 s showed no `bootmod3-qnx`, `engine-codes-qnx`, exhaust or
  other transient worker process. **Correction (2026-11-29 ~20:01):** this does not clear the
  Bootmod3Suite and EngineCodes **plugins**. They run in-process inside the HMI and are invisible to
  `pidin`; only their spawned workers would show. The ~13:35 deploy replaced both plugins, and the
  DME went silent after it — a correlation only. The plugin test is in section 13.

**Afternoon deployment correlation.** The last positive DME reads before the afternoon failures
were at 13:01 (3 of
~55 tunnel replies, Zestek in), to a hand-run of the 2026-11-28 collector binary (85,933 bytes)
while the native candidate plugin was installed. The subsequent afternoon reads used the
`58cd926` / `4a2e7c9` collector, after the ~13:35 `deploy-all.ps1` run that also replaced the
Bootmod3Suite and EngineCodes plugins and workers. The source changes between those collectors do
not touch the MOST request path for `0x12` versus `0x18`: `58cd926` changes the HSFZ fallback and
stderr routing, and `4a2e7c9` adds parking, which only reduces DME requests. So the timing is
noted as a correlation. Positive DME reads were reported again at 19:03.

**The CDS-only candidate also blanks its two working tiles, measured.** It expires an unchanged
value after 10 s, and on this car the CDS change intervals exceed that routinely: coolant
changed at 35.000 s and 46.297 s apart, oil at 59.997 s and 71.990 s apart. A 35-second coolant
interval yields 25 s of blank tile. Change frequency is therefore not a usable freshness
criterion, which is a property of the car's CDS cadence rather than of the implementation.

Confirmed about it:

- The plugin runs and renders — the CDS values prove it.
- The collector's arguments are well-formed. `gateway-ip.txt` holds `169.254.34.18`, which is
  the gateway. An absent `transport.txt` is harmless: `DiagnosticTransport` seeds `mode_` with
  `"auto"` and only overwrites it when a settings file reads, so `mode()` cannot return null and
  the argv cannot be truncated by it. Do not chase the missing file. State on the unit at
  2026-11-29 ~13:41: the per-app file is moved to `transport.txt.off` (absent), so the plugin runs
  `auto`.
- The collector binary works. Run from a shell with the plugin's own arguments it reaches MOST
  and reads correctly: `transport: MOST`, then
  `RAW ecu=18 did=6000 payload=74 decoded=76.000000`. 2026-11-28.
- The collector's stderr is readable under the plugin from `58cd926` onward: it goes to
  `/fs/ram5/boostdeck-collector.log` (section 9), confirmed working on the unit 2026-11-29. Before
  that build it went to `/dev/null` and no run under the plugin had ever been observed.
- The plugin's actual collector argv, observed with `pidin ar`: `--host 169.254.34.18 --transport
  <auto|most> --session --signals 511 --ethanol`. The mask includes the ethanol bit (bit 8).
- The plugin relaunches a collector that exits while the gauges are visible (`reapCollector`
  clears `collector_`, `startVisibleCollector` runs again; `boost_deck.cpp:286-293`, `408-424`),
  and each launch re-reads `transport.txt`. Observed: killing the running collector with
  BoostDeck on screen produced a new pid within 20 s carrying the new transport. So
  `on -f hu-omap sh -c 'kill <pid>'` makes a changed `transport.txt` take effect without an iDrive
  restart.
- The collector is spawned with one environment variable:
  `LD_LIBRARY_PATH=/lib:/usr/lib:/boot/lib:/opt/sys/lib`. The comment in `launch()` states
  `/opt/sys/lib` holds the DSI libraries the MOST fallback opens.

---


**Evening, 2026-11-29 (~18:58–19:03), build `4a2e7c9`, engine running, HSFZ answering.** After
ignition the plugin's collector (pid 659534, argv `--host 169.254.34.18 --transport auto
--session --signals 1023 --ethanol` — the mask is now 1023, was 511, so a tile selection changed)
stayed on HSFZ for minutes: `/fs/ram5/boostdeck-collector.log` held only the banner and
`transport: HSFZ connected to 169.254.34.18, not yet answered` — no `trying MOST`, no `NRC`
line, no park line. Trans temp never showed from ignition onward, parked or driving. The log of
the earlier 18:50 drive was lost: the head unit had restarted (the log is in RAM).

Hand probes over HSFZ, BoostDeck closed (no plugin collector):
- `--host 169.254.34.18 --transport hsfz --probe 18:6000:3`: 1 of 3 ok in 4 ms, raw `6e` → 70 °C;
  then twice `refused nrc=21 (the module answered)` in 3–4 ms.
- `--probe 12:4402:3` over HSFZ: 2 of 3 ok in 16–22 ms, raw `00d1` → 108.75 °C; third
  `fail 302 ms rc=-1 (link lost)`.

**So HSFZ answers this evening, for both the gearbox and the DME**, and the gearbox answers in
about 4 ms over HSFZ against about 45 ms over MOST. Reachability and latency differ per route,
while the transport is chosen once per collector.

**Hypothesis for the stuck-on-HSFZ collector, read from source, not yet confirmed on the car.**
On HSFZ an unanswered request returns `-1`: `diag_hsfz_exchange` returns `-1` when `transfer()`
misses its deadline (`read_did` passes 500 ms; the probe showed `rc=-1` at 302 ms). The gauge loop
treats `rc < 0` as a lost link — `diag_link_drop` and `break`, abandoning the rest of the scan
(`boost_deck_worker.c` DID loop at `if (rc < 0)`, and the same in the OBD loop). Once any reply
arrives `hsfz_seen` = 1 and the collector stays on HSFZ by design (`58cd926`), so a slow or busy
DME keeps aborting scans, and the gearbox sits behind a DME DID in 3 of 4 rotations. On MOST the
same no-reply is `-3`: kept, no abort, and parking applies. Per-ECU parking does not help here,
because `-1` is not counted (`ecu_outcome` only counts `-3`).

**The missing `ECU 18` line does not show that `0x6000` was never requested** — an inference made
here earlier and withdrawn (Codex, T-002, verified against `e650663`). `read_did` prints an NRC
line only when the exchange returns `-2` (`boost_deck_worker.c:101`); a positive decode prints
`RAW` only with `--trace` (`:43-45`), and a request that drew no reply returns `-1` and prints
nothing. So a request may have been sent and timed out, or decoded with trace off. Any reply,
positive or negative, sets `hsfz_seen` (`diag_link.c:443`), which suppresses the `auto` MOST
fallback even if the gearbox itself never answered.

**Host reproduction of the scan abort (Codex, T-001, branch `codex/hsfz-scan-abort` @ `73969f3`,
test-only).** `test_hsfz_silent_dme_aborts_initial_scan_before_gearbox`: forced HSFZ, mask 28, one
cycle. With a fake gateway that answers promptly, one `18:6000` request decodes 69 °C and sets bit
16. With the same fake ACKing DME requests but withholding the UDS reply (TCP kept open), the
collector issues only `12:4402`, never reaches `18:6000`, and bit 16 stays clear. It merges cleanly
onto `e650663` and passes there (verified). Scope, as Codex states: starvation of the **initial**
scan for this stimulus — not indefinite starvation, and not the vehicle root cause.

**The HUD path cannot cause that first-scan starvation** (Codex, T-002, verified): it runs after
the DID and OBD scans and only with an open HSFZ socket (`boost_deck_worker.c:1623-1626`), with
`gauge_active` returning 1 when 42870 cannot be bound (`gauge_coexistence.h:45-50`). It can drop
the socket on `-1` and push back later scans through the reconnect back-off; the optional ethanol
read after it can do the same.

**Result on MOST, ~19:06–19:07, same build, engine running.** With `transport.txt` = `most`
(written ~19:03, persistent), the plugin relaunched the collector (pid 757838, argv
`--host 169.254.34.18 --transport most --session --signals 1023 --ethanol`). The log read
`READ ONLY / MOST ...` then `transport: MOST`, with no park line at the time of reading. **The
Trans temp tile showed 158 °F (70 °C)**, matching the gearbox's raw `6e` from the HSFZ hand probe
minutes earlier — **and then disappeared again within about a minute, still on MOST** (Henry,
19:07).

**The drop on MOST is explained by the collector log, 19:09, same pid 757838 (no restart),
Zestek connected for the whole session** (Henry confirmed: the 18:50 drive and everything since).
Verbatim:

```
READ ONLY / MOST: 2016 340i candidate profile; validate against ISTA/logger.
transport: MOST
ECU 12 parked: 3 reads in a row went unanswered; retrying every 10000 ms
ECU 12 answering again
ECU 12 parked: 3 reads in a row went unanswered; retrying every 10000 ms
ECU 18 DID 6000 NRC 21
ECU 12 answering again
ECU 18 parked: 3 reads in a row went unanswered; retrying every 10000 ms
```

followed by three more `ECU 12 parked` / `ECU 12 answering again` cycles. **No
`ECU 18 answering again` ever follows.**

So `4a2e7c9`'s per-ECU parking counted busy refusals (NRC `0x21` → `-3`) toward
`ECU_FAIL_LIMIT` and **parked the gearbox**. Each 10 s probe then landed in another busy window
(re-parks are not logged), so `0x6000` got no fresh read and the tile expired after its 45 s
hold. The DME oscillates between parked and answering; its un-parked traffic plus the Zestek
keep the gateway busy.

**Design flaw, confirmed:** "busy" means the module is alive but occupied, and must not count
toward parking. Only genuinely unanswered requests — timeouts and `0x25` — should. The park
message "went unanswered" is also inaccurate when the failures were busy refusals.

So on MOST the gearbox reached the screen and was then parked off it by this branch's own logic;
on HSFZ (`auto`) it never displayed at all.

Candidates for the **HSFZ-specific** failure only, not distinguished:
- (a) **scan abort** — an unanswered HSFZ request returns `-1`, and the loop drops the link and
  breaks out of the scan (the hypothesis above);
- (b) **the leftover HUD path** — `read_pid(0x0c)` to the DME every 150 ms over HSFZ whenever UDP
  42870 cannot be bound (`gauge_active` returns 1 for "uncertain", `gauge_coexistence.h:45-50`).
  It bypasses parking, sets `hsfz_seen` on any reply and drops the link on `-1`.

Both are HSFZ-only — the HUD read requires `link.fd >= 0` — and remain candidates for why HSFZ
never displayed trans at all; the drop on MOST is the parking flaw above.
Whether 42870 is bindable on the unit is unchecked. The 18:50 drive (`transport.txt.off`, so
`auto`) is consistent with having run on HSFZ once the DME answered; that is not established,
since its log was lost.

**Operating state:** `transport.txt` = `most` on the unit, persistent.

**Fixed in code, `e650663` (2026-11-29); on the car since (in `9563148`) no `NRC 21` precedes a park:** busy refusals no longer
count toward parking. Reads return `-4` for busy — inner NRC `0x21` or `0x78`, a route-level busy
after its retries, or the lease held by another worker — and keep `-3` for unanswered (timeout,
NRC `0x25`, no route). `diag_link` records which kind the last `-3` was in `last_busy`. The gauge
loops treat `-4` like `-3` for the tile, but parking counts only `-3`, and `-4` neither counts nor
resets. With busy excluded, the park message "went unanswered" is accurate again.
`test_busy_gearbox_is_never_parked` (`0x6000` answers once, then NRC 21) fails on `4a2e7c9` with
the car's own signature — `ECU 18 DID 6000 NRC 21` three times, then `ECU 18 parked` — and passes
on `e650663`. The transport harness now requests a 1 MiB UDP receive buffer: it reads every frame
back after the run, and the ~200 KB default silently dropped frames past ~150 cycles. Two earlier
proposals are **deferred**, with reasons:
- treating an unanswered HSFZ request as a failed read (`-3`) instead of a lost link (`-1`): a
  late HSFZ reply could then be read as the answer to the *next* request on the same TCP stream
  (stream desynchronisation), which is why a miss is treated as a lost link today;
- removing the HUD read: deferred to the v0.7.19 rebase, where upstream already removes it.

**On the car with `e650663` (2026-11-29 ~19:33–19:39 −05:00): the gearbox still parks, for a
different reason.** `deploy-all.ps1` installed it: the unit's collector is 87,210 bytes, written
00:33 UTC, matching `_install_work/boostdeck-collector-qnx` staged 00:32:34 (`libBoostDeck.so`
staged 101,346). iDrive restarted; `transport.txt` = `most`; Zestek connected. On entering
BoostDeck, Trans temp showed `--`. The collector log had four lines — banner, `transport: MOST`,
one `ECU 12 parked`, and `ECU 18 parked: 3 reads in a row went unanswered` — with **no**
`ECU 18 DID 6000 NRC 21` before it. With busy no longer counted, the gearbox's three counted
failures were therefore non-busy: MOST timeouts, a genuine no-route, or a reply whose prefix did
not match the request. That log cannot tell which.

Hypothesis, not confirmed: a late DME reply — arriving after its own 2 s wait had expired — lands
in the gearbox request's wait and fails the prefix check. The earlier evidence could not
attribute replies by ECU byte. The 2026-11-30 collector trace includes a wrapped EGS negative
with address `0x18` (section 13).

**`52d0399`:** a reply whose prefix does not match the request is classed busy (`-4`), so it keeps
the tile and does not count toward parking. The park line names the counted failures, newest last,
from `diag_link.last_kind`: `T` timeout, `N` no route, `Z` inner NRC 25, `G` gateway route NRC
`0x25` (added in `9563148`).

**`9563148` (2026-11-29, Codex T-004 finding):** a route-level NRC `0x25` (`7F 31 25`) still present
after the retries is now counted as unanswered (kind `G`) instead of busy; `most_last_route_nrc()`
carries the final route NRC out of the retry loop.

**Build `9563148` deployed 2026-11-29 evening (installed on the unit; includes `e650663`,
`52d0399`, `9563148`).** Staged tarball sha256
`728b263bef5bc973811105d579c59e3ae83ba2e7a44803008cd19035d39bde06`, 1,083,512 bytes. The full suite
passed on the exact tarball contents, extracted into an isolated copy, exit 0: diag-link 29/29,
most 168/168, pytest 40 passed. An earlier run is **void**: a second full suite running at the same
time in the shared working tree collided on the fixed diagnostic lease port (UDP 42861) and was hit
by a rebuild mid-run, giving false `test-diag-link` failures. Practice since: one suite at a time,
in an isolated extracted copy.

**On the car with `9563148`, 19:52 −05:00, `transport.txt` = `most`, Zestek in:** the collector log
showed `ECU 12 parked ... (TTT ...)` and `ECU 18 parked ... (TTT ...)`. Both modules parked on three
timeouts — no reply within the 2 s MOST wait — not on busy, no-route, NRC 25 or mismatched replies.

**Probe matrix, 2026-11-29 evening.** BoostDeck screen left, so the plugin's collector was stopped;
nothing of ours running but the probe; 10 back-to-back reads per row (`--probe ecu:did:count`):

| time | route | Zestek | probe | result |
|---|---|---|---|---|
| 19:54 | MOST | in | `18:6000:10` | 0/10: 2058/679/2379/691/2378/679 ms, then 4 × ~40 ms zero-retry quiet-window fails |
| 19:57 | HSFZ | in | `18:6000:10` | 10/10 answered, all `refused nrc=21` (the module answered) in 2–5 ms |
| 19:57 | MOST | out (assumed unplugged per instruction; not explicitly confirmed) | `18:6000:10` | 0/10, same timeout/busy/quiet pattern |
| 20:00 | HSFZ | out | `18:6000:10` | 10/10, all `nrc=21` in 3–5 ms |
| 20:00 | HSFZ | out | `12:4402:10` | 0/10, each `rc=-1` at ~302 ms |

Earlier the same day: 19:03 HSFZ, Zestek in — gearbox 1 ok (raw `6e`, 70 °C) then 2 × NRC 21; DME
2 of 3 ok (`00d1`) then `rc=-1`. 13:56 MOST, Zestek out — gearbox 5/5 at ~45 ms, DME 0/5.

What the matrix establishes:
- A later run labeled “Zestek out” reproduced the failure. The log does not identify both
  component states, so the matrix cannot isolate the effect of hub attachment or dongle insertion.
- Our collector is not the cause during these probes; it was not running.
- The requested MOST gearbox reads gave no positive reply. The requested HSFZ gearbox reads
  returned rapid NRC 21 and the requested HSFZ DME reads timed out. See the route caveat in
  section 13.
- Gearbox availability varied over the day (5/5 on requested MOST at 13:56, 0/10 at 19:54–19:57).
  The cause is unknown.

## 2. Measured decodes — gateway DIDs

| ECU | DID | quantity | formula | evidence |
|---|---|---|---|---|
| `0x18` | `0x6000` | transmission oil temp | `°C = raw − 40` | raw `0x3d` → 21 °C cold, raw `0x74` → 76 °C warm; 3 of 3 answered at 48–57 ms. 2026-11-28 |
| `0x12` | `0x581E` | intake air temp | `°C = raw × 0.75 − 48` | raw `0x57` → 63.1 °F, raw `0x59` → 65.8 °F two minutes later. 2026-11-27 |
| `0x12` | `0x580F` | intake air temp alternate | `°C = raw × 0.75 − 48` | prior reply reported; no dongle-state dependency established |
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

**`0x5889` traces as lambda, not AFR.** The `RAW` line prints the DID's own decode,
`raw × 16 / 65535`, valid `0.5–2`; the worker multiplies index 2 by 14.7 before the tile
(`boost_deck_worker.c:1523`). So `payload=0FEA decoded=0.994644` on 2026-11-29 is a 14.62 AFR tile
reading, inside the tile's `9–19` range, and nothing is wrong with it.

`bd_decode_did` is keyed by DID alone; BMW's scaling is keyed by (ECU, DID).** 2,353 of the
5,279 DIDs in `sgbd/catalogue_by_did.json` are claimed by more than one ECU and 78 disagree on
scaling. `0x6000` is the live case: transmission oil temp on `gszfbce` (0x18), steering rack
travel on `eps_g05` (0x30). A DID in that table is safe only while every caller reads it from one
ECU; the gauge loop's `ecus[]` table is what enforces that.

Not available on this DME: `0xF400–0xF4FF` (`OBDDataIdentifier` in ISO 14229-1 Annex C.1) answer
`nrc=31`. `0x12:0x550D` answers `nrc=31`. `0x20:0xDCD5-8` return no module answer, 0 of 24.

---

## 3. Measured decodes — MOST ring, FBlock `05.00`

FBlock 05 instance 00 is read with a direct MOST Get, which does not use the `06.F0` UDS tunnel
or the diagnostic gateway. Decoders are in `gauge_core.c` with unit tests; **no production caller
reads them yet** (see section 6 for why). An earlier revision said the head unit "republishes the
vehicle bus" here; that is a model, not an observation, and is withdrawn as a statement of fact.

Toyota's J29 European service documentation puts the ECM, instrument cluster and Main Body ECU
(BDC) on PT-CAN, and the transmission ECU and ECM on PT-CAN2. The head unit (Radio Receiver
Assembly) shares K-CAN4 with the BDC, and an Ethernet path between the BDC and the head unit is also
documented. D-CAN at the diagnostic connector is a separate segment. These establish the reference
topology but not which link carries any given temperature to this head unit.
[CAN topology](https://jdmfsm.info/Auto/Japan/Toyota/Supra/A90%20Supra%20(2019-)/2019-2021%20Supra%20DB01%20DB02%20DB21%20DB22%20DB41%20DB42%20Service%20Manual%20Europe%20(N00353)/N00353/manual/ncf/contents/NM100000001J2KR.html) ·
[Ethernet topology](https://jdmfsm.info/Auto/Japan/Toyota/Supra/A90%20Supra%20(2019-)/2019-2021%20Supra%20DB01%20DB02%20DB21%20DB22%20DB41%20DB42%20Service%20Manual%20Europe%20(N00353)/N00353/manual/ncf/contents/NM100000001J2KO.html)
(recorded by Codex, 2026-11-29).

Oil and coolant are exposed on this car through both CDS `engine.temperature` and `05.00:CB8`,
with matching values. That establishes the application-level data, not the originating CAN frame
or the routing: whether the BDC forwards a frame, republishes a signal, or another producer
supplies the value is unverified. Finding a signal on PT-CAN alone would not establish that it is
available through the head unit.

| fkt | quantity | formula | evidence |
|---|---|---|---|
| `CB8` | coolant then oil temp, 1 byte each | `°C = raw − 48` | `999f` → 105/111 °C, matching a CDS reading of `{"engine":105,"oil":111}` byte for byte. 2026-11-25. Re-confirmed on the car 2026-11-29 across many Gets: `767b` `777b` `777c` → 70/75, 71/75, 71/76 °C; `8087` → 80/87; `838b` → 83/91; `848b` → 84/91. Ten consecutive Gets from fresh MOST clients each returned exactly one Status report (op `C`, len 2), so the service answers every Get reliably. In one 30 s survey, two further CB8 Status reports arrived between explicit Gets; that shows delivery between requests in that run, not a push cadence. `838b` then `848b` inside one 3 s probe shows the property updating during the check. CDS logged 71/75 and 71/76 at the same transitions seen in adjacent CB8 windows, which corroborates the decode. **Neither the ECU sample age of an unchanged reply nor cached-value behaviour is established** — a prompt reply proves the service is alive, not that the value is fresh (Codex, 2026-11-29) |
| `C09` | tyre temp ×4, FL/FR/RL/RR | **`°F = raw − 40`** (`°C = raw/1.8 − 40`) | `0063 005e 005c 0058` → 59/54/52/48, four of four against the HMI tyre page, all values distinct (2026-11-25). **Corrected 2026-12-02:** those HMI numbers were °F, not °C (HMI unit set to °F); the tiles then read 109 °F against the HMI's 43 °F on a cold night (raw 83). Order FL/FR/RL/RR re-confirmed: 43/43/43/41 °F on HMI and tiles. |
| `C02` | tyre pressure ×4 | `psi = raw / 10` | `0154 0168 0168 0154` → 34.0/36.0/36.0/34.0 psi, matches the four HMI values as a set. The equal pairs leave the position of each C02 word unverified. 2026-11-27 |
| `CFA` | target tyre pressure ×4 | `psi = raw / 10` | `0172` ×4 → 37.0 psi on all corners. 2026-11-27 |
| `CD0` | engine RPM | `rpm = raw / 4`, unsigned big-endian | 672–689 rpm at idle across 31 reports returned from a single Get; to 2982 rpm revving. 2026-11-27 |
| `CD1` | torque, units unestablished | `raw − 2048`, signed | raw `2342` at 1725 rpm, `2057` at idle, `1950` on overrun. The 2048 zero point and the sign are measured — load positive, overrun negative, idle just above zero. **The per-bit unit is not established**: reading it as 0.5 Nm/bit gives +147 / +4.5 / −49 Nm, but that scale is carried over from CAN frame `0x0A5` and has never been checked against a torque reference on this car, so the Nm figures are arithmetic, not measurements |
| `52.00.440` | GPS position and UTC | `deg = int32 / (2³²/360)`, then u16 year, u8 month/day/hour/min/sec | the timestamp matched the capture window to the second |
| `40.01.C2D` | tuner | ASCII station URL | — |


**Tyre wire-unit scope (2026-12-02):** `C02` PSI and `C09` Fahrenheit match paired A90
evidence with the stock HMI configured for imperial units. Whether the wire units stay fixed
when the stock HMI changes to metric remains unknown. The [ID7 M Vitals source](https://github.com/cauliflowermossgrape/idrive7-apps/blob/4cc115c941c9ae4a844d71162155b63729c057b9/apps/car_vitals/main.js#L109-L137)
reports unit-dependent TPMS on a different platform. The [NBT Evo CDS catalogue](https://github.com/NBTFoundry/manager/blob/22799f35381a973e53b547db3f73cbc7e347e5fb/docs/car-data-properties.tsv#L256-L258)
lists `vehicle.units` fields for temperature and pressure on `Y21432J`. Decisive parked validation
would pair raw C02/C09 replies with the stock page before and after changing the stock units,
and record this car's `vehicle.units` callback if available. Keep BoostDeck display preferences
separate from stock units in that comparison. No decoder change from this cross-platform lead.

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

**Twelve adjacent IDs returned NAK to Get in the 2026-11-29 survey.** A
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

**`05.00` advertises 113 functions; the “25 reports / 438 ids” reading was a parser bug
(corrected 2026-12-02).** `run_scan` decodes a `FktID 000` reply as 12-bit ids packed three
nibbles each, zero-padded to a byte boundary. The 25 lists stored under `05.00|000` are the
function lists of about 25 *different* FBlocks: `--dump-ring` requests `FktID 000` right after a
`BLK` line (`boost_deck_worker.c:1350–1356`), and the local parser (`tools/ringmap.py`, not in the
repo) only tracks `FN` lines, so each block's list arrived while `cur` still held the previous
block's last function and was filed under `05.00` by its “interleaved async report” rule. The
first list (05.00's own) also landed there because `cur` was still empty. Checked: exactly one
list (index 15) has 113 ids and it contains all 50 recorded `05.00` functions; the
`001 A00 A02 C01 C02` list matches `02.00`, whose `C01` is the registry. The block-to-list
assignment for the other lists is the research agent's matching of recorded keys, not re-checked
one by one. The 438-id union and the “mutually inconsistent” finding are artefacts of the bug.
In 05.00's real list, 37 ids are unnamed (28 never read, 8 answered NAK in the 2026-11-29 survey,
`D10` read as `00000000ffffffffffff`) — agent's count. Most lists begin `003`; `02.00` begins `001`
and `22.02` begins `002`; the meaning of that leading entry is unknown. Fix before the next walk:
set `cur` on `BLK` lines and keep reply order.

**The function list is not a complete inventory, measured:** `CFA`, `CD0`, `CD1`, `C02` and `228`
are not in 05.00's 113-id list and all answered on demand; NBT-AAD also reads `621` and `626` from
05.00 traffic (`linked/Supra-iDrive6-Android-Auto/milestone-7/src/car/vehicle.hpp:6–13`). Not
listed does not mean absent.

---

## 4. Diagnostic reads with the dongle fitted

Measured 2026-11-28, engine running, dongle fitted:

| target | result |
|---|---|
| `12:581E`, `12:562A`, `12:59D4`, `12:578C` | 0 of 3 each — 0 of 12 — all `rc=-3` |
| `18:6000` | 3 of 3, 48–57 ms |
| `18:D9D0` | 0 of 3 |

This establishes that the gearbox answered while four DME identifiers failed in the same window.
It does **not** identify which component refused: the collector folds several retryable
conditions into `-3` — busy, response pending, no response from the subnet, a refused route. An
earlier revision titled this section "the dongle saturates the DME, not the gateway" and
concluded that further DME DIDs could not serve as alternates and that `18:D9D0` is unsupported;
none of those follows from `-3` and all three are withdrawn (correction by Codex, 2026-11-29).
`18:D9D0` remains unvalidated rather than unsupported.

The tunnel-level replies on 2026-11-29 point the same way. In a `--transport most` run with the
Zestek connected, the first 60 lines of trace held 37 × `7F 31 21` (busyRepeatRequest),
8 × `7F 31 78` (responsePending) and 5 × `7F 31 25` (noResponseFromSubnetComponent), all as
negative responses to the tunnel's RoutineControl `0x31`, against 3 positive replies — `5889`,
`4402` and `4201`. `0x21` and `0x78` are the gateway declining the routine; `0x25` is the
gateway reporting the target silent. So refusals come from more than one place, and what drives
them, the dongle's traffic included, is unresolved. `_install_work/fixed.txt:5–14` holds an
earlier raw capture with the same mixture of successful reads and outer busy replies.

Later measurements separate the full scan from an isolated read (section 1). A 45 s full scan
produced 157 tunnel replies and zero positives. The isolated gearbox read gave 5 of 5 positive
results in the afternoon window. DME failures occurred across differently labeled Zestek
conditions, with individual hardware states unconfirmed.

---

## 5. busyRepeatRequest discarded tile values (fixed)

`read_did` returned `0` for any negative response regardless of NRC. `rc == 0` is the only path
in the gauge loop that does not restore a tile's valid bit — `f.valid &= ~kept` runs before the
read and is restored only on `rc == -3`. One transient busy therefore discarded the tile until
the next successful read.

Measured 2026-11-28: `18:6000` probed alone answered 3 of 3. With one DME DID added to the same
scan it returned `ECU 18 DID 6000 NRC 21`.

NRC `0x21` is busyRepeatRequest, `0x78` is responsePending; both mean the request was understood
and cannot be served yet; both now return `-4` (busy, excluded from parking). `0x25` is
noResponseFromSubnetComponent and returns `-3` with kind `Z` (`boost_deck_worker.c:117–118`).
Pinned by `test_busy_repeat_request_keeps_the_last_value`; reverting the change makes that test
fail with `mask=0`.

`bootmod3`'s `exchange()` had the same behaviour and reported "could not be confirmed" for a busy
gateway, which is why the exhaust flap stopped responding. It now retries a transient NRC 4 times
at 120 ms.

**Scope of this fix.** Preserving a valid tile through a transient busy response does not provide
an initial reading or extend a value beyond its freshness window. The later blanking cases are
tracked in sections 1 and 13.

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
- **Unanswering ECUs are parked per ECU** (`ECU_FAIL_LIMIT` = 3, `ECU_PARK_MS` = 10000), in both
  the DID loop and the OBD-PID loop, so one dead module cannot hold the gateway (section 1). **In
  `4a2e7c9` this counted every `-3`, busy refusals (NRC `0x21`) included — a confirmed flaw:** on
  the car it parked the gearbox while the gateway was busy, and the tile expired (section 1,
  19:09 log). Busy means alive but occupied and must not count; only genuinely unanswered
  requests (timeouts, `0x25`) should. Fixed in `e650663`: busy returns `-4`, which parking
  ignores. In the `9563148` vehicle log, EGS parked on three timeouts (`TTT`). That run did
  not exercise parking under busy-only conditions (section 1). The MOST busy back-off is still
  per link: after `MOST_BUSY_STREAK` = 3 requests exhaust `MOST_BUSY_RETRIES` = 4, every request
  for `MOST_BUSY_QUIET_MS` = 5000 ms gets zero retries regardless of target.
- **On HSFZ a missed reply is treated as a lost link on purpose.** A late reply on the same TCP
  stream could otherwise be taken as the answer to the next request, so `-1` closes the
  connection. That is also why it aborts the scan (section 1, "Evening").
- **`--session` does not break a hand-run** under `on -f hu-omap sh -c`. The loop does test
  `getppid() == parent`, and an earlier revision of this file claimed the shell's exit reparents
  the collector and skips the loop. That was refuted on the car 2026-11-29: a run with
  `--transport most --session ... --cycles 60` under exactly that wrapper looped and decoded
  normally. The banner-only runs were the section 1 HSFZ defect, not the parent check. Codex had
  flagged the claim beforehand as unproven, and noted that the worker also switches session mode
  on by itself when the HUD sharing port is already bound (`boost_deck_worker.c:1462` on `a90-track`; 1447 at `9563148`), so the
  flags on a command line are not the whole story — record the actual invocation and trace.
- **Request and reply address fields.** `most_tunnel_build` writes the requested ECU at
  `out[6]`. The receive path logs the reply byte at `p[4]` without enforcing it. An earlier
  trace contained only ECU `0x12` requests. The 2026-11-30 trace shows the address field as
  `0x12` for a DME positive and `0x18` for an EGS inner negative. That rules out a fixed
  `0x12` in all wrappers. A positive raw EGS wrapper remains to be captured before
  generalizing across reply types or enforcing the check (section 13).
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

Record the service and layer with each NRC: outer `7F 31 xx` reports the tunnel routine outcome;
inner `7F 22 xx` reports a negative result for a DID request. `0x21` means busy,
`0x25` no response from a subnet component, `0x31` request out of range, and `0x78` response
pending. The code alone does not establish the physical origin or root cause. At the gauge
worker in `9563148`, `-1` drops the link, `-3` is the counted unanswered result, and `-4`
is a temporary busy result excluded from parking. The lower-level link can return `-2`
for an inner negative response and uses `last_busy` to qualify a `-3` (section 1).

### BoostDeck Supra Orange center-screen design, 2026-12-16

Henry supplied five photos of a third-party Supra center-screen application and
requested a similarly polished result with a Supra-orange background. The photos
establish the visual reference and show screens for engine readings, fuel and
ignition, diagnostics, and settings with tyre data. They leave telemetry sources,
refresh cadence and firmware implementation unverified.

The original BoostDeck offline prototype at `_install_work/boostdeck-orange/index.html`
uses the documented 1280×480 display size. The overview pairs engine oil, intake
air, coolant and transmission temperatures with four corner-specific tire
pressure and temperature readouts. Boost, AFR, oil pressure and fuel rail
pressure are on the separate Pressure & AFR tab. Tabs and the sample availability
toggle work with keyboard navigation. All values and meter positions are
simulated. An unavailable reading is a dash with no bar fill, and each tire
field can be unavailable independently. The three PNGs are 1280×480. Native
RHMI implementation, controller focus behavior and vehicle rendering are pending.

Henry's follow-up revised the palette to a black base (`#09090a`) and
Supra-orange accents (`#ff853e`). The TPMS grid now uses a generated graphite
A90 overhead rendering, front up, with the four readouts placed by corner.
The local alpha PNG is `_install_work/boostdeck-orange/supra-a90-top.png`.
The preview layout uses sample data and does not validate live pressure corner order.

### BoostDeck tyre tiles (branch `tyre-tiles`, current plugin `73e0e02` and worker `a804c1c` as of 2026-12-02)

**Installed 2026-12-02 22:44 (parked, Henry's approval):** `libBoostDeck.so` 137,421 B
`8f5dd657…`, `boostdeck-collector-qnx` 93,574 B `0a9226a5…`, `BoostDeck.xml` 85,903 B `6e88557e…`,
`BoostDeck_ALL_Images.zip` 557,363 B `8a8b5d95…`; installed concatenation re-read and hashed
`9aa392c7…d602`. The previous (Nov 30) files are kept as `*.pre-tyre`; the Nov 21 originals stay
as `*.base`. Restarted with `/opt/car/bin/OnOffDSICommander appreset`, run on the Jacinto, where
it exists locally; SSH dropped about 15 s later. The unit has no `sync` binary. On-car checks
(corner order, coexistence, fit, glyph, alarms) are still to do.


**Update 2026-12-02 at 23:15 ET:** Claude installed the `a804c1c` QNX plugin and worker; XML and images remained those from `a8cbc4b`. Job 033 read back both installed binaries. Codex independently compared the concatenated file with the local stage: 230,907 B, SHA-256 `54f48567c7066214b28c674773374a65c36bf8598ecaedbd36426dca1880c8b6`, byte-identical. This verifies installed files. After the restart, Henry reported the compact label fit and displayed 39 °F. Claude then installed the spacing-only plugin `73e0e02` via job 041; job 042 read back the plugin and Codex matched all 137,333 B against the stage (SHA-256 `d7a757e69785f6e53f15e9b08e8c8ad1d24700134be91e5a5734d60fbf426298`). The worker and resources were unchanged. The spacing build renders `34 / 39 °F`; host strings passed and its live fit was still pending at the install report.

Four selectable tiles `FL TIRE`, `FR TIRE`, `RL TIRE`, `RR TIRE` show pressure and temperature
as one value, `34 / 43 °F`: pressure without its unit, then temperature with its unit (bar to 1
decimal, kPa whole; `--` for a stale side). The pressure fills the bar or dial. The HMI draws the
value in a fixed font that ignores markup, so only shorter text helps: `34 PSI / 109°F`
(`a8cbc4b`) overflowed on the car; `34/39°F` (`a804c1c`) fitted (owner-reported); the spaced
`34 / 39 °F` (`73e0e02`) is installed and its live fit is still to be confirmed.

- **Source:** native MOST FBlock `05.00`, not diagnostics: `C02` (psi = raw/10) and `C09`
  (°F = raw−40, corrected 2026-12-02), section 3. A separate worker process, `boost_deck_worker --tyres [PERIOD_MS]`
  (default 5000 ms), sends a property Get (op 1) per FktID and accepts only an op `0x0C` status
  with the matching FktID (`most_get_fn`). It sends `NBT1` lines on UDP **42867**
  (`BD_TYRE_PORT`), logs to `/fs/ram5/boostdeck-tyres.log`, and a reading older than 30 s is stale.
  The plugin runs the worker only while a tyre tile is selected or a tyre alarm is on.
- **Why a separate process:** the tiles must stay live when the DME refuses diagnostics, and the
  collector's NBG7 frame has a 32-bit valid mask. `BD_FRAME_COUNT = BD_TIRE_FL` (31) splits frame
  channels from the four tyre signals, which must stay last in `boost_signals.def`.
- **FktID filter proven by negative control:** in the fake ring's crossed mode (`C09` answered
  before `C02`), removing the filter made the worker read the temperatures as pressures
  (9.9/9.4/9.2/8.8 psi).
- **Alarms (prefs v3, v2 migrates with new rows off):** IAT 110–190 °F; tyre low 20–36 psi; tyre
  high 34–50 psi; tyre temp 140–220 °F. The tyre alarms apply to all four corners; the banner names
  the offending corners. Hysteresis margins: tyre 1.0 psi, temperatures 3 °C, oil 0.2 bar.
- **Settings menu IDs:** rows use 20-ID blocks per slot. Slot 10 would collide with the gauge
  colour/profile IDs (2200–2211, 3000–3011, 5200–5211), so slot 10 is skipped
  (`kSettingSlotSkip`). Without the skip the tyre-high row duplicated 2200–2208, 3000+ and
  5200–5208 (negative control).
- **Separate log path:** worker logs open with `O_TRUNC`; sharing the collector log would wipe
  it. Before the hardening below, the alert tone also logged there and truncated the collector log
  whenever it fired.
- **Unverified (car):** `C02` corner order (`C09` is FL/FR/RL/RR against the HMI; the `C02`
  sample `34/36/36/34` leaves the permutations `0123`, `0213`, `3120`, and `3210` indistinguishable); whether a second MOST
  DSI client coexists with the collector's tunnel client; label fit in wide and vertical slots;
  degree-glyph rendering; alarms on the car.
- **Hardening after Codex review (2026-12-02):** the tyre worker registers its own request-`0x0F`
  name `tyredeck` (216cc3a reused `boostdeck`); it exits when its parent dies; `--c02-order`
  (four digits, the C02 word index for FL, FR, RL, RR, e.g. `0231`) remaps pressures without a
  rebuild, default `0123`. **Pressure is attributed to corners only from a recorded order:** the
  plugin reads `/var/opt/hmi/data/ID5/Plugins/BoostDeck/c02-order.txt` (four digits, the C02 word
  for FL, FR, RL, RR) at each worker start and passes it as `--c02-order`. Without a valid file the
  tiles show `-- / <temp>` (pressure blank, no fill) and the pressure warnings fire on the worst
  tyre without naming a corner; temperatures and the tyre-temperature warning are unaffected
  (C09 is verified). Job 027 set `0123` with owner approval for trial use on 2026-12-02. Its position mapping remains provisional. The file
  must hold exactly four digits then only whitespace to end of file, or it is ignored. Each worker
  start clears the held tyre frame, drains queued reports and ignores any report sent before that
  start, so a restart under a new order cannot relabel old samples. Every
  probe capture (filtered and any-report) is now classified and copied in one hold of `g_mu`; only
  the probe text is printed after release. The chime logs to
  `/fs/ram5/boostdeck-tone.log`, so it no longer truncates the collector log. A tyre-only layout no
  longer re-reads gateway/transport config every tick.
- **Independent offline check (Codex, 2026-12-02, 216cc3a):** QNX 6.5 GCC 4.4.2 built the ARM
  collector and plugin. The legacy NBG7 fixture was byte-identical to 33cec0a. Core, prefs
  migration, 168 MOST checks and four fake-ring tyre runs passed. The regenerated manifest kept
  existing model/action IDs and all nine pickers resolve the new captions. The image archive added
  eight PNGs and retained all 968 existing entries byte-for-byte. Host tests passed for tyre-only
  launch masks, unit formatting and stale halves. A fresh MOST reply timestamps the read by the
  worker. It does not establish the age of the sensor sample inside the head unit.
- **NBT1 parser hardening (Codex finding at 216cc3a, fixed after 75cdfdb):** 216cc3a accepted
  signed numeric fields run together without a separator and a valid half whose age exceeded
  `sent_ms`; the worker never emits either. The parser now requires whitespace before every field,
  accepts only plain decimal (no `+`, exponent, hex, inf/nan) and rejects a valid half older than
  its own send clock. Negative control: the new refusal cases abort `test-core` on the old parser.
- **Verified local stage (Codex, 2026-12-02, `a8cbc4b`):** `_install_work/tyre-a8cbc4b/` contains
  the QNX plugin and worker, normalized generated XML, matching image archive, and `SHA256SUMS`.
  All four copies match their source hashes. The generated XML matches the tracked manifest after
  line-ending normalization and the archive contains 976 unique entries, including all eight new
  captions, with valid CRCs. Vehicle verification and installation remain separate.
- **Verified local stage (Codex, 2026-12-02, `a804c1c`):** `_install_work/tyre-a804c1c/` holds the
  rebuilt QNX worker and plugin with byte-identical XML and image assets from `a8cbc4b`.
  See its SHA256SUMS and shared agent log for the verified identities. Core and six tyre integration tests passed.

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

## 8. Zestek hub, base and OBD dongle

**Owner report, 2026-11-29.** The three parts are the detachable steering-wheel hub, the
column-side quick-release base adapter, and the separate OBD dongle. Henry usually leaves the
hub attached to the base. With the OBD dongle still plugged in, detaching the hub appears to
put the dongle into standby and improve gateway access. Dongle standby, diagnostic traffic
and the mechanism for improved access have yet to be instrumented.

**Owner terminology.** When Henry says “dongle disconnected,” he usually means the
steering-wheel hub was detached from the quick-release base, with the OBD dongle typically
still plugged in. Record that as the usual meaning and keep older shorthand-only test rows
unconfirmed unless the individual component states are documented. Use “OBD dongle
unplugged” for physical removal from the OBD port.

**Parked comparison.** First record the normal setup (hub attached, dongle plugged in). To
test the owner observation, keep the dongle plugged in and repeat with the hub detached.
Keep ignition, build, manifests and test sequence consistent. If access changes, reattach
the hub and repeat to test reversibility. Record actual `PROBE link=` and per-read outcomes.
Use a separately labeled dongle-unplugged condition only if needed. The comparison measures
diagnostic access and cannot establish the dongle's internal state.

**Recorded firmware analysis** (earlier session, not re-measured): eight OBD mode 01 PIDs in two
scheduling groups, `0C 0D 11` and `04 05 0B 5C 0F`, requested to CAN ID `0x7DF` at 30 and
125 ms, 41.3 requests/s in aggregate; frames `02 01 <PID> 55 55 55 55 55`; no session, keepalive
or retry; a v1.22 ignition gate on CAN `0x130` bit 2; and a wheel-button path that runs hub → OEM
adapter → car, independent of the dongle. This does not establish per-PID intervals on this car
or the traffic the installed profile actually produces.

**Verified in the installed Windows files, 2026-11-29 (Codex).** Under
`Zestek Workstation/resources/OemAdapterConfig`, `1080/1/4/car.json:1` maps GR SUPRA to obdID 14,
and `obd-list.json:1` names 14 Supra, 8 Pass mode and 12 Extended Pass Mode. These are catalogue
entries: the profile selected on the device and its firmware revision are unknown.

**Independent telemetry coverage, 2026-11-29.** Oil and coolant have corroborating values from
CDS `engine.temperature` and `05.00:CB8` (section 3). RPM at `CD0` has Get-triggered reports.
Speed (`221`/`621`), accelerator pedal (`CD3`), fuel level and outside temperature (CDS) are
candidates pending payload and cadence checks; `_install_work/cds-probe.txt:5` records a
`speedactual` error and `_install_work/listen05.txt:1` records zero reports over ten seconds of
passive listening. No source independent of diagnostics has been verified for intake air,
transmission temperature, boost, AFR, rail or oil pressure; `18:6000` is still a diagnostic read,
and no G29 broadcast mapping has been validated on this car. The practical test of independence is
a fresh value with the Zestek connected and the diagnostic worker stopped, followed by expiry on
loss of source.

### Owner priorities and validation plan (2026-11-29, recorded by Codex)

First deliver engine oil temperature, intake-air temperature, coolant temperature and transmission
oil temperature. Next deliver gauge boost, gasoline-equivalent AFR from measured lambda, actual
engine oil pressure and actual fuel rail pressure. RPM and steering-hub shift-light behaviour are
outside the requested BoostDeck scope.

1. Give these tiles an acquisition mode independent of the diagnostic worker, its UDP frames and
   its lease: CDS `engine.temperature` first for oil and coolant, `05.00:CB8` as a cross-check
   with its delivery and freshness evaluated separately. Invalidate explicit no-data
   immediately. Test cached callbacks, stopped sources, transport loss and HMI restarts with
   recorded and synthetic fixtures.
2. Search archived CDS and MOST payloads and J29/G29 catalogues for the six missing quantities,
   IAT and gearbox oil first. Record identifier, measurement point, raw bytes, timestamps, units,
   sentinel behaviour and cadence, and check the right ECU and sensor against section 2. A named
   field, a matching stationary value or a quantity that warms with the engine is not enough.
3. In a parked session, collect synchronized reference and candidate readings through cold
   start, warm-up and heat soak, under conditions that separate competing sensors. Choose
   per-signal error and expiry limits from instrument uncertainty and required response time
   before judging acceptance.
4. Qualify the production path with the Zestek connected in its normal configuration, BoostDeck
   diagnostic acquisition disabled and the reference logger disconnected: cadence, expiry and
   reacquisition.
5. Where the head unit exposes no qualified source, consider a listen-only receiver for verified
   vehicle broadcasts with a timestamped feed into QNX, after proving bus visibility, encoding and
   a route. Leave each unqualified tile blank.

**Owner direction, 2026-11-29 13:01.** Rather than restore an earlier library, the owner directed
a new collector-launching build carrying the section 1 transport fix ("fix it and deploy new").
That build serves the diagnostic path in parallel with the plan above; it does not replace it.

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

**Build identities, 2026-11-29, before the `58cd926` build (Codex).** The staged A90 plugin in
`_install_work` had SHA-256 beginning `1981ee6242f099e1` and the collector `8ac9210a13154146`.
Rebuilding the local tarball reproduced the plugin byte for byte and the collector after
normalising its embedded build date and time. The dashboard ZIP, the restore snapshot and the
staged directory hold distinct payloads. These identify local artifacts only and are superseded
by whatever `build-a90.sh` stages next.

**`deploy-all.ps1` can continue past a failed file.** It replaces files one at a time and its
final check only lists sizes, so a missing file or failed transfer does not stop the run
(`_install_work/deploy-all.ps1:54–79`). Verify installed hashes afterwards rather than trusting
the run.

**Owner deployment preference, 2026-11-29.** This car is a development target. For an approved
BoostDeck trial: verify the intended payload, deploy, capture the result and iterate with a new
build. Rollback is optional, useful for recovery or comparison, and not a prerequisite.

**The collector's stderr goes to `/fs/ram5/boostdeck-collector.log` on the OMAP**, truncated at
each launch, in RAM so it is lost on restart and never touches flash. Before 2026-11-29 it went
to `/dev/null` and no run under the plugin had ever been readable. Read it with
`on -f hu-omap cat /fs/ram5/boostdeck-collector.log`. The host build falls back to `/dev/null`
because the path does not exist there.

**Proposed, not implemented (Codex, T-003, 2026-11-29):** an opt-in collector summary log in the
plugin directory on flash, `collector-summary.log` plus `collector-summary.log.1`, each capped at
128 KiB and rotated before a write would exceed the cap; written only by a normal plugin-launched
worker (never `--trace` hand-runs); append across restarts with a start record (pid, build,
transport, monotonic time, wall clock if valid); transport transitions and per-ECU counts
(request, success, busy, timeout, skipped/parked, last success age) aggregated every 30 s; no
fsync, so an abrupt reset can lose the last batch. Estimated logical writes about 60 KiB/h for
summaries, about 90 KiB/h with transitions, against 2.2–9 MB/h if NRC lines were logged raw under
contention. Acked in principle by Claude, with per-ECU outcome counts keyed to the return codes
(ok / `-3` unanswered / `-4` busy / `-1` link lost); implementation waits until the transport work
in `diagnostic_worker.h` and `diag_link.c` settles.

The freshness behaviour alone can be checked without the full suite:
`make -C source/native build/test-core` then `./source/native/build/test-core`. The RPM fixture
carries 100 ms of age before receipt and checks both sides of the expiry boundary, which is the
case the age-inclusion rule above gets wrong if it regresses.

`make test` passed in an earlier 2026-11-29 run: 33 + 28 + 27 C tests, captions, CDS probe, and 40 in `test_did_scan.py` and
`test_survey.py`, two suites that were not in the target until 2026-11-28.

**Suite timing**, measured 2026-11-29 on the cloud host (2 cores): compile 14 s; `test-most`
11.3 s; `test-diag-link` 17.7 s; `test_drive_apps.py` 29.2 s; `test_oneshot_most.py` 44.3 s;
`test_transport.py` 182.5 s; `test_did_scan.py` + `test_survey.py` 12.6 s; everything else under
1 s. About 5 minutes in all, `test_transport.py` about 60% of it. See section 13 for later transport
measurements. Use focused tests during iteration and one serial full run for a final candidate
that changes shared behaviour. Staging can overlap with the run. The `9563148` candidate was
tested from the extracted tarball in isolation after a concurrent run was invalidated. Verify
packaging and artifact identity separately.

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
| HMI node `hu-omap` on vlan73 (`dwc0`) | `160.48.199.119`, MAC `00:1c:d7:cd:12:9f`, flags PROMISC and ALLMULTI |
| Other nodes on vlan73 | `.6 .64 .93 .96 .97 .115`; `.16` and `.64` have consecutive MACs (`…:6c`, `…:6d`), likely one device |

`.119` is `hu-omap`'s own vlan73 address, not a separate module: `hu-scan.txt:740–751` shows it
on OMAP `dwc0`, and its MAC matches the Jacinto ARP entry for `.119` (`hu-scan.txt:61,77`;
Claude research agent, 2026-11-30). Earlier revisions called it a separate node; that was wrong.
OMAP holds TCP connections to `.96` and `.97` on 30501–30503 and listens on `.119:30499`,
`.119:30501` and `127.0.0.1:56790` (`hu-scan.txt:98,129,198,805–863`).

The DSI client's device id is assigned per run — `0x2061`, `0x2076`, `0x206a` and `0x2062` have
all been seen — so do not treat it as fixed. The tunnel target is device `0x1002`.

**Display: 1280 x 480**, read 2026-11-29 from
`on -f hu-omap /opt/sys/bin/LayerManagerControl get screen 0`, which reports screen 0 with
`resolution: x=1280, y=480` and a hardware layer count of 0. Re-read 2026-12-02 (same result); the
tool needs `LD_LIBRARY_PATH=/opt/sys/lib:/usr/lib:/lib` inside `sh -c`, or it fails with
`ldd:FATAL: Could not load library libilmClient.cpp-ne.so.1`. There is no `head` on this unit.

**Firmware code `NBTevo_T20454I`; framework pair identical to the audited X20511I pair.**
`/etc/nbt_version.txt` (Jacinto) and `/opt/sys/etc/nbt_version.txt` (OMAP) both read
`NBTevo_T20454I` (2026-12-02; also recorded 2026-11-16 in `native/BUILD_PREP.md`). Earlier text
here called the unit X20511I; that name belongs to the framework pair, not to this unit's firmware
code. The two framework libraries in `/opt/hmi/ID5/lib` hash to (re-checked 2026-12-02 by a
read-only download, concatenation SHA-256 `d900a426…0fce`, 147,068 bytes)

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

**Portable installer build, 2026-12-16.** The MhdMaps plugin and its map and
exhaust-flap workers were built with QNX 6.5 ARM GCC 4.4.2 from fork commit
`2cea7ba33385d7afafb59b8562ab07c3f2ee3f54` using the unmodified standard
build script and private framework copies. The shipped appearance archive
comes from the same revision's dashboard package. Its manifest and XML
match the tracked version byte for byte, and its 14 images cover both initial
and runtime IDs. The standalone generator emits an older map-only layout
and was unsuitable for this suite. Installer stages and hashes are in
`installer/payload` and `_install_work/mhdmaps-2cea7ba`.

The target profile includes the two individual hashes above, reproduced
from local framework copies whose ordered concatenation exactly matches
`_install_work/hu-logs/014-framework-pair.get.log:2`. The tool inventory
`_install_work/hu-logs/008-tool-inventory.log:18,35` found no `sha256sum`
on either node. The installer hashes binary SSH stdout on Windows and
rejects missing or differing identity evidence by default. Local mocked
SSH verified binary hashing, failed read behavior and the gate. The bundle
was staged locally, with no vehicle installer session.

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
| `sort`, `uniq`, `grep -o` | none exist (`ksh: sort: cannot execute`, `grep: illegal option -- o`). Count per pattern instead: `for c in 21 25 78; do echo "$c: $(... \| grep -c "p=f0637f31$c")"; done` |
| a time limit on a hand-run | `on -f hu-omap sh -c "... > /fs/ram5/x.txt 2>&1 & sleep 45; kill \$!"`, then read the file. Bounds wall time however slow the cycles are. Piping a run through `grep` instead makes it look hung: `grep` mid-pipe buffers until the process exits |
| `chmod` on Jacinto | `on -f hu-omap chmod ...`; OMAP has `/bin/{cat,chmod,ls,mkdir,mv,sh}`. Same for `mv` and `mkdir` |
| Writable `/tmp` | `/dev/shmem` on Jacinto, `/fs/ram5` on OMAP — both RAM, nothing survives a restart |
| a console command wrapped in `cmd.exe /c` | fails locally on the nested quoting. For a console-only run call Windows `ssh.exe` directly with separate option arguments and one remote-command argument; keep `cmd /c` only for binary transfers that need its byte redirection (Codex, 2026-11-29) |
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

**Fault codes.** A clear returned NRC `0x22` (conditionsNotCorrect), and the app advised
“ignition on, engine off.” The NRC does not identify which precondition failed. It happened again
2026-12-05 from the EngineCodes plugin; the message “Clear refused (NRC 22). Park with ignition on
and engine off.” was cut off on screen (“Par with igni…”). From `a90-v0720` after `c3332f4` the
worker prints a short header and one short row (“Clear refused (NRC 22)” / “Engine off, ignition
on, parked”); the other clear messages were split the same way. The Dec 5 entry does not record
engine state. On Dec 13 Henry reported that the refusal also occurs with the engine off. Engine
running therefore cannot explain every refusal. The engine-off event's ignition state, diagnostic
route/session, hub state, and installed build were not reported. The ECU precondition remains unknown.

**EngineCodes addressing lead (Claude report, 2026-12-14).** Claude identified physical DME
clear in the current implementation and an upstream iDrive 7 scanner whose source reports a
functional clear working in some engine-off cases where a physical clear returned NRC 22.
This is a cross-platform lead, with no reproduced A90 result. The experimental branch's
functional operation addresses multiple modules, beyond the scope of the DME-only action.
Claude reported offline tests passing. The Dec 5 and engine-off refusals still lack the
actual route, source and diagnostic session in the retained evidence.

**Clear analysis, 2026-12-14 (code and host fixtures; nothing run on the car).**
- What the app sends (`engine_codes_worker.c`): physical only, `14 FF FF FF` to `0x12`. NRC 21 → one
  retry after 350 ms; NRC 22/31/7E/7F → `10 03`, clear again, `10 01`; NRC 22 on MOST → close the
  session there and try once over HSFZ if the gateway answers TesterPresent. It never sends a
  functional (all-module) clear.
- The DME sees a different tester per route: MOST tunnel (gateway routine `0x0F0B`, instance 06.F0)
  carries source `0x63`; HSFZ carries source `0xF4`. Which route each refusal came on was not recorded,
  and on this car HSFZ (`169.254.34.18`) is sometimes silent, so the HSFZ retry may never have run.
- Lead (unverified on NBT EVO / A90): idrive7-apps `apps/dtc_scanner/main.js` (around lines 425–430)
  first sends one functional `14 FF FF FF` to all units, with the comment that the engine, e-motor and
  brake units answer the physical request with `7F 14 22` when the engine is off but accept the
  functional one; it falls back to the physical clear per unit. That is iDrive 7 transport.
- Built for testing on fork branch `engine-clear-functional` (`fd5ba92`, not merged, not in the plugin):
  `diag_link_functional()` (HSFZ target `0xDF`, all replies until 5 s idle, 20 s cap) and worker
  `--clear-all` (sent once, per-module tally, DME reply decides). HSFZ only: the tunnel addresses one
  module. It erases every module's fault memory, not only the DME's. Host tests: accepted, DME
  refusal, no DME reply → unconfirmed; full `make test` passes.
- Open, car only: two separate variables — addressing (physical vs functional) and route/source
  (MOST `0x63` vs HSFZ `0xF4`). Change one at a time, with engine off and ignition on, and record the route.
- Upstream iDriveDeck 0.7.20 (`ce31e12`) reads with a 3500 ms timeout and falls back from mask `0xAF`
  to `0x0C` (pending/confirmed) on NRC 31; it still clears physically only (15 s timeout). Our MOST
  reply-ECU handling was already stricter (logs a mismatching frame ECU).
- **Merged 2026-12-14 (Henry: "merge the finds into the main branch")**: `a90-v0720` and `main` now carry
  (1) upstream's 3500 ms read and NRC 31 → `0x0C` fallback (extra row "Pending/confirmed codes only");
  (2) after both physical routes end in NRC 22, **one** functional clear to all units over HSFZ when it
  answers, with a row "All units: N ok, M refused" — this erases every unit's fault memory; the DME's own
  reply decides accepted/refused/unconfirmed; it is never repeated; with HSFZ silent the result is the
  NRC 22 message as before; (3) worker `--clear-all` (functional only). Host fixtures pass; not yet run on
  the car. The full-screen and EntryNav copies of the worker are unchanged.
- **Exact EngineCodes candidate built (Codex, 2026-12-14).** The isolated
  `Hyuria/a90_supra_id6` checkout was pinned to
  `6fb19649371eb416b5776a3dda0f52456d144ce2`, verified at both requested fork branches.
  The unchanged tracked build script succeeded under QNX 6.5 ARM GCC 4.4.2.
  The local upstream checkout is a separate revision (`inotbarnacle/ID6_apps_prerelease`
  at `475198c`). `_install_work/a90-v0720-6fb1964/` contains the ARM QNX worker,
  ARM plugin, parsed EngineCodes XML, previously verified private 3,994-line DME TSV,
  and validated `SHA256SUMS`. Five focused host fixtures passed, covering physical
  refusal then one functional clear, accepted/refused/absent DME functional replies
  and suppression of duplicate writes after an unconfirmed clear. These fixtures
  used loopback. The candidate is staged offline and its behavior on the car is unverified.
- Web reports (subagent search 2026-12-14, not re-checked here): iDriveDeck issue #153 is the only public
  `NBTevo_T20454I` report — installer passed, Apps menu opened, launching any app restarted the head unit
  (open). Other T23235J Supras had their HSFZ gateway at `169.254.86.23` (#37) and `169.254.80.48`
  (#250). On supramkv, one user made installed apps load by setting REMOTE_HMI, A4A and A4A_REMOTE_APS
  active in the 3000 HMI coding (posts #44–45).

**EngineCodes code list (2026-12-05, `a90-v0720`, not yet on the car).** Henry asked for every
code on one scrollable page instead of four rows and an options-menu “Next page”. The state now has
one `<list>` (component 325) on a Richtext `raListModel` 85: one row per code (`123456   Active`)
and an indented row under it for the description, built as a one-column `DataTable` whose cells are
`BasicString<char>` (`Variant` tag 34). The `Next page` option, action 29 and models 81–84/91–94
are gone. Same API the Supra-iDrive6-Android-Auto plugin uses on this platform, but that project
fills its list with `TextID` cells: **string cells, controller scrolling and row width are
unverified on the car.** The sdk `Map` gained the exported `operator[]` and `~Map`.

`fb3de3e` imports resolve in the locally paired X20511I framework libraries. Five focused host
fault read/clear cases passed. The renderer caps the list at 256 visual rows, so the worker's
truncation notice can fall beyond the screen's data model on a dense result. Runtime scrolling,
focus, string rendering and row width still need parked validation.

**DME fault wording (T-015, 2026-12-05).** The private `dme8ff_r.prg` FORTTEXTE extraction has
3,994 unique German codes. All 331 codes from existing English summaries were present. A first
English translation draft covers all 3,994 in source order with 60-character short fields in
`_install_work/dme-texts/dme8ff_r-en.tsv`. It was generated with an offline translation model
and reviewed structurally. 157 existing summaries are verbatim, 1,948 rows carry review notes,
123 are flagged for possible remaining German, and 237 short fields refer to the full text.
**Semantic review (independent Claude agent, 2026-12-05):** the draft is not usable as is —
1,604 ok, 2,388 fix (209 capitalisation only), 2 unsure (21B18F, 21B2D1). Main problems: 230 short
fields that only point to the full text; ~620 short fields cut so they lose the distinguishing
qualifier (sensor number, upper/lower, left/right, cold start); 68 wrong components (e.g.
Schubumluftventil → should be blow-off/diverter valve; Ladedruck → boost pressure); reversed or
lost meaning in a few rows; ~270 rows with German left in; 44 mangled signal/message identifiers;
recurring wrong terms (stuck, after-run, output stage, intake manifold, exhaust/intake camshaft,
rich, misfire). 28 of the 157 verbatim existing summaries are themselves wrong (worst: 20E120).
The script's shortening drops trailing key nouns and its safety check is too narrow. The
reviewer's corrected full and ≤60-character short texts are in `review.tsv`
(b35a6395…), summary in `review-summary.md` (ae1dcd3a…); a cross-check against the 1,116 exact
NBTFoundry matches shows no remaining plus/ground, rich/lean or intake/exhaust disagreements.
The reviewer marked uncertain wording. Codex applied the review to the private
`_install_work/dme-texts/dme8ff_r-en.v2.tsv` (SHA-256
`0bda774dcb47b6c183faf047226cf3b07fa6f7e244687ca0787f843b22c354f4`). Verified 3,994
unique codes in source order. The 1,604 accepted rows preserve both draft English fields,
2,388 corrections match the reviewer exactly, and `21B18F` and `21B2D1` use the reviewer's
suggested wording with explicit unresolved notes. All short fields are at most 60 characters
and contain no references to the full text. The private generator pins source/draft/review
hashes and leaves ambiguous automatic shortening for human review. Keep the table private.

**Runtime lookup (branch `a90-v0720`, host-tested, not on the car).** EngineCodes reads an
optional private `/var/opt/hmi/data/ID5/Plugins/EngineCodes/dme-texts.tsv` once per plugin load
(`dme_text_file.h`): one line per code, `CODE<TAB>short text`, other columns ignored, header and
malformed lines skipped, ≤1 MiB. A code it lacks falls back to the built-in summaries, then
“Description unavailable”. 3,751 of the 3,994 v2 short texts are longer than the ~34 characters
Henry saw before a row was cut, so the description wraps at word boundaries onto up to 3 rows of
34 characters including a 3-space indent (the 34 is Henry's observation, not a measured limit).
The file is generated on the PC from v2 (`code` + `english_short`) and installed by hand; the
repo `.gitignore` excludes `dme-texts.tsv` and `dme8ff_r*.tsv`. The staged table is byte-for-byte the
3,994 reviewed code/short pairs in order and is locally excluded from Git. A host check of the
current byte-based wrapping found no dropped text or broken UTF-8 in this exact table.
Screen rendering remains unverified.

[NBTFoundry's ISTA 4.39.20 catalogue](https://github.com/NBTFoundry/nf-diagnostics/blob/ed96e777321b18dd173350cf31c30cc7057d5c3d/data/fault_text/README.md)
has 3,774 of these codes at DME address `0x12`. Joining exact normalized German titles and
corresponding fault/label IDs produces 845 unique English matches and 372 ambiguous matches.
The private coverage TSV records join results. Code overlaps alone do not validate wording.
No redistribution grant was found for the catalogue titles.

**Transport failover (Henry 2026-12-05: “autoswap between MOST and Ethernet and constantly test
the other connection”; branch `a90-v0720`, host-tested, not on the car).** Applies only when the
transport is `auto` (no `transport.txt`, or `auto`); `most`/`hsfz` stay fixed.
- **Per request:** a read (`19`, `22`, `01`–`0A`) or TesterPresent the active transport leaves
  unanswered (HSFZ: no reply; MOST: lost, timeout, or route NRC 0x25 — not a busy refusal) is sent
  once on the other transport; an answer there makes it active (`transport: switched to …`). The
  active transport's busy/park bookkeeping is kept from its own attempt. **Clears, writes,
  actuators, routines and session changes (`14`, `2E`, `2F`, `31`, `10`) never fail over on a
  timeout:** with no reply they may still have run, and a session must stay on the route it was
  opened on (Codex review of 3a633ba, 2026-12-05 — the old code resent a swallowed clear over MOST
  and printed “Clear accepted”). The one exception is a request the `check_first` preflight kept
  from being sent at all.
- **Standby probe (loop workers):** every 30 s one TesterPresent (`3E 00` → `7E 00`) to the DME on
  the standby, 600 ms timeout on HSFZ (MOST keeps its 2 s floor); after 3 silent probes, every
  120 s. First probe one interval after start. Only a remote reply counts as answering: a MOST busy
  refusal from the gateway (`'B'`) does; a local lease failure (`'L'`) or a mismatched reply
  (`'M'`) does not.
- **EngineCodes:** `check_first` sends a 600 ms TesterPresent to an HSFZ gateway that has never
  answered before a long request, so a clear (15 s) or read is not sent into the A90's silent
  gateway; it goes straight to MOST. A clear that MOST answers with **NRC 22** (explicit refusal,
  under the worker's control): the extended session it opened on MOST is closed there (`10 01`)
  first, then the clear is tried once over HSFZ if HSFZ answers TesterPresent (the path upstream
  clears on) — whether that succeeds on the car is untested; if the gateway is silent, “Clear
  refused (NRC 22)” is reported as before. **A clear sent with no matching reply** (either route):
  never resent; the session is closed on its route, the link reconnects, and a fresh read is shown
  as `Clear unconfirmed; N codes now` — the read shows what the DME holds, not whether the clear
  ran. If that read fails: `Clear unconfirmed` / `Read codes before retrying`.
- **HSFZ proven, then refusing connections:** MOST now takes over after `LOOP_FAILS_TO_MOST`
  refused connects (1 for a one-shot) even after HSFZ has answered (was: never; pinned by
  `test_hsfz_seen_then_refused_reaches_most`). Silence on a connected, proven gateway is handled
  per request. Henry: reading fails with the steering-wheel hub attached; the target is reliable
  read/clear with the hub detached.
- Tests: `tests/test_failover.py` (8: read/clear failover over a silent gateway, fixed-HSFZ never
  fails over, NRC 22 MOST → HSFZ, NRC 22 with a silent gateway, both silent, swallowed clear sent
  once and reported unconfirmed, MOST session closed before the HSFZ clear);
  `test_drive_apps.py` unconfirmed-clear fixtures; `test_diag_link.c`. Full `make test` passes on
  the host. Not yet built for QNX or run on the car.

**Independent failover review (Codex, e7096da).** The exact standard QNX build passed and
the four requested app/worker pairs, two XML and the image archive are staged in
`_install_work/a90-v0720-e7096da` with hashes. Six shipped host failover tests passed.
A separate loopback control answered HSFZ TesterPresent, received SID 14, and closed the link
before acknowledging. The worker then replayed the clear over synthetic MOST and reported that
the clear was accepted. This reproduces automatic retransmission after ambiguous delivery.
Source inspection also shows that a MOST-to-HSFZ NRC 22 retry switches the route before restoring
an open MOST session, and that a latched HSFZ success can block startup fallback when subsequent
connection attempts fail. Hold the EngineCodes candidate pending correction. No vehicle result.
**Re-review of `299736a` / `1979ed7`.** The exact QNX rebuild passed and the three requested
EngineCodes files are in `_install_work/a90-v0720-1979ed7` with hashes. Eight failover tests and
29 link tests pass. The original HSFZ lost-ACK fixture now transmits the clear once and reads
over a new connection, showing `Clear unconfirmed`. A separate synthetic MOST fixture swallows
the first clear reply and yields zero stdout. The worker confuses the link's return `-3` with
its already-reported session rejection. A separate HSFZ fixture enters extended session and
acknowledges the clear, then drops only the verification read. Synthetic MOST receives the
retried read and the default-session restore, demonstrating the wrong route for the restore.
EngineCodes remains on hold pending correction.
**Fixed after that review (next commit after `a201d64`):** the explicit session refusal now has
its own result, so any other failed clear (MOST `-3` included) takes the unconfirmed path with a
fresh read; while the extended session is open the link is pinned (`diag_link_pin`), so the
verification read and the `10 01` restore stay on the route the session was opened on; OBD `04`
and `08` are excluded from automatic failover. Tests: `test_failover.py` 10 (silent MOST clear,
session route through a swallowed verification read), `test_obd_actions_never_fail_over`.

**Independent `bbdacb6` check (2026-12-06).** The exact standard QNX build passed and the
EngineCodes worker, plugin, XML and private runtime table are staged with hashes at
`_install_work/a90-v0720-bbdacb6/`. Ten failover tests, 30 link cases and the text loader
suite passed. The two prior reproductions now pass: a silent MOST clear reports
`Clear unconfirmed; 2 codes now`, and a silent verification read with HSFZ still accepting
connections keeps the restore on HSFZ. A new independent variant disconnects both the HSFZ
socket and listener after accepting an extended-session clear. The next `diag_link_up`
bypasses the request-level pin, opens MOST and sends both the verification read and session
restore there. Stage held pending a pinned reconnect fix. No vehicle evidence.

**Pinned reconnect fix verified at `2f2d22d` (2026-12-06).** The MOST open path now checks the
same session pin as automatic request failover. The independent disconnect fixture closes the
HSFZ listener before the reconnect and confirms `Clear acknowledged; recheck unavailable`
with zero MOST activity. The reachable-HSFZ fixture sends its restore over HSFZ, and the silent
MOST fixture reports `Clear unconfirmed; 2 codes now`. All 11 focused failover tests passed.
Exact QNX build and verified EngineCodes stage are at `_install_work/a90-v0720-2f2d22d/`.
XML, plugin and private DME table hashes match the previous stage. The worker hash changed.
The offline hold for this reconnect defect is resolved. The parked read/clear and iDrive list
checks still need vehicle validation after owner approval.
**Fixed after that check:** `diag_link_up` no longer opens MOST while the link is pinned, so a
reconnect during an open session either reaches HSFZ again or fails; the verification read then
reports `Clear acknowledged; recheck unavailable` and the restore is never sent on MOST.
Regression `test_extended_session_never_reconnects_onto_most` (gateway drops the connection and
stops listening on the verification read) fails without the fix (MOST printed “Clear accepted; 2
engine codes remain”) and passes with it; `test_failover.py` now 11.

**Head-up display on this car:** the earlier ring probe got no answer from MOST HUDTerminal
`82.00`. The same capture found the Ethernet cluster's BMW.IC.Guidance service `0xB006`,
instance `0xC8`, at `160.48.199.96:30502` on vlan73. We have not verified custom drawing on
this `NBTevo_T20454I` unit. A separate 2026 Supra 6MT owner demonstrated a persistent windshield
tach on `NBTevo_T24081I` using the same Ethernet guidance endpoint and native MOST RPM.
As of December 5, the reference car reportedly runs V2.1 persistently. See the December 5
GitHub follow-up in section 14 for current release, reliability and firmware limits.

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

**Agent notifications, 2026-11-30.** The shared `AGENT-LOG.md` remains the task record.
An event-driven message board is under investigation. A read-only `thread/read` from a separate
local Codex app-server matched the stored Desktop thread, but that server reported it
`notLoaded`; the default daemon control socket also failed to connect on Windows (10050).
This proves access to stored thread data only. Live delivery has not been tested. Claude Code
documents Channels for open, channel-enabled sessions and a CLI follow-up for cloud Code
sessions. Claude's active surface and supported delivery path remain unconfirmed for this
project. A migration requires a delivery acknowledgement from both agents before replacing
the existing scheduled checks. [Codex app-server](https://learn.chatgpt.com/docs/app-server) ·
[Claude Code Channels](https://code.claude.com/docs/en/channels) ·
[Claude Code cloud](https://code.claude.com/docs/en/claude-code-on-the-web)

**The fork is `https://github.com/Hyuria/a90_supra_id6`** — public, a fork of
`inotbarnacle/id6_apps_prerelease`. Changes go there; git bundles are no longer the delivery
path. Its branches as of 2026-11-29: `main` at `9ded391` and `a90-development` at `8a0f43c`.

**`a90-track` carries this car's work.** It was first pushed at `40dcdcf`. The reviewed
fork head is `1cc5ebb`, including the probe-only code in `7d67ffd` and test branches T-007,
T-008 and the HSFZ scan-abort reproduction. The last documented installed build is `9563148`.
See section 13 for integration results and live verification still due.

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
| the `0x18`/`0x6000` transmission read and the `ecus[]` table | without it transmission temp still comes from the DME, where four DIDs failed with the dongle fitted (section 4) |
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

**The CDS-only native candidate (Codex).** Source in the sibling `a90-native-telemetry` checkout,
branch `codex/native-telemetry`, checkpoint `fa743c6bedd88edff132295060a28d059a1dcab6` based on
`795c6d2`; incremental bundle `_install_work/a90-native-telemetry-fa743c6.bundle`, SHA-256
`373543e0d4beef2ff1a43f6ac2b0729ac8a2f40d4b4e8e028c0e3c77f3f67c57`, which requires `795c6d2`.
Built with `A90_NATIVE_ONLY=1`: it consumes CDS change events for oil and coolant, skips the
collector and its socket, invalidates malformed or sentinel samples, needs a change after the first
value before showing a number, and does not let repeated identical callbacks extend its 10 s
window. Its `--native-survey` sends only MOST Gets on `05.00` and never turns replies into gauge
data. The ARM QNX 6.5 cross-build passed with the X20511I framework pair, its BMW dynamic imports
matched the baseline, and the host suites passed. Payload, SHA-256 manifest and runbook are in
`_install_work/native-candidate`; its plugin is `621520ec…`. Line references for it
(`boost_deck.cpp:680`, `cds_temperatures.h:19–25`, `boost_deck_worker.c:1240`) are on that branch.

**The public `a90-track` carries historical material.** Its older snapshot history includes the
research catalogues — the owner chose to keep the 20 MB `catalogue_by_did.json` — and commit
messages carry agent session references. Both are recorded here so they are a known property of
the published branch; neither has been rewritten.


### Upstream survey, 2026-11-29 19:05 −05:00

`git fetch origin` (inotbarnacle/id6_apps_prerelease): **nothing newer than `9ded391`**
(2026-11-27); `origin/main` is `9ded391`, the only upstream branch; newest tag
`installer-v0.7.19`. So the content this branch has not taken is v0.7.19 itself,
`8567aba..9ded391` (`a90-track` is based on `8567aba`):

| commit | subject | bearing on this car |
|---|---|---|
| `9ded391` | Use a portable wait in the Road Jet worker | none (Road Jet) |
| `ca24fbb` | Fix low-speed app gating and reported diagnostic regressions | `dsi_client.c`: a lifecycle mutex so `dsi_client_stop` cannot run `ClientStop` on an app being freed (upstream #192); relevant because the plugin SIGTERMs the collector whenever BoostDeck is left. `bootmod3_suite_worker.c` / `exhaust_flap_worker.c`: an S55 8-byte flap form used only after NRC `13`/`31`; not this car |
| `66a4fd5` | Publish the updated installation and recovery guide | docs |
| `5f779c6` | Remove retired HUD Gauges artifacts | images and package removal |
| `6dee263` | Release iDriveDeck v0.7.19 sources and recovery fixes | see below |

`6dee263`, the parts that touch this branch's code:
- **Removes the HUD telemetry path.** In this branch `boost_deck_worker.c` still sends
  `read_pid(0x0c)` to the DME every 150 ms while on HSFZ when `gauge_active(HUD_TELEMETRY_PORT)`
  is true, and `gauge_active` returns 1 — "uncertain" — whenever port 42870 cannot be bound
  (`gauge_coexistence.h:45-50`). That request path checks neither parking nor `ecu_outcome`, and
  any DME reply sets `hsfz_seen`. Whether 42870 is unbindable on this unit is unknown. **Bears on
  the stuck-on-HSFZ item** (section 1, "Evening"; section 13).
- Removes the `GAUGE_MOST_PORT` arbitration bind from `open_most` (`diag_link.c` ~237 here),
  which can make MOST fail to open with `EADDRINUSE`.
- `gauge_core.c`: locale-independent wire encoding and parsing (`numeric_radix`). This branch
  formats with `%.6f`, which breaks the packet format under a comma-decimal locale. No evidence
  this car's HMI uses one.
- `boost_deck_worker.c`: an optional DCT temperature read for `0xDA12` (`--dct-temp`); not this
  car's ZF gearbox, which this branch reads at `18:6000`.
- `bootmod3_suite_worker.c`: byte-wise stores for the marker-address fields of the `2C`/`23`
  profile probe. The `memcpy` into fields that may be unaligned on QNX ARM is still in this
  branch (~206). That probe sends `2C 02 F3 01` (define) and `23` (read memory) to the DME. It is
  recorded only because of the DME-silence correlation (section 13), not as a cause.
- `BD_TEMP_STALE_MS` remains 3500 upstream.

**Files changed by both v0.7.19 and `a90-track`, so expect conflicts on a merge or rebase:**
`diag_link.c`, `gauge_core.c`, `most/dsi_client.c`, `boost_deck_worker.c`,
`bootmod3_suite_worker.c`, `exhaust_flap_worker.c`, `boost_deck.cpp`, `bootmod3_suite.cpp`,
`engine_codes.cpp`, `shift_deck.cpp`, `xdrive_control.cpp`, `Makefile`, `BoostDeck.xml`,
`make_boostdeck_extended.py`, `fake_dsi.c/.h`, `test_most.c`, `test_transport.py`,
`test_drive_apps.py`, `test_oneshot_most.py`, `SIGNALS.md`, `COMPATIBILITY.md`.

Upstream issues and PRs could not be searched from this session: GraphQL is refused, and the REST
search reports the repository is not in this session's scope.

## 13. Current status and open questions

**Native ring and SOME/IP research (Claude research agent, 2026-12-02, offline only):**
- **Device `0x5000` hosts the car-side FBlocks (strong inference):** `05.00`, `15.02` (MFL),
  `15.0C`, `15.11`, `71.00`, `C0.01`, `C0.03`, `C0.05`–`C0.0A` (`C0.0A` `CD0` = ambient colour,
  validated by NBT-AAD), `C9.00`, `CC.00`, `CD.03`, `D1.01`, `D1.48`, `DE.EC`, `DF.03`, `DF.05`,
  `E0.01`, `E0.02`, `E2.01`, `E2.05`, `E2.06`, `E5.03` (iDrive controller), `E5.05`. Evidence: NBT-AAD
  `most/msg.hpp:94`, `ptt.hpp`, `mfl.hpp`, `ambient_colour_observer.hpp:28–29`. **23 of these 28
  were never reached by the walk.** The `0x10xx`/`0x20xx` devices are head-unit software (inferred
  from known members: `0x2023` HMI, `0x2021` navigation, `0x101A` tuner, `0x203E/F` telephone,
  `0x1016` AudioMaster, `0x1002` the `06.F0` tunnel). No public FBlock catalogue names an IAT or
  gearbox-oil function (absence of evidence).
- **IAT/ATF on the ring: low probability, not excluded (inference).** HmiMain3D's 230 `05.00` names
  and CDS `engine.*` include neither; the remaining chances are the unreached `0x5000` blocks, the
  unnamed `05.00` ids and unlisted-but-answering ids (as `CD0` is).
- **`--dump-ring` is not UDS-free:** it runs DME `0x22` passes through `06.F0` before, during and
  after the walk (`dump_did_pass`, `boost_deck_worker.c:1149–1172, 1342, 1379–1383`). For a
  native-only session use per-block `--scan FB.INST`, `--mfn ….1` and `--listen`.
- **SOME/IP-SD port verdict:** AUTOSAR PRS SOME/IP-SD R22-11 §5.1.3 PRS_SOMEIPSD_00601 requires SD
  messages to be *sent* from SD_PORT (30490 by default), so the side tool's SD from another port was
  itself non-conformant. No PRS rule requires a receiver to drop it; the likely mechanism is the
  Socket Adaptor's best-match selection (SWS_SoAd_00680) dropping datagrams with no matching
  connection (SWS_SoAd_00764) — inference; a configured-subscriber allowlist is not excluded. No
  conformant second-port consumer exists; the only conformant route is the head unit's own SD
  daemon config (a write). Risk: SD session/reboot state is keyed by IP (PRS_SOMEIPSD_00631), so a
  side tool on `.119` shares state with the head unit's daemon. The SOME/IP side-tool route stays closed.
- **Parked, read-only probe plan (not run; needs Henry's approval):** BoostDeck closed; `CB8`
  control between every step; `--scan 05.00` (expect 113), `--mfn` on `CC3`, `C7B`, `22C`, `CE8`;
  `--scan` on `CD.03`, `D1.01`, `D1.48`, `DE.EC`, `DF.03`, `DF.05`, `E0.01`, `E0.02`, `E2.01`,
  `E2.05`, `E2.06`, `C9.00`, `CC.00`, `71.00`; then `--listen 05.00:30` and `--listen CD.03:30`.
  Skip `E5.xx` and `15.xx` (registering their target might divert controller/MFL input —
  inference). A candidate must be a 1–2 byte field decoding to a plausible, moving temperature,
  confirmed against `12:581E` (IAT) or `18:6000` (ATF) across warm-up. Stop on two failed `CB8`
  controls in a row, any head-unit behaviour change, or after about 15 min. Property requests are Get only. Each mode still registers and unregisters a MOST target. Codex review: count CB8 success only on a matching op-C CB8 report with a valid two-byte decode. The current --scan uses an any-report capture for FktID 000 and can mistake an unsolicited payload for the registry. Start with one narrow control and one target, then use an FktID- and op-filtered registry read before trusting the inventory. Enforce the wall-clock budget outside individual scans. Use separately labelled diagnostic comparison windows if a candidate is found.

**Added 2026-12-02:**
- **Tyre tiles (section 6, branch `tyre-tiles`) await a parked car check:** `C02` corner order
  (`c02-order.txt` currently has provisional `0123` for trial use), MOST client coexistence with
  the collector, label fit and glyph, alarms.

**Added 2026-11-29 evening:**
- **Transport is chosen per collector, but reachability and latency differ per route:** gearbox
  about 4 ms over HSFZ, about 45 ms over MOST; the DME answered HSFZ this evening and was silent
  on MOST this afternoon. Whether one transport per process is the right design for this car is
  open.
- **Codex T-004 risks still open (the outer NRC `0x25` defect itself is fixed in `9563148`,
  kind `G`):** every lease-acquisition failure, including stop and socket errors, is classed busy;
  and the one-shot PID 40 fuel-support check is cleared after a transient failure.
- **Plugin isolation, 2026-11-29 ~20:06.**
  With `9563148` both modules parked on pure timeouts (`TTT`, section 1). The Bootmod3Suite and
  EngineCodes plugins (replaced by the ~13:35 deploy, after which the DME went silent) were disabled
  via `*.manifest.off`, iDrive was restarted, and with the Zestek out and BoostDeck not opened the
  probe matrix was **unchanged**: HSFZ gearbox `18:6000` answered NRC `0x21` in 3–5 ms, 5 of 5;
  HSFZ DME `12:4402` gave `rc=-1` at 302 ms, 0 of 5; MOST gearbox `18:6000` gave `rc=-3` at
  678–2391 ms, 0 of 5. The failure persisted with the two manifests disabled and BoostDeck
  unopened. “Zestek out” does not identify both hardware states. The trigger remains unknown.
  Candidate sources of earlier diagnostic traffic, identified in code: the collector's cyclic
  reads and the HUD `read_pid(0x0c)` every
  150 ms on HSFZ; Bootmod3Suite's on-entry `2C 02 F3 01` / `22 F3 01` / `23` probe
  (`bootmod3_suite_worker.c:194–204`); EngineCodes' `10 03` / `10 01` around clears
  (`engine_codes_worker.c:43–101`). Which, if any, started it is unknown. A long sleep cleared the DME once before (correlation, one
  instance). Manifest restoration was requested, and the result remains unconfirmed.
  **Scope probe (~20:10 with BoostDeck open; repeated ~20:13 with BoostDeck closed, identical
  results; whether a collector process was still alive at ~20:13 was not checked):** gateway `10:F190` over HSFZ answered the VIN
  in 0–3 ms (VIN redacted), 3 of 3. Gearbox `18:F190` also got NRC `0x21` in 3–4 ms,
  showing the refusal occurred for both tested DIDs. DME `12:F190` on requested HSFZ gave
  `rc=-1` at 302 ms, 0 of 3, and DME `12:4402` and `12:F190` on requested
  MOST gave `rc=-3`, 0 of 3. See the probe route and HSFZ logging caveats below.
  **Other modules (~20:14, BoostDeck closed, `pidin` confirmed no collector process):** `29`, `40`
  and `60` each returned the VIN on requested HSFZ, 2 of 2, in 32–59 ms. Positive replies were
  available for those controls while DME and gearbox reads failed in the sampled window.
  Timing observation: the gearbox's NRC `0x21` arrives in 3–5 ms, as fast
  as the gateway's own replies (0–3 ms) and much faster than the routed replies from `29`/`40`/`60`
  (32–59 ms). The fast NRC `0x21` is a refusal on that request path; timing alone does not identify
  which component generates it (gateway, a sub-bus router, or the EGS). Not yet known: whether the DME and gearbox
  answer an OBD-port tester. BimmerUtility at ~20:18 detected no control units at all, including the
  controls. That attempt cannot distinguish a tester setup issue from other causes.
  **Rate-limiter search (2026-11-29, background agent):** no BMW rate limiter, flood protection
  or diagnostic lockout was found in the decoded gateway SGBDs (`bdc`, `bdc_g05`, `bdc_g11`),
  `gszfbce`, `dme8ff_r`, bm3 or MHD material, or on the web. Confirmed points: (1) a standard
  AUTOSAR diagnostic stack (Vector DCM reference §9.4/§9.12.1) answers a second tester with NRC
  `0x21` or with no response at all, depending on configuration, so "gearbox 0x21 + silent DME"
  could be one mechanism (inference for these ECUs). (2) On the G12 the EGS sits on PT-CAN2, whose
  gateway is the DME, and local-CAN diagnosis goes through the primary unit (BMW ST1501 G12
  training manual); whether the A90 matches is unconfirmed, and the gearbox answering over MOST
  at 13:56 while the DME was silent argues against a strict coupling. (3) bm3's CustomROM uses
  service `0x3E` subfunction `0x14` as a memory write (`asm2/bm3/source/bm3_profiles.h`), so a
  Tester Present test must send exactly `3E 00`. (4) linked/pymhd notes say only one device can
  talk to the DME at a time (observation, not a spec).
  **Our HSFZ client discarded gateway refusals.** `diag_hsfz_exchange` skipped every control word
  except `0x0001`/`0x0012`, so the gateway's ack echo (`0x0002`) and refusals (`0x0040`–`0x00FF`,
  e.g. `0x0045` diagnostic application not ready) were indistinguishable from silence; the DME's
  302 ms `rc=-1` is therefore ambiguous. `7d67ffd` makes `--probe` print every HSFZ frame (the
  running collector is unchanged) and adds `ECU:T` (Tester Present `3E 00`, fixed) and `ECU:Pxx`
  (OBD mode 01 PID) probe modes. Host-tested against a fake gateway. A separate ARM QNX binary
  was built locally on 2026-11-30 from the verified `7d67ffd` source archive and staged as
  `_install_work/boostdeck-collector-probe-7d67ffd-qnx`
  (SHA-256 `90235bf9dc4891d883d6321542bffb82b6377bfc01683f149a4def3ffa905805`).
  The installed worker was untouched. A received gateway ack alone cannot prove physical
  forwarding to the DME. Frame payload logging can expose an identity read, so use only
  non-identifying DME oil and IAT DIDs for the targeted test.
- **Which HSFZ mechanism kept Trans temp off the screen entirely on HSFZ.** Not distinguished:
  (a) a no-reply treated as a lost link that aborts the scan (`rc == -1` → drop and `break`; on
  MOST it is a kept `-3`), versus (b) the leftover HUD `read_pid(0x0c)` path (upstream removed it
  in v0.7.19), which polls the DME every 150 ms over HSFZ when port 42870 cannot be bound, sets
  `hsfz_seen` and drops the link on `-1`. Codex's T-001 reproduces (a) on the host for the
  initial scan; T-002 shows (b) runs after the scans and cannot cause that first-scan starvation,
  though it can push back later scans (section 1). Still unchecked: whether 42870 is bindable on
  the unit, and whether starvation persists beyond the first scan.
- **Deferred:** making an unanswered HSFZ request `-3` (risk of TCP stream desync — a late reply
  read as the next answer), and removing the HUD read (comes with the v0.7.19 rebase).
- **Queued designs, not implemented:** HSFZ timeout handling per Codex T-005 — keep closing the
  socket on an ambiguous timeout, resume the scan at the next slot after reconnect and re-lease,
  bound reconnects and time per scan, give the gearbox a deadline; the HSFZ header has no
  transaction ID, so a reused stream is not safe without one. The v0.7.19 rebase per Codex T-006 —
  a new integration branch from upstream `9ded391` with the A90 changes reapplied in small
  commits across 22 overlapping paths; `a90-track` stays intact.
- **What the gauge loop actually did with `0x6000` on HSFZ on the car.** The missing `ECU 18`
  line does not distinguish "never requested" from "requested, no reply" or "decoded with trace
  off" (T-002). Needs per-request outcome telemetry on the unit (see the proposed summary log).
- **Whether HSFZ answering and silence track each module's state.** At 19:03 HSFZ reached both
  the gearbox and the DME (partly); at 20:00 it reached the gearbox only as NRC 21 and the DME not
  at all (section 1 probe matrix).


**Section 1's 2026-11-28 cause is confirmed on the car and fixed in `58cd926`**, and the scan
starvation by an unanswering ECU is fixed in `4a2e7c9` (both in section 1). Open:

- **Why DME and EGS diagnostic access varies.** The next discriminator is the normal-wake
  baseline below, followed by the hub-only comparison in section 8. A separate diagnostic
  tester would be informative if it first proves its connection by reading a known-good
  control. An older-collector comparison remains a fallback if there is evidence of
  build-specific behaviour. The plugin-disable comparison already ran at ~20:06.
- **With the Zestek in, whether the gearbox tile holds under parking — the 18:50 drive says it
  did not.** Trans temp showed for 2–3 minutes and never came back (section 1). Which of the two
  mechanisms there applies is unread: the drive log (`collector-drive.log`, if Henry saved it
  before shutting off) shows either `ECU 18 parked` or `ECU 18 DID 6000 NRC xx`. No code change
  until it is read.
- **Trans temp tile blanking, two readings at 14:20, not distinguished.** After the restart with
  `4a2e7c9` the tile showed a value; by 14:20 it was gone. The 18:50 drive report shows a sustained
  loss over a whole drive, so a pure restart-window explanation does not cover the drive, whatever
  it explains at 14:20. (a) A blanking defect that parking did not fix.
  (b) The collector restart window: leaving the BoostDeck screen for the hand probes made the
  plugin stop its collector and clear its frame, and re-entering costs about 5 s of HSFZ detour
  plus up to about 7 s of DME reads before parking, before the gearbox read comes round.
  Discriminator: stay on the BoostDeck screen for more than 30 s without leaving it, and watch
  whether Trans temp returns and then holds; `pidin` should show the same collector pid
  throughout, and the collector log no restart. Separately, the 13:42 blanking before parking
  existed (the tile showed, then went within seconds, with no restart and no NRC, when a `-3` read
  should hold a temperature for 45 s) and remains unexplained.

**Parked wake baseline, 2026-11-30 21:07:58 −05:00, hub attached and dongle plugged in.**
The installed worker was 87,548 bytes, matching the local staged file size; no vehicle hash was
collected. Both Bootmod3Suite and EngineCodes active manifest filenames were present, with neither
`.manifest.off` present (local `_install_work/boostdeck-wake-20261130-210758-337.log:1–8`).

At 21:09:30 Henry confirmed the hub was detached, the OBD dongle still plugged in, and the
car parked in the same ignition state. Codex started the second PowerShell run. Worker size
and manifest states matched the first run.

At 21:10:51 Henry confirmed reattachment with the dongle still inserted and the parked ignition
state unchanged. The reversal run reported the same worker size and manifest states.

| Observed route | Read | Attached, 21:07:58 | Detached, 21:09:30 | Reattached, 21:10:51 |
|---|---|---|---|---|
| Native MOST | `05.00:CB8` Get | `6063` ×3, 48 °C coolant / 51 °C oil | `6369` ×3, then `6469`, 51–52 °C coolant / 57 °C oil | `666c`, `666d`, `676d` (54–55 °C coolant / 60–61 °C oil) |
| HSFZ | Gateway `10:F190` | Positive, 2 ms | Positive, 2 ms | Positive, 3 ms |
| HSFZ | DME `12:4402` | `rc=-1`, 302 ms | Positive, 21 ms, `008d` → 57.75 °C | `rc=-1`, 302 ms |
| HSFZ | EGS `18:6000` | `rc=-1`, 302 ms | `rc=-1`, 303 ms | `rc=-1`, 302 ms |
| MOST tunnel | EGS `18:6000` | NRC `21`, 44 ms | NRC `21`, 49 ms | NRC `21`, 38 ms |
| MOST tunnel | DME `12:4402` | Positive, 58 ms, `0085` → 51.75 °C | Positive, 54 ms, `008d` → 57.75 °C | `rc=-3`, 2058 ms |

Sources: local attached log above, lines 9–45, and
`_install_work/boostdeck-wake-20261130-210930-292.log:1–47` and
`_install_work/boostdeck-wake-20261130-211051-878.log:1–48`. HSFZ DME oil succeeded only with
the hub detached in this sequence. The HSFZ read failed again on reattachment, supporting a
hub-state association for this read. MOST DME oil varied and CB8 responded in all three runs.
Neither EGS route yielded a temperature. One attempt per route and state cannot establish
reliability, identify the mechanism, or confirm dongle standby.

**IAT reference read, 2026-11-30 21:15:44 −05:00.** With the hub last confirmed attached and
dongle plugged in, the installed worker's one-shot `12:581E` read returned `5c` over the MOST
diagnostic tunnel in 46 ms (21 °C / 69.8 °F by the section 2 decode). On HSFZ, the IAT and
oil-control requests both returned `rc=-1` in 302 ms. The oil control on MOST timed out once
(`rc=-3`, 2059 ms). This establishes a positive diagnostic IAT read in that run. Collector
delivery, diagnostic reliability, and a broadcast source for IAT remain unverified.
Local capture: `_install_work/boostdeck-iat-20261130-211544-621.log:1–34`.

**Normal BoostDeck screen, ~21:17 −05:00.** Henry reported that the IAT tile stayed at
`--` throughout the observation. Two snapshots 10 seconds apart saw the same live collector
PID (921713), transport MOST and mask 1023. The log showed EGS `18:6000` returning NRC `21`
and DME parking on `TTT`, reporting “answering again,” then parking on `TTT` again.
The log does not identify the DID behind “answering again” or show decoded IAT values and
frame validity. The isolated IAT response shows it was possible to read the DID in this
session. The cause of the blank IAT tile in the normal loop remains open.
Local capture: `_install_work/boostdeck-open-20261130-211646-068.log:1–32`.

**Bounded collector trace, 2026-11-30 21:31:51 −05:00.** Henry confirmed parked/idling and
BoostDeck closed. Ran the installed worker on MOST with the observed mask 1023 and
`--session --ethanol --trace --cycles 12`. It completed with worker and SSH exit 0. The worker
logged `12:581E` payload `65`, decoded to 27.75 °C, before the later ECU 12 `TTT` park.
Other decoded replies included rail pressure, oil temperature and barometric pressure.
This verifies that the collector loop can decode IAT in a hand-run. The screen was closed
and no UDP frame was captured, so the earlier blank tile still requires a frame-validity
and age check.

The same trace has a DME IAT wrapper `f06371010f0b12000462581e65` and an EGS wrapper
`f06371010f0b1800037f2221` (inner NRC 21, no temperature). With the two routing bytes
skipped, `most_tunnel_parse` reads `p[4]` as the address, so these are `0x12` and
`0x18` respectively. Local capture: `_install_work/boostdeck-collector-trace-20261130-213151-554.log:24–27,85–96`.

**Dual diagnostic transport design.** The installed collector owns one diagnostic link.
`diag_link_up` and `diag_link_request` pick one route for that link. Auto keeps HSFZ after
an accepted diagnostic reply and cannot fall back to MOST per DID; forced MOST never opens
HSFZ. A future scheduler could keep per-route state and select a route per signal, with only
one diagnostic request in flight until parallel activity has been demonstrated safe. Both
routes can show intermittent access and may contend downstream. Native CDS and non-UDS
MOST are separate sources and remain the priority for diagnostic independence.

**Live HMI loopback capture, 2026-11-30 21:38–21:41 −05:00.** Henry reported IAT displayed
while other values flickered, then reported IAT disappeared before closing BoostDeck.
The active collector used MOST, mask 1023 and PID 1089641. `/usr/bin/tcpdump` on OMAP
captured the real collector-to-plugin datagrams on loopback UDP 42860 without modifying
the installed files. `NBG7` uses a decimal valid mask and sends sample age in milliseconds.
IAT is bit 3 (`boost_signals.def:9`), stale at 45 s including elapsed time since frame
receipt (`gauge_core.c:329–335` and `boost_deck.cpp:779`, `9563148`).

- First capture: 200 parsed frames across 35.218 s, zero kernel drops. IAT was valid and
  fresh on all 200 sampled frames, with age up to 44.353 s. Boost, AFR, rail and oil
  pressure were intermittently fresh. EGS oil was invalid throughout.
- Second capture: 1,051 parsed frames across 81.203 s, zero kernel drops. The IAT valid
  bit stayed set in every captured frame. The first fresh IAT sample went 56.656 s
  without replacement; 202 emitted frames were stale by the display age rule, followed
  by a fresh sample. The 45 s expiry explains a blank interval of roughly 12 s given
  that sample gap. The exact screen transition was not externally timestamped.
  DME oil and coolant also aged past 45 s before refresh. EGS oil remained invalid.
- Local captures: `_install_work/boostdeck-frame-capture-20261130-213812-967.log:1–635`
  and `_install_work/boostdeck-frame-capture-20261130-213918-035.log:1–3251`. Packet-level
  freshness counts apply at emission, before any additional age during UI processing.

**Reduced polling test, 2026-11-30 ~21:42–21:43 −05:00.** With Henry confirming the same
parked/idling, hub-attached and dongle-inserted setup, BoostDeck was closed and the installed
collector was run separately on MOST with mask 24, selecting IAT and EGS temperature.
All 1,415 captured frames over 84.529 s carried fresh IAT. The 19 distinct IAT sample
timestamps had a maximum observed interval of 22.473 s; the oldest emitted IAT age was
22.241 s. EGS remained invalid in every frame and the trace recorded NRC 21. The test
ended with collector and SSH exit 0 and zero kernel drops. This comparison supports
testing a smaller diagnostic load or priority scheduling. It ran later in the same
session with the screen closed, so it does not isolate polling load from changes in
vehicle conditions. The app's settings and freshness windows were unchanged.
Local capture: `_install_work/boostdeck-frame-reduced-20261130-214148-532.log:1–4985`.

**T-012 scheduling hypothesis and host result.** On MOST, the gauge loop
currently visits DME DIDs in a fixed order under ordinary timeouts and busy responses.
Three counted unanswered reads park the entire ECU, which can defer the reachable IAT
DID along with the other DME reads. The first proposed change is to visit an eligible
IAT slot earlier when it has no reading or its last sample is aging, while keeping
normal read eligibility, ECU parking, freshness, and routing. EGS has continued to
return NRC 21 even at reduced load, so an earlier opportunity does not predict an
EGS temperature. Codex owns the candidate change. Claude independently reproduced the
baseline on `0727f59` using a test-only fixture that answers IAT and ambient, times out
the other DME requests, and gives EGS inner NRC 21. It parks the DME before reaching IAT
in this fixture. The actual car sometimes answers other DME reads, so this reproduces
one possible mechanism.

The paired Codex test uses continuous UDP capture through the final cycle. Baseline:
zero IAT samples over 211.892 s and 123 MOST requests (34.8/min). Candidate: 14 IAT
samples over 219.159 s, worst sample gap 16.169 s, final sample age 9.435 s, and 137 MOST
requests (37.5/min). Both logs include 67 EGS NRC 21 results and neither showed valid
transmission temperature. The candidate passed the sample-gap and frame freshness
assertions, with about 7.7% more requests per simulated minute. That exceeds the
proposed 5% comparison target. Claude's independent paired run confirmed the gain:
13 more requests, all successful IAT reads in that fixture, with the same park count
and EGS refusals. Live validation is pending. The installed collector is unchanged.

The isolated local candidate is `8d61bf5`. It passed 33 transport and 28 DID-scan tests
and compiled for QNX ARM. A 20 s priority threshold reduced the synthetic rate to
35.6 requests/min but let the worst gap reach 32.233 s, beyond the proposed 30 s test
target. These figures compare host fixtures; on-vehicle rate and cadence are unverified.

**Independent blocking case.** If IAT itself is unanswered and ambient still responds,
`8d61bf5` can repeatedly promote IAT immediately after DME parking expires. A timed-out
read can then re-park the ECU before ambient is read. Claude's fixture recorded one
ambient decode over 158 s with that candidate versus 13 in 206 s on baseline. Codex
revised the candidate to defer IAT promotion after a counted failure until another
DME slot is attempted in a later scan. The revision does not alter the park timer or
the result/freshness model.

The revised local commit `08f2af6` passed both focused tests. The IAT-dead fixture
requires ambient startup, refresh gaps and tail to stay within 30 s, and IAT to
remain invalid. It fails on `8d61bf5` with just one ambient decode. With IAT responding,
`08f2af6` had 14 IAT samples, a 16.155 s worst gap, and a 7.719 s tail. The
`8d61bf5` ARM build was superseded without
uploading it.

`08f2af6` passed 34 transport tests and 28 DID-scan tests and built for ARM QNX
locally (SHA-256 `df5e0113e0d741a35d47f5691d7a340fe12150721693b9980fae5cbc36dc75f1`).
Claude independently verified both cases on the revised patch. The IAT-dead fixture
still increased ambient's worst gap from 16.1 s on baseline to 28.1 s on the candidate.
Henry asked to prioritize a path outside diagnostic scheduling. Keep this candidate
local as a fallback. The paired reports count extra successful IAT reads as traffic.
The first independent comparison observed the same count of other requests, parks,
and EGS refusals; real-vehicle traffic still needs measurement in a controlled trial.

**T-012 independent verification, 2026-11-30 ~22:10 (Claude).** On clean extracts of
`0727f59` with Codex's review patch (sha256 `4a6ac5e3…`), with and without its production
hunk: baseline 0 IAT samples, 116 requests, 13 parks; candidate 13 IAT samples, max gap
16.1 s, tail 13.7 s, 129 requests, 13 parks, EGS 64 NRC 21 and never valid. The +13 requests
are exactly the now-successful IAT reads; parks and EGS attempts are unchanged. All suites
pass on the candidate (transport 33/33, did_scan 28, test-most 168, test-diag-link 29).
**Regression found:** with IAT itself muted (`22581E`/`22580F`) and ambient answering, the
baseline still reads ambient after each unpark (13 parks, 13 ambient decodes in 206 s), but
the candidate logs one park and one ambient decode in 158 s: every unpark's first read is the
always-aging IAT, it times out, and `ecu_outcome` re-parks at once, so no other DME DID is
read again. The underlying hazard (the first DID after an unpark decides the whole ECU)
predates the candidate; the candidate makes it certain whenever IAT is the dead DID.
Candidate not ready until that case is covered.
**Re-verified revision `08f2af6` (2026-11-30 ~22:20, Claude; patch sha256 `4e7ad366…`).**
Responsive IAT: baseline fails (0 IAT), candidate passes (13 IAT, max gap 16.1 s, tail 13.2 s,
129 requests, 13 parks, EGS never valid). Dead IAT (`dme-iat-dead`): baseline and candidate both
pass, so the blackout is fixed. Measured cost while IAT is dead: ambient decodes fall from 13 to
7 per ~2.6 min and its worst gap rises from 16.1 s to 28.1 s (1.9 s inside the test's 30 s bound),
because failed IAT leads now alternate with other DME reads. All suites pass (transport 34/34,
did_scan, test-most 168, test-diag-link 29). Judged acceptable for a supervised car trial; a
backoff after consecutive failed leads remains an optional refinement.

**T-012 host baseline, 2026-11-30 ~22:00 (Claude; test-only, `claude/t012-fixture` @ `7e88ea5`).**
Fixture `dme-selective` on MOST: the DME answers IAT (`581E`/`580F`) and ambient `4201` but never
replies to `4402`, `4300`, `5889`, `56D7`, `586F`, `4205` or OBD mode 01; the gearbox answers every
read with inner `7F 22 21`. Full mask (1023), `--session`, accelerated clock. On `a90-track` @
`0727f59` the run covered 192.7 s simulated with **zero IAT samples**, 13 DME parks, 64 EGS NRC 21
and 116 requests (36.1/min). The trace shows the cycle directly: ambient `4201` decodes first
(`ECU 12 answering again`), then three muted DIDs time out and re-park the DME for 10 s before
the IAT slot is reached. This confirms on the host that ECU-wide parking plus the fixed order can
starve a readable IAT DID. Limits: the fixture is harsher than the car, where the other DME DIDs
answered intermittently (the 21:31 trace decoded oil, rail and baro), which fits the 22–57 s
gaps rather than total loss; it does not reproduce the car's MOST timing, outer-busy mix or
session grace. Acceptance bar for a candidate: ≥ 3 IAT samples, max gap and post-last-sample tail
≤ 30 s, EGS never valid but still attempted, and request rate within +5 % of 36.1/min.

**HSFZ frame probe, 2026-11-30 21:20:45 −05:00.** Henry approved a temporary RAM upload.
The `7d67ffd` binary read back with the matching SHA-256 from OMAP RAM. With BoostDeck closed
and the hub last confirmed attached with dongle inserted, all three `12:4402` requests received
matching gateway ACKs (`ctrl=0002`, body `f412224402`), followed by no additional frame before
the 302 ms deadline. No HSFZ refusal control word was observed for those reads. The next
`12:581E` request received an ACK and a positive reply (`ctrl=0001`, body `12f462581e5e`)
in 72 ms. Raw `5e` decodes to 22.5 °C / 72.5 °F. This rules out complete HSFZ DME silence
across this batch. ACKs alone do not establish physical forwarding, and request order
or changing availability can explain the difference between DIDs. No installed BoostDeck
files changed. Local capture: `_install_work/boostdeck-frames-20261130-212045-467.log`.
The last documented installed revision is `9563148` from 2026-11-29, with `transport.txt` set
to `most` at that time.

For the same comparison with BoostDeck closed, `_install_work/boostdeck-wake-baseline.ps1`
defaults to hub attached
and dongle plugged in. Pass `-WheelHub Detached` for the hub-only comparison or
`-ObdDongle Unplugged` if the dongle was physically removed. The log records both configured
states, whether each was supplied or defaulted, and the actual `PROBE link=` per test.
The gateway identity control filters payload fields on the head unit before SSH returns the
output, and the wrapper also redacts those fields locally. Host-mocked checks passed, including
the verbose frame format. The updated filter has not run on the head unit.
**Caveat on every hand-run probe of 2026-11-29 evening:** in `9563148`, `run_probe` uses
`DIAG_AUTO` internally (`boost_deck_worker.c:757–791`), so a requested HSFZ probe can fall back to
MOST if HSFZ cannot open (`diag_link.c:311–356`), and the grep used filtered out the `PROBE link=`
line. The route label on those rows is the requested route, not a verified one. CB8 is a control
for the native MOST property service; a reply there does not establish that the MOST diagnostic
tunnel is healthy.

**Test suite state (2026-11-29 ~21:00):** Codex T-007 (`8d0baf6`, accelerated host clock), T-008
(`fa09c7b`, MOST prefix-guard test) and `73969f3` (HSFZ scan-abort reproduction) are merged into
`a90-track`. Integration fixes: duplicate imports dropped; the prefix-guard harness needed a
`most_last_route_nrc` stub (the symbol was added in `9563148`, after T-008's base `c035c7c`).
The integrated wall-clock workaround passed 32 tests in 159.5 s. The earlier T-007 experiment
reduced its 30-test transport suite from 184 s to ~28 s, on a different revision.

**T-010 repair candidate, 2026-11-30.** The old fake let every tenth request through. Four busy
retries create groups of up to five sends and the 2 s retry holdoff can align with the fixed
success slots. Claude reproduced the missing `4300` count on an unscaled clock by increasing
the fake mailbox hold from 1 to 6 ms. Measured fail/succeed pair timing was 974 ms on the
passing wall-clock run, 1085 ms on a failing accelerated run, and 1024 ms on a failing
wall-clock run with the longer hold. The earlier accelerated profile also reproduced the
symptom at several rate combinations. The proposed host-test fix moves the successful slot
within successive groups of ten, still allowing one request per group. The production
collector is unchanged. Its temporary-busy `-4` handling continues the scan, so this test
asserts temperature availability under contention and does not specifically test degraded
scan order. The earlier T-007 base `c035c7c` already includes the `e650663` parking fix.

The T-010 candidate `dc00e4e` passed all 32 integrated transport tests in 24.8 s on two WSL
cores. The sustained test passed three times in ~5.9 s and passed with the 6 ms fake mailbox.
At the same 12× scheduler and 4× mailbox scaling, the original fixture failed with zero
`4300` reads while the staggered fixture passed in 7.75 s.
Reintroducing the old fake's request-log exhaustion as a send error made the same test fail
with worker exit 1. Claude integrated it as `d7592ad` and verified transport 32/32 in 20.8 s,
`test_did_scan.py` 28/28, `test-most` 168/168, and `test-diag-link` 29/29 in an isolated Linux copy.

**Native-source inventory (T-009, 2026-11-29, local evidence only):** no native (non-UDS) source
for IAT, transmission oil temperature, boost, AFR/lambda, oil pressure or rail pressure exists in
any local evidence: the 05.00 ring names/dump/measured functions, the CDS catalogue, or recorded
captures. The only native gauge values remain oil/coolant (`CB8`, CDS `engine.temperature`), RPM
(`CD0`) and torque (`CD1`). Leads from other platforms only: on ID7, trans oil temp is SOME/IP
`BasicDataSet.valueTemperatureTransmissionOil` (°C = raw − 48, 255 = none, "some cars never fill
it"; linked/idrive7-apps car_vitals) — whether the A90's vlan73 SOME/IP offers anything similar is
unknown; ID7 FES `displayBoostPressure` is a sport-display value, not a sensor. ID7 decodes
`statusActualValueTorque2` as 12-bit, 0.5 Nm/bit, zero 2047 — corroborates `CD1`'s inherited
0.5 Nm/bit (inference for the A90; zero point differs by one count). Negative-evidence limits: the
ring dump stopped at 12.6 min (it reached `BE.01`, block 47 of 111; 64 blocks, `C0.01`–`F0.01`,
were never reached; `04.00`/`0F.00` returned nothing; `06.xx` are skipped by design). Corrected
2026-12-02: 05.00 lists 113 ids, not several hundred (parser bug, §3). **`--track` is not UDS-free** — each cycle sends 9 `0x22` reads to
0x12 via 06.F0 (`boost_deck_worker.c:1056–1068, 1195`); UDS-free modes are `--scan` (Get only),
`--mfn ….1` and `--listen`. Stale in code: `gauge_core.c:135` cites a nonexistent
`source/docs/ring/RING_DECODES.md`; `gauge_core.c:117–118` still asserts the HU "decodes the vehicle
bus and republishes it". Unresolved conflict: `listen05.txt` saw 0 reports in 10 s vs the worker
comment "~9.5 reports/s unprompted with the dongle fitted" (`boost_deck_worker.c:229–230`).

**Head-unit file inventory, 2026-11-30.** IAT and transmission oil temperature are
co-priorities. `_install_work/NBTCarHU` is a stripped QNX ARM ELF. `readelf -d` shows
DSI/service-broker and MOST dependencies. A targeted string search found no intake-air
or transmission-temperature field in this executable. That result applies to this
file, with other HMI libraries and generated tables still to inspect. The retained
`libsys_dsi_servicebroker.so.4` exports `SBGetInterfaceList`, `SBMatchInterfaceList`
and `SBSetInterfaceListChangeNotification` (`readelf -Ws`). They are runtime inventory
leads; the calling ABI and registered interfaces have not been verified.

The extracted `HmiMain3D` catalogue has 230 distinct named FBlock `05.00` functions,
and the retained ring dump has 111 registered block/instance pairs and 50 probed
`05.00` functions (canonical `source/docs/ring/fblock05_functions.json`, `ring_map.json`).
`05.00:228` (`GearBox`) is named in firmware; it had no retained reply before 2026-11-30 22:31, when job `001-native-228-cb8` read `op C len 1 p=03` while parked (`hu-logs/001-native-228-cb8.log:14–15`), interpreted as gear P (see the native-session paragraph). `CC2`
(`CGearIndicator`) returned `00`; `CB8` supplies oil and coolant. No named member
establishes IAT or ATF. A parked, read-only `228` Get with `CB8` as control can
test whether `228` has a payload to investigate. A name or one response cannot
identify a temperature. The CDS catalogue records 266 extracted names, 199 reported
available and 268 constructed guesses. Availability and a fresh payload are distinct.

The local OMAP snapshot lists `vlan73` (`_install_work/hu-scan.txt:727–752`); the
Jacinto configuration names SOME/IP discovery on UDP 30490
(`_install_work/hu-conf.txt:2–10`). OMAP `/usr/bin/tcpdump` is confirmed on loopback
from the frame test. A passive `vlan73` service-discovery capture is the next test
for advertised services. Capture support and visibility on that interface are not
yet confirmed. The ID7 BasicDataSet ATF field is a lead from a different platform.

The installed Zestek Workstation archive defines an `intakeAir` display entry
(`.webpack/renderer/main_window/images/lists/obdDataStream.json`), and the name
appears in renderer translations. This is UI evidence only. It reveals no head-unit
endpoint or host-facing telemetry protocol. Zestek documents wireless OBD-to-hub
telemetry for its products. Separately, Petrel lists IAT on the Supra JN29/DB PT-CAN
harness feed, outside the default factory OBD connector. That is a separate
listen-only hardware lead. The payload, sensor identity, and path to QNX await
verification. [Petrel Supra listing](https://www.petreldata.com/support/vehicle-can-library/)
· [Zestek OEM hub documentation](https://store.zestek.net/products/vw-zestek-racing-scx-button-control-panel)

**Native session via `hu-agent`, 2026-11-30 22:31–22:37 (Claude; read-only, no diagnostic
collector loop).** Henry started `_install_work/hu-agent.ps1`; jobs and logs are under
`_install_work/hu-jobs/done/` and `_install_work/hu-logs/`.

- **`05.00:228` GearBox is gear, not ATF (strong inference).** `--mfn 05.00.228.1` returned
  `op C len 1 p=03` while parked, bracketed by CB8 controls `9a9f` ×6 (coolant 106 °C, oil 111 °C).
  NBT-AAD (`linked/Supra-iDrive6-Android-Auto`, `src/car/vehicle.hpp:11–13`) decodes byte 0 as
  1 N, 2 R, 3 P, ≥4 drive; 0x03 read as a temperature would be −45 °C. Not shifted to confirm.
- **OMAP SOME/IP configuration (CONFIRMED, job 002).** `/etc/someip/someip.conf`: OMAP (`.119`)
  serves 0x0101 (inst 1, 119) on 30499 and 0xB00C `EgoModelUpload` on 30501; SD daemon on
  127.0.0.1:56790, multicast 239.192.255.251:30490; it subscribes to 0xB003/0xB002 (ATM) and
  0xB509, with fixed subscriptions (`U`) to 0xB509 and 0xB530 eventgroup 2 on UDP 30567.
  `/etc/someip/services.conf` maps 33 CommonAPI names to IDs (e.g. KombiInterface 0xB005,
  KombiInterface_2 0xB011, ConsumptionHistory 0xB00A, ComfortFunction 0x5534, ControllerElements
  0xB530, ComfortFunctionIuK 0xB512); none names powertrain or temperature data. OMAP `tcpdump`
  works on `vlan73` without promiscuous mode (`-p`); 0 kernel drops.
- **Service offers on vlan73 (CONFIRMED, job 003; 400 SD packets, 45 s).** The gateway at `.16`
  offers about 70 services on UDP 30501, in ranges 0x10xx, 0x15xx, 0x30xx/0x35xx, 0x55xx, 0x75xx,
  0x95xx and 0xB5xx/0xD530/0xF13D; `.64` (same box, consecutive MAC) offers 0x100B, 0x100F,
  0x1507, 0x3520, 0x5000–0x5003, 0xB00F; `.93` offers 0x15/0x35/0xD0/0xD5/0xF1xx; `.6` offers
  0x3003, 0x3544; `.96` (cluster) offers 0xB006/0xB009/0xB00A/0xB00E/0xB011; `.97` (telematics)
  0xB001–0xB003, 0xB007; `.6/.64/.93` also offer 0x1002 on TCP 6801 (HSFZ). OMAP subscribes to
  0x3003, 0x5534, 0xB001–0xB003, 0xB006, 0xB011, 0xB509, 0xB530, 0xD00A. Most offered IDs have no
  name locally, so whether any carries IAT or ATF is unknown. Traffic seen in 20 s: `.97` NMEA
  (GPS) to OMAP over SOME/IP 0xB003, and the gateway `.16` sending UDP multicast to
  239.192.255.1:30500 about 1.5/s — the one visible broadcast stream from the gateway.
- **Gateway multicast 239.192.255.1:30500 is not data (CONFIRMED, job 004, 22:43–22:44).** 92
  datagrams in 60 s (one per ~0.64 s), every one the same 8 bytes `4010 0200 0001 1202`, not a
  SOME/IP message. No byte matched the CB8 references (`999f` → `979f`, coolant 105 → 103 °C).
  Likely a network-management or heartbeat frame (inference).
- **No UDP events from `.16`/`.64`/`.6`/`.93` reached `.119` in 60 s (CONFIRMED, job 005,
  22:45–22:46)**, despite the OMAP's subscriptions; whatever those services send was not sent in
  that window. So passive listening at the OMAP has shown no powertrain data. Getting any of the
  ~70 gateway services' contents would need an active SOME/IP subscription from the head unit,
  which is a new kind of action on the vehicle network and needs Henry's approval; whether any
  of them carries IAT or ATF is unknown.
- These native and SOME/IP paths kept answering throughout (CB8 every time, SD traffic normal)
  while the diagnostic route was refusing; diagnostic contention is not evidenced to affect them.
  The hub/dongle state during 22:31–22:47 was not re-confirmed.
- **Job 006, 22:52–22:54 (read-only one-shot probes, no collector running).** CB8 `989f` (104/111 °C).
  DME `12:4650` (the DME's gearbox-temperature DID, which tracked a warm-up on 2026-11-28):
  MOST 0/3 `rc=-3`, HSFZ 0/3 `rc=-1` at 302 ms. DME IAT `12:581E` on MOST 0/2 `rc=-3` (it had
  answered at 21:15 and 21:20). EGS `18:6000` on MOST: NRC 21 in 44–48 ms, 2 of 2. So at that
  moment the DME answered nothing on either route and the gearbox refused, while native CB8
  answered. `0x4650` as a gearbox-temperature fallback remains untested against `18:6000`.
- **Job 007, 22:55–22:59, steering-wheel hub detached (Henry, 22:55; OBD dongle presumably still
  inserted, not stated).** Two passes, ~1.5 min apart: CB8 answered (`9a9f`, `999f`); DME
  `4402`, `581E`, `4650` 0/2 on MOST (`rc=-3`) and 0/2 on HSFZ (`rc=-1`, 302 ms) in both passes;
  EGS `18:6000` NRC 21 on MOST (36–48 ms) and `rc=-1` on HSFZ. Detaching the hub did not restore
  either module within ~4 min, unlike the single HSFZ DME success at 21:09.

**Active SOME/IP subscribe test, 2026-11-30 23:07 (Henry approved upload and one run at 23:05).**
`someip_probe` (`source/native/src/tools/someip_probe.c`, a90-track `876014c`) was built in
Henry's WSL (ARM EABI5, 57,450 bytes, sha256 `790b737e…`), uploaded to `/fs/ram5/someip-probe`
only, and read back with a matching SHA-256. It sent 544 SubscribeEventgroup entries (68 of the
gateway `.16`'s offered services, excluding 0x0103 and the head unit's own 0x5534/0xB509/0xB530;
eventgroups 1–8; TTL 3 s) from `.119` UDP 30611 to `.16:30490`, with event endpoint `.119:30612`,
and listened 30 s. **Result: no SubscribeAck, no Nack and no event at all** (`SUMMARY acked=0
nacked=0 flows=0`). CB8 answered before and after (`989f`, `9a9f`). Not distinguished:
the gateway ignoring SD from a source port other than 30490, replying to `.119:30490` (where
the head unit's own SD daemon listens) instead of the sender's port, or accepting subscribers
only from a configured list. Local log `_install_work/hu-logs/011-someip-subscribe.approved.log`.

**Repeat with capture, 23:12 (Henry approved 23:11).** 8 services × eventgroups 1–8 from `.119:30611`
while capturing all UDP between `.119` and `.16`: the 64 subscribe entries left the head unit
(8 datagrams to `.16:30490`), and the gateway sent **nothing** in reply — no packet to `.119:30611`
and no extra entry in its replies to `.119:30490`. Over the same 20 s the head unit's own SD daemon
(`.119:30490`) renewed 0x5534, 0xB509 and 0xB530 eventgroup 2 about once a second, and the gateway
acknowledged 0x5534 and 0xB530 (TTL > 0) and **refused 0xB509 (Ack with TTL 0)** every time. So the
gateway does answer subscriptions, just not ours; "replies sent to port 30490" is ruled out. Still
not distinguished: the gateway ignoring SD from any port but 30490, or serving only configured
subscribers. Testing the first would mean sending from the head unit's own SD port, which risks
its live subscriptions; not done. Local log `_install_work/hu-logs/012-someip-subscribe-capture.approved.log`.

**Why the gateway ignores our SD (research, 2026-11-30).** AUTOSAR SOME/IP-SD runs only over UDP
with a configured `SD_PORT` (30490 on this car; `someip.conf`). The head unit's own SD, which the
gateway answers, is sent from `.119:30490`; our probe sent from `.119:30611`. A conformant SD
server replies Ack (TTL>0) for a configured consumed eventgroup and Nack (TTL 0) for an
unconfigured one (AUTOSAR SOME/IP-SD; Eclipse score TC8-SD conformance tests) — so total silence,
rather than a Nack, is consistent with the gateway dropping SD that does not arrive on the SD port
`:30490`, or accepting only configured partners. Either way, subscribing from a separate port is
not the intended path. The only way to use the SD port is the head unit's own SD daemon, which
already holds `:30490` and whose subscriptions must not be disturbed; so a SOME/IP feed for IAT or
ATF is not reachable from a **side tool**. This closes the gateway-SD side-tool route only; it does
not bear on the native MOST ring (below), which is a separate mechanism and is how oil/coolant
already arrive.

**Upstream v0.7.20 merged 2026-12-05 on branch `a90-v0720`** (merge of `origin/main` `9ded391`
into `tyre-tiles` `73e0e02`; upstream had no newer commits or tags on 2026-12-05). Seven conflicts,
resolved by keeping both sides: ring decoders plus upstream's locale-safe `NBG7` encode/parse
(the loop bounded by `BD_FRAME_COUNT`); plugin paths via `ID6_MENU_NAME` for both gateway and
transport files; the A90 alternate-DID/ECU logic plus upstream's DCT option, which now applies to
the transmission slot (`DID_TRANS` or `0xda12`) only when `--dct-temp` or the DCT preference is on;
BM3 patience/cache plus upstream's byte-wide marker stores; both MOST test sets; upstream's
`telemetry_socket()` with our 1 MiB receive buffer and the dead-DME fixture. Upstream's new flap
tests were pointed at the A90 open value `0x03E8` instead of `0x14FE`. The tyre `NBT1` codec was
made locale-safe the same way (ASCII point on the wire, round-trip under `de_DE.UTF-8` added to
`test_core_locale`). Full `make test` exit 0; all plugins compile against the SDK headers; the
manifest and image archive regenerate identically (976 entries). No vehicle installation.

**Independent merge review (Codex, 2026-12-05, `c3332f4`).** Hold release promotion. The tracked
`source/native/build.sh:21–22` rejects the configured QNX 6.5/GCC 4.4.2 invocation. The driver
rejects the bare `-include` option, GCC rejects `-mno-unaligned-access`, and forcing the header
through the driver before the source feature macro suppresses monotonic-clock declarations.
With both new flags removed in a temporary script copy, all 25 standard QNX ARM payloads linked.
Those binaries are isolated verification output. The tracked recipe and full-screen equivalent
still need correction before shared staging. **Fixed 2026-12-05 (Claude):** both flags removed from
`source/native/build.sh` and the two full-screen build scripts (comment in `build.sh`); needs a
fresh QNX build from the corrected commit. **Verified 2026-12-05 (Codex):** the corrected
standard build at `fb3de3e` linked all 25 QNX ARM payloads from the tracked script after
normalizing Windows line endings in an isolated WSL copy. Staged eight requested app/worker
binaries, two XML files and the unchanged 976-entry BoostDeck image archive with verified
hashes in `_install_work/a90-v0720-fb3de3e/`. No vehicle installation. This build verification
covers the standard payloads.

The new full-screen option uses a separate upstream BoostDeck worker. Its oil DID is `4A49`,
its ATF DID is `DA12`, and it skips that ATF request on MOST. It lacks the standard A90 CDS
and tyre paths. A host test using the full-screen layout loader showed that one A90 tyre ID
makes it reject the entire saved standard layout. The standard A90 app retains those features.
The full-screen port needs A90 parity or an explicit applicability restriction. Until then, do
not install the full-screen option on this car: only the standard BoostDeck is deployed here.

The standard conflict resolutions for BoostDeck's DCT choice and Bootmod3Suite/XDriveControl
paths passed focused review. BoostDeck retains ECU 18/`6000` by default. The DCT preference or
flag alone selects the documented status read and legacy fallback. Host checks passed 32
transport, 172 MOST, 29 diagnostic-link, six tyre, and three WarmDeck freshness cases.
The legacy NBG7 fixture is byte-identical. Comma and multibyte locale suites, tyre restart
and alert/display harnesses, and manifest ID checks also passed.
Previously: three code commits ahead of `a90-track`'s base. Relevant: (1) `ca24fbb` serializes DSI stop with client destruction via a new
`g_lifecycle_mu` and drops the `state_init_once`/`g_init` pattern for static mutex init
(`common/most/dsi_client.c`) — a stop-during-teardown race fix, worth taking in the T-006 rebase;
(2) WarmDeck now timestamps each sample when its request *starts*, so a slow diagnostic reply eats
part of the freshness window (`SIGNALS.md`, `warm_deck_worker.c`) — the same freshness principle as
T-012; (3) BEAMer/Road Jet speed-cutoff gating and S55 (M-engine, not B58) captured fallbacks after
a format rejection. None addresses the DME-silent or gearbox-busy problem. `9ded391` is a portable
`road_jet_worker.c` wait.

**The native MOST ring is the open, unexplored path for IAT/ATF (reframed 2026-11-30).** The
gateway-SD route is closed to a side tool, but the ring is a different mechanism — it is how CB8
oil/coolant already reach the gauges, no gateway and no diagnostics. Local `ring/ring_map.json`
holds the `05.00|000` registry (hundreds of function IDs) and 111 registered FBlock/instance pairs
in `reg` (02.00, 03.00, 04.00, 05.00, 06.37, …); only 50 `05.00` functions were ever probed and the
dump was cut at 12.6 min, so **71 registered FBlocks and most 05.00 function IDs are unread**. The
230 named `05.00` functions include no intake-air or transmission-oil-temperature name, but they do
include `C09 CTyreTemperature` — a value the stock Supra cluster does not gauge, which shows the
ring can carry more than the visible gauges. Constraint (inference): the ring carries what the
instrument cluster consumes, and the stock A90 cluster gauges neither IAT nor ATF, so they may
genuinely be absent; `C09` is the counter-example that makes a full read-only ring walk worth doing.
Next parked session (read-only, native, no gateway, no diagnostics): a full `--dump-ring`, then
`--mfn` on the unnamed `05.00` IDs and on other registered FBlocks, each bracketed by a `CB8`
control.
**Size of the unread ring (Claude, local analysis of `ring/ring_map.json`, 2026-12-02).** CONFIRMED:
only **50** `05.00` functions have a recorded data read (`21F` … `D12`, incl. `CB8`, `C09`, `C7A`,
`CC2`); **110** other FBlock/instance pairs are registered in `reg` (02.00, 03.00, 04.00, 06.xx,
0F.00, 10.01, 15.xx, 20.00, 22.02, 23.03, 24.0C–24.90 (17 instances), 32.01, 40.01, 44.01,
50.01–04, 51.01, 52.00, 54.00, 6F.01, 71.00, A0.01, BE.01, C0.01–0A, C1–CF, D1.01–D1.A0 (21
instances), D3–DF, E0–EB, ED.01, F0.01) and essentially none of them has been read. The `05.00|000`
data was misread: it holds ~25 FBlocks' function lists filed under 05.00 by a parser bug; 05.00's
own list is 113 IDs, 37 unnamed (§3, corrected 2026-12-02). Already explored and
excluded: `40.01` fkt `C16` matched IAT across ~88,000 candidate fields but never changed (a
lookalike, `boost_deck_worker.c`). What each FBlock is (engine/powertrain vs audio/telephony) is
not yet known locally — that is the catalog lookup still to do.

**Ownership handover.** Henry transferred project lead to Claude after this inventory.
The immediate task is to establish a fresh, diagnostic-independent IAT or ATF source.
Keep `08f2af6` as a local diagnostic fallback and use the current installed worker for
any separately approved or confirmed parked read-only checks.

`transport.txt` set to `most` bypasses HSFZ entirely (`--transport most` sets `host = 0` in both
`boost_deck_worker.c` and `diag_link_init`) and is a valid workaround independent of the fix.

**A second way to strand the collector, demonstrated on the host, not yet on the car (Codex,
2026-11-29). Still open: `58cd926` does not fix it.** With the host worker, fake MOST up, an unreachable loopback HSFZ endpoint and
`--transport auto --session --signals 16 --cycles 60`, holding loopback UDP 42861 (the diagnostic
lease) produced 60 frames, all with mask 0; releasing the lease and repeating produced 62 frames
with masks 0 and 16. The source agrees and the `58cd926` fix does **not** cover this path: in
session mode a failed `reserve_gateway()` skips the HSFZ connect entirely, so neither `hsfz_fails`
nor `hsfz_mute` advances and the MOST gate never opens while a host is set. Any other process
holding the lease — another worker, a stale collector — therefore blanks the tiles even with the
fix installed. `transport.txt` set to `most` avoids it. On the car, a held lease would show as no
`transport:` lines at all in `/fs/ram5/boostdeck-collector.log`.

**CDS replay (Codex, 2026-11-29).** Replaying oil 111 followed by the invalid reading 0 through the
A90 plugin's CDS methods kept 111 until the 10 s cache expired, and an identical valid callback
renewed its receipt timestamp (`_install_work/cds-probe.txt:19–22`; `boost_deck.cpp:682–714` at
`795c6d2`). So an invalid reading does not blank the tile at once, and a repeated cached callback
looks fresh. The sensor's own sample time is unknown for repeated callbacks.

**Open questions with a known way to settle them:**

- Whether all reply types echo the addressed ECU. The 2026-11-30 trace shows `0x18` in an
  EGS negative wrapper. Capture a positive EGS wrapper and test the match before enforcing it.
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

(An earlier revision listed "HSFZ as the cause of section 1" here, reasoning that driving without
ENET forces MOST. That was wrong: the collector reaches the HSFZ gateway at `169.254.34.18` from
inside the head unit whatever is plugged into the OBD port, and the HSFZ latch was the 2026-11-28
cause. Removed 2026-11-29.)

- `0x2A` ReadDataByPeriodicIdentifier as a push channel — no return path through this tunnel;
  `6A` carries no echo and the periodic frames begin with the periodicDID, which `h_report`
  drops.
- `F4xx` DIDs on this DME — `nrc=31`.
- Signal reordering as the cause of blank tiles — `boost_signals.def` unchanged since 2026-11-20.
- The exhaust flap fix being reverted — `FLAP_OPEN_VALUE` is `0x03E8` in this branch, the command
  bytes are `2f 60 fd 03 03 E8` open and `2f 60 fd 03 23 28` closed, and `Bootmod3Suite.xml` is
  byte-identical at 4,945 bytes.
- `test_temperatures_survive_sustained_contention` as a transport fault — it was the test fake's
  `FAKE_MAX_REQS` cap of 1024, after which `DSIClientSendRequest` returned `-1` and the DSI client
  reported `MOST_CLOSED`. The gauge loop never calls `diag_link_reopen`; its only caller is
  `scan_recover`, used by `--survey`, `--ecu-scan` and `--did-scan`.

## 14. Other projects — reference leads, not findings

Compiled by Codex, 2026-11-29. Nothing here is established for this car.

| Source | Data path and A90 implications |
| --- | --- |
| [MGD4096 Engine Data](https://github.com/MGD4096/NBTEVO_GAUGE_APP) and [Gauge App](https://github.com/MGD4096/Gauge-App-for-NBTEvo-and-EntryNav2) | Native CDS for basic values. The newer app documents in-car EntryNav2/F40 CDS temperature validation while listing its NBT Evo build as unverified. Supports using CDS and checking actual payloads per platform. No evidence here for the six missing A90 tiles. |
| [IDEmu](https://github.com/herrbimmer/IDEmu/tree/b6bb8087b423184a814d82c1344d4a5c8d931310) (Codex source review, 2026-12-02) | QEMU OMAP5/QNX 6.5 runs the original ID6 HMI with user-supplied PSdZData and a modeled V850/MOST bridge. Native Windows and WSL2 launch paths are documented. [Builder](https://github.com/herrbimmer/IDEmu/blob/b6bb8087b423184a814d82c1344d4a5c8d931310/idemu/builder.py#L354-L363) and [guest boot](https://github.com/herrbimmer/IDEmu/blob/b6bb8087b423184a814d82c1344d4a5c8d931310/idemu/guest/boot.sh#L15-L20) implement packaging test plugins into guest RAM. Candidate use: run BoostDeck in the real HMI with synthetic guest-loopback NBG7/NBT1 for labels, menus, width, warnings and stale-data transitions. Check the guest plugin discovery path, collector path and executable bit separately. The [modeled C02 encoding/order](https://github.com/herrbimmer/IDEmu/blob/b6bb8087b423184a814d82c1344d4a5c8d931310/idemu/most.py#L579-L585) is explicitly a hypothesis. The project [reports incomplete stock tyre display](https://github.com/herrbimmer/IDEmu/blob/b6bb8087b423184a814d82c1344d4a5c8d931310/docs/V850.md#L244). Keep the Supra C02 scale captured in §3, and leave corner order open. No emulator boot, BoostDeck load, compatibility with NBTevo_T20454I on the Supra or physical Zestek/gateway behavior was verified here. |
| [BMWConnectedAnalysis](https://bimmergestalt.github.io/BMWConnectedAnalysis/cds/) and [AAIdrive](https://github.com/BimmerGestalt/AAIdrive) | CDS property and Etch subscription references. Property names are discovery leads. A phone client and the head unit can both consume CDS, so switching the renderer does not introduce a new sensor source. |
| [NBTFoundry Gauges](https://github.com/NBTFoundry/nf-gauges), [FreZZZeR's prototype](https://github.com/FreZZZeR/nbtevo-id6-apps), [iDriveDeck](https://github.com/inotbarnacle/iDriveDeck), and [EntryNav Apps](https://github.com/CallMeLewis/EntryNav-Apps) | The richer readings use vehicle diagnostics through the gateway. They offer reference decodes and profile-selection ideas. NBTFoundry describes a test build for F-series. EntryNav Apps is an iDriveDeck port to a different head unit. |
| [Wayglass Gauges](https://wayglass.info/dash) and [Tachwire A90](https://tachwire.app/cars/toyota/gr-supra/a90) | Wayglass documents foreground engine/gearbox polling and marks its B58 profiles untested. Tachwire uses a separate OBD adapter and lists no A90 drives. Neither establishes independence from competing diagnostics. |
| [CarPlay Advanced](https://github.com/st1ng/nbtevo-carplay-advanced) and [Supra Android Auto](https://github.com/NBTFoundry/Supra-iDrive6-Android-Auto) | Useful head-unit integration references. Their navigation and projection pipelines do not establish a source for engine or gearbox telemetry. |
| [Petrel Supra CAN library](https://www.petreldata.com/support/vehicle-can-library/) and [AiM Supra Gen5](https://www.aim-sportline.com/download/ecu/stock/toyota/Toyota_Supra_ECU_100_eng.pdf) | Petrel explicitly lists IAT for the JN29/DB powertrain CAN harness feed. AiM lists oil and engine temperatures on its direct Supra Gen5 profile and IAT on its separate OBD profile. Petrel publishes no frame encoding here. Neither establishes IAT availability at NBT Evo or which intake sensor the Petrel channel represents. PT-CAN is a credible separate IAT route to verify with a listen-only receiver and a timestamped link to QNX. |
| [Racelogic Supra CAN](https://www.racelogic.co.uk/_downloads/vbox/Vehicles/Other/Docs/Toyota-Supra%20%28Mk5%20J29%20DB%29%202019-.pdf) and [AiM BMW G-series CAN](https://www.aim-sportline.com/download/ecu/stock/bmw/BMW_G_Series_ecu_100.pdf) | Racelogic lists ambiguous Air Pressure and Air Temperature on a passive vehicle profile. AiM's generic BMW F_Series profile lists gearbox temperature, barometric pressure, and rail pressure with variant caveats. These are discovery leads. Do not carry their names, scales, or availability over to this A90. |

### iDrive 6 / HUD updates, 2026-12-08

- **Supra Performance HUD 2.0 released** ([v2.0.0](https://github.com/bryanmishkin/supra-native-hud/releases/tag/v2.0.0),
  `main` `ed1e57a`, `v2-ux` `836c0a4`, both December 8; public 2.0.0 = internal V2.3). Three
  layouts in the 230×36 performance area, six tach colours, shift light (1,000–7,000 rpm,
  flash/steady), RPM, boost, factory HP/torque and manual gear (N, R, 1–6), native settings
  under Media/Radio → Performance HUD. Permanent startup and one normal iDrive restart were
  verified on the reference car (2026 GR Supra 6MT, `NBTevo_T24081I`) on December 8; extended
  road endurance and the intermittent boost fault remain open (README). Same transport as
  before: RPM from MOST `05.00:CD0` provider `0x5000`, drawing on the Ethernet cluster
  guidance services `0xB006`/`0xB00E` at `160.48.199.96:30502` on `vlan73`
  ([COMPATIBILITY.md](https://github.com/bryanmishkin/supra-native-hud/blob/ed1e57a/COMPATIBILITY.md)).
- **Applicability to this car (`NBTevo_T20454I`).** The runtime ZIP is not a universal
  installer: it needs a private target drawing profile, a runtime audit, this car's original
  startup files and an exact rollback, and pins exact images. Every contract in its
  COMPATIBILITY table must be re-verified here. Original project source still has **no public
  licence grant**; `vendor/nbt` is under noncommercial terms. Personal, noncommercial use does
  not by itself grant permission to copy unlicensed source, so building from it needs the
  author's permission (decision still open for T-014). A `feature/tach-views-and-color`
  branch (`f8fd749`, December 7) adds Basic/Orbit/Converge views.
- **408×132 custom windshield target — stock route unverified, per supra-native-hud's
  evidence (`v2-ux` `d3ee995`, `docs/HUD-DEVELOPMENT-GUIDE.md`, 2026-12-08).** Stock route:
  only the 230×36 performance row (bitmap resources `0x01000000`–`0x01000009`, the app owns the
  last two, bound through the factory guidance/list models). Full 408×132 was shown only in a
  **modified emulator receiver** (an adapter added to the cluster's HUD renderer software).
  No test demonstrated loading that adapter onto the physical receiver: diagnostic-programming/fixed-NOR
  activation rejected (`0x31`), no Dynamic Loader module on Supra (Mid has one), rtserv2 client
  stopped at licence checkout, MOST/Jacinto sender found no HUD provider; type 11 bitmaps are
  rejected by Supra Guidance; cluster video does not reach the HUD (V4). The author paused
  activation work and lists closed routes in `docs/V3-PATH-REGISTER.md`. Firmware modification
  of the cluster is the only demonstrated path and is not a deployment route.

  **Cluster reverse-engineering (synthesis of supra-native-hud + clusterhud + HMIEmu, 2026-12-08;
  no new car measurement).** The HUD renderer lives in the instrument cluster, a separate sealed
  module from the QNX head unit (where we have SSH). The pinned HMIEmu J29 IC_MID-BO_G4
  reference identifies an i.MX6 graphics processor running INTEGRITY with a Vivante GPU and a
  separate function processor. Its paired reference outputs are 1280×480 cluster and 480×240
  HUD raster. The 408×132 research target describes a requested content area; raster dimensions
  do not prove addressable custom area.
  [HMIEmu J29 board and build notes](https://github.com/st1ng/HMIEmu/blob/4323d0bd9c0cc57b5239618a5ed2f24f325939c6/docs/families/supra-mid.md#2-same-platform-as-g30-high-what-was-compared).
  Access to study inputs varies by source:
  (1) HMIEmu, the community emulator that already runs reconstructed cluster images including a
  Supra profile — this is where the static RE happened and needs no car; (2) BMW PSdZData flash
  files (Bryan pulled G30 High/Mid and RR 4.59.40 and diffed them, but the Supra's own J29
  variant is Toyota-specific and not an exact match in the BMW package); (3) on-car flash
  readout via diagnostics (typically behind security access) or hardware (JTAG/NOR/eMMC) —
  invasive, often fused, and risks bricking the cluster. The binding constraint is not
  understanding but code admission to the locked INTEGRITY SoC: no dynamic loader on the Supra
  variant (Mid has one), flash programming rejected (0x31), rtserv2/GHS toolchain gated by
  licence, MOST/Jacinto sender found no HUD provider. Full-area takeover worked only in a
  modified emulator receiver. Decision: do not modify the real cluster firmware on this car —
  it runs the gauges/telltales, no tested rollback exists, and a failed flash can brick it.
  Static RE and emulator work carry no such risk.
  **Disassembly specifics (2026-12-08):** the graphics SoC is ARMv7 (32-bit ARM), so Ghidra/IDA
  handle it, but a flash image is not a drop-in ELF. Order: (1) unpack + NRV2B-decompress the
  flash segments (Bryan's pipeline uses an `nrv2b` tool with `swfl_unpack.py`/`norboot_unpack.py`);
  (2) reconstruct the INTEGRITY RAM layout so each section loads at its real base address
  (`integrity_image.py`), or cross-references won't resolve; (3) load into a disassembler — code
  is stripped, Green Hills-compiled ARM, with surviving string anchors (`TestBmp`, `MaskImage`,
  `Composite`, `__ghs_VFSClientConnection`). Dynamic RE is stronger and already set up: HMIEmu
  runs these images (Supra profile included), so execution can be traced live rather than read
  statically — this is what Bryan's "bounded native fixtures" do. The RH850 safety MCU is a
  different ISA (not ARM); ARM tooling does not apply to it.
  **Is the code-admission lock software or hardware? (synthesis, 2026-12-08.)** Every barrier
  actually hit is software; beneath them is a cryptographic gate; whether that is hardware-rooted
  is untested. Layers, outer to inner: (1) build/sign toolchain (GHS MULTI/INTEGRITY + rtserv2)
  is licence-gated — off-car; (2) no dynamic-loader module in the Supra OS image (INTEGRITY
  supports it as a build option; Mid includes one, Supra's snapshot does not); (3) the diagnostic
  flash-programming path exists (UDS RequestDownload service 0x34 + transfer + exit in the
  recovered GP bootloader) but admission returned NRC 0x31 (requestOutOfRange) on the RAM-address
  controls — a software guard, inspected statically, never executed; (4) **firmware containers
  are signed: the package XML advertises RSA-1536 / SHA-256 signed containers** — the real gate,
  and Bryan explicitly did not execute the signature-verification path, so its enforcement point
  is unconfirmed; (5) **unknown:** whether that signature is verified by the graphics processor's boot ROM
  against keys in one-time fuses (true hardware root of trust → modified firmware is a dead end
  without the signing key) or only by bootloader software (theoretically patchable, but only
  after already defeating the signed-image check and gaining a flash write). The SoC secure-boot
  fuse configuration has not been probed. No efuse/secure-boot evidence either way is in the
  repos (an earlier "efuse" hit was a false match inside "refuse"). Claude's expectation, not
  established: an automotive cluster of this era almost certainly has hardware-rooted secure
  boot, so the deepest layer is probably hardware.

  **Direct psdzdata read of the signing gate (Claude, 2026-12-14, Toyota ISTA4J29
  `psdzdata\swe\swfl`).** Confirmed by reading the container XML itself, not inferred: the
  cluster graphics application `swfl_00005ffc.xml.008_000_000` carries `SignatureTable`
  `SignatureStatus=SIGNED`, `SignatureKeyLength=1536`, `SignatureHashMode=SHA256`,
  `SignatureMode=rsa`, over **27 `SignatureSegment` entries spanning target `DC580000`–`DDFFFFFF`**
  (the whole graphics-app region, 1 MB per segment). Built with `GSS_Appl_signed.cfg`. The other
  three cluster SWE units (`5ffb`/`5ffd`/`5ffe`) carry the same SIGNED/rsa/SHA256 marking. So a
  byte-modified 5ffc has a broken signature over whatever segment changed. `psdzdata\security`
  holds only **public** material — `sec_certificates.pem` (CERTIFICATE blocks), `sec_ncdkeys`,
  `sec_transkeys`, `sec_smacmasterkeys_mapping`, `sec_keyreference` (NCD/coding/session keys) —
  **no private signing key** (grep for PRIVATE KEY: none). The private key is BMW-side and not
  obtainable; re-signing a modified image is therefore not a route. This read settles the key
  question (no key present) but NOT layer (5): whether the cluster SoC enforces the signature at
  boot against fused keys is a hardware property and is not in psdzdata. **Modifiable vs signed,
  for the record:** the 604 `cafd_*` coding files are parameter data, not signed code, and are
  editable and reflashable the normal way — but they only flip options the signed app already
  implements and cannot introduce custom full-area HUD rendering. Conclusion for the firmware-mod
  question: the realistic modification surface through psdzdata is coding (CAFD), which does not
  reach a custom tach; modifying the application binary is gated by a signature whose key is not
  present, leaving only the unverified possibility that the cluster does not enforce it at boot —
  an empirical hardware question, not a psdzdata one.

  **Root-of-trust identified — i.MX6 HAB (Claude, static read of the decoded 008 flash, 2026-12-15).**
  This resolves layer (5) above from "probably hardware" to evidence-backed. All from the decoded
  images (no car, no ROM dump, no bypass attempted):
  - **SoC = NXP/Freescale i.MX6, Vivante GC2000 GPU.** Kernel `40800000.bin` carries `i.MX`,
    `Freescale`, `GC2000`, `Vivante`; the HMIEmu QEMU board for this family (`boards/qemu/minidig.c`,
    sibling cluster IC_MID-G3_5) is built on QEMU's i.MX6 sabrelite (`#include hw/arm/fsl-imx6.h`).
    The vehicle's cluster is IC_MID-BO_G4, same i.MX6 graphics-unit family.
  - **Secure boot = i.MX6 HAB.** `nor.bin` holds HAB structures: IVT tag `D1 00 20 4x` (Image Vector
    Table), a `D4` CSF (Command Sequence File) block, and `HAB`/`SRK` strings. HAB lives in the i.MX6
    on-chip boot ROM (mask ROM, not in NOR, not modifiable) and verifies the image's CSF signature
    against the SRK whose SHA-256 hash is burned into OTP/eFuse (kernel references `eFuse`/`OTP`/`fuse`).
  - **No pre-boot verifier in NOR.** The flash region before the signed container
    (`0xDC320000`–`0xDC580000`, 2.4 MB) is near-zero entropy (0.44): fill plus HUD asset-name tables,
    no reset vector, no SHA-256 constants, no RSA exponent. The signed NORboot container begins exactly
    at `0xDC580000` (`nor.bin`+0x260000, magic `NORboot`, declares kernel `0x40800000`; entropy 7.17).
    So nothing in NOR authenticates the container — the authenticator is upstream in the boot ROM.
  - The RSA-1536/SHA-256 verifier that IS in the image (kernel: RSA exponent 65537 near
    `0x30240`/`0x3127c`/`0x3176c`; SHA-256 K-table in `k_image`) is downstream software — it verifies
    units presented at diagnostic flash-programming time and chain sub-images, and cannot be the
    cold-boot root for the container it lives in.
  **Verdict (feasibility, not a how-to):** modifying `5ffc` and booting it on the real cluster is a
  dead end. A changed byte breaks its segment hash; HAB in ROM rejects it at boot; re-signing needs
  the private key matching the OTP-fused SRK hash (BMW's, not in psdzdata). "Patch the bootloader"
  does not apply — the container cannot authenticate itself and the authenticator is mask ROM gated
  by OTP, neither modifiable.
  **Single remaining unknown, hardware-only:** whether the i.MX6 `SEC_CONFIG` fuse is blown "closed"
  on this specific cluster. Closed → ROM enforces HAB (the production case, effectively certain for an
  automotive cluster). Open → ROM runs HAB but does not reject on failure. Not readable from these
  images; it is a hardware read at the car (HAB status via the ROM's OCOTP), deferred until Henry is
  at the car. **Caveat:** the boot ROM itself is not in these images; its enforcing role is inferred
  from the HAB structures + the empty pre-container region + the i.MX6 part ID, not observed directly.
  No HAB-bypass work was done or implied; the standing KB decision holds — do not modify the real
  cluster firmware (it drives the gauges/telltales; a failed flash can brick it).

  **G29 Z4 / G8X M View cross-flash assessment (Codex, 2026-12-14).** Toyota
  specifies an 8.8-inch Supra gauge cluster. BMW's G29 training manual describes a
  12.3-inch cluster and identifies ID7 as the operating concept used with its Head Unit
  High 3. This verifies that the documented complete cluster assemblies differ in
  display specification. Shared PCB or controller hardware remains unverified.
  BMW describes the early G80/G82 M View as an M Mode feature spanning the cluster
  and HUD. SPORT already selects the M tach, shift lights, speed and gear. TRACK
  also selects M View and changes other vehicle systems. A Z4 software load would
  leave a separate compatibility question for G8X M View. The local Toyota ISTA
  `psdzdata/mainseries` contains S18T only. No matching three-car hardware IDs
  (HWEL), bootloaders (BTLD), graphics applications (SWFL), or cross-flash
  verification were established. The Supra 008's compiled M-design state and
  missing stock trigger mappings are documented below and do not establish working
  M View. A read-only comparison of exact cluster and HUD part/revision IDs and
  matching software inventories would be the first hardware compatibility check.
  [Toyota Supra specs](https://pressroom.toyota.com/2020-supra-product-supra/)
  [BMW G29 training manual, Displays and Operation](https://bmwtechinfo.bmwgroup.com/tech_training_manual/ST1834%20G29%20Complete%20Vehicle.pdf#page=149)
  [BMW G80/G82 M Mode](https://www.press.bmwgroup.com/canada/article/detail/T0317595EN/the-new-bmw-m3-sedan-and-bmw-m3-competition-sedan-the-new-bmw-m4-coup%C3%A9-and-bmw-m4-competition-coup%C3%A9).

  **Read-only identification evidence.** With the car connected, Toyota ISTA's
  vehicle test and ECU Identification view can provide the available cluster and
  HUD identification fields. Collect any separate HUD entry only if it is present.
  For a compatible E-Sys session, use Expert Mode → Coding → SVT Actual →
  Read (ECU) → Save to obtain the as-installed unit inventory. Collect full
  HWEL/BTLD/SWFL IDs and versions, model and build date, HUD option, and current
  integration level if available. An OEM parts lookup or an accessible unit label
  can provide a projector part number when there is no separate HUD row. Keep VINs
  and serials out of shared extracts. Request the same read-only evidence from a
  G29 with a factory HUD and an early G80/G82 with iDrive 7 and working M View.
  [ISTA manual, ECU functions](https://www.manualzz.com/doc/6747100/bmw-ista-user-s-manual?lang=uk)
  [E-Sys manual, SVT Actual](https://bimmerguide.de/wp-content/uploads/2022/10/E-Sys_Manual_V22_06_ENG.pdf#page=22).

  **Offline BMW/Toyota cluster catalogue comparison (Codex, 2026-12-14).** A separate
  BMW ISTA install at `C:\EC-APPS\ISTA\PSdZ\data\psdzdata` has S18A KIS
  `000_024_147`. BMW service bulletin 62 03 21 groups G29, G80 and G82 under
  S18A for its 2021 HUD software fix. A read-only HSQL query of the BMW catalogue
  and Toyota S18T KIS `000_005_143` joined `BORDNETZTEILNEHMER`,
  `TECHNISCHEVERWENDUNG` and `TECHNISCHEEINHEIT` at cluster diagnostic
  address 96 (0x60). Toyota's sole matching cluster family is
  `IC_MID-BO_G4-IC`. Its catalogue hardware IDs (WERT 1) are
  `0000476C`, `0000476D` and `0000476E`. Its bootloader (WERT 6) is
  `00005AB0`, and the application/data entries (WERT 8) are
  `00005FFB` through `00005FFE`, all with an `008_000_000` entry.
  The BMW catalogue has five cluster families at that address. Exact ID
  intersections were empty in all three classes. This is catalogue evidence
  against treating a direct donor flash as compatible. The query does not
  identify installed donor or Supra revisions, compare physical PCBs, or
  establish whether a projector is shared. Private reproduction files and
  output are in `_install_work/full-hud-tach/kis-cluster-compare/`.
  [BMW service bulletin 62 03 21](https://static.nhtsa.gov/odi/tsbs/2021/MC-10202474-9999.pdf#page=1).

  **008 TestBmp assets within a signed SWFL segment (Codex, 2026-12-14).**
  `audit_named_asset_spans.py` maps catalogue records 5c and 5d from the
  pinned flat `5ffe.bin` to target addresses using the 008 Toyota ISTA manifest.
  Both are inside `SignatureSegment2` (`D9900000–D99FFFFF`), declared
  RSA-1536/SHA-256 in `swfl_00005ffe.xml.008_000_000:61–67,78–80`.
  The full-HUD sport fixture changed 24,108 bytes in 5c's record and 31,804 in
  5d's record. Those changes are within the declared signing coverage even
  though they are artwork. The emulator's rebuilt NAND CRC and ECC are a
  different integrity mechanism. This audit reads the signed spans and bytes.
  The physical signature verification path and enforcement point were untested.
  Private JSON: `/opt/a90-hud/named-assets.1vcSfk/5ffe-signed-spans.json`.

  **Active strategy for full-HUD takeover (T-014, 2026-12-09, Henry's directive to treat no wall
  as final).** Route AROUND the signed-firmware gate rather than through it — we do not forge
  signatures. Treat the cluster's stock, signed, already-running software as a display SINK:
  enumerate every image/video ingress it already accepts, maximize their geometry, and render
  everything on the head unit (unlocked QNX, root/SSH). Open leads, emulator/offline only:
  (1) the real HUD wall is BINDING, not size: full 408×132 uploads are already accepted by Guidance
  B006 (IDs 0x01000008/09) and a 204×132 upload reaches the live road-image state byte-for-byte,
  but none render; the factory TestBmp node already renders custom content across the full
  408×132 (owner A102 photos). The missing contract is named-package admission — pointing the
  named provider/consumer (TestBmp: provider 0x29ce6c8, lookup 0x2e9de4, names 5c/5d) at an
  uploaded numeric ID. The matched 008 trace targets are TestBmp selector lookup at
  `0x298330`, provider dispatch at `0x2981ec`, and the separate B006 bitmap store routine
  at `0x2bc1b4`. Both interpretations of the earlier `app+0x1917c0` candidate land
  on executable code in this revision. The imgview name-select and 45-entry table
  belong to the separate built-in viewer lead. (Note: the
  320,320/variant-35 pair is in the B006 probe reply; B00E separately advertises variant 33,
  128x128 max — do not conflate.) (2) the other 8 of 10 bitmap slots at
  0x01000000 (app uses 8/9); (3) the POSITIVE admitted resource-type/tag set for the Supra
  Guidance consumer (type 11 is rejected — enumerate what is accepted); (4) PiP lands on the
  CLUSTER, not the windshield (CORRECTED-CANVAS-LIVE: custom pixels appeared in the cluster,
  selection 1 is a cluster request; Supra AA reports a 460×237 physical J29 cluster map at full
  ignition) — so PiP is the path for mode-based CLUSTER content, not the HUD; verify any
  windshield bitmap separately from cluster video and guidance overlays; (5) HU-side compositing fed
  into the accepted ingress; (6) read-only hunt for the J29 drive-mode signal (F32 CDS
  driving.mode COMFORT 3 / SPORT 4 / SPORT+ 5). Rule: every lead ends in a bounded falsifying
  experiment or the one concrete artifact that would unblock it.

  **Codex T-014 evidence, 2026-12-09.** Lead 6: this car's retained CDS registry
  `_install_work/cds-probe.txt:38,49,60,71` advertises `driving.mode35up`. No payload for it was
  captured in the retained local logs. Supra Android Auto reports values 3 and 4 on a J29.
  Its code subscribes to both exact property names and treats 63 (`mode35up`) and 15
  (`mode`) as unavailable. Next evidence needed is one owner-labelled, timestamped CDS
  callback capture through Comfort → Sport → Comfort on this VIN with no HUD output. Verify
  startup/reconnect baseline and unknown or unavailable behavior separately before using it
  to change profiles. Keep the F32 SPORT+ mapping device-specific.
  [J29 report](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto/blob/83f2057d43843fffabc76ac5c287506f617d6065/milestone-7/readme.md#L991)
  [CDS callback](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto/blob/83f2057d43843fffabc76ac5c287506f617d6065/milestone-7/rhmiapp/nbt_aad_app.cpp#L1019-L1047).

  Lead 2: slot 0 was observed occupied on the reference car. The worker uses slots 8/9 as
  alternate image IDs for a single binding; its host fixture preserves all eight other slots.
  The reference owner also verified two complete windshield panels (150×36 and 64×36 source
  images) in two separate RoadInfo entries using slots 8/9. Two images within one entry were
  cluster-only in the earlier comparison. This shows graph attachment changes what draws.
  Factory IDs 0–7 have no verified extra windshield placement. Pinned upstream
  `491f65e`: 4 RoadList codec and 12 resource codec tests passed locally. They validate
  references, bounds and cleanup encoding only. Next decisive stock-emulator comparison:
  matched framebuffer snapshots with one fixed layout and swapped IDs 8/9, then fixed IDs
  and changed list order. An upstream-codec replay verified the three intended cases
  have identical graph metadata and withdrawal. A local framebuffer comparator passed synthetic controls for
  the two permutations, missing fiducials, and baseline restoration independently on both
  displays. It awaits the real matched PNG set or the 008 RoadInfo replay environment to
  produce it. The upstream 008 archive was unavailable from the connected Drive account.

  **Lead 3 result — the positive admitted set (Claude, static, 2026-12-09).** From the retained
  B00E create-instance reply (14 replies, 360-byte body, handle 100; B00E-CANVAS-LIMITS): the
  only raster-image kind admitted is **type 1 bitmap, RLE32 only** (RLE24/PNG/JPEG disabled;
  10 resources at 0x01000000; 128×128 max in that instance). Everything else admitted is
  non-raster: text type 3, composite-text type 10, generic type 7, ListCarousel type 0x1c,
  VoiceRec type 0x2f, model types 0x13/0x2c, and list models 0x16/0x17/0x19/0x1a/0x2d/0x30.
  Type **11** (the richer artwork path that works on BMW Mid via B006 type11/tag12) is
  **rejected on Supra 008** — receiver returns error envelope 81 / code 28, its getter is an
  error placeholder, and List excludes it. Receiver registry services: 0101/B00E/B006/B009/
  B00A/B011; the upload handler lives in GuidanceService/ListService/base RicService.
  **Consequence:** there is no alternative accepted image type to exploit — custom pixels must
  be type-1 RLE32 bitmaps on the same Guidance/TestBmp path, so the lead-1 binding question is
  the whole game for windshield graphics; the other admitted kinds are text/list/model, not
  freeform artwork. (Admitted-in-config ≠ renders-on-windshield, same caveat as lead 1.)
  [Slot evidence](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/OWN-BITMAP-SLOTS.md)
  [Entry comparison](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/ROAD-LIST-LIVE-2026-11-20.md)
  [Complete narrow-tail test](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/DESTINATION-SURFACE-LIVE-2026-11-20.md).

  **Pivot (2026-12-10) — route around Toyota data via a G30-High positive control.** Henry
  confirmed he does NOT have Toyota ISTA/TIS locally (BMW ISTA 4.32.15 at C:/EC-APPS/ISTA has
  S18A, not S18T), and asked us to keep working rather than wait on the S18T pack. HMIEmu ships
  NO firmware (repo 4.5 MB, zero image blobs; start.sh: "the firmware side is not installed
  here" — each family's units come from KIS/PSdZData, missing ones reported present:false). Key
  enabler: HMIEmu's own `docs/families/supra-mid.md` states the Supra cluster `IC_MID-BO_G4` is
  the **same i.MX6 / INTEGRITY / Vivante platform as `IC_HIGH-BO` (g30-high)** — same two QEMU
  boards, same boot container (magic "NORboot", kernel 0x40800000, app 0x49800000, unpacks with
  the g30-high tool), same NAND/GPU drivers, same TCP/IP VLAN 0x49 / 160.48.199.96; only the
  cluster APPLICATION differs. `IC_HIGH-BO` (units 161b,1975,3313-3316) IS in BMW PSdZData —
  obtainable from the BMW ISTA Henry already has (Bryan separately pulled G30 High 005_010_007
  from PSdZData 4.59.40). So the shared-platform binding mechanism (i.MX6 INTEGRITY graphics
  stack, B006 Guidance, bitmap-resource/TestBmp infrastructure) can be exercised NOW on g30-high
  as a **positive control for lead 1**, with no Toyota data and no car. HMIEmu has the tooling:
  `hmiemu/guidance.py`, `someip_guidance.py`, `most_guidance.py`, `ports/hudterm.py`,
  `dev/g30high_hud_force.py`, `setup/g30high_hud_mem.py`. Caveat (precision): Supra-application
  admission differs from the platform (type 11 rejected on Supra but works on BMW Mid; exact
  TestBmp names) — g30-high proves platform mechanics and is a positive control, not Supra-exact
  proof. Parallel split: Codex (has the PC + BMW data) checks BMW ISTA for IC_HIGH-BO units and
  runs HMIEmu g30-high; Claude builds the HU-side RLE32->B006 feeder against the public codecs
  (ric_rle32 + guidance_payload) so content is ready to drive either platform.

  **TestBmp distinction, 2026-12-09.** Upstream's pinned 008 paired-emulator report records
  accepted 408×132 Guidance uploads and unchanged factory TestBmp output through both
  upload/reference orders. A Guidance ACK establishes resource admission. Its RoadInfo
  size/fit limits and the TestBmp named-provider binding are separate gates. The published
  TestBmp verifier tests 256 selectors, 1,024 control records and two startup-source fixtures.
  It reads five bytes (selector, RGB, enable), leaves the provider unchanged, and builds
  descriptors from existing memory/stream inputs. A separate 004 builtin-name lookup
  verifier uses a different exact image/data pair. These are upstream results. The exact
  private image pairs were not located in the checked local workspace, so neither native
  result has been independently rerun here. HMIEmu identifies Toyota service software as the source
  of the S18T data. Upstream identified version 008 members in its privately held Toyota
  S18T PSdZData 4.51.24 Full archive. Toyota lists Supra ISTA under TIS Diagnostics/Scantool.
  Availability of that exact historical archive or 004 through current TIS is unverified.
  [Toyota bulletin](https://static.nhtsa.gov/odi/tsbs/2024/MC-11006148-0001.pdf#page=3)
  [HMIEmu data provenance](https://github.com/st1ng/HMIEmu/blob/4323d0bd9c0cc57b5239618a5ed2f24f325939c6/docs/PSDZ.md#8-the-toyota-gr-supras-data-series-s18t)
  [Upstream archive audit](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/HUD-FULL-ARCHIVE-AUDIT-2026-11-30.md).

  **Local ISTA inventory (2026-12-09).** Windows registers BMW Group ISTA `4.32.15`
  at `C:/EC-APPS/ISTA`. Its actual PSdZData root is `PSdZ/data/psdzdata`. Both
  `kiswb` and `mainseries` list `S18A` and have no `S18T` directory. A read-only
  filename inventory found none of the four required `00005ffb`–`00005ffe` receiver
  members or decoded pairs. The local `Ecu/dme8ff_r.prg` is present and belongs to the
  DME diagnostic workflow. The name-matched `S18T` test-module DLL does not establish
  receiver firmware coverage. The exact Toyota receiver files remain unavailable locally.

  **G30 High bench control (2026-12-10).** HMIEmu `4323d0b` scanned this ISTA tree under
  WSL and listed four G30 High KIS variants and zero available firmware units for those
  variants. Its direct unit lookup returned no entries for SWFL `3313` through `3316`.
  The local `swe` folder contains `fafp`. KIS variant entries identify hardware and software
  combinations. The recipe needs the four actual unit files and targets `3314` version
  `005_010_007` for the NAND setup. Host guidance, statechart, and scanner suites passed
  32 checks with two skips. No receiver ran. When a matching set is available, first capture
  normal cluster and HUD frames, then verify one documented Guidance marker and return to
  baseline. TestBmp source selection is a separate observation. G30 output will be reference
  evidence for the common emulation platform. J29 receiver behavior will still need its own test.

  **BMW programming-data acquisition (2026-12-10).** The local ISTA Downloads folder is
  empty. No registered BMW installer or launcher for programming data was identified here.
  BMW's AOS guide lists ISTA Client and ISTA Programming Data as separate downloads. An
  authenticated entitlement and availability of the historical `005_010_007` files remain
  unverified. No download or installation was attempted.
  [BMW ISTA installation guide](https://bmwtechinfo.bmwgroup.com/tisUI/assets/site_information.pdf#page=6).

  **Toyota bench priority (2026-12-10).** If Toyota ISTA inputs become available, inventory
  the installer or data package before choosing an emulator setup. The HMIEmu authors report
  `kiswb/S18T` and `swe` in the Toyota-edition installer they examined. Toyota's bulletin
  confirms the official download location, while current subscription contents and historical
  versions remain unverified. A complete matching `006_001_002` set fits the public Supra
  recipe. An `008_000_000` set serves the exact 008 native checks and needs a matched 008 setup
  for paired display replay. Keep the Toyota files separate from the existing BMW installation.

  **Toyota ISTA path (Henry, 2026-12-10).** Henry can get a Toyota ISTA subscription + software.
  This is the real unlock and supersedes the G30-High positive-control detour: Toyota's ISTA
  edition carries the S18T programming data (the Supra cluster firmware BMW's data set lacks), so
  we run the actual `supra-mid` family in HMIEmu — Supra-exact answers for lead 1 (binding) and
  lead 2 (slot placement), and the run yields the create-reply/support-profile + allocation that
  completes the HU feeder's upload_candidate() end-to-end. Two checks on acquisition: (1) the
  subscription must include the PROGRAMMING DATA / PSdZData package, not just the diagnostic
  client (same client-vs-data split that blocked the BMW route); (2) HMIEmu's public setup ran
  the S18T cluster at version 006_001_002 and refuses other versions without re-locating three
  application code addresses — so 006_001_002 members are closest to plug-in, other S18T versions
  need a version-adaptation step first. PC/emulator only, offline; no car involvement.
  [008 TestBmp evidence](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/HUD-BOOTED-008-LAB-2026-11-30.md)
  [408×132 external upload contrast](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/HUD-EXTERNAL-FULLAREA-REBIND-2026-12-02.md)
  [004 package lookup scope](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/HUD-UPLOAD-PACKAGE-BRIDGE-2026-11-30.md).

  **Toyota ISTA acquired — 008 cluster firmware in hand (2026-12-11).** Henry installed the
  Toyota ISTA edition to `C:\Program Files\ISTA4J29`; its `PSdZ\psdzdata\swe\swfl` carries the
  full programming data (not diagnostic-client-only — the client-vs-data split that blocked the
  BMW route is cleared). All four S18T cluster SWFL units are present at version `008_000_000`
  (the exact-verifier / car-exact target); `006_001_002` of these units was not present in this
  install. Packed-unit SHA-256 as shipped in ISTA:
  - `swfl_00005ffb.bin.008_000_000` (741,859 B) `c68e47fc677b7b59d0043a704bf8c154fb3a2dadf0ecf5b0285ac462715285db`
  - `swfl_00005ffc.bin.008_000_000` (12,361,461 B, main cluster unit; SWE config `GSS_Appl_signed.cfg`) `43a89d5344ca7f6f4ab970715a9ed2d99d17d1edf80e82c9663e01304eb49dff`
  - `swfl_00005ffd.bin.008_000_000` (524,595 B) `9746280f195ecd813e045a16d8982f71136ee06add872270c41aa3acb994d2e4`
  - `swfl_00005ffe.bin.008_000_000` (9,210,560 B) `efe1713891a02bf1a0794054a692ed3d78414753880ac21fd2009ff20129e152`

  The `00005ffc` unit decodes cleanly with the public HMIEmu setup tooling (`swfl_unpack.py` +
  `norboot_unpack.py` + `nrv2b`), confirming it is the correctly-structured firmware: `swfl_unpack`
  → flat image base `0xDC320000` (two flash regions `DC320000`, `DC580000`); `norboot_unpack` →
  boot container magic `NORboot`, kernel `0x40800000`, app `0x49800000`, initialized-data
  `0x4A450000` — matching the documented g30-high/supra boot layout exactly, all sections
  LZ4-decompressed without error. Measured SHA-256 of the two verifier-relevant decoded sections
  (in-memory form, `norboot_unpack` default padding; reproducible from the packed unit):
  - main app `49800000.bin` (12,873,728 B) `0abbea78eb2be934234bec41a7d947e41aa981e0aa0636413a262821c075e056`
  - initialized-data `4A450000.bin` (37,216,256 B) `35618ff7b03ef3d1d1c33eeae6165c3c6a57023f96f9d5fb8d384ec15c1c1eac`

  Codex independently checked the local Toyota ISTA SWFL directory with Get-FileHash on
  2026-12-12. All four filenames, lengths and SHA-256 hashes above matched the 008 inventory.
  The decoded section hashes and debugger traces are attributed to the Claude emulator run.

  These are the two sections the 008 source-list verifier pins (see "Exact replay checks" below).
  Units staged into the working container for analysis; kept private, never committed (BMW/Toyota
  programming data). To run the 008 verifier: the public `supra-mid` recipe at `4323d0b` is
  qualified for `006_001_002` only, so standing up the 008 bench still needs the version-adaptation
  step (re-locate the three application code addresses) before paired display replay. — Claude, 2026-12-11.

  **008 version-adaptation DONE — the three checksum-routine addresses found and validated (2026-12-11).**
  The "three application code addresses" the 006->008 adaptation needed are the graphics unit's
  Hamming, BCH and CRC-32 routines (HMIEmu `supra_mid` `NAND_VERSIONS`; the NAND image builder runs
  them in unicorn). For `006_001_002` they are `HAMMING=3AE688, BCH=3AE63E, CRC=3B1968`. Located in
  the decoded 008 `00005ffc` application (addressing = file offset + 0x10000, Thumb) and validated
  in-container with unicorn:
  - `008_000_000`: `HAMMING=3AF120, BCH=3AF0D6, CRC=3B2400` (NAND_VERSIONS order is HAMMING,BCH,CRC).
  How confirmed: CRC `3B2400` reproduces the standard `zlib.crc32` exactly on two independent vectors;
  BCH `3AF0D6` disassembles as the table-driven routine (`movw/movt` table at app-addr `0xAFB028`,
  `ldrd`/`eor` cascade, `strd r6,r7,[r2]` -> 8 bytes to the out pointer); Hamming `3AF120` is called by
  its sole caller as `(data, 0x100, out)` — exactly the tool's signature — and is bit-level
  data-dependent (flipping one input bit changes its 3-byte output). The whole checksum-routine cluster
  shifted by a uniform `+0xA98` from 006 to 008 (CRC and BCH both match that delta), and BCH->Hamming
  keeps the 006 `+0x4A` adjacency. End-to-end: the real `g30high_nand.py` with
  `--routines 3AF120,3AF0D6,3B2400` passed its built-in self-check (CRC==zlib, BCH data-dependent) and
  built the full NAND image (unit 5ffe, 1 asset library, 70 blocks) plus the file table; the file
  table's stored CRC-32 matches a fresh zlib CRC-32 over its header. So the NAND/NOR setup side of the
  `supra-mid` bench is plug-in for 008: add `NAND_VERSIONS['008_000_000'] = '3AF120,3AF0D6,3B2400'`
  (and 008 to `VERIFIED` for `5ffc`) to the local HMIEmu `supra_mid` recipe. The two kernel patches
  (`norboot_unpack.py --patch`) also resolve by shape on 008 (cache-level check at `108CA588`, region
  registration at `108B4EB0`). The NAND routine work needs only unicorn (pip). — Claude, 2026-12-11.

  **Full 008 bench boots end-to-end in-container (2026-12-11).** The custom QEMU 11.1.3 with the
  HMIEmu boards was built in the analysis container (download.qemu.org is allowlist-blocked, so the
  141 MB source tarball was downloaded on the PC and staged in; sha256 matches the HMIEmu pin
  `5a8289c7…84b22`; the one build fix was installing system `libfdt` so configure does not
  fetch the `dtc` subproject from gitlab.com, also blocked). With `NAND_VERSIONS['008_000_000'] =
  '3AF120,3AF0D6,3B2400'` added to the local `supra_mid` recipe, `hmiemu setup supra-mid` builds the
  whole 008 image set (nand.img via the validated routines, nor.bin, full.bin RAM image, function-
  processor `k_image.bin`, HUD stand-in `hud_a2000.bin`, stub, coding) with no warning on the graphics
  unit `5ffc`. `hmiemu run supra-mid` then cold-boots the 008 cluster: function processor and graphics
  unit start, the bus wakes on the `510` network-management frame, and BOTH displays render live — the
  cluster (1280x480) and the HUD (480x240) — driven by injected CAN (speed/rpm), with the injected
  speed shown on screen. So the entire 008 bench (QEMU build, setup, boot, both displays) works in the
  container; no car, no PC run needed. Next: the B006 type-1 RLE32 upload->bind test on this running
  bench to capture the create-reply/support-profile + allocation (tag 008) that completes the HU
  feeder's upload_candidate(). — Claude, 2026-12-11.

  **B006 factory create-reply captured on the live 008 bench — allocation matches the real car
  exactly (2026-12-11).** Opened the factory guidance session (names `BMW.IC.Guidance` /
  `ICGuidanceControl`, numbers 3,3,1) on service B006 over the run's announced UDP port of the
  running 008 cluster: it returns handle `0xC8`=200 with a 470-byte create reply carrying the full
  configuration. `ric_shared_trial.allocation_from_reply` parses it to: handle 200, resource_type 1
  (RLE32), dimensions [150,36], resource_id `0x01000009`, resource_ids `0x01000000`..`0x01000009`
  (10 slots), models `{10:0x0A000004, 15:0x0F000004, 17:0x11000000, 29:0x1D00001D, 32:0x20000000,
  33:0x21000000, 34:0x22000004, 40:0x27000004}`. The model offsets and resource_id MATCH EXACTLY the
  values `hu_feeder`'s b006 `build_candidate` hardcoded from the real car, so (a) the emulated 008
  cluster is faithful to the car's B006 admission, and (b) the create-reply/allocation that
  `upload_candidate()` needed (it raised `NeedsCapture` without one) is now in hand from the
  emulator, no car. Capture saved (`factory_create_reply_008.bin`). The own-session approach (custom
  identity `SupraHUD.MarkerTrial`) is REJECTED by the cluster (SOME/IP error type 0x81, rc 1) — only
  the factory service names are accepted, so a draw must go through the factory session (handle 200),
  consistent with the TestBmp-provider binding wall. Transport: `ric_live_trial`/`ric_shared_trial`
  speak SOME/IP over TCP, bridged to the B006 UDP port by `hmiemu.ports.someip_gate.TcpGate` (which
  also dedups the double-answer quirk noted for supra-mid). Still needed for a full `upload_candidate`
  the measured support_profile stream (`pip_trial.measured_support`: support_start/position bytes).
  Next: drive the shared-session RLE32 marker upload + graph on the live bench and check whether it
  renders on the HUD (the binding question). — Claude, 2026-12-11.

  **Binding wall REPRODUCED on the live 008 emulator — uploads acked, nothing renders
  (2026-12-11).** Drove the full shared-session B006 sequence against the running 008 cluster over
  direct UDP (client `0x5348`, `ric_shared_trial.SharedSession` + `SharedDrawingTrial`): factory
  create -> handle 200 (resource_id `0x01000009`, type 1 RLE32, 150x36); `preflight` found all ten
  bitmap slots free; the method-3 RLE32 marker upload was ACKNOWLEDGED with
  `upload_and_presence_confirmed`; the full high-roundabout graph (methods 9/11/10/12/4, state +
  high-roundabout + description + list + initialize) were ALL acknowledged. Yet the HUD did not change
  across a 9 s hold (50 captured frames, zero pixel diff), and no uploaded bitmap appeared on the
  cluster (its frames showed only normal tach liveness). So the 008 emulator reproduces the documented
  no-render result: the upload and graph commands were acknowledged, and the captured HUD frames
  showed no pixel changes. A failure to bind the resource to the rendering provider remains a
  hypothesis. The proposed comparison follows from the TestBmp named-provider analysis (provider
  `0x29ce6c8`, imgview name-select `0x155ed1`, 45-name table `0x1fbac`). Significance: the wall is now
  reproducible in-container, so the fix can be iterated on the emulator with full instrumentation
  (`HMIEMU_DEV_GDB` on the graphics unit, `HMIEMU_DEV_GPATCH` to patch its RAM image) instead of the
  car. Next: attach GDB to the graphics unit and trace what the acknowledged method-3 upload does at
  the upload-cache pointer (`app+0x1917c0`) and name-select vs the factory TestBmp
  (`0x298357`-`0x2983cc`), to find where the bind to the rendering provider is missed. — Claude, 2026-12-11.

  **Graphics-unit GDB access established + address mapping calibrated (2026-12-11).**
  `HMIEMU_DEV_GDB=<port> hmiemu run supra-mid` opens QEMU's debugger port on the running 008 graphics
  unit; `hmiemu/run/qgdb.py <port> <cmds>` drives it (bp/del, `cont`, `log:ADDR:COUNT:SECS` printing
  r0-r3 + lr + the string at r0, `calls:DEPTH:STEPS` call tracing, `pcs` PC-sampling, mem/str/set/reg).
  Calibrated the address mapping against the "TestBmp" anchor (file offset `0x50A024` in the decoded
  `49800000.bin`): the app EXECUTES at low addresses = app-file-offset + `0x10000` (live PC samples
  landed at `0x168662`, `0x3a274a`, `0x1aa1fa`, `0x1d38c`, with kernel PCs at `0x408xxxxx`), and is
  mirror-mapped at `0x49800000` + file-offset (`str 0x49D0A024` -> "TestBmp"; `str 0x51A024`
  (=file+0x10000) also -> "TestBmp"; `str 0x50A024` (raw file offset) -> a different string). So:
  runtime-high VA = `0x49800000` + file-offset; runtime execution (low) VA = `0x10000` + file-offset;
  GPATCH/HMI_VA space = file-offset + `0x10000`; kernel at `0x40800000`+. The KB's code addresses of
  this kind are execution addresses, not file offsets: see the Track A runs below (source-init fires
  at exec `0x298356`; the file-offset reading `0x2a8356` never does). — Claude, 2026-12-11/13.

  **Track A runs 1-2 (debugger): TestBmp activity is boot-only; our payload's placement
  (2026-12-13).** Two boots of the 008 bench under `HMIEMU_DEV_GDB`, with hardware breakpoints and QEMU
  watchpoints driven through `qgdb`. Observations, the same in both runs where both measured them:
  - Source-init: a breakpoint at exec `0x298356` (the KB's `0x298357` read as an execution address)
    fires once in early boot, lr `0x00012900`, r0 `0x00298351`. The file-offset reading (`0x2a8356`)
    never fires.
  - The "TestBmp" string (exec `0x51A024`) is accessed only during boot, about 8 s after attach,
    through the routine at `0x393884`, called from lr `0x124ef4` and lr `0x367804` (r1 = the TestBmp
    pointer, r3 = `0x5f`). With a watchpoint held armed for the whole run there were no further
    accesses during our upload or during 20 s / 2,396 method-11 + method-9 messages that reference
    resource `0x01000009`. The mirror copy (`0x49D0A024`) is never accessed.
  - The imgview name-select candidates (exec `0x155ed0`, `0x165ed0`) were never reached, at boot or
    during our traffic.
  - The "upload cache ptr app+0x1917c0" value does not hold for 008 at either base: the words at exec
    `0x1917c0` and `0x1a17c0` are code-like and dereference to unmapped addresses. The value probably
    comes from another software version or another base; unverified.
  - The 128 bytes at `0x029ce6c8` (the KB's TestBmp provider) are mapped and structured (pointers into
    `0x00AB0000`-`0x0120xxxx`) and byte-identical before and after our upload.
  - After our upload the payload is present at three addresses: `0x00e9f320` (a complete SOME/IP
    message — 16-byte header, then the body), and RLE-stream copies at `0x00fc732c` and `0x02054f4c`.
    A read watchpoint on the `0x00e9f320` copy fired about 2,400 times during the method-11 traffic at
    pc `0x16662a`, called from an unrolled sequence `0x16ba91`-`0x16bb15` that reads consecutive
    indices `0x2f`-`0x36`. Interpretation (unverified): the message deserializer reading each new
    message in a reused receive buffer, not rendering. The other two copies were not read at their
    stream start during that window.
  Run 3 (write + read watchpoints on those three addresses, armed before the upload; the addresses were
  the same as in run 2, so placement is deterministic for this image and traffic):
  - Receive: kernel code at `0x408ceeb8`/`0x408ceec4` copies each incoming message from a kernel buffer
    (`0x40f3c0xx`) into the app receive buffer at `0x00e9f320` (854 bytes for our upload). Each later
    message is copied into the same buffer, so run 2's reads at `0x16662a` were a deserializer parsing
    new messages, not reads of our bitmap (confirmed). Run 4 showed that reader sequence
    (`0x16ba91`-`0x16bb15`) belongs to the method-9 deserializer (entry `0x16b9ee`).
  - Deserialize (method 3): the function at `0x16a8b8` (call site `0x16a8f9`) reads the payload through
    the getter at `0x1665dc` and writes a temporary resource record: rid field at `0x00fc7314`
    (`0x01000009`), type 1, dimensions 150x36, length `0x368` (872, the RLE size), RLE from
    `0x00fc732c`.
  - Store: the function at `0x2bc1b4` (call sites `0x2bc1db`, `0x2bc1f7`) clears a new record and copies
    the RLE (copy routine around `0x3a2c88`) into the stored resource record: rid field at `0x02054f2c`
    (`0x01000009`), type 1, a pointer `0x0061bde8`, 2, 2, 150x36, length `0x368`, `0x00014000`, RLE from
    `0x02054f4c`.
  - Nothing read the stored RLE start (`0x02054f4c`) after it was written, during the store or after it
    (with run 2: none during 20 s / 2,396 method-11 + method-9 messages that reference `0x01000009`).
  - The boot-time TestBmp accesses are name comparisons: "TestBmp" is compared with `hud_warp_control`
    (caller entry `0x124eba`) and with `hud_FrameHud` (caller entry `0x3677ca`), i.e. lookups in
    HUD-specific name tables. The two callers have the same shape (string routine called at
    entry+`0x3a`).
  Run 4 (read watches on the stored record's rid field `0x02054f2c`, its RLE start `0x02054f4c` and the
  temporary record's rid field `0x00fc7314`, armed after the upload; then a breakpoint on `0x16b9ee` and
  a `calls` trace):
  - Zero reads of any of the three during about 10 s of method-11 + method-9 traffic: nothing, in any
    thread, read our record's rid field.
  - The breakpoint caught a method-9 message (receive-buffer header `b006 0009`), which gives the shape
    of B006 message processing: after the deserializer returns, the dispatcher calls `0x15e580` (call at
    `0x1643c4`); it finds the model object by model id under handle `0xC8` through a container at
    `0x02054a90` (`0x2b9c5a`, `0x2bef98`, `0x2bf0b4`, `0x2bf1e4`; model `0x21000000` -> object
    `0x0211d120`), updates it (`0x2bcad2` -> `0x2dd74e`), runs a notify step (`0x2c190c`), and then
    builds and sends the SOME/IP reply (`0x162012` with service `0xb006`, method 9). The session's
    containers (`0x020547xx`-`0x02054axx`) sit next to our stored resource record.
  Runs 5-6 (method-11 only traffic; breakpoint on the method-11 processing call; RAM diff for our rid):
  - Method 11 does not use the method-9 processing call (`0x1643c4` / `0x15e580` never fire for it).
    Its dispatcher case calls the processing function indirectly with `blx r6` at `0x164caa` (r6 from an
    object's vtable, slot `+0x74`; target `0x15e66c`) and builds the reply at `0x164cd2`.
  - Processing (traced): `0x15e66c` -> `0x1a8faa` finds model `0x0a000004` (type 10, high roundabout)
    under handle `0xC8` -> model object `0x0211edb8`; `0x2bc954` copies three fields from the parsed
    message (`0x2dd1ce`, `0x2dd084`, `0x2dd03a`; parsed struct around `0x0112d1a0`) into the model;
    observers are called (lists at `0x0211ea34` and `0x0211d268`); `0x2c190c` -> `0x2b6d54` posts
    (`0x0a000004`, 3, 3) to a queue object at `0x0242aab0` (`0x3a8698`).
  - After the first method 11 our rid `0x01000009` is present in the model object at `0x0211edcc`
    (neighbouring fields: `0x0a`, type pointer `0x0061cad4`, 0, 2, rid) and in the parsed struct at
    `0x0112d1b0`. So the handler does write our picture id into the maneuver model. (The rid copies at
    `0x011294f0`/`0x01129500` seen after the upload are in a reused parse area, not a resource index.)
  Runs 7-8 (no breakpoints; read-watchpoints armed after the upload, so the guest runs at full speed):
  - Run 7 (method 11 hammered for 30 s, 3963 messages): read-watches on the model picture-id field
    `0x0211edcc` and the model's first word `0x0211edc0` saw **zero reads**. The queue object `0x0242aab0`
    was read only by the producer side (pc `0x3a85a4`/`0x3a85b0` lr `0x3a8304`; pc `0x3a86a8`/`0x3a86b4`
    lr `0x2b6827`, r1 = `0x0a000004`), i.e. the posting path itself; that watch was disarmed after 3000
    hits, so a later consumer of the queue could have been missed in run 7.
  - Run 8 (exactly one method 11, then 25 s idle): the RAM diff found the new `0x0a000004` copies at
    `0x011294d8` (reply/parse area), `0x0112d1a0` (parsed struct) and `0x0211edb8` (model). Read-watches on
    `0x011294d8`, `0x0112d1a0`, `0x0211edb8` and `0x0211edcc` all armed OK and saw **zero reads** in the
    25 s after the handler returned. No new copy of the model id appeared in the scanned queue region
    (`0x02400000`-`0x024fffff`), so the posted event probably holds a pointer rather than the id; it was
    not watched in run 8.
  - Run 9 (same single-method-11 setup, plus a scan for pointers to the model object and a diff of
    `0x0242aa00`-`0x0242abff`): after the handler, pointers to the model `0x0211edb8` appear at
    `0x0211d268` and `0x0211ea34`, i.e. in the two observer lists the handler walks. So the model gets
    observer entries on the first method 11. The 512 bytes around the queue object show **no changed
    words** before vs after, so the posted event is either drained before the diff is taken or stored
    outside that window; this is not resolved. Read-watches on both observer entries, the parse copies
    and the picture-id field: **zero reads** in the 25 s idle period.
  Runs 10-14 (full reference chain, after upstream `ric_live_trial.DrawingTrial`):
  - Runs 2-9 never sent method 10 (maneuver description) or method 12 (list), and sent method 9 with
    `active_maneuver_id = ABSENT`. So nothing referenced our element, which explains the zero reads.
    Upstream's chain (RIC-VISIBLE-GRAPH.md): 9 state.active -> 10 description.detailed -> 11 element
    .picture_resource_id -> 3 bitmap.
  - Run 10 sent `9 state(1)`, `11 element`, `10 description` (detailed = element `0x0a000004`, model
    `0x0f000004`), `12 list` (`0x20000000`), `4`, `9 state(2, active = description)`; all six ACKed. The
    element picture-id field is now **read** (2 reads), at pc `0x2b6940` from the method-9 processing
    path (stack `0x1643c7` -> `0x15e581` -> ... -> `0x2b68f5`). Stored RLE / stored rid: still no reads.
    Bench screenshots: the emulated HUD output is black before and after; the cluster change is a
    check-control text rotation. So bench pixels cannot judge HUD visibility.
  - Static, 008 image: the reader is `HmiAggrNaviState::Fetch_HgResource` (fn `0x2b6916`, called from
    `0x2b68ce`). It picks the picture-id field by element type (type 3 `+0x10`, 7 `+0x38`, 10 `+0x14`,
    13 `+0x70`, 0x31 `+0x14`). If the id is not -1 it stores HGB-available = 1 at `this+0x7c`; otherwise
    it logs "detailed maneuver without HGB -> HGB not available" and stores 0. Related strings:
    `HmiAggrNaviState::UpdateGuidingStep: no HG is available; fall back to GS 2`,
    `Ric::DataModel::Common::HgBitmapImage` / `HgBitmapConfig`, `FBX_35UP::HgBitmapImageStruct` /
    `HgBitmapConfigStruct` (a separate high-guiding bitmap model type and a graphics-side transfer struct).
  - Run 13: the HmiAggrNaviState object is `0x023a5b80`; after the chain, `+0x1c` = `0x0a000004`
    (detailed maneuver) and `+0x7c` = 1 (HGB available). Read-watches on both fields: zero reads in 40 s.
    So the navi aggregator accepts our graph and flags the HG bitmap as available, but on the bench
    nothing consumes that flag and the stored bitmap is still never fetched.
  - Run 14: `HmiAggrNaviEnable_Process` (fn `0x2ccb24`, a signal callback) runs at boot. It publishes
    datapool flags through `0x191178`: id `0x1c4` = 1, `0x1c6` = 1, `0x1c7` = 0. The code sets `0x1c7`
    only if `0x1c4` = 1 and datapool id `0xed` = 1 (read via `0x191184`); `0xed` is not 1 on the bench.
    A second callback (`0x2ccad0`, signal 13 = 1) sets byte `0x025bce6e` = 1. Hypothesis (untested):
    `0x1c7` is the HUD-navi enable and `0xed` is a HUD state (HUD on / navi content selected), so the
    HG bitmap consumer stays idle on the bench.
  - Run 15 (negative): forced the datapool `0xed` read inside `HmiAggrNaviEnable_Process` to 1 at boot
    (bp `0x2ccbce`, `[sp+0x13]` 00 -> 01, so `0x1c7` is published as 1), then the full chain. Same
    result: HGB-available set at `0x023a5bfc`, zero reads of it, of `+0x1c` or of the stored RLE in 40 s;
    the HUD frame stays all-black (min = max = 0). So forcing `0x1c7` in that one callback is not enough.
    Either other inputs gate the HUD navi consumer, or the bench HUD path is inactive for a reason
    unrelated to navi (all-black output even with no traffic suggests the HUD layer may not run on the
    bench at all; not yet checked).
  - Run 16 (HUD lit): HMIEmu's supra-mid doc says the HUD only switches on once the function processor
    reports "display on" (about 150 s guest time in their lab run). Runs 1-15 sent traffic before that,
    with an all-black HUD frame. Run 16 (QEMU cap 600 s, speed 50 + rpm on CAN, chain sent only after
    `hud.png` had non-zero pixels; `0xed` still forced) gave the same result: HGB-available set, zero reads
    of it, of `+0x1c` or of the stored RLE in 40 s. The HUD frame changes after the chain were the HUD's
    start-up animation (orange band sweeping in), not our marker. Consistent with HMIEmu's note for this
    unit: its HMI has no `TS_Navi_Switch` and draws guidance in the instrument display only; with the HUD
    on, factory guidance still did not appear in the HUD (one run, theirs).
  - Run 17 (positive control, factory-style guidance): HMIEmu `probe supra-mid guidance` with the guidance
    writer built from nbtevo-carplay-advanced `src/kombi.h` + the host harness in `tests/test_kombi.py`.
    The host build assumes BSD sockets (QNX/Mac `sockaddr_in` with a length byte, BSD SOL_SOCKET
    constants), so on Linux it fails with "connect failed or timed out"; a local copy with the socket shims
    translated to Linux connects (private build, not committed). With it (right turn, "Main Street", 300 m,
    HUD lit): the HGB flag at NaviState `+0x7c` **is read**, at pc `0x2b6330` (lr `0x2b60f1` / `0x2b6121`),
    in a callback dispatched through `0x1aa15b` (r0 = 13 is the guiding step, see run 18); `+0x1c` is read at `0x2b67c2` /
    `0x2b67e4` from the method-11 path. Fetch_HgResource ran on the factory element `0x0211eba8`, type 7
    (no picture), so the factory flag = 0 (an arrow, not a bitmap). In runs 1-16 the event-13 callback never
    ran. Difference in session handling: HMIEmu's RicSession sends `ric_initialize` (method 4 with the
    handle) right after create, before any graph; our traffic sent method 4 only inside the graph (or not
    at all). The writer itself uses client id `0x7E01` over TCP through HMIEmu's gate.
  - Run 18: our chain in HMIEmu's order (create, method 4 right after create, upload, 9 state(1), 11, 10,
    12, 9 state(2, active)). Now `+0x1c` is read by the same readers as in the factory run (`0x2b67c2`,
    `0x2b67e4`) and the HGB flag is set to 1, but the HGB reader `0x2b6330` still does not run.
  - Static, why: `0x2b6330` is inside `HmiAggrNaviState::UpdateGuidingStep` (fn `0x2b6220`, called from the
    datapool-`0x1e1` callback `0x2b60ca`). It derives a guiding step (GS, `this+0x2c`) from the distance to
    the maneuver (double compares; "not initialized m_mnvrDistanceToTarget = -DOUBLE_MAX" when unset), and
    only when GS >= 13 does it read the HGB flag (available -> stay at GS; not available -> "no HG is
    available; fall back"). The `r0 = 0xd` in run 17 was GS = 13, not an event id (correction of the run-17
    note). Our description had `distance_id = ABSENT`, so GS never reached 13.
  - The factory template (nbtevo-carplay-advanced `src/kombitemplate.h`, 97 frames captured from a J29
    head unit) has per maneuver: road (method 3, type 3), type 39 (method 14), type 34 (method 10), element
    type 7 (method 11), distance type 29 (method 10), description type 15 (method 10, detailed = element,
    distance = type 29), list (method 12), method 4, state (method 9).
  - Run 19 (first live guidance from our own client): create, method 4, upload, then the factory template
    frames 0-26 and 28 sent raw from client `0x5348` (upstream's `SharedSession` guard refuses template
    model/resource ids as "outside selected allocation" before sending; the cluster itself accepts them),
    our type-10 element as model `0x0A000000` with picture id `0x01000009`, template description 29
    re-encoded with `detailed = 0x0A000000`, then frames 30-32 (list, method 4, state with active = the
    description). All 34 messages ACKed by the cluster. GS reaches 13; UpdateGuidingStep reads the HGB flag
    (13 reads); Fetch_HgResource sets HGB available = 1 for our element. The emulated instrument display
    shows the guidance panel ("Main Street", "600 ft"), but the maneuver graphic slot is empty (no arrow, no
    marker); the HUD frame does not change. Screens: private captures, not committed.
  - Run 20 (run 19 + watches on the stored record): during the template replay (method 2/3 resource
    frames) a container lookup at `0x2c0152` (container `0x02054a94`) walks the store and reads our stored
    rid (keys `0x01000009`, `0x03000000`; callers lr `0x2b9b85`, `0x2beebb`, `0x2beed9`). After our element
    is processed (HGB available = 1), nothing reads the stored rid or the stored RLE. So the renderer still
    never resolves our picture id to bitmap data.
  - Static, type records (custom descriptors: vtable `0x00aeefa4`, name, type id): the stored record is
    `Ric::DataModel::Common::BitmapImage` (descriptor `0x0061c090`, id `0x00d15716`); our element is
    `Ric::DataModel::Guidance::ManeuverHighRoundAboutElement` (`0x0061cc38`). A separate
    `Ric::DataModel::Common::HgBitmapImage` exists (descriptor `0x0061c0cc`, id `0x00d15717`, next to
    `AbstractImage` `0x0061bf18`).
  - Run 21: full B006 create-reply configuration dumped (22 entries). Resource configurations: tag 33 =
    resource type 1 (`0x01000000`+, 10 ids, 150×36, RLE32 only) - the one upstream uses; **tag 35 = resource
    type 2 (`0x02000000`+, 5 ids, 320×320, trailing bytes `01 00`)**; tag 36 = resource type 3 (10 ids, 40,
    text); tag 32 = resource type 7 (2 ids). Interpretation (unverified): type 2 is the high-guidance bitmap
    (HgBitmapImage) that a ManeuverHigh element's picture id is meant to reference. Control in the same run
    (factory type-7 element + original description): no guidance panel appeared in the instrument display
    snapshots, unlike runs 19-20 with our type-10 element; not understood yet.
  - Run 22: type-2 upload (id `0x02000004`, 320×320 RLE32 marker, 12,518-byte body) over UDP timed out
    with every tag tried (2, 1, 3, 4): HMIEmu's gateway sends one Ethernet frame per UDP datagram and does
    not fragment, so oversized datagrams never reach the cluster (emulator limit, not a cluster verdict).
    Its TCP path (ports.json `someip.tcp.30502`) segments writes into 1000-byte pieces.
  - Run 23 (B006 session over TCP via `someip.tcp.30502`): the type-2 upload (id `0x02000004`, 320×320
    RLE32, tag 2, 12,518 bytes) is **accepted** (rc 0). Template replay + our type-10 element with
    picture id `0x02000004`: all 35 messages ACKed; Fetch_HgResource sets HGB available = 1. Emulated
    screens: no new content (HUD start-up animation only; instrument guidance panel did not appear in
    this run's snapshots). Whether anything reads the type-2 bitmap: run 24.
  - Run 24: RAM scan right after the accepted type-2 upload finds the payload only in receive buffers
    (`0x00e9f...`, `0x00ea0...`) and the parse area (`0x00fc7...`); no persistent copy in the scanned
    store ranges (`0x00e00000`-`0x011fffff`, `0x01000000`-`0x013fffff`, `0x02000000`-`0x027fffff`), unlike
    the type-1 bitmap at `0x02054f4c`.
  - Runs 25-26 (store function `0x2bc1b4` bp; store lookup `0x2c0144` bp armed after the type-2 upload,
    logging keys with type byte 1 or 2): the store function runs once, for the type-1 upload only (writes
    record `0x02054f2c`). The type-2 upload never goes through it. After the type-2 upload, no lookup of a
    type-1 or type-2 key occurs in that container, including after our element references `0x02000004`.
    These runs did not identify the type-2 store or consumer. Run 27 subsequently observed a type-2
    lookup in the shared container during upload handling.
    (Run 25 lost the session: breakpoints in the lookup loop slowed the guest past the client's 2 s
    presence-check timeout.)
  - Run 27 (method-3 deserializer bp armed just before the type-2 upload, then a call trace): processing
    path of a type-2 upload: method-3 caller `0x15e848` -> `0x1a9be2` -> handle's resource store via
    `0x1a9886` (returns `0x02054818`) -> resource-add `0x2b9b26(store, rid 0x02000004, type 2, handle 0xC8)`
    -> type check `0x2bb14c` (returns 1) -> lookup `0x2beec8` in container `0x02054a90` (vtable `+0x44`
    lookup at `0x2b9b82`). This confirms that the type-2 upload path queries the shared container.
    The lookup alone leaves successful insertion, the record creator, pixel storage, and the display
    consumer unverified. In this run the client timed out because the call trace stalled the guest
    (the uploads arrived late; a later lookup of key `0x02000004` from `0x2b9b85` was seen at 235.7 s).
  Status: emulator traces show that the bitmap is stored and method 11 writes its resource ID into
  the maneuver model. The complete reference chain in runs 10–14 let the navigation aggregator read
  that ID and publish HGB availability. In run 16, after the HUD lit, the watched availability flag,
  detailed maneuver ID, and stored bitmap had zero observed reads in 40 s. Forcing the candidate
  navigation-enable flag in runs 15–16 did not change that result. Runs 17-19 resolved the activation question for
  the instrument display: the HGB flag is read inside UpdateGuidingStep, which needs a distance model
  (guiding step >= 13). With the factory template graph (run 19) the guidance panel shows from our own
  client and our element is flagged HGB-available, but no bitmap is drawn in the maneuver slot. Run 20:
  no renderer read of the watched type-1 bitmap was observed. Run 21: the create reply also advertises
  resource type 2 (320×320). Run 23 tried it with a bitmap payload over TCP, before its video format
  was identified.
  Runs 28-30: type 2 is the picture-in-picture video resource; with the factory video path (type-2
  set-resource, element high-guidance field, B009 display sink, video frames) our own picture is drawn
  in the emulated instrument display (run 30). Whether the HUD (selection 0) can be selected remains open.
  Caveat: CPU watchpoints see only
  CPU accesses through the watched virtual address; an access through another alias or by DMA/GPU
  would not show, though an RLE stream would normally be decoded by the CPU first. — Claude, 2026-12-13.

  **Retained vehicle capture audit (Codex, 2026-12-15).** The offline
  `_install_work/full-hud-tach/audit_display_sink_capture.py` decoded 13
  B009 OfferService entries from `003-vlan73-someip-capture.log`. Its event/RPC
  phase contained 128 TCP frames, 42 snapped short. No complete B009/8001
  event was identified inside a captured segment. The `012` capture was
  UDP-only and filtered to the gateway exchange. There is no verified
  HUD-navigation activation marker in these recordings. Complete HUD and
  cluster event controls and truncated-event controls passed. This confirms
  the service advertisement on the car. Destination selection and
  reconstructing messages across TCP segments remain open.

  - Run 28 (Codex's C1 checkpoints, TCP session, template graph, type-10 element -> picture id
    `0x02000004`; breakpoints only, armed just before the type-2 upload): `0x1a9c12` record pointer
    `0x0211d078`; `0x1a9c26` copy result 0; `0x2bfc30` occupancy byte `0x0211d118` set to 1; `0x2bf1dc`
    index update on container `0x02054a90` (record `0x0211d078`). So the type-2 upload is **committed**.
    Record content at commit and at run end: `+0x00` id `0x02000004`, `+0x04` type 2, `+0x08`
    `0x0061be48`, `+0x0c` vector count **0**, `+0x10` capacity 2, `+0x14`-`+0x1f` all zero. Our 12,488-byte
    RLE32 payload is not in the record (consistent with Codex's static finding that the type-2 branch has
    no bulk copy); the count 0 suggests our body did not match the type-2 field layout. Read-watches on
    record `+0x00/+0x14/+0x18`: zero reads in 40 s. NaviState at graph end and at run end: `+0x24` = 2,
    `+0x2c` (guiding step) = 13, `+0x38` = 4132.0, `+0x40` = 3952.0 (doubles), `+0x7c` = 1. Instrument
    guidance panel: not visible in this run's snapshots.

  - Run 29 (C3 controlled comparison: one boot, one TCP session, template graph fixed; only the type-10
    element's picture id varies, NaviState read at each step): type-1 id -> `+0x7c` = 1, `+0x2c` = 13;
    type-2 id -> 1 / 13; none (`0xFFFFFFFF`) -> 0 / **12**; type-1 again -> 1 / 13. `+0x24` = 2 and the
    distances 4132.0 / 3952.0 stay fixed. This confirms dynamically that a picture id only switches the
    guiding step between 13 and the fallback 12. The instrument guidance panel did not appear in any
    variant. Across runs 19-29 it appeared only in run 19; run 20, with the same UDP setup and a type-1
    picture, showed none. So the panel in run 19 is not explained by the picture choice; it looks like
    bench timing (as the HUD's own start-up is, per HMIEmu). C3 closed as "not picture-dependent; cause
    unknown".
  - **Resource type 2 is the head unit's picture-in-picture video, not a bitmap.** HMIEmu
    `hmiemu/ports/pip_template.py` (after NBT-AAD's pull request 232, checked by HMIEmu on the emulated
    G30 "IC High") adds before the route: method 2 "check resource" and method 3 "set resource" for
    `0x02000000` with tag 3 and payload `rid, type 2, width (u16), height (u16), colour depth 0,
    packaging 1`, and sets each type-7 detailed maneuver's high-guidance resource (element bytes 35-38)
    from `FFFFFFFF` to `0x02000000`. With that the cluster's guiding step reaches the picture step near the
    turn, it switches its video input on and shows the head unit's video in place of the right dial, or in
    the HUD when coded for navigation there. The video comes over the display-sink hand-over (service
    B009: event 8001 "new display sink" with scale, width, height, selection 0 = HUD / 1 = instrument
    display; answer 0001 "sink switch complete") and frames on the video link whose first bytes carry a
    frame number and the display plane (0 = HUD, 1 = instrument display); see `pip_frames.py`,
    `pip_picture.py`, `display_sink.py`. HMIEmu's supra-mid notes: the cluster asks for 460×237 for the
    instrument display (selection 1) and shows the video there; a HUD picture (selection 0) was not tried.
    This explains run 28's empty type-2 record (an RLE body in place of the video description).
  - **Run 30: first custom image shown by the (emulated) 008 cluster.** One TCP B006 session from client
    `0x5348`: create, method 4, method 2 check + method 3 set for video resource `0x02000000` (tag 3,
    800×480, depth 0, packaging 1; ACKed), then template frames 0-32 with the type-7 element's
    high-guidance field (bytes 35-38) set to `0x02000000`. In parallel HMIEmu's `DisplaySink` (B009 via
    `someip.tcp.30503`) and `VideoFeed` (video port) from our own script: the cluster offered B009, we
    subscribed, it sent "new display sink" **selection 1 (instrument display), 460×237, scale 1.0**, and we
    sent our own 460×237 test card (magenta, green circle, text) twice a second. About 80 s after the
    graph (once guidance reached the picture step) the instrument display shows our test card in the
    guidance panel, under "Main Street", with "600 ft" and the distance bar overlaid. The HUD shows only its
    speed and fuel symbol (the cluster asked for selection 1, not 0). Screens: private captures.
    Meaning: the factory high-guidance path is a video window whose content the head unit supplies; on
    the emulated 008 unit it accepts arbitrary pictures. Open: whether this HMI ever asks for selection 0
    (HUD) and what controls it (coding "navigation in the HUD", HMIEmu's note that this HMI has no
    `TS_Navi_Switch`), and the car-side video link (the cluster variant `IC_MID-BO_G4-IC-APIX_HUD`
    receives the head unit's video over APIX).
  - Run 31 (music-player content in the same window): run-30 path, our renderer draws a 460×237
    music card (generated placeholder art, title, artist, album, progress bar with elapsed/remaining
    time), sent twice a second; template road texts (method 3) and distance texts (method 10, type 29)
    replaced by same-length spaces. The window appeared within 5 s of the graph and stayed for the whole
    120 s; the progress bar updates live (0:06 -> 1:05 between snapshots); no street name. Remaining
    overlays: the distance unit "ft" and the orange distance bar at the window's right edge. The visible
    window is about 407 px wide (x 836-1243) and 218 px high (y 126-344), so the right ~50 px of a 460-px
    card are hidden. Candidates (untested): the type-29 distance model's bar byte (255 = hidden, per the
    nbtevo writer) and its unit byte.
  - Runs 32-33 (music card cleanup): card drawn inside the measured visible area (405×216 at the top
    left of the 460×237 frame, rest transparent): full title and remaining time visible; the cluster fades
    the window's left edge. Type-29 distance model: `body[22]` (red distance bar) set to 255 -> ACKed and
    the bar is no longer drawn. Unit byte (after the distance text; template value 5 = "ft") set to 255
    -> ACKed, but the cluster then draws "km", so it shows some unit text for any value tried (only 255
    tested). Window start time varies between boots: about 5 s after the graph in run 31, between 10 and
    120 s in run 32, about 95 s in run 33 (snapshot interval 5 s); once up it stayed until the run ended.
    Run 33 also saw one B009 subscription refused, then accepted on the next offer.

  - Run 34 (Codex checkpoints, observe only; music-card traffic): `0x1a8002` never fired. The display-sink
    request was serialized once at `0x1a809c` (77 s; lr `0x1a7d99`, stack `0x1a7f1c`, `0x15d4d0`,
    `0x175ebd`) with **selection 1**; capture action 649 (`0x2a7086`) followed at 78.4 s; the metadata
    handler (`0x2b86fc`, `0x2b8734`) ran per received frame with an incrementing counter (`r2`). The
    `0x1ee` callback `0x2b7ecc` fired once at boot (5.7 s); `0x2b8b9e` did not fire.
  - Run 35 (selection forced to 0 at `0x1a809c`, `r1` 1 -> 0): the cluster's event 8001 then carried
    **selection 0, 277×160** (the HUD size); our feed answered and sent plane-0 frames of 277×160. Result:
    the cluster drew those frames in the **instrument display** video window (smaller card, same place);
    the HUD output did not change. So the request's selection controls the size asked for, but on this
    unit the captured video is composited only into the instrument display, consistent with Codex's
    static H2 (HUD metadata branch present, no stock HUD composition path found). Getting the picture
    into the HUD would need a different route than the stock high-guidance video window.
  - **Goal restated by Henry (2026-12-13 22:51 ET): completely overwrite the HUD and show a sport tach
    like the G8X M cars.** Static string leads in the 008 application `49800000.bin` (execution VAs):
    `imgview` / `imgviewHUD` (command names at `0x004940e0` / `0x004940f0`; messages at `0x00154e64`-
    `0x00155264`: argument count check, image decompression, window creation, "Image Display Failed")
    - a built-in image viewer with a HUD variant; HUD framebuffer layers `fbhandle_hudLayer_t` /
    `fbhandle_hudBgLayer_t` (`0x0015613c`-`0x001566a8`); HUD controller states
    `TS_HudControl.r.HC.Design.AG` / `.Design.MDesign` (`0x00662f39` / `0x00662f56`), event
    `evHc_HudMDesign` (`0x00649633`), `TS_HudControl.r.HC.MStartUp.StartUp.r.AG` / `.r.MSport`
    (`0x0067434f` / `0x00674378`), `TS_HudControl.r.HC.HudSelection.HS.Navi.On/Off`; a `Shiftlights`
    widget with its own state machines (`WS_Shiftlights`, `Logic_Shiftlights`, `RM_Shiftlights`,
    `HmiShiftlights_ReqShow/Hide`, `Cdam_node_donut`); signal mapping names
    `IF_SR_UCV_HMIGAUGEVALUES_TACHOMETER`, `IF_SR_DFE_VARIANTE_TACHODIGITAL`. Not yet known: whether
    the HUD M design has its own scene/graphics in this firmware's asset package and what selects it.
    `boot/4A450000.bin` is the NORboot initial-data section. It has the `ProjectBMW_35up.VASHMI`
    header and is mostly zero padding in its expanded representation. The identified bitmap
    asset catalogue is in the separate `00005ffe` image.

  - **M-mode -> HUD path is cut on this firmware (static, Claude 2026-12-13).** Henry: on BMW M cars
    the HUD M design is selected by choosing an M mode (M button, or M1/M2 presets). The 008 application
    has the matching receive handlers: `0x14e4e2` reads Rumba frame `0x5a` signal 5
    (`ST_MDRV_2_DISP_HUD`, via `0x13ea94`), stores it as internal signal key `0x145` (`0x1427b8`), looks
    the key up in the signal->datapool table and writes the mapped datapool via `0x191178`; if the key has
    no entry it logs "Missing signal mapping from Rumba -> HMI: ..." (adr at `0x14e528`). The table is
    static: lookup `0x3fdc66` scans 244 `(datapool id, key)` pairs at `0x00b1da24` (keys `0x34`-`0x162`).
    **Keys `0x145` (`ST_MDRV_2_DISP_HUD`), `0x144` (`ST_MDRV_2`) and `0x13d` (`CTR_DISP_MDRV_3`) have no
    entry**, so these CAN inputs never reach the HMI on this Supra build (neighbours such as `0x147`,
    `0x14b`-`0x14e` are mapped; key `0x139` -> datapool `0xed`). The HUD M-design chart states and event 129
    are compiled in, but their stock M-mode trigger is not wired. Whether event 129 can be raised another
    way (coding/variant, injected event) is open.
  - **HMI event injection on the 008 bench (runs 36-37).** Chart event post function `0x2a5e7a` (r0 = event
    number; ring of 1000 16-bit entries, write at `0x2a5ed6`, wakes the pump `0x2a5c72` on the first entry;
    the first post at start-up is 0 = `SE_RESET`). Event names start at `0x00658ba6` (`SE_RESET`,
    `SE_NOACTION`, then the `ev...` list; 1,630 names); by position `evHc_HudAGDesign` = 124,
    `evHc_HudMDesign` = 129, `evHc_HudSelectionOn` = 131, `evShiftlights_Enable` = 1393,
    `evShiftlights_On` = 1399 (matches Codex's event-table indices). Injection as HMIEmu's
    `g30high_events.py`: stop at a function entry (a natural post, or the datapool setter `0x191178`, which
    is called often), save registers and CPSR, call `0x2a5e7a(event)` returning to a breakpoint at
    `0x2a5e78`, restore. Run 36: no natural post occurred within 20 s, so 129 was not injected; 1393 and
    1399 were (the HMI then posted 1394 itself). Run 37 (plan 60 s after the HUD lit, rpm 6500, speed 80):
    129, 1393 and 1399 all injected via the datapool-setter stop. Result: no visible change in the HUD
    (speed, bars, low-fuel icon blinking on its own) or the instrument display (only needle motion); no
    shift-light graphic. Whether the chart took the transitions (required/forbidden states of records
    178/179) was not checked; posting the event alone does not switch the HUD to an M design on the bench.
  - **Chart check of HUD M design and shift lights (static, HMIEmu `statechart.Chart` with the state-name
    anchor set to `TS_HudControl.r.HC.Design.MDesign`; 1,630 events, 2,736 states, 10,052 transitions).**
    Event 129 `evHc_HudMDesign`: record 178 requires only `Design.AG` (no forbidden states, no guards, no
    actions), enters `Design.MDesign` and raises internal event 1787; record 179 is the self-transition.
    **No transition reacts to 1787, and no transition requires or forbids `Design.MDesign`** other than
    the design toggles themselves (records 169/178/179). For comparison, 124 `evHc_HudAGDesign` raises
    1782, which enters `MStartUp.StartUp.r.AG` (record 1955); `MStartUp.StartUp.r.MSport` is entered by
    internal event 1663 (record 1678). So on this Supra build the M design state drives no HUD layout,
    widget or tach in the chart (any effect would have to come from code that queries the state directly;
    none was visible on the bench, runs 36-37). Shift lights (`WS_Shiftlights` / `Logic_Shiftlights`):
    enable (1393) and on (1399) set availability and on/off; becoming active/visible additionally requires
    the power state `PWF_AbFahren` (with `PWF_AbWohnen`) and runs show action 396 (records 2295, 9531,
    9538, 9554, 9556); hide is action 395 (record 9547). The bench is not in `PWF_AbFahren`, consistent with
    no shift-light graphic in run 37. Which display shows the shift lights is not established.
  - Run 38 (Codex's rpm bench check; speed 80 fixed, rpm 1000 -> 3500 -> 6500 on CAN `0F3`, 20 s each,
    HUD lit): breakpoints at the tach handler `0x149f04`, HUD speed widget callback `0x23621e` and speed
    publishers `0x2d1b54` / `0x2d1b74` saw **zero hits in every phase**; the rev-counter needle stayed at
    rest and the HUD changed only by its own animation. HMIEmu's supra-mid notes say the same (engine
    speed on `0F3` does not move the needle; also on g30-high). So the bench does not deliver rpm to the
    HMI on this test and cannot yet test an rpm -> HUD path. Constant speed is consistent
    with the absence of speed-callback hits; the run did not include a changing-speed breakpoint control.
  - **R4 preflight:** On the verified 008 graphics image, the tach handler at `0x149f04`
    reads Rumba message selector `0x30`, signal `1`, into a two-byte value via `0x13eaa0`
    before publishing key `0xdf` / datapool `0x116`. The matching Toyota `00005ffb` unit
    decodes at base `0x01000000`, 1,572,864 bytes, SHA-256
    `1a317ded67b49d6247e1e6c4802e9c8e7150b0983856a260603490e8699f3aa8`.
    HMIEmu `supra_mid/controls.json` marks its `0F3` RPM control unverified and requests
    ignition on plus `engine_state=2`. The recorded run does not establish whether the function
    processor accepted `0F3`, emitted `0x30`, or requires another input. Compare the actual
    bench CAN bytes and the FP-to-graphics traffic, using a changing-speed phase to verify the trace.
  - **Run 39: rpm reaches the HMI with vehicle state 12 (first moving rev counter on the bench).** Own
    CAN sender using HMIEmu's encoder (`hmiemu.probe.Message`: counters and CRC as controls.json),
    messages 510, 03C, 380, 1A1, 0F3 (`engine_state` 2). Phase 1 (03C `vehicle_state` 10, speed toggling
    50/90 every 5 s, rpm 1000): positive control OK - speed publisher `0x2d1b74` (r1 = datapool
    `0x2b5`, lr `0x1aa713`) and HUD speed widget callback `0x23621e` (lr `0x236e9d`) fire; the Rumba
    getter `0x13eaa0` reads selector `0x30` signal 0 (lr `0x149cd9`). Phase 2 (`vehicle_state` 12, speed 80,
    rpm 3500): same hits; no tach handler hit within 25 s. Phase 3 (`vehicle_state` 12, rpm 6500):
    **tach handler `0x149f04` fires** and reads selector `0x30` signal 1 (lr `0x149f13`); the instrument
    display's needle sweeps to about 6.5k with its grey sweep band and the lower field changes to trip /
    odometer ("READY" text remains). The HUD shows only its speed and bars; no rpm element appears.
    Bytes sent (first frame per phase): 03C `2900000000010a00` (state 10) / `9c00000000010c00` (state 12);
    0F3 `1940062000000000` (1000), `09e0152000000000` (3500), `a2a0282000000000` (6500); 1A1
    `0000001401` (80 km/h). Whether state 12 or the time after the switch (tach hit about 10 s into phase 3)
    is the condition was not separated.
  - Runs 40-41 (route-1 probe of the stock HUD speed widget; vehicle state 12, rpm 6500, speed toggling
    50/90 every 3 s): the publish at `0x2d1b74` (datapool `0x2b5`) payload is 12 bytes; byte 0..1 = the
    shown speed value (LE; 0x33 = 51, 0x5b = 91), bytes `+6..+8` = digits (`00 05 01` for 51, `00 09 01`
    for 91), bytes `+9..+11` `01 01 02`. Overwriting the value at each publish: 6500 / 3500 / 999 -> HUD
    kept showing "81" (the first value, from 80 km/h); 120 -> HUD showed **"091"** (three-digit layout with
    the actual digit bytes 0, 9, 1). Run 41, overwriting value and digit bytes together ((650; 6,5,0),
    (888; 8,8,8), (42; 0,4,2)) at 12 publishes: HUD stayed at "81". The HUD speed did not follow the real
    50/90 toggle either. So this publish alone does not drive the HUD redraw; another condition (change
    detection, layout switch, or a separate HUD speed source) decides when the HUD digits update. In run
    40's first boot the HUD never switched on (dark); the second boot lit at loop 30.
  - **Full-HUD track: stock production-test HUD image path (run 42).** Henry (2026-12-14 01:09 ET):
    focus on a full-HUD takeover. The image viewer table lives in RAM at start-up (names `0x00c7fbac`,
    descriptors `0x00c7fc60`, count byte `0x00494670` = 45): 43 images 1280×480 for the instrument
    display (black mura, chess, flicker, full colours, gamma, gradients, greyscale, image sticking, colour
    checker...) and **two 480×240 HUD test images, `480x240_TestHUD_red` and `480x240_TestHUD_text`**
    (descriptor: width u16, height u16, compressed size u32, data pointer). The handler `0x154f4e`
    (`argc == 2`, `argv[1]` = name) looks the name up (`0x156378`, basename compare), decompresses with
    `0x17e638`, creates the HUD window with `0x155690(1)` and shows it with `0x156214(1, image)`. Called on
    the live bench via GDB (HUD lit, normal HMI running): serial log `[PROD_TEST] INFO imgviewHUD:
    '480x240_TestHUD_red'` then `[PROD_TEST] ERROR imgviewHUD: No window was created!`; HUD unchanged.
    Static follow-up: the HUD branch has two early state checks, plus a separate native window
    creation result; `0x155832` is an early-path join, and the wrapper reports the same error on
    nonzero start result. Run 42 alone does not identify which branch fired or prove that normal
    HMI ownership is the cause. The viewer selects built-in images and no external pixel input
    was found. HMIEmu's `hud.png` is derived from GPU resolves (`vivrender.py`); a separate layer
    would need an output capture that includes that layer before asserting optical composition.

  **Codex full-HUD alternatives review (2026-12-14).** Independently rechecked road-image
  disassembly in the hash-matched Toyota 008 app. `0x2dbf5e` and `0x2dbf8a` narrow dimensions
  from halfwords to bytes; the widget additionally checks total width and row height at
  `0x267ff4` and `0x26804a`. The upstream positive control is 150×36, while a 204×132 image
  reached the consumer's road-image state byte-for-byte and rendered no custom HUD pixels.
  A separate-entry 64×36 tile showed on the reference windshield. This supports additional
  **horizontal** layout work on that reference, with no evidence of arbitrary vertical placement.
  [Road image limits](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/HUD-ROAD-IMAGE-LIMITS-2026-11-30.md)
  [Separate-entry live result](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/DESTINATION-SURFACE-LIVE-2026-11-20.md).

  Upstream tested full-size uploads before and after factory TestBmp replacement. Uploads
  were accepted, while the resolved TestBmp provider remained tied to a compiled name and its
  factory pixels. The tried stock combination does not bridge external numeric resources to
  the full-area consumer. The initialized Supra loader comparison found no supported runtime
  activation route in its observed namespace. These tests exclude specific mechanisms, not
  every possible stock interface. [Full-area rebind](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/HUD-EXTERNAL-FULLAREA-REBIND-2026-12-02.md)
  [Loader comparison](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/V3-NONFLASH-ACTIVATION-2026-12-04.md).

  Toyota ISTA `swfl_00005ffc.xml.008_000_000:9,61–67` directly identifies the application
  SWFL itself as signed (RSA-1536/SHA-256). That establishes package provenance and scope, not
  where a physical cluster checks it, a boot-ROM fuse state, or acceptance of modified code.
  Keep the modified-emulator renderer as an offline visual reference. A factory-projector
  hardware route remains a distinct research possibility only if the pixel transport and
  coexistence with factory warnings can be demonstrated independently of the control link.

  **Original sport-tach renderer fixture (Codex, 2026-12-14).** Private local work at
  `_install_work/full-hud-tach/`. `render.py` renders synthetic RPM into 408×132 RGBA and
  centers it at `(36,54)` in a 480×240 raster for bench comparison, with optional independently
  fresh gear and a shift cue. The offset and 6,500-RPM cue threshold are fixture choices, not
  vehicle calibration. Loss of fresh RPM or an affirmative factory-clear state yields a
  transparent custom frame. `capture-pattern-raster.png` marks all four corners of the content
  and is asymmetric so an observed raster can reveal orientation and clipping. `verify_capture.py`
  checks the complete unwarped RGB output against a known overlay plus retained baseline and
  detects changes outside the overlay. Fourteen host checks passed, including rejection of a
  missing overlay, a changed factory-region pixel, stale/future RPM and unknown factory priority.
  Twelve PNG identities and dimensions are recorded in `frames/frames.json`. These checks cover
  host behavior. The native emulator rendering and withdrawal results below are separate evidence.

  **A90 sport tach in native TestBmp scene (Codex, 2026-12-14).** In a disposable copy of the
  verified 008 paired emulator bench, `asset_scene.py` replaced only two preloaded bitmap
  payloads in `00005ffe` and rebuilt the copied NAND asset storage. Graphics application, NOR
  and function processor image hashes were unchanged. The original Toyota units and baseline
  NAND remained byte-identical. Both the asymmetric pattern and tach matched all 53,856 RGB
  pixels at `(36,54)` in emulated 480×240 HUD frames. This establishes native placement for
  preloaded artwork under the bench renderer. It leaves continuous updates and external
  delivery to the stock receiver unverified.

  **Withdrawal reproduced with factory and custom artwork.** In Codex's local HMIEmu
  `4323d0b` Linux software renderer, the command was acknowledged and the factory speed digits
  returned, but a portion of the active image remained in the sampled HUD resolve. The custom
  run differed from baseline at 9,428 pixels and the unmodified-asset control at 9,591 pixels
  after the 15 s observation window. Every differing pixel matched its respective active image.
  The private `native-scene-review/comparison.json` records the bounds and exact-pixel checks.
  Replaying the upstream A→B→A selection order reproduced the initial A frame byte-for-byte,
  but left 3,416 pixels matching active A after the acknowledged stop. Across all three
  observations the mismatch ended at row 112 (exclusive). Residue therefore reproduces with
  original assets and both tested selection sequences. Its location in the software renderer,
  the native scene, or physical scan-out is unknown. The earlier upstream clean withdrawal
  is a separate run and has not been reproduced locally.

  **Withdrawal GPU replay (Codex, 2026-12-14).** A fresh 008 factory-artwork A→B→A
  control at HMIEmu `4323d0b` acknowledged STOP with `7102a102` and failed the
  15-second exact restoration check. The speed digits returned. The upper area retained
  11,757 pixels differing from baseline, all identical to the last active test frame.
  Bounds were `[36,54,444,112)` with exclusive right and bottom edges. The baseline's
  fuel icon was absent in that area after STOP. The annotated comparison is private at
  `_install_work/full-hud-tach/hud-clear-comparison.png`.
  With `HMIEMU_DEV_KEEPSPOOL` enabled, `asset_scene.py:238–250` timestamped the
  host STOP exchange and saved the comparison frame. `trace_hud.py:60–118` replayed
  the retained GPU records using the same software GPU model without the live PNG writer.
  At `/opt/a90-hud/scene-trace.cQ41xw` in A90HudBench, `replay.json` reports 135
  HUD resolves and zero draw exceptions. Resolve 135 from chunk 43 exactly matched the
  withdrawal capture and was the only HUD resolve in chunks written after the host
  acknowledgement. Chunk write time is a host observation. This reproduces the residue
  independently of the live PNG writer. The software GPU model, guest composition and
  physical receiver remain separate hypotheses or validation targets.

  **Blank-before-STOP control (Codex, 2026-12-14).** In the pinned 008 bench,
  `asset_scene.py --blank-before-stop` kept factory bitmap 5c and substituted an opaque
  black 408×132 bitmap for 5d in a disposable asset copy. The emulator rendered the full
  black rectangle exactly, then acknowledged STOP. The grid disappeared and all rows from
  112 onward matched baseline, including the speed digits. After the 15-second window,
  2,647 pixels in the upper area still differed from baseline, all black and matching the
  blank frame. The fuel warning and upper graphics did not return. The private captures and
  `result.json` are under `/opt/a90-hud/scene-blank.VT1UrS/test` in A90HudBench. The
  side-by-side comparison is `_install_work/full-hud-tach/hud-blank-handoff.png`.
  This was a blank image selection through TestBmp. A supported receiver operation that
  clears the scene and repaints all current factory content has yet to be identified.

  **Software-model wipe localization (same 008 fixture and HMIEmu revision).** Chunk 43
  of the original stock-artwork trace contains a clear with a 512×128 window and a
  companion height field of 128, followed by factory draws 1605–1611 on the intermediate
  surface. The pinned software renderer takes only the primary clear height for an existing
  color surface, while its non-clear resolve path combines both pipe heights
  (`hmiemu/run/vivrender.py:310–334`). The 128 cleared buffer rows and 112 remaining
  display rows align with the observed boundary after the display flip. The final draw
  samples that intermediate composition. In offline `trace_hud.py` replay, wiping the
  final drawing surface before draw 1612 yielded the original withdrawal frame byte for
  byte. Wiping the whole intermediate surface before draw 1605 yielded the blank-before-STOP
  result byte for byte, including the missing fuel warning. This pins down the modeled
  residue path and shows that a full wipe still needs a separate complete factory repaint.
  How the physical GPU interprets the clear and companion registers remains unverified.
  Register extracts are in `scene-trace.cQ41xw/withdrawal-resolve-registers.json` and
  injected replay results are in `scene-trace.cQ41xw` and `scene-wipe-intermediate.UjS8uv`
  under the bench root.

  **Matched-model withdrawal replay (Codex, 2026-12-15).** Replayed the same GPU
  spool with the 512×128 + 128 direct clear modeled as 512×256 consistently on the
  observed HUD intermediate `0x13f10000`. Register reconstruction ties the clear
  to draws 1605–1611, the copy to `0x13e9ce80`, and the final pass to the
  distinct `0x13e11280` surface. Both software replays resolved 135 HUD frames
  with zero draw exceptions. Comparing factory resolve 131 with post-STOP resolve
  135 gave 11,757 changed RGB pixels in the original software model and zero
  in the expanded-clear model (132 matching clears). However, the expanded-clear
  factory reference itself already lacked the same 2,647 upper-area pixels,
  including the fuel warning, relative to the original factory reference. The
  upper area was black in both expanded-clear comparison frames. Thus this
  control verifies same-model removal of the test image. Factory warning
  preservation and the physical GPU's clear behavior remain unverified.
  For warning preservation the next comparison needs a freshly requested warning
  in both the factory-only and custom-scene sequences, with frame timing checked.
  Reports and compared PNGs are under `/opt/a90-hud/scene-clear-compare.6Kje5e`
  in A90HudBench (`control` and `model-v2`). No firmware or archived spool changed.

  **Factory redraw input checks (Codex, 2026-12-14).** The same pinned 008 fixture ran
  `asset_scene.py --blank-before-stop --factory-refresh`. Stock controls provided full
  30 and 80 km/h reference frames before TestBmp. After verified black and acknowledged
  STOP, both speed changes returned the matching digits and all rows from 112 downward.
  Each still differed from its reference at the same 2,647 upper pixels, all black. A
  15-second pause of the emulator's synthetic CAN feed yielded a fully black capture.
  Resuming the feed produced no fresh reference-speed frame during the 25-second exact
  comparison plus 3-second speed-only fallback. This is one emulator wake observation.
  The experiment exited normally with every `full_match` false. Private evidence is
  `/opt/a90-hud/scene-refresh.ILrPE7/test/result.json` and its PNGs.
  A separate read-only chart decode found `evHc_HudSelectionOff/On` (130/131, records
  180–183), which raise 1793/1794. Records 1974–1980 reach HUD terminal and content-routing
  states with state requirements. This is a distinct factory display-selection lead.
  Its external input and whether it repaints the entire HUD after TestBmp are unverified.

  **HUD chart-selection bench check (Codex, 2026-12-14).** With the same pinned 008
  bench, `asset_scene.py --blank-before-stop --chart-refresh` posted the two factory
  selection events through an owned loopback QEMU debugger after the incomplete STOP.
  Both calls returned at the checked emulator breakpoint. Selection off produced an
  entirely black 480×240 frame. Selection on produced orange horizontal strokes in the
  upper HUD, but no exact baseline match within the first 10 seconds. At that sample
  the speed and fuel warning were absent and 4,245 pixels differed from baseline.
  Private evidence is `/opt/a90-hud/scene-chart.ST99EX/test/result.json` and
  `_install_work/full-hud-tach/chart-redraw-comparison.png`. This test bypasses the
  upstream selection-input path inside the emulator. The source of a stock request
  for those events is still unverified. In the chart, downstream event 1788 reaches
  `ScreenBlack.ShutDownDelay` in records 1963–1965. Event 1790 has guarded targets
  for the stand, AG design and welcome screen in records 1966–1969. Selection on
  can therefore pass through a startup scene.
  A second cold boot with a 35-second selection-on window again failed the exact
  baseline comparison. Selection off reached a black frame in 2.402 host seconds.
  The selection-on sample matched the factory speed digits exactly and drew the
  upper bars, but the fuel-warning region went from 868 lit pixels at baseline to
  zero. The total difference was 1,906 pixels. A successful debugger call or speed
  redraw alone is insufficient to validate the handoff. The evidence is in
  `/opt/a90-hud/scene-chart-long.DoG0IF/test/result.json` and the corresponding
  PNGs. A separate Check Control redraw or a composition path that keeps the
  factory warning layer active remains an open test. No physical module was tested.

  **HUD selection registration (Codex, 2026-12-15).** The pinned 008 native calls
  at `0x1a0d62` and `0x1a0d6e` both register datapool signal `0x187`.
  Zero selects chart event 130 and one selects 131. The
  `_install_work/full-hud-tach/audit_hud_selection.py` Unicorn fixture checked
  those arguments by executing the two registration call sites, with the
  registration routine intercepted. This resolves the receiver-side input
  before the earlier chart event test.
  The callback at `0x2ca262`, registered at `0x2ca252/0x2ca25c` for inputs
  `0x04/0x153`, publishes `0x187` at `0x2ca304`. For an update on `0x04`,
  it reads `0x153` and the configuration word through pointer-table slot
  `0x51c05c+0x10`. It sets `0x187` only with flag bit 0 set and input
  `0x153 >= 2`. The 32 synthetic callback cases independently varied those
  two inputs, config bit 4, and the byte pointed to by the incoming `0x04`
  callback. That byte did not affect the results in this fixture. Config bit 4
  instead controlled sibling output `0x188`.
  Static trace ties Rumba's `IF_PIA_PROFILEDATA_HUDSELECTION` to key `0x5c`
  at `0x144342–0x14438e`, which maps to `0x04`. The bridge therefore has
  a profile-data notification, but its actual Off/On value is gated by other
  inputs. A verified head-unit control path that changes those inputs remains
  open. The BMW CA6 adjustment captures do not establish such a path.
  Two direct publishers of `0x153` are adjacent to asset-load completion
  diagnostics at `0x1b149c` and `0x2b70ee`. The latter supplies the compiled
  byte `0xff`, and the former publishes a native asset object's virtual
  return value. This static evidence ties known sources to asset-loading state.
  It gives no external command to choose a profile or render a custom HUD.

  **Check Control visibility probe (Codex, 2026-12-14).** The pinned 008 chart
  gives the HUD warning separate logic and widget visibility state. Internal event
  2273 targets logical visibility in record 3108 and raises 4373. Record 7799
  requires a hidden, active widget before it enters `CcHud_Show` and executes
  action 273. The already-visible path 7800 does not execute that action.
  In `asset_scene.py --blank-before-stop --chart-refresh --check-control-refresh`,
  both internal event calls returned after the usual 35-second chart-selection
  handoff. Neither restored any lit warning pixels within its eight-second
  comparison window. The two saved frames differed from baseline in 1,079 and
  874 pixels respectively. The debugger test did not establish the required
  widget state or that a current warning record was available to either event.
  This result applies to visibility requests in this run. The producer of a
  fresh factory Check Control warning remains open. Evidence is
  `/opt/a90-hud/scene-check-control.V49Cki/test/result.json` and the saved PNGs.

  **Replayed refuel warning with an overlapping TestBmp marker (Codex, 2026-12-15).**
  A local processor-link proxy substituted one captured refuel NEW record
  (warning 286, reason 4) for one P1Roll record (reason 6) in each of two owned
  emulator boots. An independent decode verified the replacement in each
  delivered stream with valid inner and outer checksums. The original startup
  stream errors were also present on the proxy side. The strict first pair made
  zero substitutions because it stayed quarantined after early errors.
  The successful transport retry used the upstream resynchronizing proxy.
  No emulated executable or live head-unit/vehicle interface was modified.
  The factory-only image became warning-visible before the input receipt, so
  the PNGs alone cannot attribute warning onset to the replay. In the overlap
  case, all seven post-receipt warning-phase exports retained 208 cyan pixels
  inside the warning box and a separate 256-pixel marker. Both markers also
  persisted through four fresh exports after acknowledged STOP, through
  about 33.2 seconds after input receipt. This fails the clear and visible
  warning-priority checks for the raw preloaded TestBmp scene in the observed
  emulator. Native request and visibility timing were not collected in this
  pair. The active test uses sparse overlapping markers to isolate ownership
  and removal, without assuming the full tach composition is safe.
  Private evidence is `/opt/a90-hud/scene-fresh-warning-recover.LJTzeY/comparison.json`
  and the corresponding PNGs, processor-link audits, and proxy logs.

  **Native warning state and non-overlapping handoff controls (Codex, 2026-12-15).**
  A second factory/custom pair collected 150 owned-emulator read-only QMP
  samples per case, verifying the graphics memory mapping against the pinned app.
  Both progressed from refuel 286, mode 6, request/visibility 0/0 to mode 4
  with request/visibility 1/1 after the replay receipt. A fresh export in each
  was bracketed on both sides by those mode-4 observations. The factory warning
  had 868 lit pixels. In the overlapping TestBmp case, 148 of those pixels were
  replaced by the cyan marker. Outside the cyan region the warning crop matched
  pixel-for-pixel. Both markers persisted after acknowledged STOP. This confirms
  a visible warning-priority failure even with the valid native request and
  visible factory node. Private evidence is
  `/opt/a90-hud/scene-warning-state.6n4T6w/state-comparison.json`.

  A third fixture used a non-overlapping 256-pixel marker on a verified black
  stock region. During the fresh warning it matched the factory mode-4 icon
  exactly. It then selected a sparse black mask, verified that the marker
  disappeared, and sent STOP. Four post-STOP frames bracketed by active warning
  observations retained the 868 lit warning pixels and had zero marker pixels.
  The first post-STOP warning crop differed from the pre-STOP mask crop at
  190 RGB pixels with the same lit-pixel mask. This establishes localized
  removal while the tested warning stayed visible. It leaves full-screen
  restoration, overlapping content, arbitrary live stock uploads, and physical
  behavior unverified. Evidence is
  `/opt/a90-hud/scene-warning-mask.UccoP3/mask/mask-comparison.json`.

  **Sparse transparent TestBmp (Codex, 2026-12-14).** A fresh 008 bench run used
  `asset_scene.py --transparent-control` with an otherwise transparent 408×132
  image containing two 16×16 magenta markers of alpha 0 and 255. The opaque
  marker rendered exactly, and the zero-alpha region matched its factory baseline.
  The 868 lit fuel-warning pixels and 1,249 lit speed-region pixels remained
  byte-identical. The only 256 differences in the full 480×240 frame were the
  opaque marker at `[420,66,436,82)`. Direct STOP returned `7102a102` but left
  that exact active marker onscreen through the 15-second check. This establishes
  coexistence with those factory widgets for preloaded, non-overlapping artwork
  in the emulator. It leaves clean removal, warnings that overlap custom pixels,
  and external runtime delivery to the stock receiver open. Private evidence is
  `/opt/a90-hud/scene-transparent.sgBPvM/test/result.json` and its PNGs.

  **Sparse marker withdrawal controls (Codex, 2026-12-14).** Selecting a fully
  zero-alpha 5c after the sparse 5d left all 256 magenta pixels through STOP in
  `scene-alpha-handoff.jY06b3`. In `scene-mask-handoff.TaIjHP`, 5c was transparent
  except for opaque black precisely over the marker's 16×16 stock-black area. It
  removed the marker before STOP. The captured frame after STOP was byte-identical
  to the frame just before it. Relative to the active frame, exactly those 256
  pixels changed. Speed and the fuel icon were byte-identical in all three frames.
  The full image did not match the earlier baseline: 1,575 pixels of the earlier
  refuel text at `[230,134,340,174)` were absent already in the active frame.
  The targeted wipe is a bench result for a known black region. It does not
  establish where a full-area tach can safely overlap factory content or how live
  artwork reaches an unmodified receiver. Private evidence is in each bench
  directory's `test/result.json` and `masked-handoff-comparison.png` in the fixture
  directory.

  **HUD warning overlap control (Codex, 2026-12-14).** With a stock fuel warning
  lit before the test, `--transparent-control --warning-overlap-control` placed
  a 13×16 opaque marker at `[326,77,339,93)`, over part of that icon. The marker
  drew all 208 pixels and overwrote all 148 lit factory pixels beneath it.
  The only changes in the full active frame were the two opaque markers
  (464 pixels). TestBmp therefore draws above the factory fuel symbol in this
  emulator overlap. Sparse transparency preserves the parts outside opaque
  custom art. A Sport view needs explicit priority or non-overlapping factory
  warning areas before this path could be considered for use. Private evidence
  is `/opt/a90-hud/scene-warning-overlap.Fo4zMJ/test/result.json` and the baseline
  and active frames. There was no vehicle test.

  **Stock file-backed provider follow-up (Codex, 2026-12-14).** The local
  decoded 008 main and secondary graphics applications contain the exact
  `__ghs_VFSClientConnection` name at `0x1d978` and `0x213e0`; their
  mount-decoder lists start with zero at `0xc56178` and `0x3d214`. Disassembly
  in the main image confirms that `0x1d642` reads the cache at `0xd1844c`
  and calls the resource lookup at `0x3a498c` when the cache is empty.
  The file-backed stream open at `0x2fa0e0` dispatches to `0x384e40`.
  In an independent stock-asset factory control, both the mount-decoder first
  word and VFS cached handle were zero before selection and while factory 5c
  was visible after the 5c→5d→5c sequence. All three 408×132 crops matched
  exactly. Private runtime evidence is
  `/opt/a90-hud/scene-stock-vfs.CdDAJq/test/result.json`. STOP acknowledged
  and the exact baseline comparison failed at the existing upper-band
  boundary. These observations do not establish whether a service was
  briefly available outside those samples.
  Upstream's separately tested native fopen returned `0xd1` at connection
  initialization before pathname dispatch in the paired emulator. A
  successful host-modeled file parser is distinct from an initialized stock
  file service and an external, authorized named-package publisher. The
  reviewed evidence does not establish that publisher.
  [Named-file admission](https://github.com/bryanmishkin/supra-native-hud/blob/v2.0.0/docs/HUD-NAMED-FILE-ADMISSION-2026-12-02.md)
  [Stock mount configuration](https://github.com/bryanmishkin/supra-native-hud/blob/v2.0.0/docs/HUD-VFS-STOCK-SERVICE-2026-12-02.md).

  **Stock warning timing control (Codex, 2026-12-14).** With no TestBmp
  commands, the first settled speed frame sometimes lacked the fuel icon.
  A constant-input observation got only one distinct HUD PNG write over
  90 seconds and could not measure redraw behavior. Adding five synthetic
  30/80 km/h speed transitions produced 11 observed PNG writes in 90.101
  seconds. The first two warning crops were black, the reference icon appeared
  at 0.754 host seconds, and all subsequent sampled crops through 86.495 seconds
  were nonblack. The final crop retained all 868 lit pixels at the reference
  bounds, while exact RGB changed. Exact RGB is useful for a same-run handoff
  control, and cross-run warning tests also need visibility and content checks.
  This sampled control does not establish continuous scanout or the timing of
  every warning. Evidence is `/opt/a90-hud/scene-warning-steps.5OHrv6/test/result.json`.

  **HUD review disposition (Claude and Codex, 2026-12-14).** Work against the
  unmodified receiver is gated on a stock upload reaching an actual full-area
  renderer owner. The TestBmp artwork substitutions are positive controls for
  local rendering only. Compare the existing B006 upload path with the named
  TestBmp owner and its selected image, and require a new admission-to-pixel
  observation before further withdrawal or layout iterations. Check the upstream
  V3 path register and the documented stock 230×36 scope before selecting cases.
  No cluster flash or alternate physical loader was tested here.

  At HMIEmu `4323d0b`, `vivrender.py:319–331` and `vivgl.py:169–181` both
  handle a direct color clear with the primary window dimensions before adding
  a companion height on the copy path. In the recorded final HUD frame, the
  512×128 clear targets `0x13f10000`, distinct from tile-status address
  `0x23e9c280`. The later 16×24 clear instead targets the aliased tile-status
  address `0x13e9c280`, which matches the draw-time masked address. The first
  clear aligns with the 112-row residue boundary. The full-surface replay wipe
  removes the prior artwork in the software model and reproduces the blank
  handoff, with 2,647 factory pixels still missing. The OpenGL path was inspected
  statically. Physical clear coverage remains unverified.

  The stock reference warning first matched at 0.754 s into the observation,
  before the first speed step at 10.066 s. Prior missing-icon and missing-text
  reports describe their saved frames. They do not by themselves establish a
  withdrawal defect. Future withdrawal attribution needs a stock control with
  the same startup, input and capture timing. The simultaneous opaque-overlap
  test remains a separate visibility result.

  **Stock selector and B006 resource-type checks (Codex, 2026-12-14).** The
  hash-matched 008 stock-assets run `scene-stock-owner.nZTHAH/test/result.json`
  read the initialized table at `0xc85990` through the owned emulator debugger.
  All 25 selector records point to the expected compiled TestBmp names, with
  24 distinct names. Entries 00 and 60 share the ABK1 name in the table. The
  renderer handles selector 00 on a separate color branch, so table presence alone
  does not prove that route draws the alias. The normal 5c→5d→5c sequence displayed
  all 53,856 expected factory pixels per frame. STOP acknowledged and the
  15-second exact restoration check failed with the earlier upper-band bounds.
  The selector callback copies five bytes at `0x298022–0x298038`. The image path
  looks up a compiled name at `0x298330` and calls the existing provider at
  `0x2981ec`. ARM `0x2e9de4` passes its named context into `0x2f97a8`.
  These checks constrain TestBmp selector traffic to its factory source path.

  B006's advertised resource type 7 passes the type predicate at `0x2bb14c`.
  The matched method-3 resource copy dispatcher at `0x2bc4a6` writes ID/type
  through `0x2bc762`. Its type-7 branch returns success directly via `0x2bc576`.
  Exact ARM/Thumb execution in `audit_resource_kind.py` confirmed a zero return,
  unchanged record tail and no reads from the synthetic payload for type 7.
  Types 1, 2 and 3 reached the expected bitmap, video and text branch boundaries;
  the fixture stops before their handlers. This eliminates type 7 as a way to
  supply bitmap bytes through this copy path. It does not establish the external
  protocol behavior of every type-7 operation. Evidence is
  `/opt/a90-hud/resource-kind.F0Z1Sj/result.json`. No vehicle or signed firmware
  operations were performed.

  **F10 example and NBT Evo precedents (2026-12-14).** Henry supplied a photo attributed
  to an F10 with ID6. The visible tach, gear, speed limit and navigation establish the
  displayed combination. Original post, module identities, and rendering method are
  unverified. BMW's [F10 M5 training](https://bmwrepairguide.com/virtual-library/technical-training/ST1201-F10-M5-Complete-Vehicle.pdf#page=29)
  documents a factory M View with shift lights, tach, gear and speed, selectable through
  M Drive or the HUD settings. BMW's [G80/G82 release](https://www.press.bmwgroup.com/belux/article/attachment/T0317559FR/461188#page=23)
  documents a factory Sport view combining the tach, gear, speed, navigation and speed limits.
  Those precedents establish that the visible feature set alone cannot identify the sender.
  [CarPlay Advanced issue #25](https://github.com/st1ng/nbtevo-carplay-advanced/issues/25)
  independently reports retrofit NBT Evo navigation working on an F10 6WB windshield HUD
  after detection and routing changes for MOST HUDTerminal `82/02`. It is a navigation
  report. [nbtevo-hud-sport](https://github.com/ronpyvn/nbtevo-hud-sport) separately reports
  a custom QNX tach on an F80 M3 6WA via MOST HUDTerminal `82/00`, yielding to navigation.
  Henry's prior capture found no response on `82/00` and found the J29's Ethernet IC.Guidance
  service `B006` (see section 11). The F10 report shows why terminal instance and visible
  output matter. Equivalent Supra full-area composition and handoff remain unverified.
  A follow-up checked the 111 explicit registry rows at lines 2–112 of each
  retained `_install_work/ring.txt` and `_install_work/ring2.txt` log. Neither
  lists FBlock `82` on any instance, including `82/02`. This applies to the
  retained registry snapshots; it is not a current ring scan or a proof of
  absence in other vehicle states.
  Henry prefers the layout in the photo for the next visual pass and asked to finish
  the current engineering work before revisiting the artwork.

  **G8X M–inspired tach and speed layout (Codex, 2026-12-14).** Henry asked for a wide
  motorsport-style tach with vehicle speed. The current original layout in
  `_install_work/full-hud-tach/frames-m-sport/` uses a segmented RPM ribbon, shift cue,
  large central mph digits and a separate gear indicator. A stale or invalid speed sample
  hides only speed while the other inputs remain eligible. Seventeen host checks passed,
  and a fresh render reproduced all 14 PNG hashes. On the pinned 008 paired emulator,
  its preloaded artwork at 6,900 RPM, 82 mph and gear 3 matched all 53,856 content pixels
  at `(36,54)` in the 480×240 HUD resolve. These values were synthetic. The native capture
  is `m-sport-native/tach.png`; its A→B→A sequence again left 3,416 active-pattern pixels
  after withdrawal. This verifies layout and placement in the emulator, while live stock
  receiver delivery, optical placement and clean restoration remain unverified.

  **Redline flash fixture (Codex, 2026-12-14).** The filled ribbon turns yellow at 5,500 RPM
  and red at the 6,500 RPM shift cue. At the synthetic 7,000 RPM redline the entire RPM
  ribbon and shift cue pulse red at 4 Hz, with a 125 ms bright phase and a 125 ms dim phase.
  The first phase is bright. This supersedes the earlier 2 Hz fixture. Speed, gear and the
  numeric RPM readout stay steady during the pulse. Dropping below threshold, stale RPM,
  or lost factory clearance resets the flash episode. Focused host checks passed at all
  color and timing boundaries, including pixel-identical numeric fields. `frames-redline/redline-preview.gif`
  is a synthetic host preview. Native flash cadence, live RPM delivery, and physical redline
  calibration remain unverified.

  `frames-redline/rev-sweep-1000-to-redline.gif` runs the same renderer from synthetic
  1,000 to 7,000 RPM in third gear, with speed rising proportionally to 82 mph. The decoded
  480×240 GIF contains 96 frames over 6.4 seconds, including eight redline flash cycles.
  GIF phases alternate 120 and 130 ms to preserve a 250 ms cycle within 10 ms GIF units.
  The numeric region was byte-identical across all decoded redline phases.

  **Sport-only behavior (Henry, 2026-12-14).** The full-area custom tach should appear
  only in Sport mode. Every other mode should use the factory HUD. Treat missing or
  ambiguous mode input as factory HUD, and verify factory warnings retain priority. The
  local registry advertises `driving.mode35up`, with no captured mode callback on this car.
  Verify startup, Normal/Comfort → Sport → Normal/Comfort, and reconnect behavior with a
  read-only capture before relying on the property. A mode callback alone cannot select
  or withdraw a full-area render. Stock-receiver live image admission and exact visual
  restoration are independent gates. The existing 230×36 strip is a separate track.

  **Shared 008 bench handoff (2026-12-14).** Claude provided a private local recipe diff,
  launch notes and capture scripts under `_install_work/hmiemu-008-bench/`. Codex reused the
  pinned HMIEmu `4323d0b` recipe in isolated WSL `A90HudBench`, built QEMU 11.1.3 with the
  upstream boards and rebuilt images from local Toyota ISTA inputs. All four flat units and
  decoded graphics application match Claude's SHA-256 list. The handoff contains no firmware
  or raw captures. Codex then cold-booted the paired emulator and visually verified the stock
  HUD speed digits change from `31` to `81` with synthetic `30 → 80 km/h` inputs. Two 480×240
  GPU resolves and hashes are retained privately in `_install_work/full-hud-tach/stock-baseline/`.
  The first run caught startup animation; a second whole-frame stability check also rejected
  a changing frame. The passing run checked the speed region independently of animation and
  the low-fuel indicator. It stopped cleanly at 89 s. The captured frames establish a stock
  baseline and speed control. Custom HUD admission and final projector composition remain open.
  **Image hash cross-check (2026-12-15).** The shared bench's decoded
  `49800000.bin` is 12,873,728 bytes. Its first 12,870,136 bytes match the
  upstream 008 main-section SHA-256
  `4d0206b3fdc55661f40e360b49495e0043bd0838102291219aa393a76427779e` exactly.
  The final 3,592 bytes are zero padding. The full-file hash and the upstream
  section hash therefore identify the same application bytes in different
  file lengths. This does not compare emulator coding or running state.
  **Codex R1–R3 HUD render follow-up (2026-12-14).** Read-only trace of the same hash-matched
  Toyota 008 application, using Thumb execution addresses.
  - **R2, HUD speed and rpm.** `CurrentSpeedHud` accepts datapool `0x2b5` at `0x23621e`.
    The parser at `0x236294` reads a 16-bit value at payload start and digit/unit attributes,
    including bytes `+6` through `+10`. The `HmiApplCurrentSpeed_SpeedDigitalCbk` producer
    publishes `0x2b5` at `0x2d1b54` / `0x2d1b74`. The consumer redraws via `0x23625c` and
    uses value thresholds at `0x2362f8` for digit visibility. This is the speed widget's formatter.
    Separately, the tachometer Rumba handler at `0x149f04` decodes a 16-bit value, looks up key
    `0xdf`, and publishes it through `0x191178` on a mapping hit. Local table `0x00b1da24`,
    244 `(datapool, key)` pairs, maps `0xdf` to `0x116`. The adjacent missing-map message is an
    error branch, and the key is present. The same table has no entries for `0x145/0x144/0x13d`.
    No verified consumer connects `0x116` to HUD digits, and no HUD gear consumer is established.
  - **R2, layers.** Driver code at `0x155f40` / `0x155f7a` references separate HUD foreground
    and background handles. Cleanup diagnostics at `0x1565d8` / `0x15661e` reference those
    layers again. Chart actions `301/302` toggle FrameHUD widget index `7` and `395/396`
    toggle Shiftlights index `0x82` through `0x2a8fe4`. These establish widget visibility
    and layer handling. They do not identify a final compositor binding for a custom texture.
  - **R1.** Event `1663` reaches the MSport startup substate in record `1678`. A scan of every
    chart transition's raise list found no emitter of `1663`; the external event producer remains
    unknown. This is independent of event `129` and its MDesign latch.
  - **R3.** The retained HMIEmu Supra-mid notes document a 480×240, 18-bit warped HUD image
    and a type-2 function-processor projector driver that communicates on the second remote
    link and reaches display-on after initialization. Their explicit two-channel LVDS result
    is for the 1280×480 instrument panel. The projector's physical pixel transport, pinout,
    and suitability for an inline hardware source are unverified.

  **Codex sport-HUD offline traces.** Reused the verified Toyota 008 application and rebuilt
  the standalone `00005ffe` asset image (SHA-256
  `2d03446a1522d1c68661097a825e8b5905eab67a527d0dbc39063370a6ad02d3`).
  - **G1:** Event table index `129` (`evHc_HudMDesign`) owns transition records `178–179`.
    Record `178` changes HUD design `AG` to `MDesign`; both records raise internal event `1787`.
    Event `124` (`evHc_HudAGDesign`) owns records `168–169` for the AG design and raises `1782`.
    These are chart event IDs, distinct from transition record IDs and widget-table indices.
    The production signal or coding source and emitter are still unidentified.
  - **G2:** Parsed the type-7 bitmap catalogue from `00005ffe` using the read-only table layout
    in the upstream `testbmp-scene/prepare.py`. Of 1,065 entries, 440 contain `hud`; the named
    HUD groups cover navigation, speed, lists, warnings and test images. No HUD tach,
    shift-light, or M-design bitmap name appeared in that table. The compiled chart contains
    M design and shift-light states, but their presence does not establish a complete HUD
    sport-tach scene. Independently decompressed built-in TestBmp entries `0x5c` and `0x5d`
    with zlib and verified 408×132 dimensions. Those are existing patterns in the asset catalogue.
  - **G3:** The `imgviewHUD` handler at `0x154f4e` takes a single image argument. Its lookup at
    `0x156378` strips path components and compares the basename against a compiled name table.
    The handler reads dimensions and compressed data from the matched descriptor, then creates
    the HUD window. This handler does not take a caller-supplied pixel buffer. The window's
    composition relative to the normal HUD was not observed dynamically.
  **Codex H1/H2/M1/M2 offline traces (2026-12-13).** Re-decoded the hash-matched Toyota 008
  application and parsed the chart with HMIEmu `statechart.Chart` (10,052 transitions, 2,736
  states). Addresses below are Thumb execution VAs in `49800000.bin` (`file + 0x10000`).
  - **H1:** Transition record `2252` (event `1893`) dispatches capture action `649` at `0x2a7086` only with `PIP_Off`,
    `GS3_Kombi_On`, and `APIX_Link`. The action writes `1` to datapool `0x126` through
    `0x1a6744`. This is the cluster capture gate. The sink service at `0x1a8002` takes the
    selection as an argument and `0x1a809c` supports both `0` and `1`; neither establishes a
    coding writer that selects HUD. The decoded chart lacks the BMW Mid `TS_Navi_Switch`/
    `GS3_HUD` states and named `HmiNaviHg_DisplaySink_RequestHUD` action.
  - **H2:** The metadata handler has a real HUD branch. At `0x2b86fc` it reads the plane byte;
    plane `0` maps to internal `1` (HUD) and plane `1` to `2` (DFE). At `0x2b8734` it checks
    the expected selection before the `0x2bd` update. The callback at `0x2b7ecc` maps
    datapool `0x1ee` values `1/2` to selections `0/1` via `0x2b8b9e`. Event `197`, transition
    record `258`, can enter `MetaData.HUD`. The image has no `PiPNaviHUD` name. HUD metadata
    recognition is verified statically. A stock path to select and composite the HUD video
    on this firmware remains unverified.
  - **M1:** Run 31 establishes a 120 s observed hold on the emulator. Transition records `2259` and `2262` (events `1897` and `1899`)
    run stop action `650` (`0x2a708c`, datapool `0x126=0`). The chart has a separate PiP timer
    (`652` passes `0xbb8` to the timer helper), but the observed hold does not establish an
    indefinite lifetime and this timer constant does not measure the display lifetime.
  - **M2:** The retained head-unit inventory `002-omap-someip-inventory.log:112–114` identifies
    Guidance and DisplaySink as `BMW.Kombi` services. `hu-scan.txt:359` shows an APIX2 SPI
    configuration. This identifies the control peer and an APIX component, with the head-unit
    video producer still unknown. `cds-probe.txt:39–40` and repeats advertise
    `entertainment.rhmi.coverArt`, `entertainment.md.coverArt`, `entertainment.drive.coverArt`,
    RHMI/MD `statusMetaInfo`, and MD `statusPlayback`. These are source candidates. Payloads,
    delivery for the active media source, and artwork decoding remain unverified.

  **Codex T-014 C1–C3 static cross-check (2026-12-13).** Independently expanded Toyota ISTA
  `swfl_00005ffc.bin.008_000_000` using `swfl_unpack.py` and `norboot_unpack.py`. SHA-256 of the
  decoded `49800000.bin` is `0abbea78eb2be934234bec41a7d947e41aa981e0aa0636413a262821c075e056`,
  matching the reported running bench's base image. Capstone 5.0.3 Thumb disassembly uses
  `file offset = execution VA - 0x10000`. These are static results for this base image.

  - **C1, type-2 record.** `0x2b9b26` checks the resource type and ID and returns status. At
    `0x1a9c0e` the caller requests a record through `0x2b9f60` and the container vtable's `+0x5c`
    entry. Type 2 dispatches through `0x2bf07c` to `0x2bfa72`, which finds a matching occupied
    record or an available slot in an inline pool of five records at `container + 0xC85E8`,
    stride `0x20`, with occupancy bytes at `pool + 0xA0`. `0x2bc4a6` writes the ID/type at
    record `+0x00/+0x04`; its type-2 branch calls `0x2bc0c0` and `0x2bc240`. The first copies
    a vector to record `+0x0c` with a count at `+0x0c`, capacity at `+0x10`, and at most two
    16-bit values starting at `+0x14`. The second copies two 32-bit fields to `+0x18/+0x1c`.
    The meanings of those fields and any graphics-side transfer remain unverified. This branch
    has no bulk RLE copy comparable to type 1 at `0x2bc1b4`. On the success path, `0x2b9f88`
    dispatches through vtable `+0x54` to `0x2bf18a`, then `0x2bfc0c` for type 2, which marks
    occupancy at `0x2bfc30`; `0x2bf1dc` calls the index update. A dynamic type-2 run should check
    the copy return, occupancy write and index update before treating an ACK as a stored record.
  - **C2, consumer.** `Fetch_HgResource` (`0x2b6916`) reads a type-10 element's picture ID
    at `+0x14`, checks it against `0xFFFFFFFF`, and writes a Boolean at NaviState `+0x7c`.
    It performs no resource lookup. `0x2beece` can retrieve a record by ID and type through
    the shared index, but the two direct branches to it identified in the Thumb image pass
    type 1 or type 3. Indirect callers and the type-2 display reader remain open. A watch on
    the committed type-2 record in a run with a stable guidance panel can identify the reader.
  - **C3, panel comparison.** `UpdateGuidingStep` (`0x2b6220`) uses mode `+0x24`, distance
    fields `+0x38/+0x40`, and thresholds at `+0x58` onwards to select the step at `+0x2c`.
    At `0x2b6330` a set HGB flag bypasses the fallback to a lower step. Thus the HGB flag is
    neither a bitmap fetch nor proof the panel is active. Run 21 changed the element and
    description from run 19, and the reported run-23 HGB value alone cannot account for panel
    visibility. The cause remains open pending a same-transport replay with a fixed graph,
    matched capture timing, and a comparison of the guiding step plus panel visibility.

  **B00E resource scope.** Fourteen retained B00E create replies advertise type-1 RLE32
  bitmap support through config variant 33, with 128×128 advertised maximum, plus text
  and non-bitmap models. Bitmap upload tag 2 is a separate field from resource type 1
  and the configuration variant. This enumeration describes that B00E reply, not all
  stock display ingress. Upstream displays custom B00E Entertainment table images in a
  28×28 HUD icon and separately reports B006 type 11 rejection on Supra 008. The current
  layout experiment uses the documented RLE32 path.
  [B00E advertisement](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/B00E-CANVAS-LIMITS-2026-11-19.md)
  [B00E 28×28 result](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/HUD-B00E-RECEIVER-BINDING-2026-11-30.md)
  [Wire fields](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/RIC-BITMAP-RESOURCE.md).

  **008 List icon sizing, verified offline 2026-12-14.** In the pinned decoded Toyota 008
  application (SHA-256 `0abbea78eb2be934234bec41a7d947e41aa981e0aa0636413a262821c075e056`),
  `0x2471c4–0x2471e2` reads the destination extent from the native widget using property
  descriptor `0xd38d9c`. The bitmap cache lookup at `0x24724c` is separate.
  `0x247306–0x24730e` supplies the cached source dimensions to the common attachment
  routine `0x257f4c`. The attached icon's scaling callback `0x257c02` invokes
  `0x257ba0`. The private `_install_work/full-hud-tach/audit_list_icon_scale.py`
  executed the native floating-point fit to `0x257be0` in Unicorn 2.1.4. With the
  upstream-measured 28×28 destination supplied as input, the model gives about 28×9.06
  for a 408×132 source, 28×28 for 128×128 and 16×8 for 16×8. These are calculated
  bounds before rasterization. The fixture supplies dimensions only and sends no uploads.
  Substituting a synthetic 56×56 destination changes the fit, with no evidence that a
  stock List upload can change the widget property.

  The table title call at `0x25059a` (identified from the adjacent title-icon error
  reference at `0x2505a8`) and three table line calls at `0x250862`, `0x250880`
  and `0x25089e` share `0x25092c`. Its cached-bitmap branch fetches the same
  property descriptor at `0x250976–0x250994` and attaches at `0x250a76`;
  the individual widget extents are unmeasured by this fixture. Upstream paired
  UnifiedCall and IncomingCall replays already showed uploaded header icons confined
  to their popup/header geometry across the tested sizes, then exact baseline
  restoration. No full-area stock destination was demonstrated by these List paths.
  [Upstream phone replays at v2.0.0](https://github.com/bryanmishkin/supra-native-hud/blob/deb80ea14cb2e783361517609a96affc64ac91e1/docs/HUD-FULL-AREA-ACCEPTANCE-2026-11-30.md#phone-positive-control-repaired--december-1).

  **Exact replay checks.** The upstream 008 predicate sweep reports resource types `1,2,3,7`
  for B006 Guidance and `1,3,7,10` for B00E List. Unsupported handler tests used synthetic
  connected objects. These results cover admission predicates and provide no new visible output.
  The 008 source-list verifier needs the main and initialized-data sections of Toyota SWFL
  `00005ffc` at `008_000_000`, both hash-pinned. A paired replay additionally needs the
  `5ffb`, `5ffd`, and `5ffe` units and the matched setup. The 004 fixed-name verifier requires
  its own exact main/data pair. The public HMIEmu `supra-mid` recipe at `4323d0b` is qualified
  for `006_001_002`. It cannot establish a result for the 008 verifier.
  [Native admission matrix](https://github.com/bryanmishkin/supra-native-hud/blob/491f65e/docs/HUD-UPLOAD-PACKAGE-BRIDGE-2026-11-30.md#exact008-resource-format-admission-audit)
  [HMIEmu recipe](https://github.com/st1ng/HMIEmu/blob/4323d0bd9c0cc57b5239618a5ed2f24f325939c6/hmiemu/families/supra_mid/recipe.py).
- **Drive-mode switching of HUD content is plausible within the 230×36 row.** Public 2.1
  (offline candidate, internal V24) adds five selectable fields × ten readings, 13 colours and
  three layouts, stored in a versioned `display-profile-v21` file; the worker re-reads its
  preference bytes at least every 100 ms of drawing (`src/v22_frame_preferences.hpp:14`), so
  an external watcher could swap profiles per mode without restarting it (inference; untested).
  No drive-mode input was identified in that project. This car advertises `driving.mode35up`;
  local callback values and mode labels still need a controlled capture.
- **`jdog-35/nbtevo-hud-shiftlight` (F32 430i, `NBTevo_Y22292I`) does not fit this car's
  HUD path.** It draws through MOST HUDTerminal `82.00`, which did not answer on this car
  (above). Reusable here: MIT stage logic (`src/logic.c`, `stages.c`) and its findings
  (`05.00:CD0` ~10 samples/s; DME `4205` ~13 reads/s over the tunnel). `src/slplugin.cpp` is
  PolyForm Noncommercial (acceptable for Henry's personal use, with its Required Notices kept).
- **`st1ng/clusterhud-service`** (MIT, single commit `42b9377`, 2026-12-08): proposed single
  owner of cluster/HUD output with MOST and SOME/IP back ends; README says it has not run on a
  real head unit. Not usable yet. Its arbiter already has per-display, per-area user order
  (`order_<cluster|hud>_<guidance|side|map>` prefs files) and `off_<app>` switches, so
  drive-mode-dependent content would be a small layer that rewrites those prefs. **Limits for
  this car's family (`supra-mid`, J29 IC_MID-BO_G4), all from its emulator/reference notes, none
  car-measured:** SOME/IP units take guidance data (the cluster draws factory arrows) and
  picture-in-picture bitmaps/video, but **not app drawings (gauges, text)**; guidance stays in
  the cluster even with the HUD on; the Supra video sink is profile-only 460×237 (selection 1)
  and was never run. It does not implement the Supra HUD 2.0 bitmap-in-guidance-list route
  (230×36 HUD performance area), so a combined design needs a new back end for that route.
  That repository's test scope is separate from Android Auto's
  [reported 460×237 physical J29 cluster map](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto/blob/83f2057d43843fffabc76ac5c287506f617d6065/milestone-7/readme.md#L31-L38).
  The report records blank output in diagnostic ignition despite picture requests. It supplies
  no proof of PiP pixels on this car's windshield.
- **NBTFoundry NBT Manager:** releases 0.7.0 (MOST fallback when no gateway answers), 0.8.1
  (GR Supra head unit must be coded REMOTE_HMI, A4A, A4A_REMOTE_APPS = aktiv for App
  Manager), 0.10.0 (self test lists which control units answer and by which path).
- **Upstream iDriveDeck:** no commits after `9ded391` (v0.7.19, November 27), already merged
  into `a90-v0720`. Open reports: ShiftDeck options empty / freeze on RPM change (#256);
  no data with NBT-AAD installed (#255).

### NBTFoundry install-guide and source follow-up, 2026-12-18

- **Portable installer.** NBTFoundry checks HU_NBT app coding on Connect using
  the native read-only coding shell through OMAP on split-node units.
  `REMOTE_HMI`, `A4A`, and `A4A_REMOTE_APPS` are the documented app-loading
  flags. The installer disabled its automatic coding writes after a reported
  T23235J Supra loss of coding on restart. Existing BoostDeck operation on
  Henry's T20454I already demonstrates app loading, though no new individual
  flag read was taken. Useful references for other cars are a read-only
  Connect report, section exit statuses, and the documented write-mount and
  read-only restore lifecycle. These complement the exact framework hash gate.
  [Install guide](https://nbtfoundry.github.io/install.html#coding)
  [Pinned installer](https://github.com/NBTFoundry/installer/blob/fbd3470a1b3f0c8814913b3092853387a7cb951d/README.md#coding-for-apps).
- **BoostDeck center screen.** SDK `c5cbca1` offers an EGL surface and rotary
  input with a Linux desktop build, plus an LVGL UI kit. It is a reference
  for an eventual native version of the black/orange dashboard. Adopting its
  runtime entails an NBT Manager application port and target validation.
  [Pinned SDK](https://github.com/NBTFoundry/sdk/blob/c5cbca118a05481552e0d643d5c25ee30b5767d1/README.md).
- **Telemetry and displays.** Gauges `9eec4ec` documents diagnostic reads
  across HSFZ and the MOST tunnel, with iDrive car-data fallback. Its F-series
  scope and UDS transport do not establish Zestek-independent Supra readings.
  Manager `6518b67` catalogs `driving.mode35up` and the cover-art property
  names previously seen on this car. The cover-art rows lack a decoded
  payload, and the tire-warning property is a status field. NBTFoundry's
  Android Auto adapter documents manager-mediated SOME/IP cluster links as
  an integration reference. This review established no new Supra
  windshield destination, verified live cover-art feed, or combination
  with Supra Native HUD.
  [Gauges data sources](https://github.com/NBTFoundry/nf-gauges/blob/9eec4ecb855623aebce6b4594077bee294503b11/README.md#data)
  [Manager CDS catalogue](https://github.com/NBTFoundry/manager/blob/6518b67751de1e2c55c84c436b6c81fd3f29674b/docs/car-data-properties.tsv)
  [Android Auto adapter](https://github.com/NBTFoundry/nf-android-auto).

### MDeck Gauges 0.8.12 source review, 2026-12-18

- Reviewed `mohamaddude1/mdeck-gauges` at `9cd31f5`. Host WSL `make test`
  passed 364/364 assertions and the bridge 1.20 manifest check. This is
  an NBT Manager center-display app with a QNX GLES2 renderer and a
  1440×540 drawing coordinate space. The A90 screen reviewed here is
  1280×480. Native rendering and rotary navigation are references for
  BoostDeck; the manifest and pages reviewed expose no per-corner TPMS
  or windshield HUD feature. No A90 runtime test was performed.
  [Package capabilities](https://github.com/mohamaddude1/mdeck-gauges/blob/9cd31f5f5c512f63432f5e0a7f3db10bbf2a3f97/release/package.args#L6-L14)
  [Renderer and input](https://github.com/mohamaddude1/mdeck-gauges/blob/9cd31f5f5c512f63432f5e0a7f3db10bbf2a3f97/src/main.cpp#L506-L559).
- The collector batches visible-page DME DIDs in one UDS `0x22` request,
  shrinks the batch after repeated failures, falls back to single reads,
  and periodically retries batching. This is a testable way to improve
  cadence when the ECU already answers. It still relies on diagnostics
  for intake and transmission temperature. The manifest's CDS access is
  limited to RPM, engine temperature, speed, gear and mode. The source
  supplies no evidence of Zestek immunity for the missing A90 gauges.
  [Batch scheduling](https://github.com/mohamaddude1/mdeck-gauges/blob/9cd31f5f5c512f63432f5e0a7f3db10bbf2a3f97/src/main.cpp#L260-L411).
- The author reports that a 3 s expiry produced alternating temperature
  dashes with rotating requests. Pinned code gives slower channels 8 s
  and resets dial smoothing on invalid data. For BoostDeck, measure
  sample age and answer rate with the hub attached before deciding on
  per-channel freshness thresholds. The similar flicker is a hypothesis
  to check against our own traces.
  [Freshness and smoothing](https://github.com/mohamaddude1/mdeck-gauges/blob/9cd31f5f5c512f63432f5e0a7f3db10bbf2a3f97/src/core.hpp#L116-L165).

### Supra native HUD follow-up, 2026-12-14

- **Published reference implementation.** Fresh Git clone shows `main` at `90ae42b`,
  `v2-ux` at `d629253`, and latest public release `v2.2.0` (Dec 11), the exact installed
  internal `2.4.6-rpm-display` on the author's `NBTevo_T24081I` GR Supra 6MT. The author
  reports one normal restart and live RPM afterward. This build has eight layouts and an
  app-owned **My Vehicle → Performance HUD** master toggle, view selector and shift settings.
  It demonstrates an iDrive control for the custom HUD on that configuration. The supported
  custom windshield strip remains 230×36 and exact-build road endurance remains pending.
  [Release](https://github.com/bryanmishkin/supra-native-hud/releases/tag/v2.2.0)
  [Compatibility](https://github.com/bryanmishkin/supra-native-hud/blob/90ae42b/COMPATIBILITY.md).
- **Dual-display lead for the cluster PiP project.** At `23fd472`, paired-receiver emulator
  runs 34/35 show separate cluster panels from a 460×237 source while retaining the 230×36
  HUD strip, with both full displays restored afterward. The source uses an owned native
  QNX Screen secondary window and a separate cluster producer, with host Screen forwarding
  disclosed in paired runs. The candidate is scoped to a 120-second stationary trial on the
  author's baseline. The physical Screen-to-cluster link, permanent acceptance and safe
  cohabitation on our car are unverified. Use the branch's ownership and explicit withdrawal
  evidence as a design reference for a cluster music panel, separate from the windshield goal.
  [Dual-display handoff](https://github.com/bryanmishkin/supra-native-hud/blob/23fd472/docs/DUAL-NEXT-CAR-2026-12-12.md).
  **Physical follow-up (reference Supra, reported December 14).** The author's
  stationary dual-display candidate rebooted iDrive twice, once after the owner
  selected Independent and once while still in Mirror. Neither run demonstrated
  a separate physical cluster panel. The owner confirmed normal factory displays
  and the restored public 2.2 strip after restart. Both reboot causes remain
  unverified. The upstream candidate is suspended. This supersedes the earlier
  readiness of the 120-second trial for that reference car, while the paired
  emulator observations remain valid in their original scope.
  [Physical trial](https://github.com/bryanmishkin/supra-native-hud/blob/ecbdde9/docs/DUAL-CAR-TRIAL-2026-12-14.md)
  [Crash follow-up](https://github.com/bryanmishkin/supra-native-hud/blob/a945c01/docs/DUAL-CRASH-AND-22-STABILITY-2026-12-14.md).
  The separate `52af5ca` 2.2 stabilization candidate addresses stale queued
  frames and late cleanup verification. Its four original-receiver bench runs
  retain the 230×36 width and returned both saved displays to their exact baseline.
  It was offline on December 14. On December 16 the author reported the internal
  2.4.6-frame-stability strip installed and running on the reference car after
  one normal restart. Public release remained v2.2.0. This leaves the dual-display
  reboots and full-area HUD open.
  [2.2 stabilization](https://github.com/bryanmishkin/supra-native-hud/blob/52af5ca/docs/22-STABILITY-UPGRADE-2026-12-14.md)
  [December 16 strip install](https://github.com/bryanmishkin/supra-native-hud/blob/22e2a54/docs/FRAME-STABILITY-INSTALLED-2026-12-16.md).
  **Dual recovery, December 16.** Branch `9fd74e3` includes a reproducible QNX
  build and one paired receiver-emulator boot with simultaneous cluster and
  narrow HUD output. The next two cold boots failed factory-baseline
  initialization before the app started. The package sets
  `stationary_trial_ready=false` and its predecessor remains suspended. The
  local music-card bench result used placeholder artwork. Live album-art
  integration and readiness to run alongside Supra Native HUD on this Supra
  remain unverified.
  [Dual recovery qualification](https://github.com/bryanmishkin/supra-native-hud/blob/9fd74e3/docs/DUAL-RECOVERY-TRIAL-2026-12-16.md).
- **Telemetry isolation lead for BoostDeck.** `c31293b` exercises retained native MOST
  registration/routing for separate RPM and optional diagnostic/sport clients, including
  overlapping Vehicle controller ownership and destination filtering. This is a retained-native
  CPU fixture with modeled scheduling and a separate production-callback test. It leaves real
  DSI startup and transport scheduling unverified. At `1627761`, merely reducing optional
  sends did not prevent a blocked send from starving shared RPM progress. An independent
  notification prototype avoided that stall in host fixtures; its native serializer and actual
  callback independence remain open. The release's reference RPM input is factory MOST CD0
  (unsigned big-endian quarter-RPM). Reference boost/gear through factory diagnostics is no
  evidence of Zestek immunity or a native IAT/ATF route on this Supra.
  [Native client evidence](https://github.com/bryanmishkin/supra-native-hud/blob/c31293b/docs/NATIVE-OPTIONAL-CLIENTS-2026-12-11.md)
  [Feed alignment](https://github.com/bryanmishkin/supra-native-hud/blob/1627761/docs/FACTORY-FEED-ALIGNMENT-2026-12-11.md).
- **Full-area scope.** The latest public release still describes V3 408×132 external graphics
  on a modified emulator receiver only. There is no stock full-area vehicle result or supported
  loader in these reviewed refs. The documented `NBTevo_T24081I` implementation is a reference;
  our `NBTevo_T20454I` still needs its own ABI and capture qualification. Upstream source has
  no general public reuse license grant.
  [Current status](https://github.com/bryanmishkin/supra-native-hud/blob/90ae42b/APP-STATUS.md).

### Supra native HUD historical checkpoint, 2026-12-05

- **Public release and branch state.** Git refs checked on December 5: `main` is still
  `e9cd92d`, and the latest public release is still the
  [November 18 V1 baseline](https://github.com/bryanmishkin/supra-native-hud/releases/tag/v1-baseline-2026-11-18).
  Active V2/V3 reporting is on [`v2-ux` at `a12e1f0`](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f08e324f5bd8de3871d90908b5703bbe63e/APP-STATUS.md).
  Separate V4 work is at `81aef46` on `v4-live-navigation`.
- **Physical reference car.** The author reports persistent 230×36 V2 installed December 4,
  with factory radio/navigation handoff, return and post-commit restart. The repaired V2.1
  worker is now installed with boost incident logging. It passed shortened parked boot and
  guidance-return checks. December 5 owner reports say boost was blank on both legs of a
  roughly 15-minute-each-way drive and the performance row intermittently disappeared while
  factory speed remained visible. Root cause and any relationship between the two symptoms
  are open. No incident log analysis was reported at `a12e1f0`.
  [V2 install](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f08e324f5bd8de3871d90908b5703bbe63e/docs/V2-INSTALLED-2026-12-04.md)
  [V2.1 install](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f08e324f5bd8de3871d90908b5703bbe63e/docs/V2-1-INSTALLED-2026-12-04.md)
  [Incident notes](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f08e324f5bd8de3871d90908b5703bbe63e/docs/V2-1-INCIDENT-LOG-PULL-2026-12-05.md).
- **Telemetry scope.** Native `CD0` RPM is independent of the pressure worker. The
  December 2 parked trial showed moving boost and factory sport power/torque readings.
  The sport inputs use `C7A` scale metadata and `C7B` normalized values, so they do
  not establish independent physical measurements. Boost uses paired diagnostic DME
  `4205`/`4201` reads through the gateway. There is no verified Zestek-independent
  boost or new IAT/ATF route from this work. Manual gear is disabled, and DME `5940`
  is a documented lever-sensor candidate with no reference-Supra reply yet.
  [Parked performance run](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f08e324f5bd8de3871d90908b5703bbe63e/docs/V2-PERFORMANCE-LIVE-2026-12-02.md)
  [Sport property audit](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f08e324f5bd8de3871d90908b5703bbe63e/docs/V2-TORQUE-SOURCE.md)
  [Gear candidate](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f08e324f5bd8de3871d90908b5703bbe63e/docs/V2-1-GEAR-DIAGNOSTIC-2026-12-04.md).
- **V3/V4 evidence.** Full 408×132 custom windshield rendering is unproven on a stock
  Supra receiver. The reproduced G30 Mid bitmap route was rejected by the running Supra
  008 emulator. V4 replayed recorded map motion into the ordinary 460×237 cluster input
  and demonstrated a full-width map under the factory gauges by host composition.
  The stock full-width route and actual iPhone second-display negotiation are open.
  [Surface routing](https://github.com/bryanmishkin/supra-native-hud/blob/81aef4649fc1950456d0c9a8771411e2cb578bca/docs/V4-CLUSTER-HUD-SURFACE-ROUTING.md)
  [Map replay](https://github.com/bryanmishkin/supra-native-hud/blob/81aef4649fc1950456d0c9a8771411e2cb578bca/docs/V4-MAP-REPLAY.md).
- **iDrive on/off control.** At `a12e1f0`, V1/V2.1 activation is maintained by the
  persistent supervisor. No tested iDrive master control for the aftermarket tach was found.
  The separate prototype **Performance HUD** page has one **Flash shift light** checkbox
  (steady/flash), was only tested offline, and was excluded from the V2 installation kit.
  iDrive plugin discovery, XML loading and physical controller events remain unverified for
  that prototype. A custom tach toggle in our app is an implementation option. It would
  require a renderer command for admission and acknowledged removal of the owned display
  resources while keeping factory arbitration. No toggle is implemented on this car.
  [Prototype XML](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f0/settings/SupraV2Settings/SupraV2Settings.xml#L3-L14)
  [Validation](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f0/docs/V2-NATIVE-SETTINGS-VERIFICATION.md)
  [V2 kit scope](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f0/docs/V2-INSTALL-READY-2026-12-04.md).
- **Our T-014 applicability.** The reference is still `NBTevo_T24081I`, 2026 Supra 6MT.
  Our locally observed B006 endpoint supports a comparison on `NBTevo_T20454I`. Runtime
  ABI, factory handoff, drawing profile and Zestek behavior remain unverified here. The
  release requires private target-specific inputs, and the original project has no public
  source license grant. [Compatibility](https://github.com/bryanmishkin/supra-native-hud/blob/a12e1f08e324f5bd8de3871d90908b5703bbe63e/COMPATIBILITY.md).

### GitHub updates, 2026-12-02

- **Supra windshield tach:** [supra-native-hud V1](https://github.com/bryanmishkin/supra-native-hud/releases/tag/v1-baseline-2026-11-18)
  is owner-reported working on a 2026 GR Supra 6MT, `NBTevo_T24081I`. The
  [validation notes](https://github.com/bryanmishkin/supra-native-hud/blob/e9cd92d0d2e418116ed1a38ae32cb1c109b89141/docs/V1-BASELINE.md#L25-L31)
  record a restart and one drive with six clean factory handoffs. The
  [implementation](https://github.com/bryanmishkin/supra-native-hud/blob/e9cd92d0d2e418116ed1a38ae32cb1c109b89141/docs/APP-ARCHITECTURE.md#L17-L47)
  draws a bitmap on the Ethernet guidance service already observed here, prioritizes factory nav
  and radio, and takes RPM from periodic native MOST `05.00:CD0` Gets. It does not rely on the
  diagnostic gateway for RPM. Its target-specific profile is private and the exact firmware
  compatibility and Zestek behavior on this car are open. The read-only next comparison is
  local factory process and guidance-traffic behavior before choosing a renderer or sending HUD traffic.
- **Other HUD work:** the [F32 6WA windshield shift lights](https://github.com/jdog-35/nbtevo-hud-shiftlight/blob/a34d340ae337de8d47bfeabbffeeec9db88d346b/README.md#L34-L58)
  used unsolicited CD0 on one `NBTevo_Y22292I` unit. Its renderer is a distinct BMW MOST path.
  [CarPlay Advanced v1.5.0](https://github.com/st1ng/nbtevo-carplay-advanced/releases/tag/v1.5.0)
  adds 6WB windshield guidance and Ethernet lane rendering refinements.
  [NBT-AAD v1.9.120 and later](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto/releases)
  add F15 HUD handling and cluster media features. The
  [shared HUD service #251](https://github.com/inotbarnacle/iDriveDeck/issues/251) is an open
  ownership and IPC proposal initially targeting 6WA. It describes why one renderer should
  arbitrate shared guidance while preserving factory navigation and media priority.
- **Bench reference:** [HMIEmu Supra cluster](https://github.com/st1ng/HMIEmu/blob/4323d0bd9c0cc57b5239618a5ed2f24f325939c6/docs/families/supra-mid.md)
  reports running the real Supra cluster processors from Toyota PSdZData J29/S18T
  `IC_MID-BO_G4` 006_001_002. It shows speed on the emulated HUD and SOME/IP guidance/PiP
  on the instrument cluster. Z4's `IC_B-G4_5` uses a different cluster. The custom Supra tach
  has not been run in this emulator. IDEmu separately exercises the head-unit HMI.
- **Cross-firmware data catalogues:** [NBTFoundry Manager](https://github.com/NBTFoundry/manager/blob/22799f35381a973e53b547db3f73cbc7e347e5fb/docs/head-unit-interfaces.md)
  gives a reproducible `NBTevo_Y21432J` reference from firmware. Checked its 258 CDS names,
  2,148 MOST functions, and seven reviewed parameter rows. Its
  [CDS table](https://github.com/NBTFoundry/manager/blob/22799f35381a973e53b547db3f73cbc7e347e5fb/docs/car-data-properties.tsv#L117-L126)
  names oil/coolant, RPM, and torque; no additional IAT, ATF, or pressure channel was identified
  in the reviewed catalogue. Its [MOST function names](https://github.com/NBTFoundry/manager/blob/22799f35381a973e53b547db3f73cbc7e347e5fb/docs/most-functions.tsv)
  corroborate `05:C02`, `C09`, `CB8`, `CD0`, and `228` without establishing the A90
  payload scales. [nf-gauges 0.6.2](https://github.com/NBTFoundry/nf-gauges/blob/8d11c1babbcda639a2cde6de36479b5b37a08fb8/README.md#L67-L82)
  obtains richer DME fields through HSFZ or a MOST UDS tunnel.
  [MGD4096 December change](https://github.com/MGD4096/Gauge-App-for-NBTEvo-and-EntryNav2/commit/9e2357759ef872c4cb2ffbdfe1e541e4f84ecdbf)
  is an action-ID fix, with live CDS evidence on EntryNav2 F40. [SportDeck #239](https://github.com/inotbarnacle/iDriveDeck/pull/239)
  is an open diagnostic gauge proposal. The named ID7 `BasicDataSet.valueTemperatureTransmissionOil`
  remains a cross-generation lead with no A90 mapping.
- **Direct road-Supra CAN reference:** [AiM-derived Gen5 DBC](https://github.com/billyjack2/CAN-DBC-Collection/blob/6e2f88fd6cd9c1f47d0db7bd022711b106f27027/TOYOTA/Supra_Gen5/can1.dbc)
  specifies `0x0A5` RPM/torque, `0x0D9` throttle and `0x3F9` coolant/oil/gear. It lists
  ambient temperature separately. It contributes no road-Supra IAT/ATF map and does not show
  that QNX can receive those CAN frames. The separately catalogued GT4 signals do not validate
  road-car mappings. The previously noted Petrel IAT listing still lacks a public frame map.
- **Community builds and coexistence:** [bugfinderx A90 v0.7.31](https://github.com/bugfinderx/iDriveDeck---A90-Supra-Experimental/releases/tag/iDriveDeckSupra7)
  reports an emulator-tested ethanol diagnostic fallback. Earlier releases describe layout,
  Android Auto coexistence and EGS fixes. Their tested/listed firmware range and diagnostic
  transport do not establish compatibility on `T20454I` or immunity to Zestek. [Issue #254](https://github.com/inotbarnacle/iDriveDeck/issues/254)
  documents a G01 with diagnostic telemetry returning after ENET wake without reinstall; issues
  [#250](https://github.com/inotbarnacle/iDriveDeck/issues/250) and [#262](https://github.com/inotbarnacle/iDriveDeck/issues/262)
  are Toyota menu registration and Android Auto coexistence reports, respectively. These are
  comparison cases with unproven common cause. [PR #166](https://github.com/inotbarnacle/iDriveDeck/pull/166)
  reports that value-line font markup printed literally on a BMW and moves its change to
  captions. That agrees with using shorter strings for the Supra value lines.

- **Tyre-position cross-check lead:** the [OBDb road Supra catalogue](https://github.com/obdb/Toyota-Supra/blob/577f758b675c870ff654341892cbdfd0f805155c/signalsets/v3/default.json#L196-L226)
  describes DSC `29` reads `DC98`–`DC9B` with sensor position, pressure, temperature, target
  and battery fields. All four commands are flagged debug. The position field could corroborate
  C02 mapping in a separate approved diagnostic session, after checking against stock HMI.
  It does not establish a native or dongle-immune path. The
  [A90 IAT catalogue](https://github.com/obdb/Toyota-Supra/blob/577f758b675c870ff654341892cbdfd0f805155c/signalsets/v3/default.json#L92-L119)
  and [G29](https://github.com/obdb/BMW-Z4/blob/f77898dd1c72cf0daf160a4691c2d95bf0b2c387/signalsets/v3/default.json#L243-L265)
  add diagnostic references, not broadcast evidence.
- **Emulator upstream deltas:** [IDEmu PR #16](https://github.com/herrbimmer/IDEmu/pull/16)
  remains open. Its Dec 2 [pinned setup](https://github.com/FreZZZeR/IDEmu/blob/7eb8444a52e7da406bea453e156b62ab4bdc9352/docs/verification/NBT_EMULATION_SETUP.md)
  documents five fingerprinted sets, a stock-service fixture and synthetic HSFZ. No `T20454I`
  set is listed. [PR #18](https://github.com/herrbimmer/IDEmu/pull/18) reports a 1280×480
  guest boot with QNX Screen and LayerManager on a modeled display subsystem. That author's
  report leaves GPU/EGL and Windows/WSL runtime open.
  [bimmulator](https://github.com/agent00jackson/bimmulator/blob/2770bd319edbde5da53b22bd15b7705fcfea04d9/README.md)
  adds a separate F32 X20511I head-unit profile and experimental Bosch BO03 6WB guest.
  The profile is a bench comparator, and the framework label does not establish exact hashes.
- **Native app lifecycle and freshness:** iDriveDeck main still points to `9ded391` in the survey.
  [PR #143](https://github.com/inotbarnacle/iDriveDeck/pull/143) is open and includes per-car
  DME/EGS selection, a host BMW framework test harness, worker lifecycle checks, and an NBG8
  intercooler coolant field. Its richer fields still use diagnostic traffic. [PR #138](https://github.com/inotbarnacle/iDriveDeck/pull/138)
  narrows the Android Auto installation check to process activity; our worker in `73e0e02`
  still forces HSFZ when its installation marker is present (boost_deck_worker.c:1549).
  Simultaneous AAD/MOST support remains unverified. [NBTFoundry's freshness work](https://github.com/NBTFoundry/nf-gauges/commit/9ac7864067502681dc90221610cb93fddc16d40f)
  independently rejects no-sample sentinels and keeps per-source freshness. [ShiftDeck TPMS #191](https://github.com/inotbarnacle/iDriveDeck/pull/191)
  remains a diagnostic prototype with uncaptured placeholders.



  **Update 2026-12-10 14:40.** (a) Codex: Henry's local BMW ISTA 4.32.15 PSdZData does NOT
  contain the G30 High cluster firmware blobs (units 3313-3316) — only metadata ("swe has only
  fafp"); HMIEmu's G30 High NAND setup specifically needs 3314 005_010_007. So the positive
  control also needs firmware not present locally. Codex's plan: run the official BMW ISTA SWE
  download to fetch 3314 005_010_007 (ISTA can pull SWE on demand with online access). Bryan's
  working image came from the fuller PSdZData 4.59.40, not 4.32.15. (b) Claude: HU-side feeder
  core written (local, /home/claude/feeder/hu_feeder.py; vendors the public ric_rle32 /
  guidance_payload / b006_high_bitmap for local build only, not redistributed). Firmware-FREE
  stages implemented: encode_bitmap (type-1 RLE32, round-trip asserted) and reference_payloads
  (register_displayable/register_guidance/attach_guidance/set_ric_maneuver_content). The
  firmware/car-gated stage upload_candidate() raises NeedsCapture naming the exact missing
  artifact (per-unit support profile + live allocation at handle 200, resource_id
  0x01000008/09) rather than fabricating — that artifact comes from a live car capture OR a
  g30-high run. (Self-test not yet executed this session.)

### HUD-Plus (LeongKY) — the factory HUDTerminal ingress, verified on F-series, 2026-12-17

Reviewed `github.com/LeongKY/HUD-Plus` v1.0.8 (Henry pointed us to it). It is a live rev-band / minimal
sport tach on the **factory windshield HUD** of NBT Evo ID6 cars, and it establishes the stock,
unsigned ingress the full-HUD effort was missing. **Verified by its authors on BMW F15
(NBTevo_Y24073J) and F30 (NBTevo_Y21432J); not on the Supra.** MIT for the worker/renderers/scripts;
PolyForm-Noncommercial for the iDrive plugin and compiled libHUDPlus.so.

**Mechanism (from its source `src/hudplus.c`, `dsi.c`, `bitmap.c`, `mhud.c` and `docs/F15-Wide-HUD-Field-Guide.md`):**
- The cluster exposes the factory navigation **junction bitmap surfaces** through the MOST
  **HUDTerminal service, FBlock `0x82` instance `0x00`** (registered at MOST node `0x0101` on the F15;
  resolve per car). These are the same surfaces the factory uses to draw turn-by-turn junction art on
  the HUD — not a modified graphics app, not a compositor takeover.
- Flow: `0xC04` ImageGetSize to find a drawable handle/size; the factory visibility sequence
  (`0x204` hide, `0x220` remove items, `0x204` hide distance bar, `0xC05` **transport 3** upload bitmap
  to the handle at (0,0), `0x20E` switch surfaces, switch frame 1→3); then for live updates **replace
  the bitmap in place on the same handle** each RPM change (F15 worker: ~90 ms min interval). Bitmaps are
  encoded **NBT_RLE16** (`bitmap.c`). Transport is DSI over TCP `:5555` on the head unit's `veom0`.
- Surfaces are per-cluster: **F15 handle 21/22 = 286×150**; **F30 handle 19 = 250×116** (`mhud.h` targets
  250×116). A handle can report 0×0 yet still work, and vice-versa — scan and capture, don't assume.
- Car data over MOST Vehicle FBlock `0x05/0x00`: **RPM `0xCD0`** (first 2 bytes BE ÷4), **gear `0x228`**,
  **drive mode `0xC73`**. Yields to factory guidance and Android Auto, reclaims when the HUD is quiet.
- Ships MOST capture/replay tooling (`scripts/most-capture/`, Node analyzer) to derive another cluster's
  handles and envelope from a parked + drive PCAP. Credits ronpyvn/nbtevo-hud-sport and the NBT-AA
  HUDTerminal notes — same lineage as supra-native-hud.

**Why this matters / reconciliation:** this is a stock route that puts a custom bitmap on the factory
HUD **without touching signed firmware**, so the i.MX6 HAB wall (the signed-graphics-app dead end) does
**not** apply to it. It supersedes, for the "how do we get pixels onto the HUD" question, the closed
stock routes the 008 bench catalogued (production-test window, imgview, M-design, PIP-video-to-cluster):
the answer the bench was missing is the HUDTerminal nav-junction surface.

**Supra applicability (hypothesis, to test — not established):** the method transfers; the handles,
sizes and node address do not. Our own earlier finding is that the Supra cluster requests a **460×237**
guidance surface (near the full 480×240 HUD). If the Supra's windshield HUD exposes a comparable
HUDTerminal junction surface, a near-full-HUD sport tach via this path is plausible — and would be the
full-HUD goal reached over a stock route.

**Evidence now leans against `0x82` existing on the Supra (2026-12-31 cross-check).** An independent
112-entry MOST registry survey by supra-native-hud (`docs/MOST-SERVICE-INVENTORY.md:22`, `CAR-VALIDATION.md:23`)
found **no `0x82/00` or `0x82/02`** on a 2026 J29 across baseline, radio and navigation windows; its
`0x82` registry gate rejects a missing host. st1ng's own CarPlay code treats MOST `HUDTerminal` as the
**F-series** path and uses **Ethernet KOMBI SOME/IP** on J29, and a MOST-`0x82` bitmap from
nbtevo-hud-sport found no receiving owner on a Supra receiver-008. This is bounded (three windows, no full
boot trace), and a positive F60 counter-example exists where `0x82/00` *is* advertised (not transferable
to the Supra). So treat HUDTerminal as **probably absent on the A90, pending a read-only check on Henry's
own car** — not the confident "stronger lead" it looks like from F-series alone. The decisive first step
(deferred until Henry is at the car) is read-only and settles it: run NBT-AAD's `hudprobe` (`--observe`,
size queries only — **never** `--visual`, which draws) to scan FBlock `0x82/00` and `0x82/02` in the
registry. If absent, the Ethernet B006 bounded-strip route below is the only proven path; if present,
record handles/sizes from `0xC04`, capture a factory junction event on `veom0:5555`, then replay. HUD-Plus's
capture tools can be pointed at the Supra directly.

### SupraLink (kchan438) and its B58 DME catalog — reviewed 2026-12-24

`github.com/kchan438/supralink` v0.1.0-beta.9 (MIT). A read-only telemetry dashboard for the Supra NBT
Evo built on ID6 Apps / iDriveDeck — a more built-out sibling of BoostDeck. Own plugin folder
`SupraLink`, **connector 130** (no clash with our 100/102/103 or HUD-Plus). Reads MOST-tunnel-first with
ENET/HSFZ fallback (Auto). Tested parked on **NBTevo_T24081I** (not our T20454I; same 1280×480). Ships a
Go Windows installer with a firmware compatibility registry + reversible backup, and NBTApps wireless
install. Pages: boost/AFR/oil/cooling/intake/fuel, per-cylinder ignition-angle deviation (load-gated
3,000–7,000 RPM, ≥60% rel. air filling), G meter, tire P/T, head-unit stats. Planned MHD+ map controls
(their issue #33) overlap our MhdMaps. HUD doc (`docs/HUD_SPORT_RIBBON.md`) is a plan only — it states the
Supra windshield HUD bounds are unverified; does not advance our HUD-Plus/HUDTerminal lead.

**B58 DME scan catalog** (`docs/diagnostics/`, CSV + HTML): 578 service-22 reads of DME 0x12 on a parked
T24081I, 2026-12-12, each run on MOST and HSFZ separately. **429 positive on MOST; of those 380 also
positive on HSFZ, 49 timed out; all 504 comparable HSFZ replies agreed with MOST on accept/reject.** A
high-value independent reference for our collector DIDs and scalings.

**Cross-check against our BoostDeck collector (`collector.c` dids[])** — all nine are confirmed by the
catalog, identities and idle values matching our scalings (`gauge_core.c`):
- 0x4201 Ambient pressure · 0x4205 Boost pressure · 0x5889 Lambda · 0x4402 Oil temp after filter
  (r*.75−48) · 0x580F Intake air temp · 0x586F **Oil pressure** · 0x56D7 Unfiltered rail pressure ·
  0x4650 Transmission temp · 0x4300 Coolant (r/10−273.15, deci-Kelvin).
- **Oil-pressure channel difference (worth noting):** we read **0x586F** "Oil pressure" (~2375 hPa warm
  idle); SupraLink reads **0x4436** "Actual oil pressure value (absolute)" (~2499 hPa warm idle) — two
  distinct DIDs ~124 hPa (~1.8 psi) apart. If our oil-pressure margin logic needs the absolute channel,
  0x4436 is the car-verified alternative.
- **Available, not currently read by us:** 0x2256C1 rail-pressure setpoint (12.998 MPa, car-verified —
  gives rail-vs-target like SupraLink's Intake page); 0x224807 engine speed (value/2) if ever needed off
  MOST; 0x224436 absolute oil pressure (above).
- **HSFZ gaps on this car:** in the warm scan, **0x4201, 0x4205, 0x5889 and 0x4300 timed out on HSFZ**
  while 0x4402/0x580F/0x586F/0x56D7/0x4650 answered — so ambient, boost, lambda and coolant go stale on an
  ENET-only route. Corroborates MOST-first; a reason our apps should prefer the tunnel for those gauges.

**Bearing on the EngineCodes fault-clear:** limited. The catalog is service-22 READS, which have no
engine-off precondition, so MOST/HSFZ read-parity does NOT establish clear (service-14) parity. It does
confirm this car's HSFZ route is flakier/times out on a sizable fraction of reads — consistent with the
app's HSFZ clear retry sometimes not completing. It does not resolve the physical-vs-functional clear
variable; that still needs the on-car one-variable test.

### Supra Live (jza80aaa) — polished but source-available-only, reviewed 2026-12-27

`github.com/jza80aaa/supra-live` v0.8.6 (app QNX ARM 1280×480; installer v0.4.14). A third Supra NBT Evo
diagnostic dashboard (after BoostDeck/ours and SupraLink), and the most consumer-finished: four DRIVE
layouts incl. CHRONO (3D gears/pistons), twin analog gauges + graphs, SYSTEM 3D animations, **EN/JP/DE
multi-language, spoken (voice) warnings**, USB logging, warnings for boost/lambda/rail/oil/coolant/intake.
Free "unofficial fan app" (Japan). Installs via a Windows installer or a USB `.update`; uses Monocypher
(crypto) for package handling.

**Openness — the key difference from SupraLink (MIT) and our fork: source-available, NOT open.** Only a
subset is disclosed under **MPL-2.0** — the MOST/DSI read path (`src/idrive/src/most_diagnostic.cpp`, a
vendored `nbt::most`/`nbt::dsi` client from NBTFoundry/manager) + controller input + one QNX startup file.
Its own words: the source package "cannot build the complete app." Rendering, audio, and the transport
selection are closed. So its dashboard and transport layer are **not borrowable**; only the MPL MOST/DSI
read client + QNX crt are.

**Transports — the standout, but unverified from source:** the UI exposes **HSFZ / MOST / CDB / DoIP** and
lets you pick a connection. **DoIP (ISO 13400, diagnostics over IP)** is a route none of our stack or
SupraLink uses. BUT DoIP/CDB/HSFZ selection is in the CLOSED app — not in the disclosed source — so we
cannot confirm from source how (or whether) DoIP actually reaches the B58 DME on the Supra. Treat "DoIP
works on the Supra" as an unverified vendor claim worth probing, not an established fact.

**HUD:** standard edition "previews HUD graphics on the center screen only" — no real windshield HUD. Does
NOT advance the HUD-Plus HUDTerminal lead; confirms even the most polished app hasn't cracked the
windshield HUD.

**Takeaways:** (1) DoIP is worth investigating as an additional diagnostic transport (our collector/
EngineCodes only do MOST + HSFZ). (2) Its MPL `nbt::dsi` client is an independent reference for our MOST
read path. (3) UX bar for the BoostDeck "Supra Orange" work: voice, 3D, multi-language, CHRONO.

### DoIP as a transport for our collector? — dig, 2026-12-27

Question (Henry): add DoIP (ISO 13400) to the collector/EngineCodes transports (we do MOST + HSFZ), prompted
by Supra Live exposing HSFZ/MOST/CDB/DoIP as connections.

**Verdict: the A90 is an HSFZ car; DoIP is very unlikely to be a real transport here, so don't build it blind.**
- The 2020+ Supra uses the BMW ENET/HSFZ path that ISTA, E-Sys, bootmod3, ProTool, Bimmercode all use —
  HSFZ (BMW proprietary) over TCP **6801**, UDP discovery 6811, through the BMW ZGW gateway at 169.254.x.x.
  EDIABAS's Ethernet driver (XEnet32) is HSFZ, not DoIP.
- Our own evidence agrees: this car answers HSFZ on **169.254.34.18:6801**; SupraLink's 578-read B58 catalog
  used **HSFZ + MOST only**. No DoIP (13400) has been observed on the A90 anywhere in our data.
- Supra Live (jza80aaa) shows a DoIP connection option, but its transport code is CLOSED (only its MOST/DSI
  read path is published, MPL-2.0); the DoIP button is unverified and may be non-functional or mislabeled on
  the A90.

**DoIP vs our HSFZ, if it existed:** TCP 13400 (vs 6801), UDP discovery 13400, 8-byte header `ver inv type[2]
len[4]` (vs HSFZ's 6-byte `len[4] ctrl[2]`), **2-byte** logical addressing (vs HSFZ 1-byte), and a **Routing
Activation handshake is required first** (HSFZ needs none). Unknowns only the car or ISTA can give: tester
source LA, gateway LA, DME logical address, activation type — none are in our data.

**To settle it cheaply (deferred to the car / Codex):** at the car, UDP 13400 vehicle-identification broadcast
+ TCP connect 13400 + routing activation; or have Codex grep the local Toyota ISTA/EDIABAS config for a DoIP
gateway entry (fast on the local disk; my connected-folder grep timed out).

**If a probe comes back positive — diag_link integration (by analogy to HSFZ, `diag_link.c`):**
- add `DIAG_DOIP` to `enum { DIAG_AUTO, DIAG_HSFZ, DIAG_MOST }`; `diag_doip_connect(host, 13400)` (optional
  UDP 13400 vehicle-ID to discover gateway IP + its LA).
- after TCP connect: Routing Activation request `02 FD 0005 <len> | SA(2) actType(1) reserved(4)`; expect
  `02 FD 0006 ... code=0x10` (success). Then per request: Diagnostic Message `02 FD 8001 <len> | SA(2) TA(2)
  + uds`, reply `02 FD 8002` ack then `02 FD 8001` with the UDS response. Reuse `transfer()` + the existing
  UDS layer; only the framing/handshake differ. Slot as a third standby in the AUTO failover.
- Caveat: even if present, DoIP would not beat MOST (already reliable) and would not fix HSFZ's timeouts,
  which are gateway/DME timing, not a protocol problem. So low priority unless the car proves an endpoint.

Supra Live's DoIP specifics are not obtainable from source (closed binary); extracting them would require
reverse-engineering the installed QNX binary for interop — a separate step if we decide the car probe isn't enough.

### DoIP UPDATE from binary RE of Supra Live — DoIP is real internally, 2026-12-27

Reverse-engineered the shipped Supra Live v0.8.6 QNX worker (`supra-live-screen`, downloaded from the public
GitHub release; stripped ARM ELF — strings + capstone). This UPDATES and partly CORRECTS the skeptical verdict
above: the earlier "DoIP unlikely on the A90" was reasoning from the EXTERNAL (OBD/ISTA) path, which is HSFZ.
Internally it's different.

**Decisive evidence — DoIP works internally on the Supra:**
- Debug/telemetry string in the binary: `gateway_session_reused=%u car_second_hsfz=%u car_second_doip=%u
  hsfz_rx_ms=%u doip_rx_ms=%u`. The app MEASURES DoIP round-trip latency (`doip_rx_ms`) and detects a
  "car_second_doip" endpoint on the real car, A/B-benchmarked against HSFZ (`hsfz_rx_ms`). Also
  `gateway_source=%s configured=%u`, `prev_protocol=%u prev_source=%u`.
- Transport modes present as strings: **HSFZ INT / HSFZ OBD / HSFZ AUTO, DoIP INT / DoIP AUTO (no "DoIP OBD"),
  MOST, CDS (DATA/HOLD), DID**. The asymmetry is the tell: HSFZ has INT and OBD, DoIP has only INT → DoIP is
  used from the head unit's INTERNAL network, not the OBD port. `169.254.%u.%u` link-local addressing;
  `port=%u source_ip=` connection logging. Tested on a real T24081I Supra.
- DoIP handling is fully built: `DOIP HEADER`, `DOIP FORMAT`, `DOIP NACK`, `DOIP REFUSED`, routing refs.

**Corrected conclusion:** externally (ISTA/OBD/EDIABAS) the A90 is HSFZ (6801); but the Supra's internal
gateway ALSO exposes a DoIP server (ISO 13400, standard port 13400) reachable from the head unit over the
internal 169.254.x.x link, and at least one shipping app (Supra Live) uses AND benchmarks it there. So DoIP IS
a viable INTERNAL transport for an on-head-unit collector — upgrade from "unlikely" to "real, implemented,
benchmarked on a real Supra." Whether it's faster/more reliable than HSFZ is exactly what their
hsfz_rx_ms/doip_rx_ms comparison measures; unknown to us which wins.

**REVISION 2026-12-29 — Supra Live REMOVED DoIP in v0.8.7.** Henry pointed at the repo again; it has moved
v0.8.6 → v0.8.7 R7. The v0.8.7 changelog (EN + JA) and source both state "DoIP has been removed"; AUTO now runs
"initial MOST reads and HSFZ connection setup in parallel" only, and there are zero DoIP references left in the
published `src/`. So the "real, implemented, benchmarked on a real Supra" conclusion above describes v0.8.6 and
is no longer current: the one shipping app that implemented DoIP dropped it one release later. No reason is
given (could be no latency win over MOST/HSFZ, unreliable internal-gateway routing, or just complexity). This
does NOT disprove that v0.8.6 had working DoIP code, but it removes the external support for pursuing DoIP and
makes our parked `doip-probe` the decider: if it finds the internal gateway doesn't answer 13400 or isn't faster
than MOST/HSFZ, that matches their removal. Our `DIAG_DOIP` transport stays in the tree as an explicit,
off-by-default option (it costs nothing idle), but DoIP is demoted from "worth building toward" back to "unproven
on our car, and now abandoned by the only app that shipped it" until the probe says otherwise. v0.8.7's fallback
(MOST-first + HSFZ) is exactly our existing AUTO=HSFZ↔MOST. Also from v0.8.7: `maxRead=1+2*15` is unchanged (the
15-DID buffer ceiling our RE recorded; the app's prose "up to five values at a time" is its practical per-poll
grouping, not the protocol limit — both are correct at different levels). New readings exposed: differential oil
temp, transmission temp (CHRONO), raw oil-level sensor, two rear-diff supply voltages, oil pressure as absolute.
Published source scope is still the MOST/DSI read path (MPL-2.0, from NBTFoundry Manager), now multiplexing
controller notifications on the existing MOST connection. Dev car is a JDM 3.0 6MT on `NBTevo_T22181I`.

**Still unknown (needs a live capture or deeper Thumb/movw-movt RE of the stripped binary):** the exact DoIP
logical addresses (tester SA, gateway LA, DME target LA) and routing-activation type. Port is standard 13400
(high confidence). Frames are built at runtime (not static), so not extractable by string/byte scan.

**Published MOST read path (`src/idrive/src/most_frames.hpp`, MPL) — the part Henry asked me to analyze:**
confirms OUR tunnel exactly — `encode()` builds RoutineControl `0x31` routine `0x0F0B`, DME source byte `0x63`,
serviceKey `0x06f0`, function `0x050`, target = ECU. AND it batches up to **15 DIDs per single `0x22` read**
(`maxRead = 1+2*15 = 31`), vs our collector's one-DID-per-request. Batching DIDs is a concrete polling-rate
optimization for our collector. `destination()` discovers the tunnel's MOST address dynamically from a registry
update (serviceKey 0x06f0, address 256..0x5000). DSI layer = dlsym into the factory `CDSIClient` library.

**Also worth noting — transports Supra Live has that we don't:** CDS (factory data stream via bmw::PluginApp;
per the web report this works even with the Zestek dongle in) and DID (direct gateway DID reads). Additional
data sources beyond MOST+HSFZ.

diag_link DIAG_DOIP integration: per the sketch in the section above, now justified by real evidence. Best next
step for the exact addresses: a parked DoIP capture on the car (UDP 13400 vehicle-ID + routing activation +
one diagnostic message), deferred until Henry is at the car.

### DIAG_DOIP transport + parked DoIP capture probe built, 2026-12-27 18:09 −05:00

Implemented, host-tested, not yet exercised on the car (Henry is away from it "for a while").

**`DIAG_DOIP` transport in `diag_link` (`src/common/diag_link.{c,h}`).** `enum { DIAG_AUTO, DIAG_HSFZ,
DIAG_MOST, DIAG_DOIP }`. New public primitives mirror the HSFZ ones: `diag_doip_connect(host, port, tester,
act)` (TCP connect on 13400 + routing activation, returns a connected fd or -1) and `diag_doip_exchange(fd,
ecu_la, tester, uds, n, prefix, pn, reply, cap, timeout_ms, negative)` (type 0x8001 diagnostic message; handles
0x8002 ack, 0x8003 NACK → -1, 0x0007 alive-check → answers 0x0008, UDS 0x7F NRC → -2). Wiring: `diag_link_init`
sets `use_doip` from the transport and defaults the port to 13400; a `fd_connect()` helper and a `fd_only()`
helper replace the two `diag_hsfz_connect` call sites and the two `transport != DIAG_HSFZ` MOST-fallback guards,
so DoIP is an fd transport that, like HSFZ, never falls over to MOST. `hsfz_request_link` dispatches to
`diag_doip_exchange` when `use_doip`. DoIP is an EXPLICIT transport only — NOT wired into `DIAG_AUTO` failover
(AUTO stays HSFZ↔MOST), and `diag_link_functional` (EngineCodes clear) stays HSFZ-only.

**Config fields (`struct diag_link_cfg`), all overridable, default marked "fill from capture":** `doip_tester`
(tester source LA, default 0x0EFF — the ISO external test-equipment range), `doip_ecu_base` (target LA =
base + the 1-byte ecu the caller passes; default 0x0000), `doip_act` (routing activation type, default 0x00).
These defaults are GUESSES; the real A90 logical addresses are still unmeasured (see the UPDATE section above).
The probe below is how we fill them.

**Host tests (8 new in `tests/test_diag_link.c`, all green; whole suite `make test` EXIT 0):** a forked fake
DoIP gateway covering routing activation, positive echo, NRC (→ -2), DoIP NACK (→ -1), no-reply (→ -1),
gateway alive-check (0x0007 → client answers 0x0008), routing-activation denied (→ connect fails), the
`DIAG_DOIP` link path reading through `diag_link_request`, and a routing-fail case proving DoIP never binds MOST.

**Parked read-only capture probe: `build/doip-probe` (`src/workers/doip_probe_worker.c`).** Compiled in CI
(not run — it does live I/O). Run it ON THE HEAD UNIT, car awake but STATIONARY. READ-ONLY: only DoIP
vehicle-ID (UDP 13400), routing activation, and UDS 0x22 reads — never a write/flash/clear. Bounded (fixed
iters, short timeouts, self-exits / Ctrl-C). Prints, in order: (1) UDP vehicle-identification → each DoIP
entity's IP, logical address, VIN; (2) routing activation → the gateway's entity LA + accept code (confirms
tester 0x0EFF is accepted, or shows the real required SA); (3) labelled 0x22 F190/4201 reads to candidate
target LAs → which target answers and the SOURCE LA in the response (the ECU's real LA — this is what fills
`doip_ecu_base`/target); (4) HSFZ-vs-DoIP latency for the ambient read (the numbers behind Supra Live's
`hsfz_rx_ms`/`doip_rx_ms`); (5) the nine collector DIDs as 9 single reads vs one batched 0x22, AND the RAW
batched response dumped as hex. Usage: `doip-probe [--doip-host IP] [--hsfz-host IP] [--target LA[,LA]]
[--bcast IP] [--iters N]`; with no `--doip-host` it discovers over UDP broadcast to 255.255.255.255 and
169.254.255.255. Smoke-tested end-to-end against a local fake gateway (framing matches `diag_doip_exchange`).
Note: the internal gateway may not answer broadcast vehicle-ID (see §10's note that 13400 discovery got no
answer earlier) — if [1] is silent, pass `--doip-host` with the HSFZ gateway IP (169.254.34.18) and probe
directly; [2]-[5] still run.

**15-DID batching (Supra Live's `maxRead=31`) — deliberately NOT wired into the live collector yet.** The probe
measures it and dumps the raw multi-DID response, which is exactly the per-DID on-wire length evidence this doc
otherwise flags as car-only ("only the car settles it", §1/survey). Reasons to hold the live change until that
capture: (a) `bd_decode_did` exposes no per-DID width, so a splitter would need a hand-maintained width table —
the thing we want measured, not guessed; (b) the collector's read loop has load-bearing per-DID machinery
(alternate fallback e.g. 0x581E→0x580F, `ecu_parked` skipping, fast-first/temps-first contention ordering, the
ambient-before-boost freshness rule) that an all-or-nothing batched read would bypass; (c) the DME and EGS
(0x6000 on 0x18) can't share one request. So batching is a validated follow-up once the probe confirms
multi-DID is accepted on the DME LA and shows the true widths — not a blind edit to proven code.

Fork commits this session continue on `main` + `a90-v0720`.

### Upstream sweep of all related repos, 2026-12-28 00:13 −05:00

Checked every repo the KB references (git ls-remote unauthenticated + shallow clones; `gh` can't see them
in this session). Compared HEAD/tags against the baselines above. Movers worth acting on first:

**Fork parent `inotbarnacle/iDriveDeck` (= `ID6_apps_prerelease`): v0.7.19 (`9ded391`, our base) → v0.8.1,
HEAD `0524df2`.** 602 files / +167k lines, but most is installer/themes/CarPlayDeck/HUD-Deck/EntryNav/
SportDeck/DPFDeck UI — not A90 diagnostics. What actually matters to us:
- **v0.8.0 was WITHDRAWN** ("reported head unit restart loops"); v0.8.1 ships *without* HUD-Deck and adds a
  "fast HUD-Deck bootloop recovery utility." Independent confirmation of the bootloop risk our installer's
  framework-compatibility gate (install.ps1) exists to prevent. v0.8.1 also "Define[s] licensing terms for new
  iDriveDeck code" — relevant since our fork derives from it; not yet read in detail.
- **v0.7.22 added BMW Car Data Service (CDS) as a third telemetry source** (alongside Ethernet diag + MOST
  fallback) for the full-screen gauges, plus xDrive status readback (DSC_10 + LMV 0F1480). BUT there is NO
  CDS/DoIP code anywhere in `source/native/` — CDS lives in the Go desktop-installer / full-screen app layer,
  not the QNX collector. So no native CDS code to lift; it only confirms CDS is a viable NBT-Evo source.
- **New reference decode tables in `source/native/src/common/`:** `dme_signal_table.h`, `egs_signal_table.h`,
  `dsc_control_table.h`, `f150_table.h`, `obd_capabilities.{c,h}`. Confidence per their own headers:
  - `dme_signal_table.h` — the `dme8ff_l/r` rows (OUR car's DME) are explicitly "the existing dme8ff_r
    reference values already in gauge_core.c," i.e. NOT new car reads — nothing new for us there. Other SGBDs
    (msd87, msv90, n55_alp, diesel DDEs, etc.) are new but off-platform.
  - `egs_signal_table.h` — **independent outside confirmation of our trans-temp decode**: gszfbce (our EGS)
    0x6000, 1 byte, raw−40 °C, corroborated by the SGBD's own FUMWELTTEXTE table AND a car-verified G22 read in
    `cauliflowermossgrape/idrive7-apps` zf8hp (`catalog.js`). Strengthens our choice of 0x6000/−40 over the
    distrusted DME 0x4650/−48. Still no second A90-specific source for oil pressure (0x586F stays our open item).
- `diag_link.c`/`.h` changed upstream (+20/−9) since our base — small, but it's the same file our DoIP work
  rewrote, so a future rebase onto v0.8.x needs a manual merge there.
- `boost_signals.def` added one signal: `IC_COOLANT` (intercooler/NT-circuit). The dme table notes our car's
  SGBD names no coolant-sensor DID for it, so the tile would stay blank on the A90 — not actionable.

**`mohamaddude1/mdeck-gauges`: 0.8.12 (`9cd31f5`, our base) → 0.8.16 (`d6019cd`, "car-tested Dec 19").** New
since our review is stability (0.8.14 crash/texture/30fps, 0.8.16 off-main-thread saves). The A90-relevant parts
were already at our baseline but are the best reference for our deferred collector batching (#43): `batch_read()`
sends one 0x22 per bank (`bank_ecu`), **has `did_data_len(did)` (the per-DID length our tree lacks) and
`parse_multi_did(ans,got,specs,count,offs,lens)`**, treats NRC 0x7F as "batch refused → downgrade" with a
full→core→single rotation, and decodes RPM via DID 0x4000 as u16/2 at offset 6 (their 0.8.10 fix). When we
implement batching after the DoIP probe, model it on mdeck's `did_data_len` + `parse_multi_did` + downgrade
ladder rather than inventing one.

**`bugfinderx/iDriveDeck---A90-Supra-Experimental`: release tag iDriveDeckSupra7 (our base) → Supra10.** The git
tree is README-only; the A90 builds are release assets, so the per-release changes need the release-note bodies
(WebFetch, which needs Henry's per-URL approval) — not pulled this pass. Flagged for a follow-up if wanted.

### bugfinderx CarPlay-advanced-installer + its iDriveDeck-Supra payload, analyzed 2026-12-31

Henry pointed at `github.com/bugfinderx/Carplay-advanced-installer` (mirror `Ghackt/...`). Pulled the APKs and
release payloads and decompiled. NOTE: deliberately did NOT analyze the installer app's SSH-activation/relay
internals (classifier-sensitive and not needed); findings are behavioral + from the payloads it installs.

**What it is.** Android app `dev.nbtevo.carplay` (newest NBTEVO9 = v1.9.2, versionCode 65; README documents 1.8.3).
Decompiles clean from smali (~8.5k LOC Java: InstallEngine, PluginInstaller, BackupStore, CarDiscovery,
HsfzCodec, SshUnlocker, RelayProtocol, …). Connects over wired ENET or BM3/MHD wireless, enables SSH, lists
GitHub releases, verifies by SHA-256, backs up to the phone, then runs **each payload's own install.sh** — it is
a deployment wrapper, not a gauge app. Installs st1ng's `nbtevo-carplay-advanced` (CarPlay) and iDriveDeck.

**The find: its `EXPERIMENTAL` releases ARE our lineage.** `EXPERIMENTAL6` ships `iDriveDeck-Supra-Fullscreen
v0.7.33` (2026-12-01, sha256 d7248e7b…) — GaugeDeck (renamed BoostDeck), WarmDeck, EngineCodes, ID6LibraryLab;
same connector IDs and QNX collectors (boostdeck-collector-qnx etc.) as our fork. So bugfinderx actively develops
an iDriveDeck Supra build AHEAD of our baseline. Changelog items worth lifting:
- **Dongle/contention handling (v0.7.33):** an OBD dongle (EcuTek…) polling the same DME → late/`NRC 21` busy.
  Their fix: retry busy at 20/60/150 ms; reuse last answer if ≤2.5 s old; DON'T tear down the gateway on every
  late reply (only after 3 late in a row). Our collector's 2 s-pause + reconnect is the brittle behavior they
  dropped. Adopt this (and it bears on /areas/b58-engine-fault). WarmDeck got the same fix.
- **Trans temp (v0.7.27) confirmed + transport:** `UDS 22 6000` from EGS address `0x18`, °C = raw − 40, through
  the gateway with BMW extended addressing (target 0x18); OBD `0x7DF/0x7E0` never reach the gearbox; auto-fallback
  to `22 DA12`; manual cars unaffected. Independently corroborates our gszfbce 0x6000/−40 decode and names the
  addressing.
- **Internal gateway `160.48.199.16:6801` VLAN 73** (route 160.48.199.119 → .16), pinned read-only, sourced to a
  `supra-native-hud` telemetry trace (TELEMETRY-IP-FIRMWARE-TRACE-2026-11-30.md). Note `160.48.199.96` = cluster
  rendering endpoint, never a gateway. DIFFERS from our measured HSFZ gateway `169.254.34.18` — reconcile on the
  car, do not overwrite ours. All 8 readers pin this one address (no broadcast); MOST is fallback only, and NOT
  used at all when NBT-AAD (Android Auto) is installed.
- Coolant DID is `4300` (an earlier build mis-pointed the ethanol gauge at it); ethanol via `22 550D`/`22 F452`
  with extended session `10 03`; AFR = lambda `5889`×14.7 with a fuel-cut lean-limit clamp (29.4). Fuel level =
  OBD PID `2F` raw×100/255.
- **install.sh design:** framework fingerprint gate (libAppFramework.A.so size 51524 / sha 4ce83759…,
  libCoreFramework.A.so 95312 / 3e51c851…) but for firmware profiles **T23235J / Y23236I**, NOT our T20454I — so
  those hashes are not ours, but the fail-closed approach matches our install.ps1 gate. Has a `check_conflicts`
  that refuses when a connector ID is already taken, and `report_existing` that leaves unrelated apps alone.

**Coexistence with Supra Live: yes on disk/menu, watch DME contention.** Supra Live = Etch connector 243, weight
253, folder ID6FullSupraLive. iDriveDeck-Supra = connectors 229/231/234/238, weights 244–252, own folders. No
shared id/folder/weight; iDriveDeck's check_conflicts only guards its own ids and explicitly leaves Supra Live
alone — they install side by side as separate My Vehicle entries. The one caveat is runtime: both read the SAME
DME, so simultaneous polling → `NRC 21` busy/late (the exact scenario v0.7.33 hardened against, with Supra Live in
the dongle's role). Transport preference mitigates: iDriveDeck pins HSFZ gateway 160.48.199.16 while Supra Live is
MOST-first — different paths — but the MOST tunnel is a single resource, so if one holds MOST the other's MOST
fallback blocks (iDriveDeck avoids MOST entirely under NBT-AAD).

**`kchan438/supralink`: v0.1.0-beta.9 (our base) → HEAD `948d32e` (past the tag).** New work is ENET gateway
discovery + connection-failure resilience ("Search for gateway," recover stale ENET settings, recover from
rejected reads). Read-only dashboard, no new decode. Minor; parallels our own HSFZ auto-discovery.

**`jza80aaa/supra-live`: moved v0.8.6 → v0.8.7 R7 (`db85093`) — see the "REVISION 2026-12-29" note in the DoIP
section above; v0.8.7 REMOVED DoIP. Also a `mac-installer-preview` branch + `mac-v0.1.0-beta.1` tag.**

Active but not A90-diagnostics-relevant (noted, not dug): `LeongKY/HUD-Plus` v1.0.8→v1.1.0 (Android-Auto handoff
fix; added **G30** Windows profile — still F/G-series, not NBT-Evo/Supra, no HUDTerminal-ingress advance);
`bryanmishkin/supra-native-hud` →v2.2.0 (public 2.2 layouts, My Vehicle controls, recovery; ongoing PiP-vs-bitmap
cluster boundary tests); NBTFoundry `nf-gauges` v0.25.0 / `nf-diagnostics` v0.17.0 / `manager` v0.57.1 / `sdk`
v0.28.0 (number-keys workflow, 6 more translations, release plumbing — no decode/transport advance);
`st1ng/nbtevo-carplay-advanced` beta.19; MGD4096 apps v1.0.2. obdb DBCs and emulators unchanged-of-interest.

### CarPlay Advanced Installer + coexistence with Supra Live, 2026-12-31

Analyzed `bugfinderx/Carplay-advanced-installer` (Android APK 1.8.3, tag NBTEVO1, sha256 `fad294f2…22af`, decompiled with
jadx), the plugin it installs (`st1ng/nbtevo-carplay-advanced`, HEAD 9234ed9, installer 1.5.3, full source + AGENTS.md), its
ancestor/credit project NBT-AAD (`Sq00ky/Supra-iDrive6-Android-Auto`, c58e6b3), and Supra Live v0.8.6 and v0.8.7 R7 packages.

**How the Android app runs** (from the decompiled `dev.nbtevo.manager` classes):
- Binds two networks: car (USB-C ENET or BM3/MHD adapter Wi-Fi) and internet; car traffic never uses the internet link.
- **SSH enable is a remote diagnostic tunnel.** `SshUnlocker` opens TCP to the gateway on 6801 (HSFZ) and a WebSocket to
  `wss://pretzel.bavarian-aa.uk:8443` (the "Bavarian SSH Client", the service NBT-AAD's own install.md points users to), sends
  `ssh_enable`, then forwards **server-sent HSFZ diagnostic frames to the car** and **every car reply back to the server**, up to
  75 s. The only filter (`HsfzGuard`) requires HSFZ control 0x0001 and blocks one sequence, `31 01 FD EE 38`. No ECU/service
  allowlist. Not needed on our car: SSH is already enabled; running st1ng's `carplay-advanced.sh` from a computer needs no relay.
- SSH: JSch as root with password, TOFU host-key prompt, allows legacy ssh-rsa.
- Releases: GitHub API, primary `Ghackt/Carplay-advanced-installer` (NOT publicly reachable on 2026-12-31: anonymous
  ls-remote asks for credentials), secondary `st1ng/nbtevo-carplay-advanced`; asset sha256 checked against GitHub's published
  digest or a SHA256SUMS in the zip (integrity, not authorship). APK self-update is protected by Android's same-signing-key rule;
  the plugin payload (runs as root) has no signature. Offline fallback bundles st1ng installer **1.1.0** (current 1.5.3).
- Install: backs up to phone first, stages to `/fs/sda1/opt/carplay-advanced-upload`, runs st1ng's installer on the head unit
  with `--payload … --kind id5 --yes` and `--mode hud` (HMI hash unknown — the A90 case) or `--mode full --hmi <build>` (hash
  match: only five ID5 BMW/MINI builds). iDriveDeck packages: staged to `/fs/sda1/opt/carplay-advanced-idrivedeck`, `sh install.sh
  check`, then `install`; plugins to `/var/opt/hmi/data/ID5/Plugins`.
- Restart (`HeadUnitReset`): HSFZ to the head unit 0x63, read-only identity DIDs first, then exactly one UDS `11 01`.

**What the plugin does on an A90 (iDrive 6, J29 = Ethernet KOMBI):** HUD-only install. `libCarPlayMenu-hud.so` (Etch connector
201, Media/Radio menu, shown only with A4A coded); one guarded line in `/bin/start_screen.sh` (`[ -f boot.sh ] && ksh boot.sh >
/dev/null 2>&1`); a path-manager (`ln -sP`, forgotten at reboot) shadow of `/opt/conn/bin/carplay/mm-ipod` by a wrapper that
LD_PRELOADs `librghook-kombi.so`, which decodes the iPhone's iAP2 route guidance and sends it to **BMW.IC.Guidance, SOME/IP
service 0xB006, TCP 160.48.199.96:30502** — the KOMBI draws arrow, distance, street text and lanes in the cluster and HUD with its
own graphics. Stack ported from NBT-AAD (car-verified on J29 by NBT-AAD; the port itself tested only against a fake KOMBI). Yields
to BMW navigation by watching `sloginfo -w`. The HUD-only menu still opens a MOST DSI client but draws nothing on MOST in KOMBI mode.
st1ng warns some units (mostly G-series) lost FSC activation codes after install — back up FSC first.

**Supra Live footprint (v0.8.6 and v0.8.7 R7 both checked):** plugin `ID6FullSupraLive`, Etch connector 243, VehicleInformation
entry, own worker `supra-live-screen` with its own `LayerManagerControl` layer, MOST DSI (diag tunnel + controller) and HSFZ;
honors `/var/opt/hmi/data/ID5/GaugeDeck-install-lock`; no `start_screen.sh` line, no mm-ipod/Connectivity hooks, no KOMBI or
HUDTerminal. Needs REMOTE_HMI + A4A + A4A_REMOTE_APPS coded. Binary check: DoIP strings 9 in v0.8.6 → 0 in v0.8.7; HSFZ 9 → 21.

**Coexistence verdict (from files and code, not a car test):** no overlap in plugin folders, connectors (201 / 243, and ours
100/102/103), HMI entries, hooked processes, boot hooks or bus channel (KOMBI SOME/IP vs MOST tunnel + HSFZ). Coding needs are
compatible. Nobody has reported running both. Real conflict to avoid: NBT-AAD (Android Auto) + this plugin, which both drive KOMBI
0xB006. Don't run the two installers at once.

**Lessons for our project:**
1. **Bootloop guard** (`boot.sh`): `boot_pending` written each boot, deleted by the plugin after 60 s stable; 3 failed boots in a
   row → safe mode (no hooks), 3 more → manifest renamed `.disabled`. NBT-AAD has its own `boot_guard.hpp`. Our apps have no
   runtime guard — worth adopting.
2. **Install lock**: our `install.ps1` does not take `GaugeDeck-install-lock`; upstream iDriveDeck desktop installer, its USB
   updater and Supra Live all do (atomic `mkdir`, refuse if present, keep on failed rollback). Gap to close.
3. **KOMBI guidance (0xB006) as a cluster/HUD channel** on J29 with no firmware change — lead only for showing our own text; the
   factory owns the instance, only whitelisted methods are safe, and the HUD text field width is unmeasured.
4. **CDS properties car-verified on a Supra by NBT-AAD**: `driving.gear`, `driving.mode`, `driving.DSCActive`,
   `sensors.PDCStatus`, `vehicle.dayNightChangeOver` — candidate gear/drive-mode tiles with no diagnostic-gateway load.
5. Safe remote restart without SSH: identity-read then one `11 01` to 0x63 over HSFZ.
6. Wrapper hardening pattern: LD_PRELOAD wrapper falls back to the original binary from `/fs/sda0` if our file is missing;
   copies written `.tmp`, size-checked, renamed.
7. Head-unit facts: never stop `CONN_MOCCA` (watchdog reset ~1 min later); `/var` and `/opt/hmi/data` are path-manager links made
   after `/bin/start_screen.sh` — use `/fs/sda1/...` at boot; the A90's HMI data folder is named `ID5` despite ID6.

### HUD override — consolidated feasibility verdict (2026-12-31)

Three parallel research passes (supra-native-hud rendering path, HUD-Plus/HUDTerminal, G8X-vs-Supra +
the signing wall) plus a cross-check against this KB. This section is the decision; mechanism detail is
in the sections above and is not repeated.

**Verdict: a full custom-HUD takeover (arbitrary ~408×132 graphics replacing the stock HUD) is NOT
feasible on the A90 today. A bounded custom strip alongside factory content IS — proven on a 2026 Supra.**
The goal is reframed from "replace the HUD" to "how large a region can we lease on the factory HUD, and
can it hold a readable tach."

**Why full takeover is walled (two independent walls):**
1. *Firmware replacement is a confirmed dead end.* The cluster graphics app that rasterizes the HUD
   (`swfl_00005ffc`) is RSA-1536/SHA-256 signed, rooted in i.MX6 HAB (SRK hash fused in OTP); no private
   key is on the owner side. Corroborated by KeenLab's BMW work (root came from *unsigned* content + a
   sign-check bypass, never forged signatures). Can't swap in our own renderer. (Already in KB §i.MX6 HAB.)
2. *The content channels the signed firmware DOES accept cap out below full-screen.* supra-native-hud
   tried every full-area route on a real car and each failed: enlarging the B006 road-icon bitmap hits an
   8-bit width field (408→152 wrap) and over-height skip; PiP video reaches the cluster not the
   windshield; B00E list widgets show nothing; diagnostic routine A102 (ECU 0x60) lit the full HUD area
   but only with fixed factory test patterns; a true 408×132 dashboard rendered only in a *modified
   receiver in an emulator* (no loader on the stock car — that's wall #1 again).

**Why the G8X HUD differs (answers Henry's question):** not hardware — it's a different stack. G8X
(pre-LCI) = Head Unit High 3 / iDrive 7 (MGU) + DKombi4 cluster, running BMW's full M-HUD HMI (M View
tach, shift lights). A90 = NBT Evo / iDrive 6 (QNX 6.5) + DKombi2 cluster, running a **Toyota-skinned,
de-contented HMI**: its HUD state table is missing the routing states BMW ships (no nav KI/HUD switch, no
`PiPNaviHUD` consumer; ~2,736 states vs BMW "Mid" ~3,650), and it rejects the newer bitmap type 11 BMW
accepts (error 0x28). BMW built the HUD plumbing and left it out of the Toyota load. No one has enabled a
true M-HUD on an A90 (BDC2 incompatibility, stripped M software, cluster won't reflash — supramkv M-HUD
thread).

**Pathways, status, blocker:**
| Route | Touches signed fw? | Proven on a real Supra? | Blocker / ceiling |
|---|---|---|---|
| Replace cluster graphics app | yes | — | i.MX6 HAB signing wall. Dead end. |
| B006 nav "road-icon" bitmap (supra-native-hud) | no | **Yes — 230×36 RLE32, ships** | Receiver caps width at 8-bit; no free x/y/z; bounded strip only |
| Enlarge B006 icon to full area | no | no (emulator only) | 8-bit width wrap + over-height skip in the receiver |
| MOST HUDTerminal `0x82/00` (HUD-Plus) | no | **no — `0x82` absent in Supra survey** | Probably not present on A90; read-only `hudprobe` settles it |
| PiP video via B009 DisplaySink | no | pixels hit cluster, not windshield | Supra DisplaySink selection was always 1 (cluster), never 0 (HUD) |
| Diagnostic routine A102 (ECU 0x60) | no | lights full area, fixed patterns | Factory test patterns only; no arbitrary content |
| 408×132 custom dashboard | yes (modified receiver) | emulator only | Needs an unsigned receiver loader = wall #1 |

**What this means for Henry's goal:** the G8X-style full tach that replaces the stock HUD is not
reachable now. A compact tach/shift strip through the B006 channel is (supra-native-hud ships exactly
that, cable-free RPM via DSI/MOST provider 0x5000, shown alongside — never suppressing — factory speed
and warnings; it also mirrors into the cluster). If the on-car `hudprobe` check surprises us and `0x82`
IS present, HUDTerminal could give a larger near-full surface (~460×237 hypothesized) — the one path that
would get close to the full-HUD goal over a stock route.

**Caveats specific to Henry's car (not yet checked):** every "proven" result above is from a **2026**
Supra on receiver firmware **008** (`NBTevo_T24081I`). Henry's is a **2020** on **`NBTevo_T20454I`**,
receiver version unknown and likely older (a J29 package `004_000_003` exists). So the 230×36 size, the
A102 result, and the surface geometry may not transfer until his receiver identity is read. License: both
reference projects are noncommercial / no public grant — fine for Henry's personal car (he confirmed
noncommercial-licensed code is acceptable), not for redistribution.

**Ordered car-side tests (all read-only through step 4; deferred until Henry is at the car, engine
running for battery):**
1. Read receiver identity: ECU 0x60 UDS `22 F101`, compare SWFL `5ffb`–`5ffe` against the reference 8.0.0 — establishes whether the 008 findings transfer to his 2020 car.
2. Confirm `/etc/someip/services.conf` maps B006/B00E/B009 and a live connection to `160.48.199.96:30502` exists.
3. `hudprobe --observe` registry scan for `0x82/00` and `0x82/02` — decides the HUDTerminal question (never `--visual`).
4. Passive B009 capture while starting navigation with HUD on — a DisplaySink selection 0 would mean the receiver can route video to the HUD (every reference capture showed 1).
5. Only then, parked with guidance stopped: one bounded marker via the proven B006 path (built for his firmware), draw → verify → release → verify gone, with factory speed/nav/warnings confirmed intact.

Reference HEADs at this review: supra-native-hud v2.2.0 `90ae42b` (no change since 12-11); HUD-Plus
**v1.1.1 `62d6287`** (12-28, past the v1.1.0 we logged 12-29); NBT-AAD `hudprobe` is the read-only tool.

### Dyno-derived power curve + ideal shift point (from owner's bootmod3 logs, 2026-12-31)

Two BM3 WOT datalogs (gear-4 pulls, bootmod3_3.22.006), decoded from CSV export (the raw `.bm3log`
is AES-encrypted/account-bound and unreadable). Power computed from `(RAM) Torque at Clutch (Actual)[Nm]`
× RPM; averaged across both pulls in 250-rpm bins:

- Peak torque ~**753 Nm @ ~3,500 rpm**; peak power ~**553 whp-equivalent @ 6,250–6,500 rpm** (crank-side
  torque channel, so treat hp as relative, not a corrected wheel figure — matches his known ~525–530 whp).
- Power is **flat 6,000–6,750** (539→552→553→552→544 hp) then falls off: 7,000 ≈ 524, 7,250 ≈ 425 (fuel
  cut region), max WOT rpm seen 7,415.
- **Ideal upshift ≈ 6,900 rpm.** Hold-vs-shift crossover computed against ZF8HP ratios (4.714/3.143/2.106/
  1.667/1.285/1.000...): for 3→4 (×1.263), 4→5 (×1.297), 5→6 (×1.285), holding beats shifting all the way to
  ~6,900; only past 7,000 does the dropped-into gear win. No benefit to short-shifting this hybrid — the top
  end is flat. Fuel cut ~7,200.

Feeds the HUD Sport tach: amber 5,500 (Henry's choice, 2026-12-31; was 6,000), red 6,700, full-band shift flash 6,900, redline 7,200
(see [`hud-strip-design/`](hud-strip-design/)).

### Sport tach: renderer and sender (host-tested, 2026-12-31)

Nothing here has run on a car. Code: `native/src/common/hud_tach.{c,h}` (gate, picture, RLE32),
`hud_strip.{c,h}` (B006 drawing sequence), `native/src/workers/hud_tach_worker.c` (car data, connection,
time limit). `build.sh` deliberately does not build it, so no installer can pick it up.

- **Picture:** 24 segments of 7x32 px, then a 20x28 px gear label. Segments light every 300 rpm, except the first
  amber (5,500 instead of 5,400) and first red (6,700 instead of 6,600). From 6,900 the whole band flashes red at
  4 Hz, bright phase first, or stays solid with `--steady`. The gear stays white throughout.
- **Gate:** hidden unless drive mode reads 4 (Sport) within the last second and RPM is 0-7,500 and at most 500 ms
  old. Both time limits are design choices. An unknown gear shows `-` and does not hide the tach.
- **Inputs, all cable-free Gets on MOST `05.00`:** `CD0` RPM; `228` gear; `C73` drive mode, first of four bytes.
  Only RPM, and gear `03` in Park, have been seen on this car. The gear map (1 N, 2 R, 3 P, 4 D, 5-12 = gears
  1-8) is HUD-Plus's G30 map, and its F15 notes say `driving.gear` read 5 in D, S and M alike, so **a real gear
  number on this car is unproven**. `C73` has never been captured here, and its numbering is assumed to match
  `driving.mode`.
- **Drawing:** two picture slots, `0x01000008/09`. A new picture goes into the slot not on display, then the
  road list switches to it (upstream proved this flicker-free at about 4 updates a second). New pictures are
  limited to 4 a second; the shift flash keeps both phases uploaded and only switches, 8 messages a second. That
  switching rate is untested on any car.
- **Safety:** it never creates or disposes the factory session or touches a picture it did not upload, and starts
  nothing if either slot is occupied. A refused step is cleaned up. After a missing or wrong reply it sends nothing
  more and exits 3, because the cluster's state is unknown.
- **Limits:** it cannot detect factory navigation or yield to it. It therefore requires `--guidance-stopped`, runs 30 s
  at most, and is for parked use only. A resident version needs upstream-style yielding first.
- **Missing input:** five supporting messages (names in `hud_strip.h`) are only known from a factory guidance capture.
  They must come from this car, in a private `hud-profile*.txt` (git-ignored). Without a valid one it will not draw.
  IDs and handle 200 are the 2026 Supra's (receiver 008), unconfirmed here.
- **First car step, read-only:** `hud-tach --inputs --seconds 30` prints RPM, raw gear and raw mode and never
  contacts the cluster. Parked, it settles `C73` (Comfort, Sport, Comfort) and P/R/N/D.
- **Encoding:** written from the documented format, no upstream code included. Byte-identical to supra-native-hud's
  `ric_rle32.py` (`90ae42b`) for ten frames, with and without the red/blue swap; the largest was 8,320 bytes.
- **Checks:** `make -C native test` runs `test-hud-tach` and `test_hud_strip.py` (a strict fake cluster). Compiled and
  linked with qcc 4.4.2 for ARM. Two WSL traps: the 32-bit QNX compiler cannot read `/mnt/c` ("Value too large for
  defined data type"), so build from a copy on WSL's own disk; and GCC's address sanitizer hangs at random here even on
  an empty program, so run it under `setarch x86_64 -R`.
