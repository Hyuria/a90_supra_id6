# Zestek VeloOBD dongle — request loop in time

Static, read-only analysis for interoperability. No image was modified, no flashing
tool was produced, no signature or licensing check was examined or touched.

> **Note on the other documents in this directory.** `polling.md` and `FINDINGS.md`
> were written by a parallel effort and conclude that the dongle's car-side request
> rate, batching and session handling are **not recoverable** from these trees, on the
> premise that the firmware binary is stripped and therefore unanalysable
> (`polling.md` §0, §1.3; `FINDINGS.md` §10). The binary is stripped of *symbols*, but
> it is plain, unencrypted Thumb-2 that disassembles end to end (§6), and the request
> loop, its periods, its PID set, its CAN IDs and the absence of any session are all
> recovered below with instruction-level citations. Where this document and those two
> disagree on recoverability, prefer this one and re-check the cited offsets; where
> they cover host-side material this document does not, they stand.

---

## 0. Read this first: version scope, and where the newer image went

> **UPDATE.** When this document was written, `veloObd22_20261111162545.bin` was not
> present in the extracted installer tree (evidence retained below — the installer,
> version 1.0.14 from September, genuinely carries only `veloObd12`). The newer image
> was later staged separately from the *installed* application directory, which had
> pulled it from the vendor's update feed. **It turned out to be v1.22, not v1.13.**
> The diff is in **`firmware_timing_v1.22_diff.md`**.
>
> Everything in this document describes **v1.12**. Three of its conclusions carry over
> to v1.22 unchanged — the 30/125 ms periods, the eight-PID mode-01 request set, and
> the complete absence of a diagnostic session or keepalive. **Two sections are
> superseded for v1.22:** §4.1's profile-10 recommendation (profiles 10 and 14 have
> diverged — see the diff §3), and §1's statement that the Supra profile polls
> unconditionally (v1.22 gates it on CAN frame `0x130` — see the diff §4).

### 0.1 The original finding, retained

The task named `7/veloObd22_20261111162545.bin` (100,564 B) as the primary target and
`veloObd12_20260814165842.bin` as the diff baseline. **`veloObd22` was not present in
either extracted tree, under any name or size.**

Evidence:

- `/home/claude/zestek_raw/_app/resources/update/firmware/7/` contains exactly two
  files: `release-notes.json` (377 B) and `veloObd12_20260814165842.bin` (97,352 B).
- A filesystem-wide search for any file of size 100,564 bytes returns nothing.
- A recursive `grep` for the string `veloObd22` across both `zestek_raw` and
  `zestek_app` returns zero matches.
- `update/firmware/manifest.json:45-48` registers device `7` at `"version": "1.12"`
  pointing at `images/update/firmware/7/veloObd12_20260814165842.bin` — there is no
  second dongle entry.
- The only other copy of the dongle image in the trees,
  `/home/claude/zestek_app/.webpack/renderer/main_window/images/update/firmware/7/veloObd12_20260814165842.bin`,
  is byte-identical in size and is also v1.12.

**Consequence: the requested version diff could not be performed.** Everything below
comes from `veloObd12_20260814165842.bin` alone. Section 7 states what the diff would
have been able to add.

Corroborating version identification, from the image's own USB device descriptor at
file offset `0x017bc0`:

```
12 01 00 02 00 00 00 40 18 18 07 00 0c 01 01 02 03 01
             ^bcdUSB          ^VID   ^PID  ^bcdDevice
```

idVendor `0x1818`, idProduct `0x0007`, **bcdDevice `0x010C` = v1.12** — matching the
manifest. Contract `.claude/contracts/firmware-host-interface.md:90` registers the
veloObd lineage as `supra 0x010D` / `main 0x010A`, so this image sits on the *supra*
branch one revision below its head, and is *newer* than `main`.

---

## 1. Answer to the question asked

**The dongle's load on the car's bus is PERIODIC, not continuous, and there is no held
diagnostic session and no keepalive.** For an A90 Supra it is a stateless OBD-II
mode-01 poll of 8 PIDs split across two independent timers.

> In **v1.12** (this document) that poll runs unconditionally from power-up. In
> **v1.22** the same poll, at the same rates and with the same frames, only runs while
> an ignition-style gate derived from CAN frame `0x130` is open; the dongle is
> CAN-silent otherwise. See `firmware_timing_v1.22_diff.md` §4.

| Property | Value for A90 Supra (`obd_version_id = 14`) | Where established |
| --- | --- | --- |
| Held session? | **No.** No `DiagnosticSessionControl` (`0x10`), no `TesterPresent` (`0x3E`) anywhere in the image | §3 |
| Service used | `0x01` (OBD-II show current data) only | §2 |
| Request CAN ID | `0x7DF`, 11-bit standard, classic CAN (not FD), DLC 8 | §2, §5 |
| Fast group | PIDs `0x0C`, `0x0D`, `0x11` — one frame every **30 ms**, 90 ms per sweep | §2 |
| Slow group | PIDs `0x04`, `0x05`, `0x0B`, `0x5C`, `0x0F` — one frame every **125 ms**, 625 ms per sweep | §2 |
| Aggregate | 33.3 + 8.0 = **41.3 requests/s**, mean gap ≈ 24 ms | derived |
| Retry/backoff on failure | **None observed** — the sender transmits and delays unconditionally | §2 |
| Bit rate | 500 kbit/s | §5 |
| RX acceptance | one standard mask filter, `0x7E0`/mask `0x7F0` → accepts `0x7E0`–`0x7EF` | §5 |

So: **there are gaps, and they are large.** Between consecutive fast-group frames
there is up to 30 ms of dongle silence, minus the DME's response time. A block read
that fits inside ~25 ms of wall clock has somewhere to go. The dongle will not react
to being starved — it has no retry path that would collapse the gaps.

