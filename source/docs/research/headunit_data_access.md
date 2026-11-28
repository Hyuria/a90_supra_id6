# Live vehicle data from inside an NBT Evo / iDrive 6 head unit

Research pass, 27 November 2026. Scope: the head unit's **own** data services. The vehicle bus
and UDS technique are deliberately out of scope here.

Every claim below carries a URL, and for code a repo path. Statements not established by a source
are labelled **INFERENCE** with the measurement that would settle them. Head-unit generation is
tagged on every source, because ID4/ID5/ID6/NBT/NBT Evo/MGU are not interchangeable.

---

## 0. Headline

1. **The CDS namespace is closed, and it does not contain the signals we are missing.** Three
   independent enumerations agree; their union is **269 names**, of which the `engine` domain
   holds exactly **8**. No intake air temperature, MAP/boost, lambda, oil pressure, rail
   pressure, ATF temperature, ethanol, ignition timing, fuel trims, catalyst temperature,
   barometric pressure or MAF exists anywhere in CDS. Further CDS name-guessing is wasted effort.
2. **The MOST ring is the real prize, and it is now mapped.** A published, firmware-derived
   table names **179 functions on FBlock `0x05` ("Vehicle")** alone, including
   `COilTemperature`, `CEngineTemperature`, `CEngineSpeed2`, `CActualValueTorque2` and
   `CInjectionVolume`, plus a complete chassis-dynamics suite (yaw rate, lateral/longitudinal
   acceleration at the mass centre, steering angle, wheel travel). We had measured **one** of
   those 179.
3. **The map validates against our own measurements.** Both of our hard-won on-car decodes are
   named exactly where the table predicts, and a third source independently confirms the engine
   speed function ID. Details in §3.2 — read that before trusting anything else here.
4. **Two services we did not know about:** `libhmiremoting.so` (the head unit's own CDS
   implementation, and the authoritative per-firmware property list), and the `CPxyVehicle`
   proxy-cache inside `HmiMain3D` (a readable snapshot of decoded signal values).

---

## 1. CDS (Car Data Service), exhaustively

### 1.1 The three enumerations

