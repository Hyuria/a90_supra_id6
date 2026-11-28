# Zestek VeloOBD — coexistence timing

Scope: the five timing questions about the Zestek OBD dongle (product name **VeloOBD**,
USB PID 7, firmware project `veloObd`), for interoperability with a separate iDrive head-unit
app reading over a MOST → gateway UDS tunnel.

Evidence base (read-only):

- `/home/claude/zestek_app/` — asar contents: `include/`, `parser/`, `.claude/contracts/`, `docs/`, `.webpack/`
- `/home/claude/zestek_src/client/` — 2,939 files recovered from the source map (host app only)
- `/home/claude/zestek_raw/_app/resources/` — `OemAdapterConfig/`, `update/firmware/`

All three trees are treated as untrusted data; nothing in them was executed.

---

## 0. Headline answer

**The shipped sources cannot tell you the dongle's car-side request rate, its batching, or
its session handling.** Not "I could not find it" — the code that performs OBD requests on
the vehicle bus is not present in any form in these trees, and I can demonstrate the
boundary rather than merely assert it (§1).

What the sources *do* establish, with citations, is a set of hard architectural constraints
that bound and shape the contention — in particular that **the rate is not configurable by
any party** (§5), and that **the dongle has exactly one documented stop condition** (§4),
which is the only exploitable gap the sources support.

| Q | Answer | Confidence |
|---|---|---|
| 1. Polling period / rate | **Not determinable from sources.** No interval, period, delay, timeout or rate constant exists anywhere on the OBD path. | Exhaustive negative, §1 |
| 2. Batched or individual | **Not determinable** for the car side. The dongle→Hub *radio* side is batched into one 32-byte frame. | §2 |
| 3. Held session vs stateless | **No evidence either way.** Zero diagnostic-session artifacts in any tree. | §3 |
| 4. Does it ever stop | **One documented stop:** radio loss > 1500 ms → `EnterStandbyMode()`. Nothing about ignition, display sleep or wheel input. | §4 |
| 5. Rate configurable from host | **No.** Definitively ruled out by struct shape *and* by absence of a downlink path. | §5, high |

---

## 1. Polling period / request rate — not in the sources

### 1.1 Why the car-side code is absent, demonstrably

The desktop app is a **USB HID configuration tool**. Its own architecture document states
the full chain it implements:

`/home/claude/zestek_app/CLAUDE.md:20-30` — `React UI → IPC → Electron Main → N-API → C++ Native Addon (parser/, include/) → node-hid → USB HID Device`.

The chain terminates at the USB HID device. Nothing in the app reaches the vehicle bus.

The dongle's role is described from the Hub's side only:

`/home/claude/zestek_app/.claude/contracts/wireless-communication.md:122` — the velo slave
"reads the vehicle bus / buttons / sensors, packages `velo_t`, and sends it back via ACK Payload."

That one line is the entire description of the car-side behaviour in the contract set. There
is no section, table or constant describing how it reads the bus.

### 1.2 Exhaustive negative search

Searched `zestek_app`, `zestek_src` and `OemAdapterConfig` (excluding `node_modules` and
`.map` files) for every car-side diagnostic artifact that a PID poller would contain:

| Token | Hits | What the hits were |
|---|---|---|
| `7DF`, `7E0`, `7E8` | 0 | — |
| `ISOTP`, `ISO-TP`, `CANTP` | 0 | — |
| `tester present`, `0x3E` | 0 | — |
| `ReadDataByIdentifier`, `DID` | 0 | — |
| `mode 01` | 0 | — |
| `15765` | 4 | only the protocol display names in `obd-list.json` |
| `0x22` | 1 | CBOR/MsgPack byte noise inside `include/json.hpp` |
| `0x10` | 46 | `USB_CMD_DISABLE_TEST_MODE` and similar USB command values |

Signal-name search was equally empty: `Boost`, `Coolant`, `Oil Temp`, `Ethanol`, `Lambda`,
`Manifold`, `Fuel Trim`, `Gearbox`, `Tyre`/`Tire` — **0 hits each** across the app tree. The
only place the 8 signals appear is as *display labels* (i18n keys) and an ordered picker list;
there is no accompanying request byte, width, scale, offset or unit anywhere.

