# The ID6 / NBT Evo modding landscape — mechanisms, project by project

Survey date **2026-11-27**. Scope: every project that runs on, or reads data out of, a BMW
**NBT Evo (ID5/ID6)** head unit, plus its near neighbours (NBT, CIC, EntryNav2, MGU/ID7) kept
strictly separate. The question each section answers is *what interface does it call, on what
bus, and what does it get back* — not what it looks like.

**Generation discipline.** ID5/ID6 = NBT Evo, TI OMAP5 + Jacinto, **QNX 6.5**, HMI
`HmiMain3D`, plugin framework `bmw::PluginApp` in `libAppFramework.A.so`, infotainment bus
**MOST** reached through **DSI** (`DSYSMOSTServer`). MGU (ID7/ID8) is a **different machine**:
Intel Atom, Node.js app platform, **SOME/IP** signals, no MOST. EntryNav2 ("EntryEvo") is a
**third** machine: ARM **Linux** (armhf), ID6-style HMI, same `PluginApp`-shaped plugin folder
but `/opt/hmi/data/ro/Plugins` and iptables instead of QNX `pf`. CIC is a fourth: SuperH SH4,
QNX 6.3.2. Nothing in an MGU or CIC section transfers to our car.

Epistemic labels: **CONFIRMED** = read out of code or a firmware binary, or measured on a car
by that project; **CLAIM** = the project's README says so without evidence in-tree;
**INFERENCE:** = my reading, with the measurement that would settle it.

---

## 0. Summary answers

### Q1 — Has any project on this generation obtained live engine data beyond coolant and oil temperature, and by what means?

**Yes — but only ever through UDS to the DME, never through a head-unit-internal data service.**

Three families of projects get boost, lambda/AFR, intake air temperature, rail pressure, oil
pressure, ignition timing, gearbox temperature and ethanol. All three do it with **UDS service
`0x22` (and OBD `0x01`) to DME `0x12`**, transported either over **HSFZ TCP 6801 to the central
gateway** or over the head unit's **MOST Diagnosis tunnel (FBlock `0x06`)**:

* `inotbarnacle/iDriveDeck` (= `ID6_apps_prerelease`, our upstream) — ID6 NBT Evo, §1.
* `CallMeLewis/EntryNav-Apps` — EntryNav2 Linux port of the same code, §2.
* `FreZZZeR/nbtevo-id6-apps` — ID6 prototype, UDS plus dynamic DIDs `2C 01/02/03` for a DDE
  that refuses a direct `22`, §3.

**Nothing else comes close.** Every project that uses a head-unit-internal interface —
CDS, MOST status messages, DSI — tops out at the same small set:

| Value | Reachable without the DME? | Interface |
| --- | --- | --- |
| engine speed | yes | CDS `engine.RPMSpeed`; MOST `05.00` fkt `0xCD0` `EngineSpeed2` |
| coolant + oil temperature | yes | CDS `engine.temperature`; MOST `05.00` `0xCB8` / `0xCE8` |
| crankshaft torque (Nm) | yes | CDS `engine.torque`; MOST `05.00` `0xCD1` `ActualValueTorque2` |
| power/torque as % of full scale | yes | MOST `05.00` `0xC7B` + scaling in `0xC7A` — **this is what iDrive's own Sport Displays use**, §13 |
| injection volume | probably | MOST `05.00` `0xCC3` `InjectionVolume` — name only, format unknown |
| accelerator, clutch, brake, gear, speed, g, yaw, steering | yes | CDS `driving.*`; MOST `05.00` |
| **intake air temp, MAP/boost, lambda, oil pressure, rail pressure, ATF temp, ethanol %, ignition timing, fuel trims, cat temp, barometric pressure, MAF** | **no** | **none exists** — see §13 for the exhaustive catalogue search |

That last row is a **hard negative result, not an absence of searching**: NBTFoundry generated
a complete catalogue of **2148 MOST functions across 80 FBlock classes** from `HmiMain3D`'s own
symbols on firmware `NBTevo_Y21432J`, and a complete catalogue of **258 CDS property names**
from `libhmiremoting.so`. A case-insensitive sweep of both for `pressure|temperat|air|lambda|
baro|altitud|oxygen|sensor|boost|intake|rail|ethanol|ignition|maf|manifold` returns only tyre
pressure/temperature, engine + oil temperature, target tyre pressure, cabin in/out temperature,
hybrid battery temperature, and A/C evaporator temperature. The CDS `engine.*` namespace has
exactly **8** names. So the MISSING list in our brief is not missing because we have not found
the right property name — **those signals never enter the head unit at all**. They exist only
in the DME, and only UDS gets them out.

### Q2 — Is there any interface in use by these projects that we are not using at all?

Four, in descending order of value to us:

1. **MOST Vehicle FBlock `0x05` Status/`Get` on the engine-domain function IDs.** We call ring
   functions already (`05.00/C09` tyre temps, `52.00/440` GPS) and our own `ring_map.json`
   records **113 functions advertised on `05.00`** with the Zestek dongle fitted. But we are not
   touching `0xC7A`/`0xC7B` (the **exact pair iDrive's own power/torque needles subscribe to** —
   byte-traced, §13), `0xCD0` `EngineSpeed2`, `0xCD1` `ActualValueTorque2`, `0xCB8`
   `EngineTemperature`, `0xCE8` `OilTemperature`, `0xCC3` `InjectionVolume`, `0xC77`
   `WheelTorque`, `0x22E`/`0x22F` `OilDipstick`, `0x500`/`0x622`/`0x623`/`0x624` accel+yaw, or
   `0x50B`/`0x628` road gradient. This is the single highest-value gap: it is **dongle-immune**
   (our own `RING_DECODES.md` measured the ring unaffected by the dongle while UDS went to
   0/200) and it is the only non-UDS source of power/torque.
2. **MOST *Notification* (`Set`, function `0x001`) to get pushed Status messages instead of
   polling `Get`.** Our ring reads cost ~370 ms each, capping a ring-fed tile at ~2.7 reads/s
   total. NBT-AAD and NBTFoundry both *subscribe* instead: register as a MOST client, send a
   Notification `Set` naming the functions, and receive unsolicited Status messages (NBT-AAD
   sees new `CarSpeed2` readings ~500 ms apart, copies ~1 ms apart). The wire format is
   documented byte-for-byte in §13 — one control byte, big-endian u16 device address, then an
   uncounted stream of big-endian u16 function IDs, **capped at 8 bytes = four IDs per message**,
   so larger subscriptions split into batches of four. Our own `RING_DECODES.md` already recorded the corollary from the other side: **ring passive listen with no subscribe gave 0 reports in 15 s**, which matches NBTFoundry's finding that `sys/bin/most` routing is not unconditional delivery to every client — without a Notification `Set` nothing arrives.
3. **The framework's `addHandlerWithMap(state, event, Delegate<bool, const Map<unsigned,Variant>&>)`
   state-event path** (§12). On-car verified: `event 11` + map key `23` = your state became
   visible, `event 1` + key `4` = it gained focus. Our apps infer "page is open" from their own
   lifecycle; this is the framework telling us directly, which matters for the "reads only while
   open" behaviour in BoostDeck/WarmDeck.
4. **`cdsGetPropertyAsync` with a non-zero interval limit.** The `unsigned` argument in
   `cdsAddPropertyChangedEventHandler(name, N, delegate)` is a **debounce interval in ms**, not
   an ident: `0` means every change is delivered. Every project we surveyed passes `0`.
   ID6-Extended-HUD measured that an interval of `50` yields an `engine.RPMSpeed` update about
   every **100 ms** on an F34 340i. Our brief says 199 of 266 names reported available but only
   3 payloads ever read — the obvious suspect is subscription plumbing, not property absence,
   and §12 has the exact call path through four layers to compare against.

**Interfaces we can stop chasing** (documented dead ends, §14): `api.startJSApp`; the BMW Apps
Etch/BCL remoting server on `127.0.0.1:4004`; `/pps`; the native Sport Display *screens*;
`/dev/shmem` as a car-data source.

---

## 1. inotbarnacle/iDriveDeck — formerly `ID6_apps_prerelease` (our upstream)

* **Repo** <https://github.com/inotbarnacle/ID6_apps_prerelease> (now titled *iDriveDeck*).
  Live, very active, v0.7.18 installer. MIT.
* **Head units** NBT Evo **ID6** (QNX) and **EntryNav2** (early beta). Not MGU.
* **What it is** A suite of `PluginApp` plugins under *My Vehicle*: BoostDeck (9 gauges),
  ShiftDeck, WarmDeck, LaunchDeck, HybridDeck, Engine Fault Codes, Road Jet, BEAMer, MHD+
  Suite, Bootmod3 Suite, MG Flasher, xDrive Control.
* **Mechanism — the whole point.** The plugin is only a UI shell; a separate **collector
  worker process** speaks diagnostics and ships decoded frames to the plugin over
  **loopback UDP**, so `HmiMain3D` never blocks. Transport is **HSFZ TCP 6801 → central
  gateway `169.254.21.3`, tester `0xF4`, UDS `22`/OBD `01` to DME `0x12`**, with automatic
  fallback to the **MOST Diagnosis tunnel**: `DSYSMOSTServer`, FBlock `0x06`, instance `0xF0`,
  function `0x050`, RoutineControl `31 01` routine `0x0F0B`, diagnostic source `0x63`, after
  registering target key `0x06F0`. Requests ≤16 bytes, replies ≤512 bytes. Workers serialise
  through a loopback lock on UDP `127.0.0.1:42861`. CONFIRMED in `source/docs/MOST.md`.
* **Engine data obtained** The full MISSING list, from the DME: boost (`4205` abs ÷128 kPa
  minus `4201` ambient ÷256 kPa), AFR/lambda (`5889`, λ = raw×16÷65535), intake air (`580F`,
  ×0.75−48 °C), gearbox (`4650` on the A90 / `DA12` on the EGS elsewhere), rail pressure
  (`56D7` ÷50 bar), oil pressure (`586F` ÷1000 bar), coolant (`4300` ÷10 −273.15 °C), oil temp
  (`4402` on the A90; OBD `01 5C` elsewhere), ignition timing (`4A49` — `FFFF` on the A90),
  Active Ethanol, plus standard OBD PIDs including spark advance `0E`, fuel trims `06`–`09`,
  commanded lambda `44`, cat temp `3C`, MAP `0B`, MAF `10`, baro `33`.
  CONFIRMED on cars by owner issue reports (#66, #79, #89, #102, #108, #111, #118, #122).
* **CDS** Present but marginal: the plugins override `invokeCDSUpdate` (vtable slot 30) and
  call `cdsIsPropertyAvailable` / `cdsGetPropertyAsync`, and our fork's own probe found 199 of
  266 names reported available with only 3 payloads delivered.
* **Install** Files into `/opt/hmi/ID5/data/ro/Plugins/<Name>/` (or
  `/var/opt/hmi/data/ID5/Plugins` on split-node cars) over SSH/ENET; nothing OEM is patched;
  manifest connector `Etch` ids 100/102/103/104; iDrive restart. Desktop installer for
  macOS/Windows. Gateway address overridable in `/var/opt/hmi/data/ID5/gateway-ip.txt`.
* **Knowledge** `source/docs/COMPATIBILITY.md` (framework-library comparison across ten builds
  M17345I→Y24073J), `MOST.md`, `SIGNALS.md`, `A90.md`, `PORTING.md`, and a large issue tracker
  that is the best per-car evidence base in the whole landscape.
* **Forks** `FreZZZeR/ID6_apps_prerelease` (N57 diesel), `kdublam/ID6_apps_kdub`,
  `wujiaming109/id6-dashboard-nbtpkg` (repackaging, §9). Our tree is a fork of this.

## 2. CallMeLewis/EntryNav-Apps

* **Repo** <https://github.com/CallMeLewis/EntryNav-Apps>. Live, MIT, CI green.
* **Head unit** **EntryNav2 only** — the ID6 unit with a 1280×480 screen and CarPlay over
  Wi-Fi, **ARM Linux armhf**. The README explicitly says: on an NBT Evo use the originals.
* **What it is** A port of iDriveDeck's five core apps (BoostDeck, ShiftDeck, Bootmod3 Suite,
  MHD+ Suite, Engine Fault Codes) as separate plugins under *My Vehicle*.
