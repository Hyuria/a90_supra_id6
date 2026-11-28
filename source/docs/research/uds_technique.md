# Diagnostic request technique against the A90's gateway and DME

Research pass, 2026-11-27. Protocol layer only — head-unit APIs, the CAN bus and the
ID6/ID7 project landscape are other agents' scope.

Every claim carries a source: a URL for published material, a `file:line` for code. The
ISO 14229-1:2013(E) quotations are from the copy at
<https://raw.githubusercontent.com/Microrain-zh/uds_protocol/master/ISO_14229-1_2013.en.PDF.pdf>
(402 pp., text extracted with `pdftotext -layout`; line numbers below are into that
extraction and are given so the quotes can be re-found, not as a citable locator).

**The standard says what should happen; BMW's gateway does what it does.** Those are kept
apart throughout. Inferences are labelled `INFERENCE:`.

---

## 0. Verdicts

| Question | Verdict |
|---|---|
| Is `0x2A` worth implementing? | **No.** Three independent reasons, any one of which is sufficient (§1). The structural appeal — "succeed once, stream thereafter" — **does not survive contact with this transport**: a `0x2A` periodic response carries no service identifier and arrives unsolicited, and the MOST tunnel has no return path for a frame that is not a reply. |
| Is a session the missing piece? | **No, and this is settled** (§4). ISO explicitly allows `$22` in the default session; the default session explicitly needs no `TesterPresent`; and this car has answered `$22` with no `0x10`/`0x3E`/`0x27` ever sent. Adding a session would make things **worse**, not better. |
| What does `0x25` really mean here? | **The gateway forwarded the request and the DME did not answer in time.** It is not the gateway refusing, and it is not congestion at the gateway. ISO mandates this NRC *for gateways* specifically (§3.1). `0x21`, by contrast, is the gateway itself being busy — and ISO's own example for `0x21` is a two-client collision (§3.2). |
| Is `0x4300` a real identifier? | **Yes on B58 generally, but probably not on this car** (§5). It is named in BMW's own DME SGBD at address `0x12` and in OBDb's Z4 G29 set — but it is *absent* from OBDb's A90-specific set, while every DID that has answered on this car *is* present there. The 0/200 dataset is likely measuring an unsupported identifier, not contention. |

The single most consequential finding is in **§3.3**: the refusals you measured are on the
**outer** `RoutineControl`, not the inner `$22`. Changing the inner service byte cannot fix
a refusal that happens before the inner request is looked at.

---

## 1. UDS `0x2A` ReadDataByPeriodicIdentifier on BMW

### 1.1 What the standard defines

The service is real and well-specified. Request is `2A <transmissionMode> <PDID>…`:

- The periodic identifier is **one byte**, and is the low byte of a DID in a reserved
  range: "The periodicDataIdentifier represents the low byte of a dataIdentifier out of the
  dataIdentifier range reserved for this service (0xF2XX …), e.g. the periodicDataIdentifier
  0xE3 used in this service is the dataIdentifier 0xF2E3" (ISO 14229-1 §10.5.2, extraction
  line 8570). Annex C.1 reserves `0xF200 – 0xF2FF` as `periodicDataIdentifier` (line 21822).
- Transmission modes (Table C.10, lines 22348-22380): `0x01` sendAtSlowRate, `0x02`
  sendAtMediumRate, `0x03` sendAtFastRate, `0x04` stopSending. The actual rate for slow,
  medium and fast is **"vehicle manufacturer specific, and pre-defined in the server"** —
  the standard fixes no numbers.
- Setup is one transaction: "If the conditions are correct then the server shall transmit a
  positive response message, including only the service identifier. The server shall never
  transmit a negative response message once it has accepted the initial request message by
  responding positively" (line 8586). The positive response SID is `0x6A`.
- Supported NRCs are only `0x13`, `0x22`, `0x31` and `0x33` (Table 179, §10.5.4).

So the appeal you describe is a genuine property of the *standard*: one accepted request
buys an open-ended stream, and the server is then forbidden from refusing.

### 1.2 Does BMW implement it? No evidence, and substantial negative evidence

**Negative evidence 1 — BMW's own diagnostic data never uses it.** The SGBD corpus in this
repo is decoded from BMW's own ISTA `.prg` files and covers 84 ECUs and 9,457 ECU/DID
entries, including five DME variants. Every service byte BMW's own diagnostic jobs attach
to an identifier was histogrammed:

```
22: 8790    31: 487    2E: 233    2F: 64    2C: 3     ← and nothing else
```

Service `2A` appears **zero** times, and **zero** entries carry a DID in the `0xF2xx`
periodic range. Checked independently against the raw sources: `docs/sgbd/body_comfort.json`
holds 26,146 `SERVICE` field values across its ECUs, and their entire vocabulary is
`22`, `22;2C`, `22;2E`, `2E;22`, `22;2F`, `2F`, `31`. `docs/sgbd/dme.json` (1.23 MB,
the five DME variants) contains the literal string `2A` zero times and `periodic` zero
times. This is a strong negative because the test is well-posed: `0x2A` operates *on
identifiers*, so had BMW used it, it would appear in a DID table exactly as `22`, `2C`,
`2E` and `2F` do. The parsers' service vocabulary was not the limit — `docs/sgbd/catalogue_by_domain.json`
records that `27`, `11`, `14`, `85`, `3D` and `28` were all recognised candidates, and none
of those appear either.

**Negative evidence 2 — the most complete open BMW UDS definition set has no `0x2A` layer.**
Scapy's BMW contrib (Nils Weiss), 337 KB of BMW-specific UDS definitions, imports and
extends exactly these service layers:

> `from scapy.contrib.automotive.uds import UDS, UDS_RDBI, UDS_DSC, UDS_IOCBI, UDS_RC, UDS_RD, UDS_RSDBI, UDS_RDBIPR`