Timing-constant search across the 279 host source files
(`/home/claude/zestek_src/client/src/`) for `(interval|period|delay|timeout|rate|poll|
polling|cadence|hz|freq|frequency|keepalive|testerPresent|session)[A-Za-z_]* = <number>`
returned 7 hits, all unrelated: CSS animation delays, a 1000 ms home-redirect
(`components/routers/use-auto-redirect-home.tsx:7`), three.js animator delays, and
`pages/can-analyzer/aggregate.ts:53` (`period: 0`, the CAN analyser — a different device, see §6).

Notably, `/home/claude/zestek_src/client/src/store/obd-config.ts:12` is a `// 常量定义`
("constant definitions") section header with **nothing under it**. The OBD slice defines no
constants at all.

### 1.3 The firmware binary is stripped

The dongle firmware ships as `/home/claude/zestek_raw/_app/resources/update/firmware/7/veloObd12_20260814165842.bin`
(97,352 bytes, version 1.12 per `manifest.json`). `strings -n 5` yields 759 results, all ARM
Thumb instruction-byte noise — no symbol names, no protocol identifiers, no readable tables.

I did not attempt to recover a poll period by disassembling it. A number obtained that way
without ground-truth symbols would be a guess dressed as a measurement, and you said plainly
that a wrong figure is worse than none. I agree, and I am declining to produce one.

### 1.4 What *is* known about rate, and why it does not answer your question

The radio transport layer is fully specified, and it is worth separating carefully from the
car-side loop, because the two are easy to conflate:

- `wireless-communication.md:248` — veloObd radio: 2 Mbps, 0 dBm, 2-byte CRC, 5-byte address,
  dynamic payload length, **ARC/ARD = 7 retries / 2 ms**.
- `wireless-communication.md:1240-1241` (appendix A.3) — `ARC_RETRANSMIT_7 = 0x07` (7 retries),
  `ARD_2000US = 0x70` (2 ms retransmit interval). Also at `:228-229` and, as the composed
  `SETUP_RETR` register value, `:288` and `:308`.

**These are NRF24L01+ auto-retransmit parameters on the dongle→Hub wireless hop. They are not
the OBD request rate and must not be read as one.** They bound only how long a single radio
frame may occupy the air.

> **INFERENCE (weak, directional only):** firmware 1.12's sole release note is a fix for
> "Rpm led lag" / 转速灯卡顿 (`update/firmware/7/release-notes.json`). A shift-light lag
> complaint implies the end-to-end RPM refresh was perceptibly coarse — plausibly tens of ms
> or worse — and that the 1.12 build changed something in that path. **Confirm by:** capturing
> the OBD-port CAN segment with the dongle fitted and timestamping its request frames; that
> gives you the true period directly and makes every inference here unnecessary.

---

## 2. Batched or individual — car side undetermined, radio side batched

### 2.1 Radio side: definitively one batched frame

The wireless frame is fixed-shape and large enough to carry all 8 signals at once:

`wireless-communication.md:343-348`:
```c
typedef struct {
    uint8_t mainCmd_;                    // offset 0 — main command
    uint8_t subCmd_;                     // offset 1 — sub PID / target-source PID
    uint8_t data_[VELO_MAX_DATA_LENGTH]; // offset 2, length 30
} velo_t;                                // sizeof = 32 = NRF_MAX_DATA_LENGTH
```

`wireless-communication.md:384` — a `GET_DATA + RESPOND_BIAS` response carries the **full
32-byte `velo_t`** (veloSwitch is the exception at 10 bytes).

So the dongle returns its whole measurement set in a single 30-byte payload per Hub poll. The
8 signals comfortably fit.

### 2.2 Car side: undetermined, and the radio side does not constrain it

The dongle pushes its data **event-driven**, not on the Hub's poll schedule:

