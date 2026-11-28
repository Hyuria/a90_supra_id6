# iDrive 7 / MGU and SOME/IP: what the ID7 world does, and what transfers to NBT Evo ID6

Scope: the MGU (iDrive 7) project landscape and SOME/IP on the BMW G platform, and whether any
of it is usable on this car's NBT Evo ID6 head unit. Other agents cover ID6 projects, CDS
property names and the vehicle CAN bus; this document deliberately stops at the boundary of
those.

Research date: 2026-11-27. Every claim carries a URL, and code claims carry a repo path and
line. Inferences are labelled `INFERENCE:` with the evidence that would settle them.

---

## 0. The answer first

**The ID7 world's data mechanisms do not give us the missing signals, and the one mechanism that
would is the one we already have and that is already failing.**

Three findings, in order of how much they close off:

1. **The MGU does not get the missing signals over SOME/IP either.** Every MGU app that shows
   intake air temperature, boost, rail pressure, ignition timing, misfires or gearbox
   temperature reads them with **UDS `$22` to the DME at ECU `0x12`** — the same service, the
   same ECU, the same request we are already issuing. Their SOME/IP catalog (591 interfaces)
   carries rpm, oil/coolant temperature, torque, sport-display boost, pedal angle, tyre data and
   accelerations, and *none* of the twelve signals on our missing list. So there is no SOME/IP
   recipe to port: the thing worth porting from MGU is their **DID table**, not their transport.
   (§2.3, §3.2)

2. **NBT Evo *does* have a live SOME/IP stack on the G-platform Ethernet backbone** — this is
   the one place where my prior assumption was wrong, and it is now settled by primary sources
   including captures from an actual A90 Supra. `someip_sddaemon` and
   `someip_enhtestability_server` run on the Supra's head unit; `/etc/someip/services.conf` maps
   25 CommonAPI services to SOME/IP service IDs; the head unit subscribes to event groups over
   `160.48.199.x` (our vlan73). **But its service catalog has no powertrain, chassis or CDS
   services at all.** It is HMI/cluster/telematics/camera plumbing: the remote instrument
   cluster, the gateway's comfort function, the KAFAS camera's road model, the telematics unit's
   GPS. Subscribing to it is feasible and nobody has done it; it would not yield a single missing
   signal. (§4)

3. **BMW CarData is ruled out on three independent grounds**: its 294-descriptor public
   catalogue contains exactly three engine descriptors (coolant temperature, ignition state,
   engine on/off) and none of the missing twelve; the REST API is capped at 50 requests per day;
   and the car is a Toyota with no BMW ConnectedDrive registration. (§5)

**What is actually worth taking from this research:** the `F4xx` DID convention (§2.3), the
ethanol DID `550D` (§2.4), and the MGU's documented handling of a *shared, busy* diagnostic
transport (§2.2, §6.2) — which is the same failure class as our `0x21` / `0x25`.

---

## 1. How the MGU gets vehicle data at all (the architecture the apps build on)