* **Mechanism** Identical in kind to §1 — a collector process doing **UDS `22` to the DME over
  HSFZ TCP 6801**, found by **UDP 6811 vehicle identification**. The DID table is in
  `src/gauge_core.c:25-39`: `0x4201` ambient kPa ÷256, `0x4205` absolute kPa ÷128, `0x5889`
  lambda ×16÷65535, `0x4a49` ignition timing signed ÷10, `0x580f` IAT ×0.75−48, `0xda12` ATF
  raw−48, `0x56d7` rail ÷50 bar, `0x586f` oil ÷1000 bar, `0x4300` coolant ÷10−273.15.
  Eight readings refreshed about every **35 ms** while the page is open.
* **Notable mechanism detail we should read closely** It installs its own **firewall rule file**
  into `/etc/firewall/` so the plugin can reach the gateway at all
  (`install/firewall.rules`): BMW's iptables policy is `DROP` on OUTPUT/INPUT, and the plugin
  opens TCP 6801 out, UDP 6811 out and UDP sport 6811 in on `vbr0`, the car-side Ethernet.
  The NBT Evo equivalent on our car is `/etc/pf_OBD_dwc0.conf` (§13), where TCP 6801/6811 pass
  both ways but **UDP 6811 does not**, so UDP gateway discovery is blocked on QNX.
  INFERENCE: this is why gateway *search* behaves differently on ID6 than on EntryNav2; it
  would be settled by a `pfctl -sr` dump on the car.
* **Install** `tar` to `/tmp`, `setup.sh check` (reads nothing), `setup.sh install`, into
  `/opt/hmi/data/ro/Plugins/<Name>`; `setup.sh gateway|status|tidy|uninstall`. Companion
  Android app *Flare Drive* 2.2.0+ does it wirelessly. It refuses to install if the system
  partition is already writable or if anything in the way was not installed by it.

## 3. FreZZZeR/nbtevo-id6-apps (+ nbtevo-diag, evocode)

* **Repos** <https://github.com/FreZZZeR/nbtevo-id6-apps>,
  <https://github.com/FreZZZeR/nbtevo-diag>, <https://github.com/FreZZZeR/evocode>.
  **Superseded** — the README states development has moved to a fork of `ID6_apps_prerelease`;
  retained as prototype and reference. Apache-2.0.
* **Head unit** NBT Evo **ID6** QNX. Target build was "Stage D" and never shipped: the logic is
  host-tested only, with no installable `.so`.
* **Mechanism** Host layer (Python) owns a **signal catalogue** and **code-generates the C DID
  table**, so the two cannot drift. On-car layer is the same split as §1: an HMI plugin plus a
  **collector process** that speaks HSFZ/UDS and ships frames over **loopback UDP**.
* **The one mechanism here that nobody else documents:** for ECUs that refuse a direct `22` on
  a live value — the N57 DDE answers NRC `0x31` — it reads through the **dynamically defined
  DID** that ISTA uses: `2C 03` clear, `2C 01 F303 <src> position=1 size=width` define,
  then `22 F303` read (`native/src/uds.h:30-33`, `#define ND_DYN_DID 0xF303`). CONFIRMED as
  code; the car step is Stage C. **Relevant to us as a negative:** our `A90.md` records that
  this gateway **refuses `2C` and `23` outright**, so the trick is not available on the A90
  through the path we use.
* **Also documents** `IDEmu` as a test tier (§11) including the exact validated shim profiles,
  and the absence of a native HSFZ endpoint on port 6801 in the emulator.
* **Companion tools** `nbtevo-diag` (discover + validate DIDs over ENET), `evocode`
  (clean-room coding `BMWSigVerify`, FSC owner-CA activations, `OPT_DEBUG` root over
  ENET/HSFZ). `TheoneLT83/EvoTools` is the same description under another owner.

## 4. an95ew/ID6-Extended-HUD

* **Repo** <https://github.com/an95ew/ID6-Extended-HUD>. Live, release 0.0.1 (2026-11-20). MIT,
  built on `ID6_apps_prerelease` foundations (credits inotbarnacle explicitly).
* **Head unit** NBT Evo **ID6**, tested on an F34 340i (B58) firmware `NBTevo_X20511I`,
  split-node (`hu-jacinto` SSH / `hu-omap` HMI) — our exact topology.
* **What it is** `My Vehicle → ExtendedHUD`: an M-style sequential rev bar and a speed-camera
  warning drawn **on the factory windscreen HUD** of 6WB cars.
* **Mechanism — two interfaces, and one of them is an output bus nobody else uses.**
  * **Car data in: CDS, via the plugin, with a real interval limit.** `native/plugin/cds.txt`
    is the live subscription list: `engine.RPMSpeed rpm 50`, `driving.gear gear 50`,
    `driving.mode mode 200`, `navigation.GPSPosition gps 500`,
    `navigation.GPSExtendedInfo heading 500`. The file's own comment records the measured
    result: *"Interval 50 gave an update every ~100 ms."* The plugin also overrides
    `invokeCDSUpdate` (documented in-tree as **vtable slot 30**) to log values that arrive
    there rather than at the delegates. Gear is taken **strictly** from CDS `driving.gear` and
    never estimated from RPM and speed; `driving.mode` selects Sport/Sport+.
  * **Graphics out: MOST FBlock `0x82` `HUD_Terminal`, instance `02`.** Instance `00` drives
    the cluster navigation display, instance `02` the windscreen HUD. Calls use **OpType `6`
    (`StartResultAck`)** with the target handle as the leading `uint16`; the unit answers
    OpType `D` (`ResultAck`). Handles on `82/02`: `31`/`32` (`0x1F`/`0x20`) a double-buffered
    120×72 canvas right of the factory speed readout; `23` (`0x17`) a 250×116 navigation
    container needing `SetVisibility(0x17,1)` first; `26`/`27` Latin and Cyrillic factory-font
    text areas. Each frame is `ImageRemoveAllItems` on the back buffer, set fill palette index,
    submit polygons, `SetVisibility` + `SwitchVisibility`. Colours are 1-byte palette indices
    (2/4/6 white, 3 dim grey, 5/8/11 orange). Replies take ~250 ms regardless of in-flight
    window, so the worker **pipelines** frames into the alternate buffer: measured
    `window 3 → 828 ms`, `8 → 378 ms`, `16 → 285 ms`, `pipelined 32 → 161 ms` ≈ **6 fps**.
    Visibility and pen state persist in the terminal until HUD/KOMBI sleeps. **Two concurrent
    HUDTerminal senders freeze the HUD**, so it refuses to start if `HudTest` is present.
  * **Fallback: UDS.** `shift-deck-qnx` is read-only, OBD service `01` only (`01 0C` RPM,
    `01 0D` speed) to DME `0x12` over HSFZ **or the same MOST `06/F0` tunnel**, ~260 ms per
    request, used automatically when CDS is idle. Frames older than 2 s are not rendered.
* **Engine data beyond coolant/oil** No. RPM, gear and mode only — all of it CDS or OBD `01`.
* **Install** Standalone `ExtendedHUD/` bundle with `SHA256SUMS` into the Plugins folder;
  manifest connector `Etch` id **121**; nothing OEM patched. Hash-readback install, rollback by
  rename. An `abi_check.py` verifies every `bmw::` symbol resolves against *your* car's
  `libAppFramework.A.so` + `libCoreFramework.A.so` before install.
* **Knowledge** `docs/EXTENDEDHUD.md` is the authoritative public write-up of the HUDTerminal
  interface; `docs/HUD-DESIGN.md`, `docs/MOST.md`, `docs/BUILD.md`.
* **Known limitation worth noting** CarPlay turn-by-turn on the HUD is blocked because the iAP2
  driver `mm-ipod` does not request route guidance from iOS, and hooking it means changes
  outside the plugin directory.

## 5. Sq00ky/Supra-iDrive6-Android-Auto — "NBT-AAD" (by nanaisu)

* **Repo** <https://github.com/Sq00ky/Supra-iDrive6-Android-Auto>. Very live; the most-reverse-
  engineered project on this generation and the source of most public ID6 facts.
* **Head units** NBT Evo **ID5/ID6** QNX, BMW / MINI / **Toyota Supra**. Not MGU.
* **What it is** Native wired and wireless Android Auto on the iDrive screen, with its own
  plugin (`NbtAad`) plus a daemon (`/opt/aa/nbt-aad`).
* **Mechanism — four interfaces, and this is the project to copy from.**
  1. **CDS through `PluginApp`, from the HMI process.** `rhmiapp/nbt_aad_app.cpp` subscribes
     with `cdsAddPropertyChangedEventHandler(prop, 0, delegate)` to: `driving.gear` (:220),
     `sensors.PDCStatus` (:224), `vehicle.dayNightChangeOver` (:228), **both**
     `driving.mode` *and* `driving.mode35up` (:356 — it registers both because only the one
     the car's variant coding uses ever reports; `mode35up` is the one NBTFoundry records as
     **car-verified on a Supra**), `hmi.graphicalContext` (:461), `driving.DSCActive` (:465),
     `communication.callStatus0`/`1` (:708). Mechanism detail: the subscriptions are made from
     a **`bmw::Runnable` posted 1500 ms after `onInit`** — it copies `bmw::Runnable`'s vtable
     via `dlsym(RTLD_DEFAULT, "_ZTVN3bmw8RunnableE")`, swaps in its own `run`, and calls
     `app->post(runnable, 1500)`, "like SecurityMenu does". CDS handlers are keyed by property
     name.
  2. **MOST status messages via its own DSI client** (`src/dsi_client.cpp`, `src/most/`),
     observe-only, with a route table: Vehicle FBlock `0x05` instance `0x00`, OpType Status
     (`0xC`) — `kCarSpeedFkt = 0x621`, `kDrivingConditionFkt = 0x626`, `kVehicleGearFkt = 0x228`,
     `kParkingBrakeFkt = 0xCB5` (`src/car/vehicle.hpp:30-31`), with decoded enums: gear raw 1
     neutral / 2 reverse / 3 park / 4–14 drive; parking brake 1 released / 2 on; `CarSpeed2`
     `0xFFFF` invalid; condition 1 forward / 2 reverse. Controller FBlock `0xE5` any instance,
     steering wheel MFL `0x15` instance `0x02` (`0x401` volume, `0x512` PTT, `0xC01` centre
     console), AudioMaster `0x20` instance `00` function `0xC08` 5-byte
     `01 00 LEVEL MIN MAX`. Copies of one message arrive ~1 ms apart, new readings ~500 ms
     apart (`vehicle.hpp:39`).
  3. **GPS from three MOST sources** (`src/car/gps.hpp`): primary FBlock `0x52` instance `00`
     function `0x440`, Status, ~1 Hz, from the navigation positioning engine — **the same
     function our own `RING_DECODES.md` decoded**; second source `0xCD` instance `01` function
     `0xC00` (`NavigationInfo.GPS_RawDataCAN` in the firmware); third `0xCD/01` function
     `0x203`, which `libhmiremoting` reads as CDS `navigation.GPSExtendedInfo`. It also notes
     `0x52` function `0x243` and `0xCD/01` `0x20B` carry a second, map-matched position ~19 m
     away while parked.
  4. **QNX Screen + GENIVI LayerManagerService** for the picture, and `/dev/shmem` files for
     its *own* IPC between daemon and plugin (`nbt-aad-state`, `-status`, `-hint`, `-media`,
     `-gear`, `-pdc`, `-daynight`, `-surface`, `nbt-aad.log`). **These are NBT-AAD's own files,
     not a car-data producer** — see §14.