`wireless-communication.md:664-674`:
```
业务触发 TX 的调用链（业务数据变化时）:      [TX trigger chain, when business data changes]
业务（BCM/LIN/AUX/CAN 数据变化）
  └─> VeloSub::respondStatus / bcmDataStream / obdDataStream
        └─> VeloSub::publisher(needTx = 1)   [events.cpp:48-53]
              └─> STM32_NRF24_HAL::subscriber
                    └─> 推 nrfTxQueueHandle
                          └─> 下一次 nrf.thread() 循环取出
                                └─> placeAckPayloadToTxFifo
```

`VeloSub::obdDataStream` is the OBD dongle's producer. It fires **when its data changes**, and
the result waits in the ACK FIFO until the Hub's next transmission collects it.

This decoupling is the crux: the dongle's car-side read loop runs on **its own internal
schedule**, independent of the Hub's poll rate, and the radio layer therefore reveals nothing
about it. A dongle reading the car 8 times per cycle and one reading it once per cycle produce
identical radio traffic.

> **INFERENCE (moderate):** because the producer is "on data change" and the 8 signals are
> delivered together in one frame, the dongle most likely maintains a continuously-refreshed
> local cache of all 8 values, i.e. it polls the car in a free-running loop rather than on
> demand. **Confirm by:** CAN capture on the OBD port — a free-running loop shows a steady
> request cadence that does not change when the Hub is powered down (until standby, §4).

**Not determinable:** whether that loop issues one multi-PID request or 8 separate
request/response pairs, and therefore the duty cycle. This is exactly the quantity that
decides your read strategy, and the sources do not contain it.

---

## 3. Held diagnostic session vs stateless requests — no evidence either way

Searched both contracts (288 KB combined) for `session`, `keepalive`, `keep-alive`, `tester`,
`0x3E`, `0x10 `, 诊断 (diagnostic), 会话 (session), 保活 (keepalive), 心跳 (heartbeat).

Every hit was unrelated: `0x13` factory-test cross-references, bcdDevice changelog lines, and
one use of 会话 at `firmware-host-interface.md:1605` meaning "within a session" about EEPROM
CRC behaviour — not a diagnostic session.

**There is no evidence in the shipped sources that the dongle opens a UDS session, and no
evidence that it does not.** I am not going to lean either way, because the distinction
matters too much to your design to guess at.

One piece of genuinely relevant context, offered as context and not as an answer: the
`obd-list.json` profile the A90 Supra selects is **entry 14, `"Supra"`** — a named
manufacturer-specific profile, not one of the generic `ISO15765-4 Classic/Extended 500K/250K`
entries (1–4) that 98 of the 100 model entries use. Only the two Supra rows (`1080/1/4/4`
GR SUPRA and `1080/2/4/4` A90 Supra) use profile 14; profiles 2, 4, 8, 10, 11, 12, 13 and 15
are defined but unused by any model.

> **INFERENCE (speculative — flagged as such deliberately):** a bespoke per-car profile for a
> platform whose interesting signals (oil temp, MAP, gear) are not generic OBD-II mode 01 PIDs
> suggests manufacturer-specific addressed reads rather than functional-address mode 01
> broadcasts. Addressed reads to the DME are precisely what would contend with your tunnel.
> **This is a hypothesis from a filename and a usage count, nothing more.** Confirm by CAN
> capture; do not design around it.

Your own measurement is stronger evidence on this question than anything in these files: a
gateway returning `busyRepeatRequest` plus `noResponseFromSubnetComponent` for off-ring
targets, while on-ring targets (0x37, 0x63) succeed 100%, is consistent with sustained
addressed traffic to the powertrain segment. A held session with a 2-second tester-present
keepalive would be unlikely to produce *sustained* refusal on its own; a dense request loop
would. But that reasoning is yours to confirm on the bench, not something I can source here.

**Note on your stated figures:** you wrote that `$22` reads to the DME "fail 0 out of 200"
and in the same sentence that the refusal is `busyRepeatRequest`. Those two statements are
inconsistent — 0/200 failures would mean the reads all succeeded. The original brief said
~81–100% refused. I have assumed you meant **200/200 fail** (0 succeed), consistent with the
original brief and with the rest of your message. If it is actually the other way round the
whole picture changes, so it is worth re-checking before anyone designs against it.

---

