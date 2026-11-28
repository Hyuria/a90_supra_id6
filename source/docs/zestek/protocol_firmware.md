# Zestek host↔device protocol and firmware layout

Documentation for interoperability. Static analysis and reading only: no image was
modified, no flashing tool was produced, nothing that writes to a device was built,
and no licensing, DRM, activation or signature mechanism was examined or circumvented.

Companion document: **`firmware_timing.md`** — the VeloOBD dongle's request loop in
time (periods, PID set, CAN IDs, bit timing, RX filters). Read that one for the
on-car behaviour; this one is the protocol and container reference.

## Scope note — which findings apply to the dongle

The vendor's codebase covers nine products on one shared protocol. SCX, SCX Pro, DRX,
VeloSwitch, VeloBridge, BCM, LCM and VeloData are **not** the OBD dongle. Everything
below is tagged. The dongle is **PID 7**, firmware project `veloObd`.

---

## 1. Sources and how they were obtained

| Source | What it gave |
| --- | --- |
| `zestek_app/include/CommonConfigDefines.h` | `USB_CMD_*` opcode values, buffer/page constants |
| `zestek_app/include/Erpc.h`, `parser/Erpc.cpp` | eRPC struct, error codes, checksum, fragmentation |
| `zestek_app/include/ObdDataStructure.h` | `obd_config_t` |
| `zestek_app/parser/cpp_code.cc`, `parser/my_addon.cc` | native packet construction, per-PID dispatch |
| **`zestek_app/.claude/contracts/firmware-host-interface.md`** (2134 lines) | the vendor's own single-source-of-truth contract — the most authoritative document in the tree |
| `zestek_app/.claude/contracts/wireless-communication.md` (1286 lines) | NRF24 link layer (referenced, not exhausted) |
| `zestek_app/.webpack/main/index.js.map`, `.../renderer/main_window/index.js.map` | **full original TypeScript** via `sourcesContent` |
| `zestek_raw/_app/resources/OemAdapterConfig/` | brand / car / OBD-profile tables |
| `zestek_raw/_app/resources/update/firmware/` | firmware images + manifest |
| `zestek_app/build/Release/my_addon.pdb` | symbol inventory cross-check |

**Recovering the TypeScript.** Both webpack sourcemaps in the tree are truncated by
exactly two characters (they end mid-`"sourceRoot":"` and are missing the final
`"}`). Appending `"}` makes them parse, after which `sourcesContent` yields the
complete original sources. `/home/claude/tools/smap.py` does this. This is how
`src/constants/usb-cmd.ts`, `src/hid/device.ts`, `src/analyzer/erpc-packet.ts` and
`src/hid/use-devices.ts` were read verbatim rather than from minified output.

---

## 2. Device inventory and USB identity

`VID = 0x1818` for every Zestek device
(`firmware-host-interface.md:68`; `src/hid/use-devices.ts:27`
`export const ZESTEK_VID = 0x1818;`). Products are distinguished by PID only.

| PID | Device | Firmware project | MCU | Class |
| --- | --- | --- | --- | --- |
| 5 | SCX | `sc` | STM32G474RCTx | A (eRPC config) |
| 6 | VeloSwitch | `veloSwitch` | STM32G474CCTx | A |
| 7 | **VeloOBD — the dongle** | **`veloObd`** | **STM32G474CCTx** | B |
| 8 | BCM | `veloBcm` | STM32G474CCTx | B |
| 9 | LCM | `veloLcm` | STM32G474CCTx | B |
| 10 | Token (virtual debug device, no hardware) | — | — | — |
| 11 | SCX Pro | `scPro` | STM32G474RCTx | A (chunked) |
| 12 | DRX | `sc` (build variant) | STM32G474RCTx | A |
| 13 | VeloData | `veloData` | STM32G474CCTx | B |
| 14 | VeloBridge | `allRBcmLcm` | STM32G474CCTx | B |

Sources: `firmware-host-interface.md:18-39` and `:51-60`;
`src/hid/use-devices.ts:35-92` for the host's `PredefinedDevices` list.

Class A/B distinction (`firmware-host-interface.md:16,25`): class A devices own a
large config struct read/written over eRPC; class B devices "只通过 velo/factory USB
CMD 通信" — only velo/factory commands. **In practice the dongle is a hybrid** — see
§4.3, which flags a contradiction inside the vendor's own contract.

### bcdDevice versioning

`bcdDevice` is the firmware's version marker and the host uses it for update
decisions. Registered values (`firmware-host-interface.md:84-92`):

| Device | bcdDevice |
| --- | --- |
| SCX | `0x0108` |
| DRX | `0x0105` |
| SCX Pro | `0x0108` |
| VeloSwitch | `0x0107` |
| BCM / LCM | `0x0103` each |
| **VeloOBD** | **supra branch `0x010D` · main branch `0x010A`** |
| VeloData | `0x0108` |
| allRBcmLcm / VeloBridge | `0x0103` |

The shipped dongle image reads `0x010C` directly from its own USB device descriptor
(`7/veloObd12_20260814165842.bin:0x017bc0`), i.e. one revision below the supra-branch
head and two ahead of main. Note the vendor keeps a standing warning that this table
has drifted from the firmware repeatedly and that the firmware's `usbd_desc.c` bytes
are the only authority (`firmware-host-interface.md:94`) — so treat `0x010D` as the
contract's claim and `0x010C` as what actually shipped in this build.

---

## 3. Opcode table

Values from `zestek_app/include/CommonConfigDefines.h:44-69` and
`src/constants/usb-cmd.ts:39-63`, which are byte-identical mirrors. Support matrix
from `firmware-host-interface.md:111-136`. The vendor maintains three mirrored copies
(host C++, host TS, and one `Core/driver/CommonConfigDefines.h` per firmware project)
that must be kept in sync by hand (`:155-176`).