**What this binary cannot tell you (stated plainly):** nothing in this firmware
explains *why* your off-ring UDS `$22` reads get `busyRepeatRequest` /
`noResponseFromSubnetComponent`. The dongle only puts ~41 single-frame `0x7DF`
requests per second onto the powertrain CAN — about 0.7 % bus load at 500 kbit/s.
Whether the BMW gateway serialises OBD functional requests against MOST-tunnelled
diagnostic requests, and for how long it holds that arbitration, is a property of the
*gateway*, not of the dongle, and is not observable here. The static route gives you
the stimulus precisely; the gateway's response to it has to be measured on the car.

---

## 2. The request loop, decoded instruction by instruction

All offsets are file offsets in `veloObd12_20260814165842.bin`; the image is linked at
`0x08000000`, so virtual address = offset + `0x08000000`.

### 2.1 Two FreeRTOS tasks, both tight infinite loops

Task names, `veloObd12_20260814165842.bin:0x017700-0x017730`:

```
0x017700  requestDataHIgh\0        (truncated at configMAX_TASK_NAME_LEN-1 = 15)
0x017710  requestDataLowT\0
0x017720  nrfTask\0  usbTask\0
```

Their `osThreadAttr_t` records, parsed from `:0x017804` and `:0x017828`:

| Task | stack_size | priority |
| --- | --- | --- |
| `requestDataHIgh…` | 512 B | 8 (`osPriorityLow`) |
| `requestDataLowT…` | 512 B | 8 (`osPriorityLow`) |
| `nrfTask` | 512 B | 16 (`osPriorityBelowNormal`) |
| `usbTask` | 1024 B | 8 |

Both request tasks run at the **same** priority, so they time-slice against each other
and their phases drift. The NRF (wireless-to-hub) task runs *above* them.

Fast task body, `:0x01d50`:

```
0x08001d50  push {r7, lr}
0x08001d54  ldr  r1, [pc, #0x1c]      ; r1 = 0x200002A4  (hfdcan2 handle)
0x08001d56  ldr  r0, [pc, #0x20]      ; r0 = 0x20000600  (request context)
0x08001d58  bl   #0x8002efc           ; init(ctx, hfdcan)   <- §2.2
0x08001d5c  ldr  r3, [pc, #0x1c]      ; *(0x20000584)       (sync handle)
0x08001d60  mov.w r1, #-1             ; osWaitForever
0x08001d66  bl   #0x8013230           ; osSemaphoreAcquire/osMutexAcquire  <- ONCE
0x08001d6a  ldr  r0, [pc, #0xc]       ; r0 = ctx
0x08001d6c  bl   #0x8002fe8           ; requestFast(ctx)    <- §2.3
0x08001d70  b    #0x8001d6a           ; <-- loop target is the CALL, not the acquire
```

Slow task body, `:0x01d80`, identical shape:

```
0x08001d84  ldr  r3, [pc, #0x14]      ; *(0x20000584)  (same sync handle)
0x08001d8e  bl   #0x8013230           ; acquire, ONCE
0x08001d92  ldr  r0, [pc, #0xc]       ; r0 = 0x20000600 (same ctx)
0x08001d94  bl   #0x8003180           ; requestSlow(ctx)    <- §2.4
0x08001d98  b    #0x8001d92
```

Note the branch targets: the acquire at `:0x01d5c`/`:0x01d84` is **outside** the loop.
Each task waits once at start-up (INFERENCE: on a "CAN/config ready" signal), then
spins forever. The *only* blocking inside the loop is the `osDelay` in the sender.

Helper identification (all three confirmed by reading their prologues):

| Address | Identification | Evidence |
| --- | --- | --- |
| `0x08012fda` | `osDelay(ticks)` | `:0x12fe2` reads `ipsr`, returns `osErrorISR` (`mvn r3,#5` = −6) if in ISR, else `bl 0x8014d6c` = `vTaskDelay` |
| `0x08013230` | `osSemaphoreAcquire`/`osMutexAcquire` | `:0x13244` null-check → `mvn r3,#3` = −4 = `osErrorParameter`; `ipsr` check |
| `0x08012e8c` | `osKernelGetTickCount` | `:0x12e92` `ipsr` branch to `xTaskGetTickCountFromISR`/`xTaskGetTickCount` |
| `0x08007138` | `HAL_FDCAN_AddMessageToTxFifoQ` | called as `(hfdcan, &TxHeader, pTxData)` at `:0x0333e` |
| `0x08006ef2` | `HAL_FDCAN_ConfigFilter` | called with a 6-word `FDCAN_FilterTypeDef` on stack, §5 |
| `0x08006fa6` | `HAL_FDCAN_ConfigGlobalFilter` | `(h, 2, 2, 0, 0)` at `:0x03e10` = reject non-matching std + ext |

### 2.2 Where the two periods are set — `init()` at `:0x02efc`

