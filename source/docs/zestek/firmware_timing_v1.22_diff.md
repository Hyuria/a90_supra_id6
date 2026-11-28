# VeloOBD firmware diff — v1.12 → v1.22

Static, read-only analysis for interoperability. No image was modified, no flashing
tool was produced, nothing that writes to a device was built, and no licensing, DRM,
activation or signature mechanism was examined or circumvented.

Companion documents: `firmware_timing.md` (the v1.12 timing analysis this diff
updates) and `protocol_firmware.md` (protocol and container reference).

## Images compared

| | old | new |
| --- | --- | --- |
| File | `veloObd12_20260814165842.bin` | `veloObd22_20261111162545.bin` |
| Location | `zestek_raw/_app/resources/update/firmware/7/` (installer 1.0.14) | `/mnt/user-data/uploads/Zestek Workstation/resources/update/firmware/7/` (installed app, pulled from vendor feed) |
| Size | 97,352 B | 100,564 B (+3,212, +3.30 %) |
| MD5 | `c3b7522294841032fff9cfcd6e09c9f8` | `9ff20edc05f2eb270264890a06110f0b` |
| Manifest version | `1.12` | **`1.22`** |
| bcdDevice in image | `0x010C` @ `:0x017bc0` | **`0x0116`** @ `:0x01884c` |

Note the version jump: **1.12 → 1.22, not 1.13.** The naming convention is the version
with the dot removed (`veloObd12` = 1.12, `veloObd22` = 1.22; cf. `scx8` = 1.8,
`drx5` = 1.5), and the USB device descriptor confirms it independently
(`bcdDevice 0x0116` = 1.22). Ten minor revisions passed between these two builds, so
this is **not** the single-step diff the earlier checklist assumed. VID `0x1818` and
PID `0x0007` unchanged.

Release note, `7/release-notes.json` — the whole concrete content, quoted:

```json
"cn": { "title": "VeloOBD优化了无线通讯", ... }
"en": { "title": "VeloOBD has better wireless connection now", ... }
```

`description`, `features`, `improvements` and `fixes` are all empty. **The note names
only the wireless link. That understates it: the CAN path demonstrably changed, in
four ways, one of which changes the answer to a question you asked me earlier.**
(For contrast the v1.12 note was `"fixes": ["Rpm led lag."]`.)

---

## Headline: one answer changes, three hold

| Question | Answer |
| --- | --- |
| **1. Periods still 30 / 125 ms for profile 14?** | **Yes — byte-identical.** Also 100/500 for profiles 10/11, unchanged. |
| **2. Same eight PIDs, one per frame, `02 01 <PID> 55×5` to `0x7DF`?** | **Yes — unchanged**, for profile 14. Exactly 8 sender call sites, same PIDs, same `len=2`/`svc=0x01`, same `0x55` padding, same `0x7DF`. |
| **3. Is profile 10 still CAN-identical to 14 apart from periods?** | **NO. They have diverged. I am retracting the profile-10 recommendation for this firmware.** See §3. |
| **4. Still no session, no keepalive?** | **Yes — still none.** Zero `02 3E 00`, `3E 00`, `02 10 01/02/03`, `30 00 00`; no `0x3E`/`0x10` immediate reaches the TX buffer on any path. |
| **5. What accounts for +3.3 %?** | New code **on the CAN path**: an ISO 15765-4 auto-probe for profiles 1/2/10, a new profile 16 (UDS `$22 F4xx`), a new profile 15 request, and ignition-gating for profile 14. See §5. |

**And one change you did not ask about but need:** profile 14 (Supra) is now
**ignition-gated** — it transmits nothing on CAN until it passively sees CAN frame
`0x130` with bit 2 of byte 0 set. See §4. This is the single most consequential
finding in the diff.

---

## 1. Periods: unchanged, byte-identical

`init()` moved from `:0x02efc` to `:0x034f4` (+0x5F8) but its period-selection block
is instruction-for-instruction identical:

| | v1.12 | v1.22 |
| --- | --- | --- |
| test `obd_version_id == 10` | `:0x02f10  cmp r3, #0xa` | `:0x03508  cmp r3, #0xa` |
| test `== 11` | `:0x02f18  cmp r3, #0xb` | `:0x03510  cmp r3, #0xb` |
| slow-profile fast period | `:0x02f1e  movs r2, #0x64` → `+0x6c` | `:0x03516  movs r2, #0x64` → `+0x6c` |
| slow-profile slow period | `:0x02f26  mov.w r2, #0x1f4` → `+0x6e` | `:0x0351e  mov.w r2, #0x1f4` → `+0x6e` |
| **default fast period** | `:0x02f32  movs r2, #0x1e` → `+0x6c` | **`:0x0352a  movs r2, #0x1e` → `+0x6c`** |
| **default slow period** | `:0x02f3a  movs r2, #0x7d` → `+0x6e` | **`:0x03532  movs r2, #0x7d` → `+0x6e`** |
| `tx.Identifier = 0x7DF` | `:0x02f42  movw r2, #0x7df` | `:0x0353a  movw r2, #0x7df` |
| `tx.DataLength = 8` | `:0x02f58  movs r2, #8` | `:0x0354e  movs r2, #8` |
| `memset(ctx+0x73, 0x55, 5)` | `:0x02f9c/0x02f9e` | `:0x035aa/0x035ac` |

