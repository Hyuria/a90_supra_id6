# Zestek Workstation 1.0.14 — static findings

Source: `Zestek Workstation Setup 1.0.14.zip` → NSIS → `$PLUGINSDIR/app-64.7z` →
`resources/app.asar` (341 MB). The installed copy of `app.asar` on disk is 0 bytes; the
installer's is intact. The asar contains Zestek's complete development tree: C++ sources,
headers, a PDB, and a renderer source map with `sourcesContent` (2,939 original files
recovered).

Purpose of this analysis: interoperability. Establish what the permanently-fitted OBD
dongle asks the car for, so BoostDeck can coexist with it. No licensing, signature or
activation mechanism was examined or altered.

## 1. The A90 Supra is a first-class profile

`resources/OemAdapterConfig/1080/2/4/car.json`:

    {"obdID":14,"SortNo":4,"CustomizeName":"A90 Supra"}

Tree layout is `OemAdapterConfig/<config-version>/<language-group>/<brand>/<model>/`.
CORRECTED: `1080` is a config-DATA VERSION, read from `version-control.json` and compared
against `manifest.json`'s `config.version` by the updater -- NOT a display resolution, as
first assumed here. The second level is a language GROUP, selected by
`n = [1,3].includes(language) ? 1 : 2`, not a device family; group 1 resolves to Chinese
names and group 2 to English (`1080/1/brand.json` vs `1080/2/brand.json`),
Toyota = brand 4, BMW = brand 1. Most Toyota models carry `obdID 1` (generic); BMW
F-Series and MINI F carry `obdID 7`. The A90 Supra alone carries **`obdID 14`**.

## 2. The request set is NOT in the application

`include/ObdDataStructure.h:10-15` — the entire OBD configuration the host sends:

    typedef struct { uint16_t brand_id; uint16_t car_id; uint16_t obd_version_id; } obd_config_t;

Confirmed by `client/src/store/obd-config.ts:5-11`, whose Redux slice holds exactly those
three fields. So the dongle's polling behaviour is firmware-resident and selected by
(brand_id, car_id, obd_version_id). Nothing in the shipped application states which
requests `obdID 14` issues.

## 3. The dongle's data stream is exactly eight signals

`.webpack/renderer/main_window/images/lists/obdDataStream.json` — the authoritative list,
consumed by the knob and indicator config pages
(`client/src/pages/settings/hid-mode/smart-knobs/light/obd.tsx:6`,
`client/src/pages/settings/hid-mode/indicator/obd/data-stream.tsx:6`):

| data_id | signal                | likely OBD-II mode 01 PID (INFERENCE) |
|---------|-----------------------|---------------------------------------|
| 1       | Engine Load           | 0x04                                  |
| 2       | Coolant Temperature   | 0x05                                  |
| 3       | MAP                   | 0x0B                                  |
| 4       | Oil Temperature       | 0x5C                                  |
| 5       | RPM                   | 0x0C                                  |
| 6       | Speed                 | 0x0D                                  |
| 7       | Gear                  | no standard PID                       |
| 8       | Intake Air Temperature| 0x0F                                  |

English labels from the `obdDataStream` object in the inlined `en` locale
(`.webpack/renderer/main_window/index.js`). These `data_id` values are what
`knob_config_t.data_id_1` and `indicator_config_t.data_id` select
(`include/DataStructure.h:57-72`; `data_id_1` is commented `//can or obd`).

**INFERENCE, not established:** that the dongle obtains these via OBD-II mode 01 requests.
Seven of the eight map onto standard mode 01 PIDs, which is suggestive, but the firmware is
the only authority and no protocol strings survive in it. Gear has no standard PID, so at
least one signal must come from a manufacturer-specific request or a broadcast frame.
What would settle it: a CAN trace on the OBD port, or disassembly of
`update/firmware/7/veloObd22_20261111162545.bin`.

Not in the dongle's stream at all: boost (only MAP), oil pressure, lambda/AFR, fuel trims,
ethanol, ignition advance, gearbox temperature, tyre pressures, barometric pressure, MAF.

## 4. `function-list.json` is a button map, not a signal list

`OemAdapterConfig/1080/2/4/4/function-list.json` holds 31 entries for the A90 — Horn,
Gear Up, Gear Down, Volume ±, Talk, Phone, MODE, Up/Down/OK, Cruise Main, LIM, RES CNCL,
Cruise ±1/±10 km/h, SET, Distance, Drive Mode, DSC Off, turn signals, high beam, auto
headlights, BC, washer spray.

These are functions the hub emits **toward** the car. So the device transmits on the bus as
well as reading from it — relevant to contention, and previously unaccounted for.

## 5. Host↔device protocol (eRPC)

