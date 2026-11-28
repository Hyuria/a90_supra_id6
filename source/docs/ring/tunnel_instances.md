# FBlock 06 instances and the UDS tunnel

Read-only investigation, 2026-11-25. No code was changed. Every claim below carries a
`file:line`. Anything not established by the code or the dump is labelled **INFERENCE** with
the measurement that would settle it.

Scope note on decoys: this document is about **FBlock `0x06` (Diagnosis) instances on the MOST
ring** reached through `DSYSMOSTServer`. It is not about HSFZ, not about CDS, and not about the
`05.00` / `52.00` / `40.01` ring functions documented in `RING_DECODES.md`.

---

## 1. How the tunnel is actually constructed

### 1.1 The frame

`most_tunnel_build` is the only place the datagram is laid out:

```
source/native/src/common/most/most_proto.c:4-15
    out[0] = src;  out[1] = tgt;
    out[2] = 0x31; out[3] = 0x01;
    out[4] = routine>>8; out[5] = routine;
    out[6] = ecu;
    out[7] = inner_len>>8; out[8] = inner_len;
    out[9..] = inner
```

So the documented description is **confirmed with one correction**:

| documented | code | verdict |
| --- | --- | --- |
| FBlock `0x06` | `MOST_FBLOCK 0x06` — `most_link.c:23`, passed at `most_link.c:430` | confirmed |
| instance `0xF0` | `MOST_INSTANCE 0xF0` — `most_link.c:24` | confirmed, **but it is used in two independent roles**, see §1.2 |
| routine `0x0F0B` | `MOST_ROUTINE 0x0F0B` — `most_link.c:42`, written to `out[4..5]` — `most_proto.c:10` | confirmed |
| FktID `0x050` | `MOST_FKTID 0x050` — `most_link.c:41`, passed at `most_link.c:430` | confirmed |
| target ECU at `out[6]` | `out[6] = ecu` — `most_proto.c:11` | confirmed |

Two things the one-line description omits:

- **The outer service is RoutineControl `31 01`**, written literally at `most_proto.c:9`, with
  the routine identifier big-endian at `out[4..5]`. The inner UDS request is length-prefixed
  big-endian at `out[7..8]` (`most_proto.c:12`).
- **The source byte is the head unit's own diagnostic address `0x63`**: `MOST_DIAG_SRC 0x63`
  (`most_link.c:43`), passed as `src` at `most_link.c:429`.

The exact bytes are pinned by a host test, which is the strongest confirmation available
without the car:

```
source/native/tests/test_most.c:571
    { 0x63, 0xF0, 0x31, 0x01, 0x0F, 0x0B, 0x12, 0x00, 0x03, 0x22, 0x42, 0x05 }
     src   tgt   31 01  routine     ecu   len:2     inner 22 4205
```

### 1.2 `0xF0` is set in two places, for two different purposes

This is the part the one-line description hides, and it matters for any change.

1. **As the DSI addressing instance** — `most_link.c:430`:
   `dsi_send_fn(MOST_FBLOCK, MOST_INSTANCE, MOST_FKTID, 0, frame, flen)`.
   This becomes the instance byte on the wire at `dsi_client.c:196` (`w8(stream, inst)`).
2. **As the `tgt` byte inside the payload** — `most_link.c:429`:
   `most_tunnel_build(frame, sizeof frame, MOST_DIAG_SRC, MOST_INSTANCE, ...)` puts
   `MOST_INSTANCE` into `out[1]` (`most_proto.c:8`).

Nothing in the code requires these two to be the same value. They are the same today only
because `MOST_INSTANCE` is passed to both. The reply uses the swapped pair — the fake emits
`data[0]=0xF0; data[1]=0x63` at `tests/fake_dme.c:131` — so `0xF0` is the far-end address in
both directions.

> **INFERENCE:** `out[1]` is a *diagnostic* address for the gateway's tester endpoint, and
> FBlock 06's instance numbering mirrors that address (hence `06.37` / `06.63` matching ECU
> addresses `0x37` / `0x63`, which `source/docs/A90.md:146` describes as "one instance per
> target bus"). If that is right, a change to instance `0xF2` probably wants `out[1] = 0xF2`
> too — but it might instead want `out[1]` left at `0xF0`, or something else entirely.
> **Confirmed by:** sending the same inner request four ways with `--mfn` (see §2.1) —
> `(inst=F2, tgt=F2)`, `(inst=F2, tgt=F0)`, `(inst=FA, tgt=FA)`, `(inst=FA, tgt=F0)` — and
> seeing which combinations produce a `fkt=050` report at all. The code cannot answer it.