So **30 ms fast / 125 ms slow still hold for `obd_version_id = 14`**, and nothing
downstream of the v1.12 timing arithmetic moves: 33.3 + 8.0 = 41.3 req/s, mean gap
≈ 24 ms, ≈ 0.7 % bus load — *while the ignition gate is open* (§4).

One byte in `init()` did change, and it matters — see §4.

---

## 2. PID set, framing and batching: unchanged

The sender moved from `0x08003290` to `0x08003b44`. Call-site census over the full
disassembly: **exactly 8 calls in each image**, with the same PIDs and the same
period argument:

| PID | Group / period field | v1.12 site | v1.22 site |
| --- | --- | --- | --- |
| `0x0C` | fast, `+0x6c` | `:0x03146` | `:0x037ca` |
| `0x0D` | fast, `+0x6c` | `:0x0315a` | `:0x037de` |
| `0x11` | fast, `+0x6c` | `:0x0316e` | `:0x037f2` |
| `0x04` | slow, `+0x6e` | `:0x0322e` | `:0x0396c` |
| `0x05` | slow, `+0x6e` | `:0x03242` | `:0x03980` |
| `0x0B` | slow, `+0x6e` | `:0x03256` | `:0x03994` |
| `0x5C` | slow, `+0x6e` | `:0x0326a` | `:0x039a8` |
| `0x0F` | slow, `+0x6e` | `:0x0327e` | `:0x039bc` |

Every call still passes `movs r1, #2` (ISO-TP single-frame length 2) and
`movs r2, #1` (service `0x01`). **No new PID, no removed PID, no batching, no change
to the ISO-TP length byte.** No `06 01` or `04 01` multi-PID request form is
constructed anywhere.

Padding and frame assembly for profile 14, in the new sender's default block:

```
0x08003c62  strb.w r2, [r3, #0x70]   ; txData[0] = 2
0x08003c6a  strb.w r2, [r3, #0x71]   ; txData[1] = 0x01
0x08003c72  strb.w r2, [r3, #0x72]   ; txData[2] = pid
0x08003c98  movw   r2, #0x7df        ; (ver 1/2/7/10 arm; ver 14 inherits from init)
0x08003cd8  bl     #0x8007d58        ; HAL_FDCAN_AddMessageToTxFifoQ
0x08003ce0  bl     #0x8013be6        ; osDelay(delay)  -- still AFTER the transmit
```

with bytes 3..7 still `0x55` from `init()`. So the wire frame is unchanged:
**`02 01 <PID> 55 55 55 55 55` to `0x7DF`, 11-bit standard, classic CAN, DLC 8**, and
the delay is still after the transmit, so TX instants are still spaced by the period.

Also unchanged: `AutoRetransmission` disabled, and no retry or backoff in the sender.

---

## 3. Profiles 10 and 14 have DIVERGED — retraction

**`firmware_timing.md` §4.1 recommends switching `obd_version_id` from 14 to 10 to cut
the dongle's request rate 3.4× "with no change to anything else it puts on the bus".
That conclusion was correct for v1.12 and is NOT correct for v1.22. Do not act on it
against this firmware without reading this section.**

Full dispatch census on the new image (same method as before — `ldrh r3,[r3,#4]`
immediately followed by `cmp r3,#imm`, grouped into comparison chains):
**96 sites in 22 chains**, up from 73 sites in 13 chains. Chains that distinguish 10
from 14 went from 3 to 6:

| Chain @ | Values | 10 | 14 | What it is |
| --- | --- | --- | --- | --- |
| `:0x00292a` | 1, 2, 10 | yes | no | **NEW** — the auto-probe gate (§3.1) |
| `:0x003506` | 10, 11 | yes | no | period selection (unchanged, §1) |
| `:0x003632` | 5,6,7,8,9,12,13,**14** | no | yes | fast-task gate — **14 added** (§4) |
| `:0x00382e` | same set incl. **14** | no | yes | slow-task gate — **14 added** (§4) |
| `:0x003c78` | 1,2,6,7,10 | yes | no | sender ID arm (14 still inherits from `init`) |
| `:0x004952` | 1, 2, 10 | yes | no | **NEW** — second probe gate |
| `:0x002404` | 14 only | no | yes | the Supra-only boolean, **still present** (was `:0x023dc`) |
| `:0x004636` | 5, 6, 7, **14** | no | yes | **NEW** — `StdFiltersNbr` (§4) |
| `:0x0047b2` | 7, **14** | no | yes | **NEW** — RX filter set (§4) |

### 3.1 What profile 10 now does: ISO 15765-4 auto-detection