```
0x08002efc  push {r7, lr}
0x08002f0a  str  r2, [r3, #0x44]      ; ctx->hfdcan = hfdcan2
0x08002f0c  ldr  r3, [pc, #0xb4]      ; r3 = 0x200005DC  = &obd_config
0x08002f0e  ldrh r3, [r3, #4]         ;      obd_config.obd_version_id
0x08002f10  cmp  r3, #0xa             ; == 10 ?
0x08002f12  beq  #0x8002f1c
0x08002f16  ldrh r3, [r3, #4]
0x08002f18  cmp  r3, #0xb             ; == 11 ?
0x08002f1a  bne  #0x8002f30
0x08002f1c: ; SLOW-POLL VARIANTS (obd_version_id 10 or 11)
0x08002f1e  movs  r2, #0x64           ; 100
0x08002f20  strh.w r2, [r3, #0x6c]    ; ctx->periodFast = 100
0x08002f26  mov.w r2, #0x1f4          ; 500
0x08002f2a  strh.w r2, [r3, #0x6e]    ; ctx->periodSlow = 500
0x08002f2e  b     #0x8002f40
0x08002f30: ; ALL OTHER VARIANTS — INCLUDING 14 = Supra
0x08002f32  movs  r2, #0x1e           ; 30
0x08002f34  strh.w r2, [r3, #0x6c]    ; ctx->periodFast = 30
0x08002f3a  movs  r2, #0x7d           ; 125
0x08002f3c  strh.w r2, [r3, #0x6e]    ; ctx->periodSlow = 125
0x08002f40:
0x08002f42  movw  r2, #0x7df
0x08002f46  str   r2, [r3, #0x48]     ; ctx->tx.Identifier = 0x7DF
0x08002f4a  movs  r2, #0              ;     .IdType  = FDCAN_STANDARD_ID
0x08002f52  ...   #0                  ;     .TxFrameType = DATA
0x08002f58  movs  r2, #8              ;     .DataLength = 8
                                      ;     ESI/BRS/FDFormat/TxEventFifo/Marker = 0
0x08002f78  adds  r3, #3 ; memset(ctx+3,  0x00, 0x40)
0x08002f9a  adds  r3, #0x73; memset(ctx+0x73, 0x55, 5)   ; <- 0x55 padding, bytes 3..7
```

Two facts worth isolating:

- `&obd_config = 0x200005DC` and the field read is at **`+4`**, which matches
  `obd_config_t { uint16_t brand_id; uint16_t car_id; uint16_t obd_version_id; }`
  (`zestek_app/include/ObdDataStructure.h:10-15`) exactly: `brand_id@0`, `car_id@2`,
  **`obd_version_id@4`**. The same literal `0x200005DC` reappears at `:0x03350` and
  `:0x03bc0`.
- The 5 bytes at `ctx+0x73` are set to `0x55`. Since the TX data buffer is at
  `ctx+0x70` (§2.5) and `DataLength = 8`, every request frame on the wire is
  **`<len> <svc> <pid> 55 55 55 55 55`**.

### 2.3 The fast group — `requestFast()` at `:0x02fe8`

Structure (full listing at `:0x02fe8`–`:0x03176`):

1. `:0x02ffc` an internal gate; if set → `osDelay(periodFast)` and return, no TX.
2. `:0x03010`–`:0x03064` **silence list.** If `obd_version_id` ∈ {5, 6, 8, 12, 13}, or
   (== 7 and `ctx[0x95] == 0`), or (== 9 and a helper returns 0), then
   `osDelay(periodFast)` and return — **no transmit at all**.
3. `:0x0307e` if `obd_version_id == 3`, a separate UDS-ish state machine with a
   `0x3E8` = 1000 ms watchdog (`:0x0309c`) that calls a *different* sender at
   `0x08003358`. Not reachable for Supra.
4. `:0x03136` **default path — this is the Supra path.** Three back-to-back calls:

```
0x08003138  ldrh.w r3, [r3, #0x6c]   ; periodFast
0x0800313c  str    r3, [sp]          ; arg5 = delay
0x0800313e  movs   r3, #0xc          ; arg4 = PID 0x0C
0x08003140  movs   r2, #1            ; arg3 = service 0x01
0x08003142  movs   r1, #2            ; arg2 = ISO-TP SF length 2
0x08003146  bl     #0x8003290        ; sendRequest()

  ... identical, with #0xd            ; PID 0x0D
  ... identical, with #0x11           ; PID 0x11
0x08003172  pop  {r7, pc}
```

### 2.4 The slow group — `requestSlow()` at `:0x03180`

Same shape. Silence list at `:0x031a8`–`:0x03204` is {3, 5, 6, 8, 12, 13} plus the
conditional 7 and 9 — note `3` is silenced here but handled in the fast task.
Default path at `:0x0321e`, five back-to-back calls, each with `arg2=2, arg3=1` and
`arg5 = periodSlow` (`[rX,#0x6e]`):

| Call site | PID | Standard OBD-II meaning |
| --- | --- | --- |
| `:0x0322e` | `0x04` | Calculated engine load |
| `:0x03242` | `0x05` | Engine coolant temperature |
| `:0x03256` | `0x0B` | Intake manifold absolute pressure (MAP) |
| `:0x0326a` | `0x5C` | Engine oil temperature |
| `:0x0327e` | `0x0F` | Intake air temperature |

Together with the fast group this is the full set of **8 PIDs**:

| PID | Group | Period | Standard meaning |
| --- | --- | --- | --- |
| `0x0C` | fast | 30 ms | Engine RPM |
| `0x0D` | fast | 30 ms | Vehicle speed |
| `0x11` | fast | 30 ms | Throttle position |
| `0x04` | slow | 125 ms | Calculated engine load |
| `0x05` | slow | 125 ms | Engine coolant temperature |
| `0x0B` | slow | 125 ms | Intake manifold absolute pressure |
| `0x5C` | slow | 125 ms | Engine oil temperature |
| `0x0F` | slow | 125 ms | Intake air temperature |

This matches the signal list in the brief (load, coolant, MAP, oil temp, RPM, speed,
IAT, gear) with one substitution: **the eighth request is PID `0x11` throttle
position, not a non-standard gear PID.** No non-standard PID and no second service
appear on the Supra path. INFERENCE: gear is either derived on the hub from RPM +
speed, or read from a broadcast frame rather than requested. Confirming evidence
would be a gear value that stays plausible when the car is stationary in gear, or a
CAN trace showing no request correlated with gear changes.

**Not batched.** Each call carries exactly one PID and the ISO-TP length byte is
hard-coded `2`, so each request is a single frame asking for a single PID. There is no
`06 01 …` multi-PID form on this path.

### 2.5 The sender — `sendRequest()` at `:0x03290`, and where the delay sits