### 1.3 What else depends on the instance

| site | dependency | consequence of changing the instance |
| --- | --- | --- |
| `most/dsi_client.c:303` | `match = fb == g_fb && inst == g_inst;` | **Hard gate.** A report whose instance byte is not the *registered* instance is dropped before `h_report` ever sees it. This is why `most_link.c:27-30` records that "probing 06.F2 and 06.FA ... returned nothing at all until the registration followed the target". |
| `most/dsi_client.c:185`, `:193` | `get_state(&client, &src, 1, &tgt)` — `tgt` is `g_term_dev`, set from the registry at `dsi_client.c:325` | The **destination device** comes from the registration, not from the `fblock`/`inst` arguments. `06.F0`, `06.F2`, `06.FA` are all on device `0x1002` (`r_dump.txt:8-10`), so the device is unchanged among these three. For `06.37` (dev `0101`) or `06.63` (dev `101E`) it is not. |
| `most/most_link.c:31-33` | `g_tgt_fb` / `g_tgt_inst` / `g_tgt_key` initialised to `0x06` / `0xF0` / `0x06F0` | The **production path never sets these.** `diag_link.c`'s `open_most` calls `most_open(MOST_OPEN_MS)` at `diag_link.c:250` with no `most_set_target` anywhere in that file. Production relies entirely on the static initialiser. |
| `most/most_link.c:203`, `:289` | registry match on `g_tgt_key`; report filter `fkt != MOST_FKTID` | The report filter checks **FktID only**, never the instance — the instance filtering is entirely `dsi_client.c:303`'s job. |
| `most/most_proto.c:17-28` | `most_tunnel_parse` checks `71 01` and the routine, **not** `p[4]` (the echoed ECU) and not the `src`/`tgt` pair, which `most_link.c:295` strips with `p + 2` | A reply from a different ECU or a different tunnel endpoint is not rejected here. Only `uds_check` (`most_link.c:129-144`) filters it, by service byte and DID/PID echo. If two tunnel instances were ever used concurrently this is where crosstalk would land. |

---

## 2. **Core question: issuing the request through `0xF2` or `0xFA`**

### 2.1 It can already be done today, with no code change at all

`--mfn FB.INST.FKT.OP[:hexpayload]` sends one arbitrary MOST function call and prints every
report (`boost_deck_worker.c:222-256`). It registers for the block it is about to address
(`boost_deck_worker.c:247`), which satisfies the `dsi_client.c:303` gate, accepts op `0`
(= Set, the same op the tunnel uses at `most_link.c:430`), and takes up to 64 payload bytes
(`boost_deck_worker.c:228`) — a 12-byte tunnel frame fits easily.

So the first experiment needs no edit:

```
--mfn 06.F2.050.0:63F231010F0B120003224205
--mfn 06.F2.050.0:63F031010F0B120003224205
--mfn 06.FA.050.0:63FA31010F0B120003224205
--mfn 06.FA.050.0:63F031010F0B120003224205
```

(Inner request `22 4205` is the DID the gauges already read — `boost_deck_worker.c:951`.)

What this does **not** give you: timing, UDS classification, pending handling, or the
busy/noroute distinction. `most_probe_fn` sets `g_probe` (`most_link.c:534`), and while that
is set `h_report` prints the raw report and returns before any tunnel parsing
(`most_link.c:263-286`). It is a yes/no instrument, which is exactly what the first car
session needs.

**Do this before writing any code.** If `06.F2` answers nothing in probe mode, the plumbing
change below is wasted work.

### 2.2 The minimal code change, if the probe answers

Three edits in one file make the instance a parameter; a fourth is needed for production to
be able to choose it.

**Edit 1 — `source/native/src/common/most/most_link.c:24`**
Keep `#define MOST_INSTANCE 0xF0` as the default and add a settable pair beside the existing
target statics at `most_link.c:31-33`:

```c
/* The instance the tunnel addresses, and the tgt byte it puts in the frame. Separate,
   because nothing proves they must be equal -- see tunnel_instances.md §1.2. */
static uint8_t g_tun_inst = MOST_INSTANCE;
static uint8_t g_tun_tgt  = MOST_INSTANCE;
```

**Edit 2 — `source/native/src/common/most/most_link.c:429-430`**
Replace the two literals in the send path:

```c
flen = most_tunnel_build(frame, sizeof frame, MOST_DIAG_SRC, g_tun_tgt, MOST_ROUTINE, ecu, uds, uds_len);
if (!flen || dsi_send_fn(MOST_FBLOCK, g_tun_inst, MOST_FKTID, 0, frame, flen) != 0) {
```

These two lines are the **entire** functional change. Nothing else in the tunnel path reads
the instance.

**Edit 3 — `source/native/src/common/most/most_link.h:32`**
Add the setter next to `most_set_target`, and say in the comment that it does *not* register —
the caller must still arrange registration, because `dsi_client.c:303` drops unregistered
instances:

```c
/* Which 06.<inst> the tunnel addresses, and the tgt byte it writes at out[1]. Default
   0xF0/0xF0. Registration is separate: most_set_target before most_open, or most_retarget
   on an open link, or the reply is filtered out in dsi_client.c. */
void most_set_tunnel_instance(uint8_t inst, uint8_t tgt);
```

**Edit 4 — production selection.** `diag_link.c` has no `most_set_target` call at all; it
depends on the `most_link.c:31-33` initialiser. To let a worker choose, either
- add a field to `struct diag_link_cfg` at `source/native/src/common/diag_link.h:11-12`
  (e.g. `unsigned most_instance;`, `0` meaning default) and call both
  `most_set_target(0x06, inst)` and `most_set_tunnel_instance(inst, inst)` in `open_most`
  immediately before `most_open` at `source/native/src/common/diag_link.c:250`; or
- for an experiment only, extend one of the existing diagnostic entry points that already
  parse `FB.INST` — `run_dump_ring` (`boost_deck_worker.c:1124`) and `run_track`
  (`boost_deck_worker.c:1079`) both hardcode `most_set_target(0x06, 0xF0)` and
  `most_retarget(0x06, 0xF0, 2000)` at `boost_deck_worker.c:1090`, `:1185`, `:1188`. A flag
  that substitutes the instance in those five call sites gives you a full DID pass through
  `0xF2` with the existing timing and classification.

**Not an edit site, but it must be checked:** `dsi_client.c:36-37` sets
`g_key = 0x06F0` / `g_fb = 0x06, g_inst = 0xF0` as defaults. They are overwritten by
`dsi_client_set_target` (`dsi_client.c:77-85`), which `most_open` calls at `most_link.c:378`
and `most_retarget` at `most_link.c:510`. Leave them alone; they are only the pre-registration
default.

### 2.3 Tests that will need the same change

The host tests hardcode `0xF0` in the fake, so an instance change breaks them unless the
fake follows:

- `tests/fake_dme.c:117` — `p.b[p.n++] = 0xF0; /* instance */` in the delivered report. With
  `dsi_client.c:303` filtering on the registered instance, a report delivered as `F0` is
  dropped if the test registered `F2`.
- `tests/fake_dme.c:131` and `:258` — the outer `[0xF0][0x63]` pair in replies and refusals.
- `tests/fake_dme.c:78`, `:99`, `:102`, `fake_dme.h:32` — registry / informationConnect keys
  `0x06F0`.
- `tests/test_most.c:571` — the exact expected frame, which contains `0xF0` at `out[1]`.
- `tests/test_most.c:121`, `:128`, `:133`, `:138`, `:156` — refusal payloads beginning `0xF0`.

### 2.4 What the change does **not** fix

`06.F2` and `06.FA` are registered by device `0x1002` — the same device as `06.F0`
(`r_dump.txt:8-10`, and `source/docs/A90.md:142` names `0x1002` "the gateway"). A different
instance on the same device is a different *endpoint*, not necessarily a different *bus
arbitration path*.

> **INFERENCE:** if `0xF0`/`0xF2`/`0xFA` are three tester endpoints on one gateway that all
> arbitrate for the same K-CAN segment, then switching instance changes nothing about
> `busyRepeatRequest`, and 0/200 stays 0/200. If they are routes to different vehicle
> segments, a DME read through the wrong one returns a route error rather than a busy error —
> which is itself a useful signal, because `most_link.c:455` already separates NRC `0x21`/`0x25`
> (→ `MOST_BUSY`) from everything else (→ `MOST_NOROUTE`). **Confirmed by:** the §2.1 probe,
> then reading the NRC byte out of the raw report. A `7F 31 21` means contention on a path
> that exists; a different NRC means the request reached a different decision.

---

## 3. Evidence about what `0xF2` and `0xFA` are for

### 3.1 The dump did not enumerate them — by design

**The ring dump contains no function enumeration for any FBlock 06 instance.** This is the
direct answer to the question as posed.