* **Engine data beyond coolant/oil** **None at all.** It reads no engine signal. A popular,
  deeply reverse-engineered project that gets zero engine telemetry is itself a useful result.
* **Install** `pf_aa` self-installer copied to `/dev/shmem`, `--install` / `--check`; plugin
  into `Plugins/NbtAad` with manifest connector `Etch` id **210**, `autoStart`,
  `asyncCallbacks`, **no certificate files**. Requires coding: `3000 HMI` → `A4A = aktiv`,
  `REMOTE_HMI = aktiv` (per `coding-requirements.md`).
* **Knowledge** `install.md`, `updating.md`, `coding-requirements.md`, `milestone-7/FIXES.md`,
  and the issue tracker (#181, #278 for the volume-floor capture; #84, #86, #103 for
  firmware-specific plugin-load failures including a `NBTevo_T22181I` **Supra J29** where the
  files installed but `HmiMain3D` never loaded the plugin).
* **Downstream installers** `Yalozo/nbt-aad-usb-tools` (Russian; QNX USB/SSH installer that
  hops `hu-jacinto → hu-omap` with `on -f`, applies and verifies **PF rules**),
  `deathwalker80/nbt-companion` (single Windows exe; finds the unit by HSFZ UDP 6811, reads
  VIN, opens/closes SSH, stages via `/var/opt/nbtc` because `/dev/shmem` refuses sub-folders on
  cars).

## 6. NBTFoundry — `manager` + `sdk` + `installer` + `nf-doom` + `mobile-app`

* **Repos** <https://github.com/NBTFoundry/manager>, <https://github.com/NBTFoundry/sdk>,
  <https://github.com/NBTFoundry/template>. Live, MPL-2.0, under heavy development.
* **Head unit** NBT Evo **ID6** only ("support for the earlier NBT may come later"). Not MGU.
* **What it is** An application platform: *NBT Manager* is a plugin + launcher that runs
  third-party **applications** (not plugins) full-screen on the panel, with a C++11 SDK giving
  them lifecycle, an OpenGL ES 2 window, audio, controller input — and a **bridge** that relays
  car data, MOST and diagnostics to them under a signed policy.
* **Mechanism — the most completely documented on this generation.**
  * **Car data (`car-data`, bridge 1.6).** The *plugin* subscribes with the framework's
    `cdsAddPropertyChangedEventHandler` — the docs state plainly that **only the HMI process can
    subscribe** — then publishes each value as a file `/dev/shmem/nbt-bridge1-car-<name>`
    holding `<sequence> <value>`, or raw JSON in `/dev/shmem/nbt-bridge1-raw-<source>` under
    `car-data-raw`. Applications poll (250 ms) or are woken by `SIGUSR2`. Names are checked with
    **`cdsIsPropertyAvailable(name)`** before subscribing. The signed `bridge-cds=<name>,...`
    list caps an app at 16 dotted names.
  * **MOST (`most`, bridge 1.2).** Its own DSI client per application host, with a signed
    policy string `bridge-most=rx:05.00.621,rx:E5.*.*,tx:82.00.*,ctl:E5.03` — rule kinds
    `rx` (deliver), `tx` (send commands op 0–8), `sub` (request Status notifications for a
    concrete function), `ctl` (register as device controller for an FBlock instance). Limits:
    640 bytes, 48 rules, 16 `ctl`, 32 `sub`. `NetBlock` (FB `01`) `sub` rules are refused
    because its notification interface differs and was not traced.
  * **Diagnostics (`diag`, bridge 1.8).** AF_UNIX datagrams on `NBT_DIAG_FD=10`; policy
    `bridge-diag=12:read+codes+clear`. Allowed classes: `read` (`22`, `2C 01/02/03`, `3E 00`),
    `codes` (`19`), `clear` (`14`, standing still), `control` (`2E`, `2F`, `31 01/02/03`),
    `drive`. **Everything else is refused on the head unit** — security access `27`, resets
    `11`, programming and transfers. Replies report which transport answered: `0` none,
    `1` HSFZ, `2` MOST.
* **Engine data beyond coolant/oil** No. `docs/engine-diagnostics.md` states it directly:
  CDS gives `engine.RPMSpeed`, `engine.temperature`, `engine.torque`, `engine.consumption`,
  `engine.status`, `driving.*` — *"No boost, mixture, ignition timing or fault codes.
  nf-gauges uses them when the engine computer (DME) does not answer."* For the rest it uses
  the same UDS paths as §1, which it credits to `ID6_apps_prerelease` by name.
* **Install** Plugin into `Plugins/` with manifest connector `Etch` id **matching NbtAad's
  shape**; applications into `/opt/aa/...`-style roots; desktop installer; `.nbtpkg` packages.
  Nothing OEM patched. It explicitly declines to use BMW's remoting certificate (§14).
* **Knowledge — this is the single best public reference for our problem.** In
  `manager/docs/`: **`head-unit-interfaces.md`** (DSYSMOSTServer v4.5 request/response/attribute
  tables, Notification wire format, the `PluginApp` ABI, the CDS call path, runtime facts from
  a car), **`most-functions.tsv`** (2148 functions, 80 FBlock classes, generated by
  `tools/most_catalogue.py` from `HmiMain3D` symbols), **`car-data-properties.tsv`** (258 CDS
  names with class, property id, ProcUnit id, 142 recovered JSON formats and method addresses,
  from `tools/cds_catalogue.py` on `libhmiremoting.so`), **`most-params.md` + `most-params.tsv`**
  (hand-traced payload layouts with `car_confirmed` flags), **`engine-diagnostics.md`**,
  **`car-diagnostics.md`** (watchdog cores, `tools/qnx_core.py`), **`bridge-design.md`**
  (the per-signal source table and the whole discovery method), `car-inventory.md`,
  `permissions.md`, `bench-checklist.md`.
  See §12 and §13, which are built almost entirely from these files.

## 7. walnut-engineering/nbt-evo-homebrew (and `nbt-dsi-toolkit`)

* **Repo** <https://github.com/walnut-engineering/nbt-evo-homebrew>. Live; built and tested on a
  **bench** unit, never in a car. Source only.
* **Head unit** NBT Evo **ID5** (OMAP5432 + DRA6xx Jacinto, QNX 6.5.0, 1440×540).
* **What it is** A resident launcher drawing a tile page **over** the live OEM HMI with
  per-pixel alpha, summoned by an iDrive knob tilt on the Startmenu, plus eight native apps:
  DOOM, Quake 3, NES, SNES, Genesis, a QNX shell, a system monitor and a **live GPS readout**.
  No flashing, no OEM firmware change.
* **Mechanism — the one genuinely different data path in the landscape.**
  `projects/nbt-dsi-toolkit` is a **from-scratch DSI / MoCCA client**, and its README states
  that as far as they know **no public implementation of this transport existed**. It was
  reverse-engineered from the wire plus the open-source DSIHarman headers.
  * `evo_sblist` — `SBGetInterfaceList`: **every registered interface name and version on the
    bus.**
  * `evo_sbmap` — every service → serverID → TCP endpoint (`captures/service_map.txt` is a
    dumped bus).
  * `evo_sbtcp` — resolve one service to `ip:port` + serverID + clientID, e.g.
    `./evo_sbtcp VehicleInformation.DSYSNBTVehicleInfo`.
  * `evo_dsitcp` — **MoCCA-over-TCP subscriber**: attach a service, `REQUEST_NOTIFY` per
    attribute, receive `DataResp` notifications. DSI between the two SoCs runs **bidirectional
    MoCCA over TCP** on the internal Ethernet `veom0`, `160.48.199.x`: you
    `SBAttachInterfaceTCP(name)` to get the server's `ip:port`, connect to the Jacinto master
    port (e.g. `.253:65534`), send `ConnReq` **advertising your own ip:port**, and the server
    **dials back** on a reverse TCP connection to deliver notifications. Notifications are
    keyed `requestID = 0xC0000000 | attribute_id`. Service IDs and the master port are
    **assigned per boot**, so they must be discovered at runtime.
  * `evo_dsiqnx` / `evo_dsi` / `evo_dsicall` — the same PDUs over a **QNX native message-passing
    channel** (`SBAttachInterface` + `MsgSend` ConnectRequest), including a method **call**
    (`updateId`). The README is explicit that the stock clients use MoCCA-over-TCP, not this.
  * Host-side pcap decoders `scripts/dsi_scan.py`, `dsi_tcp.py`, and **`find_knob.py`, which
    ranks notification streams by which values changed** — a signal-discovery method we could
    reuse directly: `tcpdump -i veom0` on the unit while exercising an input, then rank.
  * `PROTOCOL.md` has the wire protocol decoded, with `captures/boot_handshake.pcap`.
  * **Read-only by design**: it only attaches and subscribes, never registers a service or
    sends a mutating request, and the unit multicasts notifications per client so a subscriber
    does not disturb the HMI.
* **Data obtained** Live GPS latitude/longitude from the navigation positioning engine over
  DSI; navigation state; iDrive knob and gamepad input; system telemetry via QNX syscalls.
  **No engine data** — but the toolkit is generic and the README names "telemetry, fault
  memory, inputs" as what it was built to reach.
* **INFERENCE:** this is the most interesting *unexplored* avenue for us. `DSYSMOSTServer` is
  only one service on that bus; `evo_sblist` would enumerate every other one, including
  `VehicleInformation.DSYSNBTVehicleInfo` and whatever `NBTCarHU` registers. What would settle
  whether anything engine-related lives there: run `evo_sblist` and `evo_sbmap` on our unit and
  diff the interface list against `DSYSMOSTServer`. Cost is low (read-only, no install), and
  our ring work already shows the DSI library loads for us.
* **Install** Everything stages into `/fs/sda1/evo` off a USB stick; `install.sh`
  (no system changes) or `install.sh --enable-knob` (knob input + boot autostart, then reboot).
  A fail-safe `most` shim is documented in the release `INSTALL.md`. Bring your own QNX 6.5 SDP,
  on-unit libraries and game data.

## 8. MGD4096 — `IDRIVE_GAUGE_APP` and `Gauge-App-for-NBTEvo-and-EntryNav2`