`include/Erpc.h:19-25`:

    typedef struct { uint8_t address_; uint8_t function_; uint16_t dataLength_;
                     uint8_t data_[ERPC_MAX_DATA_LENGTH]; } erpc_t;   // pack(1)

`ERPC_MAX_DATA_LENGTH 4160` ("page size"). Error codes `Erpc.h:7-12`: SUCCESS 0,
NOT_READY 1, INVALID_PARAM 2, BUFFER_OVERFLOW 3, CHECKSUM 4, INCOMPLETE_PACKET 5.
Checksum is over the whole packet (`checksum_`, `getChecksum(pData, length)`), and
transfers are chunked (`pushPacket(packet, packet_index)`, `packetIndex_`/`packetCount_`).

Command codes, `include/CommonConfigDefines.h:44-66`:

| code | name                          | code | name                          |
|------|-------------------------------|------|-------------------------------|
| 0x01 | CONFIG                        | 0x0c | SET_FACTORY_CONFIG            |
| 0x02 | INIT_GET_FEATURE_CONFIG       | 0x0d | INIT_GET_FACTORY_CONFIG       |
| 0x03 | GET_FEATURE_CONFIG            | 0x0e | GET_CONFIG_MIGRATION_STATUS   |
| 0x04 | FIRMWARE_UPDATE               | 0x0f | CONFIGURE_TEST_MODE           |
| 0x05 | INIT_CHECK_FIRMWARE           | 0x10 | DISABLE_TEST_MODE             |
| 0x06 | GET_CHECK_FIRMWARE_RESULT     | 0x11 | CONFIG_LOCK_CONFIG            |
| 0x07 | REBOOT                        | 0x12 | INIT_GET_LOCK_CONFIG          |
| 0x08 | CONFIG_BANK_FREE              | 0x16 | ANALYZER_SET_MODE             |
| 0x09 | CONFIG_VELO_CODE              | 0x17 | ANALYZER_SET_FILTER           |
| 0x0a | INIT_GET_VELO_CODE            | 0x18 | ANALYZER_CLEAR                |
| 0x0b | ENABLE_TEST_MODE              | 0x19 | ANALYZER_GET_FRAMES           |

Config IDs (`:38-42`): RPM 2, GEAR 3, ALL 4, FIRMWARE_APP 5, PRO_GEAR 6.
Feature functions (`:43-44`): SET_FEATURE 1, GET_FEATURE 2.

`USB_BUFFER_LENGTH 64` — 64-byte HID reports; the app bundles `node-hid` with a
`HID-win32-x64` prebuild.

The analyzer channel 0x16–0x19 is a raw CAN frame-pull path. Their own comment
(`CommonConfigDefines.h:61-63`) scopes it to SCX Pro (USB PID 11) and says the native side
only registers the values to match the contract, with the authoritative view in `usb-cmd.ts`
and a protocol design document §3. **Not established** whether the veloObd dongle
implements it.

## 6. Firmware container

`include/DataStructure.h:11-15`: `boot_info_t { uint32_t version_number; uint32_t length;
uint32_t crc; }`. `CommonConfigDefines.h:69-71`: `PAGE_MAX_SIZE 2048`,
`FIRMWARE_APP_MAX_SIZE 0x20000` (128 KB), `BANK_2_BEGIN_ADDRESS 0x08020000UL` — an STM32
flash address, so these are STM32 parts with dual-bank A/B update. `CONFIG_CHUNK_SIZE 4096`.

Images in `resources/update/firmware/`: `7/veloObd12_20260814165842.bin` (97,352 B) and
`7/veloObd22_20261111162545.bin` (100,564 B, newest, dated 2026-11-11); plus scx8, scPro8,
drx5, veloSwitch6 and two `1_2025*.bin`. Both veloObd images are under the 128 KB cap.

A background agent reported the firmware as stripped ARM with no recoverable protocol
strings before it was cut off. **That is the agent's finding, not independently verified
here.**

## 7. OpenCAN — a programmable CAN decoder

`include/openCanDataStructure.h`. `open_can_config_t` holds `stream_config[120]`
(each `{is_active, uint16 can_id, size}`), `out_boolean_data[64]`, `out_integer_data[32]`,
`in_boolean_data[16]`, `in_integer_data[8]`, a `pro_gear_config_t`, `bit_rate`, `speed`,
`haltech_keyboard_id`, and `save_to_eeprom`.

Each `frame_config_t` carries `name[32]`, `width` (bits, 1–64), `start_position`,
`byte_order`, `multiplier`, `division`, `offset` — i.e. `physical = raw * mul / div + offset`,
the same decode shape as the BMW SGBD tables. Note all three scaling fields are `uint8_t`,
which bounds what can be expressed.