`r_dump.txt` mentions `06.*` on exactly five lines, all of them registry lines:

```
r_dump.txt:6    REG dev=0101 blk=06.37
r_dump.txt:7    REG dev=101E blk=06.63
r_dump.txt:8    REG dev=1002 blk=06.F0
r_dump.txt:9    REG dev=1002 blk=06.F2
r_dump.txt:10   REG dev=1002 blk=06.FA
```

There is no `BLK`, `FNLIST` or `FN` line for any of them. The cause is explicit in the
walker:

```
source/native/src/workers/boost_deck_worker.c:1154
    if (fb == 0x06) continue;              /* the tunnel itself: the DID passes cover it */
```

So `06.F2` and `06.FA` were skipped, and so were `06.37` and `06.63`. The derived
`source/docs/ring/ring_map.json` reflects this: all five appear under `reg`, and the `data`
object has no `06.*` key among its 393 entries.

Two further limits on that dump, both worth knowing before relying on it:

- **The run was cut short.** `r_dump.txt:1` reports `pairs=111`, but there are only 42 `BLK`
  lines, ending at `BE.01` (`r_dump.txt:4201`) — registry entry 47 of 111. The loop condition
  at `boost_deck_worker.c:1149` includes `diag_running`, so the run was interrupted rather
  than timing out: `END t=4523031` (`r_dump.txt:4262`) is ~756 s into a 900 s budget, and
  `truncated=0` because `boost_deck_worker.c:1189-1190` reports only the *deadline*, not the
  interrupt. Everything from `C0.01` onward is unmeasured, not absent.
- `RING_DECODES.md:78-84` already records that a single-probe walk cannot distinguish a
  constant from a live field.

### 3.2 What the code and comments do say

Four statements exist, of decreasing strength:

1. **Registration must follow the instance** — `most_link.c:27-30`:
   "probing 06.F2 and 06.FA -- the same device 0x1002 as 06.F0 -- returned nothing at all
   until the registration followed the target." This is a measurement, and it tells you the
   mechanism (`dsi_client.c:303`) but nothing about purpose.
2. **One instance per target bus** — `source/docs/A90.md:146-150`: "FBlock `0x06` is
   Diagnosis, with **one instance per target bus**. Every `06.x` instance advertises just
   three functions -- `0x001`, `0x050` and one of `0x051`/`0x052` -- and all three refuse a
   Get (`op=1`) with MOST error `04 01` or `03`."
   This is the only claim in the repo about what the instances *are*. Note the tension with
   §3.1: that function list cannot have come from `--dump-ring`, which skips FBlock 06. It
   must come from an earlier `--scan 06.xx` run (`boost_deck_worker.c:182-220`) whose output
   is not in this repo. **The distinguishing detail — "one of `0x051`/`0x052`" — is recorded
   without saying which instance got which.** That is exactly the datum that would separate
   `0xF2` from `0xF0`, and it is not preserved anywhere I can find.
   **Confirmed by:** `--scan 06.F0`, `--scan 06.F2`, `--scan 06.FA`, `--scan 06.37`,
   `--scan 06.63` and recording the five function lists verbatim. Three cheap calls per
   instance; no gateway crossing (`boost_deck_worker.c:178-181`).
3. **`0x37` and `0x63` are the two ECUs that answer, and the two with their own `06.<ecu>`
   instance** — `RING_DECODES.md:90-99`. Both succeed 100% through the *existing* `0xF0`
   tunnel with the ECU in `out[6]`, since `most_request_wait` is the only request path
   (`diag_link.c:352`) and it always uses `0xF0`.
   `RING_DECODES.md:97-99` records that re-keying each ECU to its own `06.<ecu>` was
   "considered and rejected: no other instances exist, and the DME has none."
   `source/docs/zestek/polling.md:208-213` reads the same coincidence as evidence of sustained
   addressed traffic on the powertrain segment.
   > **INFERENCE:** the two ECUs immune to the dongle being exactly the two with a MOST
   > presence of their own suggests those reads are served on the ring and never cross the
   > K-CAN gateway at all. If so, instance choice cannot help the DME, because the DME has no
   > ring presence to route to. **Confirmed by:** nothing in software — this needs a CAN
   > capture on the K-CAN while a `0x63` read is in flight. If no K-CAN traffic appears, the
   > ring hypothesis holds and §2 is a dead end for the DME specifically.