A new predicate at `0x08002920`:

```
0x08002920  push {r7}
0x0800292a  ldrh r3, [r3, #4]     ; obd_config.obd_version_id
0x0800292c  cmp  r3, #1           ; -> 1
0x08002934  cmp  r3, #2           ; -> 1
0x0800293c  cmp  r3, #0xa         ; -> 1
0x08002944  movs r3, #0           ; else 0
```

i.e. `isGeneric(ver) = (ver == 1 || ver == 2 || ver == 10)`. The new sender consults it
at `:0x03b7a`, **before** the normal transmit path, and when true diverts into a probe
block at `:0x03b84`–`:0x03bf4` that **never reaches the default transmit**:

```
0x08003b7a  bl   #0x8002920          ; isGeneric()?
0x08003b82  beq  #0x8003bf6          ; no  -> normal paths
0x08003b86  ldrb.w r3, [r3, #0x9f]   ; probe index
0x08003b8c  cmp  r3, #0xff
0x08003b98  beq  #0x8003bec          ; 0xFF = given up -> delay only, NO TX
0x08003ba2  ldrb r2, [r7, #1]        ; the PID
0x08003ba8  bl   #0x80039d0          ; sendProbe(ctx, idx, pid)
0x08003bba  strb.w r2, [r3, #0xa2]   ; attempts++
0x08003bc6  cmp  r3, #9
0x08003bd2  beq  #0x8003bec
0x08003bd8  ... attempts = 0 ; [0xa3] = 0 ; [0x9f] = 0xFF   ; give up after >9
0x08003bf0  bl   #0x8013be6          ; osDelay(delay)
```

`sendProbe` at `0x080039d0` is table-driven over 8-byte records:

```
0x080039e4  ldr.w r2, [r2, r3, lsl #3]  ; tx.Identifier = table[idx].id        (+0)
0x080039f4  ldrb  r3, [r3, #5]          ; table[idx].ext -> IdType EXT or STD  (+5)
0x08003a14  ldrb  r3, [r3, #4]          ; table[idx].form                      (+4)
0x08003a1c    form!=0 -> txData = 03 22 F4 <pid>, memset(+4, 0x00, 4)
0x08003a4c    form==0 -> txData = 02 01 <pid>,    memset(+3, 0x55, 5)
0x08003a80  bl    #0x8007d58            ; transmit
0x08003a86  movw  r2, #0x7df            ; then restore Identifier/IdType defaults
```

The table is at VA `0x08018628` (file `:0x18628`), reached via the literal at
`:0x03aa0`:

| idx | raw record | CAN ID | Addressing | Request form |
| --- | --- | --- | --- | --- |
| 0 | `df 07 00 00 00 00 00 00` | `0x7DF` | 11-bit | OBD-II `02 01 <pid>` |
| 1 | `df 07 00 00 01 00 00 00` | `0x7DF` | 11-bit | UDS `03 22 F4 <pid>` |
| 2 | `e0 07 00 00 01 00 00 00` | `0x7E0` | 11-bit | UDS `03 22 F4 <pid>` |
| 3 | `e0 07 00 00 00 00 00 00` | `0x7E0` | 11-bit | OBD-II `02 01 <pid>` |
| 4 | `f1 33 db 18 00 01 00 00` | `0x18DB33F1` | 29-bit | OBD-II `02 01 <pid>` |
| 5 | `f1 33 db 18 01 01 00 00` | `0x18DB33F1` | 29-bit | UDS `03 22 F4 <pid>` |

That is the canonical ISO 15765-4 discovery matrix: {11-bit, 29-bit} × {functional,
physical} × {mode 01, UDS `$22` with DID `0xF4<pid>`} — DIDs `0xF400`–`0xF4FF` being
the ISO 14229 mirror of OBD-II PIDs `0x00`–`0xFF`. INFERENCE: the table has 6 entries;
records at idx ≥ 6 decode as unrelated code pointers, and the index bound is not
enforced in `sendProbe` or in the give-up logic, so I could not prove the length from
these two functions alone. The attempt limit is `> 9`.

The matching response handler is at `0x08002958`, gated by the same `isGeneric`
predicate. It accepts either form:

```
0x08002988  ldrb r3, [r3]  ; cmp #0x41    ; positive response to mode 01
0x080029aa  ldrb r3, [r3]  ; cmp #0x62    ; positive response to UDS $22
0x080029b4  ...            ; cmp #0xf4    ; ... with DID high byte 0xF4
0x08002a26  ldrb.w r3, [r3, #0xa1]        ; compare responded PID against expected
0x08002a46  strb.w r2, [r3, #0x9f]        ; MATCH -> lock: activeIdx = candidateIdx
0x08002a7a  strb.w r2, [r3, #0xa2]        ; and reset the attempt counter to 0
0x08002a8e  movs r3, #0x41 ...            ; rewrite a 62 F4xx reply into 41 xx form
```