```c
// sendRequest(ctx r0, uint8_t b0 r1, uint8_t b1 r2, uint8_t b2 r3, uint16_t delay [sp])
0x08003290  push {r7, lr}
0x080032a0  strb r3, [r7, #3]        ; stash b0 (len)
0x080032a4  strb r3, [r7, #2]        ; stash b1 (service)
0x080032a8  strb r3, [r7, #1]        ; stash b2 (pid)
0x080032aa  ldr  r3, [pc, #0xa4]     ; &obd_config  (= 0x200005DC, literal at :0x03350)
0x080032ac  ldrh r3, [r3, #4]
0x080032ae  cmp  r3, #8              ; "Pass mode"
0x080032b0  beq  #0x80032ba
0x080032b6  cmp  r3, #0xc            ; "Extended Pass Mode"
0x080032b8  bne  #0x80032c4
0x080032ba:  ldrh r3, [r7, #0x10]    ; delay
0x080032be  bl   #0x8012fda          ; osDelay(delay)
0x080032c2  b    #0x800334a          ; *** RETURN WITHOUT TRANSMITTING ***
0x080032c4:
0x080032c8  strb.w r2, [r3, #0x70]   ; txData[0] = len
0x080032d0  strb.w r2, [r3, #0x71]   ; txData[1] = service
0x080032d8  strb.w r2, [r3, #0x72]   ; txData[2] = pid
0x080032dc  ; obd_version_id in {1,2,7,10} ->
0x080032fe     movw r2, #0x7df ; tx.Identifier = 0x7DF, IdType = 0 (standard), FDFormat = 0
0x08003312  ; else if obd_version_id == 6 ->
0x0800331c     ldr  r2, [pc, #0x34]  ; tx.Identifier = 0x18DA00F1  (literal at :0x03354)
0x08003322     mov.w r2, #0x40000000 ; IdType = FDCAN_EXTENDED_ID
0x0800332e:
0x08003330  ldr  r0, [r3, #0x44]     ; hfdcan2
0x08003334  add.w r1, r3, #0x48      ; &ctx->tx   (FDCAN_TxHeaderTypeDef)
0x0800333a  adds r3, #0x70           ; &ctx->txData
0x0800333e  bl   #0x8007138          ; HAL_FDCAN_AddMessageToTxFifoQ   *** TRANSMIT ***
0x08003342  ldrh r3, [r7, #0x10]
0x08003346  bl   #0x8012fda          ; osDelay(delay)   *** DELAY AFTER TX ***
0x0800334e  pop  {r7, pc}
```

Three consequences that matter for your coexistence design:

1. **The delay is after the transmit, inside the sender.** So the TX *instants* are
   spaced by the period: fire, sleep 30 ms, fire, sleep 30 ms, … The bus is quiet for
   the whole delay apart from the DME's reply.
2. **There is no response wait and no retry.** `sendRequest` never checks whether an
   answer arrived, never re-sends, and never shortens the delay. Starving it, NRC-ing
   it, or stealing its arbitration **will not** make it transmit more.
3. For `obd_version_id == 14` the sender does **not** touch `tx.Identifier` — it keeps
   the `0x7DF` / standard / classic values written once by `init()` (§2.2). Supra
   therefore transmits to `0x7DF`, the OBD-II functional (broadcast) request ID, not
   to a physical `0x7E0`.

### 2.6 Resulting timeline for an A90 Supra

```
fast task:  |req 0x0C|-- 30ms --|req 0x0D|-- 30ms --|req 0x11|-- 30ms --| repeat (90 ms sweep)
slow task:  |req 0x04|--------- 125ms ---------|req 0x05|--- 125ms ---| ... (625 ms sweep)
```

- fast: 1 frame / 30 ms = 33.3 req/s
- slow: 1 frame / 125 ms = 8.0 req/s
- combined **41.3 req/s**, mean inter-request interval **≈ 24.2 ms**
- ≈ 26 requests per 625 ms low sweep
- bus load: 41.3 × ~128 bit-times (request) + 41.3 × ~128 (reply) ≈ 10.6 kbit/s
  ≈ **0.7 % of 500 kbit/s**

Because the two tasks share priority 8 and are phase-independent, the instantaneous
gap is **not** a clean 30 ms: it ranges from near-zero (when a slow-group frame lands
immediately after a fast-group frame) up to ~30 ms. INFERENCE: the guaranteed-quiet
window you can rely on without observing the bus is bounded below by roughly
30 ms − (slow-frame transaction time) − tick jitter. Observing the dongle's own
`0x7DF` frames gives you an exact clock to phase against; they are trivially
identifiable because nothing else on the bus should be sending `0x7DF`.

The tick base: `osDelay` passes its argument straight to `vTaskDelay`, so the values
30/125/100/500 are **tick counts**, not milliseconds, strictly speaking. INFERENCE
(strong) that one tick = 1 ms: that is the CubeMX/FreeRTOS default
(`configTICK_RATE_HZ = 1000`), the values are stored raw with no `pdMS_TO_TICKS`
scaling, and the 100/500 pair is selected for exactly the two host-side profiles named
"Classic Low Freq" and "Extended Low Freq" (§4) — a 3.3×/4× slowdown that only reads
as a "low frequency" option if the units are milliseconds. Confirming evidence would
be a scope or CAN trace showing 30 ms between consecutive `0x7DF` frames. I could not
find a static `SysTick` reload constant in the image (`HAL_InitTick` computes it at
run time from `SystemCoreClock`); the only clock-looking literal is `80000000`
at `:0x0b54c`.

---

## 3. Session and keepalive: the decisive negative result

Byte-pattern search over the whole 97,352-byte image
(`/home/claude/tools/fwobd.py`):