4. **No evidence of a second tester slot, a different arbitration path, or a different
   protocol layer.** I searched the C sources, headers, all of `source/docs`, and the dump for
   `F2`, `FA`, "tester", and second-slot wording. The only hit on "tester" in this area is
   `source/docs/A90.md:119-120`, about MHD and the Zestek both being *physical* CAN testers on
   OBD pins 6 and 14 — unrelated to MOST instances. **There is nothing in this repository that
   distinguishes `0xF2` from `0xFA` from `0xF0`.** Saying so is the honest answer; any purpose
   I assigned them would be invention.

---

## 4. Secondary: `STATUS_BLOCK_LESEN` / dynamic block reads (`$2C`, `$F300-$F3FF`)

### 4.1 What exists

**No DID-packing dynamic block read exists anywhere in the repo.** `$2C` appears three times,
none of them `defineByIdentifier`:

| site | request | what it is |
| --- | --- | --- |
| `source/native/src/workers/bootmod3_suite_worker.c:179` | `{0x2c, 2, 0xf3, 1, 0x24, <4-byte addr>, 0,0, BM3_MARKER_SIZE}` | `$2C` sub-function **`02` defineByMemoryAddress** on dynamic DID `0xF301`, used to read a Bootmod3 CustomROM marker out of DME memory. Address-based, not identifier-based. |
| `source/native/src/workers/bootmod3_suite_worker.c:170` | `{0x2c, 3, 0xf3, 1}` → `{0x6c, 3, 0xf3, 1}` | `$2C` sub-function **`03` clearDynamicallyDefinedDataIdentifier** for `0xF301`. The comment at `:184` records why it is needed: "Defining F301 again appends data unless the previous range is cleared." |
| `source/native/src/workers/boost_deck_worker.c:1488` | `{0x2c, 0x88, 0x01}` → prefix `{0x6c, 0x88}` | Not UDS `$2C` semantics at all — a published MHD/MG1 monitor layout (`:1486-1487`), read for the tune's active ethanol percentage. |

A grep for `defineByIdentifier` and for `0x2c, 1` / `0x2c,0x01` across all `.c`/`.h` returns
nothing. So **sub-function `01`, the one that packs DIDs, is unwritten.**

Supporting infrastructure that already exists:

- **`uds_check` handles `$2C` correctly.** `most_link.c:140`:
  `else if (req[0] == 0x2C || req[0] == 0x2F) echo = req_len > 3 ? 3 : 2;` — a define request
  is longer than 3 bytes, so 3 bytes are echo-matched, which is exactly `6C <sub> <hi> <lo>`.
  No change needed there.
- **The intent is documented.** `source/docs/sgbd/headunit_cluster.md:89-93` records that
  `nbtevo.prg` offers `STATUS_BLOCK_LESEN` (UDS `$2C`, `$F300-$F3FF`), "which packs several
  DIDs into one dynamic block — useful for a polling app that wants several values per round
  trip". `source/docs/sgbd/knowledge_graph.json` repeats it twice as the recommended primitive
  (the `best_primitive` field, and the "Prefer STATUS_BLOCK_LESEN" line) explicitly on
  dongle-contention grounds.