The expected probe PID is seeded to `0x0C` at `:0x03ae0` (`movs r2, #0xc` →
`ctx+0xa1`). State fields: `+0x9f` active index (`0xFF` = none), `+0xa0` candidate
index, `+0xa1` expected PID, `+0xa2` attempt counter, `+0xa3` flag; all initialised at
`:0x01bf0`–`:0x01c1a` with `+0x9f = 0xFF`, `+0xa0 = 0`.

**`obd_config` is never written by the firmware** — I checked every `ldr rX,[pc,…]`
that resolves to `0x200005DC` and looked for a following `strh` to `[rX, #0/2/4]`:
**zero write sites**. So auto-detection does *not* rewrite `obd_version_id`; the
profile stays whatever the host wrote, and the lock lives only in RAM.

### 3.2 Practical consequence

| | profile 14 on v1.22 | profile 10 on v1.22 |
| --- | --- | --- |
| Periods | 30 / 125 ms | 100 / 500 ms |
| Transmit path | default block — plain mode 01 to `0x7DF` | **probe block only** |
| CAN IDs it may transmit on | `0x7DF` only | `0x7DF`, **`0x7E0`**, **`0x18DB33F1`** |
| Request forms it may use | mode 01 only | mode 01 **and UDS `$22 F4xx`** |
| Ignition gate (§4) | **yes** | no |
| Stops transmitting after 10 unanswered | no | **yes** (`+0x9f = 0xFF`) |

So switching to profile 10 on v1.22 is no longer the clean, strictly-quieter change it
was on v1.12. Once locked at table index 0 the steady-state traffic is the same frames
at 100/500 ms — the 3.4× reduction does still arrive — but you additionally get an
acquisition phase that probes `0x7E0` and `0x18DB33F1` and may issue UDS `$22`
requests, and you lose the ignition gate that profile 14 now has. Given §4, **profile
14 on v1.22 is probably already the quieter of the two in normal use**, because it is
silent whenever the gate is shut.

Two of the three behaviours I measured for the earlier recommendation are unchanged
(the periods, and the Supra-only boolean at the relocated `:0x002404`), but the
conclusion built on them no longer follows. Treat §4.1 of `firmware_timing.md` as
superseded by this section for v1.22, and still valid for v1.12.

---

## 4. NEW: profile 14 is now ignition-gated — the most consequential change

Three coordinated edits make the Supra profile conditional.

**(a) The poll tasks now test profile 14 against a gate byte.** New fast task at
`0x08003608`; its gate chain at `:0x03632`–`:0x0369e` carries the v1.12 members
{5, 6, 13, 8, 12} and the conditional 7, and adds:

```
0x08003670  ldr   r3, [pc, #0x188]       ; &obd_config
0x08003672  ldrh  r3, [r3, #4]
0x08003674  cmp   r3, #0xe               ; obd_version_id == 14 ?
0x08003676  bne   #0x8003688
0x08003678  ldr   r3, [r7, #4]
0x0800367a  ldrb.w r3, [r3, #0x95]       ; the gate byte
0x0800367e  eor   r3, r3, #1
0x08003686  bne   #0x800369e             ; gate == 0  -> SILENT
```

and on the silent branch `:0x036a8` it does `osDelay(periodFast)` and returns without
transmitting. The slow task has the identical addition (census chain `:0x00382e`).
This is the same mechanism profile 7 (MINI F56) has had all along — v1.22 **extends
it to profile 14**.

**(b) The gate byte's initial value flipped from 1 to 0.** Same position in `init()`,
immediately after the `0x55` padding memset:

| | v1.12 | v1.22 |
| --- | --- | --- |
| | `:0x02fa8  movs r2, #1` | **`:0x035b6  movs r2, #0`** |
| | `:0x02faa  strb.w r2, [r3, #0x95]` | `:0x035b8  strb.w r2, [r3, #0x95]` |

In v1.12 the byte defaulted to 1 *and* profile 14 never consulted it, so Supra polled
unconditionally from power-up. In v1.22 it defaults to 0 *and* profile 14 consults it.

**(c) The gate byte is set from a passively received broadcast frame.** The handler is
unchanged between versions — only its relevance changed:

```
0x0800303e  cmp.w r3, #0x130       ; CAN ID 0x130 ?          (v1.12: :0x02e5e)
0x08003048  cmp   r3, #0xff        ; byte0 == 0xFF -> ignore  (v1.12: :0x02e68)
0x08003050  asrs  r3, r3, #2       ; bit 2 of byte0           (v1.12: :0x02e70)
0x08003052  and   r3, r3, #1
0x0800305a  strb.w r2, [r3, #0x95] ; -> the gate byte         (v1.12: :0x02e7a)
```

**(d) And the RX filter was widened so that frame can actually arrive.** `StdFiltersNbr`
for profile 14 went 1 → 2:

```
0x08004650  cmp r3, #7
0x08004658  cmp r3, #0xe           ; {7, 14}
0x0800465e  movs r2, #2 ; str r2, [r3, #0x34]   ; StdFiltersNbr = 2
```