| Pattern | Meaning | Hits in image | Hits in the data/rodata region (≥ `0x17700`) |
| --- | --- | --- | --- |
| `02 3E 00` | ISO-TP SF, UDS TesterPresent | **0** | 0 |
| `3E 00` | bare TesterPresent | **0** | 0 |
| `02 10 01` | DiagnosticSessionControl → default | **0** | 0 |
| `02 10 02` | → programming | **0** | 0 |
| `02 10 03` | → extended | **0** | 0 |
| `30 00 00` | ISO-TP FlowControl | **0** | 0 |

And immediate-operand search over the full disassembly found no `#0x3e` or `#0x10`
written into the TX buffer at `ctx+0x70..0x72` on any path. The only service bytes
ever written on the Supra path are `len = 2`, `service = 0x01`, `pid = <one of 8>`
(§2.3/§2.4). The `obd_version_id == 3` branch is the only place a `0x22` service and a
timeout state machine appear (`:0x030be`, `:0x030f2`), and it is unreachable for
Supra.

**Conclusion: no diagnostic session is opened and no keepalive is sent.** Mode 01 is
a session-less service by definition. The dongle therefore holds no state in the DME
or the gateway between requests, which is the favourable case for your plan.

### Where the earlier false positives came from

For rigour: a naive search does turn up 41 occurrences of `03 22` and 25 of `E0 07`
(little-endian `0x07E0`) in this image. **All of them are inside the code region and
all are Thumb-2 instruction encodings, not protocol bytes** — `03 22` is
`movs r2, #3`, and `e0 07` decodes as `lsls`. Confirmation: MOVW-immediate decoding
over the whole image (`/home/claude/tools/fwimm.py`) finds `0x7DF` as a real
immediate at exactly two sites (`:0x02f42`, `:0x032fe`, both shown above) and finds
`0x7E0` at **none**; `0x7E0` appears only as `mov.w r3, #0x7e0` at six sites, all of
which are RX-filter configuration (§5). Treat any byte-grep result in the
`0x200`–`0x17700` range as suspect unless it also shows up as a decoded immediate or
a word-aligned literal-pool entry.

---

## 4. The behaviour is data-driven — by one 16-bit field

Every CAN decision traced above keys off a single field, `obd_config.obd_version_id`
at RAM `0x200005E0` (`&obd_config = 0x200005DC`, field at `+4`). Census of the
dispatch, counted over the full disassembly as
`ldrh r3,[r3,#4]` immediately followed by `cmp`:

| `obd_version_id` compared against | times |
| --- | --- |
| 6 | 9 |
| 5, 7 | 8 each |
| 3, 12, 13 | 6 each |
| 8, 10 | 5 each |
| 1, 9, 11 | 4 each |
| 4, 14 | 3 each |
| 2 | 3 |
| 15 | **0** |

The value space is the host-side profile list, `OemAdapterConfig/obd-list.json`:

| id | `CustomizeName` | CAN behaviour established above |
| --- | --- | --- |
| 1 | ISO15765-4 Classic 500K | TX `0x7DF` std; 30/125 ms; 500 kbit/s |
| 2 | ISO15765-4 Classic 250K | TX `0x7DF` std; 30/125 ms; **250 kbit/s** |
| 3 | ISO15765-4 Extended 500K | separate `0x22` state machine, 1000 ms watchdog |
| 4 | ISO15765-4 Extended 250K | 250 kbit/s; ext ID filter |
| 5 | GTR R35 Classic 500K | **silent** — 4 std RX filters only (§5) |
| 6 | Honda FK7 FK8 | **silent** in both poll tasks; TX path would use `0x18DA00F1` ext |
| 7 | MINI F56 | conditionally silent; TX `0x7DF` std; 2 std filters |
| 8 | **Pass mode** | **sender returns before transmitting — fully CAN-silent** |
| 9 | Audi B9.5 | conditionally silent |
| 10 | Classic Low Freq | TX `0x7DF` std; **100/500 ms** |
| 11 | Extended Low Freq | **100/500 ms** |
| 12 | **Extended Pass Mode** | **fully CAN-silent** |
| 13 | EMIRA | **silent** in both poll tasks; 1 std filter `0xB1` |
| 14 | **Supra** | 30/125 ms, `0x7DF` std, 500 kbit/s, 8 PIDs |
| 15 | MX5 ND2 | never compared → default paths only |

`brand_id` (`+0`) and `car_id` (`+2`) were **not** observed gating any CAN transmit,
period, bit-timing or filter decision in the code paths traced here. They appear to be
carried for host-side bookkeeping; the host resolves them to an `obdID` before writing.
Cross-check from the shipped config: `OemAdapterConfig/1080/1/brand.json` lists
`{"SortNo":4,"CustomizeName":"丰田"}` (Toyota) and
`OemAdapterConfig/1080/1/4/car.json` contains
`{"obdID":14,"SortNo":4,"CustomizeName":"A90 Supra"}` — so brand 4 / car 4 / obdID 14
in the brief is correct and independently confirmed, and the host's job is exactly to
map (brand 4, car 4) → `obd_version_id = 14`.

### 4.1 Profile 10 ("Classic Low Freq") is CAN-identical to 14 ("Supra") but 3.4x slower

> **SUPERSEDED FOR v1.22 — do not act on this section against the newer firmware.**
> The finding below is correct for v1.12. In v1.22 profiles 10 and 14 have diverged:
> profile 10 is now an ISO 15765-4 auto-detecting profile that may transmit on `0x7E0`
> and `0x18DB33F1` and may use UDS `$22 F4xx`, while profile 14 gained an ignition
> gate that makes it silent much of the time. See `firmware_timing_v1.22_diff.md` §3
> and §4. The three measurements this section rests on (the periods, the sender's
> redundant ID re-write, the Supra-only boolean) are all still true in v1.22; the
> conclusion built on them is not.