* **Repos** <https://github.com/MGD4096/IDRIVE_GAUGE_APP> (in maintenance; "no ideas for
  improvements"), <https://github.com/MGD4096/Gauge-App-for-NBTEvo-and-EntryNav2>.
  PolyForm Noncommercial 1.0.0.
* **Head units** NBT Evo **ID5/ID6** QNX **and** EntryNav2 (EntryEvo, Linux). Not MGU. Built
  against BMW libraries from `/opt/hmi/ID5/lib`.
* **What it is** iDrive-7-style gauge screens. `IDRIVE_GAUGE_APP` has five screens; the main
  *Engine* screen is 2-1-2: coolant + oil left, g-meter + gear centre, power + torque right,
  with per-drive maxima persisted in `max.txt`.
* **Mechanism — CDS only.** `src/cds.cpp:112` calls
  `app->cdsAddPropertyChangedEventHandler(name, 0, d)`; the property set is listed in
  `src/cds_values.hpp:9-13,59-63`: `engine.temperature`, `engine.RPMSpeed`, `engine.torque`,
  `driving.acceleration`, `driving.gear`, `driving.speedActual`, `sensors.fuel`. Subscribe
  ~1.5 s after start, then poll every 200 ms. Power is **computed**, not read:
  `PS = Nm × rpm / 7023.5`. g-meter from `driving.acceleration` ÷ 9.81, with
  `driving.speedActual` as a fallback longitudinal when `longitudinal` is absent.
  `IDRIVE_GAUGE_APP` additionally enumerates the whole CDS catalogue (~130 names across
  `driving.*`, `engine.*`, `sensors.*`, `vehicle.*`, `hmi.*`, `navigation.*`) in its sources.
* **Engine data beyond coolant/oil** **No.** It is the clearest case in the landscape of a
  gauge app that is *entirely* CDS-fed and therefore cannot show boost, AFR or pressures. It
  does not touch UDS or MOST at all.
* **Rendering mechanism worth knowing** iDrive gives a plugin no drawing primitive, so the
  screen is a static background plus **55 image components**, every frame **pre-rendered** into
  zip and bin packs, switched by `ImageID` and pushed with
  `PluginApp::updateModel(model, ImageID)`. `IDRIVE_GAUGE_APP` records a **car-verified limit of
  about 60 images per HMI state** — images beyond ~60 stay empty — so big values are built from
  3-cell digit groups and every other number is one picture of the whole number.
* **Install** `libGaugeApp.so`, `GaugeApp.manifest`, `GaugeApp.xml`, zips and
  `GaugeApp_frames*.bin` into `/opt/hmi/ID5/data/ro/Plugins/GaugeApp` (NBT Evo) or
  `opt/hmi/data/ro/Plugins/GaugeApp/` (EntryNav2), after remounting rw; restart iDrive. Adds a
  "GAUGE APP" row in Media/Radio after the Bluetooth-audio row. Nothing OEM is modified.
  Runtime files `max.txt`, `gauge-app.log`, and the control files `app.disable` / `app-guard`.
* **Honest status** The `Gauge-App` README says the on-car behaviour is untested, including
  *"whether the car publishes `engine.*` and `driving.acceleration` to plugin apps"*, and
  *"The first boot is the test."* Treat its CDS availability as **CLAIM**, not confirmed. It
  credits NbtAad and entry-aad for the framework and CDS access patterns.

## 9. deathwalker80 — `nbt-evo-apps`, `idrive-plus`, `nbt-aa-tile`, `nbt-companion`

* **Repos** <https://github.com/deathwalker80/nbt-evo-apps>,
  <https://github.com/deathwalker80/idrive-plus>,
  <https://github.com/deathwalker80/nbt-aa-tile>,
  <https://github.com/deathwalker80/nbt-companion>. Live, Italian-language project.
* **Head units** NBT Evo **ID5/ID6** QNX, BMW / MINI / Toyota Supra. Not MGU.
* **`nbt-evo-apps` — the measurement we care about.** HMI plugins installed from a USB stick:
  *MINI Sport* (rev ring, shift light, G-meter, 0–100/0–50/80–120/braking timers, engine
  gauges), *App da USB*, and two test plugins — ***Lettura dati*** ("data reading": a read-only
  TEST plugin that reports **which car data (CDS) a plugin actually gets**, plus the HMI's
  graphics libraries) and ***SportTest***. The README's own car-test table is the single most
  useful empirical CDS result in the landscape:

  | What SportTest tried on the car | Result |
  | --- | --- |
  | pictures of the plugin's zip switched by `ImageID` | works |
  | moving a picture (`setProperty` x / y) | works |
  | show/hide a picture, change its width (`setProperty` 3 / 9) | **nothing happened** |
  | an action on a button press (`raAction`) | **never arrived** — a press opens a state, and the focus in it starts the work |
  | **car data (CDS)** | **revs ~9/s, accelerations ~13/s, pedals ~14/s, torque ~6/s** |

  Its property set is `engine.RPMSpeed`, `engine.temperature`, `engine.torque`, `engine.info`,
  `driving.gear`, `driving.mode`, `driving.acceleration`, `driving.acceleratorPedal`,
  `driving.clutchPedal`, `driving.brakeContact`, `driving.steeringWheel`, `driving.speedActual`,
  `driving.shiftIndicator`, `sensors.battery`, `navigation.GPSExtendedInfo`. **No engine data
  beyond coolant and oil.** "il resto" — boost, AFR — is not attempted.
* **`idrive-plus`** Weather, news, fuel prices and traffic **inside** iDrive on NBT Evo ID6,
  with no ECU touched. Mechanism: the head unit has no internet of its own, so the **phone app**
  downloads and renders pages and the plugins fetch ready-made PNGs from it over the
  **Android Auto Wi-Fi link** (port **8765**) — i.e. NBT-AAD's wireless AA network is reused as
  a data pipe. For *Stato vettura* the flow runs the other way: *"i dati dell'auto li legge il
  plugin Meteo nell'iDrive (sola lettura) e li manda all'app sul Wi-Fi dell'auto"* — the plugin
  reads car data read-only (range, litres in tank, odometer, average consumption, temperatures,
  doors/windows/roof/bonnet) and pushes it to the phone, with no AAIdrive and no extra
  Bluetooth. INFERENCE: that read is CDS (`sensors.fuel`, `driving.odometer`,
  `driving.averageConsumption`, `sensors.doors`/`trunk`/`lid`, `sensors.temperature*`) — the
  set matches the CDS catalogue exactly; confirming it needs the plugin source, which is not in
  the public tree. **No engine data beyond temperatures.**
* **`nbt-aa-tile`** A home-screen tile. Mechanism: it registers as a **MOST device `0x2471`**
  and uses `AppState` function **`0xCF1`** and press **`Set` function `0xCE8`, 1 byte** —
  0 means the main-menu tile, anything else the Media/Radio entry (`src/aa_tile.c:9,53`,
  `docs/protocol.md:22`). Credited to "RRudkinp - found the whole mechanism". Note the function
  id collides numerically with Vehicle `0xCE8` `OilTemperature`: **function ids are only
  meaningful within an FBlock**, a trap worth remembering.
* **`nbt-companion`** Windows single-exe installer/diagnostic for NBT-AAD (§5).

## 10. BimmerGestalt ecosystem — AAIdrive, IDriveConnectAddons, BMWConnectedAnalysis, rally_gear

* **Repos** <https://github.com/BimmerGestalt/AAIdrive>,
  <https://github.com/BimmerGestalt/IDriveConnectAddons>,
  <https://bimmergestalt.github.io/BMWConnectedAnalysis/cds/>,
  <https://github.com/BimmerGestalt/wireshark_bmw_bcl>,
  <https://github.com/trevi020/rally_gear>. Live, long-running, the oldest body of CDS
  knowledge.
* **Head units** **Not a head-unit project at all.** These run on an **Android phone** and talk
  to the car over the BMW/Mini **Connected Apps** protocol — USB (AOA) or Bluetooth — so they
  work on NBT, NBT Evo ID4/5/6 **and** MGU alike, because the protocol is the phone-facing one,
  not the HMI-internal one. Conflating this with a plugin is the main confusion in the
  landscape.
* **Mechanism** Phone → car over **BCL** (BMW's framed transport; a Wireshark dissector lives
  in `wireshark_bmw_bcl`) → **Etch RPC** → two interfaces: **RHMI/BMWRemoting** for the UI
  (an app ships a `ui_description.xml`, images.zip and texts.zip, and drives it by RPC) and
  **CDS** for data. The CDS protocol: `cds_create` returns a handle, then
  `cds_addPropertyChangedEventHandler(handle, ident, propertyName, intervalLimit)` plus
  `cds_getPropertyAsync(...)` for an instant fetch; the car calls back
  `cds_onPropertyChangedEvent(handle, ident, propertyName, propertyValue)` with a **JSON
  payload**, no more often than `intervalLimit` ms. Authentication is by **BMW-issued app
  certificate** (`AuthPermManager`, SAS certificate in a CarAPI app's ContentProvider).
* **What it gets** `BMWConnectedAnalysis/docs/cds.md` tabulates **119 idents** with real example
  payloads — the public ancestor of the `libhmiremoting.so` catalogue. Engine idents:
  `46 engine.consumption`, `47 engine.info`, `50 engine.RPMSpeed`, `51 engine.status`,
  `52 engine.temperature {"temperature":{"engine":19,"oil":18}}`, `53 engine.torque`,
  `88 engine.rangeCalc`, `89 engine.electricVehicleMode`. **Exactly the same eight.**
  AAIdrive re-exports all of it to other Android apps through a **ContentProvider**
  (`CDSContentProvider.kt`) and a `CDSLiveData` LiveData subclass, which is how `rally_gear`
  (a rally-style gear indicator with shift lights, speed, engine and oil temperature) gets its
  data "through a USB cable via AAIdrive, which exposes the CDS values read directly from the
  car" — no OBD dongle, "on every change notified by AAIdrive".
* **Engine data beyond coolant/oil** **No.** `IDriveConnectAddons`' own *Future Ideas* list
  proposes "live gauges display of some basic performance data, without needing extra hardware"
  as an aspiration, and ships `cds_gauges` as "a few needle gauges … from a few select data
  points". `androbd_gestalt` pipes CDS into AndrOBD rather than the reverse. AAIdrive issue
  #175 ("Car Information Screen") is the standing request.
* **Relevance to us** Three things: (a) the `intervalLimit` semantics are identical to the
  `unsigned` in our in-process call, which is the Q2#4 lead; (b) `cds_details` is the model for
  our own property enumeration; (c) it is independent confirmation, from a completely different
  transport, that **the car publishes exactly eight engine properties to any app**, in-process
  or remote. It also documents `117 cds.apiRegistry`, `118 api.carcloud` and
  `119 api.startJSApp` all returning `{"error":400}` — see §14.
* **`MPunktBPunkt/technology-audit`** keeps desk audits of this protocol stack as technology
  sheets (`technologies/bmw-bcl`, `bmw-etch-rpc`, `bmw-rhmi`, `bmw-sas-auth`, `bmw-nbt-evo`)
  with explicit epistemic labels. Useful for the BCL/Etch layer; its `bmw-nbt-evo` sheet is
  about USB-MSC and Bluetooth host behaviour, not plugins.

## 11. Emulators — IDEmu, bimmulator

* **`herrbimmer/IDEmu`** <https://github.com/herrbimmer/IDEmu>. Live, PolyForm Noncommercial.
  Runs the **original head-unit software** (HMI, window system, services) of BMW iDrive
  **4/5/6/7/8** in QEMU, with a web UI, a virtual iDrive controller, **virtual CAN bus**, GPS
  and a coding editor. You bring your own firmware packages. macOS + Windows, and
  Linux/WSL2 per `docs/LINUX.md`. Its **validated NBT shim profiles** are `007_051_002`
  (24-03, default) and `006_017_006` (18-03, limited), each needing exact HMI and companion-
  library hashes (`docs/NBT_PROFILES.md`); it can package test plugins from
  `idemu/plugins/<Name>`. **Mechanism relevance:** it is the only way to exercise a plugin's
  render and input paths without a car, and it supports **virtual CAN scenarios with
  record/replay, cluster and HUD** — but per §3 there is **no native HSFZ endpoint on port
  6801** in it, so UDS to a DME cannot be emulated; feed a plugin from a stub collector over
  loopback instead. FreZZZeR's fork validated four exact `007` sets plus
  `006_016_002 / NBTevo_N18032I / Build 66` cold boots with synthetic ECU data; multi-firmware
  PR #16 remains open. Many forks exist (`KClemente11`, `ryzenpay`, `st1ng`, `Mr-Pingu`,
  `a-ppv`, `geoffmyers`) — all the same upstream description.