— [`scapy/contrib/automotive/bmw/definitions.py:15-16`](https://github.com/secdev/scapy/blob/master/scapy/contrib/automotive/bmw/definitions.py).
That is `0x22`, `0x10`, `0x2F`, `0x31`, `0x34`, `0x24` and the `$22` positive response.
`UDS_RDBPI` — scapy's `0x2A` class, defined at
[`scapy/contrib/automotive/uds.py:854-872`](https://github.com/secdev/scapy/blob/master/scapy/contrib/automotive/uds.py)
— is **not imported**, and the file defines **no** BMW `periodicDataIdentifiers`, although
it defines thousands of BMW `dataIdentifiers`, BMW `routineControlIdentifiers` and BMW
session types. Note for precision: `UDS_RDBIPR` in that import list is *ReadDataByIdentifier
Positive Response*, not anything periodic.

**Negative evidence 3 — the open BMW databases treat `0x2A` as a standards footnote, not an
observation.** `gediz/bmw-unified-db` aggregates BMW diagnostic data for 2,466 ECUs. Its
`0x2A` content is explicitly a reference layer, not BMW data: the file's own header says it
adds "the documented ISO 14229-1 DID *range* categories" and the row is
`[0xF200, 0xF2FF, "PeriodicDataIdentifier", "Periodic data identifier (ReadDataByPeriodicIdentifier 0x2A)"]`
— [`parsers/ext_uds_did.mjs:7,125`](https://github.com/gediz/bmw-unified-db/blob/main/parsers/ext_uds_did.mjs),
sourced as "ISO 14229-1 service id". Its SGBD parser *can* recognise `2A`
([`parsers/sgbd.mjs:53,60`](https://github.com/gediz/bmw-unified-db/blob/main/parsers/sgbd.mjs)
lists it in `UDS_SID_NAMES`), which makes the absence of `2A` rows in BMW's actual SGBD data
meaningful rather than a parser blind spot.

**The one piece of positive evidence, and its limits.** BMW does have a *concept* of
periodic transmission, as a proprietary diagnostic session type:

> `UDS_DSC.diagnosticSessionTypes[0x82] = "periodicTransmissions"`

— [`scapy/contrib/automotive/bmw/definitions.py:4600`](https://github.com/secdev/scapy/blob/master/scapy/contrib/automotive/bmw/definitions.py).
It sits in a block of BMW modes `0x81`–`0x89` (`0x81` =
`defaultMode-StandardDiagnosticMode-OBDIIMode`, `0x85` = `ECUProgrammingMode`, `0x88` =
`ECUVariantCodingMode`, `0x89` = `BMW_ECUsafetyMode`, lines 4599-4607).

> **Generation caveat, and it is a serious one:** the `0x8x` session numbering and the
> naming style of that block are characteristic of BMW's KWP2000-era diagnostic-mode
> documentation, not of G-platform UDS. ISO reserves `0x40`–`0x5F` for vehicle-manufacturer
> session types in current UDS. Nothing in scapy dates these, and I found nothing tying
> session `0x82` to a B58 DME or any F/G-series ECU. Treat it as evidence that BMW once
> specified a periodic-transmission mode, **not** as evidence that a 2020 MG1 DME accepts
> `10 82` followed by `2A`.

**Has anyone used it on a BMW?** I found nothing. No forum post, no repository, no tool
trace. Searched: GitHub code search for `readDataByPeriodicIdentifier BMW` (11 results, all
either standards-reference files or unrelated), `0x2A periodic BMW DME` (304 results, none
BMW-diagnostic), `bmw ediabas service 2A periodic`, and web searches for BMW `0x2A` support
and for `0x2A` real-world implementation. The project's own thread records the same gap:
nobody has tested it ([iDriveDeck issue #130](https://github.com/inotbarnacle/iDriveDeck/issues/130)).

**Plainly: no evidence BMW supports `0x2A` on any platform, and none at all on B58.**

### 1.3 The decisive objection: this tunnel cannot carry a periodic response

Even granting a DME that accepts `0x2A`, the technique cannot work over the MOST tunnel,
for a reason that has nothing to do with success rates.

A `0x2A` periodic response is **not a reply and carries no service byte**. ISO is explicit
twice:

> "The separate periodic data response messages … shall include the periodicDataIdentifier
> and the data of the periodicDataIdentifier, **but not the positive response service
> identifier**." (§10.5.2, line 8594)

> "All positive response messages have SI bit 6 = 1, **except periodic data response
> messages** of the ReadDataByPeriodicIdentifier (0x2A) service." (line 1451)

> "For the transmission of periodic data response messages … **no A_PCI is present** in the
> application layer protocol data unit." (line 1411)

Now the tunnel. It is strictly request/response — a Set on FktID `0x050` answered by a
Status report — and the reply path validates on two gates that a periodic frame fails:

- `source/native/src/common/most/most_proto.c:17-28` — `most_tunnel_parse` requires the
  outer `71 01` RoutineControl positive response and a matching routine identifier. A
  periodic frame is not a `RoutineControl` response.
- `source/native/src/common/most/most_link.c:129-144` — `uds_check` matches `resp[0]` against
  `req[0] + 0x40` and echo-matches the DID. A periodic frame has no service byte to match.
- `source/native/src/common/most/most_link.c:289` — a report is dropped unless
  `m->waiting` is set, i.e. unless a request is outstanding. Unsolicited frames have no
  claimant.

And there is no push channel to rebuild it on: `source/docs/A90.md` records "**There is no
passive push**" — `--listen` returned zero reports in 10 s across ten FBlocks — and the
notification function `0x001` is Set-only with an unknown payload. The gateway would also
have to volunteer unsolicited DME frames into FBlock `0x06` reports; nothing suggests it does.

> **INFERENCE (strong):** the structural appeal of `0x2A` is real in the abstract and void
> here. A stream you cannot receive is worth nothing, and establishing it would cost a
> non-default session that §3 shows is the one thing most likely to be torn down.

### 1.4 If you want to test it anyway, the cheapest decisive probe

`source/docs/A90.md:45-46` states plainly that "Periodic reads via `2A` were **not
attempted**" on this car, so there is no on-car datum either way. `--mfn` already sends an
arbitrary tunnel frame with no code change
(`source/native/src/workers/boost_deck_worker.c:222-256`). A `2A 01 00` inner request to
ECU `0x12` costs one frame. A `7F 2A 11` (serviceNotSupported) or `7F 2A 31` settles it in
one attempt, and `7F 31 xx` tells you only that you hit contention again. Do this before
writing anything. Expect `0x11` or `0x31`.

---

## 2. Mode 01 versus `$22` through the gateway

### 2.1 Neither needs special treatment, and the gateway does not key on the service byte

Does the gateway route legislated emissions requests differently? **At the addressing
layer, yes — but not in a way your tunnel can exploit.** ISO's multi-client annex is
unambiguous that priority attaches to the *client's address*, not to the service requested:

> "A unique Address Information must be assigned to each communication participant to allow
> the detection of different clients, which then can be used to limit the functionality or to
> assign priorities." (ISO 14229-1 Annex J.2, line 24370)

> "The OBD scan (tool) test equipment client address has either the highest priority or an
> exclusive protocol resource is assigned to this address ensuring that the legislative
> requirements can be fulfilled." (Annex J.5.2)

Your tunnel requests reach the DME carrying the head unit's diagnostic source address
`0x63` (`MOST_DIAG_SRC 0x63`, `source/native/src/common/most/most_link.c:43`, written to
`out[0]` at `most_proto.c:8`) — not the OBD scan tool's address.

> **INFERENCE (moderate-to-strong):** putting `01 0C` in the payload does not make you the
> OBD client. Priority is assigned by address information, so a mode 01 request from
> address `0x63` is still an on-board client's request and still gets the on-board client's
> priority. This is the main reason to doubt the mode 01 lead.

### 2.2 The mechanism that could still make mode 01 win

> **INFERENCE (weak, but it is the only live mechanism):** many ECU implementations serve
> the OBD services (`0x01`–`0x0A`) from a separate handler with its own buffer and its own
> always-available path, distinct from the UDS diagnostic handler, precisely so that
> legislated access cannot be starved by manufacturer diagnostics. If the B58 DME is built
> that way, `01 0C` could be answered while `$22` is queued behind the dongle's traffic.
> I found no BMW-specific documentation either way. **Confirm by:** the one-variable test in
> §6.1.

A BMW-flavoured hint in the same direction, no more than a hint: BMW's own session table
names mode `0x81` `defaultMode-StandardDiagnosticMode-OBDIIMode`
([`bmw/definitions.py:4599`](https://github.com/secdev/scapy/blob/master/scapy/contrib/automotive/bmw/definitions.py)),
which at least shows BMW modelled OBD-II as a distinct mode co-resident with its default
mode. Same generation caveat as §1.2.

### 2.3 Evidence already on the table, and it is against the lead

Two things temper the brief's framing of mode 01 as untested:

1. **It is partly tested and did not help.** [iDriveDeck issue #130](https://github.com/inotbarnacle/iDriveDeck/issues/130)
   records that mode 01 PIDs via `--extended` gave no improvement, on the reasoning that
   they traverse the same tunnel and the same gateway and differ only in the service byte.
   The issue does not show mode 01 succeeding where `$22` fails. That is not a rigorous
   one-variable result, but it is not nothing.
2. **Mode 01 to the DME is already shipping, so "it works" is not news.** `source/docs/SIGNALS.md:15`
   documents ShiftDeck RPM as DME `12` / OBD `01 0C`, and four workers use it:
   `shift_deck_worker.c:82`, `xdrive_control_worker.c:74`, `parked_check.c:35`,
   `mhd_maps_worker.c:75`. The link layer already supports it —
   `most_link.c:139` echo-matches one byte for `req[0] == 0x01`. What is **not** established
   anywhere is whether any of those succeed *with the dongle fitted*, which is the only
   question that matters.

### 2.4 `0x6F1` versus OBD-II addressing

- **BMW `0x6F1`** is CAN-level extended 11-bit addressing: the tester sends on ID `0x6F1`
  with the **target module in the first data byte** and `0xF1` encoding the tester; replies
  come back on `0x600 + <sender module>`, so the DME at `0x12` answers on `0x612`
  ([projectgus, BMW F-series gear selector](https://www.projectgus.com/2022/06/bmw-f-series-gear-selector-part-two-breakthrough/)).
  The article notes this differs from generic UDS, where a reply uses the request ID plus 8.
  `0xDF` is the BMW broadcast target.
- **OBD-II** uses functional `0x7DF` with physical `0x7E0`/`0x7E8`.
- **Over HSFZ/ENET** the addressing is one byte each way, tester source defaulting to `0xF4`,
  gateway `0x10`, engine `0x12` ([quantexlab HSFZ](https://quantexlab.com/en/develop/elm327_hsfz.html)).
  That page also states "Only one ECU is supported at a time" for its own client.

**For your tunnel, this distinction is moot.** You never emit a CAN identifier. The target
ECU is a payload byte — `out[6] = ecu` at `source/native/src/common/most/most_proto.c:11` —
and the gateway performs the addressing. So you cannot choose to be `0x7DF` rather than
`0x6F1`; you are neither.

**Where it is not moot:** the dongle *is* at `0x7DF`, which makes it the legislated OBD
client that Annex J.5.2 says gets priority or an exclusive resource. That is the asymmetry
that explains your measurements, and it is an addressing asymmetry, not a service-byte one.

ISO even flags the failure mode of mixing the two: under the pseudo-parallel concept, a
listed Con is "OBD II: if the physical OBD CAN IDs are used for UDS concept is not working"
(Table J.2).

### 2.5 Which missing signals are standard mode 01 PIDs

Formulas from [Wikipedia, OBD-II PIDs](https://en.wikipedia.org/wiki/OBD-II_PIDs) (service 01).
The "already decoded" column refers to `bd_decode` in
`source/native/src/common/gauge_core.c:58-94`, which **already implements the correct
formula** for nine of these.

| Missing signal | Standard mode 01 PID | Formula | Already decoded in `gauge_core.c`? |
|---|---|---|---|
| Intake air temperature | `0x0F` | `A − 40` °C | **yes**, `:76-78` |
| MAP / boost | `0x0B` | `A` kPa | **yes**, `:79-81` |
| Lambda | `0x44` | `(2/65536)·(256A+B)` | **yes**, `:69-75` (`x /= 32768`) |
| Fuel trims (ST/LT, b1/b2) | `0x06`–`0x09` | `(100/128)·A − 100` % | **yes**, `:63-65` |
| Ignition timing | `0x0E` | `A/2 − 64` ° BTDC | **yes**, `:66-68` |
| Catalyst temperature | `0x3C` | `(256A+B)/10 − 40` °C | **yes**, `:69-74` |
| Barometric pressure | `0x33` | `A` kPa | **yes**, `:80-82` |
| MAF | `0x10` | `(256A+B)/100` g/s | **yes**, `:82-86` |
| Rail pressure | `0x23` | `10·(256A+B)` kPa | **yes**, `:82-86` (×0.1 ⇒ bar) |
| Ethanol % | `0x52` | `(100/255)·A` % | **no** — falls to `default: return 0` at `:93`. One-line add. |
| **Oil pressure** | — | no standard PID | n/a — `$22` only |
| **Gearbox / ATF temperature** | — | no standard PID | n/a — `$22` only |

So ten of twelve are reachable by mode 01 and nine already decode correctly. Only oil
pressure and ATF temperature are BMW-proprietary-only. (Engine oil *temperature* does have
`0x5C`, decoded at `:87-89`, but oil *pressure* does not.)

---

## 3. Gateway arbitration and multi-tester lockout

### 3.1 `0x25` noResponseFromSubnetComponent — what it means in a gateway

The generic UDS definition *is* the gateway definition; ISO mandates the NRC for gateways
specifically:

> "0x25 noResponseFromSubnetComponent — This NRC indicates that the server has received the
> request but the requested action could not be performed by the server as a subnet
> component which is necessary to supply the requested information did not respond within
> the specified time.
>
> The noResponseFromSubnetComponent negative response **shall be implemented by gateways**
> in electronic systems which contain electronic subnet components and which do not directly
> respond to the client's request. The gateway may receive the request for the subnet
> component and then request the necessary information from the subnet component. **If the
> subnet component fails to respond**, the server shall use this negative response to inform
> the client about the failure of the subnet component." (ISO 14229-1 Annex A.1, lines 21054-21065)

**Therefore `0x25` from the ZGW means: the gateway accepted your request, forwarded it to
ECU `0x12`, and the DME did not answer within the gateway's timeout.** It is not the gateway
refusing you, and it is not the gateway being congested. The comment in issue #130 — "the
gateway forwarded your request and the target stayed silent" — is correct and is now
backed by the normative text.

I found no BMW-specific redefinition of `0x25`, and no BMW source that narrows it. The ISO
meaning is the only documented one.

Two consequences, and they point in opposite directions:

- `0x25` is the **one** NRC where the inner service byte could matter, because the request
  did reach the DME. This is the entire remaining hope for the mode 01 lead (§2.2).
- `0x25` is also exactly what an **unsupported identifier** would *not* produce — an
  unsupported DID yields `7F 22 31` requestOutOfRange from the DME, not silence. Keep that
  in mind against §5.

### 3.2 `0x21` busyRepeatRequest from a gateway — and ISO naming your exact scenario

> "0x21 busyRepeatRequest — This NRC indicates that the server is temporarily too busy to
> perform the requested operation. In this circumstance the client shall perform repetition
> of the 'identical request message' or 'another request message'. The repetition of the
> request shall be delayed by a time specified in the respective implementation documents.
>
> **EXAMPLE  In a multi-client environment the diagnostic request of one client might be
> blocked temporarily by a NRC 0x21 while a different client finishes a diagnostic task.**"
> (ISO 14229-1 Annex A.1, lines 21009-21016)

The standard's own illustrative example for `0x21` is a two-tester collision. Coming from a
gateway rather than an ECU, `0x21` means the *gateway's* routing resource is occupied — your
request was not forwarded at all.

And `0x78` (lines 21176-21186) means the request was received and is valid but the server
"is not yet ready to receive another request", and may be repeated until the final response
arrives. On the outer routine it means the gateway is still working on the forward.

### 3.3 Which layer refused — the finding that reframes the whole question

Your NRCs are on the **outer** `RoutineControl`, not the inner `$22`:

```
source/native/src/common/most/most_link.c:290-294
    if (n >= 5 && p[2] == 0x7F && p[3] == 0x31 && p[4] == 0x78) { m->pending_seen = 1; … }
    if (n >= 4 && p[2] == 0x7F && p[3] == 0x31) { m->route_nrc = … ; m->route_refused = 1; … }
```

`7F 31 xx` is the gateway refusing the tunnel-entry routine `0x0F0B` itself. Inner `$22`
NRCs take a different path entirely (`uds_check`, `most_link.c:133-136`). This is already
recorded on-car: `source/docs/A90.md:80` notes "the full log held 121 `7F 31 xx` tunnel-level
rejections. The collector only prints `NRC` for inner `7F 22 xx`".

> **INFERENCE (strong, and it is the load-bearing conclusion of this document):** for every
> refusal that arrives as `7F 31 21`, the inner bytes were never interpreted. No choice of
> inner service — `$22`, mode 01, `$2A`, `$2C` — can change the outcome, because the DME
> never saw the request. Only the `7F 31 25` subset involves the DME at all. **Before
> designing anything, split your counters by `route_nrc`.** The ratio of `0x21` to `0x25` in
> your 200 failures decides which half of this document is relevant, and `route_nrc` is
> already captured at `most_link.c:292` — this is a logging change, not an experiment.

### 3.4 Does the ZGW permit two requesters? ISO describes your topology by name

ISO 14229-1 Annex J, "Recommended implementation for multiple client environments", exists
for precisely this case. Its opening example is yours almost word for word:

> "An example for such a scenario would be an internal data logger which is connected to a
> server in parallel to a OBD scan tool externally connected to the diagnostic connector."
> (Annex J.1, line 24358)

> "Either the overall vehicle design accounts for this parallel handling of client requests
> (e.g. **gateway arbiter mechanism**) or the individual servers have to implement new
> strategies to assign the available resources to different clients. In the server either
> the protocol implementation or **the available resources are unique and can only be
> accessed by one client at a time**." (Annex J.1)

Table J.1 classifies the combinations. Rows are "additional test equipment", columns are
"test equipment in use". Your case is row *On-board client 1* × column *OBD scan (tool) test
equipment* = **UC 3, marked `T`**, and the legend defines:

> "**T**: Test equipment in use has higher priority than additional test tool"

The permanently-fitted dongle is the "test equipment in use"; your plugin is the
"additional" one. **The standard's recommendation is that you lose.** A tool counts as "in
use" from the server's perspective "if a request is currently processed or a non-default
session is active".

Table J.2 then lists, as a Con of the priority concept for UC 1/UC 3:

> "client (on-board test equipment) request can only processed when OBD request is not
> currently processed"
>
> "**If permanently connected it depends on the request frequency whether the onboard client
> is still able to collect data on-board or not.**"

That is a verbatim description of your situation, in the standard, as a known and accepted
design consequence. And as a Pro of the pseudo-parallel alternative: "all clients will be
informed by the server (**worst case NRC 0x21**, usually positive response)" — with the Con
"non-OBD request might be rejected or **not even responded to**".

**Is there a documented tester slot?** Yes, in substance. Annex J.5.1 defines a "protocol"
as a parameter set bound to an Address Information, and J.5.2: "A protocol can either have
exclusive protocol resources or multiple protocols can share one protocol resource." The
`0x21`/ignore decision is a flowchart (Figure J.2, lines 24606-24700):

```
New request → is another protocol requested than currently in progress?
   → is an additional protocol resource available for parallel service execution?
       NO → is NRC 0x21 handling supported?   YES → send NRC 0x21
                                              NO  → ignore new request
       YES → assign additional protocol resource → … → process
```

> **INFERENCE (strong):** this flowchart generates your two NRCs from one cause. The "send
> NRC 0x21" branch is your `7F 31 21`. The "ignore new request" branch produces silence at
> the DME — which a gateway, by §3.1, is *required* to report upward as `0x25`. One
> resource-exhaustion mechanism, two different NRCs depending on which element ran out.

**BMW-specific confirmation of the arbitration?** I found none. No BMW document, forum
thread or tool source states the ZGW's concurrent-requester limit, its arbitration rule, or
a tester-slot count. Searched BMW gateway multi-tester behaviour, ISTA-plus-second-tool
conflicts and ZGW routing; the one promising thread
([diag.net](https://diag.net/msg/m4g9p5vyl8vizelmm40c0wv9v4)) turned out to be about one
tool failing where another works on an E38, not about two testers at once. **Saying so
plainly: BMW's actual arbitration rule is undocumented in public sources. Annex J tells you
what BMW was recommended to do, not what the ZGW does.**

### 3.5 How people work around it

Nothing in the literature offers a protocol-level workaround, which is consistent with
§3.3: you cannot out-argue a resource you are not allocated. What the evidence supports:

1. **Remove the competing requester.** Already confirmed on this car — `source/docs/zestek/FINDINGS.md`
   §9 records, confirmed 2026-11-25, that detaching the steering-wheel hub kills the
   dongle's radio peer, the dongle enters standby after `DISCONNECT_REBOOT_DELAY = 1500 ms`,
   its car-side read loop halts, and DME-sourced values then appear. That is a demonstrated
   causal chain with a reproducible off switch, and it is the only lever: the dongle's poll
   rate is fixed in firmware with no host-to-dongle downlink
   (`source/docs/zestek/polling.md` §5).
2. **Use a channel that does not cross the gateway.** CDS in-process and the MOST ring are
   both dongle-immune (`source/docs/ring/RING_DECODES.md:90` channel table: CDS working,
   ring working, tunnel→DME 0/200). Out of scope here, but it is where the signal actually is.
3. **Do not hold a non-default session.** See §4.3 — under Annex J this actively invites
   being killed, and ISO instructs clients to return to the default session when done.

---

## 4. Session, keepalive and security access — settled, and against adding one

### 4.1 `$22` does not need a non-default session

ISO 14229-1 Table 23, "Services allowed during default and non-default diagnostic session"
(lines 2880-2920):

| Service | defaultSession | non-defaultSession |
|---|---|---|
| `ReadDataByIdentifier – 0x22` | **x** (footnote b) | x |
| `DynamicallyDefineDataIdentifier – 0x2C` | **x** (footnote d) | x |
| `RoutineControl – 0x31` | **x** (footnote e) | x |
| `ReadDataByPeriodicIdentifier – 0x2A` | **not applicable** | x |
| `SecurityAccess – 0x27` | not applicable | x |

Footnotes:

> "b  **Secured** dataIdentifiers require a SecurityAccess service and therefore a
> non-default diagnostic session."
>
> "d  A dataIdentifier can be defined dynamically in the default and non-default diagnostic
> session."

So `$22` is a default-session service, and only *secured* DIDs need more. Live engine
measurements are not secured DIDs — nothing in the SGBD corpus marks the DME measurement
block as secured, and `docs/sgbd/catalogue_by_did.json` records `uds_services: ["22"]` with
`uds_service_write_risk: false` for the DME rows.

And no keepalive is needed. Table 25, on `defaultSession`:

> "This diagnostic session enables the default diagnostic session in the server(s) and does
> not support any diagnostic application timeout handling provisions (**e.g. no TesterPresent
> service is necessary to keep the session active**)."

Note also that `0x2A` is the **only** read service in that table marked "not applicable" in
the default session — a second, independent strike against §1.

### 4.2 The empirical settlement on this car

The repo sends no session control, no `TesterPresent` and no `SecurityAccess` before reads,
and reads nevertheless succeed:

- `source/docs/ring/tunnel_instances.md` §4.2 item 4: "Nothing in the repo opens an extended
  session before `$2C` … the only `10 03` in the tree is in `engine_codes_worker.c:89` for a
  DTC clear."
- `$22 F190` (VIN) on ECU `0x12` succeeded 5/5, and `$22 4201` / `$22 4205` have both
  returned values on the car (`source/docs/A90.md:84`), all with no session setup.
- `source/docs/zestek/FINDINGS.md` §9: with the hub detached, DME-sourced values appear —
  again with no session setup.
- `$2C` sub-function `02` on the DME is *coded* for the default session with no session setup
  (`source/native/src/workers/bootmod3_suite_worker.c:170-179`). **Correction, added on review:
  this is not evidence that it works** — `source/docs/A90.md:45-46` records that this gateway
  refuses `$2C` and `$23` outright. It still shows the author expected no session to be needed,
  but the refusal has a different cause (see §9.4).

**If a session were required, `F190` and `4205` would have failed too. They did not.
A session is not the missing piece, and it cannot explain anything you have seen.**

### 4.3 Adding a session would make it worse

Two independent reasons from Annex J:

> "**NOTE 2:** As defined in this part of ISO 14229 there is only **one diagnostic session
> state and one security level state active at a time in one specific ECU and shared over
> all active protocols**." (Annex J.5.1)

So a non-default session you open in the DME is shared with the dongle's protocol — you
would be changing the state the legislated client operates in. The flowchart's response is
explicit: if the server is in a non-default session and a higher-priority request arrives,
it shall "**Stop active non-default diagnostic session, switch to default session**"
(Figure J.2). Table J.2 adds the client-side rule: "client shall always request default
session when done with data retrieval".

> **INFERENCE (strong):** any design that depends on holding a non-default session — `0x2A`
> above all — is building on state that the higher-priority OBD client is entitled to
> demolish at any moment, and at a frequency set by the dongle's fixed firmware poll rate.
> Combined with §1.3 this is why `0x2A` is not worth implementing even if the DME supports it.

### 4.4 What established tools do before reading live values

Honest answer: **I could not establish this from primary sources for any of them.**

- **ISTA / E-SYS**: closed, and I found no trace showing their pre-read sequence. ISTA's
  SGBD jobs for live data are `STATUS_LESEN` / `STATUS_BLOCK_LESEN` with `SERVICE` = `22`
  or `2C` only (`source/docs/sgbd/headunit_cluster.md:89-93`, `:751-754`), which tells you
  the read service but not what precedes it. **INFERENCE (weak):** since the SGBD job
  definitions themselves carry no `10` service on measurement rows, and the SGBD service
  vocabulary across 26,146 entries contains no `10`, the read jobs do not themselves open a
  session. Whether EDIABAS does so out of band is not visible in the SGBD data.
- **MHD / bootmod3**: closed. The project's own integration shows `$2C 02` and `$2F 01`
  usage on the DME without session setup (`bootmod3_suite_worker.c:170-186`,
  `most_link.c:128` on MHD's three-byte `2F 01 <slot>`), which is suggestive but is this
  repo's reimplementation, not the vendors' traffic.
- **BimmerLink**: closed, no trace found.
- **Open tools**: OBDb's signalsets — community-verified, consumed by generic readers —
  contain *only* the read commands and no session or keepalive entries at all: 51/51
  commands in the GR Supra set and 118/118 in the Z4 set are bare `22`/`21` reads
  (§5.2). **INFERENCE (moderate):** these are read on real cars by apps that send nothing
  else, which is consistent with no session being needed for `$22` on this platform.
- The **dongle** sends none either, independently established twice by static analysis:
  `source/docs/zestek/firmware_timing.md:87,383-390` (no `0x10`, no `0x3E` anywhere in the
  image) and `firmware_timing_v1.22_diff.md:49` (still none in v1.22).

---

## 5. DID validity: is `0x4300` real?

### 5.1 Yes on B58 — two independent sources, with a scaling conflict

**Source 1, BMW's own SGBD.** `docs/sgbd/catalogue_by_did.json`, key `dme8ff_r|0x4300`,
`ecu_address: "0x12"` — the exact ECU you addressed:

```
description_de: "Motor-Temperatur"   unit: degC   datatype: "signed int"
mul 0.1, div 1.0, add -273.14        uds_services: ["22"]   write_risk: false
```

Present in both `dme8ff_l` and `dme8ff_r`, the B58-generation `MDG1 DME8.x` variants
(`docs/sgbd/dme.md` §1). `docs/sgbd/dme.md` also records the value 86.35 °C observed at warm
idle landing exactly on that `0.1 K` grid (raw 3595 → 86.36).

**Source 2, OBDb's BMW Z4 (G29) — the Supra's platform sibling, same B58:**

```json
{"22":"4300"} rax=612  Z4_ET_8  "Engine temperature"
{"len":8,"max":143.25,"min":-48,"mul":3,"div":4,"add":-48,"unit":"celsius"}
```

— [`OBDb/BMW-Z4/signalsets/v3/default.json`](https://github.com/OBDb/BMW-Z4/blob/main/signalsets/v3/default.json),
read at `rax 612` = `0x600 + 0x12`, i.e. the DME over `0x6F1` addressing.

**So `0x4300` is a genuine B58/G-platform DME identifier addressed by `$22` at `0x12`. Your
test identifier was not nonsense.** (A third source has been proposed for it; §9.1 shows that
one is not independent.)

**But the two sources disagree on how to decode it**, which matters if you ever get a reply:

| Source | Width | Scaling | Full-scale |
|---|---|---|---|
| BMW SGBD `dme8ff_r` | 16-bit signed | `raw × 0.1 − 273.14` | −273.1 … +3003 °C |
| OBDb Z4 G29 | 8-bit | `raw × 0.75 − 48` | −48 … +143.25 °C |

These are not reconcilable by unit choice; they disagree on the response *length*. The same
divergence appears on `0x4402` (SGBD: `unsigned int`, `×0.75 −48`; OBDb Z4: `bix 8, len 8,
÷2`). **Depends on ECU generation and DME software level** — `docs/sgbd/dme.md` names its
proxy as `MDG1 DME8.x` "Programmstand ab I-330" and warns the A90's own DME is absent from
ISTA entirely, so individual DIDs "may differ on the Toyota calibration". Measure the reply
length before applying either formula.

### 5.2 But probably not on *this* car — and this likely invalidates the 0/200 dataset

OBDb maintains an **A90-specific** signalset, built from GR Supras rather than BMWs:
[`OBDb/Toyota-GR-Supra/signalsets/v3/default.json`](https://github.com/OBDb/Toyota-GR-Supra/blob/main/signalsets/v3/default.json),
51 commands, all `hdr 6F1`, all service `22`, 26 of them on `rax 612` (the DME at `0x12`).

**`0x4300` is not in it.** Nor is `0x4402`, `0x411E` or any other coolant-temperature
identifier. But `0x4201`, `0x4205`, `0x580F`, `0x4408`, `0x5822`, `0x56D7`, `0x586F`,
`0x5889`, `0x582F`, `0x4A2D` and twenty more *are*.

Cross that against what has answered on your car:

| Identifier | In A90-specific OBDb set? | Observed on car |
|---|---|---|
| `F190` | n/a (standard ID) | 5/5 success |
| `4201` | **yes** | returned values (`A90.md:84`) |
| `4205` | **yes** | returned values (`A90.md:84`) |
| `4300` | **no** | 0/200, never answered in any test |

> **INFERENCE (strong):** `0x4300` is most likely **unsupported on the A90's Toyota-calibrated
> DME**, and the 0/200 figure is measuring that, not contention. Every identifier verified for
> this specific car has answered; the one identifier absent from the car-specific list has
> never answered, across 200 attempts, under the same conditions.
>
> **The counter-argument, and it is a real one:** an unsupported DID should return
> `7F 22 31` requestOutOfRange from the DME, not produce `7F 31 21`/`7F 31 25` at the
> gateway. If your 200 failures are genuinely all outer-routine NRCs, they cannot be
> explained by identifier validity. This is the second reason §3.3's counter split is the
> first thing to do: it discriminates between "unsupported DID" and "never got there".
>
> **Confirm by:** re-run the 200-read test with `22 4205` — a DID verified for this exact
> car, already used by the gauges (`boost_deck_worker.c:951`) and already the payload in the
> frame test at `tests/test_most.c:571`. One variable changed. If `4205` succeeds where
> `4300` failed under identical dongle conditions, much of the existing failure data does
> indeed mean nothing.

### 5.3 Is there a published B58/G-platform DID list with verified live data?

Yes — three, in descending order of relevance to this car:

1. **[OBDb/Toyota-GR-Supra](https://github.com/OBDb/Toyota-GR-Supra)** — the A90 itself,
   51 commands, community-verified, CC-BY-SA. **This is the best list that exists for your
   car and it covers almost every missing signal.** Table in §5.4.
2. **[OBDb/BMW-Z4](https://github.com/OBDb/BMW-Z4)** — G29, same B58, 118 commands, 40 on the
   DME. Supersets the Supra list (adds ethanol, coolant, EGT, low-side fuel pressure).
3. **[gediz/bmw-unified-db](https://github.com/gediz/bmw-unified-db)** — 2,466 BMW ECUs in
   one SQLite, from BMW's own diagnostic data: "every diagnostic job, argument, and result
   per ECU, with the UDS service bytes", plus INPA measurements. Reference data, German,
   not A90-specific.

Also noted, with a correction: `ohgeeceee/beemuu`'s
[`research/bmw_diag_dim04_uds_dids.md`](https://github.com/ohgeeceee/beemuu/blob/main/research/bmw_diag_dim04_uds_dids.md)
is an OBDb-sourced B58 DID writeup that independently records `0x400B` lambda, `0x4015` IAT,
`0x40CB` ethanol and `0x411E` coolant on target `0x12`, and states that `22 4300` and
`22 4402` were "not found in fetched OBDb repos" — consistent with §5.2. **But it labels
service `0x21` as "ReadDataByPeriodicIdentifier" at its lines 400-429, which is wrong:**
`0x21` is KWP2000 `readDataByLocalIdentifier`; `0x2A` is ReadDataByPeriodicIdentifier. Do
not let that conflation propagate — the `21 XX` commands in the Z4 set (§5.5) are local-ID
reads, not periodic subscriptions.

### 5.4 Verified `$22` identifiers for every missing signal

From the two OBDb sets. "A90" = present in the GR Supra set; "Z4" = Z4 G29 only (same B58 —
**verify on the car before trusting**).

| Missing signal | ECU | DID | Source | OBDb decode |
|---|---|---|---|---|
| Intake air temperature | `0x12` | `580F` | **A90** + Z4 | `len 8, ×0.75, −48` °C |
| MAP (manifold) | `0x12` | `4A2D` | **A90** + Z4 | `len 16, ÷128` kPa |
| Boost (pre-throttle) | `0x12` | `4205` | **A90** + Z4 | `len 16, ÷128` kPa |
| Boost set point | `0x12` | `4AB0` | **A90** + Z4 | `len 16, ÷256` kPa |
| Lambda | `0x12` | `5889` | **A90** + Z4 | `len 16, ×16/65535` |
| Lambda 2 | `0x12` | `582C` | **A90** + Z4 | `len 16, ÷4096` |
| Oil pressure | `0x12` | `586F` | **A90** + Z4 | `len 16, ÷1000` bar |
| Rail pressure | `0x12` | `56D7` | **A90** + Z4 | `len 16, ÷50` bar |
| Low-side fuel pressure | `0x12` | `58F3` | Z4 | `len 16, ÷1000` bar |
| Gearbox / ATF temperature | **`0x18`** | `DA12` | **A90** + Z4 | (EGS, not the DME) — **but see §9.5: the MOST tunnel will not carry the EGS** |
| Ethanol % | `0x12` | `40CB` | Z4 | `bix 104, len 8, ÷2` % |
| Ignition timing, cyl 1-4 | `0x12` | `4A49`/`4A`/`4C`/`4D` | **A90** + Z4 | `len 16, ÷10, signed` ° |
| Ignition angle | `0x12` | `59FA` | **A90** + Z4 | `len 8, ×0.75, signed` ° |
| Catalyst temperature | `0x12` | `582F` | **A90** + Z4 | `len 16, ÷10, −273.15` °C |
| EGT (calculated) | `0x12` | `4C5B` | Z4 | `bix 16, len 16, ÷10` °C |
| Barometric pressure | `0x12` | `4201` | **A90** + Z4 | `len 16, ÷256` kPa |
| MAF | — | — | **not present in either set** | use mode 01 PID `0x10` |
| Fuel trims | — | — | **not present in either set** | use mode 01 PIDs `0x06`-`0x09` |

Two corrections this table forces on existing notes:

- **Gearbox temperature is on the EGS at `0x18`, DID `DA12`** — not on the DME. This
  independently confirms the retraction recorded in issue #130 of the earlier claim that
  DME `0x4650` is gearbox temperature. (`0x4650` is `Getriebetemperatur` in BMW's *driveline*
  SGBD at `docs/sgbd/driveline.md:301`, which is a different ECU — exactly the keying error
  that `catalogue_by_domain.json`'s own warning names: "do not key scaling by DID alone".)
- **`0x586F` is oil pressure, not oil temperature** — OBDb labels it `EOP`/"Engine oil
  pressure" on both cars, matching the four-SGBD finding in `docs/sgbd/dme.md` §3
  (`Oeldruck`). Oil temperature is `0x4408`/`0x5822` on the A90 set.

### 5.5 A technique not yet considered: BMW service `0x21`

The Z4 set contains seven commands that are **not** `$22`:

```
6F1 rax=618 {"21":"05"} Z4_TURBINE_SPD      6F1 rax=618 {"21":"0A"} Z4_ATF_T
6F1 rax=618 {"21":"07"} Z4_AVG_WHEELS_SPD   6F1 rax=618 {"21":"0B"} Z4_CLU_LOCK_UP
6F1 rax=618 {"21":"08"} Z4_ENG_TQ           6F1 rax=629 {"21":"01"} four wheel speeds
                                            6F1 rax=629 {"21":"04"} steering angle, long/lat accel, yaw
```

Service `0x21` with a one-byte local identifier, on the EGS (`0x18`) and DSC (`0x29`). Two
properties make this worth a probe: the request is **two bytes**, trivially inside the
16-byte tunnel cap (`most_link.c:45`), and `21 01` on `0x29` returns **four wheel speeds in
one transaction** while `21 04` returns **steering angle, both accelerations and yaw rate in
one transaction**. That is real multi-signal packing with no `$2C` define step, no dynamic
identifier to collide over, and no session.

Caveats, stated plainly: `0x21` is absent from the A90-specific set, so it is Z4-only
evidence; `uds_check` has **no case for `req[0] == 0x21`** (`most_link.c:138-140`), so it
would fall through to `echo = 0` and validate on the service byte alone — acceptable for a
probe, sloppy for production; and `0x21` is a KWP2000 service, so its availability is likely
to depend on ECU generation and software level. **Confirm by:** `--mfn` with inner `21 01`
to ECU `0x29`, which costs one frame.

---

## 6. What to measure, in order

Each step's result changes what the next should be, so these are sequential, not a batch.

1. **Split the failure counters by `route_nrc`** (§3.3). A logging change, not an experiment;
   the value is already captured at `most_link.c:292`. If the failures are predominantly
   `0x21`, the inner service byte is irrelevant and §2 is moot. If predominantly `0x25`, the
   DME is being reached and §2.2 is live. **Nothing else should be decided before this.**
2. **Re-run the 200-read test with `22 4205` instead of `22 4300`** (§5.2), dongle fitted,
   one variable changed. This is the control that the whole existing dataset lacks.
3. **Then** the mode 01 comparison (§2.2): `01 0F` versus `22 580F` on `0x12`, alternating,
   same session, dongle fitted. Both signals are intake air temperature, so the comparison
   is like-for-like and a difference in success rate is attributable to the service byte
   alone. This is the only clean test of the mode 01 lead.
4. **Optional, one frame:** `--mfn` with inner `2A 01 00` to `0x12` to retire §1 empirically,
   and inner `21 01` to `0x29` to test §5.5.

Steps 1 and 2 are both cheap and both capable of invalidating existing conclusions. Step 3
is only meaningful after step 1 says the DME is being reached.

---

## 7. Where I found nothing

Stated explicitly, because absence is a result:

- **No evidence BMW supports `0x2A`** on any platform. Zero occurrences in 9,457 BMW SGBD
  ECU/DID entries and 26,146 `SERVICE` values; no `0x2A` layer in scapy's BMW contrib; no
  BMW `periodicDataIdentifiers` published anywhere; no forum, repo or trace showing it used.
  The sole positive is a session *name* (`0x82 periodicTransmissions`) of uncertain
  generation.
- **No BMW-specific definition or narrowing of NRC `0x25`.** The ISO gateway definition is
  the only documented meaning.
- **No published ZGW arbitration rule, tester-slot count, or concurrent-requester limit.**
  ISO Annex J says what BMW was *recommended* to implement; no public source says what the
  ZGW actually does.
- **No primary-source account of what ISTA, E-SYS, BimmerLink, MHD or bootmod3 send before
  reading live values.** All closed; the SGBD job definitions show the read service only.
- **No MAF or fuel-trim `$22` identifier** in either OBDb set for this platform. Mode 01 is
  the only documented route to those two.
- **No verified A90 coolant-temperature `$22` identifier.** `0x4300` and `0x411E` are both
  absent from the A90-specific set. Mode 01 PID `0x05` and CDS `engine.temperature` are the
  documented routes.

---

## 8. Sources

**Standard** — ISO 14229-1:2013(E), via
<https://raw.githubusercontent.com/Microrain-zh/uds_protocol/master/ISO_14229-1_2013.en.PDF.pdf>.
Sections used: §9.2 / Table 23 and 25 (session rules), §10.5 and Table C.10 / Table 179
(`0x2A`), Annex A.1 (NRC definitions), Annex C.1 (DID ranges), Annex J and Figures J.1-J.2
(multiple clients).

**Vehicle data**
- <https://github.com/OBDb/Toyota-GR-Supra> — A90-specific signalset, 51 `$22` commands
- <https://github.com/OBDb/BMW-Z4> — G29 B58 sibling, 118 commands
- <https://github.com/gediz/bmw-unified-db> — 2,466 BMW ECUs; `parsers/ext_uds_did.mjs`, `parsers/sgbd.mjs`
- <https://github.com/ohgeeceee/beemuu> — `research/bmw_diag_dim04_uds_dids.md` (see §5.3 correction)

**Protocol / tooling**
- <https://github.com/secdev/scapy/blob/master/scapy/contrib/automotive/bmw/definitions.py> — BMW UDS definitions
- <https://github.com/secdev/scapy/blob/master/scapy/contrib/automotive/uds.py> — `UDS_RDBPI` at `:854-872`
- <https://www.projectgus.com/2022/06/bmw-f-series-gear-selector-part-two-breakthrough/> — `0x6F1` addressing
- <https://quantexlab.com/en/develop/elm327_hsfz.html> — HSFZ addressing, one-ECU-at-a-time
- <https://en.wikipedia.org/wiki/OBD-II_PIDs> — mode 01 formulas
- <https://piembsystech.com/read-data-by-periodic-identifier-0x2a-service-in-uds-protocol/> — `0x2A` summary (secondary; its session claim is unsourced, and Table 23 supersedes it)
- <https://github.com/inotbarnacle/iDriveDeck/issues/130> — prior project thread

**This repository** — `docs/sgbd/` (catalogue, `dme.md`, `driveline.md`, `headunit_cluster.md`),
`docs/ring/tunnel_instances.md`, `docs/ring/RING_DECODES.md`, `docs/A90.md`, `docs/SIGNALS.md`,
`docs/zestek/{FINDINGS,polling,firmware_timing,firmware_timing_v1.22_diff}.md`,
`native/src/common/{diag_link.h,gauge_core.c}`, `native/src/common/most/{most_link.c,most_proto.c}`,
`native/src/workers/{boost_deck_worker.c,bootmod3_suite_worker.c,shift_deck_worker.c,xdrive_control_worker.c,parked_check.c,mhd_maps_worker.c}`,
`native/tests/test_most.c`.

---

## 9. Addendum: reconciliation with the parallel agents' findings

Added after the main pass, on the coordinator's report. Four of the five items check out;
one is circular and one is the best lead in this entire document.

### 9.1 `EntryNav-Apps` does **not** independently corroborate `0x4300` — it is our own upstream

The coordinator reads `CallMeLewis/EntryNav-Apps` `src/gauge_core.c:25-39` as a shipping
third-party project validating `0x4300`, and concludes that this "undercuts my theory that
our failures were caused by probing an unsupported DID".

**That inference does not hold, because the table is this repository's own upstream.** I
fetched [`src/gauge_core.c`](https://github.com/CallMeLewis/EntryNav-Apps/blob/main/src/gauge_core.c)
and diffed it against our `source/native/src/common/gauge_core.c`. The DID switch is the same
code: identical `case` lines, identical scalings, identical comments, in the same order. Our
fork's only changes are additive — a `one_byte` helper and two new cases (`0x4402`, `0x4650`)
carrying our own on-car notes. `source/docs/HYBRID-AND-TUNING.md:38` already cites
EntryNav-Apps `src/collector.c` as "the upstream project".

So this is one source counted twice. Our `0x4300` probe almost certainly *came from* that
table. It tells us the upstream author believed `0x4300` was coolant temperature; it is not
a second observation of the car answering.

Worse for the "validated" reading, the upstream table is partly **unvalidated by its own
admission**. Its `0x4a49` case carries this comment:

> `/* This car returned FFFF. It can represent signed -0.1 or an unavailable value: do not display a precise number until independently validated. */`

— and it guards `0x4300`, `0x56d7` and `0x586f` with `if (r == 65535) return 0`, i.e. the
author anticipated all-ones no-value replies on them too. The coordinator's own note that
`4A49` answers `FFFF` on our A90 matches that comment exactly, and
`source/docs/A90.md:39` records the same: "Answers `FFFF`. … Its gauge slot carries `4402`
oil temp instead." So at least one identifier in that set is confirmed dead on this car, and
the set as a whole is a reference list, not a verified-on-A90 list.

**Net effect on §5: unchanged.** The real independent corroboration for `0x4300` remains the
two sources in §5.1 (BMW's own `dme8ff_r` SGBD at address `0x12`, and OBDb's Z4 G29), and the
§5.2 argument still stands: `0x4300` is absent from the *A90-specific* OBDb signalset while
every identifier that has answered on this car is present in it.

**One new point in the coordinator's favour, though.** The upstream decodes `0x4300` as
**two bytes**, `r / 10.0 - 273.15` (`gauge_core.c:45` in both trees) — the ISTA SGBD scaling
from §5.1, not OBDb's 8-bit `×0.75 − 48`. The scaling conflict I flagged in §5.1 is therefore
live in shipping code, and if the car ever does answer `0x4300` with one byte, the length
check at `gauge_core.c:21-23` rejects it and the gauge silently shows nothing. That is a
second, independent way `0x4300` could look like a dead identifier without the gateway being
at fault. **Measure the reply length before trusting either formula.**

### 9.2 The `F4xx` OBD mirror is **generic, standardised and mandatory-by-range** — and it is the best lead here

The coordinator asks whether `F4` + PID is generic OBD compliance or variant-specific.
**It is standardised, and by a stronger clause than I expected.** ISO 14229-1 Annex C.1,
Table C.1 (extraction lines 21827-21831):

| Byte Value | Description | Cvt | Mnemonic |
|---|---|---|---|
| `0xF200 – 0xF2FF` | periodicDataIdentifier | **U** | PDID |
| `0xF300 – 0xF3FF` | DynamicallyDefinedDataIdentifier | **U** | DDDDI |
| `0xF400 – 0xF4FF` | **OBDDataIdentifier** | **M** | OBDDID |
| `0xF500 – 0xF5FF` | OBDDataIdentifier (future PIDs) | **M** | OBDMDID |
| `0xF600 – 0xF6FF` | OBDMonitorDataIdentifier | **M** | OBDMDID |

> "0xF400 – 0xF4FF OBDDataIdentifier — **This range of values is reserved for OBD/EOBD PIDs
> as defined in ISO 15031-5.**"

Two things follow, and the second is the important one:

1. The convention is real and not BMW's invention: `0xF400 | PID` is the ISO-sanctioned way
   to reach an ISO 15031-5 PID through `$22`.
2. **In the same table, the periodic range is `U` and the OBD range is `M`.** The ranges most
   relevant to your two candidate techniques sit four rows apart with opposite conventionality
   markers. That is an independent reason — on top of the four in §1 — to expect `F4xx` to be
   present and `0x2A` not to be.

> **Precision, so this is not over-claimed:** `M` in Annex C.1's Cvt column makes the *range
> assignment* mandatory — a manufacturer may not reuse `F4xx` for something else. It does not
> say every server must implement every `F4xx` identifier. ISO's own framing in Annex J is
> what makes implementation likely: OBD access is legislatively required, and a 2020 vehicle
> must support the ISO 15031-5 PID set somehow.

**The claimed source checks out in detail.** I fetched
[`apps/car_vitals/app.json`](https://github.com/cauliflowermossgrape/idrive7-apps/blob/main/apps/car_vitals/app.json)
(28,004 bytes) and extracted its `dme` config entries. Every one decodes with the exact
ISO 15031-5 formula for the PID in its low byte:

| DID | PID | Entry (verbatim from `app.json`) | Standard PID formula | Match |
|---|---|---|---|---|
| `F40F` | `0x0F` IAT | `bytes 1, factor 1, offset -40` | `A − 40` °C | ✓ |
| `F40B` | `0x0B` MAP | `bytes 1, factor 1, offset 0` | `A` kPa | ✓ |
| `F40E` | `0x0E` timing | `bytes 1, factor 0.5, offset -64` | `A/2 − 64` ° | ✓ |
| `F433` | `0x33` baro | `bytes 1, factor 1` | `A` kPa | ✓ |
| `F423` | `0x23` rail gauge | `bytes 2, factor 0.1` ("10 kPa per bit") | `10·(256A+B)` kPa ⇒ bar | ✓ |
| `F422` | `0x22` rail rel. | `bytes 2, factor 0.00079` ("0.079 kPa per bit") | `0.079·(256A+B)` kPa | ✓ |
| `F45C` | `0x5C` oil temp | `bytes 1, factor 1, offset -40` | `A − 40` °C | ✓ |
| `F40A` | `0x0A` fuel press. | `bytes 1, factor 0.03` ("3 kPa per bit") | `3·A` kPa | ✓ |
| `F459` | `0x59` rail abs. | `bytes 2, factor 0.1` | `10·(256A+B)` kPa | ✓ |
| `F470` | `0x70` boost ctrl | `bytes 2, at 1` and `at 3`, `factor 0.03125` | `1/32` kPa, multi-field | ✓ |
| `F487` | `0x87` intake MAP | `bytes 2, at 1, factor 0.03125` | `1/32` kPa | ✓ |
| `F477` | `0x77` CAC temp | `bytes 1, factor 1, offset -40` | `A − 40` °C | ✓ |

The app's own comment on `F40E` is the clincher: **"the same PID over UDS 0x22"**. And the
`at` field is a byte offset into the PID's data record, which is what you would expect if the
`$22 F4xx` response body *is* the mode 01 data record.

**Why this is the most promising set you have — it combines the two halves of §2 and §3.3:**

- It is a `$22` request, and `$22` is the one read service this gateway demonstrably passes
  (§4.2; `$2C` and `$23` are refused, `$2A` untried).
- It gets you the legislated PID set, which is where **MAF and fuel trims** live — the two
  missing signals with no proprietary DID in either OBDb set (§5.4). By the convention those
  are `F410` (PID `0x10` MAF) and `F406`/`F407`/`F408`/`F409` (fuel trims). **INFERENCE:**
  neither appears in `car_vitals`, because that app does not display them; their existence
  follows from the convention, not from an observation. Unverified.
- The decode is already written. `bd_decode`'s mode 01 arm
  (`source/native/src/common/gauge_core.c:58-94`) implements the standard formula for `0x10`,
  `0x06`-`0x09`, `0x0B`, `0x0E`, `0x0F`, `0x23`, `0x33`, `0x3C`, `0x44` and `0x5C` already.
  If `$22 F4xx` returns the PID data record, that arm can be reused by masking the DID's low
  byte — no new scaling tables.

> **INFERENCE (moderate-to-strong) on the generation question the coordinator raised:**
> `car_vitals` declares `"mguHmi": ["ID7","ID8"]`, so its evidence base is MGU/B58-gen2, not
> our NBT Evo ID6 / DME8 Gen 1. But the convention is ISO-standard rather than BMW-specific,
> and OBD compliance was legally required on a 2020 A90, so I expect `F4xx` to be present on
> DME8 Gen 1 as well. **I found no direct confirmation on a DME8 Gen 1 car, and BMW's own
> SGBD does not document it**: the SGBD corpus contains only three `F4xx` entries in total
> (`kombsp21|0xF403/F404/F405`, the instrument cluster) and **none on any DME variant**. That
> absence is weak evidence at most — SGBDs document BMW-proprietary measurements, and ISTA
> reaches legislated OBD by a different path — but it does mean BMW's own data does not
> corroborate the mirror either.
>
> **Confirm by:** one frame. `--mfn 06.F0.050.0:63F031010F0B120003 22F40F` — i.e. inner
> `22 F40F` to ECU `0x12`. A `62 F40F xx` reply settles it, `7F 22 31` says the range is
> absent on this DME, `7F 31 xx` says you hit contention and must retry. **Do this before the
> §6.3 mode 01 comparison** — it is the same question (can I reach the legislated PID set?)
> asked with the service byte the gateway already passes, which makes it the better experiment.

### 9.3 `22 550D` as ethanol — confirmed from BMW's own DME SGBD, and the scaling is exact

The coordinator cites `22 550D` as ethanol at `100/255 %`. **Confirmed, and from a better
source than the one quoted.** `docs/sgbd/catalogue_by_did.json`, key `dme8ff_r|0x550D`:

```
did 0x550D   ecu_address "0x12"   uds_services ["22"]
description_de "Prozent Alkohol im Kraftstoff"      ← "percent alcohol in fuel"
datatype "unsigned char"   mul 0.39215686   div 1.0   add 0.0   unit "%"
```

`0.39215686 = 100/255` to eight digits, so the coordinator's scaling is exactly right. Present
in both `dme8ff_l` and `dme8ff_r`, one byte, service `22`, on the DME at `0x12`.

**This supersedes the `0x40CB` route I gave in §5.4.** Two reasons: `0x550D` is in BMW's own
B58 DME SGBD whereas `0x40CB` came only from OBDb's Z4 set; and in the SGBD corpus `0x40CB`
resolves to `bdc_g05|0x40CB` — the **Body Domain Controller**, not the DME — which is
consistent with OBDb's own label for it, "Ethanol content, **CAN broadcast**". Prefer
`22 550D` on `0x12`.

> **INFERENCE (weak, and only an observation):** `100/255` per bit is also the ISO 15031-5
> formula for mode 01 PID `0x52` (ethanol fuel %). `0x550D` may be the DME's internal mirror
> of that PID, or the shared scaling may just be the obvious way to put a percentage in one
> byte. Nothing turns on it; I note it only because it makes `F452` worth trying alongside
> `550D` if either fails.

### 9.4 Reply-matching failure **cannot** produce the NRC pattern — but it can inflate the failure count

The coordinator asks whether TASU-style reply-matching failure (`ECHO = {0x22:2, 0x2F:3,
0x31:3}`) could produce the NRCs we see, given a dongle on the bus answering its own requests.

**No, and the code settles it rather than requiring an inference.** Two independent reasons:

1. **The NRCs arrive before any matching happens.** `source/native/src/common/most/most_link.c:290-294`
   intercepts `7F 31 78` and `7F 31 xx` and sets `pending_seen` / `route_refused` directly,
   *before* `most_tunnel_parse` or `uds_check` is reached at `:295-296`. A `0x21` or `0x25`
   is an explicit frame the gateway sent; nothing about echo matching can manufacture one.
2. **A matching failure produces silence, not an NRC.** `uds_check` returning `UDS_MISMATCH`
   leads to `goto out` at `:297` — the report is dropped and the request waits out its
   timeout. So mis-matching degrades into *timeouts*, which are a different observable.

**And the dongle specifically cannot be the crosstalk source.** The report handler requires
`fkt == MOST_FKTID` (`most_link.c:289`), so only FBlock `0x06` / FktID `0x050` reports on the
MOST ring are even considered. The dongle is a CAN tester on OBD pins 6 and 14
(`source/docs/A90.md:119-120`); its replies are CAN frames addressed to the dongle and never
appear as MOST FBlock 06 reports. There is no path for them to be misread as ours.

**Where the coordinator's concern is nevertheless well placed.** Crosstalk *is* a real hazard
here, just from a different direction — between our own tunnel users, not the dongle.
`source/docs/ring/tunnel_instances.md` §1.3 records that `most_tunnel_parse` "checks `71 01`
and the routine, **not** `p[4]` (the echoed ECU) and not the `src`/`tgt` pair", and concludes:
"If two tunnel instances were ever used concurrently this is where crosstalk would land."
`uds_check` is the only filter, by service byte and DID echo — which is exactly TASU's
mechanism, and it is already implemented: `echo = 2` for `0x22`, `echo = 3` for `0x2C`/`0x2F`
with `req_len > 3`, `echo = 1` for `0x01`/`0x19` (`most_link.c:138-140`).

> **Two concrete gaps worth closing, since the comparison invited it.** (a) There is **no case
> for `req[0] == 0x31`**, so TASU's `0x31:3` has no counterpart here — an outer-routine
> positive response is not echo-checked. (b) There is no case for `0x21` either, which matters
> if §5.5 is pursued. Both fall through to `echo = 0` and validate on the service byte alone.
> Neither can produce a false NRC, but either can produce a **wrong value** accepted as right,
> which is worse. **INFERENCE:** low likelihood today, because the production path uses one
> tunnel instance with `g_tgt_key` left at its static initialiser
> (`most_link.c:31-33`, never set by `diag_link.c`); it becomes a live risk the moment a
> second instance or a second worker shares the tunnel.

**On the back-off half of the comparison, TASU's rule is the right one and matches the fix
already identified here.** `busyMs × (attempt+1)`, 4 attempts, backing off **on busy verdicts
only**, is precisely the correction issue #130 records as outstanding: our back-off arms on
any exhausted retry, and `source/native/src/common/diag_link.h:21-23` (`busy_quiet_until`,
`busy_streak`) is where it is implemented. §3.1 is the reason the distinction matters and
TASU is right: `0x21` means "the gateway is busy, come back" and should back off, whereas
`0x25` means "the DME stayed silent" (ISO Annex A.1) — a different condition that backing
off does not address and may not even be contention.

### 9.5 Accepted without re-litigating, plus one correction it forces

- **`$2C` and `$23` are refused by this gateway.** Confirmed in our own notes:
  `source/docs/A90.md:42-46`, under the heading "Services the gateway refused" — "`2C`
  dynamically-defined DIDs and `23` read-by-address both came back refused." I have corrected
  §4.2 accordingly: the shipped `$2C` code in `bootmod3_suite_worker.c` shows the author
  expected no session, but it is **not** evidence that `$2C` works here. The dynamic-DID
  packing route is closed, as the coordinator says, and §1 was already against it on
  success-rate grounds.
- **Correction this forces on my §5.4: `DA12` is unreachable.** `source/docs/A90.md:40`
  records that `DA12` "Reads on the EGS, which the MOST tunnel will not carry, so with a
  dongle fitted the gauge went blank. `4650` replaces it." So gearbox temperature has no
  route over this tunnel at all: the EGS at `0x18` is not carried, there is no standard mode
  01 PID for ATF temperature, and `0x4650` (which our fork added at `gauge_core.c:41`) is a
  *driveline* SGBD identifier whose use on the DME is the keying error issue #130 retracted.
  **Gearbox temperature should be treated as an open problem, not a solved one**, and §5.5's
  `21 01`/`21 04` suggestion inherits the same defect — those are on the EGS `0x18` and DSC
  `0x29`, so if the tunnel will not carry the EGS, only the DSC pair is worth a probe.

### 9.6 `0x2A`: the verdict hardens, and the gateway supplies a fifth reason

The coordinator asks again whether `0x2A` is supported on BMW DMEs at all and whether anyone
has used it. **My answers from §1 are unchanged: no evidence of support, and no evidence
anyone has used it.** Nothing in the new material bears on either, and
`source/docs/A90.md:45-46` confirms it has never been attempted on this car.

But §9.5 adds a fifth reason, and it is the most practical one yet. **This gateway
selectively refuses services it will not tunnel.** It passes `22`, `31`, `19`, `2F` and `01`;
it refuses `2C` and `23` — and it refuses them for requests "that the car acknowledges"
(`A90.md:44`), i.e. the refusal is the gateway's, not the ECU's.

> **INFERENCE (moderate-to-strong):** a gateway that refuses `$2C` and `$23` is very unlikely
> to tunnel `$2A`. `$2C` is the closest relative `$2A` has — both set up a server-side
> data-reporting arrangement rather than performing a one-shot read — and `$2A` additionally
> requires the gateway to carry *unsolicited* frames back, which §1.3 shows the tunnel has no
> mechanism for. The `$2C` refusal is therefore a cheap, already-paid-for predictor of the
> `$2A` outcome.

So the tally against `0x2A` now stands at five independent grounds: no BMW implementation
evidence (§1.2); ISO marks the periodic DID range `U` while marking the OBD range `M`
(§9.2); it is the only read service ISO forbids in the default session (§4.1); the tunnel
cannot carry its responses (§1.3); and this gateway already refuses its nearest relative
(§9.6). **Verdict unchanged and firmer: do not implement it.** If you want it retired by
measurement rather than by argument, the one-frame probe in §1.4 costs nothing — but spend
that frame on `22 F40F` (§9.2) first.

### 9.7 Revised order of experiments

Replacing §6, incorporating the new material. Still sequential, because each result changes
the next.

1. **Split the failure counters by `route_nrc`** (§3.3). Unchanged as step 1 — a logging
   change, not an experiment, and it decides whether the inner service byte can matter at all.
2. **One frame: inner `22 F40F` to `0x12`** (§9.2). Promoted above everything else. If
   `$22 F4xx` answers, you get MAF, fuel trims, IAT, MAP, timing, baro, rail pressure and
   oil temperature through the one service this gateway passes, with formulas already coded
   at `gauge_core.c:58-94`. This is the highest-value single frame available.
3. **Re-run the 200-read test with `22 4205`** instead of `22 4300` (§5.2), dongle fitted,
   one variable. The control the existing dataset lacks. If step 2 succeeded, use `22 F40B`
   as a third arm — same physical quantity as `4205`, different DID family.
4. **Then** the mode 01 versus `$22` comparison (§6.3), only if step 1 showed the DME is
   being reached. If step 2 succeeded this comparison loses most of its point, because
   `$22 F4xx` already gives you the PID set without needing the gateway to pass service `01`.
5. **Cheap extras, one frame each:** `22 550D` for ethanol (§9.3); `21 01` to the DSC `0x29`
   for four wheel speeds in one transaction (§5.5, as narrowed by §9.5); `2A 01 00` to `0x12`
   last, to retire §1 by measurement.

### 9.8 Sources added in this addendum

- <https://github.com/CallMeLewis/EntryNav-Apps/blob/main/src/gauge_core.c> — this repo's upstream DID table (§9.1)
- <https://github.com/cauliflowermossgrape/idrive7-apps/blob/main/apps/car_vitals/app.json> — the `F4xx` OBD mirror, 12 entries verified against ISO 15031-5 (§9.2)
- ISO 14229-1:2013(E) Annex C.1, Table C.1 — `0xF200–0xF2FF` (`U`) and `0xF400–0xF4FF` (`M`) DID ranges (§9.2)
- `source/docs/A90.md:36-46` — this car's dead `4A49`, unreachable `DA12`, and the gateway's refusal of `2C`/`23` with `2A` never attempted (§9.4, §9.5, §9.6)
- `source/docs/sgbd/catalogue_by_did.json` keys `dme8ff_r|0x550D`, `bdc_g05|0x40CB` (§9.3)