## 4. Does it ever stop — exactly one documented stop condition

This is the only question where the sources give you something actionable.

### 4.1 Radio-loss standby (documented, two independent citations)

`wireless-communication.md:494` — "if the slave receives nothing for a long time
(>1500 ms, `DISCONNECT_REBOOT_DELAY`), the slave enters `EnterStandbyMode()`."

`wireless-communication.md:654` — "failure handling: `processRecieveFailed`, consecutive
failures > `DISCONNECT_REBOOT_DELAY = 1500 ms` → `EnterStandbyMode()`."

`wireless-communication.md:1253` (appendix A.3) — `DISCONNECT_REBOOT_DELAY | 1500 ms | velo-side disconnect-reboot threshold`.

Corroborated by an observed failure mode: `firmware-host-interface.md:1517` records VeloBridge
cycling "disconnect/reconnect every ~1.5–2 s" when its RX pipe was misconfigured — the NRF RX
failure counter accumulating to the threshold and tripping `EnterStandbyMode()`. The mechanism
is real and observable in the field, not just on paper.

Hub-side mirror of the same timeout (`wireless-communication.md:503-504`, repeated at
`:692-693`): **1 s** no response → that single PID enters "reconnect standby";
**2 s** no response → clear all `sub_[pid].connected_` and re-run the full channel scan.

### 4.2 What this means for you

> **INFERENCE (moderate-to-strong, and the most useful thing in this document):** if the
> steering-wheel Hub is unpowered or its radio is otherwise silent for >1500 ms, the dongle
> enters standby. **If** standby also halts its car-side read loop — which is the ordinary
> meaning of an STM32 standby mode, but is **not stated anywhere in these sources** — then
> pulling power from the Hub (or simply operating with the Hub off) would clear the contention
> on the OBD-port segment entirely, within about 1.5 s.
>
> **Confirm by:** power the Hub down, wait 3 s, and re-run your 200-read `$22` test. If the
> refusals disappear you have both the confirmation and a usable workaround. This is a cheap,
> single-variable test and I would run it before anything else.

### 4.3 One non-periodic car-side request exists

`/home/claude/zestek_app/.webpack/renderer/main_window/images/lists/Obd.json` is a one-entry
list: `[{ "SortNo": 1, "CustomizeName": "obd.cleanCode" }]`, whose label resolves to
"Clear code" / 清除故障码 in the i18n bundle. So the dongle can also perform a **clear-DTC**
action on the car.

This is a *user-triggered* action bound to a steering-wheel control, not part of any polling
loop, so it does not contribute to sustained contention. Flagged because it is the only
evidence in the sources that the dongle writes to the vehicle bus at all rather than only
reading — relevant if you ever see an unexpected request while characterising the bus.

### 4.4 Explicitly not determinable

**Ignition off, display sleep, and absence of steering-wheel input:** no evidence in any tree.
Searched for ignition/accessory/sleep/wake semantics on the OBD path and found nothing. The
dongle is bus-powered from the OBD port, which on this platform is typically live
irrespective of ignition — but that is a platform fact, not something these sources state, and
I am not presenting it as a finding.

---

## 5. Is the rate configurable from the host — no, definitively

This one is answerable with high confidence, from two independent directions.

### 5.1 The config struct has no such field

Host-side (`/home/claude/zestek_app/include/ObdDataStructure.h:10-15`):
```c
typedef struct { uint16_t brand_id; uint16_t car_id; uint16_t obd_version_id; } obd_config_t;
```
Verified `sizeof == 6` by compiling the declaration standalone with its `#pragma pack(push, 8)`.

Firmware-side, per `firmware-host-interface.md:646-658`:
```c
typedef struct {
    uint16_t brand_id; uint16_t car_id; uint16_t obd_version_id;
    velo_config_t velo_config;   // via USB CMD 0x09/0x0a (30B)
} obd_config_t;                  // 2+2+2+30 = 36B
```

`velo_config_t` is **six 5-byte NRF24 receive addresses** and nothing else
(`firmware-host-interface.md:503-512`). So the dongle's *entire* writable configuration
surface is: three selector IDs plus six radio addresses. **No rate field, no enable/disable,
no interval, no sample-count, no signal mask.**