* **`andytrofimov/bimmulator`** <https://github.com/andytrofimov/bimmulator>. Native BMW F32
  **iDrive 6 Light** in patched QEMU with a browser interface, iDrive controls, and a separate
  native **BO03 6WB cluster** guest (MIPS/Capricorn-M). ARM/QNX head unit; Linux x86_64 and
  Apple-silicon macOS hosts; firmware supplied externally. Notable for us because the 6WB
  cluster is the HUD renderer that §4's HUDTerminal path drives.
* NBTFoundry separately reviewed a **DAviS0d Windows NBT emulator** and found it to be an older
  **x86 NBT UI/simulation** project, not an Evo ARM test environment, with simulated gauges that
  verify nothing about live CDS/RPM.

## 12. The `bmw::PluginApp` framework itself — what the interface actually offers

Sources: `vandelayautollc/nbt-evo-toolkit` `capabilities/plugins/docs/` (an unusually rigorous
carve-grounded reference, with VERIFIED vs RECONSTRUCTED labels throughout), and
NBTFoundry `manager/docs/head-unit-interfaces.md`. Both on NBT Evo ID6; the toolkit's author
worked on an `OPT_DEBUG`-enabled unit.

**Loading.** `HmiMain3D` starts as `/opt/hmi/bin/zipped/HmiMain3D -c=DSI,MOSTSubSystem ...` from
`starter.cfg`, which also sets `DSI_TRANSPORT_LOAD_ORDER=mp`,
`V850_MOSTSUBNET_OMAP_DIRECT_REGISTRATION=1` and the DSI trusted address `160.48.199.119`. Its
remote-HMI start loads `ActiveSeating` and `SecurityMenu`, then the `Plugins` and `PluginsCoded`
folders under `/opt/hmi/ID5/data/ro/`. `ManagedPluginApp::init` reads the `.manifest` and needs a
`<plugin>` tag, a name, a UI description, a library exporting `pluginAppInfo` and a valid
connector; it can refuse with *"Plugin is not allowed"* — **the rule was not traced**, but on a
car it did not refuse `NbtAad`, which has no certificate files. **The manifest `<type>Etch</type>`
is ignored by value**: the string `Etch` does not appear in `HmiMain3D` at all, and the loader
instantiates a `CLocalPluginAppConnector` using a **MOST-style serializer** regardless.
`PluginsCoded` entries are gated by coding (`isVariantSet` `0x0C0E`/`0x9C55`, keyed by plugin
name) read from the **`syset2`** store over DSI by `libhmicoding.so`, which links **no crypto**;
the uncoded `/Plugins` load has no such filter. The `HMIControl` stub (FBlock `0xCF`) implements
`PluginLoad` (`0xC32`) and `PluginUnload` (`0xC33`) for the `Plugins/` location — **plugins can
be loaded and unloaded over MOST at runtime**, which nobody in the landscape uses.

**The vtable.** 34 primary slots, plus a second vtable pointer at object offset 4 for
`bmw::PluginAppHandler`. Full slot map (toolkit, spot-confirmed against `libDiagnostics12.so`
vtable @`0x56cc`): 0/1 dtors; 2 `start`; 3 `stop`; 4 `activate`; 5 `deactivate`; 6 `init`;
7 `finalize`; 8/9 `post(Message[,ms])`; 10/11 `post(Runnable*[,ms])`; 12 `getName`;
13 `getResourceFile`; 14 `getVersion`; 15 `getRhmiVersion`; 16 `invokeCommand`;
**17 `updateModel(uint, const Parcel&, uchar)` — virtual, INBOUND**; 18 `handleEvent`;
19 `invokeDataUpdate`; **20 `requestDataValue(uint)`**; 21 `onError`; 22 `onInit`;
23 `onFinalize`; 24 `getCapabilities`; 25 `onCheckAppAvailable`; 26 `handleMessage`;
27 `invokeCommandWithMap`; 28 `updateModelWithMap`; 29 `handleEventWithMap`;
**30 `invokeCDSUpdate(BasicString<char>&, BasicString<ushort>&)`**;
31 `invokeVoiceStateChanged`; 32 `invokeAppManagerUpdate`; 33 `invokeSdsEvent`.
`PluginApp`'s constructor writes members up to offset `0x15C`; `ActiveSeating` allocates `0x300`
for its subclass. `pluginAppInfo` is `0x18` bytes: `{u16 major, u16 minor, name, vendor, u32
interface version, create, destroy}`. OEM `SecurityMenu` overrides **only four** virtuals —
`onInit`, `onFinalize`, `onError`, `onCheckAppAvailable` — and **neither it nor the toolkit's
reference plugin overrides any of slots 30–33**.

**The CDS call path, traced through four binaries** (NBTFoundry). BMW's own plugins import
`cdsAddPropertyChangedEventHandler(name, unsigned, Delegate<bool, const wstring&>)`,
`cdsRemovePropertyChangedEventHandler(name)`, `cdsIsPropertyAvailable(name)` and
`cdsSetPropertyAsync(name, ident, data, length)`. A call goes:
1. `bmw::PluginApp` → its `IDispatcher` at `PluginApp + 0x58` (vtable offsets `0x98` set,
   `0x9c` add, `0xa0` remove, `0xa4` available);
2. → `HmiMain3D`'s `CLocalPluginAppConnector`;
3. → its `CLocalCommAdapter`;
4. → the car-data provider `CCarDataMainProvider` in `libhmiremoting.so`: add becomes
   `bindProperty(handler, name, ident, unsigned)`, remove `unbindProperty`, available
   `isPropertyAvailable(name)`.
**The `unsigned` is the subscription's interval limit**: it creates a
`CCarDataProviderDebouncer` checked against the system clock, `0` meaning every change is
delivered. **No permission check is made on the plugin's bind path** — `_bindProperty` goes
straight to `bindPropertyChangedEvent`; the certificate checks (`AuthPermManager`, `AuthToken`)
belong to the **remote** app path. CONFIRMED on a car: an uncoded plugin in `Plugins/` with no
certificate files received an `hmi.graphicalContext` value.

**The car-data catalogue.** `libhmiremoting.so` registers **258** `TPC<CCdsProperty<Name>>`
creators, of which **146** property classes export `onStatus()`; 142 JSON formats were recovered
statically. Namespaces: driving 41, navigation 22, climate 22, sensors 21, communication 21,
controls 18, vehicle 17, comfort 13, rhmi 12, hmi 9, **engine 8**, entertainment 7, plus singles
(`specialvehicle.menucontrol`, `mmi.rseAccess`). The engine eight, with their exact format
strings (`manager/docs/car-data-properties.tsv:119-126`):

| Property | Class | id | JSON format |
| --- | --- | --- | --- |
| `engine.status` | `EngineStatus` | 116 | `{"status":%d}` |
| `engine.temperature` | `EngineTemperature` | 117 | `{"temperature":{"engine":%d,"oil":%d}}` |
| `engine.RPMSpeed` | `EngineRPMSpeed` | 118 | `{"RPMSpeed":%hu}` |
| `engine.consumption` | `FuelConsumption` | 119 | `{"consumption":%hu}` |
| `engine.info` | `EngineInfo` | 120 | `{"info":{"numberOfGears":%d,"numberOfCylinders":%d,"fuelType":%d,"gearboxType":%d,"displacement":%hu}}` |
| `engine.torque` | `EngineTorque` | 121 | `{"torque":%hd}` |
| `engine.rangeCalc` | `EngineRangeCalc` | 122 | (hybrid energy struct) |
| `engine.electricVehicleMode` | `ElectricVehicleMode` | 123 | `{"electricVehicleMode":%d}` |

Values come from iDrive's **internal data model (ProcUnits)**, not from MOST directly, so the
CDS→MOST mapping is **not** established by these getters, and the extractor emits `unknown` for
FBlock/instance/function. `Gear::onStatus` @`0x00208674` calls an internal getter @`0x004d4618`;
`CarSpeed::onStatus` @`0x0020965c` scales an internal value.

**Interfaces here that are real and unused by us.**
* **`addHandlerWithMap(unsigned state, unsigned event, const Delegate<bool, const Map<unsigned,
  Variant>&>&)`** — symbol
  `_ZN3bmw9PluginApp17addHandlerWithMapEjjRKNS_8DelegateIbRKNS_3MapIjNS_7VariantEEEvvvEE`,
  used by OEM `libActiveSeating.so` at `0xd7f8`/`0xd81c`. **ON-CAR verified** state events:
  `event 11` with map key `23` = visibility (bool), `event 1` with key `4` = focus (bool).
  Opening a popup gives `11 {23:true}` then `1 {4:true}` within 0.1 s; closing gives the
  reverse. A page that becomes visible only as the focused button's preview gets `11` without
  `1`. At load the HMI also sends `state 0` events `3` and `12` with neither key.
* **`cdsSetPropertyAsync`** (exported @`0x554c`) — a real outbound CDS write path; usage not
  established by any inspected source.
* **Slot 20 `requestDataValue(unsigned model)`** and the whole `*WithMap` inbound family
  (27–29) — the framework's richer key→`Variant` payload path. When the framework chooses the
  Map path over the flat `Parcel` path for the same interaction is **not established**.
* **The windowed `updateModel` overloads** `updateModel(uint, DataTableBase const&, uint,uint,uint)`
  @`0x53bc` and the `+3 uints` form @`0x53f4` for **partial/paged list updates** — relevant to a
  high-rate gauge that currently repushes a whole table.