This is the most directly useful consequence of the dispatch being a flat comparison
chain. I enumerated **all 73 dispatch sites** (`ldrh r3,[r3,#4]` immediately followed
by `cmp r3,#imm`) across the full disassembly, grouped them into the 13 comparison
chains they form, and checked which chains treat `obd_version_id` 10 and 14
differently. Only **three** chains distinguish them:

| Chain at | Values compared | 10 | 14 | Effect of the difference |
| --- | --- | --- | --- | --- |
| `:0x02f0e` | 10, 11 | yes | no | **periods: 100/500 ms for 10, 30/125 ms for 14** |
| `:0x032ac` | 1,2,6,7,8,10,12 | yes | no | 10 re-writes `Identifier=0x7DF`, `IdType=0`, `FDFormat=0` per request; 14 inherits the *same* values from `init()` — **no observable difference on the wire** |
| `:0x023dc` | 14 only | no | yes | Supra-only boolean in a non-CAN subsystem — see caveat below |

Every other chain — the two poll-task silence lists (`:0x03012`, `:0x031aa`), the
frame-format/mode selection (`:0x03a24`), the bit-timing case selection, and all five
RX-filter branches (`:0x03bfa`, `:0x03c5c`, `:0x03d0e`, `:0x03d88`, and the default) —
treats 10 and 14 **identically**. Both land on: poll both groups, all 8 PIDs, classic
CAN, `FDCAN_MODE_NORMAL`, 16 tq / 500 kbit/s, `StdFiltersNbr = 1`, one standard mask
filter `0x7E0`/`0x7F0`, TX to `0x7DF` standard, DLC 8, `0x55` padding.

So setting `obd_version_id = 10` instead of 14 would:

| | id 14 (Supra) | id 10 (Classic Low Freq) |
| --- | --- | --- |
| fast group period | 30 ms | **100 ms** |
| slow group period | 125 ms | **500 ms** |
| requests/s | 41.3 | **12.0** |
| mean inter-request gap | 24.2 ms | **83.3 ms** |
| minimum guaranteed quiet window | ~30 ms | **~100 ms** |
| CAN IDs, bit rate, PID set, filters, padding | — | **unchanged** |

That is a **3.4x reduction in the dongle's request rate with no change to anything
else it puts on the bus**, achieved entirely by writing one 16-bit configuration field
through the vendor's own documented interface (`USB_CMD_CONFIG` / `CONFIG_ID_ALL`, see
`protocol_firmware.md` §6.1 — note that the `set_brand_car_feature` path cannot write
this field, only the whole-struct path can). It is a configuration change, not a
firmware modification.

**Caveat — the one real difference.** The site at `:0x023dc` is reached only when
`obd_version_id == 14`:

```
0x080023da  ldr  r3, [pc, #0x54]      ; &obd_config
0x080023dc  ldrh r3, [r3, #4]
0x080023de  cmp  r3, #0xe             ; == 14 ?
0x080023e0  bne  #0x80023ec
0x080023e2  ldrb r3, [r7, #3]         ; a byte argument
0x080023e4  cmp  r3, #0
0x080023e6  beq  #0x80023ec
0x080023e8  movs r2, #1               ; flag = 1
0x080023ec: movs r2, #0               ; flag = 0
0x080023f0  strb r2, [r3, #8]         ; obj->field8 = flag
            ; then gates bl 0x8004ae0 / 0x8002894 / 0x80026c6
```

This is in a setup function at `:0x02380` (called from `:0x01fd8`) that operates on a
**different object** from the CAN request context — it dispatches through a vtable
(`blx r3` at `:0x023d0`), allocates via two calls to `0x08005eb0`, and no FDCAN
transmit is reachable from it in the listing examined. INFERENCE: it configures the
data-aggregation / radio side, and the Supra-only flag selects a Supra-specific
handling of one signal (gear being the obvious candidate, given §2.4 found no gear
request). **Its functional meaning was not determined** and I will not guess further.

Practical reading: switching to profile 10 is very likely safe for the eight polled
signals and would quadruple your timing budget, but it may change or lose whatever
`:0x023dc` controls. Validate by watching the hub after the change — if every value
except one still reads correctly, that one is what the flag governs, and the trade is
yours to judge. Confirming it statically needs the `veloObd` sources or a symbolised
build, neither of which is in these trees.

**Also directly actionable** — and see `firmware_timing_v1.22_diff.md` §6 for what pass
mode costs: in short, the steering-wheel buttons are **unaffected** (they leave the car
through a separate non-USB OEM Adapter, never through the dongle — the dongle has no
CAN transmit site reachable from its radio), profiles 8/12 are silenced
*unconditionally* and earlier in the chain than the v1.22 ignition gate, and the
receive side stays live so the hub still shows any OBD data another tester solicits.
Profiles 8 ("Pass mode") and 12 ("Extended Pass Mode") make
the dongle stop transmitting entirely — `sendRequest` returns at `:0x032c2` before
`HAL_FDCAN_AddMessageToTxFifoQ` is ever reached, in both poll tasks and for all 8
PIDs. The RX filter is still installed (§5), so INFERENCE: pass mode is designed for a
car where *something else* is already polling OBD, and the dongle just decodes the
replies it sees in the `0x7E0`–`0x7EF` window. If that reading is right, setting the
dongle to pass mode and having your own iDrive app issue the mode-01 polls would both
free the gateway and keep the steering-wheel hub fed. Confirming evidence: set
`obd_version_id = 8` from the Workstation, then check that (a) no `0x7DF` frames
appear on the bus and (b) the hub's RPM LEDs still track when another tester polls.
The field is writable over the documented USB path — see `protocol_firmware.md` §3 —
and this is a configuration change through the vendor's own interface, not a firmware
modification.

---

## 5. Bit timing and RX filtering (what reaches the dongle)