(v1.12's equivalent chain at `:0x03d0e` covered `{7}` only, so profile 14 got the
default 1.) And the filter pair for `{7, 14}` at `:0x047b2`:

```
index 0: FilterType=2 (MASK),  RXFIFO0, ID1=0x7E0, ID2(mask)=0x7F0   ; :0x047d0/047d6
index 1: FilterType=1 (DUAL),  RXFIFO0, ID1=0x130, ID2=0x130         ; :0x04804/0480a
```

In v1.12 this pair existed only for profile 7 (`obd12.asm:0x03d24`/`:0x03d58`).

### What this means on the car

For `obd_version_id = 14` on v1.22:

1. At power-up the gate byte is **0** → both poll tasks delay and return → **the
   dongle transmits nothing at all on CAN.**
2. It passively waits for broadcast frame **`0x130`**. When `byte0 != 0xFF` and
   `(byte0 >> 2) & 1 == 1`, the gate opens and polling begins at exactly the v1.12
   rates: 30 ms fast, 125 ms slow, same 8 PIDs, same frames.
3. If that bit clears, polling stops again on the next loop iteration.

INFERENCE on semantics: on this platform CAN `0x130` is the terminal/ignition status
frame, and bit 2 of byte 0 reads as a terminal-15 / engine-running style bit. I did
**not** verify that from the binary — the firmware only reads the bit, it carries no
name for it. Confirming evidence would be a CAN trace: watch `0x130` byte 0 across
key-off → ignition-on → cranking → running, and see which transition coincides with
the first `0x7DF` frame appearing.

**Why this matters for your coexistence problem.** You now have a far better lever
than a profile switch. If the gate really is ignition, the v1.22 dongle is CAN-silent
with the car in accessory/off, so head-unit diagnostic work done without the engine
running should see a clean gateway. And it gives you a precise diagnostic: if you ever
observe `0x7DF` frames while `0x130` bit 2 is clear, one of my inferences here is
wrong and I would want to know.

---

## 5. Size accounting: +3,212 bytes, essentially all CAN-path code

| Region | v1.12 | v1.22 | Δ |
| --- | --- | --- | --- |
| Vector table | 0x200 | 0x200 | 0 |
| `.text` + literal pools | 95,488 | 98,624 | **+3,136** |
| `.rodata` + `.data` | 1,352 | 1,428 | +76 |
| **Total** | **97,352** | **100,564** | **+3,212** |

So **97.6 % of the growth is new code.** Corroborating markers: `Reset_Handler`
`0x08002300` → `0x08002328`; highest vector-table pointer `0x08016461` → `0x080170B1`
(+0xC50).

**Zero new string literals.** A full `.rodata` string diff yields no additions and no
removals — the only apparent difference (`FpGrequestDataHIgh`) is my scan boundary
catching the preceding `70 47` (`pG`, a `bx lr`) in code. Consequences: the FreeRTOS
task set is **unchanged** (`requestDataHIgh`, `requestDataLowT`, `nrfTask`, `usbTask`,
same stack sizes 512/512/512/1024 and priorities 8/8/16/8), no new RTOS objects, and no
new USB strings. The +76 bytes of data is consistent with the 48-byte probe table plus
a handful of pointers.

Identified new code, all of it reached from the CAN path:

| Feature | New functions / sites | Rough size |
| --- | --- | --- |
| **ISO 15765-4 auto-probe** for profiles 1/2/10 (§3.1) | `isGeneric` `0x08002920`; response validator + `62 F4xx`→`41 xx` normaliser `0x08002958`…`0x08002ac0+`; `sendProbe` `0x080039d0`; `probeStep` `0x08003aa4`; probe block `:0x03b84`; table `:0x18628` | the bulk |
| **New profile `obd_version_id = 16`** — UDS `$22 F4<pid>` on a 29-bit ID, `0x00` padding | sender branch `:0x03bfa`–`:0x03c5c`; also referenced at `:0x03572`, `:0x0048c0`, `:0x0057ee` | ~0x60 B |
| **New profile 15 (MX5 ND2) request** | `:0x0379c` → `f(ctx, 0x14, 0x4008)` at `0x08003334`, in both poll tasks (`:0x038ec` too) | ~0x40 B |
| **Profile 14 ignition gating** (§4) | `:0x03674`, slow-task twin, `init` immediate `:0x035b6`, `StdFiltersNbr` `:0x0465e`, filter `:0x04804` | ~0x80 B |

**Does any new feature touch the CAN path? Yes — all four of them do.** Stated plainly
because the release note does not: the note mentions only the wireless link, yet this
build adds CAN transmission on `0x7E0` and `0x18DB33F1`, adds UDS `$22` as a request
form, adds a 16th protocol profile, and changes when profile 14 transmits at all.