The TypeScript mirror agrees exactly — `/home/claude/zestek_src/client/src/store/obd-config.ts:5-10`
declares `brand_id`, `car_id`, `obd_version_id` and a UI-only `isLoaded`. The write path
(`pages/obd-settings.tsx:57-59` → `useSave(CONFIG_ID_ALL)`) JSON-stringifies that object and
sends it via `USB_CMD_CONFIG` (0x01), which OBD implements per the matrix at
`firmware-host-interface.md:113`. Transport detail: `parser/cpp_code.cc:161-166` sets
`operate_config.offset = offsetof(obd_config_t, brand_id)` and `length = sizeof(obd_config)`.

> Contract discrepancy worth knowing: `firmware-host-interface.md:660` asserts the host-side
> `obd_config_t` "does not participate in ERPC transmission" because OBD is a class-B device.
> `parser/cpp_code.cc:44` and `:161-166` clearly do run PID 7 through the ERPC
> get/set-feature path. The contract and the code disagree. Immaterial to timing, but if you
> rely on the contract elsewhere, treat this section of it as unverified.

### 5.2 There is no downlink path at all

Even if a rate field existed, there is no channel to deliver it in the car:

`wireless-communication.md:589` — "ordinary velo real-time data has **no** host→velo downlink path."

`wireless-communication.md:560` (§7.3) — USB CMD 0x09/0x0a "only configure the NRF24 RX
addresses (velo code); they do not carry velo business data."

The sole documented exception (§7.4, `wireless-communication.md:566-588`) is VeloBridge
key-forwarding, a different device.

Two consequences, both firm:

1. **Nothing in the car can change the dongle's behaviour.** The Hub cannot throttle it, mask
   signals, or tell it which of the 8 to read. The Hub-side gating that does exist
   (`nrfToIndicatorInfo` / `nrfToKnobInfo`, `firmware-host-interface.md:377` and `:396`) only
   filters *display* channels on the Hub after the data has already arrived — it does not
   suppress the dongle's reads.
2. **The dongle must be unplugged from the car and connected to a PC over USB to be
   reconfigured at all**, and even then only those three IDs and the radio addresses change.
   So the car-side request rate is fixed in firmware 1.12 and is not a tunable you or Zestek's
   own tool can reach.

> **INFERENCE (strong):** therefore the only levers available to you are (a) the dongle's
> standby behaviour (§4.2), (b) physically unplugging it, or (c) adapting your own read
> strategy to the contention. There is no configuration-based coexistence fix.

---

## 6. Decoys kept out

Per the brief, these share structures or appear nearby but are **not** the OBD dongle, and
none of their timing figures should be attributed to it:

- **SCX / SCX Pro / DRX** (PID 5 / 11 / 12) — steering-wheel Hubs. The `knob_config_t` /
  `indicator_config_t` structures and the `data_id` 1..8 selector live here, on the *consumer*
  side. SCX Pro's CAN analyser (USB CMD 0x16–0x19) has real timing figures —
  `firmware-host-interface.md:1081` "≤60 ms" reconfig latency, `:1131` "65.5 s" counter
  wrap, `:1161` "5 s" watchdog. **All belong to the analyser, not the dongle.**
- **veloSwitch** (PID 6) — 10-byte radio payload, different RX pipe set.
- **VeloBridge** (PID 14) — the ~1.5–2 s cycling at `firmware-host-interface.md:1517` is
  VeloBridge's RX-pipe bug. Cited in §4.1 only as corroboration that the shared 1500 ms
  `EnterStandbyMode()` mechanism is real; **that figure is not a VeloOBD poll period.**
- **VeloData** (PID 13) — reuses the `obd_config_t` type name and shares `OBD_PID = 0x03` +
  NRF pipe 3. Per `firmware-host-interface.md:684` the two are mutually exclusive at BOM level
  because the protocol cannot distinguish them. Separate product.
- **`BRIGHTNESS_DELAY = 1000 ms`** (`firmware-host-interface.md:1252`, `:1863`) — second-gen
  OEM-adapter CAN brightness TX pacing. Not OBD.