- **The read-only discipline covers it.** `headunit_cluster.md:751-754`: only
  `STATUS_LESEN` / `STATUS_BLOCK_LESEN` / `_STATUS_READDATABYIDENTIFIER`, and only on rows
  whose `SERVICE` column is exactly `22`. Same rule in `knowledge_graph.json` ("Permitted jobs
  are only ...").

### 4.2 What would need writing, and the constraint that bites

Today every gauge value is one transaction: `read_did` builds `{0x22, hi, lo}` at
`boost_deck_worker.c:55` and the loop calls it once per DID at `boost_deck_worker.c:1381`.
Packing means three new transactions replacing N, then one `$22 F3xx` per refresh.

**The binding constraint is the tunnel's 16-byte request cap.** It is enforced in three
places:

- `source/native/src/common/most/most_link.c:45` — `#define REQ_MAX 16`
- `source/native/src/common/most/most_link.c:415` — `uds_len > sizeof m->req` → `MOST_CLOSED`
- `source/native/src/common/diag_link.c:343` — `if (!diag_running || n == 0 || n > 16) return -3;`
- (and the test fake truncates at 16: `tests/fake_dsi.c:139`, `tests/fake_dme.c:299`)

A `$2C` sub-`01` define costs 4 header bytes (`2C 01 F3xx`) plus 4 bytes per packed source
(`DID hi`, `DID lo`, position, size). So `4 + 4k <= 16` gives **k <= 3 DIDs per define call**
over the MOST tunnel. The nine DIDs the dump pass uses (`boost_deck_worker.c:951`) would need
three define calls, or a larger `REQ_MAX`. `FRAME_MAX` is 80 (`most_link.c:47`) so the frame
itself has room; `REQ_MAX` is the artificial limit, and raising it means re-checking
`diag_link.c:343` and both fakes.

The reply side is already wide enough: `MOST_INNER_MAX` is 512 (`most_link.h:26`), though
`most_request` defaults to a 64-byte cap (`REPLY_CAP_DEF`, `most_link.c:46`) and `read_did`
passes 64 on MOST (`boost_deck_worker.c:60`). A packed block read would need that raised at
the call site, not in the link.

Sketch of the work, smallest first:

1. A `define_block(link, ecu, dyn_did, {did, pos, size}[], k)` helper beside `read_did`
   (`boost_deck_worker.c:54`), issuing the `$2C 03` clear first and then
   `$2C 01`, following the ordering `bootmod3_suite_worker.c:185-186` already established
   for `0xF301` and the reason given at `:184`.
2. A `read_block` that issues `{0x22, 0xF3, xx}` with prefix `{0x62, 0xF3, xx}` and splits the
   payload by the sizes it asked for. `bd_decode_did` (`boost_deck_worker.c:39`) already
   decodes a single DID's payload, so the per-field decode is reusable as-is.
3. Choice of dynamic DID. `0xF301` is **already in use by the Bootmod3 worker**
   (`bootmod3_suite_worker.c:170-179`) and that worker clears before defining, so two
   processes sharing `0xF301` on ECU `0x12` would silently destroy each other's definition.
   Pick a different identifier in `$F300-$F3FF`.
4. Session and persistence are **unknown**. Nothing in the repo opens an extended session
   before `$2C` — `bootmod3_suite_worker.c` issues it on the default session, and the only
   `10 03` in the tree is in `engine_codes_worker.c:89` for a DTC clear. Whether a DME-side
   dynamic definition survives across requests, across a gateway reset, or needs
   `TesterPresent` is not answered here.
   > **INFERENCE:** since `bootmod3_suite_worker.c` defines and immediately reads inside one
   > function with no session setup and the code is shipped, `$2C` on `0x12` is at least
   > reachable without an extended session on this platform. **Confirmed by:** a define, then a
   > read ~30 s later with nothing in between, and seeing whether the second read still
   > answers. Important before relying on "define once, poll many".

### 4.3 The honest caveat on the premise

Packing N DIDs into one transaction reduces the number of arbitration attempts per refresh.
It does not raise the success rate *per attempt*. With DME reads at 0/200
(`RING_DECODES.md:90`), one packed transaction that is refused refreshes nothing, exactly as
nine refused transactions refresh nothing. Packing converts "a few tiles update" into "all
tiles update or none" — which is better when the rate is 1-in-5 and worse when it is 0-in-200,
because it removes the partial-success behaviour that `source/docs/A90.md:86-89` and the scan
rotation at `boost_deck_worker.c:1360` were built to exploit.

> **INFERENCE:** packing helps materially only once the per-attempt success rate is nonzero.
> **Confirmed by:** the per-DID read-rate measurement that `source/docs/A90.md:105-108` already
> lists as not yet done — "install the build and capture `--trace` with the dongle fitted, then
> count reads per DID". That measurement should precede the `$2C` work, not follow it.

---

## 5. Architecture, for reference

```
boost_deck_worker.c  read_did (:54)  one $22 per DID
      |              diag_link_request (diag_link.h:34)
      v
diag_link.c          most_request_link (:331)  lease, busy retries, quiet window
      |              most_request_wait (:352)
      v
most_link.c          build frame (:429)  most_tunnel_build -> 63 F0 31 01 0F0B <ecu> <len> <inner>
      |              send (:430)         dsi_send_fn(06, F0, 050, op=0)
      v
dsi_client.c         dsi_send_fn (:177)  tgt device from g_term_dev (:193, set at :325)
      |              read_message (:256) instance filter at :303
      v
DSYSMOSTServer  ->  MOST ring  ->  device 0x1002 (gateway, owns 06.F0/F2/FA)  ->  K-CAN  ->  DME 0x12
```

Reply path: `read_message` (`dsi_client.c:256`) → instance filter (`:303`) → `h_report`
(`most_link.c:257`) → outer refusal check (`:290-294`) → `most_tunnel_parse` (`:295`) →
`uds_check` (`:296`) → condition variable → `most_request_wait` returns.
