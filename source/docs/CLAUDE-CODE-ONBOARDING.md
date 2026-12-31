# Claude Code onboarding — A90 Supra iDrive 6 project

Read this first. It is the map of the whole project: what it is, every module and the
code behind it, the key decisions, how to rebuild the apps for the head unit, and what's
left. It is an index — the deep detail lives in the docs linked below, above all the single
knowledge base [`A90-NBTEVO.md`](A90-NBTEVO.md). When you learn something new, fold it into
that KB (see "Ground rules").

## What this is

Owner: Henry, a 2020 Toyota GR Supra (A90), heavily modified, tracked. The car's head unit is
a **BMW NBT Evo (iDrive 6 / "ID5" data paths), QNX 6.5 ARM32**. The project builds **custom
native QNX apps** that run on that head unit and show live engine/vehicle data read off the
car's own buses — gauges, fault-code tools, tune menus, and (the current frontier) a custom
head-up display. Purely personal and noncommercial; noncommercial-licensed references are fine.

Owner's car specifics: firmware **`NBTevo_T20454I`** (an unlisted framework/firmware pair — its
framework hashes don't match the prebuilt ID6 packages, which target a different build/gateway;
the reference dashboard build is `NBTevo_N18032I` at 1280×480). Diagnostic gateway on the car:
`169.254.21.3` default, but his answers HSFZ at `169.254.34.18:6801`. He keeps the engine running
for the whole car session (battery can't take long key-on). He drives with a Zestek OBD dongle
(wheel + shift lights) which causes diagnostic-gateway contention; it can be unplugged if needed.
He wants to avoid tapping CAN wiring directly.

## The modules (what runs on the head unit)

Native QNX workers live in [`../native/src/workers/`](../native/src/workers/); each app is an
Etch "connector" plugin in `/var/opt/hmi/data/ID5/Plugins` on the car. Connector IDs must stay
unique (install conflicts otherwise):

- **BoostDeck** (gauges) — the core live-data gauge app. Reads 9 DME/EGS DIDs over the MOST
  diagnostic tunnel (HSFZ fallback). Collector DIDs and scalings are in `gauge_core.c` /
  `boost_signals.def`; cross-checked against SupraLink's B58 catalog (all nine confirmed).
- **EngineCodes** — reads and clears fault codes. **Open bug:** functional clear fails with
  **NRC 0x22 ("conditions not correct")** even engine-off. The all-module-fallback build is fork
  commit `6fb1964`. Next car session must test, one variable at a time, which route the clear
  goes out on (MOST tunnel where the DME sees head unit `0x63`, vs Ethernet/HSFZ as tester `0xF4`)
  and DME-only (physical) vs all-module (functional `0xDF`); record the route each time.
- **MhdMaps / Bootmod3Suite** — tune-map menus (MHD+ vs BM3; install only the chosen one).
  ExhaustFlap is under MHD+ Options. MG Flasher = connector 116, HybridDeck = 117.
- **ShiftDeck**, **WarmDeck**, **LaunchDeck** (connector 120, read-only OBD speed), **xDrive
  Control** (experimental — DSC mode changes; strict Park/zero-speed/engine-state gating).
- **doip_probe** ([`doip_probe_worker.c`](../native/src/workers/doip_probe_worker.c)) — a parked,
  read-only DoIP discovery + latency probe built this cycle (see Transports).

### BoostDeck → Supra Live (decision)
`jza80aaa/supra-live` (v0.8.7) is a polished third-party NBT Evo gauge app, judged the best
reference found. **Decision:** Supra Live can take over the **center-screen gauge** role from
BoostDeck (connector 243 vs our 100/102/103 — no clash; it also reduces DME polling, easing Zestek
contention). **EngineCodes stays** (Supra Live is read-only, can't clear codes). **BM3 stays**
(it's the tune; banned from MHD). Supra Live is closed-source except its MOST/DSI read path
(MPL-2.0); you can't add a DID to it. The **HUD remains our own project.**

## Transports / diagnostics (`../native/src/common/diag_link.{c,h}`)

`diag_link` abstracts the diagnostic transport: `enum { DIAG_AUTO, DIAG_HSFZ, DIAG_MOST, DIAG_DOIP }`.
- **HSFZ** — BMW proprietary, TCP 6801, tester source `0xF4`, via the ZGW gateway (external/OBD path).
- **MOST tunnel** — RoutineControl `0x31` routine `0x0F0B`, DME source byte `0x63` (internal path the
  collector uses). `DIAG_AUTO` fails over HSFZ↔MOST.
- **DIAG_DOIP** (ISO 13400, TCP 13400) — added this cycle, **off by default**, NOT in AUTO.
  `diag_doip_connect` (connect + routing activation) + `diag_doip_exchange`. **Status: demoted.**
  Supra Live v0.8.6 had DoIP and benchmarked it; **v0.8.7 removed DoIP entirely** (binary-confirmed:
  DoIP strings 9→0, HSFZ 9→21). So DoIP is unproven on this car and abandoned by the one app that
  shipped it. The parked `doip-probe` is the decider before any further DoIP work. Logical-address
  config defaults are guesses marked "fill from capture". See the DoIP sections in `A90-NBTEVO.md`.

## HUD + cluster (current frontier — see the verdict in `A90-NBTEVO.md`)

**Full HUD takeover is NOT feasible on the A90.** Two walls: (1) the cluster graphics app that
rasterizes the HUD (`swfl_00005ffc`) is RSA-1536/SHA-256 signed, i.MX6-HAB rooted — can't be
replaced; (2) the content channels the signed firmware accepts cap below full-screen (every
full-area route failed on a real car or works only in a modified-receiver emulator). **Why the
Supra differs from a G8X:** the G8X runs a newer head unit (HU-H3/iDrive7) + DKombi4 with BMW's
full M-HUD HMI; the A90 runs a Toyota-skinned, de-contented NBT-Evo/ID6 + DKombi2 whose HUD state
table is missing the routing BMW ships.

**What IS proven** (by `bryanmishkin/supra-native-hud`, on a 2026 Supra): a **bounded 230×36 strip**
pushed into the factory nav "road-icon" resource over **SOME/IP `0xB006`** (cluster
`160.48.199.96:30502`, `vlan73`), RLE32, **alpha must be 255** (no transparency; black projects no
light = invisible on the HUD), on-car buffer is BGRA (red/blue swap). RPM cable-free via factory
EngineSpeed2 (DSI/MOST Vehicle `05/00` fn `0x0cd0` provider `0x5000`, raw÷4). The MOST HUDTerminal
`0x82/00` route (HUD-Plus, could give a bigger ~460×237 surface) appears **absent** on the Supra —
settle it with the read-only `hudprobe --observe` scan.

**Our HUD design (this cycle):** a Sport-mode-only full-width RPM tach, white → amber → red, full-band
flash at the shift point. From the owner's bootmod3 logs the tuned B58 makes **~553 whp, flat 6250–6750,
ideal upshift ~6,900 rpm, fuel cut ~7,200** → tach: amber from ~6,000, red from ~6,700, shift flash
~6,900, redline 7,200. Design files: [`hud-strip-design/`](hud-strip-design/) (DESIGN.md + SVG mockups).

## How to rebuild the apps for the head unit

Full detail in [`BUILD.md`](BUILD.md), [`PORTING.md`](PORTING.md), [`SIGNALS.md`](SIGNALS.md),
[`RELEASE-BUILD.md`](RELEASE-BUILD.md). Summary:

**Host tests (no car, no QNX, no BMW files needed) — always run these:**
```sh
cd source
make -C native test
python3 tools/test_probe_signals.py
```

**Native payload (needs a licensed QNX SDP 6.5 Linux x86 toolchain + ARM GCC 4.4.2,
`qcc -V4.4.2,gcc_ntoarmv7le`):** the owner builds in WSL2 on his Windows laptop — QNX at
`/opt/qnx650`, project at `/mnt/c/Users/Henry/Documents/ID6_apps_prerelease`. Set `QNX_HOST`,
`QNX_TARGET`, `QNX_CONFIGURATION` if paths differ from `native/build.sh`. The link needs the car's
own framework libraries as inputs:
```sh
mkdir -p native/frameworks
ssh root@HEAD_IP 'cat /opt/hmi/ID5/lib/libAppFramework.A.so'  > native/frameworks/libAppFramework.A.so
ssh root@HEAD_IP 'cat /opt/hmi/ID5/lib/libCoreFramework.A.so' > native/frameworks/libCoreFramework.A.so
shasum -a 256 native/frameworks/*.so   # must match the approved pair (AgentReadMe.md / COMPATIBILITY.md)
```
Then build (`native/build.sh` / `make -C native`) and regenerate RHMI resources (Python + Pillow).
On **split-node units** (`uname -a` = `hu-jacinto`) `/opt/hmi/ID5/lib` is empty on the SSH node —
read libraries over Qnet at `/net/hu-omap/fs/sda0/...` and run OMAP commands with `on -f hu-omap`
(see PORTING.md#split-node-units).

**Deploy:** the portable installer is in [`../../installer/`](../../installer/) (`install.ps1` —
auto-detects ENET, SSH, split-node; **framework-compatibility gate fail-closes** on firmware/
resolution/hash mismatch to prevent the iDriveDeck #153 bootloop; backup/verify/restart/revert).
Stage complete app folders outside `Plugins`, upload over confirmed SSH, chmod +x the workers,
read back and compare bytes, then move into `Plugins`. Never add a second copy of an app. Owner
restarts iDrive by holding the volume knob until the screen goes dark.

## Ground rules (carry these — they are the owner's standing preferences)

- **No car-side action** (install, test, restart, probe, ECU/drivetrain command) until the owner
  says he is physically at the car. Design/build/host-test freely; keep live checks parked and bounded.
- **`A90-NBTEVO.md` is the single source of truth.** Every finding goes in; anything it contradicts
  gets fixed or folded in — no stale or duplicate info, no second A90 doc (`A90-SUPRA.md` on another
  branch is the duplicate this rule exists to prevent).
- **The fork is public** (`Hyuria/a90_supra_id6`, branches `main` + `a90-v0720`). Keep VINs,
  credentials, personal captures, proprietary framework binaries, and generated native outputs OUT
  of commits. BMW/Toyota-derived data stays private.
- Work style: precise and sourced; one variable at a time; don't present inferences as facts; big
  comprehensive steps over many small probes.
- Solo with Claude now — the old Codex/AGENT-LOG coordination is retired; the device-side
  `AGENT-LOG.md` is just a historical log.

## Where things stand / what's left

- **HUD strip:** design done, numbers locked to the dyno (shift ~6,900 / redline 7,200). Left: build
  the RLE32 230×36 Sport-tach renderer driven by RPM provider `0x5000`, gated to Sport mode.
- **Car session (read-only first):** read receiver identity (ECU `0x60` UDS `22 F101`, compare SWFL
  `5ffb`–`5ffe`); confirm `services.conf` maps B006/B00E/B009 + live `:30502`; `hudprobe --observe`
  scan for `0x82/00`+`0x82/02`; passive B009 capture during nav (DisplaySink selection 0 vs 1); then
  a bounded B006 marker draw/verify/release. Also: the EngineCodes NRC 0x22 route test; run `doip-probe`.
- **DID batching** (deferred): model on mdeck-gauges `did_data_len()` + `parse_multi_did()` + NRC downgrade.
- **Reference clones** used this cycle (read-only, container): supra-native-hud, HUD-Plus, NBT-AAD,
  supra-live, CarPlay-advanced-installer — all analyzed in `A90-NBTEVO.md`.