**Hard constraints worth recording.** One thread only (the HMI UI/dispatcher); no framework
worker thread; `post(Runnable*)` is the sanctioned bridge back from background work. The
framework **never frees your `Runnable`** — a one-shot must `delete this`, a self-rescheduling
poller re-posts and deletes only on its terminal tick. **Never push an empty list model** — an
earlier RE stage recorded *"NEVER empty -> no re-entry crash"*. **Do not use `%` in plugin
code**: g++ 4.4.2 compiles it to `__umodsi3`, which the head unit's libc does not export, so
the plugin fails to load. There is **no round analog dial widget** (`eWidgetType_Gauge` and
`CGfxWidgetGauge` do not exist); `<gauge>` renders as a value bar/slider
(`common/script/sliderGauge.lua`, `barSize.x = value*2`); a custom dial means rendering pixels
yourself and pushing them as a stream image, and the only certificate-gated graphics paths are
the three image ones. `Screen` enforces window ownership — a process can set properties only on
its own windows; **`LayerManagerService` decides what is drawn**, not Screen z-order, and the
iDrive HMI is surface **256** alone in the render order of layer `0x80000000`.
On split-node cars an SSH unlock lands on `hu-jacinto`, where `/opt/hmi/ID5/lib` and
`/opt/sys/etc` are empty; the HMI side is read over Qnet (`/net/hu-omap/...`, `on -f hu-omap`)
and the plugin folder `/var/opt/hmi/data/ID5/Plugins` is on the OMAP.

## 13. The MOST interface — what is on it, and the two ways to read it

Source: NBTFoundry `manager/docs/head-unit-interfaces.md`, `most-functions.tsv`,
`most-params.md`, all from firmware `NBTevo_Y21432J`; plus NBT-AAD's car-verified ids and the
nbt-evo-toolkit sport-display trace.

**`DSYSMOSTServer` version 4.5, CONFIRMED** (`CDSYSMOSTServerProxy::sVersion =
CHBVersion(4,5,0)`); `createInterfaceData()` describes **18 requests, 10 responses, 5
attributes**. Requests by `UpdateIdEnum`: `0x0` `requestRegisterDevices`, `0x1`
`requestRegisterDevCtrls`, `0x2` `requestProcessMessage`, `0x3` `registerMOSTClient`, `0x4`
`requestUnregisterDevices`, `0x5` `requestUnregisterDevCtrls`, `0x6` `requestChangeInstID`,
`0x7` `requestCleanUp`, `0x8` `unregisterMOSTClient`, `0x9` `registerMOSTSubnet`, `0xA`
`unregisterMOSTSubnet`, `0xB` `requestSetRegistryFilter`, `0xC` `requestSetCommunicationCtrl`,
`0xD` `requestRegisterExtDevices`, `0xE` `requestProcessMessageVector`, `0xF`
`registerMOSTClientExt(name)`, `0x10` `unregisterMOSTClientExt`, `0x11`
`requestEnableNotificationProxy`. Responses `0x80000000`–`0x80000009`. Attributes
`0xC0000000` `MOSTCommunicationState`, `0xC0000001` **`Registry` (the FBlocks present on the
ring — a discovery source needing no request)**, `0xC0000002` `DeviceID`, `0xC0000003`
`CommunicationCtrl`, `0xC0000004` `ExtDeviceID`. FBlock keys are `fblock << 8 | instance`.
`CDSIClient`'s vtable has **8** entries; slots 3, 4 and 7 are its pure virtuals
(7 = `processResponse(CDSIIStream&)`; 3 and 4 = `ComponentConnected`/`ComponentDisconnected`).
`MessageType` on the DSI stream parses at offsets: header words 12 and 14, **FBlock 16,
instance 17, function 18, op 20**, an unnamed u32 at 24, data length at 28, data from 32.
Byte order is big-endian (`libhmibase.so` `readUInt16` @`0x0003a7b4`, `writeUInt16` @`0x0003a8e4`).

**Notification (`Set`) wire format — CONFIRMED, and the thing we are not doing.**
`CPxyBase::CNotification` vtable `0x03822768`, dispatcher slot 6 `0x0203ca04`, Set builder
`0x0203caa8`. It writes **one control byte (0..3), a big-endian u16 device address, then an
uncounted stream of big-endian u16 function IDs** — ids are *not* packed into 12-bit pairs, and
**the generated writer limits the stream to 8 bytes (four IDs)**, so a larger subscription must
be split into batches of four. Controls, independently confirmed in the MOST base library:
`setAllNotification` @`0x000d5874` uses **0**; `setGroupNotification`
@`0x000d566c`/`0x000d56d4` uses **1**; `deleteAllNotification` @`0x000d586c` uses **2**;
`deleteGroupNotification` @`0x000d562c`/`0x000d56ac` uses **3**. `CSvcFunctionProxy`
@`0x0204e340` writes its function id with `writeUInt16`, gets its own address through the MOST
service, and calls the builder with control **1** at `0x0204e4d8`. **Address ownership is per
client**: the server adds its base address to the session id and returns the result in
`responseMOSTClient`, which the client saves as its device id — so subscribe and clear only your
own functions and address. Retry: `CSvcFunctionProxy::onNotificationTimeout` @`0x0204db74`
doubles the stored timeout while below 64000; NBTFoundry's bridge uses 1 s initial, doubling to
a 64 s cap until each requested Status has arrived. **Not established:** initial values after
`Set`, behaviour with several clients at once, and server cleanup after a client process dies.
Routing in `sys/bin/most` @`0x00130c0c` compares the destination's high nibble with the
server's base and looks up the low part in the client map — **not unconditional delivery to all
clients**, so whether unsolicited Vehicle statuses reach a monitor without a `ctl` registration
is still an open live check.

**The function catalogue.** `HmiMain3D` carries generated classes `CPxy<FBlock>::C<Function>`
(iDrive controls the block) and `CStb<FBlock>::C<Function>` (iDrive implements it).
`tools/most_catalogue.py` recovers ids from slot 4 of each FBlock class vtable — the routine
that initialises the function members with `init(this+offset, this, function_id)`
(`CSvcFunctionProxy` @`0x204d458` for proxies, `0x204ebf0` for stubs) — giving
**2148 functions across 80 FBlock classes**, of which 1994 are named. Every independently known
id matches. **Thirteen classes initialise through a generic base and are missing: the AudioDisk
blocks, `DebugApplication`, `Diagnosis*`, `MapControl`, `NetBlock`, `Network`, `NetworkMaster`,
`SyncSource`, `TiTelematics`.** Note the consequence for us: **FBlock `0x06` Diagnosis has no
public function catalogue**, so our tunnel's FktID `0x050` and routine `0x0F0B` are not
corroborated by this source and no alternative Diagnosis function is listed.

**Vehicle FBlock `0x05` — the engine-domain functions, with line references in
`manager/docs/most-functions.tsv`:**

| Fkt | Name | tsv line | Why it matters to us |
| --- | --- | --- | --- |
| `0xC7A` | `VehicleDynamicEngineScaling` | 108 | full-scale values for the pair below |
| `0xC7B` | `VehicleDynamicEngine` | 109 | **power + torque as 0–100 % — iDrive's own Sport Display needles** |
| `0xCD0` | `EngineSpeed2` | 137 | engine speed without the DME |
| `0xCD1` | `ActualValueTorque2` | 138 | crankshaft torque |
| `0xCB8` | `EngineTemperature` | 127 | coolant |
| `0xCE8` | `OilTemperature` | 159 | oil |
| `0xCC3` | `InjectionVolume` | 131 | **closest thing to a fuelling signal on the ring**; format unknown |
| `0xC77` | `WheelTorque` | 105 | wheel-level torque |
| `0xC09` | `TyreTemperature` | 66 | already decoded by us |
| `0x22E`/`0x22F` | `OilDipstick`, `OilDipstick2` | — | oil level |
| `0x500`, `0x622`, `0x623`, `0x624`, `0x627` | `AccelerationVehicle`, `LongitudinalAccelerationMassCenter`, `LateralAccelerationMassCenter`, `YawVelocityVehicle`, `YawVelocityVehicleRaw` | — | a real g/yaw set for a track app |
| `0x50B`, `0x628`, `0x50C` | gradient functions | — | road gradient |
| `0xCD3`, `0xCD4` | `AngleAcceleratorPedal2`, `SwitchClutch2` | — | pedals |
| `0xCDC` | `VehicleMass` | — | for a virtual dyno |
| `0xD17` | `DisplayWaterInjection` | — | S55 GTS only |

**The sport-display trace — the most actionable single fact in this survey.** The engine
power/torque gauges are drawn by `CCarInstrumentsOfSportActivity`
(`30CCarInstrumentsOfSportActivity` @`0x2c9686c`, source path
`.../hmi/app/hmimycar/CCarInstrumentsOfSportActivity.cpp` @`0x2c9692b`), a compiled HMI activity
on native state `ST_MyV_DrivingExcitement_InstrumentsOfSport` @`0x2c9139b`. Its device
`CDevCarInstrumentsOfSport` **subscribes the inbound "Vehicle" DSI/CommonAPI attributes
`3194` / `3195` / `3304`** — decimal for **`0xC7A` / `0xC7B` / `0xCE8`**, matching the catalogue
names exactly — and *"the needle carrier is id `3195` / `0xC7B` (`power = byte+0x79`,
`torque = byte+0x78`, each `0–100 %` of full scale, `0xFF` = invalid) on the `CPxyVehicle`
proxy"*. The activity applies a `×0.01` scale and writes float resource keys
`current_value_power` @`0x2c968b0` / `current_value_torque` @`0x2c968c4`.
Labelled **CONFIRMED — byte-traced from the carve**.
**INFERENCE:** `+0x78`/`+0x79` read as offsets within the decoded proxy object rather than wire
offsets (a MOST Status payload of 0x7A+ bytes would be unusual), but the ordering is unambiguous
— torque first, then power, adjacent bytes, `0xFF` invalid. What would settle it: one
`--mfn 05.00.C7B.1` ring read on our car with the engine running, compared against the cluster's
own Sport Display, plus one `05.00.C7A.1` read for the scale.
Because `05.00` is registered on our ring (`ring_map.json` → `"05.00": "5000"`) and
**113 functions are advertised on it with the dongle fitted**, this is a one-session experiment.

**FBlock id map** (for orientation): Network `0x00`, NetBlock `0x01`, NetworkMaster `0x02`,
ConnectionMaster `0x03`, **Vehicle `0x05`**, **Diagnosis `0x06`**, ManMachineInterface `0x10`,
ControlElements (MFL/EC/CECenterStack/CEFondCommander) `0x15`, AudioMaster `0x20`,
AudioAmplifier `0x22`, AuxiliaryInput `0x24`, MultiMediaPlayer `0x32`, AmFmTuner `0x40`,
Telephone `0x50`, **Navigation `0x52`**, Bluetooth `0x54`, Monitor `0x6F`, Climate `0x71`,
**HUD_Terminal `0x82`**, WLAN `0xA0`, NFC `0xA2`, Browser `0xBE`, CANDevices\* `0xC0`,
TouchCommandInterface `0xC5`, Services `0xC9`, **NavigationInfo `0xCD`**, ISpeech `0xCE`,
**HMIControl `0xCF`**, SystemFunction\* `0xD1`, MassStorageControl `0xD3`, SWUpdate `0xD4`,
VideoSink `0xD8`, MapControl `0xDA`, DataComIP `0xDC`, TelematikTCU `0xDE`,
KombiInterface/KIListBasic `0xE0`, HUDInterface `0xE1`, Camera\* `0xE2`, SoundApplications
`0xE4`, **CentralControlSystem\* `0xE5`**, DebugApplication `0xEB`, PIM `0xED`.
Other per-FBlock sets worth knowing: `NavigationInfo 0xCD` — `0x202 GPSPosition`,
`0x203 GPSPositionExtension`, `0x20B PositionHeadingSpeed`, `0x210 StatusGuidance`,
`0xC10 CurrentPositionCountryCode`; `SystemFunction 0xD1` — `0x430 PowerState`,
`0x434 PowerStateDetailed`, `0xC52 InteractionState`, `0xC53 RequestStatePWF`;
`HMIControl 0xCF` (stub) — `0x200 GraphicalContext`, `0x202 GraphicalContext2`,
`0xC06 HMIActiveApplication`, `0xC21 SplitScreenState`, `0xC22 GraphicalContextPath`,
`0xC32 PluginLoad`, `0xC33 PluginUnload`; `AudioMaster 0x20` — `0x200 VolumeActual`,
`0xC08 VisibleVolumeIndicator` (5 bytes `01 00 LEVEL MIN MAX`; the per-source floor is 0 for
radio and **25** for navigation prompts, calls and the browser source `0xb8` through which
application audio plays — no way to lower it is known).
Note that `0x52/00 fkt 0x440` and `0xCD/01 fkt 0xC00`, both car-verified by NBT-AAD and the
first also by us, are **not** among `HmiMain3D`'s own Navigation/NavigationInfo functions — so
the catalogue is a floor, not a ceiling.