UI strings exist for the whole editor (stream edit, ID in decimal, width, start position,
byte order, multiplier, division, offset, bit rate, Haltech keypad), including a password
lock on CAN editing. **Not established** whether OpenCAN is exposed on veloObd or only on
SCX Pro / DRX.

## 8. Why this matters for BoostDeck

The dongle needs only eight values. Two of them — coolant and oil temperature — are exactly
the two tiles already working through CDS, which is coincidence rather than mechanism, since
CDS is an independent in-process channel.

The useful consequence: eight signals on a fixed loop is **periodic** contention, not
saturation. That is consistent with the measured ~19% success rate while retries were live.
It supports the design already chosen — `STATUS_BLOCK_LESEN` ($2C, $F300–$F3FF) packing
many DIDs so that one winning transaction refreshes the whole deck, rather than one tile
per transaction.

It also means the dongle is not a source for anything BoostDeck lacks: boost, oil pressure,
lambda, ethanol, timing, fuel trims, gearbox temperature and tyre data are absent from its
stream entirely.

## 9. The rate cannot be changed, and one stop condition exists

`obd_config_t` is three uint16 fields and the firmware-side struct adds only six 5-byte
NRF24 radio addresses (`firmware-host-interface.md:503-512`). There is no rate, interval,
enable or signal-mask field anywhere, and `wireless-communication.md:589` states there is no
host-to-dongle downlink for ordinary data. So the polling rate is fixed in firmware and
nothing in the car can throttle it.

One documented stop condition: `DISCONNECT_REBOOT_DELAY = 1500 ms` then
`EnterStandbyMode()` on loss of the radio link to the Hub
(`wireless-communication.md:494`, `:654`, `:1253`), corroborated by an observed VeloBridge
cycling every ~1.5-2 s through that exact path (`firmware-host-interface.md:1517`).

**CONFIRMED on the car, 2026-11-25.** Standby does halt the car-side read loop. The SCX
steering-wheel hub sits on a quick connect that carries its power; detaching it kills the
hub, the dongle loses its radio peer, and after a few seconds BoostDeck's DME-sourced
values appear. Reported by the user from repeated prior experience, and it matches the
1500 ms DISCONNECT_REBOOT_DELAY plus BoostDeck's own poll interval.

Consequences:

1. The dongle is now established as the SOLE cause of the gateway refusals. Previously
   this was circumstantial -- timing signatures and a correlation with the dongle being
   fitted. It is now a demonstrated causal chain with a reproducible off switch.
2. The contention is gated on the HUB having power, not on the dongle's own power and not
   on ignition state. The dongle stays powered in the OBD port throughout; it idles
   because it has no radio peer.
3. There is therefore no software route to making the dongle back off while the hub is
   attached: no host-to-dongle downlink exists for ordinary data, and the poll rate is
   fixed in firmware. The link state is the only lever.

Also established: the dongle can WRITE to the bus. `images/lists/Obd.json` exposes a
clear-DTC function, and the 31-entry button map is transmitted toward the car. Both are
user-triggered, not periodic.

## 10. Exhausted: the polling period is not in the shipped software

Zero hits across the app, the 279 recovered source files and the config tree for `7DF`,
`7E0`, `7E8`, `ISOTP`, `CANTP`, `tester present`, `0x3E`, `ReadDataByIdentifier`, `DID` or
`mode 01`. The app's own architecture doc (`zestek_app/CLAUDE.md:20-30`) ends its chain at
the USB HID device; the only car-side sentence in 288 KB of contracts is
`wireless-communication.md:122`, the dongle "reads the vehicle bus ... packages velo_t".
The firmware is stripped ARM Thumb with no protocol strings.

Decoys deliberately excluded: `images/lists/holdTime.json` (1s/1.5s/2s/2.5s/3s -- veloSwitch
relay hold times, two files from `obdDataStream.json`), `NRF_IRQ_DELAY = 260 ms` (an IRQ
semaphore wait, shared by all six velo projects), the 7-retries/2 ms ARC/ARD figures
(NRF24 auto-retransmit on the dongle-to-Hub hop) and the SCX Pro CAN-analyser timings
(60 ms / 5 s / 65.5 s, different device). None is an OBD poll rate.

Only remaining route to the period, batching, addressing and session behaviour is a CAN
capture on the OBD port with the dongle fitted. That single measurement answers all four.

## 11. Open questions

1. Does the dongle poll with OBD-II mode 01, UDS $22, or passive listening? Where does
   Gear come from, having no standard PID?
2. What is its polling period? This sets the contention duty cycle and is the single number
   that would most improve the read strategy.
3. Does `obdID 14` select a BMW-platform request set, given the A90 is a B58/NBT Evo car
   and BMW F-Series uses `obdID 7`?
4. Is the analyzer channel (0x16–0x19) or OpenCAN present on veloObd? If either is, the
   dongle itself could report what it sees on the bus.