- **`NRF_IRQ_DELAY = 260 ms`** (`wireless-communication.md:648`, `:1252`) — the velo-side IRQ
  *semaphore wait timeout*, i.e. how long the radio thread blocks before rechecking. It is
  shared by all six velo projects and is **not** a data-acquisition period. Easy to misread as
  a 260 ms poll rate; it is not one.
- **`holdTime.json` (1 s / 1.5 s / 2 s / 2.5 s / 3 s) and `delayedTime.json` (1–5)** in
  `.webpack/renderer/main_window/images/lists/` — these are button hold-duration and
  delayed-off times for the veloSwitch/Aux-Control relay channels (the i18n
  `activationMode: {delayedOff, realTime}` pair). **They are the most dangerous decoy in the
  tree**: five plausible-looking sub-second intervals sitting two files away from
  `obdDataStream.json`. They have nothing to do with OBD polling.
- **Host USB enumeration poll, 1 s** (`wireless-communication.md:867-868`, pointing at
  `src/hid/use-devices.ts:141-310`) — the desktop app re-enumerating USB HID to detect
  connect/disconnect. PC-side only; irrelevant in the car, and per `:881-883` it does **not**
  reflect the velo wireless link state at all.

---

## 7. The three things to measure

The sources are exhausted; these require the car.

1. **CAN capture on the OBD port with the dongle fitted.** Gives you period, batching,
   addressing and session behaviour in one shot — every open question in §1–§3 at once. This is
   the only measurement that actually answers them.
2. **Hub powered down, wait >3 s, re-run the 200-read test** (§4.2). Cheapest possible test of
   the one exploitable gap the sources identify.
3. **Re-check the direction of your pass/fail figure** (§3, closing note), since the brief and
   your message disagree on whether the DME reads succeed or fail.

---

## Appendix: profile selection (for reference)

Not a timing question, but it fixes which firmware profile is active and was already
established, so recording it here for completeness.

Selection is **explicit user choice from two dropdowns**. There is no VIN involvement — a
search for `\bvin\b` across `zestek_app` and `zestek_src` returned **0 hits**.

`/home/claude/zestek_src/client/src/pages/switch-settings/channel-edit/use-obd.ts:53-73`:
`obd_version_id` is taken from the selected car's `ObdID`, except when the synthetic brand
`OBD_DEFAULT_SORT_ID = 60` ("OBD Type", `:6` and `:37`) is chosen, in which case the raw
`obd-list.json` SortNo is used directly as a manual protocol override.

For the A90 Supra: **`brand_id = 4`, `car_id = 4`, `obd_version_id = 14`** → `obd-list.json`
entry 14, `"Supra"`.

Two corrections to assumptions in the original brief, both confirmed from
`zestek_app/.webpack/renderer/main_window/index.js` (path built as
`images/OemAdapterConfig/${configVersionId}/${n}/${brandId}/${carId}/function-list.json`):

- **`1080` is a config-data version, not a display resolution.** It is read from
  `OemAdapterConfig/version-control.json` (`{"version": 1080}`) and is the value the updater
  compares against `manifest.json`'s `config.version` to decide whether to download a new
  config bundle.
- **The second path level is a language group, not a device family.** `n = [1,3].includes(language) ? 1 : 2`
  — so `1` serves cn/tw and `2` serves all other locales (`{1:cn, 2:en, 3:tw, 4:de, 5:ja, 6:ko, 7:th, 8:it, 9:es, 10:ar, 11:fr}`).
- **`function-list.json` is a steering-wheel button list, not a signal list** (Horn, Gear Up,
  Cruise +1km/h, Left Turn Signal …). The Supra's has 30 entries, identical SortNos in both
  language trees.

Incidental data bug worth knowing if you ever parse these trees: brand numbering diverges
between the two language dirs above SortNo 19. `1080/1/brand.json` has 20=MG, 21=Isuzu,
22=None; `1080/2/brand.json` has 20=Isuzu, 21=None. So a stored `brand_id` of 20 means
different makes depending on UI language. Toyota is 4 in both, so the Supra is unaffected.