| Opcode | Name | Host sends? | **OBD (PID 7)** | Other devices | Purpose |
| --- | --- | --- | --- | --- | --- |
| `0x00` | *reserved* | — | — | — | `usb-cmd.ts:12` |
| `0x01` | `USB_CMD_CONFIG` | Y | **Y** | all | Write config. Payload = `operate_config_t` header + data |
| `0x02` | `USB_CMD_INIT_GET_FEATURE_CONFIG` | Y | **Y** | all | Begin config read |
| `0x03` | `USB_CMD_GET_FEATURE_CONFIG` | Y | **Y** | all | Fetch config packet-by-packet |
| `0x04` | `USB_CMD_FIRMWARE_UPDATE` | Y | **Y** | all | Firmware page write. 6-byte `operate_firmware_t` header + 2048-byte page |
| `0x05` | `USB_CMD_INIT_CHECK_FIRMWARE` | Y | **Y** | all | Start device-side CRC. Payload = version (4B LE) + length (4B LE), **CRC not included** |
| `0x06` | `USB_CMD_GET_CHECK_FIRMWARE_RESULT` | Y | **Y** | all | Read back 4-byte LE CRC |
| `0x07` | `USB_CMD_REBOOT` | N | **Y** | all | Reboot **with** `switchBank()` |
| `0x08` | `USB_CMD_CONFIG_BANK_FREE` | N | **Y** | all | Free / migrate the opposite config bank |
| `0x09` | `USB_CMD_CONFIG_VELO_CODE` | N | **Y** | all | Write `velo_config_t` (30 B) — NRF pairing address |
| `0x0a` | `USB_CMD_INIT_GET_VELO_CODE` | N | **Y** | all | Read `velo_config_t` |
| `0x0b` | `USB_CMD_ENABLE_TEST_MODE` | N | N | Switch only | |
| `0x0c` | `USB_CMD_SET_FACTORY_CONFIG` | N | **N** | SC/SCPro/BCM/LCM/Switch/VeloBridge | Write `factory_config_t` (28 B) |
| `0x0d` | `USB_CMD_INIT_GET_FACTORY_CONFIG` | N | **N** | same | Read factory config |
| `0x0e` | `USB_CMD_GET_CONFIG_MIGRATION_STATUS` | N | N | SC only | Returns `statusArray[1]`: 0 = not migrated, 1 = success, 2 = failed/in-progress |
| `0x0f` | `USB_CMD_CONFIGURE_TEST_MODE` | N | N | Switch only | (was misspelled `CONFIGER` before 2026-04-12) |
| `0x10` | `USB_CMD_DISABLE_TEST_MODE` | N | N | Switch only | Migrated from `0x0e` on 2026-04-12 |
| `0x11` | `USB_CMD_CONFIG_LOCK_CONFIG` | N | N | SCX Pro only | Write 17 B `lock_config_t` |
| `0x12` | `USB_CMD_INIT_GET_LOCK_CONFIG` | N | N | SCX Pro only | Read 17 B `lock_config_t` |
| `0x13` | `USB_CMD_FACTORY_TEST` | N | **N** | SC, DRX, SCX Pro | Production-fixture test; sub-command space below |
| `0x14` | — | — | — | — | unassigned |
| `0x15` | `USB_CMD_CLEAN_RESET` | **N** | **Y** | all 6 class-B + Switch | `__disable_fault_irq(); NVIC_SystemReset();` — **no** bank switch. Caller is the production fixture, **not** the Workstation |
| `0x16` | `USB_CMD_ANALYZER_SET_MODE` | Y | N | SCX Pro only | CAN capture mode: 0 off / 1 RX / 2 TX / 3 both |
| `0x17` | `USB_CMD_ANALYZER_SET_FILTER` | Y | N | SCX Pro only | Full replacement of device-side exclude table, ≤128 IDs (ext ≤32), multi-packet |
| `0x18` | `USB_CMD_ANALYZER_CLEAR` | Y | N | SCX Pro only | Clear counters + frame buffer, leaves mode/filters |
| `0x19` | `USB_CMD_ANALYZER_GET_FRAMES` | Y | N | SCX Pro only | Batch frame pull: 10-byte batch header + 14 B × ≤3 frames |

`0x13` sub-command space (shared code points across all devices, unimplemented ones
return `BAD_PARAM`/`NOT_IN_TEST_MODE`), `firmware-host-interface.md:138`:
`0x00 ENTER`, `0x01 SET_CONTROL`, `0x02 SET_DAC`, `0x03 CAN_SEND`, `0x04 NRF_PAIR`,
`0x05 LIGHT_TEST`, `0xFF EXIT`.

**Dongle-relevant corrections the vendor logged against its own earlier claims:**

- `0x13` is **not** implemented on veloObd. The contract once said it was; a
  two-agent re-review on 2026-07-11 found zero `FACTORY_TEST` hits across all
  branches and retracted it (`:131`, `:138` strikethrough).
- `0x0c`/`0x0d` are **not** implemented on veloObd despite a source comment in
  `veloObd/Core/driver/CommonConfigDefines.h:45` claiming they were added. There is
  no handler case; the device silently ignores them. The contract marks the comment
  stale and the `N` authoritative (`:146`). Product decision 2026-04-16: OBD and
  VeloData do not need factory config (`:151`, `:682-683`).

### Sub-opcodes inside `USB_CMD_CONFIG` / eRPC

Two further small enumerations ride inside the eRPC layer.

`FunctionID` (eRPC header byte 6), `firmware-host-interface.md:227-230` and
`CommonConfigDefines.h:42-43`:

| ID | Name |
| --- | --- |
| 1 | `FUNCTION_ID_SET_FEATURE` |
| 2 | `FUNCTION_ID_GET_FEATURE` |