Everything in this section is from
[cauliflowermossgrape/idrive7-apps](https://github.com/cauliflowermossgrape/idrive7-apps)
§4 "How the head unit works", which states its own provenance: "Everything here was learned
from a running unit."

| | MGU (iDrive 7) | NBT Evo ID6 (this car) |
|---|---|---|
| CPU / OS | Intel Apollo Lake x86-64, Linux 4.14, systemd | OMAP5 + Jacinto, QNX 6.5 (`hu-omap` / `hu-jacinto`) |
| Main internal bus | **SOME/IP (vsomeip)**, with joynr RPC on top | **DSI / MOST** (`most` + `NBTCarHU`), plus a limited SOME/IP stack (§4) |
| App platform | OAP (Online Apps Platform), Node.js 8 per app, uid 12203+ | no equivalent |
| Vehicle data to apps | SOME/IP **field notifications** | CDS in-process API; MOST ring FBlocks |
| Diagnostics to other ECUs | TASU SOME/IP service inside the head unit (§2.2) | MOST→gateway tunnel / HSFZ |
| HMI | `HmiMain3D`, RAMSES 3D renderer | `HmiMain3D` too, but RAMSES 19 is MGU-only; ID5/6 uses QNX Screen + LayerManager |

The MGU's statement of its own stack:

> "**SOME/IP** (vsomeip) is the main bus. Every service, in the head unit or anywhere in the car,
> is described in one catalog on the unit, `/etc/oap/someip/someip-interfaces.json` […] Vehicle
> data such as rpm, speed, temperatures and accelerations arrives as SOME/IP field
> notifications."
> — [README.md §4.2](https://github.com/cauliflowermossgrape/idrive7-apps#42-software-stack)

That single sentence is the architectural difference. On the MGU, vehicle data is SOME/IP. On
NBT Evo it is MOST FBlock properties, confirmed independently by an emulator author who traced
the NBT Evo `most` process:

> "no hardware ele conecta por TCP (porta **5555**, endereço em `$IPC_IP_ADDRESS`; o
> `starter.cfg` define `160.48.199.249`, o outro processador 'J5') ao subsistema MOST, e esse
> caminho carrega as mensagens de controle do MOST (**é por onde o HMI recebe o carro**)"
> — [herrbimmer/IDEmu `docs/V850.md:60-62`](https://github.com/herrbimmer/IDEmu/blob/main/docs/V850.md)
> ("that is how the HMI receives the car")

and in its own limits list:

> "o CAN e o GPS chegam ao guest […] mas o HMI **não** os consome: o iDrive recebe dados do carro
> por DSI/MOST (`most` + `NBTCarHU`)"
> — [IDEmu `docs/ARQUITETURA.md:47`](https://github.com/herrbimmer/IDEmu/blob/main/docs/ARQUITETURA.md)

---

## 2. The MGU project landscape, mechanism by mechanism

Index used as the starting point:
[FidelisClayton/awesome-bmw-mgu](https://github.com/FidelisClayton/awesome-bmw-mgu) (labels
checked 2026-11-06). ~45 projects listed; I read the mechanism of every distinct one. They
reduce to **six** mechanisms, not forty-five — almost all the apps are the same two mechanisms
in different clothes.

### 2.1 Root access: ENET + UDS routine control (one project, everyone depends on it)

**[cauliflowermossgrape/idrive7-8-ssh-root](https://github.com/cauliflowermossgrape/idrive7-8-ssh-root)**
(635★). Enables root SSH on MGU ID7 / ID8-BDC3 / ID8-BCP entirely over the ENET diagnostic
interface. Mechanism, from its own "What it does" section:

- Flashes a ~131 KB VIN-bound debug package (dev CA certificate + debug-mode binaries).
- `enable` enrolls the unit identity: "`31 01 A6 71` challenge, generated certificate,
  `31 01 A0 FD` install, `22 17 2A` readback" — repeated five times back to back.
- `close` stops the service with `31 02 A0 FD`.
- "Everything runs against the gateway at `169.254.254.36:6801` by default; the gateway is found
  automatically via UDP broadcast."
- The flash "wipes its coding / CAFD definitions" and Digital Key pairings.

Root SSH is authorised against **one fixed key baked into the flashed debug image**
(`data/assets/05_SSH_ROOT_KEY.pem`); the enrollment key is only the access gate for the
`A6 71` / `A0 FD` handshake, so a per-car unique login key "is therefore **not possible** at
enrollment time".

Derivatives, all the same mechanism with a different front end:
[ALMSTRA/mgu-assistant-2](https://github.com/ALMSTRA/mgu-assistant-2),
[statist1c/MGU-iDrive7-8-Root-Companion](https://github.com/statist1c/MGU-iDrive7-8-Root-Companion)
(Android), [nic0pane/mgu-unified-manager](https://github.com/nic0pane/mgu-unified-manager),
[IvanBiondi/mgu-assistant](https://github.com/IvanBiondi/mgu-assistant),
[Wallezy/mgu-setup-skills](https://github.com/Wallezy/mgu-setup-skills).

**Transferability: no, and irrelevant.** The routines, the debug image and the `169.254.254.36`
gateway address are MGU-specific; this car already has root (`root@169.254.199.99`) by a wholly
different route. I found **no MGU jailbreak work that touches NBT Evo**, and no NBT Evo
equivalent in the MGU ecosystem. (The A90 route is documented separately at
[Sq00ky/Supra-Headunit-RE](https://github.com/Sq00ky/Supra-Headunit-RE) — a paid third-party
feature-code unlock, not a flash.)

### 2.2 UDS over TASU — how every MGU app reaches the DME (the central mechanism)

This is the mechanism behind every MGU app that shows a signal we are missing. The MGU head unit
*is* a diagnostic gateway, exposed to apps as a SOME/IP service:

> "The head unit is a diagnostic gateway: the SOME/IP service
> `com.harman.infotainment.systemfunctions.tasu.tasu.InternalTasu` sends **UDS requests** to any
> control unit (or to all of them via the functional address `0xDF`). Replies come back as
> events. BMW's own diagnostic job list on the unit uses the same requests."
> — [README.md §4.5](https://github.com/cauliflowermossgrape/idrive7-apps#45-diagnostics)

The wire detail, from
[`kit/runtime/diag.js:1-20`](https://github.com/cauliflowermossgrape/idrive7-apps/blob/main/kit/runtime/diag.js):

```
 *   request : sendTasuRequest{ sourceAddress 0xF2, targetAddress (0xDF = all ECUs),
 *             serviceID, subroutineID 0, udsData = the bytes after the service id }
 *   reply   : event sendTasuResponse{ udsResponse, errorCode }.
```

- Interface `com.harman.infotainment.systemfunctions.tasu.tasu.InternalTasu`, instance
  `SystemFunctionsInternalTasuInst1`, tester address `0xF2`, functional address `0xDF`
  (`diag.js:17-20`).
- Reply frame: 9-byte header, `[2] == 0x7F` means rejected by the transport with the code in
  `[4]`, `[6]` is the answering ECU's address, the UDS reply starts at `[9]` (`diag.js:9-12`).
- `0x7F xx 0x78` is response-pending and the pending timeout is 10 s (`diag.js:13`,
  `diag.js:131`).

**The part that matters to us — the transport is shared and gets busy.** `diag.js:72-76`:

> "The transport turns requests away while it is still busy with an earlier one (e.g. a second
> functional request a few seconds after the first: `APP_REQUEST_TEMPORARILY_NOT_ACCEPTED`), so
> such a verdict is retried a few times with a growing pause (busyMs x 1, 2, 3, 4: 1, 2, 3, 4 s)."

and `diag.js:112` / `diag.js:173-175`:

> "every app gets every frame: only this service's answer (or refusal) is a reply"
> "accept(uds) for physical(): every app gets every frame from the ECU (car_vitals polls the
> DME), so only this request's positive reply with its echo, or a refusal of this service, is the
> answer."

So the MGU ecosystem hit, and engineered around, exactly our failure mode: several requesters
sharing one diagnostic path, with refusals when it is busy and foreign frames on the return
path. Their answer is (a) a bounded exponential back-off on *busy verdicts only*, and (b) a
per-request `accept()` predicate that matches the positive-reply SID and the echoed request
bytes (`ECHO = {0x10:1, 0x11:1, 0x27:1, 0x22:2, 0x2E:2, 0x2F:3, 0x31:3}`, `diag.js:172`) so a
neighbouring requester's answer is never mistaken for ours.

**Transferability: the service does not transfer; the discipline does.** There is no
`InternalTasu` on NBT Evo (QNX, no vsomeip, and nothing in the ID6 service catalog resembles it —
§4.2). But the back-off-on-busy-only rule and the echo-matching `accept()` predicate are
transport-independent and apply directly to the MOST tunnel. Note the distinction the issue
thread drew: `0x21` is congestion and should back off, `0x25` means the gateway forwarded and
the target stayed silent, which is **not** congestion
([iDriveDeck #130](https://github.com/inotbarnacle/iDriveDeck/issues/130)) — treating the two
alike is what the MGU code also avoids.

### 2.3 The DID table: BMW DMEs answer OBD-II PIDs as `F4xx` identifiers

This is the single most useful transferable finding in the whole survey, and it comes from
config, not code, so it is directly readable. From
[`apps/car_vitals/app.json`](https://github.com/cauliflowermossgrape/idrive7-apps/blob/main/apps/car_vitals/app.json),
`config.dme.comment`:

> "Intake / fuel values from the engine unit (DME, ecu 18 = 0x12) with UDS 0x22. **F4xx = the
> standard OBD PIDs (F40F = PID 0x0F)**; a candidate with \"obd\" instead of \"did\" asks for the
> same PID with OBD service 01 (some engine units refuse the F4xx identifiers with NRC 31).
> Candidates are tried in order; the first plausible one wins."

The convention is `0xF4` concatenated with the OBD-II PID. Against our missing list, with the
candidates the MGU apps actually ship (all to ECU `0x12` unless stated):

| Our missing signal | MGU candidate(s) | Scaling as shipped |
|---|---|---|
| Intake air temperature | `22 F40F`; `22 F477` (charge-air cooler, bank1 sensor1, byte 1); OBD `01 0F` | `raw − 40 °C` |
| MAP / boost | `22 F487` (MAP sensor A, bytes 1-2); `22 F40B` (MAP, 1 byte kPa, caps at 255); `22 F470` (PID 0x70 boost control, actual at byte 3) | `×0.03125 kPa` for F487/F470; `×1 kPa` for F40B |
| Boost target | `22 4AB0` (BMW setpoint, absolute) then `22 F470` byte 1 | `4AB0`: `hPa = raw × 10 / 256` |
| Boost actual (BMW DID) | `22 580B` | `hPa = raw × 10 / 256` |
| Barometric pressure | `22 F433`; OBD `01 33` | `kPa`, 101.3 when unavailable |
| Rail pressure | `22 F423` (gauge, 10 kPa/bit); `22 F459` (absolute) | `×0.1` |
| Low-pressure fuel | `22 F40A` (3 kPa/bit); `22 F422` | `×0.03` / `×0.00079` |
| Ignition timing | OBD `01 0E`, or `22 F40E` | `×0.5 − 64` °BTDC, cylinder 1 |
| Air charge target / actual | `22 480C` / `22 5813` | `% = raw × 0.75/32` / `% = raw × 0.75` |
| Gearbox / ATF temperature | EGS ECU `24` (`0x18`): `22 6000` (ZF 8HP `GSZFBCE _GETRIEBEOELTEMPERATUR`, `raw − 40`, read on a G22); `22 DA12` (`raw − 48`, forum-sourced, unconfirmed) | — |
| Misfires per cylinder | OBD service 06, MID `A2` = cyl 1, `A3` = cyl 2 …, TID `0C` = this driving cycle; UDS-only DMEs asked `22 F6A2…` | counts |
| Catalyst temperature | **not shipped** — but PID 0x3C ⇒ `22 F43C` by the same convention. `INFERENCE:` untested on any car in this survey. Confirm by reading `22 F43C` and comparing against OBD `01 3C`. |
| Lambda | **not shipped** — PIDs 0x24-0x2B ⇒ `22 F424`…`22 F42B`. `INFERENCE:` same convention, untested. Our car already has `5889` working, so this matters less. |
| Fuel trims | **not shipped** — PIDs 0x06/0x07 ⇒ `22 F406` / `22 F407`. `INFERENCE:` untested. |
| MAF | **not shipped** — PID 0x10 ⇒ `22 F410`. `INFERENCE:` untested. |

Caveats I would not skip:
- These were read on MGU-era G cars with **Bosch MG1 / DME8** engine computers for B48/B58/S58
  (the Engine Config app's own scope statement, `apps/live_adjustments/README.md`). Our B58 is
  Gen 1 (`DME8FF_R`, which is also the variant the Live Data app ships decoding for).
  `INFERENCE:` the `F4xx` PID-mirror range is a generic OBD compliance feature and should be
  present on any OBD-II-certified DME including ours, while the BMW-native DIDs (`4AB0`, `580B`,
  `480C`, `5813`) are variant-specific. What would confirm it: reading `22 F40F` and `01 0F` on
  our car and comparing both against the known-good `580F`.
- The app is explicit that these are candidate lists tried in order, and that "some engine units
  refuse the F4xx identifiers with NRC 31" — i.e. `7F 22 31` on an `F4xx` DID is expected
  behaviour on some DMEs, not a transport failure.
- `DA12` is the DID our own profile already records as unusable here, because it lives on the EGS
  and the MOST tunnel will not carry EGS requests. `6000` is on the same ECU and has the same
  problem. Nothing in the MGU world changes that; see §6.3.

### 2.4 Ethanol content, and what MHD does

**[alexpereap/pereaperformance-idrive7-apps](https://github.com/alexpereap/pereaperformance-idrive7-apps)**,
app `perea_mhd_flex`. Captured on "one car (G-series MG1 B58 gen2, MHD 5.41)". From
[`apps/perea_mhd_flex/README.md`](https://github.com/alexpereap/pereaperformance-idrive7-apps/blob/main/apps/perea_mhd_flex/README.md):

- **`22 55 0D`** — "the alcohol percentage the DME itself believes the fuel has (**any ROM**)",
  scaling `100/255 %`. This is the one that matters to us: a plain `$22` read on the DME, not a
  tune-specific address.
- `22 59 49` / `22 59 4A` — DME tank halves, 0.5 L each; `22 58 3B` — whole tank, 1 L.
- The MHD-specific path uses **`2C` dynamically-defined identifiers by memory address**
  (format `14`: 1-byte size, 4-byte address) on `F303`, falling back to `F301`, then reads
  `22 F3 03`. It notes "**`0x23` ReadMemoryByAddress is refused** on this DME (`7F 23 10`)" and
  that "the DME forgets the definition at an ignition cycle (then `22 F3 03` answers
  `7F 22 31`)".

**Transferability: `550D` yes, worth trying; the MHD address path no.** `550D` is an ordinary
`$22` read on ECU `0x12`, exactly like the DIDs that already work on our car. The `2C`/`23` path
is already known-refused through our gateway, which is consistent with this project's own
finding that `23` is refused by the DME itself; and the MOST tunnel caps a request at 16 bytes,
so a `2C` definition would fit only ~3 DIDs per call even if it were accepted.

### 2.5 The app platform and the renderer (what makes MGU apps *possible*, and what has no analogue)

Mechanism, from [README.md §4.3-4.4](https://github.com/cauliflowermossgrape/idrive7-apps#43-the-app-platform-oap):

- `oapcontroller.service` starts **MainApp** (`/usr/lib/oap-mainapp`, Node.js, uid 12201), which
  installs and supervises every app; each app is an npm-style package in
  `/var/opt/public/oap/oap_<uid>/` running as its own Linux user.
- **"At install MainApp generates the app's SOME/IP config (`someipInterfaces/*.json`) and access
  list (`acl.json`) from its `manifest.json` and the catalog. An app can only reach the services
  and fields its manifest asks for."** This is the access-control model: a declarative manifest
  checked against `/etc/oap/someip/someip-interfaces.json`.
- **Provisioning gates visibility**: a BMW-signed `ProvSigned.xml` lists which apps the car may
  use; the kit adds a fallback because the file is signed.
- Drawing is **Remote HMI (RHMI)**: an app ships a *description* of BMW widget templates and
  pushes values into them. Custom graphics officially means "draw a PNG in JavaScript and hand it
  to the HMI", which "tops out at a handful of frames per second: on the head unit's Atom CPU,
  just compressing one 1600 × 520 PNG takes about 60 ms".
- The community's answer is **`mgu-renderd` / `mgu-render`**: a C service on OpenGL ES 2 that
  takes a few KB of drawing commands per frame over a Unix socket and composites on its own
  layer above the HMI at 60 fps
  ([mgu-store `native/mgu-render/README.md`](https://github.com/robertnisipeanu/mgu-store/tree/main/native/mgu-render)).

Install/update plumbing: **[robertnisipeanu/mgu-store](https://github.com/robertnisipeanu/mgu-store)**
(1016★) is the on-screen app store; `deploy/unit/mgu-deploy.sh` → `mgu-deploy.js` is "the
installer itself", running on the unit as root under its Node 8, with snapshots and rollback
([`deploy/README.md`](https://github.com/robertnisipeanu/mgu-store/blob/main/deploy/README.md)).
Everything the updater downloads goes through `/var/opt/mgu-deploy/mgu-deploy.sh install`.

**Transferability: no.** OAP, MainApp, RHMI, the manifest/ACL generator, `mgu-render` and
`mgu-deploy` are all Linux + systemd + vsomeip + Winston/Wayland. NBT Evo is QNX 6.5 with
QNX Screen and the DSI/MOST component model. These are different machines, and this is the
category where conflating them is easiest and least excusable.

### 2.6 Cluster and HUD rendering: RAMSES + DCSM (and the best-documented BMW SOME/IP service in the open)

**[robertnisipeanu/idrive-apps](https://github.com/robertnisipeanu/idrive-apps)** `native/cluster-render`
is "the head unit's one custom RAMSES participant and display client (Dcsm2 on iDrive 7, RAMSES
27's DCSM on iDrive 8)". Apps send frames over a socket; the service asks the cluster to display
a RAMSES scene in a display slot. Targets on ID7: `map` slot `0x100` 1088×480, `panel` slot
`0x203` 1920×720, `hud` slot `0x323` 800×480
([`native/cluster-render/README.md`](https://github.com/robertnisipeanu/idrive-apps/blob/main/native/cluster-render/README.md)).

Its [`dcsm/DCSM.md`](https://github.com/robertnisipeanu/idrive-apps/blob/main/native/cluster-render/dcsm/DCSM.md)
is a **published, evidence-labelled SOME/IP service interface description** — the only proper
one I found for any BMW service. Marked VERIFIED ("read from the unit's interface definitions,
configuration or binaries […] seen in a vsomeip trace from the car, or observed on the car"):

- Service `de.bmw.infotainment.dcsm.Dcsm2`, **service `0xB05F`**, instance 1, interface version
  1.0, all methods and events **reliable (TCP)**, no registration method.
- Methods `0x0001 reqFetchContent`, `0x0002 reqMapContent`, `0x0003 reqUnfetchContent`,
  `0x0004 reqUnmapContent`, `0x0005 heartbeat`, `0x0006 reqSlotStatusUpdate`.
- Events `0x8007 fetchStatusChange`, `0x8008 mapStatusChange`, `0x8009 slotStatusChange`, all in
  **eventgroup 1**.
- Encoding: "**CommonAPI SOME/IP 3.1.12 serialization, big-endian, no padding**; each struct is
  its members in order, with no length field."
- "The events are plain events, not fields, so a subscriber gets no initial value."

It runs on the unit's own `libvsomeip3 3.1.34` and links against the unit's `libramses 19.0.14`
(`abi/ABI.md` reconstructs that ABI from the binary at
`/usr/lib/libramses-shared-lib-wayland-ivi-egl-es-3-0.so.19.0`).

The dozen-odd cluster/HUD apps —
[bimmer-lab/apps](https://github.com/bimmer-lab/apps),
[eroobeeroo/idrive7-apps](https://github.com/eroobeeroo/idrive7-apps) (Cluster Info: oil and
coolant temperature, boost, rpm, torque over the Waze map),
[kxrxh/bmw-clusters-mgu](https://github.com/kxrxh/bmw-clusters-mgu),
[PenguinDukeYDAuto/idrive7-EVAHUD](https://github.com/PenguinDukeYDAuto/idrive7-EVAHUD),
[cruzen991/Cluster](https://github.com/cruzen991/Cluster),
[sergshamiryan/mgu-gear-cluster](https://github.com/sergshamiryan/mgu-gear-cluster),
[JustAnotherPU/waze-hud](https://github.com/JustAnotherPU/waze-hud),
[Vizualyse/idrive-apps](https://github.com/Vizualyse/idrive-apps),
[isaakbruno2/carplay-map-cluster](https://github.com/isaakbruno2/carplay-map-cluster) —
are all consumers of `cluster-render` (or patchers of the CarPlay binary). None introduces a new
data mechanism.

**Transferability: no, and the architectural reason is clean.** The MGU is a RAMSES/DCSM
participant and the cluster is a RAMSES *display client* over the Ethernet backbone — the head
unit publishes scene graphs and the cluster composites them. NBT Evo's HMI is not a RAMSES
participant on ID5/6 (IDEmu replaces "Gerenciador de tela QNX Screen / LayerManager (ILM)" for
ID5/6, and `libramses` appears only in its iDrive 7/8 work —
[`docs/ARQUITETURA.md`](https://github.com/herrbimmer/IDEmu/blob/main/docs/ARQUITETURA.md),
[`docs/OUTRAS_GERACOES.md`](https://github.com/herrbimmer/IDEmu/blob/main/docs/OUTRAS_GERACOES.md)).
This car's cluster/HUD path is a different thing entirely — a MOST HUDTerminal bitmap transport,
as the one project that has actually done it on an A90 found (§6.4).

### 2.7 Everything else

For completeness, so this is a survey and not a sample. None of these adds a data mechanism:

- **Diagnostic read/write apps** using §2.2 TASU: Fault Scanner (`19 02 <mask>` by status mask,
  `14 FF FF FF` to clear, `22 F1 50` for the SGBD index),
  [arefahmad/idrive7-apps](https://github.com/arefahmad/idrive7-apps),
  [aurelmarius/bmw-apps](https://github.com/aurelmarius/bmw-apps),
  [pinguinooo/idrive7-apps](https://github.com/pinguinooo/idrive7-apps),
  [dzooky/bmrmodz](https://github.com/dzooky/bmrmodz),
  [benspa900/mon-vitals-idrive7](https://github.com/benspa900/mon-vitals-idrive7),
  [nickgcode/idrive7-apps](https://github.com/nickgcode/idrive7-apps),
  [DimonPrograms/dimonprograms-apps](https://github.com/DimonPrograms/dimonprograms-apps),
  [WoodyCode23/woody-apps](https://github.com/WoodyCode23/woody-apps),
  [alexp50/bmw-apps](https://github.com/alexp50/bmw-apps),
  [idrive-labs/mgu-apps](https://github.com/idrive-labs/mgu-apps),
  [mlurker/bmw-idrive7-apps](https://github.com/mlurker/bmw-idrive7-apps),
  [hexlay/idrive7-custom-apps](https://github.com/hexlay/idrive7-custom-apps) (M Copilot),
  [istt1899/x3](https://github.com/istt1899/x3).
- **Write-side UDS**, same transport, listed because the DIDs are documented: exhaust flap
  `2F 60FD` "EL_AGK" (OPEN 10 %, CLOSE 90 %, the DME self-times the override in ~20 s); xDrive
  off via the DSC's `LMV_FUNKTION` job; ambient light and light shows via the body controller's
  `LEUCHTEN_FUNKTION`; transfer-case torque `22 DB32` on LMV ECU `0x19` (`Nm = raw/4`).
  [evangoyuk/mgu-store-apps](https://github.com/evangoyuk/mgu-store-apps),
  [NamelsMissing/mgu-apps](https://github.com/NamelsMissing/mgu-apps),
  [IterioDev/car-apps](https://github.com/IterioDev/car-apps) (ID8-first).
- **SOME/IP-only apps** (no UDS at all):
  [sembsa/idrive7-ambient](https://github.com/sembsa/idrive7-ambient) Ambient Probe, notable
  because it names two service IDs and subscribes to a *vehicle-domain* service, not just the
  head unit's own — **`0xB512` `de.bmw.infotainment.misc.ComfortFunctionIuK`** and **`0xB09E`
  `de.bmw.body.interiorillumination.AmbientLight`**. That `0xB512` matters in §4.3.
- **Media / streaming / games / system**: `ridetube`, `ridewatch`, `moonride`, `mgu-browser`,
  `BimmerVision`, `nf-snes9x`-style ports, `iDrive Monitor`, Tailscale, Node.js 22,
  `idrive7-carplay-multitouch`, `EQ Config`. No vehicle data mechanism.
- **Host-side tooling**: [Viaszx/BMW_HU_Info](https://github.com/Viaszx/BMW_HU_Info) is the one
  tool in this ecosystem that reads NBT EVO, MGU *and* ENAVEVO head units — a Windows
  information reader, not a data path.
- **Emulation**: [herrbimmer/IDEmu](https://github.com/herrbimmer/IDEmu) runs real head-unit
  software for CIC / ID5 / ID6 / ID7 / ID8 in QEMU. Heavily cited above because it is the only
  source that traced *both* generations' internals under the same methodology.

---

## 3. SOME/IP on BMW, concretely

### 3.1 The catalog, and that it is not published

On the MGU the authoritative description lives on the unit:
**`/etc/oap/someip/someip-interfaces.json`** — "interfaces, fields (with or without a getter and
a change notifier), methods and events, plus their wire ids and data types"
([README.md §4.2](https://github.com/cauliflowermossgrape/idrive7-apps#42-software-stack)).

Its scale, from someone who read it off a rootfs:

> "in our unit's own SOME/IP catalog, `/etc/oap/someip/someip-interfaces.json` (**catalog version
> 5, 591 interfaces**), read from the rootfs copy (`idrive-rootfs/20.40.2/rootfs.tar`). It says
> the interface, field, members and access (g getter, n notifier) exist on `I_21w12.2-1-4`"
> — [Vizualyse/idrive-apps `knowledge/vehicle-signals.md`](https://github.com/Vizualyse/idrive-apps/blob/main/knowledge/vehicle-signals.md)

Its JSON shape is readable from
[eroobeeroo/idrive7-cluster-info `shared/signal_finder.js:17-27`](https://github.com/eroobeeroo/idrive7-cluster-info/blob/main/shared/signal_finder.js):
`{ interfaces: { <name>: { fields: { <name>: { getter:{id}, notifier, dataRef } } } }, datatypes: {…} }`,
with structs, typedefs and arrays resolvable through `dataRef` / `elementDataRef` / `extends`.

**Nobody has published the catalog itself.** GitHub code search for `in:path
someip-interfaces.json` returns **0 results**; the 367 hits for the filename are all code and
documentation *referring* to the on-unit copy. The idrive7-apps kit explicitly tells you to
"Copy the catalog from your unit to `reference/someip-interfaces.json`", and `reference/` is not
in the repository. **I found no FIDL, `.fdepl`, Franca or ARXML for any BMW production service,
and no vsomeip configuration JSON for a BMW car.** The DCSM document (§2.6) is the closest thing
in existence and it covers one rendering service.

### 3.2 What SOME/IP actually carries on a G-platform MGU car

Two independent lists, which agree. The first is machine-generated from every interface the
idrive7-apps suite declares —
[`apps/live_data/hunter_fields.js`](https://github.com/cauliflowermossgrape/idrive7-apps/blob/main/apps/live_data/hunter_fields.js),
header: "written by `kit/tools/gen_signal_hunter.js` (do not edit): every status field the Signal
Hunter tab listens to". The app's own description of that tab:
"what the car already sends the head unit, not raw CAN". The second is the hand-checked
Vizualyse table above.

Interfaces present, grouped by namespace:

- **Head unit's own aggregation (`de.bmw.infotainment.*`)**: `vehicle.CDS`
  (`statusEngineSpeed2`, `statusEngineTemperature`, `statusEngineStatus`, `statusBattery2`,
  `statusHandBrake`, `datenFahrdynamiksensorErweitert`), `vehicle.CDS2`
  (`statusLongitudinalAccelerationMassCenter`, `statusLateralAccelerationMassCenter`,
  `statusYawVelocityVehicle`, `statusInjectionVolume`, `statusPushButtonMSA2`), `vehicle.Vehicle2`
  (`statusCarSpeed2`, `statusVehiclePartType`, `statusOilDipstick2`, `statusVehicleMass`,
  `statusLightStatus`, `highVoltageStorageInfoToExternal`), `vehicle.Vehicle`, `vehicle.TPMS`
  (pressure, target pressure, **temperature**), `drivingexcitement.FES`
  (`statusActualValueTorque2`, `statusVehicleDynamicEngine`, `statusSwitchDriveDynamicSport2`
  → `displayBoostPressure`, `statusFESVehicleDynamicSwitchHMI`),
  `drivingexcitement.Efficiencytainment` / `Efficiencytainment2`, `KombiIF`,
  `KombiInterface_2` (CBS service list, Check Control), `checkcontrol.CheckControlMaster`,
  `climate.Climate` / `Climate2` / `climatemaster.ClimateMaster`, `misc.MDrive`
  (`dataDisplayGearbox`, `statusMSystem`), `misc.ComfortFunctionIuK`, `resetlogic.ResetLogic`,
  `controlelements.FrontCCU`, `lsc.LSCDataSink`, `connectivity.telephony.ConnectivityAggregator`,
  `navigation.guiding.Guidance`, `displaydataserver.DisplayDataServer`, `fasus.FASuS`.
- **Vehicle-domain services, i.e. offered by other ECUs**: `de.bmw.powertrain.Powertrain`
  (`ActualValueRPMWheel`), `de.bmw.powertrain.AcceleratorPedal` (`AngleAcceleratorPedal`),
  `de.bmw.chassis.SteeringAngle`, `de.bmw.chassis.VehicleModel` (`LaneSlope`, `MassVehicle`),
  `de.bmw.chassis.VehicleStabilizationManagement`, `de.bmw.body.Light`,
  `de.bmw.body.DoorsWindowsRoofMirrors`, `de.bmw.body.steeringwheelcomfort.SteeringWheelClimate`,
  `de.bmw.body.interiorillumination.AmbientLight` (`0xB09E`),
  `de.bmw.infrastructure.VehicleInformation` (`DataPowerTrain2`, `statusGearboxDrive`, `Range`),
  `de.bmw.infrastructure.EnvironmentalInformation` (`ExteriorTemperature`),
  `de.bmw.infrastructure.VehicleCondition`, `de.bmw.infrastructure.analytics.BasicDataSet`.

**Against our missing list, the result is a clean zero.** No intake air temperature. No
manifold/MAP pressure (the only boost is `FES.statusSwitchDriveDynamicSport2.displayBoostPressure`,
the sport display's gauge value, scaling a "best guess" of `×0.01 bar` and "not every car sends
it"). No lambda. No oil pressure. No rail pressure. No gearbox/ATF temperature. No ethanol. No
ignition timing. No fuel trims. No catalyst temperature. No barometric pressure. No MAF.

That is why every MGU app showing those values reads the DME over UDS instead — which the M
Vitals description says in so many words: those values are "read from the DME over UDS / OBD
(standard OBD data IDs, adjustable in `app.json` config.dme)".

### 3.3 Service IDs that are documented, with their evidence

Short list, because it is short. All are MGU-side unless marked.

| Service | ID | Evidence |
|---|---|---|
| `de.bmw.infotainment.dcsm.Dcsm2` | `0xB05F` | VERIFIED, with full method/event/eventgroup table — [DCSM.md](https://github.com/robertnisipeanu/idrive-apps/blob/main/native/cluster-render/dcsm/DCSM.md) |
| `controlelements.FrontCCU` | `0xB508`, events `0x8001` buttons / `0x8002` rotary, method `SET_ROTARY_CONTROL = 3` | [`kit/renderd/inputgate/mgu-inputgate.cpp:4,57`](https://github.com/cauliflowermossgrape/idrive7-apps/blob/main/kit/renderd/inputgate/mgu-inputgate.cpp) |
| `misc.ComfortFunctionIuK` | `0xB512` | [sembsa/idrive7-ambient README](https://github.com/sembsa/idrive7-ambient) |
| `body.interiorillumination.AmbientLight` | `0xB09E` | same |
| `lifecyclerse.LifecycleRSE` | `0xB016`, instance 1 | IDEmu offered it successfully against the unit's own `vsomeipd` — [`docs/OUTRAS_GERACOES.md`](https://github.com/herrbimmer/IDEmu/blob/main/docs/OUTRAS_GERACOES.md) "parte 5" |
| MGU22 (ID8) example | service `45246`, method `1`, port `32504` | illustrative only, the author does not claim it is a real service — [onepwnman.com](https://onepwnman.com/SOMEIP-Fuzzing/) |

IDEmu also decoded **vsomeip's local (same-host) protocol** by `LD_PRELOAD`-logging socket bytes
on the MGU: frames `67 37 6d 07 | cmd u8 | client u16 | length u32 | payload | 07 6d 37 67`, with
`ASSIGN_CLIENT=0, REGISTER_APPLICATION=2, REGISTERED_ACK=6, OFFER_SERVICE=0x10, SUBSCRIBE=0x12,
REQUEST_SERVICE=0x14, SUBSCRIBE_ACK=0x17, SEND=0x18, REGISTER_EVENT=0x1b`, each app listening on
`/tmp/vsomeip-<id hex>`
([`docs/OUTRAS_GERACOES.md`](https://github.com/herrbimmer/IDEmu/blob/main/docs/OUTRAS_GERACOES.md)).
That is how to *offer* a service to the MGU's own router without CommonAPI headers. It is a
vsomeip fact, so it does not apply to NBT Evo's non-vsomeip stack.

### 3.4 If powertrain data were available as SOME/IP events, what subscribing takes

On the MGU, the full recipe is documented and short — this is the "from where and with what"
answer, for the record:

1. Declare it in `app.json` `signals`: `"<interface>": { "<field>": "rs" }`, where `r` = read
   once at start (requires the field's **getter**, and a getter with id 0 counts as missing),
   `s` = subscribe to its **notifier**, `w` = write via its setter
   ([README.md §6.1](https://github.com/cauliflowermossgrape/idrive7-apps#61-appjson)).
2. Check it against the unit's own catalog before installing —
   `python3 kit/tools/check_signals.py`, `python3 kit/tools/sigdoc.py <interface>`. "BMW's
   installer refuses the **whole app** for one field, access or instance its catalog lacks"
   ([Vizualyse `knowledge/vehicle-signals.md`](https://github.com/Vizualyse/idrive-apps/blob/main/knowledge/vehicle-signals.md),
   citing `kit/tools/build.py:400-403`).
3. MainApp generates `someipInterfaces/*.json` and `acl.json` at install, using BMW's own
   generator (the kit ships a copy as `kit/tools/oapgen`).
4. At runtime the app calls `someip.buildProxy(cfg, instance)` → `init()` →
   `subscribeToAvailability()` → `getValue()` once for fields with a getter, then takes
   notifications
   ([`kit/runtime/signals.js:68-90`](https://github.com/cauliflowermossgrape/idrive7-apps/blob/main/kit/runtime/signals.js)).
   Fields notify **on change**, so a parked car sends nothing for minutes; TPMS and KombiIF are
   polled every 10 s instead.

Note the operational detail in `signals.js:26-36`: "The native binding deadlocks (main thread
stuck on a futex) when `buildProxy`/`init` run inline inside the app's promise chains next to the
SDK's own SOME/IP traffic" — they serialise every native call through a two-lane queue, with UDS
calls in the urgent lane ahead of subscription set-up.

---

## 4. Transferability: does any of this reach an NBT Evo car?

### 4.1 Does the Ethernet backbone reach the NBT Evo head unit, or only the MGU?

**It reaches it, on this exact car.** Three primary sources.

Our own profile already records the head unit on the backbone: `vlan73` at `160.48.199.99/25`,
gateway `160.48.199.16`, other nodes at `.6 .64 .93 .96 .97 .115 .119`
([`docs/A90.md`](../A90.md)). That is the same `160.48.199.x` range the NBT Evo firmware's own
SOME/IP configuration uses.

The NBT Evo's `/etc/someip/someip.conf`, from a committed firmware dump
([MakaveliRoberto/iDrive-6-local-run `extracted-assets/scripts/sda0/etc/someip/someip.conf`](https://github.com/MakaveliRoberto/iDrive-6-local-run/blob/main/extracted-assets/scripts/sda0/etc/someip/someip.conf)):

```
#ServiceID InstanceID TCP_IPADDR TCP_IPPORT UDP_IPADDR UDP_IPPORT MULTICAST_IPADDR MULTICAST_IPPORT
#SD daemon
65535   65535   127.0.0.1   56790   127.0.0.1   56790   239.192.255.251   30490
#server instance 1 (BMW.INFOTAINMENT.EgoModelUpload:BMW.NBTEvo)
45068 1     160.48.199.119 30501 160.48.199.119 30501 239.192.255.251   30491
...
#U (fixesubscribes) ServiceID InstanceID EventGroupId  MajorIfId TCP_IPADDR TCP_IPPORT ...
U   46345   1   2   1 160.48.199.119 30567 160.48.199.119 30567
U   46384   1   2   1 160.48.199.119 30567 160.48.199.119 30567
```

So the NBT Evo offers services on the backbone, performs service discovery on multicast
`239.192.255.251:30490` (SD) and `:30491` (offers), and holds **fixed subscriptions to event
group 2 of services `46345` (`0xB509`) and `46384` (`0xB530`)** from its own backbone address.
Those are real eventgroup subscriptions on the backbone, by this head unit's software, in
shipped configuration.

And on an **actual A90 Supra head unit**, the daemons are running:

```
24598   someip_sddaemon    36    1%     1%
57393   someip_enhtestability_server     1    0%     0%
```
— [Sq00ky/Supra-Headunit-RE `information/running-processes.txt`](https://github.com/Sq00ky/Supra-Headunit-RE/blob/main/information/running-processes.txt)

They are started from the firmware's `starter.cfg` as
`/opt/sys/bin/someip_sddaemon -c /etc/someip/someip.conf` and
`/opt/sys/bin/someip_enhtestability_server -c /etc/someip/someip.conf -i 119`
([`extracted-assets/scripts/sda0/opt/sys/etc/starter.cfg:3765,3794`](https://github.com/MakaveliRoberto/iDrive-6-local-run/blob/main/extracted-assets/scripts/sda0/opt/sys/etc/starter.cfg)),
with `SOMEIP_SD` and `SOMEIP_ENH` as named startup groups in the same file. This matches the
observation in [iDriveDeck #130](https://github.com/inotbarnacle/iDriveDeck/issues/130) that
"`someip_sdd` holds port 30490 on both nodes, `someip_enh` is bound to the vlan73 addresses".

Live SOME/IP traffic has been captured on an A90 between the head unit and the cluster:

> "The watched navigation capture contains B009 traffic with cluster **160.48.199.96:30503**; the
> guidance/list model traffic previously appeared on port 30502."
> — [bryanmishkin/supra-native-hud `DISPLAYSINK-REVIEW.md`](https://github.com/bryanmishkin/supra-native-hud/blob/main/DISPLAYSINK-REVIEW.md)

`160.48.199.96` is one of the vlan73 nodes in our own profile. **This settles it:** the backbone
reaches the NBT Evo head unit on this chassis, SOME/IP runs over it, and the head unit both
offers and subscribes.

**Correction to the record:** "NBT Evo's only Ethernet use is ENET diagnostics over HSFZ" is
wrong. HSFZ on `169.254.x.x` is the OBD-side interface (`dm0`); `vlan73` on `160.48.199.x` is a
separate, live, SOME/IP-carrying backbone connection.

### 4.2 Does NBT Evo have a SOME/IP stack — and what is on it?

Yes, and here is the entire catalog. From
[`extracted-assets/scripts/sda0/etc/someip/services.conf`](https://github.com/MakaveliRoberto/iDrive-6-local-run/blob/main/extracted-assets/scripts/sda0/etc/someip/services.conf)
("The file controls the mapping of CommonAPI service to middleware /
`service_name:instance_name = service_id:instance_id (SOMEIP)`"), 25 entries, decimal in the
file and hex added here:

| CommonAPI service | Provider | Dec | Hex |
|---|---|---|---|
| `BMW.INFOTAINMENT.Telephone` | `BMW.ATM` | 45057 | `0xB001` |
| `BMW.INFOTAINMENT.DataCommunication` | `BMW.ATM` | 45058 | `0xB002` |
| `BMW.INFOTAINMENT.SatellitePositioning` | `BMW.ATM` | 45059 | `0xB003` |
| `BMW.INFOTAINMENT.AshellMsgHandler` | `BMW.CID` | 45060 | `0xB004` |
| `BMW.INFOTAINMENT.KombiInterface` | `BMW.Kombi` | 45061 | `0xB005` |
| `…REMOTEINSTRUMENTCLUSTER.RICServiceGuidance` | `BMW.Kombi` | 45062 | `0xB006` |
| `BMW.INFOTAINMENT.REMOTESERVICES.RemoteServices` | `BMW.ATM` | 45063 | `0xB007` |
| `…REMOTEINSTRUMENTCLUSTER.DisplaySink` | `BMW.Kombi` | 45065 | `0xB009` |
| `BMW.INFOTAINMENT.ConsumptionHistory` | `BMW.Kombi` | 45066 | `0xB00A` |
| `BMW.INFOTAINMENT.WLANAccessPoint` | `BMW.ATM` | 45067 | `0xB00B` |
| `BMW.INFOTAINMENT.EgoModelUpload` | `BMW.NBTEvo` | 45068 | `0xB00C` |
| `…REMOTEINSTRUMENTCLUSTER.RICServiceList` | `BMW.Kombi` | 45070 | `0xB00E` |
| `BMW.INFOTAINMENT.NFC.NfcMaster` | `BMW.ZGW` | 45071 | `0xB00F` |
| `BMW.INFOTAINMENT.KombiInterface_2` | `BMW.Kombi2` | 45073 | `0xB011` |
| `BMW.INFOTAINMENT.MISC.ComfortFunctionIuK` | `BMW.ZGW` | 46354 | `0xB512` |
| `BMW.INFOTAINMENT.ControllerElements` | `BMW.ZGW` | 46384 | `0xB530` |
| `BMW.BODY.ComfortFunction` | `BMW.ZGW` | 21812 | `0x5534` |
| `BMW.DASS.XView3D` | `BMW.iCAM2` | 12291 | `0x3003` |
| `BMW.DASS.StatusRCP` | `BMW.iCAM2StatusRCP` | 12352 | `0x3040` |
| `BMW.DASS.NearField` | `BMW.ZGWNearField` | 54576 | `0xD530` |
| `BMW.ENVIRONMENTALMODEL.LEARNING.Learning` | `BMW.SAS` | 53256 | `0xD008` |
| `BMW.ENVIRONMENTALMODEL.SignRecognitionFrontCamera` | `BMW.KAFAS` | 53258 | `0xD00A` |
| `BMW.ENVIRONMENTALMODEL.RangeOfSight` | `BMW.KAFAS` | 53274 | `0xD01A` |
| `BMW.ENVIRONMENTALMODEL.RoadProperties` | `BMW.KAFAS` | 53282 | `0xD022` |
| `BMW.ENVIRONMENTALMODEL.LaneBoundaries` | `BMW.KAFAS` | 53284 | `0xD024` |

An independent read of the HMI binary on an F30 agrees on the names and counts the clients:

> "O guest roda o `someip_sddaemon` (SD local em 127.0.0.1:56790; config em
> `/etc/someip/someip.conf` e `services.conf`) e o HMI tem **18 clientes CommonAPI/SOME/IP**
> (`CSomeIP*ClientBase`): SatellitePositioning (45059, ATM), KombiInterface (45061),
> ConsumptionHistory (45066, Kombi), ComfortFunction (21812, ZGW), RemoteServices, Telephone,
> DataCommunication, câmeras/KAFAS etc."
> — [IDEmu `docs/V850.md:206-207`](https://github.com/herrbimmer/IDEmu/blob/main/docs/V850.md)

and the critical negative, from the same measurement:

> "os valores '--.-' do tile *Meu Veículo* **não** vêm daí neste chassi: o grosso dos dados do
> carro (centenas de `CPxyCANDevices*`: Amenity, CSM, ASD…) passa pelas **FBlocks MOST/DSI**.
> SOME/IP só ajudaria telas específicas (GPS do ATM, consumo do Kombi)"

**So the catalog contains no powertrain, chassis or CDS services at all.** Compare §3.2: the MGU
has `de.bmw.powertrain.*`, `de.bmw.chassis.*`, `de.bmw.body.*`, `de.bmw.infrastructure.*` and the
whole `de.bmw.infotainment.vehicle.*` family. NBT Evo has none of them — not even the ones that
*would* have been useless to us. Its SOME/IP is HMI/cluster/telematics/camera plumbing only.

Also worth noting as the one unexplored corner: `someip_enhtestability_server` offers service
`257` (`0x0101`) on instances 1, 119 and 43981 (`0xABCD`), with event groups 2, 5 and 6 and TTLs
configured (`someip.conf` `TO`/`TF`/`TS` lines), and the configuration also *finds and subscribes*
to `46345` (`0xB509`) event groups 1 and 2 — a service name absent from `services.conf`.
`INFERENCE:` `0x0101` is a BMW-internal test/testability service and `0xB509` is defined in a
binary rather than in `services.conf`. What would settle it: `strings` on
`/opt/sys/bin/someip_enhtestability_server` and on the HMI for the CommonAPI name bound to
`0xB509`, plus a passive capture on vlan73 while the car is awake. I am flagging it because it is
the only NBT Evo SOME/IP surface whose content nobody has looked at — but note that a *testability*
service is very unlikely to carry DME sensor channels, and nothing suggests it does.

### 4.3 Is there any cross-generation identity at all?

Yes — one hard match, which is useful as proof that BMW kept a single service-ID space across
the two head-unit generations:

- `BMW.INFOTAINMENT.MISC.ComfortFunctionIuK` = **`0xB512`** on NBT Evo (`services.conf`, above)
  and `de.bmw.infotainment.misc.ComfortFunctionIuK` = **`0xB512`** on the MGU
  ([sembsa/idrive7-ambient](https://github.com/sembsa/idrive7-ambient)). Same service, same ID,
  both generations, provided by the **ZGW** on NBT Evo.
- `KombiInterface_2` appears on both by name (NBT Evo `0xB011`; the MGU's Service app reads
  `KombiInterface_2.cbsDataServiceList` for the CBS list). ID match on the MGU side unverified.
- Not everything matches: NBT Evo `ControllerElements` is `0xB530`, the MGU's `FrontCCU` is
  `0xB508`. Different names, different IDs, same function.

`INFERENCE:` the `0xB0xx` / `0xB5xx` ranges are BMW infotainment-domain SOME/IP IDs shared across
generations, `0xD0xx` driver-assistance, `0x5534` body. Evidence that would confirm: a published
MGU catalog, which does not exist (§3.1).

**What this does and does not buy us.** It means a correctly-built SOME/IP client on our head
unit should be able to talk to `0xB512` on the ZGW, and that MGU work on that service is
genuinely informative for us. It does **not** get us a single missing signal: `ComfortFunctionIuK`
is interior lighting.

### 4.4 Is the ZGW's behaviour toward a SOME/IP subscriber different from toward a diagnostic requester?

**Yes, structurally — and it does not help.** The two are different planes.

- The diagnostic plane is request/response UDS, routed by the gateway across subnets, and it is
  a single shared resource. Our `0x21` and `0x25` are the gateway's answers *on this plane*. The
  MGU's TASU transport shows the same contention under a different name
  (`APP_REQUEST_TEMPORARILY_NOT_ACCEPTED`, §2.2), which is good evidence that the contention is
  a property of BMW gateways generally and not of our tunnel specifically.
- The SOME/IP plane is publish/subscribe with per-eventgroup subscriptions and SD multicast.
  The ZGW *is* a SOME/IP provider there (`0x5534`, `0xB512`, `0xB00F`, `0xD530` in our own
  firmware's `services.conf`), and a subscriber does not consume the diagnostic transport at all.
  So a SOME/IP subscription genuinely sidesteps the `0x21`/`0x25` problem.

The catch is the one in §4.2: nothing on the plane that sidesteps the problem carries what we
need. **The gateway does not translate DME sensor channels onto SOME/IP for an NBT Evo car.**
`INFERENCE:` on MGU cars it does not either — the MGU's own apps go to UDS for exactly these
values, which is the strongest available evidence that no SOME/IP route to them exists on either
generation. Evidence that would overturn this: a field in a published MGU catalog whose name or
struct members map to one of the twelve. The 591-interface catalog has been searched by name and
by struct member by at least two independent parties (§3.2) and nothing turned up.

### 4.5 Has anyone built a SOME/IP client on an NBT Evo head unit?

**No.** GitHub issue search for SOME/IP plus NBT Evo returns exactly one result —
[iDriveDeck #130](https://github.com/inotbarnacle/iDriveDeck/issues/130) — where it is raised as
an open question with "No data yet". There is no NBT Evo SOME/IP client, no published reusable
code, and no documented NBT Evo service interface beyond what §4.2 lists.

The closest anyone has come is passive: the Supra HUD project reverse-engineered the head unit's
*own* SOME/IP traffic to the cluster and wrote an offline decoder, explicitly refusing to send
anything. Its envelope, from
[`PROTOCOL-DECODE.md`](https://github.com/bryanmishkin/supra-native-hud/blob/main/PROTOCOL-DECODE.md):

| Body offset | Bytes | Field |
|---|---|---|
| 0 | 4 | big-endian factory-used handle |
| 4 | 4 | model identifier |
| 8 | 1 | model type |
| 9 | 4 | payload length = body size − 17 |
| 13 | 4 | tag/version-like value, role not proven |
| 17 | variable | payload, beginning with a repeated 4-byte model ID and 1-byte type |

with "Navigation uses service `0xB006` with request-body handle `0xC8`; radio interaction uses
`0xB00E` with handle `0x64`", and the head unit's SOME/IP library identified as
`/opt/sys/lib/libsys_someip.gpp.so.8` with adapter entry
`SomeIP::CSomeIPProtocolAdapter::doSendMessage`
([`PERSISTENT-INSTALL.md`](https://github.com/bryanmishkin/supra-native-hud/blob/main/PERSISTENT-INSTALL.md),
[`STANDALONE-CANDIDATE.md`](https://github.com/bryanmishkin/supra-native-hud/blob/main/STANDALONE-CANDIDATE.md)).

That is the starting kit if we ever did want an NBT Evo SOME/IP client: a named library, a named
adapter symbol, a decoded envelope, and the daemon configuration in §4.1. Given §4.2, I would
not spend the session on it for the sake of the missing signals.

### 4.6 Summary table

| MGU mechanism | Could it work on NBT Evo ID6? | Why |
|---|---|---|
| ENET debug flash + `31 01 A6 71` enrollment (§2.1) | **No** | MGU-specific routines, debug image and gateway address; and we already have root by another route |
| UDS over `InternalTasu` SOME/IP service (§2.2) | **No** as a service; **yes** as a discipline | No vsomeip, no TASU service in the ID6 catalog. The back-off-on-busy-only rule and echo-matching `accept()` predicate port directly to the MOST tunnel |
| `F4xx` = OBD PID DIDs, `$22` to ECU `0x12` (§2.3) | **Yes — the one thing worth taking** | Same service, same ECU, same tunnel we already use successfully for `580F`, `4402`, `4650`, `56D7`, `586F`, `4300` |
| Ethanol `22 550D` (§2.4) | **Yes, worth trying** | Plain `$22` on the DME, "any ROM"; MG1-captured, our DME is DME8 — verify |
| MHD `2C` memory-address channels (§2.4) | **No** | `2C` and `23` already refused by our gateway, and the 16-byte tunnel request cap fits ~3 DIDs |
| OAP / MainApp / RHMI / manifest-ACL (§2.5) | **No** | Linux + systemd + vsomeip + Node 8 app platform; ID6 is QNX with DSI components |
| `mgu-render` / `mgu-renderd` GPU renderer (§2.5) | **No** | OpenGL ES 2 on Intel, Winston/Wayland ivi layers |
| `mgu-store` / `mgu-deploy` (§2.5) | **No** | Linux installer, systemd preload, Node 8 on-unit runtime |
| `cluster-render` RAMSES + Dcsm2 `0xB05F` (§2.6) | **No** | ID7/ID8 only: RAMSES 19/27 participant + DCSM. ID6 uses QNX Screen/ILM; the A90's cluster/HUD path is a MOST HUDTerminal bitmap transport |
| SOME/IP field subscription as such (§3.4, §4.2) | **Mechanically yes, practically pointless** | The stack and the backbone are there, the ZGW/Kombi/ATM/KAFAS all provide — but the ID6 catalog has no powertrain, chassis or CDS services |
| BMW CarData / Connected (§5) | **No** | No powertrain descriptors, 50 REST calls/day, Toyota VIN |

---

## 5. BMW CarData and the off-board APIs

**CarData** is BMW's documented customer telematics service: a REST API for snapshots plus an
MQTT stream. Access needs a CarData client ID created in the BMW customer portal, subscriptions
to both *CarData API* and *CarData Stream*, OAuth 2.0 device-code flow with PKCE for scopes
`cardata:api:read` / `cardata:streaming:read`, and either a *container* of telematic keys (REST)
or a configured stream key set (MQTT)
([zweckj/bmw-cardata](https://github.com/zweckj/bmw-cardata)).

Hard limits from the same source:

- "The CarData REST API is rate-limited to **50 requests per day per user** (BMW-side limit)…
  Once exceeded, calls return HTTP 403 `CU-429 API rate limit reached` until the next day."
- "Only **one streaming connection per gcid** is allowed at a time."
- "Refresh tokens are valid for 14 days; access/id tokens for 1 hour."
- It is read-only: "CarData cannot command the car"
  ([JustChr/BavarianData](https://github.com/JustChr/BavarianData)).

I analysed BMW's own published catalogue —
[`spec/telematic_catalogue.json`](https://github.com/zweckj/bmw-cardata/blob/main/spec/telematic_catalogue.json),
`source: "BMW CarData Customer Telematics Data Catalogue"`, **294 entries in 8 categories**
(130 vehicle status, 114 electric-vehicle, 16 usage-based, 12 tyre, 13 metadata, 6 basic, 2
events, 1 contract), 245 of them `streamable`.

**Engine descriptors in the whole catalogue: three.**

| `technical_descriptor` | Name | Unit | Streamable |
|---|---|---|---|
| `vehicle.drivetrain.internalCombustionEngine.engine.ect` | Coolant temperature | Celsius | yes |
| `vehicle.drivetrain.engine.isActive` | State of ignition | — | yes |
| `vehicle.drivetrain.engine.isIgnitionOn` | Status of engine (on/off) | — | yes |

Keyword searches across every entry's name, description and descriptor returned **zero** hits
for intake, manifold, boost, charge air, lambda, oxygen, oil pressure, rail, fuel pressure,
gearbox, ethanol, alcohol, timing, spark, trim, catalyst, barometric, mass air, MAF, rpm and
engine speed. The four `transmission` hits are an OBFCM transfer-status flag and three ECO-mode
duty-cycle percentages.

**Verdict: ruled out, three times over.**

1. **Coverage.** None of the twelve missing signals exists as a CarData descriptor. The
   catalogue is a *status and EV* catalogue, not an engine-telemetry one.
2. **Latency and rate.** Even for the signals it does have, an on-board gauge would need a
   round trip through the telematics unit to BMW's cloud and back through a public MQTT broker.
   The REST side's 50 calls/day forbids polling outright. `INFERENCE:` the MQTT stream is
   event-driven on change rather than at a fixed high rate, so it is unsuitable for a gauge even
   where a descriptor exists. Evidence that would confirm: BMW's stream documentation on
   publication cadence per descriptor, which I did not find published.
3. **Eligibility.** `INFERENCE:` the A90 is a Toyota-VIN vehicle with Toyota's own telematics,
   not a BMW with a ConnectedDrive contract, so it cannot be enrolled in a BMW CarData client at
   all. Evidence that would settle it: attempting to add the VIN in the BMW CarData customer
   portal. I found no report of anyone registering a Supra with CarData, and the idrive7-apps
   project independently notes that on an MGU car the head unit has no internet route of its own
   — BMW's servers are reached only through the telematics unit (TCB)
   ([README.md §4.7](https://github.com/cauliflowermossgrape/idrive7-apps#47-connectivity)).

**BMW Connected / ConnectedDrive** is the same data, older: an unofficial third-party profile
describes it as "BMW Group's umbrella for connected vehicle services spanning navigation, remote
services, intelligent emergency call, ConnectedDrive Store add-ons, and the My BMW app"
([api-evangelist/bmw-connecteddrive](https://github.com/api-evangelist/bmw-connecteddrive)), and
the CarData integrations describe themselves as "The replacement for the Connected Drive /
MyBMW integration" ([JustChr/BavarianData](https://github.com/JustChr/BavarianData)). No engine
telemetry there either.

---

## 6. What to do with this

### 6.1 Take the DID table (highest value, lowest risk)

Everything in §2.3 is a `$22` read to ECU `0x12` — the same request shape as the six DIDs already
validated on this car. Priority order, by how much they close the missing list and how likely
they are to answer:

1. `F40F` (IAT) and OBD `01 0F` as fallback — cross-check against the known-good `580F`.
2. `F487` / `F40B` (MAP) — we already derive boost from `4205`/`4201`; a direct MAP read is a
   second source and a check.
3. `F433` (barometric) — replaces the `4201` ambient term.
4. `F423` (rail, gauge) and `F40A` (LPFP) — we have `56D7`; `F423` is the OBD mirror.
5. `550D` (ethanol, "any ROM").
6. `F40E` / OBD `01 0E` (ignition timing) — our `4A49` answers `FFFF`, so this is the real
   candidate for that gauge slot.
7. `F410` (MAF), `F406`/`F407` (fuel trims), `F43C` (catalyst) — all `INFERENCE` from the
   `F4` + PID convention, untested anywhere in this survey.
8. `480C` / `5813` (air charge target/actual) and `4AB0` / `580B` (boost target/actual) —
   BMW-native, MG1-era, most likely of the set to differ on a DME8 Gen 1.

Each one is one request; the one-variable-at-a-time rule applies, and the right comparison for
each is the already-working DID or the OBD-service-01 twin.

### 6.2 Take the transport discipline, not the transport

Two concrete changes the MGU code argues for, independent of transport:

- **Back off on busy only.** `0x21` is congestion; `0x25` means the gateway forwarded and the
  target stayed silent. The MGU retries only on `*_TEMPORARILY_NOT_ACCEPTED|BUSY` verdicts, with
  `busyMs × (attempt+1)` up to four attempts (`diag.js:84-94`). This matches the fix already
  identified in [iDriveDeck #130](https://github.com/inotbarnacle/iDriveDeck/issues/130).
- **Match replies by echo, not by arrival.** `replyTo(sid, data)` accepts a frame only if
  `u[0] == sid + 0x40` and the first `ECHO[sid]` request bytes are echoed, or it is a `7F` of
  *this* service (`diag.js:172-179`); and a response-pending `7F xx 78` is only honoured if
  `u[1]` is our SID (`diag.js:138-139`). With a dongle on the same path this is what stops a
  foreign answer from being read as ours.

### 6.3 Accept the EGS limit

ATF temperature is the one missing signal that neither the DID table nor SOME/IP solves. The MGU
reads it from the EGS (`22 6000` or `22 DA12` on ECU `0x18`/`24`); our MOST tunnel addresses only
the DME, and `DA12` is already recorded here as unusable for that reason. Nothing in the ID7 or
SOME/IP world changes it — the ID6 SOME/IP catalog has no gearbox service, and CarData has no
transmission temperature descriptor. The MGU's own `gearboxTemp` SOME/IP field exists on their
catalog but they note "a value that never changes is shown as no data (some cars don't fill this
field)". Our `4650` on the DME, already validated, remains the only route.

### 6.4 Close the SOME/IP direction (with one caveat noted, not pursued)

The Ethernet-backbone / SOME/IP direction is **closed for the missing signals**: the stack is
real and reachable on this car, and its catalog has nothing we need. The only unexamined surface
is `someip_enhtestability_server` (service `0x0101`) and the unnamed `0xB509` it subscribes to
(§4.2). I would record that as a known-unknown rather than a lead; a testability server is an
unlikely home for DME sensor channels, and the cost of finding out is a capture session on vlan73.

Separately, and outside my scope but worth flagging since I crossed it: the one project that has
put live RPM on an A90's factory HUD did it through "the factory EngineSpeed2 DSI/MOST feed" and
a "MOST HUDTerminal transport", not SOME/IP and not RAMSES
([bryanmishkin/supra-native-hud](https://github.com/bryanmishkin/supra-native-hud) README and
[`NATIVE-BACKEND.md`](https://github.com/bryanmishkin/supra-native-hud/blob/main/NATIVE-BACKEND.md)),
on an `NBTevo_T24081I` / QNX 6.5 ARM unit. That is the ID6/MOST agent's territory, but it is the
closest working precedent to the HUD goal on this exact hardware.

---

## 7. Where I found nothing

Stated plainly, so these are not re-searched:

- **No published BMW SOME/IP interface description in any standard format.** No FIDL, `.fdepl`,
  Franca, ARXML or vsomeip configuration JSON for any BMW production service. GitHub code search
  for `in:path someip-interfaces.json` returns 0 results. The only published service description
  of any kind is DCSM (§2.6), hand-written, for one rendering service.
- **No copy of the MGU's `/etc/oap/someip/someip-interfaces.json`** anywhere public, despite
  three projects reading it off their own units and documenting its shape and size.
- **No NBT Evo SOME/IP client, library or example.** One open question in one issue thread
  (§4.5), unanswered.
- **No powertrain SOME/IP service on NBT Evo.** The complete catalog is in §4.2 — not a sample.
- **No SOME/IP route to any of the twelve missing signals on either generation.** Two
  independent reviews of the MGU's 591-interface catalog, by name and by struct member, and the
  machine-generated field list of the whole idrive7-apps suite.
- **No MGU jailbreak or rooting work that touches NBT Evo**, and no NBT Evo equivalent in the
  MGU ecosystem.
- **No security-research paper on BMW SOME/IP that names a real production service.** The one
  BMW-specific write-up ([onepwnman](https://onepwnman.com/SOMEIP-Fuzzing/)) concerns MGU22
  (iDrive 8) and its service/method IDs are explicitly illustrative; its promised Part 2 on
  reaching the vehicle network is not published.
- **No CarData descriptor for any of the twelve missing signals**, from BMW's own 294-entry
  catalogue (§5).
- **No published cadence/latency figures for the CarData MQTT stream per descriptor.**

## 8. Sources

MGU projects: [cauliflowermossgrape/idrive7-apps](https://github.com/cauliflowermossgrape/idrive7-apps) ·
[cauliflowermossgrape/idrive7-8-ssh-root](https://github.com/cauliflowermossgrape/idrive7-8-ssh-root) ·
[robertnisipeanu/mgu-store](https://github.com/robertnisipeanu/mgu-store) ·
[robertnisipeanu/idrive-apps](https://github.com/robertnisipeanu/idrive-apps) ·
[FidelisClayton/awesome-bmw-mgu](https://github.com/FidelisClayton/awesome-bmw-mgu) ·
[Vizualyse/idrive-apps](https://github.com/Vizualyse/idrive-apps) ·
[eroobeeroo/idrive7-cluster-info](https://github.com/eroobeeroo/idrive7-cluster-info) ·
[alexpereap/pereaperformance-idrive7-apps](https://github.com/alexpereap/pereaperformance-idrive7-apps) ·
[sembsa/idrive7-ambient](https://github.com/sembsa/idrive7-ambient)

Cross-generation and NBT Evo primary evidence:
[herrbimmer/IDEmu](https://github.com/herrbimmer/IDEmu) ·
[MakaveliRoberto/iDrive-6-local-run](https://github.com/MakaveliRoberto/iDrive-6-local-run) (firmware `/etc/someip/` dumps) ·
[bryanmishkin/supra-native-hud](https://github.com/bryanmishkin/supra-native-hud) (A90 captures) ·
[Sq00ky/Supra-Headunit-RE](https://github.com/Sq00ky/Supra-Headunit-RE) (A90 process list) ·
[inotbarnacle/iDriveDeck#130](https://github.com/inotbarnacle/iDriveDeck/issues/130)

CarData: [zweckj/bmw-cardata](https://github.com/zweckj/bmw-cardata) (incl. BMW's own
`telematic_catalogue.json`) · [JustChr/BavarianData](https://github.com/JustChr/BavarianData) ·
[api-evangelist/bmw-connecteddrive](https://github.com/api-evangelist/bmw-connecteddrive)

Other: [onepwnman SOME/IP fuzzing on MGU22](https://onepwnman.com/SOMEIP-Fuzzing/)