| Source | Generation | Count | How obtained |
| --- | --- | --- | --- |
| [`BimmerGestalt/IDriveConnectKit`](https://github.com/BimmerGestalt/IDriveConnectKit) — `core/src/commonMain/kotlin/io/bimmergestalt/idriveconnectkit/CDSProperty.kt` | ID4-ID6 clients (phone-side RHMI) | **266** | 107 observed via the phone protocol; **159 added 2025-03-05 in commit [`274c43d`](https://github.com/BimmerGestalt/IDriveConnectKit/commit/274c43d03632eea053df3c21156ae01b7b5425e8) "Add extra properties from idrive headunit"** |
| [`robbo73/BMW-NBT-Evo-Project`](https://github.com/robbo73/BMW-NBT-Evo-Project) — `docs/cds-properties.txt`, `docs/cds-properties.csv`, [catalogue](https://github.com/robbo73/BMW-NBT-Evo-Project/blob/main/docs/2026-11-27-cds-property-catalog.md) | **NBT Evo** (F-series M140i) | **263** | Disassembly of the car's own `libhmiremoting.so`, from `CCdsPropertyFactory::CCdsPropertyFactory()` at ELF vaddr `0x1a5a70`; every entry recovered from its name-construction argument plus its vector insertion |
| [`BimmerGestalt/BMWConnectedAnalysis`](https://bimmergestalt.github.io/BMWConnectedAnalysis/cds/) | ID4-era (NBT, F-series) phone protocol | ~110 with **payloads** | Observed live over the Etch `cds_*` protocol from the BMW Connected phone app |
| Our own `docs/sgbd/cds_properties.json` | A90 / `NBTevo_T20454I` | 266 READ | Transcribed from IDriveConnectKit; **byte-identical to upstream** (verified this pass) |

**Our 266 are not an independent source** — they are IDriveConnectKit, and I confirmed by diff
that the name+ident pairs match upstream exactly with zero differences. The genuinely
independent source is robbo73's disassembly.

### 1.2 Why the namespace is closed

robbo73's catalogue reports *"263 entries, 263 unique names and contiguous native factory IDs
1-263"*. Contiguity is the key fact: a disassembly that missed entries would leave gaps. Combined
with the agreement below, this is strong evidence the factory registers no further names.

Diffing the two independent lists (266 vs 263) gives a union of only **269**:

- **In IDriveConnectKit, absent from `libhmiremoting`** (6): `api.carcloud`, `api.startJSApp`,
  `comfort.seatControlRR`, `driving.SOCHoldState`, `navigation_GPSRawData`, `replaying`.
- **In `libhmiremoting`, absent from IDriveConnectKit** (3, i.e. **untested by us**):
  `comfort.seatMassageRR`, **`hmi.speedlock`**, **`navigation.GPSRawData`**.

Two useful corrections fall out:

- **`navigation_GPSRawData` (ident 700) is a typo in IDriveConnectKit.** The real name uses a dot:
  `navigation.GPSRawData`. Our survey tested the underscore form, so ident 700 has effectively
  never been tested. Given `cdsIsPropertyAvailable` is case- and spelling-exact, this is a free retry.
- `comfort.seatControlRR` vs `comfort.seatMassageRR` is a one-name disagreement; **INFERENCE:** one
  of the two is a transcription slip. Confirmed by probing both on the car.

### 1.3 The decisive negative: CDS has no combustion data

Both independent sources agree the `engine` domain contains exactly **8** names:
`engine.consumption`, `engine.info`, `engine.RPMSpeed`, `engine.status`, `engine.temperature`,
`engine.torque`, `engine.rangeCalc`, `engine.electricVehicleMode`.

I searched all 269 names for every signal on our missing list. **None of intake air temperature,
MAP/boost, lambda/AFR, oil pressure, fuel rail pressure, gearbox/ATF temperature, ethanol %,
ignition timing, fuel trims, catalyst temperature, barometric pressure or MAF appears in CDS at
all.** The idents 500-748 that were added from a head unit in 2025 are entirely
climate/comfort/communication/entertainment/navigation — not one engine signal among the 159.

This is a firm negative, not a gap in my search. CDS is a comfort/HMI data service; combustion
sensors stay inside the DME and remain a UDS problem.

### 1.4 Payload shapes

The payload shapes are the actionable deliverable here: we have 199 names reported available and
have read **three** payloads. The ~110 observed shapes are published at
[BMWConnectedAnalysis `/cds/`](https://bimmergestalt.github.io/BMWConnectedAnalysis/cds/) — note
the **generation caveat**: those were observed on an **ID4-era NBT** car over the phone protocol,
not on NBT Evo in-process. Treat them as strong priors, not as verified for our firmware.

Shapes **verified on a real NBT Evo by a shipping third-party app**, with corrections to the
published list, from [`MGD4096/IDRIVE_GAUGE_APP`](https://github.com/MGD4096/IDRIVE_GAUGE_APP)
`src/cds_values.hpp` (native NBT Evo ID5/ID6 + EntryNav2 app):

| Property | Payload | Units / notes |
| --- | --- | --- |
| `engine.temperature` | `{"temperature":{"engine":19,"oil":18}}` | °C. **Oil `0` is a "sensor not read" placeholder**, not a real value; the app rejects an exact `0` more than 3° from coolant |
| `engine.RPMSpeed` | `{"RPMSpeed":0}` | **plain 1/min, no scaling** (range-checked 0..12000) |
| `engine.torque` | `{"torque":0}` | Nm (range-checked -1000..2000) |
| `engine.consumption` | `{"consumption":30119}` | **a monotonic counter of fuel injected, wrapping at 65536** — a fuel-flow integrator, not an instantaneous rate |
| `engine.status` | `{"status":2}` | `0 -> 1 -> 2` while starting; **2 = running** |
| `driving.gear` | `{"gear":0}` | `1`=N, `2`=R, `3`=P, D = `4 + gear`. **Correction: on the car `5` = D1, where the published list says `4` = D1** |
| `driving.acceleration` | `{"acceleration":{"lateral":-0.19,"longitudinal":65535.00}}` | probably m/s²; **`65535` is a not-available sentinel**. The app falls back to differentiating `driving.speedActual` for longitudinal g |
| `driving.speedActual` | `{"speedActual":0}` | km/h, moves in 1 km/h steps |
| `driving.steeringWheel` | `{"steeringWheel":{"angle":-3.9,"speed":65535.0,"error":0}}` | degrees; `speed` often `65535` = n/a |
| `driving.brakeContact` | `{"brakeContact":0}` | `0..23` observed standing; **brake-pressure-like, not a boolean** |
| `driving.acceleratorPedal` | `{"acceleratorPedal":{"position":0,"ecoPosition":0}}` | `%hu`, probably % |
| `sensors.temperatureExterior` | `{"temperatureExterior":5.0}` | °C — **ambient, not intake air** |
| `sensors.battery` | `{"battery":97}` | probably % of the 12 V battery; **first value `255` = none** |
| `climate.ACSystemTemperatures` | `{"ACSystemTemperatures":{"evaporator":6,"heatExchanger":5}}` | °C |
| `hmi.graphicalContext` | `{"graphicalContext":{...,"menuTitle":"CDS SCAN","appType":"4"}}` | which HMI state is on screen; `appType` `"4"` seen for plugin apps |
| `communication.callStatus0/1` | `{"callStatus":{"id":0,"state":3}}` | car-verified 2026-10-28; `id` = phone line, `state` `0` = no call |

That header states its layouts come from *"the car's own libhmiremoting.so and a CdsScan run on an
EntryNav2 F40"* — i.e. the same authoritative source as robbo73's list.

**Two implementation details worth more than any property name:**

- **CDS values arrive as UTF-16**, not ASCII. Both NBT Evo projects narrow them before parsing
  (`narrow()` in `IDRIVE_GAUGE_APP/src/cds_values.hpp`; `cds_parse.hpp` in NBT-AAD notes
  "ASCII after UTF-16 narrowing"). A parser assuming 8-bit will see every value as truncated.
- **Power is not a CDS property.** `IDRIVE_GAUGE_APP` derives it: `PS = Nm × rpm / 7023.5`
  (`kPsPerNmRpm`), i.e. kW = Nm × rpm / 9549.3. Torque clamped to `>0` so overrun reads 0.

### 1.5 Consolidated name list

269 names. `ident` is IDriveConnectKit's; robbo73 warns its native factory IDs 1-263 are a
*different* numbering and must not be substituted. "available on A90" is our own survey result —
and remember it has a demonstrated false negative (`sensors.tirePressureWarning`), so `no` means
unproven, not absent.

| CDS property | ident (IDriveConnectKit) | in IDriveConnectKit 266 | in libhmiremoting 263 | reported available on A90 |
| --- | --- | --- | --- | --- |
| `api.carcloud` | 118 | yes | **no** | no |
| `api.startJSApp` | 119 | yes | **no** | no |
| `atm.atmSettings` | 688 | yes | yes | no |
| `cds.apiRegistry` | 117 | yes | yes | **yes** |
| `climate.ACCompressor` | 1 | yes | yes | **yes** |
| `climate.ACMode` | 3 | yes | yes | **yes** |
| `climate.ACSystemTemperatures` | 4 | yes | yes | **yes** |
| `climate.airConditionerCompressor` | 97 | yes | yes | **yes** |
| `climate.armRestHeating` | 512 | yes | yes | **yes** |
| `climate.driverSettings` | 5 | yes | yes | **yes** |
| `climate.fondSettings` | 506 | yes | yes | **yes** |
| `climate.passengerSettings` | 6 | yes | yes | **yes** |
| `climate.residualHeat` | 7 | yes | yes | **yes** |
| `climate.seatAutoClimateDR` | 508 | yes | yes | **yes** |
| `climate.seatAutoClimateDRR` | 510 | yes | yes | **yes** |
| `climate.seatAutoClimatePS` | 509 | yes | yes | **yes** |
| `climate.seatAutoClimatePSR` | 511 | yes | yes | **yes** |
| `climate.seatClimate` | 502 | yes | yes | **yes** |
| `climate.seatClimateDRR` | 504 | yes | yes | **yes** |
| `climate.seatClimatePSR` | 505 | yes | yes | **yes** |
| `climate.seatClimatePassenger` | 503 | yes | yes | **yes** |
| `climate.seatHeatDRR` | 500 | yes | yes | **yes** |
| `climate.seatHeatDriver` | 8 | yes | yes | **yes** |
| `climate.seatHeatPSR` | 501 | yes | yes | **yes** |
| `climate.seatHeatPassenger` | 9 | yes | yes | **yes** |
| `climate.ventilation` | 507 | yes | yes | **yes** |
| `comfort.ambientColour` | 530 | yes | yes | **yes** |
| `comfort.ambientLight` | 529 | yes | yes | **yes** |
| `comfort.bodyTraining` | 531 | yes | yes | no |
| `comfort.bodyTrainingStatus` | 532 | yes | yes | no |
| `comfort.scentGenerator` | 528 | yes | yes | **yes** |
| `comfort.seatControlDRR` | 522 | yes | yes | **yes** |
| `comfort.seatControlPS` | 521 | yes | yes | **yes** |
| `comfort.seatControlPSR` | 523 | yes | yes | **yes** |
| `comfort.seatControlRR` | 525 | yes | **no** | no |
| `comfort.seatLumbarRL` | 526 | yes | yes | **yes** |
| `comfort.seatLumbarRR` | 527 | yes | yes | **yes** |
| `comfort.seatMassageRL` | 524 | yes | yes | **yes** |
| `comfort.seatMassageRR` | - | **no** | yes | not in our survey |
| `comfort.seatMemory` | 533 | yes | yes | **yes** |
| `communication.atmId` | 558 | yes | yes | no |
| `communication.call` | 545 | yes | yes | **yes** |
| `communication.callAvailability` | 555 | yes | yes | **yes** |
| `communication.callDuration0` | 551 | yes | yes | **yes** |
| `communication.callDuration1` | 552 | yes | yes | **yes** |
| `communication.callInfo0` | 553 | yes | yes | **yes** |
| `communication.callInfo1` | 554 | yes | yes | **yes** |
| `communication.callStatus0` | 547 | yes | yes | **yes** |
| `communication.callStatus1` | 548 | yes | yes | **yes** |
| `communication.contactDetail` | 541 | yes | yes | **yes** |
| `communication.contactList` | 540 | yes | yes | **yes** |
| `communication.contactPicture` | 542 | yes | yes | **yes** |
| `communication.contactServiceProvider` | 543 | yes | yes | **yes** |
| `communication.controlCall` | 544 | yes | yes | **yes** |
| `communication.controlPhone` | 549 | yes | yes | **yes** |
| `communication.currentCallInfo` | 10 | yes | yes | **yes** |
| `communication.gsmSIAStatus` | 556 | yes | yes | **yes** |
| `communication.infoPlus` | 557 | yes | yes | **yes** |
| `communication.lastCallInfo` | 11 | yes | yes | **yes** |
| `communication.phone` | 550 | yes | yes | **yes** |
| `communication.phoneStatus` | 546 | yes | yes | **yes** |
| `controls.convertibleTop` | 12 | yes | yes | no |
| `controls.cruiseControl` | 13 | yes | yes | **yes** |
| `controls.defrostRear` | 15 | yes | yes | **yes** |
| `controls.headlights` | 16 | yes | yes | **yes** |
| `controls.lights` | 18 | yes | yes | **yes** |
| `controls.shadowingRoof` | 582 | yes | yes | **yes** |
| `controls.startStopLEDs` | 98 | yes | yes | **yes** |
| `controls.startStopStatus` | 20 | yes | yes | **yes** |
| `controls.sunblind` | 583 | yes | yes | **yes** |
| `controls.sunroof` | 21 | yes | yes | **yes** |
| `controls.sunroof2` | 580 | yes | yes | **yes** |
| `controls.tcProxy` | 581 | yes | yes | **yes** |
| `controls.turnSignal` | 22 | yes | yes | **yes** |
| `controls.windowDriverFront` | 23 | yes | yes | **yes** |
| `controls.windowDriverRear` | 24 | yes | yes | **yes** |
| `controls.windowPassengerFront` | 25 | yes | yes | **yes** |
| `controls.windowPassengerRear` | 26 | yes | yes | **yes** |
| `controls.windshieldWiper` | 27 | yes | yes | **yes** |
| `driving.DSCActive` | 35 | yes | yes | **yes** |
| `driving.FDRControl` | 100 | yes | yes | **yes** |
| `driving.SOCHoldState` | 90 | yes | **no** | no |
| `driving.acceleration` | 28 | yes | yes | **yes** |
| `driving.acceleratorPedal` | 29 | yes | yes | **yes** |
| `driving.averageConsumption` | 30 | yes | yes | **yes** |
| `driving.averageSpeed` | 31 | yes | yes | **yes** |
| `driving.brakeContact` | 32 | yes | yes | **yes** |
| `driving.clutchPedal` | 34 | yes | yes | **yes** |
| `driving.displayRangeElectricVehicle` | 92 | yes | yes | **yes** |
| `driving.drivingStyle` | 110 | yes | yes | no |
| `driving.ecoRange` | 99 | yes | yes | **yes** |
| `driving.ecoRangeWon` | 96 | yes | yes | **yes** |
| `driving.ecoTip` | 36 | yes | yes | **yes** |
| `driving.electricalPowerDistribution` | 91 | yes | yes | **yes** |
| `driving.envLearning` | 606 | yes | yes | no |
| `driving.gear` | 37 | yes | yes | **yes** |
| `driving.keyNumber` | 101 | yes | yes | **yes** |
| `driving.keyPosition` | 38 | yes | yes | **yes** |
| `driving.laneBoundaries` | 603 | yes | yes | no |
| `driving.laneBoundariesLoFrq` | 602 | yes | yes | no |
| `driving.laneChange` | 604 | yes | yes | no |
| `driving.mode` | 45 | yes | yes | no |
| `driving.mode35up` | 590 | yes | yes | **yes** |
| `driving.odometer` | 39 | yes | yes | **yes** |
| `driving.orInfo` | 598 | yes | yes | **yes** |
| `driving.orNPITextMessage` | 597 | yes | yes | **yes** |
| `driving.parkingBrake` | 40 | yes | yes | **yes** |
| `driving.rsConfigStatus` | 596 | yes | yes | **yes** |
| `driving.shiftIndicator` | 41 | yes | yes | **yes** |
| `driving.signRecognitionFrontCamera` | 605 | yes | yes | no |
| `driving.sliActualSpeedLimitInfo` | 601 | yes | yes | **yes** |
| `driving.sliNextSpeedLimitRecognition` | 600 | yes | yes | **yes** |
| `driving.sliTextMessage` | 599 | yes | yes | **yes** |
| `driving.speedActual` | 42 | yes | yes | **yes** |
| `driving.speedDisplayed` | 43 | yes | yes | **yes** |
| `driving.steeringWheel` | 44 | yes | yes | **yes** |
| `driving.trafficSignInfo1` | 591 | yes | yes | **yes** |
| `driving.trafficSignInfo2` | 592 | yes | yes | **yes** |
| `driving.trafficSignInfo3` | 593 | yes | yes | **yes** |
| `driving.trafficSignInfo4` | 594 | yes | yes | **yes** |
| `driving.trafficSignInfoVisibility` | 595 | yes | yes | **yes** |
| `engine.RPMSpeed` | 50 | yes | yes | **yes** |
| `engine.consumption` | 46 | yes | yes | **yes** |
| `engine.electricVehicleMode` | 89 | yes | yes | **yes** |
| `engine.info` | 47 | yes | yes | **yes** |
| `engine.rangeCalc` | 88 | yes | yes | **yes** |
| `engine.status` | 51 | yes | yes | **yes** |
| `engine.temperature` | 52 | yes | yes | **yes** |
| `engine.torque` | 53 | yes | yes | **yes** |
| `entertainment.descriptionCurrentSource` | 620 | yes | yes | **yes** |
| `entertainment.drive.blurayMemory` | 660 | yes | yes | **yes** |
| `entertainment.drive.chapterList` | 652 | yes | yes | **yes** |
| `entertainment.drive.colorButtonColorList` | 658 | yes | yes | **yes** |
| `entertainment.drive.controlCurrentSource` | 656 | yes | yes | **yes** |
| `entertainment.drive.controlPlayback` | 650 | yes | yes | **yes** |
| `entertainment.drive.coverArt` | 646 | yes | yes | **yes** |
| `entertainment.drive.language` | 654 | yes | yes | **yes** |
| `entertainment.drive.mediabrowsing` | 661 | yes | yes | **yes** |
| `entertainment.drive.pipSuppress` | 659 | yes | yes | **yes** |
| `entertainment.drive.playList` | 648 | yes | yes | **yes** |
| `entertainment.drive.random` | 657 | yes | yes | **yes** |
| `entertainment.drive.statusCurrentSource` | 647 | yes | yes | **yes** |
| `entertainment.drive.statusMetaInfo` | 651 | yes | yes | **yes** |
| `entertainment.drive.statusPlayback` | 649 | yes | yes | **yes** |
| `entertainment.drive.subtitle` | 653 | yes | yes | **yes** |
| `entertainment.drive.videoAngle` | 655 | yes | yes | **yes** |
| `entertainment.md.browsingCapabilities` | 644 | yes | yes | **yes** |
| `entertainment.md.controlPlayback` | 640 | yes | yes | **yes** |
| `entertainment.md.coverArt` | 636 | yes | yes | **yes** |
| `entertainment.md.mediabrowsing` | 638 | yes | yes | **yes** |
| `entertainment.md.playList` | 642 | yes | yes | **yes** |
| `entertainment.md.playingCapabilities` | 645 | yes | yes | **yes** |
| `entertainment.md.random` | 643 | yes | yes | **yes** |
| `entertainment.md.statusCurrentSource` | 637 | yes | yes | **yes** |
| `entertainment.md.statusMetaInfo` | 641 | yes | yes | **yes** |
| `entertainment.md.statusPlayback` | 639 | yes | yes | **yes** |
| `entertainment.mediabrowsing` | 623 | yes | yes | **yes** |
| `entertainment.multimedia` | 54 | yes | yes | **yes** |
| `entertainment.radioFrequency` | 55 | yes | yes | **yes** |
| `entertainment.radioStation` | 56 | yes | yes | **yes** |
| `entertainment.rhmi.coverArt` | 633 | yes | yes | **yes** |
| `entertainment.rhmi.providerLogo` | 634 | yes | yes | **yes** |
| `entertainment.rhmi.statusCurrentSource` | 632 | yes | yes | **yes** |
| `entertainment.rhmi.statusMetaInfo` | 635 | yes | yes | **yes** |
| `entertainment.statusAllowedSources` | 622 | yes | yes | **yes** |
| `entertainment.statusAvailableSources` | 621 | yes | yes | **yes** |
| `entertainment.tuner.coverArt` | 629 | yes | yes | **yes** |
| `entertainment.tuner.epgEvent` | 630 | yes | yes | **yes** |
| `entertainment.tuner.info` | 627 | yes | yes | **yes** |
| `entertainment.tuner.playList` | 628 | yes | yes | **yes** |
| `entertainment.tuner.signalQuality` | 631 | yes | yes | **yes** |
| `entertainment.tuner.statusCurrentSource` | 624 | yes | yes | **yes** |
| `entertainment.tuner.statusMetaInfo` | 626 | yes | yes | **yes** |
| `entertainment.tuner.statusPlayback` | 625 | yes | yes | **yes** |
| `entertainment.video.controlCurrentSource` | 668 | yes | yes | no |
| `entertainment.video.epgEvent` | 669 | yes | yes | no |
| `entertainment.video.language` | 667 | yes | yes | no |
| `entertainment.video.playList` | 664 | yes | yes | no |
| `entertainment.video.signalQuality` | 670 | yes | yes | no |
| `entertainment.video.stationScan` | 672 | yes | yes | no |
| `entertainment.video.statusCurrentSource` | 662 | yes | yes | no |
| `entertainment.video.statusMetaInfo` | 665 | yes | yes | no |
| `entertainment.video.statusPlayback` | 663 | yes | yes | no |
| `entertainment.video.subtitle` | 666 | yes | yes | no |
| `entertainment.video.teletext` | 671 | yes | yes | no |
| `hmi.displayControl` | 682 | yes | yes | no |
| `hmi.graphicalContext` | 114 | yes | yes | **yes** |
| `hmi.httpTransfer` | 683 | yes | yes | no |
| `hmi.iDrive` | 95 | yes | yes | **yes** |
| `hmi.seeAllInfo` | 685 | yes | yes | no |
| `hmi.speedlock` | - | **no** | yes | not in our survey |
| `hmi.spellerInput` | 681 | yes | yes | no |
| `hmi.statistic` | 684 | yes | yes | no |
| `hmi.tts` | 113 | yes | yes | **yes** |
| `hmi.videolock` | 680 | yes | yes | no |
| `mmi.rseAccess` | 686 | yes | yes | no |
| `navigation.GPSExtendedInfo` | 61 | yes | yes | **yes** |
| `navigation.GPSPosition` | 62 | yes | yes | **yes** |
| `navigation.GPSRawData` | - | **no** | yes | not in our survey |
| `navigation.currentPositionCountry` | 704 | yes | yes | no |
| `navigation.currentPositionDetailedInfo` | 57 | yes | yes | **yes** |
| `navigation.finalDestination` | 59 | yes | yes | **yes** |
| `navigation.finalDestinationDetailedInfo` | 60 | yes | yes | **yes** |
| `navigation.getCABUrl` | 705 | yes | yes | no |
| `navigation.guidanceStatus` | 63 | yes | yes | **yes** |
| `navigation.infoToFinalDestination` | 102 | yes | yes | **yes** |
| `navigation.infoToNextDestination` | 65 | yes | yes | **yes** |
| `navigation.mapFeature` | 701 | yes | yes | no |
| `navigation.naviguidanceinfo` | 718 | yes | yes | no |
| `navigation.nextDestination` | 66 | yes | yes | **yes** |
| `navigation.nextDestinationDetailedInfo` | 67 | yes | yes | **yes** |
| `navigation.onlineAppInformation` | 716 | yes | yes | no |
| `navigation.onlineStartUseCase.CountryInformation` | 712 | yes | yes | no |
| `navigation.onlineStartUseCase.IntermodalInformation` | 709 | yes | yes | no |
| `navigation.onlineStartUseCase.IntermodalRouteChange` | 710 | yes | yes | no |
| `navigation.onlineStartUseCase.IntermodalRouteInfo` | 711 | yes | yes | no |
| `navigation.onlineStartUseCase.OnlineSearch` | 708 | yes | yes | no |
| `navigation.onlineStartUseCase.POIEnrichment` | 706 | yes | yes | no |
| `navigation.onlineStartUseCase.PictureOnDestination` | 707 | yes | yes | no |
| `navigation.onlineStartUseCase.RouteInfoUploadBrowser` | 713 | yes | yes | no |
| `navigation.onlineStartUseCase.TripChoiceHMI` | 714 | yes | yes | no |
| `navigation.poiCategorySearch` | 717 | yes | yes | no |
| `navigation.requestJourneys` | 715 | yes | yes | no |
| `navigation.routeElapsedInfo` | 112 | yes | yes | **yes** |
| `navigation.showDestination` | 703 | yes | yes | no |
| `navigation.triplist` | 702 | yes | yes | no |
| `navigation.units` | 103 | yes | yes | **yes** |
| `navigation_GPSRawData` | 700 | yes | **no** | no |
| `replaying` | 0 | yes | **no** | no |
| `rhmi.lumValues` | 687 | yes | yes | no |
| `sensors.PDCRangeFront` | 72 | yes | yes | **yes** |
| `sensors.PDCRangeFront2` | 115 | yes | yes | **yes** |
| `sensors.PDCRangeRear` | 73 | yes | yes | **yes** |
| `sensors.PDCRangeRear2` | 116 | yes | yes | **yes** |
| `sensors.PDCStatus` | 74 | yes | yes | **yes** |
| `sensors.SOCBatteryHybrid` | 93 | yes | yes | **yes** |
| `sensors.battery` | 68 | yes | yes | **yes** |
| `sensors.batteryTemp` | 94 | yes | yes | **yes** |
| `sensors.childSafetyLock` | 731 | yes | yes | no |
| `sensors.doors` | 70 | yes | yes | **yes** |
| `sensors.fuel` | 71 | yes | yes | **yes** |
| `sensors.lid` | 104 | yes | yes | **yes** |
| `sensors.seatOccupiedDriver` | 105 | yes | yes | **yes** |
| `sensors.seatOccupiedPassenger` | 76 | yes | yes | **yes** |
| `sensors.seatOccupiedRearLeft` | 106 | yes | yes | **yes** |
| `sensors.seatOccupiedRearRight` | 107 | yes | yes | **yes** |
| `sensors.seatbelt` | 77 | yes | yes | **yes** |
| `sensors.temperatureExterior` | 78 | yes | yes | **yes** |
| `sensors.temperatureInterior` | 79 | yes | yes | **yes** |
| `sensors.tirePressureWarning` | 730 | yes | yes | no |
| `sensors.trunk` | 81 | yes | yes | **yes** |
| `specialvehicle.menucontrol` | 725 | yes | yes | no |
| `vehicle.VIN` | 87 | yes | yes | **yes** |
| `vehicle.country` | 82 | yes | yes | **yes** |
| `vehicle.dayNightChangeOver` | 740 | yes | yes | no |
| `vehicle.fasStatus` | 746 | yes | yes | no |
| `vehicle.fastCharging` | 748 | yes | yes | no |
| `vehicle.interactionDetection` | 741 | yes | yes | no |
| `vehicle.language` | 83 | yes | yes | **yes** |
| `vehicle.partType` | 747 | yes | yes | no |
| `vehicle.partialNetworkRequest` | 743 | yes | yes | no |
| `vehicle.powerStateHeadUnit` | 742 | yes | yes | no |
| `vehicle.statePWF` | 744 | yes | yes | no |
| `vehicle.systemTime` | 108 | yes | yes | **yes** |
| `vehicle.time` | 109 | yes | yes | **yes** |
| `vehicle.type` | 84 | yes | yes | **yes** |
| `vehicle.unitSpeed` | 85 | yes | yes | **yes** |
| `vehicle.units` | 86 | yes | yes | **yes** |
| `vehicle.userTimeZone` | 745 | yes | yes | no |


---

## 2. Other in-head-unit services

| Service | What it is | Data it exposes | Reachable from our plugin? |
| --- | --- | --- | --- |
| **CDS** on `bmw::PluginApp` | In-process push API | the 269 names above | Yes — working today |
| **`libhmiremoting.so`** | The head unit's own CDS/RHMI server. Holds `CCdsPropertyFactory`, `CCdsPropertyEngineRPMSpeed`, `CCdsPropertyEngineTorque` | **The authoritative, firmware-exact property list** | Readable over SSH. This is how to get a definitive list for `NBTevo_T20454I` instead of trusting a list from an M140i |
| **MOST ring function calls** | `FBlock.instance.function` | See §3 — 179 functions on `Vehicle` alone | Yes — working today |
| **`CPxyVehicle` proxy cache** (in `HmiMain3D`) | Per-signal proxy objects each caching a decoded value, fed by MOST notifications | Decoded signal values + validity flags | Read-only, by inspecting process memory. See §2.1 |
| **MOST notification subscription** | `CPxyBase::CNotification`, log string `Trying to set/clr notification(s): Ctrl=%d, DevID=%04X, FktIDs=` | Push delivery of ring functions instead of polling | **INFERENCE:** reachable, but only via native proxy objects, not a documented plugin API. Confirmed by finding an exported entry point in `AppFramework`/`CoreFramework` |
| **`bmw::` C++ framework beyond CDS** | `bmw::Parcel`, `bmw::Bundle`, `bmw::Variant`, `bmw::IDispatcher`, `bmw::ActionDelegate`, `bmw::CdsDelegate`, `bmw::DataTableBase`, `bmw::kPluginAppStorage` | Serialisation, dispatch, storage — **no vehicle data of their own** | Yes, but they are plumbing |
| **`CHmiProcUnit::pushEvent` / `getHmiProcUnit`** (in `libhmicom.so`) | The HMI event bus | HMI events, not vehicle signals | Resolved dynamically by IDEmu's shim |
| **`api.startJSApp`** | A CDS property, ident 119 | Launches the JS app environment | **Reported unavailable on our car**, and `{"error":400}` on the ID4 reference car. See below |
| **`/dev/shm`** | POSIX shared memory | Used by NBT-AAD for its **own** video IPC, 114 references | **No vehicle data producer found.** See §6 |

### 2.1 The `CPxyVehicle` proxy cache — a service we did not know about

[`robbo73/BMW-NBT-Evo-Project`](https://github.com/robbo73/BMW-NBT-Evo-Project), in
[`docs/2026-11-20-sports-displays-review.md`](https://github.com/robbo73/BMW-NBT-Evo-Project/blob/main/docs/2026-11-20-sports-displays-review.md)
and [`docs/2026-11-20-sports-displays-requests.md`](https://github.com/robbo73/BMW-NBT-Evo-Project/blob/main/docs/2026-11-20-sports-displays-requests.md),
traces the stock **Sports Displays** power/torque screen (NBT Evo). The architecture it
establishes statically:

- `HmiMain3D` holds a `CPxyVehicle` object. Embedded in it, at fixed offsets, is one proxy object
  per vehicle signal — e.g. `+0x369c` = `CVehicleDynamicEngineScaling`, `+0x3728` =
  `CVehicleDynamicEngine`, `+0x4584` = `CActualValueTorque2`.
- Each proxy carries a MOST **function ID**, a status decoder, a validity flag and a delegate list
  at `+0x4c`. A decoder *"accepts operation type `0x0c`, clears validity, decodes two bounded byte
  fields into proxy+0x78/+0x79, then marks the proxy valid and notifies its delegates."*
- Registering the first listener triggers the proxy's virtual `+0x34`, which serialises the
  function ID and sends a notification request — so **the cache is only populated once something
  subscribes.**
- `engine.torque` is fed from `CActualValueTorque2` via `CCdsPropertyEngineTorque`, whose
  `onStatus` formats `{"torque":%hd}`. Sports Displays reads a *different* proxy pair, normalised
  0-100 and multiplied by ~0.01, rejecting 255 as unavailable.

**Why this matters to us:** it explains the one puzzling result in that project. Their on-car
[property/state read](https://github.com/robbo73/BMW-NBT-Evo-Project/blob/main/docs/2026-11-19-property-state-vehicle-results.md)
found the engine-speed proxy's *"Raw u16 samples: 0, 0, 0"* and *"Valid proxy samples: false"*
**even with the engine idling at ~700 rpm** — because nothing had subscribed, so no notification
had ever been requested. Their passive read could not succeed by construction.

**Our direct ring function call is a request**, so it does not have that problem. This is a
positive signal for our approach and a caution against copying theirs.

### 2.2 The JS app environment, RHMI and BMWRemoting

- **RHMI / BMWRemoting** (`BMWRemotingServer`, `rhmi_*`, `am_*`, `cds_*` over the Etch protocol) is
  the **phone-side** API: an external client connects over BCL/Bluetooth/USB and drives an app in
  the car. Documented at [BMWConnectedAnalysis](https://bimmergestalt.github.io/BMWConnectedAnalysis/)
  (generations ID4-ID6) and implemented in [`BimmerGestalt/AAIdrive`](https://github.com/BimmerGestalt/AAIdrive).
  It is **the same CDS data** we already have in-process, reached the long way round, and it adds
  no vehicle signal we cannot already read. For a plugin running *inside* the unit it is strictly
  worse: it needs authentication (`sas_certificate`/`sas_login`) and a transport.
- **CarAPI** ([docs](https://bimmergestalt.github.io/BMWConnectedAnalysis/carapi/)) is an Android
  intent/ContentProvider system for "BMW Connected Ready" phone apps (Spotify etc.). It is
  **phone-side only and exposes no vehicle data** — purely app registration, certificates and RHMI
  resources. Not useful to us.
- **`api.startJSApp`** (CDS ident 119) is the only handle on the JS app environment I found. It is
  **reported unavailable on our car** and returns an error on the reference car. I found **no**
  documentation of a JS app environment on NBT Evo exposing vehicle data beyond CDS.
  **Not a lead.**
- **`HMIControl` (FBlock `0xCF`) has `CPluginLoad` `0xC32` and `CPluginUnload` `0xC33`** — ring
  functions for plugin lifecycle. Noted because it bears on plugin loading, not on data.

---

## 3. MOST FBlock / function documentation

This is the strongest result of the pass.

### 3.1 The source

[`herrbimmer/IDEmu`](https://github.com/herrbimmer/IDEmu) is a BMW iDrive head-unit emulator that
runs original head-unit software in QEMU. It ships two data files:

- `idemu/data/hmi_most_map.json` (84 KB): **`devices`** = 173 FBlock/instance → group-name entries,
  and **`functions`** = 87 groups → {FktID → function class name}.
- `idemu/data/hmi_property_defaults.json`: 70 stub payloads keyed `fblock:inst:fkt`, which give
  **payload lengths**.

**Provenance.** The generator is `tools/hmi_most_map.py`, whose docstring (Portuguese) says the map
is *"extraído do HmiMain3D do SWFL (somente análise)"* and explains the method: each HMI MOST
device `CPxy<Group>` constructs one member object per function in a constructor and elsewhere calls
`init(member = this+offset, this, FktID)`; matching the two by offset yields class → FktID. It
reads vtable relocations (`_ZTVN...CPxy<Group>...`) with pyelftools and capstone. `NOTICE` states
the data tables *"are interface descriptions written down while analysing such files; they contain
names, ids and numbers, not program code."*

**Generation: NBT Evo.** `docs/NBT_PROFILES.md` is titled "NBT Evo HMI shim profiles" and pins the
firmware to `swfl_00002720.bin.007_051_002` (24-03) and `.006_017_006` (18-03), with `HmiMain3D`
SHA-256s in `idemu/data/known_hmi.json`. This is **our generation** — the single most important
qualification in this document.

This is the same method robbo73 applied by hand to `CPxyVehicle`, automated across all 87 groups,
and the two **agree independently** that `CActualValueTorque2` is a `CPxyVehicle` member.

### 3.2 Validation against our own measurements — read this first

I checked the map against the two decodes we established on our own car by measurement, and
against a third party's live on-car read. Note the map stores FBlock in **decimal**; we write hex.

| Our measurement | Map says | Verdict |
| --- | --- | --- |
| FBlock `0x05` inst `00` fn `0xC09`, 8-byte reply, 4× BE uint16, decoded as tyre temperature against the HMI's own display | FBlock 5 = group `Vehicle`; fn `3081` (`0xC09`) = **`CTyreTemperature`** | **exact** |
| ...and its payload length | `hmi_property_defaults.json` `05:0:c09` = `0000000000000000` = **8 bytes** | **exact** |
| FBlock `0x52` inst `00` fn `0x440`, 23-byte reply decoded as GPS position **plus UTC date/time** | FBlock 82 (`0x52`) = group `Navigation`; fn `1088` (`0x440`) = **`CGPS_RawData`** | **exact** — and "raw data" explains why one function carries both position and clock |
| our `ring_map.json` `05.00` → device address `5000` | robbo73's live on-car read: *"Internal device address: 20480 / 0x5000. FBlock ID: 5 / 0x05; instance: 0. Engine-speed function ID: 3280 / 0x0cd0"* | **exact**, and independently confirms `0xCD0` = engine speed |

Four exact hits across three independent parties, two of them on our own car. I consider the map
reliable for NBT Evo.

**Caveat:** it was derived from a BMW NBT Evo firmware build, not the Supra's `NBTevo_T20454I`.
Function IDs are protocol-level and should be shared, but **which** functions a given car answers
is per-variant. Our own ring scan saw 113 functions advertised on `05.00` where the firmware map
lists 179 — consistent with a variant subset, which is the expected relationship.

### 3.3 FBlock `0x05` "Vehicle" — all 179 functions

We have measured one of these (`0xC09`). High-value rows for us:

- **Engine:** `0xCD0` `CEngineSpeed2` (rpm), `0xCD1` `CActualValueTorque2` (Nm),
  `0xCB8` `CEngineTemperature`, `0xCE8` `COilTemperature`, `0xCC3` `CInjectionVolume`,
  `0x22B` `CEngineStatus`, `0x22E`/`0x22F` `COilDipstick`/`2`, `0xC77` `CWheelTorque`,
  `0xD17` `CDisplayWaterInjection`
- **Sports Displays feed:** `0xC7A` `CVehicleDynamicEngineScaling`, `0xC7B` `CVehicleDynamicEngine`
- **Chassis dynamics (a time-attack telemetry suite):** `0x500` `CAccelerationVehicle`,
  `0x501` `CAngularVelocity`, `0x622` `CLongitudinalAccelerationMassCenter`,
  `0x623` `CLateralAccelerationMassCenter`, `0x624` `CYawVelocityVehicle`,
  `0x627` `CYawVelocityVehicleRaw`, `0x620` `CSteeringAngleDriver`,
  `0x50D` `CFrontAxleSteeringAngle`, `0xCA1`/`0xCA2` `CWheeltravel`/`Rear`,
  `0x628` `CGradientRoadway`, `0xCDC` `CVehicleMass`
- **Driveline:** `0x228` `GearBox`, `0xCC2` `CGearIndicator`, `0xCD4` `CSwitchClutch2`,
  `0xCD3` `CAngleAcceleratorPedal2`
- **Tyres:** `0xC02` `CTyrePressure`, `0xC18` `CTyreState`, `0xCFA` `CTargetTyrePressure`

| FktID | dec | function class | stub payload len (IDEmu) |
| --- | --- | --- | --- |
| `0x200` | 512 | `CChassisControl` |  |
| `0x210` | 528 | `CHandBrakeLight` |  |
| `0x21F` | 543 | `CTerminalStatus` |  |
| `0x220` | 544 | `CClampStatus` |  |
| `0x221` | 545 | `CarSpeed` |  |
| `0x222` | 546 | `Dimmer` |  |
| `0x224` | 548 | `CIgnitionKey` |  |
| `0x227` | 551 | `CDippedBeam` |  |
| `0x228` | 552 | `GearBox` |  |
| `0x229` | 553 | `CDrivingCondition` |  |
| `0x22B` | 555 | `CEngineStatus` |  |
| `0x22C` | 556 | `CReverseGear` |  |
| `0x22D` | 557 | `CCurrentUnitsStatus` |  |
| `0x22E` | 558 | `COilDipstick` |  |
| `0x22F` | 559 | `COilDipstick2` |  |
| `0x232` | 562 | `CPDCAcousticMessage` |  |
| `0x240` | 576 | `CTypeVehicle` |  |
| `0x241` | 577 | `CTypeCountry` |  |
| `0x409` | 1033 | `CParkingBrake2` |  |
| `0x410` | 1040 | `CEnergyStatus` |  |
| `0x420` | 1056 | `CErrorMemoryLock` |  |
| `0x500` | 1280 | `CAccelerationVehicle` |  |
| `0x501` | 1281 | `CAngularVelocity` |  |
| `0x50B` | 1291 | `CPercentageLongitudinalGradientRoadway` |  |
| `0x50C` | 1292 | `CActualValueTransverseGradientRoadway` |  |
| `0x50D` | 1293 | `CFrontAxleSteeringAngle` |  |
| `0x610` | 1552 | `RSE_Mid` |  |
| `0x620` | 1568 | `CSteeringAngleDriver` |  |
| `0x621` | 1569 | `CCarSpeed2` |  |
| `0x622` | 1570 | `CLongitudinalAccelerationMassCenter` |  |
| `0x623` | 1571 | `CLateralAccelerationMassCenter` |  |
| `0x624` | 1572 | `CYawVelocityVehicle` |  |
| `0x625` | 1573 | `CCheckSpeedInfo2` |  |
| `0x626` | 1574 | `CDrivingCondition2` |  |
| `0x627` | 1575 | `CYawVelocityVehicleRaw` |  |
| `0x628` | 1576 | `CGradientRoadway` |  |
| `0x701` | 1793 | `CVehiclePartType` |  |
| `0x702` | 1794 | `COperationWiperSwitch` |  |
| `0x720` | 1824 | `CLightStatus` |  |
| `0x721` | 1825 | `CPositionFoldingtopCabrioStatus` |  |
| `0x800` | 2048 | `CControlParkConsumer` | 1 bytes |
| `0x801` | 2049 | `CRequestParkConsumer` |  |
| `0x900` | 2304 | `CPowerFollowUpTime` | 2 bytes |
| `0x901` | 2305 | `CFollowUpTimeClampR` | 1 bytes |
| `0x902` | 2306 | `CVehicleState` |  |
| `0x920` | 2336 | `CSecondsCounterSysFct` |  |
| `0xC00` | 3072 | `CCurrentUnitsConfig` |  |
| `0xC01` | 3073 | `CTyresStatus` | 5 bytes |
| `0xC02` | 3074 | `CTyrePressure` |  |
| `0xC03` | 3075 | `CIDriveFASControl` |  |
| `0xC04` | 3076 | `CIDriveFASStatus` |  |
| `0xC06` | 3078 | `CLCDLuminance2` |  |
| `0xC09` | 3081 | `CTyreTemperature` | 8 bytes |
| `0xC0A` | 3082 | `CPowerConsumer` |  |
| `0xC0B` | 3083 | `CPowerSupplyState` |  |
| `0xC0C` | 3084 | `CStatusDriveVehicle` | 1 bytes |
| `0xC0D` | 3085 | `CSnowChainControl` |  |
| `0xC0E` | 3086 | `CSnowChainStatus` |  |
| `0xC0F` | 3087 | `CShadowingRoof` |  |
| `0xC10` | 3088 | `ConfigZV` |  |
| `0xC11` | 3089 | `CCurrentUnitsConfigExt` |  |
| `0xC12` | 3090 | `CCurrentUnitsStatusExt` |  |
| `0xC13` | 3091 | `CIDriveFASControlExt` |  |
| `0xC14` | 3092 | `CIDriveFASStatusExt` |  |
| `0xC15` | 3093 | `ConfigHK` |  |
| `0xC16` | 3094 | `CConfigZVExt` | 12 bytes |
| `0xC18` | 3096 | `CTyreState` | 12 bytes |
| `0xC19` | 3097 | `Sunblind` |  |
| `0xC1A` | 3098 | `CChildSafetyLock` |  |
| `0xC1B` | 3099 | `CFunctionConsumer` |  |
| `0xC1C` | 3100 | `CA4AFDRControl` |  |
| `0xC1E` | 3102 | `CNewCurrentUnitsConfigExt` |  |
| `0xC1F` | 3103 | `CNewCurrentUnitsStatusExt` | 12 bytes |
| `0xC20` | 3104 | `CConfigDWA` | 8 bytes |
| `0xC21` | 3105 | `Sunroof2` |  |
| `0xC22` | 3106 | `CLongitudinalGradientRoadway` |  |
| `0xC23` | 3107 | `COffroadMeter` |  |
| `0xC31` | 3121 | `CDayNight_ChangeOver` | 1 bytes |
| `0xC35` | 3125 | `ConfigLM` | 8 bytes |
| `0xC36` | 3126 | `CConfigLMExt` |  |
| `0xC38` | 3128 | `CConfigLMExt2` | 12 bytes |
| `0xC3A` | 3130 | `CRangeCalculation` |  |
| `0xC3B` | 3131 | `CRangeCalculation2` |  |
| `0xC50` | 3152 | `CConfigSMFAMode` | 1 bytes |
| `0xC51` | 3153 | `CConfigSMFAModeExt` |  |
| `0xC6F` | 3183 | `CM_DriveTwoAudibleMessage` |  |
| `0xC72` | 3186 | `CM_DriveTwo` |  |
| `0xC73` | 3187 | `CVehicleDynamic` |  |
| `0xC74` | 3188 | `CVehicleDynamicConfig` |  |
| `0xC75` | 3189 | `CChassisNumber` | 7 bytes |
| `0xC76` | 3190 | `CDisplayStatusDSC` |  |
| `0xC77` | 3191 | `CWheelTorque` |  |
| `0xC78` | 3192 | `CStatePushButtonDSC` |  |
| `0xC79` | 3193 | `CVehicleDynamicConfigExt` |  |
| `0xC7A` | 3194 | `CVehicleDynamicEngineScaling` |  |
| `0xC7B` | 3195 | `CVehicleDynamicEngine` |  |
| `0xC7C` | 3196 | `CVehicleDynamicSwitchHMI` |  |
| `0xC80` | 3200 | `CRemoteControlDoor` |  |
| `0xC81` | 3201 | `CRemoteControlSignals` |  |
| `0xC82` | 3202 | `ZVStatus` |  |
| `0xC83` | 3203 | `CVehicleDoorSwitchState` |  |
| `0xC85` | 3205 | `CIgnitionKeyControl` |  |
| `0xC90` | 3216 | `CTrailerStatus` |  |
| `0xC91` | 3217 | `CTrailerStatus2` |  |
| `0xCA0` | 3232 | `CMileageKM` |  |
| `0xCA1` | 3233 | `CWheeltravel` |  |
| `0xCA2` | 3234 | `CWheeltravelRear` |  |
| `0xCAD` | 3245 | `COccupyingSeatPS` |  |
| `0xCAE` | 3246 | `CColorSwitch` | 11 bytes |
| `0xCB0` | 3248 | `CTeleServiceBatteryGuardTrigger` |  |
| `0xCB1` | 3249 | `CBeltLockSeatOccupancyPS` |  |
| `0xCB2` | 3250 | `CValueSpeedIndicator` |  |
| `0xCB5` | 3253 | `CHandBrake` |  |
| `0xCB8` | 3256 | `CEngineTemperature` |  |
| `0xCBD` | 3261 | `Sunroof` |  |
| `0xCC0` | 3264 | `A4ALids` |  |
| `0xCC2` | 3266 | `CGearIndicator` |  |
| `0xCC3` | 3267 | `CInjectionVolume` |  |
| `0xCC4` | 3268 | `CTypeClassPerformance` |  |
| `0xCC6` | 3270 | `CSeatOccupancy` |  |
| `0xCC8` | 3272 | `CIntensityRain` |  |
| `0xCCA` | 3274 | `Indicate` |  |
| `0xCCF` | 3279 | `CA4ADriverBrake` |  |
| `0xCD0` | 3280 | `CEngineSpeed2` |  |
| `0xCD1` | 3281 | `CActualValueTorque2` |  |
| `0xCD3` | 3283 | `CAngleAcceleratorPedal2` |  |
| `0xCD4` | 3284 | `CSwitchClutch2` |  |
| `0xCD5` | 3285 | `CRequestSpeed` |  |
| `0xCD7` | 3287 | `CPushButtonMSA2` |  |
| `0xCD8` | 3288 | `CBeltContacts2` |  |
| `0xCD9` | 3289 | `Battery2` |  |
| `0xCDA` | 3290 | `CStateDisplayedCCMessage` |  |
| `0xCDB` | 3291 | `CTractionRequirementRecognition` |  |
| `0xCDC` | 3292 | `CVehicleMass` |  |
| `0xCDD` | 3293 | `CKeySearchRequest` |  |
| `0xCDE` | 3294 | `CKeySearchState` |  |
| `0xCDF` | 3295 | `CSpeedLimitChangeWarning` |  |
| `0xCE0` | 3296 | `CA4AWindowRegulatorPSD` |  |
| `0xCE1` | 3297 | `CA4AWindowRegulatorDRD` |  |
| `0xCE2` | 3298 | `CA4AWindowRegulatorDRDR` |  |
| `0xCE3` | 3299 | `CA4AWindowRegulatorPSDR` |  |
| `0xCE4` | 3300 | `SCRState` |  |
| `0xCE5` | 3301 | `CTeleServiceHVBatteryGuardTrigger` |  |
| `0xCE6` | 3302 | `CVZAAvailability` |  |
| `0xCE7` | 3303 | `CHighSpeedCarAccessState` |  |
| `0xCE8` | 3304 | `COilTemperature` |  |
| `0xCE9` | 3305 | `CStateVirtualBattery` |  |
| `0xCEA` | 3306 | `CSHDConfiguration` |  |
| `0xCEB` | 3307 | `SHDState` |  |
| `0xCEC` | 3308 | `CFESDriveDynamics` |  |
| `0xCED` | 3309 | `CFESInterior` |  |
| `0xCEE` | 3310 | `CFESDriveStrategy` |  |
| `0xCEF` | 3311 | `CFESDisplay` |  |
| `0xCF0` | 3312 | `CFESVehicleDynamicSwitchHMI` |  |
| `0xCF1` | 3313 | `CDSCSwitchHMI` |  |
| `0xCF2` | 3314 | `MSystems` |  |
| `0xCF3` | 3315 | `CM_DriveTwo2` |  |
| `0xCF7` | 3319 | `CIDriveFASControlExt2` |  |
| `0xCF8` | 3320 | `CIDriveFASStatusExt2` |  |
| `0xCF9` | 3321 | `CDACControl` |  |
| `0xCFA` | 3322 | `CTargetTyrePressure` | 8 bytes |
| `0xCFB` | 3323 | `CWinterTyre` | 12 bytes |
| `0xCFC` | 3324 | `CSummerTyre` | 12 bytes |
| `0xCFD` | 3325 | `CRearAxleTyre` | 12 bytes |
| `0xCFE` | 3326 | `CFrontAxleTyre` |  |
| `0xCFF` | 3327 | `CAvailableTypeTyreList` |  |
| `0xD00` | 3328 | `CChassisControl2` |  |
| `0xD01` | 3329 | `CStateStandstillFunctions` |  |
| `0xD02` | 3330 | `PWFCKM` |  |
| `0xD05` | 3333 | `CStateMDriveButtonMiko` |  |
| `0xD06` | 3334 | `CValueSpeedIndicator2` |  |
| `0xD08` | 3336 | `CConfigZVExt2` |  |
| `0xD09` | 3337 | `CIDriveFASExt` |  |
| `0xD12` | 3346 | `CConfigZVExt3` |  |
| `0xD13` | 3347 | `CIDriveFASControlExt3` |  |
| `0xD14` | 3348 | `CIDriveFASExt2` |  |
| `0xD15` | 3349 | `CConfigLM2` |  |
| `0xD17` | 3351 | `CDisplayWaterInjection` |  |
| `0xD19` | 3353 | `CColorSwitch2` |  |


### 3.4 FBlock `0xE0` "KombiInterface" — all 62 functions

The instrument-cluster interface. Of note: `0xC10` `CVehicleDynamicHistoryTable`,
`0x512` `CRangeTankStatus`, `0x514` `CStopwatch`, the `CBordcomputer*` set, and the
`CConsumptionValue*` set.

**Warning, carried over from IDEmu's own notes** (`hmi_property_defaults.json` `_doc`): do **not**
feed `0xE0`/`0x200` (`CNewCCMessage`) or `0x303` (`CCBSServiceHint`) — *"sao eventos; um payload
longo o bastante para ser aceito vira uma mensagem CC falsa e derruba o HMI"* (they are events; a
payload long enough to be accepted becomes a false Check Control message and brings down the HMI).
That is about **writing**, but it marks these two as functions to treat carefully.

| FktID | dec | function class |
| --- | --- | --- |
| `0x200` | 512 | `CNewCCMessage` |
| `0x203` | 515 | `CRequestCCMsg` |
| `0x204` | 516 | `CCRolle` |
| `0x205` | 517 | `CCCRolleID` |
| `0x300` | 768 | `CCBSDataServiceList` |
| `0x302` | 770 | `CRequestCBSServiceHint` |
| `0x303` | 771 | `CCBSServiceHint` |
| `0x305` | 773 | `CConsumptionValueECOa` |
| `0x306` | 774 | `CConsumptionValueECOb` |
| `0x307` | 775 | `CConsumptionValueECOc` |
| `0x308` | 776 | `CConsumptionValueRegularA` |
| `0x30A` | 778 | `CConsumptionValueRegularC` |
| `0x3AB` | 939 | `CConsumptionAverageElectricVehicle` |
| `0x500` | 1280 | `CActiveCCMessage` |
| `0x501` | 1281 | `CExtendedCCMessage` |
| `0x502` | 1282 | `CMenuCCMessage` |
| `0x503` | 1283 | `CStandardCCMessage` |
| `0x504` | 1284 | `CKombiExternalDisplay` |
| `0x505` | 1285 | `COperationBordcomputer` |
| `0x506` | 1286 | `Timer` |
| `0x507` | 1287 | `CBordcomputerArrival` |
| `0x508` | 1288 | `TimeDate` |
| `0x509` | 1289 | `CBordcomputerAverage` |
| `0x510` | 1296 | `CBordcomputerTravelStart` |
| `0x511` | 1297 | `CBordcomputerTravelData` |
| `0x512` | 1298 | `CRangeTankStatus` |
| `0x514` | 1300 | `CStopwatch` |
| `0x515` | 1301 | `CShowTimeDate` |
| `0x516` | 1302 | `CUnitSpeedSpeedometer` |
| `0x517` | 1303 | `CCalculatedNaviKI` |
| `0x518` | 1304 | `ECORange` |
| `0x543` | 1347 | `CBordcomputerStatus2` |
| `0x550` | 1360 | `CBordcomputerElectricData` |
| `0x601` | 1537 | `CAutomaticServiceCallTrigger` |
| `0x602` | 1538 | `CAutomaticServiceCallTriggerExt` |
| `0x700` | 1792 | `CBOSExternalDisplay` |
| `0x701` | 1793 | `CTerminCBS` |
| `0x702` | 1794 | `CKombiSelection` |
| `0x722` | 1826 | `CAudibleRequestInstrument` |
| `0x723` | 1827 | `CReceiptInstrumentRequest` |
| `0xC10` | 3088 | `CVehicleDynamicHistoryTable` |
| `0xC11` | 3089 | `CVehicleDynamicHistoryTableConfig` |
| `0xC37` | 3127 | `TimerExt` |
| `0xC39` | 3129 | `CDisplayElectricalPowerDistribution` |
| `0xC3A` | 3130 | `CDisplayRangeElectricVehicle` |
| `0xC3D` | 3133 | `CRouteDestinationElectricHybrid` |
| `0xC3E` | 3134 | `CRangeMapInformation` |
| `0xC42` | 3138 | `CDrivingStyleCenterIcon` |
| `0xC95` | 3221 | `CDrivingStyleDisplay` |
| `0xC96` | 3222 | `CDisplayMileageSailing` |
| `0xC97` | 3223 | `CECORangeWon` |
| `0xC98` | 3224 | `CAlwaysOpenTimerZIN` |
| `0xC99` | 3225 | `CAlwaysOpenTimerReset` |
| `0xC9A` | 3226 | `CWelcomeAnimation` |
| `0xCA0` | 3232 | `CEfficiencyValueElectricVehicle1` |
| `0xCA1` | 3233 | `CEfficiencyValueElectricVehicle2` |
| `0xCA2` | 3234 | `CEfficiencyValueElectricVehicle3` |
| `0xCA3` | 3235 | `CEfficiencyValueHybrid1` |
| `0xCA5` | 3237 | `CEfficiencyValueHybrid3` |
| `0xCA6` | 3238 | `CHUDSelection2` |
| `0xCA7` | 3239 | `CKombiSelection2` |
| `0xCA8` | 3240 | `CKombiSelectionAvailability` |


### 3.5 Our 111 ring pairs, named

Cross-referencing our `docs/ring/ring_map.json` against the firmware map: **72 of 111 match on
FBlock *and* instance**, and **102 of 111** are named at FBlock level. The 9 unknowns
(`02.00`, `04.00`, `07.11`, `0F.00`, `10.01`, `CA.00`, `CC.00`, `EB.01`, `F0.01`) are not in the
firmware map at all — **INFERENCE:** these are likely low-level MOST infrastructure blocks
(NetBlock/NetworkMaster-class) or Supra-specific; settled by reading their `0x000` `CFBlockIDs`
function.

| FBlock.inst (hex) | device addr | group (NBT Evo firmware) | match | functions in group |
| --- | --- | --- | --- | --- |
| `02.00` | `1001` | (not in firmware map) | none |  |
| `03.00` | `1015` | ConnectionMaster | FBlock+instance | 6 |
| `04.00` | `1005` | (not in firmware map) | none |  |
| `05.00` | `5000` | Vehicle | FBlock+instance | 179 |
| `06.37` | `0101` | Diagnosis | FBlock+instance | 2 |
| `06.63` | `101E` | Diagnosis | FBlock+instance | 2 |
| `06.F0` | `1002` | Diagnosis | FBlock+instance | 2 |
| `06.F2` | `1002` | Diagnosis | FBlock+instance | 2 |
| `06.FA` | `1002` | Diagnosis | FBlock only | 2 |
| `07.11` | `2005` | (not in firmware map) | none |  |
| `0F.00` | `1001` | (not in firmware map) | none |  |
| `10.01` | `2023` | (not in firmware map) | none |  |
| `15.02` | `5000` | ControlElementsMFL | FBlock+instance | 8 |
| `15.0C` | `5000` | CECenterStack | FBlock+instance | 6 |
| `15.11` | `5000` | CEFondCommander | FBlock+instance | 2 |
| `20.00` | `1016` | AudioMaster | FBlock+instance | 24 |
| `22.02` | `0101` | AudioAmplifier | FBlock+instance | 3 |
| `23.03` | `1018` | HeadPhoneAmplifier | FBlock only | 12 |
| `24.0C` | `202F` | AuxiliaryInput | FBlock+instance | 146 |
| `24.0D` | `202E` | AuxiliaryInput | FBlock+instance | 146 |
| `24.0E` | `2029` | AuxiliaryInput | FBlock+instance | 146 |
| `24.0F` | `202C` | AuxiliaryInput | FBlock+instance | 146 |
| `24.26` | `202A` | AuxiliaryInput | FBlock+instance | 146 |
| `24.40` | `2032` | AuxiliaryInput | FBlock+instance | 146 |
| `24.41` | `2026` | AuxiliaryInput | FBlock+instance | 146 |
| `24.42` | `2025` | AuxiliaryInput | FBlock+instance | 146 |
| `24.50` | `2034` | AuxiliaryInput | FBlock+instance | 146 |
| `24.53` | `2035` | AuxiliaryInput/AuxiliaryInputAnalog | FBlock only | 146 |
| `24.60` | `2028` | AuxiliaryInput | FBlock+instance | 146 |
| `24.63` | `2031` | AuxiliaryInput | FBlock+instance | 146 |
| `24.70` | `202B` | AuxiliaryInput | FBlock+instance | 146 |
| `24.80` | `2027` | AuxiliaryInput | FBlock+instance | 146 |
| `24.90` | `2024` | AuxiliaryInput | FBlock+instance | 146 |
| `32.01` | `2033` | MultiMediaPlayer | FBlock+instance | 60 |
| `40.01` | `101A` | AmFmTuner | FBlock only | 30 |
| `44.01` | `201F` | SatRadio | FBlock+instance | 81 |
| `50.01` | `203F` | Telephone | FBlock+instance | 44 |
| `50.02` | `203E` | Telephone | FBlock+instance | 44 |
| `50.03` | `203E` | Telephone | FBlock+instance | 44 |
| `50.04` | `203E` | Telephone | FBlock+instance | 44 |
| `51.01` | `2042` | GeneralPhoneBook | FBlock only | 50 |
| `52.00` | `2021` | Navigation | FBlock+instance | 304 |
| `54.00` | `203C` | Bluetooth | FBlock+instance | 27 |
| `6F.01` | `100D` | Monitor | FBlock+instance | 8 |
| `71.00` | `5000` | Climate | FBlock+instance | 44 |
| `A0.01` | `2040` | WLAN | FBlock+instance | 14 |
| `BE.01` | `2050` | Browser | FBlock+instance | 100 |
| `C0.01` | `5000` | CANDevicesASD/CANDevicesAmenity/CANDevicesCSM/CANDevicesDriverAssistance/CANDevicesHybrid/CANDevicesParkingFunctions/CANDevicesRR/CANDevicesSpecialVehicle | FBlock only | 50 |
| `C0.03` | `5000` | CANDevicesParkingFunctions | FBlock+instance | 50 |
| `C0.05` | `5000` | CANDevicesHybrid | FBlock+instance | 36 |
| `C0.06` | `5000` | CANDevicesASD/CANDevicesAmenity/CANDevicesCSM/CANDevicesDriverAssistance/CANDevicesHybrid/CANDevicesParkingFunctions/CANDevicesRR/CANDevicesSpecialVehicle | FBlock only | 50 |
| `C0.07` | `5000` | CANDevicesSpecialVehicle | FBlock+instance | 1 |
| `C0.08` | `5000` | CANDevicesASD | FBlock+instance | 2 |
| `C0.09` | `5000` | CANDevicesCSM | FBlock+instance | 11 |
| `C0.0A` | `5000` | CANDevicesAmenity | FBlock+instance | 41 |
| `C1.01` | `2030` | MPEG_TS_Decoder | FBlock+instance |  |
| `C5.01` | `201E` | TouchCommandInterface | FBlock only | 4 |
| `C9.00` | `5000` | Services | FBlock+instance | 4 |
| `CA.00` | `2023` | (not in firmware map) | none |  |
| `CC.00` | `5000` | (not in firmware map) | none |  |
| `CD.01` | `2021` | NavigationInfo | FBlock+instance | 14 |
| `CD.03` | `5000` | NavigationInfo | FBlock+instance | 14 |
| `CE.02` | `2058` | ISpeech | FBlock+instance | 57 |
| `CE.05` | `2058` | ISpeechTTS | FBlock+instance | 12 |
| `CF.01` | `2023` | HMIControl | FBlock+instance | 38 |
| `D1.01` | `5000` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.02` | `1009` | SystemFunctionPowerMode | FBlock+instance | 8 |
| `D1.04` | `101B` | SystemFunctionFollowingMaster | FBlock+instance | 2 |
| `D1.05` | `2021` | SystemFunctionSWT | FBlock+instance | 3 |
| `D1.06` | `2012` | SystemFunctionSWTActivationList | FBlock+instance | 1 |
| `D1.09` | `1023` | SystemFunctionCSM | FBlock+instance | 2 |
| `D1.20` | `2016` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.21` | `201B` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.22` | `2017` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.23` | `2019` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.24` | `201A` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.25` | `201C` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.26` | `2023` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.28` | `201D` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.29` | `2018` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.48` | `5000` | SystemFunctionCSM/SystemFunctionFollowingMaster/SystemFunctionPIA/SystemFunctionPowerMode/SystemFunctionSWT/SystemFunctionSWTActivationList/SystemFunctionTimeManager/SystemFunctionVehicleState/SystemFunctionZIN | FBlock only | 21 |
| `D1.50` | `2014` | SystemFunctionPIA | FBlock+instance | 21 |
| `D1.A0` | `200D` | SystemFunctionTimeManager | FBlock+instance | 11 |
| `D3.01` | `202D` | MassStorageControl | FBlock only | 16 |
| `D4.01` | `2010` | SWUpdate | FBlock only | 18 |
| `D4.63` | `200E` | SWUpdate | FBlock only | 18 |
| `D7.01` | `2006` | VideoConnectionMaster | FBlock only | 7 |
| `D8.01` | `2007` | VideoSink | FBlock+instance | 18 |
| `D9.01` | `2003` | EarlyVideoControl | FBlock only | 4 |
| `DA.01` | `2020` | MapControl | FBlock+instance | 70 |
| `DA.02` | `2020` | MapControl | FBlock+instance | 70 |
| `DB.01` | `2021` | TiTelematics | FBlock+instance | 57 |
| `DC.01` | `2056` | DataComIP | FBlock+instance | 18 |
| `DD.01` | `2051` | DUMM | FBlock+instance | 55 |
| `DD.03` | `2057` | DUMM | FBlock+instance | 55 |
| `DE.01` | `2049` | TelematikTCU | FBlock+instance | 30 |
| `DE.EC` | `5000` | TelematicAssistECall | FBlock+instance | 7 |
| `DF.01` | `2045` | TeleX/TeleXTPL | FBlock only | 30 |
| `DF.03` | `5000` | TeleXTPL | FBlock+instance | 2 |
| `DF.05` | `5000` | TeleX/TeleXTPL | FBlock only | 30 |
| `E0.01` | `5000` | KIListBasic/KombiInterface | FBlock only | 62 |
| `E0.02` | `5000` | KIListBasic | FBlock+instance | 2 |
| `E2.01` | `5000` | CameraNightVisionL/CameraRearView/CameraSideView/CameraTopView | FBlock only | 3 |
| `E2.05` | `5000` | CameraTopView | FBlock+instance | 3 |
| `E2.06` | `5000` | CameraSideView | FBlock+instance | 3 |
| `E4.01` | `1017` | SoundApplications | FBlock only | 2 |
| `E5.03` | `5000` | CentralControlSystem35up | FBlock+instance | 9 |
| `E5.05` | `5000` | CentralControlSystem35up | FBlock+instance | 9 |
| `EB.01` | `2015` | (not in firmware map) | none |  |
| `ED.01` | `2038` | PIM | FBlock only | 34 |
| `F0.01` | `1014` | (not in firmware map) | none |  |


### 3.6 Published MOST FBlock tables elsewhere

I looked for conventional published tables and **did not find a useful one**. The generic
[MOST Bus](https://en.wikipedia.org/wiki/MOST_Bus) and
[BMW iDrive](https://en.wikipedia.org/wiki/BMW_iDrive) references cover physical layer and product
history only. [`piersholt/wilhelm-docs`](https://github.com/piersholt/wilhelm-docs) is **I/K-Bus**,
an older and unrelated bus. [Modern Day Mods](https://forums.moderndaymods.com/t/most-bus-details-per-vehicle/80)
covers which cars have MOST, not function IDs. **The IDEmu map is better than anything published
in the usual places, by a wide margin**, because it is derived from the firmware rather than
observed from outside.

---

## 4. The NBT Evo modding scene

| Project | Generation | How it gets vehicle data | Reads anything we cannot? |
| --- | --- | --- | --- |
| [`MGD4096/IDRIVE_GAUGE_APP`](https://github.com/MGD4096/IDRIVE_GAUGE_APP) | **NBT Evo ID5/ID6** + EntryNav2 | **CDS only** | **No — but it ships working coolant, oil, g-meter, gear, power and torque gauges purely from CDS.** Best payload reference found; see §1.4 |
| [`Sq00ky/Supra-iDrive6-Android-Auto`](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto) (NBT-AAD, by nanaisu) | **NBT Evo, J29/A90 Supra — our exact car** | CDS (`driving.gear`, `driving.mode`, `driving.mode35up`, `driving.DSCActive`, `sensors.PDCStatus`, `hmi.graphicalContext`, `vehicle.dayNightChangeOver`, `communication.callStatus0/1`), plus DSI/`DSYSMOST` | No engine data — it is an Android Auto host. Valuable as the reference for CDS parsing and `bmw::PluginApp` on our car |
| [`robbo73/BMW-NBT-Evo-Project`](https://github.com/robbo73/BMW-NBT-Evo-Project) | **NBT Evo**, F-series M140i (B58) | Static analysis of `libhmiremoting.so` + `HmiMain3D`; CDS intended | No live data yet — **"Live RPM has not been demonstrated"**. But its static analysis is the best published, and it is the source of the 263-name catalogue and the `CPxyVehicle` architecture |
| [`herrbimmer/IDEmu`](https://github.com/herrbimmer/IDEmu) | CIC, ID5/**ID6 (NBT Evo)**, ID7/ID8 | N/A — emulator; **feeds** MOST and CAN to the HMI | N/A, but **supplies the FBlock/FktID map** and a bench to test ring calls against without a car |
| [`AramayisAntonyan/EntryNav2-Android-Auto-800x480`](https://github.com/AramayisAntonyan/EntryNav2-Android-Auto-800x480) | **EntryNav2** (F22, 800x480) — *not* NBT Evo | MOST tunnel with pending/busy retry; gauges | Different generation, so not directly portable. Its MOST-tunnel retry handling is relevant to the other agents' UDS work |
| [`Jiraiya43/EntryNav2-Android-Auto`](https://github.com/Jiraiya43/EntryNav2-Android-Auto) | EntryNav2 | upstream of the above | - |
| [`FreZZZeR/nbtevo-id6-apps`](https://github.com/FreZZZeR/nbtevo-id6-apps), [`nbtevo-diag`](https://github.com/FreZZZeR/nbtevo-diag) | NBT Evo ID6 | HSFZ/ENET intended | **No** — robbo73's review documents that `hsfz_send` always returns -1 and the worker/poll scheduling is TODO. Development migrated to iDriveDeck |
| [`BimmerGestalt/AAIdrive`](https://github.com/BimmerGestalt/AAIdrive) + [`IDriveConnectKit`](https://github.com/BimmerGestalt/IDriveConnectKit) + [`BMWConnectedAnalysis`](https://github.com/BimmerGestalt/BMWConnectedAnalysis) | ID4/ID5/ID6, **phone-side** | RHMI/BMWRemoting over Etch | No — same CDS data from outside. The reference for names and payloads |
| [`tom-pryor/nbtapps`](https://github.com/tom-pryor/nbtapps) | NBT Evo ID6 | N/A — app store/installer | N/A; distribution, not data |
| [`vandelayautollc/nbt-evo-toolkit`](https://github.com/vandelayautollc/nbt-evo-toolkit) | NBT Evo | coding/flashing/plugin notes | N/A |
| [`trevi020/rally_gear`](https://github.com/trevi020/rally_gear), [`BimmerGestalt/IDriveConnectAddons`](https://github.com/BimmerGestalt/IDriveConnectAddons) | ID4-ID6 phone-side | CDS via AAIdrive | No |
| `inotbarnacle/iDriveDeck` (this project) | NBT Evo ID6, A90 | CDS + MOST ring + UDS tunnel | — |

**Cross-generation note worth keeping.** Our own
[iDriveDeck issue #130](https://github.com/inotbarnacle/iDriveDeck/issues/130) records that
`idrive7-apps` reads a g-meter from bus signals named `statusLongitudinalAccelerationMassCenter`
and `statusLateralAccelerationMassCenter` on `de.bmw.infotainment.vehicle.CDS2`. That is
**ID7/MGU, a different generation and a different API** — but the names map one-to-one onto MOST
`Vehicle` `0x622` `CLongitudinalAccelerationMassCenter` and `0x623`
`CLateralAccelerationMassCenter`. BMW carried the signal naming across generations, which is
independent corroboration of the function map and a hint that ID7 signal lists are a useful
dictionary for NBT Evo FktIDs.

Non-English sources: IDEmu's tooling and notes are Portuguese (pt-BR) and its README has a
[pt-BR translation](https://github.com/herrbimmer/IDEmu/blob/main/README.pt-BR.md);
`IDRIVE_GAUGE_APP` is a Polish-authored project with Polish UI defaults. Both are mined above.

---

## 5. The three most promising untested leads

### Lead 1 — `0x05.00.CD0` `CEngineSpeed2`: engine rpm over the ring, request-free

The strongest lead in this document. Three independent confirmations that FBlock `0x05`,
instance `0x00`, function `0xCD0` is engine speed: IDEmu's firmware map names it `CEngineSpeed2`;
robbo73's **live on-car** read reports *"Engine-speed function ID: 3280 / 0x0cd0"* at
*"FBlock ID: 5 / 0x05; instance: 0"*, device `0x5000`; and our own `ring_map.json` already lists
`05.00` at device `5000`.

It is on the FBlock we have already called successfully (`0xC09`), so the transport is proven.
**INFERENCE:** the payload is a u16 — robbo73's reader reports *"Raw u16 samples"* from the
corresponding proxy's `+0x78`. Scale unknown; `engine.RPMSpeed` in CDS is plain 1/min, so
**INFERENCE:** the ring value is likely raw rpm or rpm×4. Settled in one read against the cluster.

Test: `--mfn 05.00.CD0.1`.

### Lead 2 — `0x05.00.CE8` `COilTemperature` and `0x05.00.CB8` `CEngineTemperature`

Same FBlock, same proven transport, no diagnostic request — so **immune to the dongle contention
that is refusing 94% of our UDS reads**. This would move oil and coolant temperature off the
fragile tunnel entirely. `engine.temperature` via CDS already gives both, but these are the
ring-native sources, likely at higher cadence and without CDS's oil-`0` placeholder problem.

Also worth the same session, all on `05.00`: `0xCC3` `CInjectionVolume` (an instantaneous fuel
quantity, which `engine.consumption`'s wrapping counter is not), `0xCD1`
`CActualValueTorque2`, and `0xC7B` `CVehicleDynamicEngine`.

**Honest limit: no payload shape is published for any of these.** IDEmu's stub list covers only
the 70 functions its emulator had to fake, and none of the engine ones are in it. We get the
names and IDs; the byte layouts we must measure. The `0xC09` precedent (plain BE integers, simple
linear scaling) is a reasonable starting hypothesis.

### Lead 3 — dump `libhmiremoting.so` and `HmiMain3D` from our own car

Everything in §1 and §3 is derived from someone else's firmware. We have SSH to `hu-jacinto`.
Pulling our own `libhmiremoting.so` and running the published method against it gives:

- the **firmware-exact CDS property list for `NBTevo_T20454I`**, ending the guessing permanently
  (robbo73 documents the exact symbol and address: `CCdsPropertyFactory::CCdsPropertyFactory()`,
  and cross-checks via contiguous factory IDs);
- our own `CPxy<Group>` → FktID map via [`IDEmu tools/hmi_most_map.py`](https://github.com/herrbimmer/IDEmu/blob/main/tools/hmi_most_map.py),
  which runs offline on `HmiMain3D` with pyelftools and capstone and needs no car time;
- per-property payload formatters: `CCdsPropertyEngineTorque::onStatus` formats `{"torque":%hd}`,
  so the format strings in that library give the exact JSON shape and integer width of **all 263
  properties** — which would close the "199 available, 3 payloads read" gap in one offline pass.

This is pure offline work on files we can already fetch, with no car session at risk. Of the three
leads it is the one that scales.

**Honourable mention — the untested CDS names.** Only three exist (§1.2), and the one worth a
retry is `navigation.GPSRawData` (ident 700), which we previously tested only in
IDriveConnectKit's misspelled `navigation_GPSRawData` form. Also `hmi.speedlock` and
`comfort.seatMassageRR`. None is engine data.

---

## 6. What I could not find — stated plainly

- **No CDS property for any missing signal.** Not a search gap; see §1.3.
- **No published payload shapes for the `Vehicle` FBlock engine functions.** Names and FktIDs only.
- **No `/dev/shmem` or QNX message-pass vehicle-data producer.** I found shared memory used for
  video IPC inside one project, and no documented shared-memory interface carrying vehicle signals.
  **INFERENCE:** on this platform vehicle data reaches the HMI through the MOST proxy objects
  rather than a shared-memory blackboard; the `CPxyVehicle` architecture in §2.1 supports this.
  Settled by looking for the DSI/service-broker channel names in `libhmiremoting.so`.
- **No "Car Data" or "Vehicle Information" service distinct from CDS.** The names in BMW's
  documentation that sound like separate services resolve to CDS or to phone-side RHMI.
- **No evidence that a JS app environment on NBT Evo exposes more than CDS.**
- **No D-Bus on this platform.** It is QNX; the IPC is DSI/service-broker and MOST, not D-Bus.
  I found no D-Bus interface in any source.
- **`cds.apiRegistry` is not a property registry** — stated by a commenter (Hyuria) on
  [issue #130](https://github.com/inotbarnacle/iDriveDeck/issues/130). It is reported available on
  our car, so it is tempting; it will not enumerate properties for us.
- **No FBlock table in the conventional published literature.** See §3.6.
- I could not determine **where on the head unit** hufman read the 159 extra names in 2025; the
  commit message says only "from idrive headunit" and carries no notes. robbo73's independent work
  makes `libhmiremoting.so` the near-certain answer.

---

## 7. Source index

| Source | Generation | URL |
| --- | --- | --- |
| IDriveConnectKit `CDSProperty.kt` (266 names + idents) | ID4-ID6 | https://github.com/BimmerGestalt/IDriveConnectKit/blob/master/core/src/commonMain/kotlin/io/bimmergestalt/idriveconnectkit/CDSProperty.kt |
| BMWConnectedAnalysis CDS payloads | ID4-era NBT | https://bimmergestalt.github.io/BMWConnectedAnalysis/cds/ |
| BMWConnectedAnalysis CarAPI | ID4-ID6, phone-side | https://bimmergestalt.github.io/BMWConnectedAnalysis/carapi/ |
| robbo73 CDS catalogue (263 from `libhmiremoting.so`) | **NBT Evo** | https://github.com/robbo73/BMW-NBT-Evo-Project/blob/main/docs/2026-11-27-cds-property-catalog.md |
| robbo73 Sports Displays / `CPxyVehicle` trace | **NBT Evo** | https://github.com/robbo73/BMW-NBT-Evo-Project/blob/main/docs/2026-11-20-sports-displays-review.md |
| robbo73 live proxy/function-block read (`0xCD0`) | **NBT Evo** | https://github.com/robbo73/BMW-NBT-Evo-Project/blob/main/docs/2026-11-19-property-state-vehicle-results.md |
| IDEmu FBlock/FktID map | **NBT Evo** | https://github.com/herrbimmer/IDEmu/blob/main/idemu/data/hmi_most_map.json |
| IDEmu map generator (method + provenance) | **NBT Evo** | https://github.com/herrbimmer/IDEmu/blob/main/tools/hmi_most_map.py |
| IDEmu stub payload lengths | **NBT Evo** | https://github.com/herrbimmer/IDEmu/blob/main/idemu/data/hmi_property_defaults.json |
| IDEmu NBT Evo firmware pinning | **NBT Evo** | https://github.com/herrbimmer/IDEmu/blob/main/docs/NBT_PROFILES.md |
| IDRIVE_GAUGE_APP CDS payloads/units | **NBT Evo** + EntryNav2 | https://github.com/MGD4096/IDRIVE_GAUGE_APP/blob/main/src/cds_values.hpp |
| NBT-AAD CDS parser (A90 Supra) | **NBT Evo, A90** | https://github.com/Sq00ky/Supra-iDrive6-Android-Auto |
| EntryNav2 AA (MOST tunnel, gauges) | **EntryNav2 — not NBT Evo** | https://github.com/AramayisAntonyan/EntryNav2-Android-Auto-800x480 |
| iDriveDeck issue #130 (our own prior art) | NBT Evo, A90 | https://github.com/inotbarnacle/iDriveDeck/issues/130 |