`Config ID` (the `featureId` argument to the host's `StreamControl` entry point),
`CommonConfigDefines.h:37-41`, `firmware-host-interface.md:234-240`:

| ID | Name | Dispatches to (`cpp_code.cc:255-274`) |
| --- | --- | --- |
| 2 | `CONFIG_ID_RPM` | `set_rpm(pid)` |
| 3 | `CONFIG_ID_GEAR` | `set_gear(pid)` |
| 4 | `CONFIG_ID_ALL` | `set_all(pid, page_id)` — **the dongle path** |
| 5 | `CONFIG_ID_FIRMWARE_APP` | `set_firmware(page_id)` |
| 6 | `CONFIG_ID_PRO_GEAR` | `set_pro_gear(pid)` |

Native addon entry `function_type` selector (`parser/my_addon.cc:320-326`) — this is
the JS→C++ boundary, not a wire opcode:
`0 SINGLE_FEATURE`, `1 ALL_FEATURES`, `2 STREAM_CONTROL`, `3 INIT_GET_FEATURE`,
`4 GET_FEATURE`, `5 UPDATE_FEATURE_TO_REDUX`, `6 WRITE_FIRMWARE_APP`.

And the `set_number_feature` sub-dispatch on `data[0]` (`cpp_code.cc:289-324`), where
**`9` is the one that matters for the dongle**:

| `data[0]` | Handler |
| --- | --- |
| 0 | `set_single_feature` |
| 1 | `set_key_feature` |
| 2–4 | `set_indicator_config` / `_color` / `_interval` |
| 5–7 | `set_knob_config` / `_color` / `_interval` |
| 8 | `set_brightness_feature` |
| **9** | **`set_brand_car_feature`** |
| 10 | `set_can_save_to_eeprom_feature` |

---

## 4. eRPC wire format

### 4.1 Frame layout — 66 bytes fixed

`firmware-host-interface.md:212-221`, cross-checked against
`src/analyzer/erpc-packet.ts:1-19` and `parser/Erpc.cpp`:

| Offset | Len | Field | Notes |
| --- | --- | --- | --- |
| 0 | 1 | `ReportID` | always 0 |
| 1–2 | 2 | `PacketIndex` | **little-endian** |
| 3–4 | 2 | `PacketCount` | **little-endian** |
| 5 | 1 | `AddressID` | always 0 (`ADDRESS_ID_DEFAULT`, `CommonConfigDefines.h:70`) |
| 6 | 1 | `FunctionID` | the `USB_CMD_*` opcode (confusingly named; the "FunctionID" table in §3's sub-opcodes is a different field used inside payloads) |
| 7–8 | 2 | `Length` | little-endian payload length |
| 9…n | var | `Data` | payload |
| n+1 | 1 | `Checksum` | see §4.2 |

The device-side view drops the ReportID, so **firmware offsets are host offsets − 1**:
`src/analyzer/erpc-packet.ts:8-10` —
"`buffer[0-1]=PacketIndex(LE16) buffer[2-3]=PacketCount(LE16) buffer[4]=AddressID(0)
buffer[5]=FunctionID buffer[6-7]=Length(LE16) buffer[8..]=Data`", and
"`上位机读时 packet[0]=ReportID、数据从 packet[9] 起（即固件偏移 +1）`".

The logical stream (= the firmware's `erpc_buffer_` memory image) is
`[addr, func, len_lo, len_hi, ...data, checksum]`, fragmented across packets at
**60 bytes per packet** (`PAYLOAD_PER_PACKET`, `erpc-packet.ts:29` — "`USB_BUFFER_LENGTH(64) − index(2) − count(2)`").
`PacketCount = ceil((len + 5) / 60)`; the final packet is zero-padded
(`erpc-packet.ts:52-78`).

**A 66 vs 65 discrepancy worth knowing about.** The contract states "Feature Report
大小 66 bytes" (`:70`) and the frame table runs to offset 65. But the image's own HID
report descriptor (`7/veloObd12_20260814165842.bin:0x017b4c`, 69 bytes) declares the
Feature report as Report Size 8 × Report Count **64**:

```
06 00 ff 09 00 b1 02 75 08 95 40
   Usage Page (Vendor FF00), Usage 0, Feature(Data,Var,Abs), size 8, count 64
```

and the host builds **65**-element writes — `erpc-packet.ts:50-51`: "每包统一补齐到
65 元素（1×ReportID + 64×ERPC）". 64 payload bytes + 1 report-ID byte = 65. The
contract's "66" appears to count one byte more than the descriptor and the host code
agree on. If you implement a writer, follow `erpc-packet.ts` (65) and treat 66 as
documentation drift.

Also from the same report descriptor: the dongle additionally presents as a
**Generic Desktop / Joystick** with 32 one-bit buttons plus 60 vendor bytes of Input
report, and a 64-byte vendor Output report. That is the mechanism behind
`firmware-host-interface.md:991` §6.8 — hub button state is exposed to the host
read-only through the browser Gamepad API.

### 4.2 Checksum

16-bit sum with **carry fold**, then one's complement of the low byte:

```c
uint16_t sum16 = 0;
for (i = 0; i < n; i++) sum16 += byte[i];
while (sum16 >> 8)
    sum16 = (sum16 & 0xFF) + (sum16 >> 8);
uint8_t checksum = (~sum16) & 0xFF;
```

`firmware-host-interface.md:256-262`. The shipped C++ performs one fold per byte
rather than a trailing loop (`parser/Erpc.cpp:14-22`) — equivalent, since one byte can
carry at most once. TS mirror: `src/analyzer/erpc-packet.ts:37-45`.

**Coverage**: `[addr .. end of data]`, i.e. `len + 4` bytes — *excluding* ReportID,
PacketIndex and PacketCount, and excluding the checksum byte itself
(`parser/Erpc.cpp:106-111`; `erpc-packet.ts:15`).

The contract previously documented this wrongly as `~(sum_of_all_bytes & 0xff)` —
truncate-then-invert with no carry fold — and corrected the text on 2026-09-14 after
finding all five implementations agree on the folding form. Their own counter-example
(`firmware-host-interface.md:264`): for `{0x80, 0x80}` the old formula gives `0xFF`,
the implementations give `0xFE`. Use the folding form.

### 4.3 Fragmentation and the index/count protocol

`parser/Erpc.cpp:30-88` (`pushPacket`) and `:114-188` (`pullPacket`):

- The sender writes `PacketIndex` and `PacketCount` into each packet, copies
  `packetPayloadSize` (60) bytes from the logical stream at
  `index × packetPayloadSize`, and on the **final** packet copies only
  `remainder = (len + 4) % 60` bytes then appends the checksum at `pData + remainder`
  (`:67-86`).
- The receiver latches `dataLength_` from the first packet only
  (`:143-144`: `if (packetIndex_ == 0) erpc_buffer_.dataLength_ = *pDataLength;`),
  reassembles, recomputes the checksum over `len + 4` bytes, and compares against the
  byte at `packet + 4 + remainder` (`:171-173`).
- Request/response pairing is **by echoed FunctionID, not by a sequence number.**
  `src/analyzer/erpc-packet.ts:156` — `if ((packet[6] & 0xff) !== reqFunc) return null; // 串台判废`
  ("cross-talk, discard"). A response whose opcode echo does not match the request is
  thrown away, as is one that fails the checksum (`:159`). There is no transaction ID,
  so a late response to an earlier request is indistinguishable from a matching one if
  the opcodes coincide — the host's only defence is serialising requests.

### 4.4 Error codes

`zestek_app/include/Erpc.h:6-11`, surfaced to JS as strings by
`parser/my_addon.cc:140-162`:

| Value | Macro | Set when |
| --- | --- | --- |
| 0 | `ERPC_SUCCESS` | complete, checksum matched |
| 1 | `ERPC_ERROR_NOT_READY` | default state; also returned for every non-final packet of a multi-packet pull (`Erpc.cpp:146-151`) |
| 2 | `ERPC_ERROR_INVALID_PARAM` | `packetIndex > packetCount` or `packetCount == 0` (`:137-141`) |
| 3 | `ERPC_ERROR_BUFFER_OVERFLOW` | total length > `ERPC_MAX_DATA_LENGTH`, or `packetCount > ERPC_MAX_DATA_LENGTH / payloadSize` (`:46-50`, `:131-135`) |
| 4 | `ERPC_ERROR_CHECKSUM` | received ≠ computed (`:179-183`) |
| 5 | `ERPC_ERROR_INCOMPLETE_PACKET` | **declared but never assigned anywhere in the shipped source** |

These are *host-library* status values, not wire codes — the device does not send
them back. Device-side failure is reported, where at all, inside the payload of the
specific command (e.g. `0x0e`'s migration status byte, or the analyzer commands'
`data[0] = status` / `data[1] = extra`, `erpc-packet.ts:200-213`).

### 4.5 Constants

`CommonConfigDefines.h` / `Erpc.h`, tabulated at `firmware-host-interface.md:244-250`:

| Constant | Value | Meaning |
| --- | --- | --- |
| `USB_BUFFER_LENGTH` | 64 | device-side buffer size |
| `PAYLOAD_PER_PACKET` | 60 | 64 − index(2) − count(2) |
| `ERPC_MAX_DATA_LENGTH` | 4160 | max eRPC data, commented "page size" |
| `PAGE_MAX_SIZE` | 2048 | firmware page |
| `FIRMWARE_APP_MAX_SIZE` | `0x20000` (128 KiB) | app region |
| `CONFIG_CHUNK_SIZE` | 4096 | **config only, unrelated to firmware** |
| `BANK_2_BEGIN_ADDRESS` | `0x08020000` | second flash bank |
| `NRF_ADDRESS_SIZE` | 5 | NRF24 address length |
| `CAN_SIGNAL_NAME_MAX_LEN` | 32 | |

`operate_config_t` = `{ uint16_t offset; uint16_t length; }` — 4 bytes.
`operate_firmware_t` = `{ uint32_t offset; uint16_t length; }` — 6 bytes.
`boot_info_t` = `{ uint32_t version_number; uint32_t length; uint32_t crc; }`.
All from `zestek_app/include/DataStructure.h:9-26`, `#pragma pack(push, 8)`.

---

## 5. Transport

### 5.1 USB HID, and nothing else

The Workstation's only device link is USB HID via `node-hid`. The complete transport
layer is `src/hid/device.ts` (155 lines, recovered in full):

- enumeration: `HID.devices()` / `HID.devices(vid, pid)` (`:61-73`)
- write: `currentDevice.sendFeatureReport(Buffer.from(data))` (`:84`)
- read: `currentDevice.getFeatureReport(reportId, length)` (`:102`)
- construction: `new HID.HID(vid, pid)` (`:115`)

**All traffic is HID Feature reports** (SET_REPORT / GET_REPORT on the control
endpoint), not interrupt transfers — note that the dongle *does* declare interrupt
endpoints `0x81` IN and `0x01` OUT, 64 bytes, `bInterval 1`
(`7/veloObd12_20260814165842.bin:0x017ac4`, `:0x017acb`), but those carry the Joystick
input report, not eRPC.

There is **no serial, no Bluetooth and no BLE path** in the host application. The only
non-HID device link anywhere in the system is NRF24 radio, and that is
**device-to-device**, never host-to-device (§5.3).

Per-device connection pool, keyed `` `${vid}-${pid}` `` (`device.ts:33`). Note the
pool's bug history documented in its own comments: the key order must be
`(vid, pid)` at every call site or the pool splits into two namespaces and
`pruneStaleDevices` deletes live handles every second (`:30-32`, regression `b03e1fd`).
`pruneStaleDevices` (`:40-59`) exists because node-hid has no disconnect event.

Polling: `useSyncDevices` enumerates once per second and, on change, waits 300 ms for
the device to settle then calls `GetAllFeature(pid, vid)`
(`src/hid/use-devices.ts:146-356`). PID 7 has its own case (`:282-285`).

### 5.2 Which device the Workstation talks to

**Directly, over USB, whichever device is plugged into the PC.** There is no relay or
tunnelling in the host protocol: the Workstation opens `(0x1818, 7)` and speaks eRPC
to the dongle itself. `AddressID` is the only field that could address a device behind
another, and it is hard-coded 0 everywhere (`ADDRESS_ID_DEFAULT`,
`CommonConfigDefines.h:70`; `erpc-packet.ts:27`), with `Erpc.h:19` describing it as
"设备地址 同一个网络的多个对象" — an address for multiple objects on one network,
reserved but unused.

So to configure the dongle you **unplug it from the car's OBD port and plug it into
the PC**. The `0x1818:0x0007` HID interface is the configuration channel; the OBD
connector is the vehicle channel. They are not bridged.

### 5.3 How the dongle reaches the hub: NRF24, not USB

The dongle→hub link is a 2.4 GHz NRF24 radio link, entirely separate from USB. Direct
evidence in the firmware image, `.rodata` at
`7/veloObd12_20260814165842.bin:0x017700-0x017780`:

```
requestDataHIgh   requestDataLowT   nrfTask   usbTask
nrfTxQueue   can2Mutex   nrfMutex   spiSemaphore   irqSemaphore   nrfSemaphore
```

Three concurrent subsystems: CAN polling (`requestData*`, `can2Mutex`), the radio
(`nrfTask`, `nrfTxQueue`, `nrfMutex`, `nrf`/`spi`/`irq` semaphores — NRF24 is an SPI
part), and USB (`usbTask`). The dongle's `init()` seeds a 5-byte field with `0x55`
(`:0x02f9a`, `NRF_ADDRESS_SIZE = 5`), the classic NRF24 default pipe address.

Pairing is configured over USB with `0x09`/`0x0a` (`velo_config_t`, 30 B) — this is
what the Workstation's "velo code" UI writes. Protocol-layer detail lives in
`.claude/contracts/wireless-communication.md`, which also records the dongle's
channel allocation: veloObd uses velo protocol `sub_PID = 0x03` and NRF24 **Pipe 3**,
and because VeloData shares that allocation the two are mutually exclusive in the BOM
and must not be fitted to the same vehicle (`firmware-host-interface.md:684-685`).

So the full chain is:

```
PC ──USB HID Feature reports (eRPC)──> [whichever device is plugged in]

in the car:
  OBD port ──CAN 500k──> VeloOBD dongle ──NRF24 2.4GHz (Pipe 3)──> steering-wheel hub
```

### 5.4 Firmware update transport

Host-driven, over the same HID channel
(`docs/firmware-update-report/report.md:70-88`):

1. `readBinaryFile` reads the `.bin`, returns `{data, length, crc: crc.crc32(data)}`
   (`src/hid/device.ts:138-154`).
2. `WRITE_FIRMWARE_APP` loads it into the native `firmware_app[0x20000]` buffer,
   pre-filled `0xFF` (`my_addon.cc:205-215`).
3. `CONFIG_ID_FIRMWARE_APP` + `0x04` writes it page-wise: `operate_firmware_t`
   (offset u32, length u16 = `PAGE_MAX_SIZE` 2048) + 2048 data bytes
   (`cpp_code.cc:225-239`).
4. `0x05` starts the device CRC with version + length (no CRC in the payload);
   `0x06` reads the device's 4-byte LE result; the host compares against its own
   CRC32.
5. `0x07` reboots with bank switch. `0x08` frees/migrates the other bank.
6. SC (PID 5) additionally gates on `0x0e` migration status when
   `bcdDevice ≥ 0x0102`; **the dongle does not** (`report.md:215-217`).

There is no signature or authenticity check in this path — integrity only, via a
host-supplied CRC32. Noted as an observation; nothing here was tested or exercised.

---

## 6. The dongle's configuration object

`obd_config_t`, firmware side (`firmware-host-interface.md:646-658`):

```c
typedef struct {
    uint16_t brand_id;
    uint16_t car_id;
    uint16_t obd_version_id;
    velo_config_t velo_config;   // 30 B, via USB CMD 0x09 / 0x0a
} obd_config_t;                  // 2+2+2+30 = 36 B (no factory_config)
```

Host side it is only the first three fields
(`zestek_app/include/ObdDataStructure.h:10-15`, `#pragma pack(push, 8)` → 6 bytes),
with an nlohmann JSON mirror `obd_config_t_for_json`
(`include/ObdDataStructureForJson.h:10-16`).

The live instance in the dongle's RAM is at **`0x200005DC`**, recovered from literal
pools at `7/veloObd12_20260814165842.bin:0x03350` and `:0x03bc0`, with every read
being `ldrh [r3, #4]` = `obd_version_id`. See `firmware_timing.md` §4 for the
complete dispatch.

### 6.1 Writing it: two paths

**(a) Whole struct, `CONFIG_ID_ALL`.** `cpp_code.cc:160-167`, `case 7`:

```c
operate_config.offset = offsetof(obd_config_t, brand_id);   // 0
operate_config.length = sizeof(obd_config);                 // 6
// buffer = [offset u16][length u16][brand_id u16][car_id u16][obd_version_id u16]
erpcTx.erpcInitPushPacket(USB_BUFFER_LENGTH, ADDRESS_ID_DEFAULT,
                          USB_CMD_CONFIG, whole_packet_length /* 10 */, buffer);
```

Note the pointer arithmetic on `:166` adds `operate_config.offset` to an already-cast
`&obd_config.brand_id`; harmless only because `offset == 0`.

**(b) Just brand + car, `set_brand_car_feature`.** Host assembles
`[9, deviceId, idx_hi, idx_lo, brand_lo, brand_hi, car_lo, car_hi, ver_lo, ver_hi]`
(`src/pages/settings/hid-mode/hid-napi/brand-car.ts:8-20`), and the native side
reconstructs and emits an 8-byte payload
(`cpp_code.cc:395-423`):

```c
uint16_t brand_id = data[4] | (data[5] << 8);
uint16_t car_id   = data[6] | (data[7] << 8);
cfg.brand_id = brand_id; cfg.car_id = car_id;
operate_config.offset = (uint8_t*)&cfg.brand_id - (uint8_t*)&cfg;   // 0
operate_config.length = sizeof(uint16_t) * 2;                        // 4
erpcTx.erpcInitPushPacket(64, 0, 1 /* FUNCTION_ID_SET_FEATURE */, 8, buffer);
```

**Bug worth knowing if you build a client:** `set_brand_car_feature` writes only
`brand_id` and `car_id` — length 4. The host passes `versionId` in `data[8..9]`
(`brand-car.ts:18-19`) but the native handler never reads it. So path (b) cannot set
`obd_version_id`; only path (a) can. A second, smaller issue: `brand-car.ts:13`
computes the packet index high byte as `index / 256` in JavaScript — real division, not
integer — which would emit a fractional value for any `index ≥ 256`. It is harmless
only because `index` is pinned to 0 (`:7`).

### 6.2 The profile and vehicle tables

`obd_version_id` indexes `OemAdapterConfig/obd-list.json` (711 B, 15 entries):

```
1 ISO15765-4 Classic 500K   2 ISO15765-4 Classic 250K   3 ISO15765-4 Extended 500K
4 ISO15765-4 Extended 250K  5 GTR R35 Classic 500K      6 Honda FK7 FK8
7 MINI F56                  8 Pass mode                 9 Audi B9.5
10 Classic Low Freq        11 Extended Low Freq        12 Extended Pass Mode
13 EMIRA                   14 Supra                    15 MX5 ND2
```

`brand_id` indexes `brand.json` and `car_id` indexes that brand's `car.json`, whose
entries carry the mapping to the profile. The tree is
`OemAdapterConfig/<config-version>/<language-group>/<brand>/<model>/`: `1080` is the
config **data version** (matching `version-control.json` → `{"version": 1080}`), and
the next level is a **language group** — `1/` carries Chinese names
(`{"SortNo":4,"CustomizeName":"丰田"}` = Toyota) and `2/` the English equivalents, with
identical IDs. Both groups give the same answer:

```json
{"obdID":14,"SortNo":4,"CustomizeName":"A90 Supra"}
```

So the host's job is to resolve (brand, car) → `obdID` and write all three. For an
A90 Supra that is **brand 4, car 4, `obd_version_id` 14**.

`OemAdapterConfig/version-control.json` → `{"version": 1080}`, matching the `1080/`
directory name; the app downloads config and firmware in parallel at start-up behind a
gate with a 30 s watchdog (§8).

### 6.3 Is the dongle's bus behaviour data-driven? Yes — but not table-driven

**Yes, in the sense that matters for interoperability:** one host-writable 16-bit field
(`obd_version_id`) selects the request IDs, the poll periods, the bit rate, the RX
filter set, and whether the dongle transmits at all.

**No, in the sense of a downloadable signal table:** there is no PID table, DID table,
CAN-ID table or per-car parameter block in the image. The `.rodata`/`.data` region is
~1.3 KiB and holds only RTOS object names, USB descriptors and pointer tables. The
per-profile behaviour is compiled branch logic. Corroborating that: the USB product
string is `Zestek VeloObd (Not for Audi B9.5)`
(`7/veloObd12_20260814165842.bin:0x177ac`) — per-variant builds, not per-variant data.
Full evidence in `firmware_timing.md` §4 and §6.

### 6.4 A contradiction inside the vendor's contract

`firmware-host-interface.md:25` classes OBD as class B — "不走 ERPC" (does not use
eRPC) — and `:660` repeats that the host's `obd_config_t` "不参与 ERPC 传输" (does not
participate in eRPC transport).

Both are contradicted by the same document and by the shipped code:

- the support matrix at `:113-115` marks `0x01`/`0x02`/`0x03` as **`Y` for OBD**;
- `cpp_code.cc:160-167` builds a real `USB_CMD_CONFIG` eRPC packet for `pid == 7`;
- `cpp_code.cc:44` returns `sizeof(obd_config_t)` for `pid == 7`;
- `cpp_code.cc:72-76` memcpys an eRPC `GET_FEATURE_CONFIG` reply into `obd_config`;
- `my_addon.cc:83-88` and `:260-265` handle `case 7` for both directions;
- `use-devices.ts:282-285` calls `GetAllFeature(OBD_PID, ZESTEK_VID)`;
- `report.md:217` notes OBD is "B 类，但有 native case 7" — class B, but has a native
  case 7.

**Treat the dongle as eRPC-capable for `0x01`/`0x02`/`0x03`.** The accurate statement
of its class-B-ness is narrower: it has no *large* config struct and no
`factory_config` (`0x0c`/`0x0d` genuinely absent). Implement against the matrix at
`:113-136`, not the prose at `:25`.

---

## 7. Firmware images

### 7.1 What shipped

`zestek_raw/_app/resources/update/firmware/`, indexed by `manifest.json`:

| Dir | File | Size | Manifest version | Device |
| --- | --- | --- | --- | --- |
| 5 | `scx8_20260914230511.bin` | 73,712 | 1.8 | SCX |
| 6 | `veloSwitch6_20260908171957.bin` | 46,560 | 1.6 | VeloSwitch |
| **7** | **`veloObd12_20260814165842.bin`** | **97,352** | **1.12** | **VeloOBD** |
| 8 | `1_20251208055728.bin` | 51,376 | 0.1 | BCM |
| 9 | `1_20251208060339.bin` | 51,376 | 0.1 | LCM |
| 11 | `scPro8_20260917012258.bin` | 85,192 | 1.8 | SCX Pro |
| 12 | `drx5_20260914230731.bin` | 73,472 | 1.5 | DRX |

Dirs 8 and 9 hold **byte-identical** images
(`md5 e50e51a1ce3933d043a057f79751d3f0` both) under different names — consistent with
BCM and LCM being compile-time variants of one project, though the manifest and the
host treat them as separate PIDs.

**`veloObd22_20261111162545.bin` (100,564 B) is not in the installer tree** — the
1.0.14 installer carries only `veloObd12`. It was later staged from the *installed*
application directory, which had pulled it from the vendor's update feed, and proved
to be **v1.22** (`bcdDevice 0x0116`, manifest `"version": "1.22"`), not v1.13. The
two-version diff is in **`firmware_timing_v1.22_diff.md`**; the dongle entry in the
newer manifest reads `7 → 1.22 → images/update/firmware/7/veloObd22_20261111162545.bin`.

Release notes for the dongle (`7/release-notes.json`): title
"Version 1.12 is available to your VeloOBD.", sole fix `"Rpm led lag."`. Every other
device's notes in `manifest.json` are empty strings.

### 7.2 Container layout: there is no container

These `.bin` files are **bare ARM Cortex-M images** — no header, no magic, no embedded
version field, no length field, no checksum. First eight bytes of each file are the
Cortex-M reset vector pair:

| Image | `[0x00]` initial SP | `[0x04]` Reset_Handler | Thumb bit |
| --- | --- | --- | --- |
| `veloObd12` | `0x20020000` | `0x08002301` → `0x08002300` | set |
| `veloSwitch6` | `0x20020000` | `0x08000C8D` | set |
| `scx8` | `0x20018000` | `0x08002619` | set |
| `1_20251208055728` (BCM) | `0x20020000` | `0x080014E1` | set |

For `veloObd12`, 111 of the first 127 vector slots hold plausible Thumb flash
pointers in `0x080016C1`–`0x08016461` — a coherent table linked at `0x08000000`.

Architecture: **ARMv7E-M, Cortex-M4, Thumb-2**. The dongle's MCU is **STM32G474CCTx**
(`firmware-host-interface.md:57`), independently consistent with the `FDCAN1/2/3`
peripheral bases `0x40006400` / `0x40006800` / `0x40006C00`, `RCC 0x40021000`,
`FLASH 0x40022000`, `CRC 0x40023000`, `GPIOB 0x48000400` found in the image's literal
pools — all STM32G4 addresses.

INFERENCE worth flagging for anyone reasoning about the dual-bank scheme: the image's
vectors point into `0x0800xxxx`, i.e. **bank 1**, while `BANK_2_BEGIN_ADDRESS` is
`0x08020000`. Either the bootloader relocates, or the same image is written to
whichever bank is free and the vector table is fixed up / `VTOR` is set at run time.
Confirming evidence would be the bootloader's own image or the `veloObd` linker
script, neither of which is in these trees.

### 7.3 Plain, not encrypted, not compressed

Entropy evidence for `veloObd12_20260814165842.bin`:

| Measure | Value |
| --- | --- |
| Whole-file entropy | **6.603 bits/byte** |
| 4 KiB-block entropy (24 blocks) | min 5.714 / mean 6.199 / max 6.448 |
| Zero bytes | 6.9 % |
| `0xFF` bytes | 0.7 % |
| Longest identical-byte run | 68 |

Encrypted or well-compressed data sits at 7.95–8.00 bits/byte with near-uniform block
entropy, no long identical runs, and no byte-value skew. This image is ~6.2, has a
68-byte constant run, and is 6.9 % zeros — unambiguously **plain compiled code**. The
independent confirmations are decisive: the whole `0x200`–`0x17700` range
disassembles as valid Thumb-2 (40,988 instructions by linear sweep), and the image
contains plaintext FreeRTOS task names, plaintext USB string content and valid USB
descriptors (§7.4). **Not encrypted, not compressed, and there is nothing in the
container to verify or defeat.**

(For contrast, `veloSwitch6` measures 7.005 bits/byte whole-file with a 4.925 final
block — also plain, just denser code. Entropy alone would not separate 7.0 from
compressed; the disassembly and strings are what settle it.)

### 7.4 Section map (`veloObd12`)

| Range | Content |
| --- | --- |
| `0x00000`–`0x001FF` | vector table |
| `0x00200`–`0x176FF` | `.text` with inline literal pools |
| `0x17700`–`0x177FF` | `.rodata` strings (listed below) |
| `0x17800`–`0x178FF` | `osThreadAttr_t` and RTOS object attribute records |
| `0x17900`–`0x17A9F` | pointer tables, small const arrays |
| `0x17AAA`–`0x17B4B` | USB config / interface / HID / endpoint descriptors |
| `0x17B4C`–`0x17B90` | 69-byte HID report descriptor |
| `0x17BC0`–`0x17BD3` | USB device descriptor |
| `0x17BD4`–`0x17C47` | `.data` initialisers, trailing zeros |

Every ASCII string of length ≥ 5 in the whole image, after discarding code bytes that
happen to be printable (`0x17700` onward):

```
requestDataHIgh   requestDataLowT   nrfTask   usbTask   nrfTxQueue
can2Mutex   nrfMutex   spiSemaphore   irqSemaphore   nrfSemaphore
IDLE   Tmr Svc   TmrQ
Zestek VeloObd
Zestek VeloObd (Not for Audi B9.5)
ZESTEK
Custom HID Config
Custom HID Interface
```

Decoded descriptors:

- **Device** (`:0x17BC0`): `bcdUSB 0x0200`, class/subclass/protocol 0/0/0,
  `bMaxPacketSize0 0x40`, **`idVendor 0x1818`**, **`idProduct 0x0007`**,
  **`bcdDevice 0x010C`** (= v1.12), `iManufacturer 1`, `iProduct 2`,
  `iSerialNumber 3`, `bNumConfigurations 1`.
- **Configuration** (`:0x17AAA`): `wTotalLength 0x0029` (41), 1 interface,
  `bmAttributes 0xC0` (self-powered), `bMaxPower 0x32` → 100 mA.
- **Interface**: 2 endpoints, `bInterfaceClass 0x03` (HID), subclass 0, protocol 0.
- **HID**: `bcdHID 0x0111`, report descriptor length `0x0045` (69).
- **Endpoints**: `0x81` IN interrupt 64 B `bInterval 1`; `0x01` OUT interrupt 64 B
  `bInterval 1`.
- **Report descriptor** (`:0x17B4C`): Generic Desktop / Joystick collection; 32×1-bit
  buttons Input; vendor page `0xFF00` 60×8-bit Input; 64×8-bit Output; 64×8-bit
  **Feature** (see the 66-vs-65 note in §4.1).

### 7.5 On-bus behaviour

Fully documented in **`firmware_timing.md`**. Summary for the dongle on an A90 Supra
(`obd_version_id = 14`): classic CAN, 500 kbit/s, FDCAN2; transmits OBD-II mode-01
single-PID requests to `0x7DF`; three PIDs (`0x0C`, `0x0D`, `0x11`) every 30 ms and
five (`0x04`, `0x05`, `0x0B`, `0x5C`, `0x0F`) every 125 ms; frames padded with `0x55`
to DLC 8; RX filtered to `0x7E0`–`0x7EF` only; **no diagnostic session and no
TesterPresent anywhere in the image**; auto-retransmission disabled; no retry or
backoff. Profiles 8 and 12 ("Pass mode", "Extended Pass Mode") make it CAN-silent.

---

## 8. English digest of the vendor's internal documents

### 8.1 `固件更新流程调查结果.md` — "Firmware-update-flow investigation findings"

Two root-cause investigations.

**(1) "Update reports success but the device never comes back."** Two independent
causes. On the firmware side (found and fixed by the author themselves) the device
rebooted too early relative to the flash write completing; the fix was a
`await delay(200)` before reboot in
`src/services/update/firmware-writer.ts:316-321`. On the host side the reason it
*still* reported success was simply that there is **no read-back verification** — the
Workstation never re-reads the written firmware. Why SCX looked fine and SCX Pro
exposed the problem is attributed to their differing migration-check paths
(`firmware-writer.ts:267-271`).

**(2) "Update prompt doesn't appear on first download, only after a restart."** The
`useEffect` that decides whether to show the prompt had an incomplete dependency
array, and `downloadFirmware` was fire-and-forget — so the prompt was evaluated
before the download had resolved. Fixed as a side effect of the start-up rework
(§8.2).

**(3) Git archaeology.** The author believed a prompt-dependency change had been made
and reverted within the previous three days. No such commit exists in any ref,
reflog or dangling object; the actual change was a manual trial-and-error edit on
2025-12-08, unrelated to the recent config-gate work. Recorded explicitly to stop the
belief recurring.

Key file index given at `:123-129`: `firmware-writer.ts`,
`use-device-firmware-check-redux.ts`, `store/firmware-update.ts` (`:415-417` — `ready`
is set only on `fulfilled`), `main.tsx`, `main/update-handler.ts`.

### 8.2 `启动流程改造工作报告.md` — "Start-up flow rework report"

A six-requirement refactor of application start-up, each mapped to its implementation:

1. **Both downloads must settle before the gate opens.** `runStartupSequence` now
   awaits `loadLanguage`, then `loadLocalFirmwareManifest` (local baseline), then runs
   config `checkUpdates` and `downloadFirmware` concurrently under
   `Promise.allSettled`; version reads happen after the parallel block; the gate opens
   in `.finally()`.
2. **Two progress rows on the splash**, config and firmware in parallel
   (`InitializingLoader` → two `ProgressRow`s).
3. **Minimal firmware-download failure handling** — no dialog, no retry, no error
   shown. Failure falls back to the existing behaviour: return the local manifest,
   don't reject, don't persist a partial file. `update-handler.ts` return logic
   unchanged.
4. **A gate (`isConfigReady`) covers both config and download.**
5. **Never remove the gate to avoid hangs; detect failure instead and always open
   it.** `Promise.allSettled` (one rejection doesn't abort) wrapped in
   `Promise.race([downloads, 30 s watchdog])`; on timeout the gate is forced open and
   the progress rows silently fill to 100 % with no error styling.
6. **Splash text localised** — new `startup.downloading` and
   `startup.downloadingFirmware` keys across all 11 locales, no hard-coded strings.

Plus three small fixes: a regression comment warning that `downloadFirmware` **must**
stay `await`ed or the first-run prompt bug returns; timer handles stored and cleared
(watchdog + gate-open `setTimeout`); and removal of a dead `checkRemoteUpdates`
import. Review outcome: no High/Critical security findings, 7/7 tests pass.

### 8.3 `firmware-update-report/report.md` — "Desktop Hub firmware update flow"

The most useful of the three for protocol work; §3 is cited throughout §3 and §5.4
above. Highlights beyond what is already quoted:

- Coverage table (`:21-31`): all nine devices support firmware update at the protocol
  level, but only PIDs 5, 6, **7**, 8 and 9 ship an image in the bundled manifest.
  It lists OBD at "v1.7" — **stale**; the shipped manifest says 1.12.
- §3.3 "Structure of the binary firmware file" and §9 "Per-device migration-check
  gating" — SCX (PID 5) is **the only** device whose post-write flow is gated on
  `bcdDevice ≥ 0x0102` via `0x0e`; all others, the dongle included, skip it
  (`:215-217`).
- §7 covers page-wise write and retry; §8 covers the CRC exchange.
- Seven PlantUML sequence diagrams in `diagrams/D1.puml`–`D7.puml`.

### 8.4 `SCXPro-OpenCAN-Test-Plan.md` — **SCX Pro only, not the dongle**

A 69 KB test plan for SCX Pro's user-configurable Open CAN feature: baud rates
100 K / 125 K / 250 K / 500 K / 1 M including run-time switching and invalid-value
handling (TC-1.1–1.7), and TX periods 1 Hz / 2 Hz / 5 Hz and up (TC-2.1 onward).
**None of this applies to the dongle** — the dongle's bit timing is fixed per
`obd_version_id` to 500 k or 250 k with no host-settable baud rate, and its TX
periods are the compiled-in 30/125 (or 100/500) ms. Included here only so the
"configurable baud rate / configurable TX period" capability is not mis-attributed
to PID 7.

### 8.5 `桌面端Hub固件更新流程报告.docx`

Not read. It is the Word rendering of `firmware-update-report/report.md` (same title,
"桌面端 Hub 固件更新流程报告"), and the Markdown source was read directly.

---

## 9. PDB symbol cross-check

`zestek_app/build/Release/my_addon.pdb`, 10,383,360 bytes, Microsoft PDB. Symbol
names extracted by string scanning (no PDB parser available or needed).

**Every OBD-related symbol in the PDB has a counterpart in the shipped sources:**

```
obd_config_t                              obd_config_t_for_json
obd_config    obd_config@@3Uobd_config_t@@A    obd_config_from_json
convert_obd_config_from_c_style_to_json
convert_obd_config_from_json_to_c_style
brand_id    obd_version_id    set_brand_car_feature
ObdDataStructure.h  ObdDataStructureForJson.h
ObdDataStructureConverter.cpp / .obj
ObdDataStructureConverterForCType.cpp / .obj
```

eRPC side likewise complete:

```
Erpc.cpp  Erpc.h  Erpc.obj  erpc_t  erpc_buffer_
Erpc::erpcInitPushPacket   erpcInitPushPacket@Erpc@@QEAAXGEEGPEAE@Z
Erpc::pullPacket           pullPacket@Erpc@@QEAAEPEAE@Z
erpcInitPullPacket   erpcTx@@3VErpc@@A   erpcRx@@3VErpc@@A
```

**Finding: no OBD or eRPC functionality is present in the binary but missing from the
shipped source.** The mangled signature `erpcInitPushPacket@Erpc@@QEAAXGEEGPEAE@Z`
decodes to `void __cdecl Erpc::erpcInitPushPacket(unsigned short, unsigned char,
unsigned char, unsigned short, unsigned char *)` — exactly `Erpc.h:39-44`. Searches
for `velo`, `factory`, `analyz`, `pass` and `lock` returned only MSVC CRT and
nlohmann/json internals (`AppPolicyShowDeveloperDiagnostic`,
`__crt_stdio_output::…::pass`, `container_input_adapter_factory`, …) — no hidden
Zestek symbols.

Two notes: the native addon carries converters for PIDs 5, 6, 7, 11 and 12 only
(`my_addon.cc:69-101`, `:246-278`), so BCM(8)/LCM(9)/VeloData(13)/VeloBridge(14) have
**no** native case and their config reads necessarily fail — the host deliberately
decouples "enumerated therefore online" from "config read succeeded" to cope with
this (`use-devices.ts:163-166`). And `my_addon.cc:229-244` documents a
`JsonShapeValidator` added specifically to pre-empt an uncatchable native stack
overflow (Windows `0xC0000005`) in nlohmann's `std::array<T,N>` `from_json` path when
a field that maps to an array is present but is not a JSON array.

---

## 10. Discrepancies and gaps — collected

Items where sources disagree, or where these trees cannot answer:

1. **Feature report size: 66 (contract) vs 65 (host code) vs 64+1 (HID report
   descriptor).** §4.1. Follow `erpc-packet.ts`.
2. **OBD class B "does not use eRPC" is wrong.** §6.4. Follow the support matrix.
3. **`ERPC_ERROR_INCOMPLETE_PACKET` (5) is declared but never assigned.** §4.4.
4. **`set_brand_car_feature` silently drops `obd_version_id`.** §6.1.
5. **`brand-car.ts:13` uses `index / 256` for a byte field.** §6.1.
6. **bcdDevice: contract says supra `0x010D`, the shipped image says `0x010C`.** §2.
7. **`report.md:25` lists OBD firmware as v1.7; the manifest says 1.12.** §8.3.
8. **`veloObd/Core/driver/CommonConfigDefines.h:45` comment claims `0x0c`/`0x0d`
   support that does not exist.** §3.
9. ~~`veloObd22_20261111162545.bin` is absent, so no version diff.~~ **Resolved** —
   the newer image was supplied from the installed app and is v1.22. See
   `firmware_timing_v1.22_diff.md`. It adds a 16th `obd_version_id` that
   `obd-list.json` does not name, so the shipped config now lags the firmware.
10. **FDCAN kernel clock not determined** — the 500 k / 250 k reading rests on the
    2:1 bit-timing ratio plus the host's own profile labels, not on a located clock
    constant. `firmware_timing.md` §5.
11. **FreeRTOS tick rate not statically confirmed** (`HAL_InitTick` computes the
    SysTick reload at run time), so 30/125 are tick counts that are *almost
    certainly* milliseconds. `firmware_timing.md` §2.6.
12. **Bootloader and linker script not in these trees**, so the bank-1 vectors vs
    `BANK_2_BEGIN_ADDRESS` question is unresolved. §7.2.
13. **The gateway's arbitration behaviour is not in this firmware.** The dongle's
    stimulus is now fully characterised; the gateway's reaction to it must be
    measured. `firmware_timing.md` §1.