On the wireless claim itself: there are no new NRF-related strings, tasks or RTOS
objects, so any radio change is a code-level edit inside the existing `nrfTask`. I did
not trace the radio path — it is outside what you asked for, and I will not guess at
it.

### Also new: profile 16

For completeness, since it is the first time this firmware family issues UDS as its
*normal* request form:

```
0x08003bfa  cmp  r3, #0x10                  ; obd_version_id == 16
0x08003c00  movs r2, #3    -> txData[0] = 3      ; ISO-TP SF, length 3
0x08003c08  movs r2, #0x22 -> txData[1] = 0x22   ; ReadDataByIdentifier
0x08003c10  movs r2, #0xf4 -> txData[2] = 0xF4   ; DID high
0x08003c18  ldrb r2,[r7,#1]-> txData[3] = pid    ; DID low = the OBD PID
0x08003c20  memset(txData+4, 0x00, 4)            ; 0x00 padding, not 0x55
0x08003c2e  tx.Identifier = <literal>            ; 29-bit
0x08003c34  tx.IdType = FDCAN_EXTENDED_ID
```

`obd-list.json` in the installer has only 15 entries, so **profile 16 has no host-side
name yet** — the firmware runs ahead of the shipped config. INFERENCE: a newer
`OemAdapterConfig` from the vendor's feed will name it; worth grabbing alongside the
firmware if you want the label.

---

## 6. Pass mode: what it costs, and how it composes with the ignition gate

Three questions, answered against both images.

### 6.1 Do the steering-wheel buttons still work in pass mode? — YES, and pass mode cannot affect them

**The buttons never pass through the OBD dongle at all.** Two independent lines of
evidence.

**Binary evidence — the dongle has no button-to-CAN path.** I enumerated every
instruction in both images that can put a frame on the bus, i.e. every call to
`HAL_FDCAN_AddMessageToTxFifoQ`:

| | call sites | all of them are in |
| --- | --- | --- |
| v1.12 (`0x08007138`) | **2** — `:0x0333e`, `:0x033c4` | the two request senders |
| v1.22 (`0x08007d58`) | **5** — `:0x0339e`, `:0x03a80`, `:0x03c50`, `:0x03cd8`, `:0x03d64` | the four request senders |

and then every caller of each of those four senders in v1.22 — **16 calls, without
exception inside `requestDataHIghTask` (body `0x08003608`–`:0x037f6`) or
`requestDataLowTask`**:

| Sender | Callers |
| --- | --- |
| `0x08003334` (BMW-style `0x6F1`, §6.4) | `:0x037a8`, `:0x0390a`, `:0x03918`, `:0x03926` |
| `0x080039d0` (`sendProbe`) | `:0x03af4`, `:0x03ba8` |
| `0x08003b44` (main sender) | the 8 PID sites `:0x037ca` … `:0x039bc` |
| `0x08003cf8` (`0x99`-padding sender) | `:0x03706`, `:0x0373a` (the `ver == 3` state machine) |

**There is no CAN transmit site reachable from the NRF receive side.** The dongle's
radio is inbound-configuration / outbound-data only; it never turns a received button
event into a CAN frame, because it has nowhere to send one.

**Architectural evidence — the buttons belong to a different device.** The A90's 30
function bindings live in the **OemAdapterConfig** tree, at
`OemAdapterConfig/1080/2/4/4/function-list.json` (brand 4 Toyota → car 4 A90 Supra),
and read exactly as you listed them: `Horn`, `Gear Up`, `Gear Down`, `Volume+/-`,
`Talk`, `Phone`, `MODE`, `Up`, `Down`, `OK`, `Cruise Main`, `LIM`, `RES CNCL`,
`Cruise ±1km/h`, `SET`, `Cruise ±10km/h`, `Distance`, `Null`, `Drive Mode`, `DSC Off`,
`Left/Right Turn Signal`, `Flash High Beam`, `High Beam`, `Auto Headlights`, `BC`,
`Windshield Washer (Spray)`.

"OEM Adapter" is a **separate, non-USB device**. The contract is explicit
(`firmware-host-interface.md:1304`):

> 两代**车型适配器**（oem hub / SingleLin）不出现在 USB 设备枚举表（§1.1）中——它们不是 USB 设备