FDCAN2 (`FDCAN2` base `0x40006800`, literal at `:0x03bc8`; handle `0x200002A4` at
`:0x03bc4`). Fields written into `FDCAN_HandleTypeDef.Init` at `:0x03b20`–`:0x03bdc`:

| Handle offset | `FDCAN_InitTypeDef` field | Value written | Site |
| --- | --- | --- | --- |
| `+0x08` | `FrameFormat` | `0` = `FDCAN_FRAME_CLASSIC` (for ids 1–14) | `:0x03b24` |
| `+0x0C` | `Mode` | `0` = `FDCAN_MODE_NORMAL` | `:0x03b2a` |
| `+0x10/11/12` | `AutoRetransmission`, `TransmitPause`, `ProtocolException` | `0` = DISABLE each | `:0x03b30-3c` |
| `+0x14` | `NominalPrescaler` | `6` | `:0x03b42` |
| `+0x18` | `NominalSyncJumpWidth` | `1` | `:0x03b48` |
| `+0x1C` | `NominalTimeSeg1` | `8` (case 1 / default) · `16` (ids 2, 4) | `:0x03b5c` / `:0x03b6a` / `:0x03b78` |
| `+0x20` | `NominalTimeSeg2` | `7` (case 1 / default) · `15` (ids 2, 4) | `:0x03b62` / `:0x03b70` / `:0x03b7e` |
| `+0x24..0x30` | Data phase prescaler/SJW/Seg1/Seg2 | `9`, `1`, `8`, `7` | `:0x03b84-96` |
| `+0x34` | `StdFiltersNbr` | `4` (ids 5, 6) · `2` (id 7) · **`1` (default, incl. 14)** | `:0x03bac/bbc/bd0` |
| `+0x38` | `ExtFiltersNbr` | `1` | `:0x03bd6` |
| `+0x3C` | `TxFifoQueueMode` | `0` = FIFO | `:0x03bdc` |

Nominal bit time = 1 + Seg1 + Seg2 = **16 tq** (default/case 1) vs **32 tq** (ids 2
and 4), same prescaler 6 — an exact 2:1 ratio. Since `obd-list.json` labels id 1
"Classic 500K" (default path, 16 tq) and id 2 "Classic 250K" (32 tq), the two cases
are **500 kbit/s and 250 kbit/s**. That implies an FDCAN kernel clock of
500 000 × 6 × 16 = **48 MHz** (INFERENCE; `ClockDivider` at handle `+0x04` is not
written in this function, and the only clock literal in the image is `80000000` at
`:0x0b54c`, so I could not confirm the clock tree directly). `AutoRetransmission` is
**disabled**, so a request lost to arbitration or an error frame is simply dropped —
again, no burst behaviour.

Note the sample point implied by 1 + 8 + 7 is (1+8)/16 = 56 %, not the usual 87.5 %.
Reported as read; I did not attempt to judge it.

RX filters, built as a 6-word `FDCAN_FilterTypeDef` on the stack at
`[r7+0x0c .. r7+0x20]` = `{IdType, FilterIndex, FilterType, FilterConfig, FilterID1,
FilterID2}` and passed to `HAL_FDCAN_ConfigFilter` (`0x08006ef2`):

| `obd_version_id` | Filter(s) | Site |
| --- | --- | --- |
| **default (incl. 14 Supra)** | std, index 0, **MASK**, to RXFIFO0, ID1 `0x7E0`, ID2(mask) `0x7F0` → accepts **`0x7E0`–`0x7EF`** | `:0x03dc8-dec` |
| 3, 4, 6, 11, 12 | ext, index 0, DUAL, RXFIFO0, ID1 `0`, ID2 `0` | `:0x03c20-42` |
| 5 (GTR R35) | 4 std DUAL filters: (`0x1F9`,`0x280`), (`0x290`,`0x551`), (`0x580`,`0x160`), (`0x180`,`0`) | `:0x03c7a-ce8` |
| 7 (MINI F56) | std, MASK, ID1 `0x7E0`, ID2 `0x7F0` | `:0x03d14-d24` |
| 13 (EMIRA) | std, DUAL, ID1 `0xB1`, ID2 `0xB1` | `:0x03d9e-dae` |

Plus `HAL_FDCAN_ConfigGlobalFilter(h, 2, 2, 0, 0)` at `:0x03e10` — reject all
non-matching standard and extended frames.

So on a Supra the dongle listens **only** to `0x7E0`–`0x7EF`. It is deaf to everything
else on the powertrain bus, including anything your app does on other IDs. The `0x1F9`
and `0x551` immediates found by the MOVW scan belong to the **GTR R35** profile, not
to Supra — worth stating explicitly because `0x551` is a well-known Toyota broadcast
ID and it would be easy to mis-attribute.

---

## 6. Firmware container (only as far as it serves the above)

`veloObd12_20260814165842.bin` is **not a container**. It is a bare ARM Cortex-M image
with no header, no magic, no version field and no checksum of its own:

- `:0x0000` = `00 00 02 20` → initial SP `0x20020000` (top of 128 KiB SRAM).
- `:0x0004` = `01 23 00 08` → `Reset_Handler = 0x08002301`, Thumb bit set.
- 111 of the first 127 vector slots hold plausible Thumb flash pointers in
  `0x080016C1`–`0x08016461`, i.e. a coherent Cortex-M vector table linked at
  `0x08000000`.
- Target: **STM32G474CCTx**, Cortex-M4 / Thumb-2, per
  `.claude/contracts/firmware-host-interface.md:57` (`veloObd` → `OBD(7)`,
  `STM32G474CCTx`), independently consistent with the `FDCAN1/2/3` bases
  `0x40006400/0x40006800/0x40006C00` found in the literal pools.