**Diagnostics context** (NBTFoundry `engine-diagnostics.md`, for completeness): the head unit's
own diagnostic address is **`0x62`** and its gateway link is `dwc0`, a DHCP client whose host
name starts `DIAGADR62`. `EthernetDiagnosticsSlaveHU` and `NbtEvoOmapDiagHUHighApp` are its own
diagnostic *servers* and send no requests to other control units.
**`/etc/pf_OBD_dwc0.conf` blocks `dwc0` except listed ports: TCP 6801 and 6811 pass both ways,
UDP 6811 does not** — so HSFZ vehicle identification by UDP broadcast is blocked on the head
unit, while a TCP connection to the gateway's 6801 passes.

## 14. Dead ends — things not to spend another session on

1. **`api.startJSApp`.** It exists as **CDS ident 119** and, like `117 cds.apiRegistry` and
   `118 api.carcloud`, it answers **`{"error":400}`** on the car BimmerGestalt tested
   (<https://bimmergestalt.github.io/BMWConnectedAnalysis/cds/>). It is the only occurrence of
   the string anywhere in the landscape — a grep across every repo surveyed here returns that
   single line. There is **no JavaScript app environment to drive on NBT Evo**. (The JS app
   platform that people mean when they say this is **MGU/ID7's**, §15, where apps really are
   Node.js and the stock graphics path really is "draw a PNG in JavaScript and hand it to the
   HMI".)
2. **The BMW Apps / Etch remoting server on loopback.** `libhmiremoting.so` is *also* BMW's
   Etch remoting server (`CRemotingServer`, `bmwremoting_*`, `CRemotingServiceSession::cds_*`);
   `conn/etc/ipce.cfg` sets its URL to `tcp://127.0.0.1:4004`, `IPCEServer` bridges the browser
   to it over FastCGI (`/dev/shmem/ipce-fastcgi.socket`, WebSocket 8082), `lighttpd` serves
   `/service/` to it, and a **development certificate `BMWAppKitDevelopment.p12/.p7b` ships in
   `/opt/conn/etc/`**. It is reachable in principle. But: it creates a `CAuthPermManager` and
   loads a CRL, it means authenticating to iDrive with BMW's credential, and — decisively —
   **it serves the same 258-name CDS catalogue**, so it cannot yield an engine signal the
   in-process path cannot. NBTFoundry records it explicitly *"so nobody adopts it by accident"*.
3. **`/pps`.** It exists on NBTevo_Y21432J but **holds no car data** — only iAP2 and multimedia
   renderer objects. NBT-AAD uses `/pps/services/multimedia/renderer` for media only.
4. **`/dev/shmem` as a car-data producer.** Every `/dev/shmem` object in the landscape is a
   *project's own* IPC file: NBT-AAD's `nbt-aad-state`/`-status`/`-media`/`-gear`/`-pdc`/
   `-daynight`/`-surface`, NBTFoundry's `nbt-bridge1-car-<name>` and `nbt-bridge1-raw-<source>`,
   BMW's `ipce-fastcgi.socket` and `resolv.conf`. There is no BMW car-data producer there.
   Operational notes if we ever use it: `/dev/shmem` has **no `rename()`** (status files are
   rewritten in place and then truncated), `fsync()` fails with *Function not implemented*, and
   on real cars it **refuses sub-folders** (which is why nbt-companion stages in `/var/opt/nbtc`
   instead).
5. **The native Sport Display *screens*.** Unreachable from a DescFile in **both** directions:
   a grep of every OEM DescFile for `InstrumentsOfSport`, `SportActivity`, `CarInstruments`,
   `current_value_power`, `current_value_torque`, `DrivingExcitement` returns **zero hits**, and
   the head unit is a pure *client* of the Vehicle service — it subscribes to `3195`, it cannot
   provide it. Reuse the **signal** (§13), never the screen.
6. **Round analog dials and free-form canvas.** No gauge widget class exists (§12). Render
   pixels yourself.
7. **CIC HIGH as a model for car data.** `josemalm32/bmw-cic-androidauto` ("AAPlugin", wired
   Android Auto on **CIC HIGH**, SuperH SH4, QNX 6.3.2, video decoded on the TI DM642 DSP,
   plugin at `/mnt/EFS_RO/Hmi/data/ro/Plugins/AAP/`) uses the same `PluginApp` pattern and found
   by `dlsym` the symbols `PluginApp::addDataUpdateHandler` / `activateDataUpdate`. Its
   `docs/HALLAZGOS.md:148-149` records the outcome: `sensors.PDCStatus` and `driving.gear`
   register as `raDataRequestModel` **but data never arrives**, and CDS
   (`cdsAddPropertyChangedEventHandler`, `cdsGetPropertyAsync`) **does not deliver either**. It
   also records that `PluginApp::post()` from the AA session thread **hung the HMI** — the
   one-thread rule, learned the hard way. Its property names differ from ours anyway
   (`vehicle.speed`, `vehicle.acceleration`). Useful as a warning, not as a source.
8. **Chasing more CDS names in hope of engine data.** Four independent catalogues — the
   258-name `libhmiremoting.so` extraction, the 263-name one in §16, BimmerGestalt's 119 idents
   from the phone side, and `nbt-evo-apps`' car-run enumeration — agree that the engine
   namespace has **eight** members and that none of them is a pressure, a mixture or a timing.

## 15. MGU / iDrive 7 — the adjacent generation, kept separate

Included only because its projects are the most frequent false lead in searches for "iDrive
custom app with boost gauges", and because one of them is the ancestor of our own UI code.

* **`cauliflowermossgrape/idrive7-apps`** <https://github.com/cauliflowermossgrape/idrive7-apps>.
  **BMW MGU (iDrive 7)** only; developed on firmware `P18_23w44.2`; requires a rooted MGU. Apps
  are **Node.js** on the car's own app platform. Two data mechanisms, both unavailable to us:
  (a) a **Signals** app showing *"what the car sends the head unit on its own (**SOME/IP**,
  nothing asked)"*; (b) an **Engine** app reading the DME over the car's own diagnostic link,
  *"refuses everything but UDS `22` and OBD-II `01`/`09` before it reaches the car"*, with
  decoding built in for B58/B48/B38 (`DME8FF_R`) covering oil pressure and level, rail
  pressures, boost, ignition and knock **per cylinder**, VANOS, injector corrections, spark-plug
  and particulate-filter wear. Exhaust flap is `2F 60FD` ("EL_AGK", Bosch MG1/DME8), re-sent
  every 15 s because the DME self-times a tester override in ~20 s. Its graphics mechanism is
  `mgu-renderd`, a C/OpenGL-ES-2 engine on its own compositor layer taking **drawing commands**
  instead of PNGs, because the stock platform path is *"draw a picture in JavaScript, compress
  it to PNG, hand it to the HMI"* at a few fps (~60 ms just to compress one 1600×520 PNG).
  **Our own tree carries `third-party/idrive7-apps-LICENSE`, and §4 does too** — this is where
  the iDrive-7 visual language in BoostDeck/ShiftDeck comes from.
* **`Dante1243/dante-idrive-apps`** a personal fork, installable through the MGU Store as a repo
  source. Its signal table is a useful cross-generation Rosetta stone: engine speed is
  `de.bmw.infotainment.vehicle.CDS` · `statusEngineSpeed2` (× 0.25 rpm) and engine torque is
  `vehicle.FES` · `statusActualValueTorque2.actualValueTorqueCrankshaft` (raw 4095 invalid) —
  **the same two signals as MOST `05.00` `0xCD0` `EngineSpeed2` and `0xCD1`
  `ActualValueTorque2`**, carried by SOME/IP instead of MOST. INFERENCE: the `×0.25 rpm` scale
  and the `4095 = invalid` sentinel are a good first hypothesis for the MOST payloads of those
  two functions; a `05.00.CD0.1` ring read against the cluster tacho would settle it.
* **`robertnisipeanu/mgu-store`** (`mgu-render`, GPL-3.0) — the renderer, for reference only.

## 16. Research-stage and support projects

* **`robbo73/BMW-NBT-Evo-Project`** <https://github.com/robbo73/BMW-NBT-Evo-Project>. Live and
  extremely methodical: an M140i (B58) owner building a native iDrive dashboard with *"everyday
  operation without a laptop, Bluetooth dongle, or ENET adapter"* — the same goal as ours.
  **Head unit:** NBT Evo, `HmiMain3D` on `hu-omap` (2× Cortex-A15 ~1.5 GHz, 4 GB), SSH on
  `hu-jacinto` (Cortex-A8, 256 MB) — our topology. **Mechanism:** *"using BMW RHMI for the
  screen and **CDS as the candidate telemetry route**"*. Status is an explicit, documented
  **failure to get there**: vehicle library-loading tests and HMI activation are **paused after
  observed head-unit restarts**; a candidate plugin loads and exposes `pluginAppInfo` in a
  standalone QNX probe then crashes during exit (a cross-runtime shutdown path where QNX's
  stream destructor calls GNU's and passes address `8` to the allocator); loading stock
  `AppFramework` alone also faults; HMI initialisation, live `engine.RPMSpeed` updates and an
  RPM display all **remain unverified**. Its value to us is threefold:
  (a) **`docs/2026-11-27-cds-property-catalog.md` + `docs/cds-properties.txt` + `.csv`** — all
  **263** distinct names registered by *that* vehicle's `libhmiremoting.so`, with per-entry
  static evidence, and the right caveat attached: *"Registration does not establish live
  delivery or availability"*;
  (b) a **read-only native cache reader** (`tools/native-cache-reader/`, Python, 89 offline
  tests, installs nothing and restarts nothing) that found the native `engine.RPMSpeed`
  provider and its raw-to-RPM conversion by static analysis, then **failed to find a valid
  value on the car**: the engine-speed cache was invalid both engine-off and at ~700 rpm idle,
  and in the provider's property/state inspection **no RPM entry existed** although its function
  block was active, engine-off and at idle alike;
  (c) a separate **Sports Displays closed/open RPM cache comparison** (`docs/2026-11-27-
  sports-displays-rpm-observation.md`) that reproduced the same result with the Sport screen
  open — same provider, absent RPM property, invalid cache — while noting it *"did not inspect
  the separate power/torque proxies or issue a CDS subscription"*, which is precisely the gap
  §13 fills.
  It also reviewed our upstream (`docs/2026-11-27-frezzzer-id6-review.md`) and
  `ShiftDeck` (`docs/2026-11-27-shiftdeck-integration-assessment.md`), confirming
  **our exact framework pair is listed** in its compatibility table and that packaged ShiftDeck
  passes 50 function-prefix plus vtable checks against its captured pair, while noting
  *"its MOST transport is implemented but OBD RPM over that path remains unverified on the car;
  some same-pair HMI freezes are reported"*. **This is the one project to read before our next
  car session** — it has already paid the cost of several of the experiments we would otherwise
  run.
* **`vandelayautollc/nbt-evo-toolkit`** <https://github.com/vandelayautollc/nbt-evo-toolkit>.
  Reverse-engineering notes and tooling for **NBT EVO** (`HU_NBT2`), explicitly scoped to an
  owner working on their own car; it ships method, validators and format specs but **no
  manufacturer data**. Capabilities: `coding` (read/change coding and reproduce the **coding
  signature** so changes survive a reboot — fully worked), `fsc` (read/mint/apply feature codes
  under your own trust anchor), `flash_and_patching` (`OPT_DEBUG`, `.swdl` patch authoring,
  the fsc blobB swap), `qnx_dev` (QNX/ARM toolchain plus an **ABI gate**), `plugins`,
  `vehicle_models` (custom 3D car models). Its `capabilities/plugins/docs/` 00–18 is the best
  plugin-framework reference in existence (§12), including `03-descfile-xml-reference.md`,
  `15-graphics-gauges-and-images.md` (the sport-display trace), `16-3d-rendering-and-surfaces.md`
  (which confirms `raBoolModel`, `raChartModel`, `raDataModel`, `raDataRequestModel`,
  `raGaugeModel` all exist as DescFile model types), `17-coding-data-path.md`,
  `14-signing-and-coding.md` (**a stock unit enforces no signature on plugin load — the loader
  links no cryptography, confirmed on-car**).
* **`untoco/nbt_evo`** <https://github.com/untoco/nbt_evo>. Russian-language, early stage:
  ENET diagnostics, ARM32 QNX cross-build, local Ghidra + REA in Docker, Ansible environment,
  macOS *Bavarian* temporary-SSH integration. Its `docs/facts.md` is a model of epistemic
  discipline (every claim with source and limits) but records **no plugin or car-data result
  yet**: HU identified over ENET as `HWEL 00002fc3 / 001.004.001`, matched to BMW SIB 65 15 19
  column **ID5/ID6 NBTEVO** (designation HU-H2); positive UDS `0x71` responses to routines
  `FD2E`, `FD2F`, `FDAC` observed while passively recording the official Bavarian SSH client;
  *"Успешного входа и запуска нашего кода на HU в опубликованных результатах нет"* — **no
  successful login or own-code execution on the HU yet**; the OABR connector is unconnected on
  that car. Watch it for the Bavarian/SSH routine numbers.
* **`tom-pryor/nbtapps`** <https://github.com/tom-pryor/nbtapps>. An **app store** for NBT Evo
  ID6: an on-car **Agent** plus an Android phone app that pairs with a code shown on the HMI,
  verifies signatures and installs `.nbtpkg` packages **wirelessly**, no ENET or OBD adapter.
  Distribution infrastructure, not a data path. Its issue #23 is a useful compatibility data
  point: on `NBTevo_Y24073J` the Agent exits at start because **there is no
  `/opt/hmi/ID5/data/ro/Plugins` folder** at all.
  `wujiaming109/id6-dashboard-nbtpkg` packages our upstream's four plugins
  (BoostDeck 100, EngineCodes 102, MhdMaps 103, ShiftDeck 104, all `Etch`) as an `.nbtpkg` from
  commit `79001aaa`, redistributed unmodified; `tom-pryor/nbtapps-packages` is the index.
* **`TheoneLT83/EvoTools`**, **`FreZZZeR/evocode`** — clean-room coding (`BMWSigVerify`), FSC
  owner-CA activations, `OPT_DEBUG` root over ENET/HSFZ, pure-stdlib Python.
* **`Yalozo/nbt-aad-usb-tools`** (Russian) — the installer worth reading for its **PF rule**
  handling and its `hu-jacinto → hu-omap` `on -f` hop; its issue #1 (`umask 077` leaving
  `Plugins` at mode 0700 on a first install) is exactly the class of bug that makes a plugin
  silently not load.
* **`NBTFoundry/nf-doom`**, **`walnut`'s DOOM/Quake/emulators**, **`nf-gauges`** — applications
  on the platforms above; `nf-gauges` is the only one that touches car data and it uses the
  manager's bridge (§6).

## 17. Where the knowledge is written down — a reading order

1. `vandelayautollc/nbt-evo-toolkit` → `capabilities/plugins/docs/06-runtime-api-reference.md`,
   `15-graphics-gauges-and-images.md` §5.1, `02-manifest-format.md`, `05-cxx-abi-and-data-types.md`.
2. `NBTFoundry/manager` → `docs/head-unit-interfaces.md`, `docs/most-functions.tsv`,
   `docs/car-data-properties.tsv`, `docs/most-params.md`, `docs/engine-diagnostics.md`,
   `docs/bridge-design.md`, `docs/most-bridge.md`, `docs/diag-bridge.md`,
   `docs/car-diagnostics.md`.
3. `robbo73/BMW-NBT-Evo-Project` → `STATUS.md`, `docs/2026-11-27-cds-property-catalog.md`,
   `docs/2026-11-19-property-state-vehicle-results.md`,
   `docs/2026-11-27-sports-displays-rpm-observation.md`, `tools/native-cache-reader/README.md`.
4. `an95ew/ID6-Extended-HUD` → `docs/EXTENDEDHUD.md`, `native/plugin/cds.txt`, `docs/MOST.md`.
5. `Sq00ky/Supra-iDrive6-Android-Auto` → `milestone-7/src/car/*.hpp`,
   `milestone-7/rhmiapp/nbt_aad_app.cpp`, `coding-requirements.md`, issues #84/#86/#103/#181.
6. `walnut-engineering/nbt-evo-homebrew` → `projects/nbt-dsi-toolkit/PROTOCOL.md` + `README.md`.
7. `inotbarnacle/iDriveDeck` → `source/docs/COMPATIBILITY.md`, `MOST.md`, `SIGNALS.md`,
   plus the issue tracker (per-car evidence).
8. `CallMeLewis/EntryNav-Apps` → `src/gauge_core.c`, `install/firewall.rules`.
9. `BimmerGestalt/BMWConnectedAnalysis` → `docs/cds.md`, `docs/rhmi-*.md`, `docs/protocol-bcl.md`.
10. `deathwalker80/nbt-evo-apps` → `README.md` (the SportTest car-run table).
11. Blog: *Inside BMW's NBT EVO ID6: Reverse Engineering the Infotainment System*,
    <https://davidpetric.com/2025/06/23/bmw-nbt-evo-id6-system-dump-analysis/> — a system-dump
    walkthrough, not consulted for any claim above.

## 18. Searches run, and what was *not* found

English, Russian, German, Polish and Chinese queries were run against GitHub and the open web
for NBT Evo / ID6 plugin work, `bmw::PluginApp`, `libAppFramework`, `libCoreFramework`,
`hu-jacinto`, `hu-omap`, `ID5/Plugins`, `startJSApp`, `/dev/shmem` producers, CDS and MOST.

* **No project patches the HMI's own XML or menu structure.** Every ID6 project without
  exception adds a *new* folder under `Plugins/` with its own `.manifest` and DescFile `.xml`.
  Nothing edits an OEM DescFile, `hmigen_generationrules.pbg`, or the HMI binary. The only
  things anyone modifies outside their own folder are: a **firewall rule file** (EntryNav-Apps
  `/etc/firewall/`, NBT-AAD's PF rules), **coding** (`A4A`/`REMOTE_HMI` for NBT-AAD;
  `ENTWICKLER_MENUE` for the engineering menu), and **`gateway-ip.txt`** under `/var/opt`.
  The relevant finding is that nobody needs to: `ManagedPluginApp` discovers the folder, and
  a stock unit enforces no signature on load.
* **No ID6 project screen-scrapes another app.** The nearest thing is reading CDS
  `hmi.graphicalContext` to learn which iDrive screen is up (NBT-AAD, car-verified), used for
  stepping aside from the reverse camera, not for data.
* **The language-specific work exists but is tooling, not new interfaces.** Russian:
  `Yalozo/nbt-aad-usb-tools`, `untoco/nbt_evo`, `TheoneLT83/EvoTools`, plus a Drive2 build log
  for a MINI F55 install. Italian: the whole `deathwalker80` family. Polish: `MGD4096`'s gauge
  apps (Polish UI, "KM" for PS). Chinese: `wujiaming109`'s repackaging and the zh-CN/zh-TW
  translations of the MGU projects. German: `MPunktBPunkt/technology-audit`. **None of them
  reaches a vehicle interface the English-language projects do not**, which is itself worth
  recording — the expectation that an untranslated community had a better data path is not
  borne out.
* **CIC/NBT retrofit communities** (bimmerpost `f30`/`f15` threads, car1337.com) document
  coding, FSC and asset replacement, not internal data interfaces. The one CIC software project
  (§14.7) found that both the data-model and the CDS paths fail to deliver on that generation.
* **Nothing found reads an OBD dongle or an external CAN interface from the head unit.** Every
  project either uses the head unit's own diagnostic path (HSFZ or the MOST tunnel) or a phone.

## 19. Concrete next experiments, in cost order

Each is one car session with the dongle fitted, and each is cheap because `05.00` is already
registered on our ring.

1. **`--mfn 05.00.C7B.1` and `05.00.C7A.1`, engine running**, compared against the cluster's
   Sport Display power/torque needles. Expected: two adjacent percentage bytes (torque then
   power, `0xFF` invalid) and a scale pair. Settles the `+0x78`/`+0x79` inference and gives us
   power and torque with **no DME and no dongle contention**.
2. **`--mfn 05.00.CD0.1` and `05.00.CD1.1`** against the tacho, with `×0.25 rpm` and
   `4095 = invalid` as the first hypothesis from §15. Gives RPM and crankshaft torque the same
   way.
3. **`--mfn 05.00.CB8.1`, `05.00.CE8.1`, `05.00.CC3.1`** — coolant, oil, injection volume.
   The first two cross-check against the DIDs we already trust, which calibrates the ring path
   itself; the third is the unknown worth having.
4. **Implement the Notification `Set`** (control `1`, our own device address, four function ids
   per message) for whichever of 1–3 returned live values, and measure the arrival rate against
   our 370 ms-per-`Get` ceiling. §13 has the exact byte layout and the retry policy.
5. **Re-check the CDS subscription with a non-zero interval limit** — pass `50` the way
   ID6-Extended-HUD does, on `engine.RPMSpeed` alone, and see whether a payload arrives. If it
   does, the "3 payloads ever read" problem is a subscription-parameter bug, not a car
   limitation. Compare our call sequence against `nbt_aad_app.cpp`'s posted-`Runnable` pattern
   (subscribe ~1.5 s after `onInit`, from the UI thread, keyed by property name).
6. **Run `evo_sblist` / `evo_sbmap`** (read-only, installs nothing) and diff the DSI interface
   list against `DSYSMOSTServer` — the only genuinely unexplored bus in the landscape.