("the two generations of vehicle-model adapter do not appear in the USB device
enumeration table — they are not USB devices"). Per `:1186-1187` they are
STM32F103C8Tx boards with 19 (gen 1, CAN↔analog/GPIO MOS) or 17 (gen 2, CAN↔LIN)
output channels; per `:1197` the **hub** is the initiator on that bus
("SCX = 发起方，适配器 = 响应/上报") at 500 kbps, 11-bit (`:1195-1196`), using command
frames `0x88`/`0x89` with the adapter reporting back on `0x168` (§8.3/§8.4). They are
not flashed over the USB HID channel either (`:1306`).

So the data path and the control path are disjoint:

```
car OBD port --CAN--> VeloOBD dongle --NRF24 pipe 3--> hub      (vehicle DATA, inbound)
                        hub --...--> OEM Adapter --> car        (BUTTONS, outbound)
```

**Conclusion: pass mode costs vehicle data only. It cannot silence the buttons,
because the buttons were never on the dongle's transmit path.** The same is true of
the ignition gate in §4, and of the standby-on-radio-loss behaviour he has already
tested empirically — none of those three mechanisms lives anywhere near the button
path.

Two honest caveats. (a) I have characterised the dongle's firmware; I have **not**
analysed the OEM Adapter firmware, which is not in these trees — so I can say the
dongle does not carry the buttons, not that nothing else can disturb them.
(b) Whether the adapter's 500 kbps bus is physically the same segment the dongle sits
on is an install question these trees do not settle; the contract explicitly declines
to assume shared buses in the analogous SCXPro case (`:1309`, "本契约不假定二者共享
同一总线"). If the adapter does share the segment, its `0x88`/`0x89` traffic is a
separate contributor to bus load that pass mode would not reduce either.

### 6.2 Does the v1.22 ignition gate apply to profiles 8 and 12? — No, and it doesn't need to

They are silenced **unconditionally, earlier in the chain**. In the v1.22 fast task the
gate chain tests, in order:

```
0x08003634  cmp r3, #5     -> beq 0x800369e   (silent)
0x0800363c  cmp r3, #6     -> beq 0x800369e
0x08003644  cmp r3, #0xd   -> beq 0x800369e
0x0800364c  cmp r3, #8     -> beq 0x800369e   <-- Pass mode, UNCONDITIONAL
0x08003654  cmp r3, #0xc   -> beq 0x800369e   <-- Extended Pass Mode, UNCONDITIONAL
0x0800365c  cmp r3, #7     -> + ctx[0x95] test  (conditional)
0x08003674  cmp r3, #0xe   -> + ctx[0x95] test  (conditional)   <-- the new gate
0x0800368c  cmp r3, #9     -> + helper test     (conditional)
```

8 and 12 reach the silent branch at `:0x0369e` **before** `obd_version_id == 14` is
ever compared, so the gate byte `ctx+0x95` is never consulted for them. The slow task
is identical. And in the sender, the pass-mode early return is the **first** test of
all (`:0x03b62 cmp #8`, `:0x03b6a cmp #0xc`, returning at `:0x03b76` before
`isGeneric`, before profile 16 and before the default transmit) — belt and braces, so
even a call arriving from somewhere other than the poll tasks cannot transmit.

How they compose: **pass mode is the stronger of the two mechanisms.** It is
unconditional, it is enforced at two independent points, and unlike the ignition gate
it does not depend on ever seeing frame `0x130`. The ignition gate can only ever
*reduce* profile 14's transmission; pass mode eliminates it.

### 6.3 What does the hub still show in pass mode? — whatever another tester solicits

Pass mode is not "blank": it silences the **request** side and leaves the **receive**
side fully live. Evidence:

**The decode path is not version-gated.** The CAN RX dispatcher is
`onCanRx(ctx, canId, data)` at `0x08003030`:

```
0x0800303e  cmp.w r3, #0x130
0x08003042  bne   #0x8003060       ; not 0x130 -> general handler
0x0800305a  strb.w r2, [r3, #0x95] ; is 0x130  -> update the ignition gate, return
0x08003064  bl    #0x8002958       ; general response handler
```

and `0x08002958` opens with the `isGeneric` test (`:0x02968`) and, when false — which
includes profiles 8, 12 **and** 14 — branches straight to `:0x02aba`, the common
decode tail, skipping only the probe-specific lock/normalise logic:

```
0x08002970  beq.w #0x8002aba
...
0x08002aba  ldr  r3, [r7, #0x1c]   ; the received frame
0x08002abc  adds r3, #2
0x08002abe  ldrb r3, [r3]          ; frame[2] = the PID in a 41 xx response
0x08002ac0  cmp  r3, #0x11         ; first of the per-signal decoders
```

So a frame that clears the hardware filter is parsed in pass mode exactly as in normal
mode.

**And the filters stay installed**, differing between the two pass profiles:

| Profile | Filter installed | Accepts |
| --- | --- | --- |
| **8** "Pass mode" | default: std **MASK**, ID1 `0x7E0`, ID2(mask) `0x7F0` | `0x7E0`–`0x7EF` — the 11-bit OBD request+response window |
| **12** "Extended Pass Mode" | chain `{3,4,6,11,12}` at `:0x0469e`: **extended**-ID filter | 29-bit OBD frames |

That is the semantics the name implies: **pass mode = stop asking, keep listening.**
The dongle decodes OBD responses that *something else on the bus* solicited and feeds
them to the hub through the unchanged NRF path. With nothing else polling, the hub
receives no vehicle data.

**Why this is the interesting answer for your user.** His own iDrive app is already
issuing `$22` reads toward the DME. If those requests — or a set of mode-01 requests
he adds — produce responses in the `0x7E0`–`0x7EF` window on the segment the dongle
is attached to, then with the dongle in **profile 8** the hub would keep displaying
vehicle data fed entirely by *his* polling, while the dongle itself contributes
**zero** CAN traffic. One poller instead of two, no contention, buttons untouched,
and no need to detach the hub.

Whether that actually works end to end rests on two things this firmware cannot tell
us, both of which a CAN trace settles in minutes: (a) whether responses to his
MOST→gateway-tunnelled requests appear on the dongle's bus segment at all, and
(b) whether they land in `0x7E0`–`0x7EF` (profile 8) or need 29-bit addressing
(profile 12). If his app's reads are BMW-style `0x6F1`-addressed rather than
OBD-II-addressed, the responses will **not** match either filter and the hub will stay
blank in pass mode — note that this firmware itself has a `0x6F1` sender (§6.4), so
the two addressing worlds plainly coexist on this platform.

INFERENCE, labelled: "decoded" above means the frame enters the per-signal decode
chain. That the decoded values then reach the hub is the same NRF mechanism as in
normal operation and is unchanged between the two images, but I did not trace the
decode-to-radio handoff end to end, so treat "the hub displays it" as following from
the mechanism being unmodified rather than from a path I walked.

### 6.4 Incidental: this firmware also speaks BMW-style `0x6F1`

Worth recording because it bears on 6.3. The fifth TX site in v1.22 is a sender at
`0x08003334` that is neither OBD-II nor the `0x7DF`/`0x18DB33F1` family:

```
0x08003348  strb.w r2, [r3, #0x70]   ; txData[0] = target ECU address (argument)
0x08003350  movs r2, #3   -> [0x71]  ; ISO-TP SF, length 3
0x08003358  movs r2, #0x22 -> [0x72] ; ReadDataByIdentifier
0x08003366  ... -> [0x73]            ; DID high
0x08003370  ... -> [0x74]            ; DID low
0x08003376  movw r2, #0x6f1          ; tx.Identifier = 0x6F1
0x0800337e  tx.IdType = 0 (11-bit standard)
0x0800338a  movs r2, #5  -> tx.DataLength = 5
0x0800339e  bl #0x8007d58            ; transmit
0x080033a4  movw r2, #0x7df          ; then restore Identifier 0x7DF / DataLength 8
```

i.e. `0x6F1` carrying `<target> 03 22 <DID_hi> <DID_lo>` at DLC 5 — the multiplexed
tester-addressed diagnostic form, where byte 0 selects the ECU. It is called four
times, all guarded by `obd_version_id == 15` (`:0x0379c`, `:0x038ee`), with
`(target, DID)` = `(0x14, 0x4008)` from the fast task and `(0x07, 0x4002)`,
`(0x14, 0x4004)`, `(0x14, 0x4006)` from the slow task. `obd-list.json` names profile 15
"MX5 ND2", which does not obviously fit a `0x6F1` scheme — I am reporting the guard and
the bytes as facts and **not** offering a vehicle interpretation. Profile 14 does not
use this sender.

---

## 7. What this diff does not tell you

1. **Why the gateway refuses your off-ring `$22` reads.** Unchanged from
   `firmware_timing.md` §1: the dongle's stimulus is now characterised for both
   versions, but the BMW gateway's arbitration behaviour is not in this firmware.
   Still a measurement.
2. **The semantics of `0x130` bit 2.** Read as ignition/run by inference only (§4).
3. **The probe table's true length.** Six entries decode cleanly; the bound is not
   enforced in the functions examined (§3.1).
4. **Which of the ten intervening revisions introduced what.** Only the endpoints are
   available; 1.13–1.21 are not in hand.
5. **The wireless change the release note advertises.** Not traced (§5).
6. **The Supra-only boolean at `:0x002404`** (was `:0x023dc`) is still present and its
   purpose is still undetermined, as recorded in `firmware_timing.md` §4.1.

## 8. Reproduction

Scripts in `/home/claude/tools/`, all read-only, run as
`python3 -I /home/claude/tools/<script>.py <paths>`. `fwfull.py` produces the full
linear-sweep disassembly (`obd12.asm`, `obd22.asm`); `fwinfo.py` the container and
entropy figures; `fwobd.py` the protocol byte-pattern search; `fwimm.py` the MOVW and
literal-pool scans; `fwdis.py` a range disassembly; `fwstr.py` strings with offsets.
The dispatch census in §3 is the chain-grouping snippet over the `ldrh r3,[r3,#4]` /
`cmp` pairs, run against each `.asm` in turn.

Container check on the new image, for the record: initial SP `0x20020000`,
`Reset_Handler 0x08002329` (Thumb bit set), 111/127 vector slots plausible,
whole-file entropy **6.606 bits/byte**, 4 KiB-block entropy 5.41–6.52 (mean 6.20),
6.9 % zeros, longest identical run 60. Same conclusion as v1.12: a bare Cortex-M
image, **plain — not encrypted, not compressed** — with no container header, magic,
version field or checksum of its own.