**Plain, not encrypted and not compressed.** Whole-file entropy **6.60 bits/byte**;
4 KiB-block entropy spans 5.71–6.45 with mean 6.20; 6.9 % zero bytes; longest
identical-byte run 68. Encrypted or well-compressed payloads sit at 7.95–8.00 with
near-uniform block entropy and no long runs. The image is also directly
disassemblable end to end (40,988 instructions recovered by linear sweep over
`0x200`–`0x17700`) and contains plaintext FreeRTOS task names and plaintext USB
descriptors — conclusive.

Layout:

| Range | Content |
| --- | --- |
| `0x00000`–`0x001FF` | Cortex-M vector table |
| `0x00200`–`0x176FF` | `.text` + inline literal pools |
| `0x17700`–`0x177FF` | `.rodata` strings: FreeRTOS task/object names, `Zestek VeloObd`, `Zestek VeloObd (Not for Audi B9.5)`, `ZESTEK`, `Custom HID Config`, `Custom HID Interface` |
| `0x17800`–`0x178FF` | `osThreadAttr_t` / RTOS object attribute records |
| `0x17900`–`0x17A9F` | pointer tables and small const arrays |
| `0x17AAA`–`0x17B4B` | USB configuration / interface / HID / endpoint descriptors |
| `0x17B4C`–`0x17B90` | 69-byte HID report descriptor |
| `0x17BC0`–`0x17BD3` | USB device descriptor (VID `0x1818`, PID `0x0007`, bcdDevice `0x010C`) |
| `0x17BD4`–`0x17C47` | `.data` initialisers, trailing zero fill |

**No embedded signal or configuration table.** The `.rodata`/`.data` region is only
~1.3 KiB and contains nothing resembling a PID list, DID list, CAN ID table or
per-car parameter table. The per-car behaviour is **compiled branch logic keyed on
`obd_version_id`** (§4), not data. The product string
`Zestek VeloObd (Not for Audi B9.5)` at `:0x177ac` further indicates per-variant
*builds*, consistent with that.

Integrity is handled host-side, not in the image: the host reads the whole `.bin`,
computes a CRC32 over it (`src/hid/device.ts:138-154`, `crc.crc32(...)`), writes it
page-wise with `USB_CMD_FIRMWARE_UPDATE` (`0x04`, 2048-byte pages), then has the
device recompute and report via `0x05`/`0x06`
(`zestek_app/docs/firmware-update-report/report.md:72-76`). There is no signature
check in this path to leave alone, and none was examined.

---

## 7. What the missing `veloObd22` would have added, and what it cannot change

> **All five points below were subsequently answered** against the real v1.22 image;
> see `firmware_timing_v1.22_diff.md`. Outcome in brief: (1) periods unchanged,
> (2) PID set unchanged, (3) no session or keepalive introduced, (4) profile 14 still
> has no own branch in the sender but *did* gain an ignition gate elsewhere, and
> (5) the growth is new CAN-path code — an auto-probe, a 16th profile, a profile-15
> request and the ignition gate. The release note reads
> "VeloOBD has better wireless connection now", which understates it.

Had the newer image been present, a diff would have been able to settle:

1. **Whether 30/125 still hold.** These are two `movs`/`mov.w` immediates at
   `:0x02f1e`, `:0x02f26`, `:0x02f32`, `:0x02f3c`. A change would be a one- or
   two-byte delta and trivially visible.
2. **Whether the PID set changed.** Eight `movs r3, #<pid>` immediates at the eight
   call sites listed in §2.3/§2.4.
3. **Whether a session or keepalive was introduced** — i.e. whether `0x3E` or `0x10`
   ever reaches `ctx+0x71`. The `0x3E8`-watchdog state machine that currently exists
   only for `obd_version_id == 3` is the obvious thing that could have been extended
   to other profiles.
4. **Whether `obd_version_id == 14` gained its own branch** in `sendRequest` (it has
   none today; it inherits `0x7DF` from `init`).
5. The +3,212-byte size growth (97,352 → 100,564) is ~3.3 %, which is a feature-sized
   change, not a rebuild. The shipped release note for v1.12 is only
   `"fixes": ["Rpm led lag."]` (`update/firmware/7/release-notes.json:8,17`), so the
   newer image's own release note would likely name the change outright — worth
   grabbing from the vendor's update feed if you can.

What the diff would *not* change: the conclusion that this is a periodic poll rather
than a held session rests on the current image's complete absence of session and
keepalive bytes, plus the delay-after-transmit structure. If v1.13+ had introduced a
session, that would be a behavioural change the vendor would have had to log in
`.claude/contracts/firmware-host-interface.md` §11 under the bcdDevice rules, and the
latest entry there for veloObd (`:90`, dated 2026-09-14) records only the USB
`SET_REPORT` single-path change — explicitly "设备内部行为，无协议变更" (internal
device behaviour, no protocol change).

---

## 8. Reproduction

Helper scripts, all read-only, run as `python3 -I /home/claude/tools/<script>.py <paths>`:

| Script | Purpose |
| --- | --- |
| `fwinfo.py` | SP/reset vector, vector-table sanity, whole-file and per-4 KiB entropy, byte statistics |
| `fwsec.py` | 512-byte-window section classification |
| `fwstr.py` | ASCII string extraction with offsets |
| `fwobd.py` | protocol byte-pattern search (`02 3E 00`, `02 10 0x`, `30 00 00`, mode-01 PID runs), with code/data-region split |
| `fwimm.py` | Thumb-2 MOVW immediate decoding + word-aligned literal-pool scan — use this, not byte grep, for CAN IDs |
| `fwdis.py` | Capstone disassembly of a range |
| `fwfull.py` | full linear-sweep disassembly with resume past undecodable bytes → `obd12.asm` |
| `smap.py` | webpack sourcemap `sourcesContent` extraction (the maps in the tree are truncated by exactly two bytes; the script repairs them) |
