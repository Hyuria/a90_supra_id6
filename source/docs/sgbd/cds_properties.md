# CDS (Car Data Service) property names on NBT Evo ID6 - A90 / NBTevo_T20454I

Static, offline analysis only. Nothing in this work touched the car, the head unit or the network.

Generated 2026-11-25.

## Headline

- **266 names READ** (case-exact, each with a numeric CDS ident).
- **199 of those 266 were reported available on Henry's car** by `cdsIsPropertyAvailable`, in an on-car probe output already sitting on this machine (`_install_work/cds-probe.txt`). The project's working assumption that only three CDS names exist is wrong by about two orders of magnitude.
- **268 names CONSTRUCTED** (guesses from earlier sessions, carried in the JSON so nobody re-probes them). All negative.
- `engine.RPMSpeed` is **real and reported available** on this car. Its scaling is **not** determinable from anything on this machine.
- The single most valuable file was not a binary: it was an on-car log nobody had re-read.

## Method

Three passes, in order of what they turned out to be worth.

1. **Grep the whole project tree for the three known names and for the CDS API symbols.** Four files matched: `source/native/frameworks/libAppFramework.A.so` (symbols only), `_install_work/cds-probe.txt`, `_install_work/libAppFramework.A.so`, `_install_work/libBoostDeck.so`.
2. **Read every earlier CDS probe's source and output.** The `boostdeck-cds-*.tar.gz` and `cds-*-src.tar.gz` archives each carry a full `src/plugin.cpp` plus, in three of them, `src/cds_properties.def` - the master name list. Two generations exist: a 58-name **lowercased** list and a 266-name **case-exact** list with idents. `cds-probe.txt` holds the on-car output of both runs.
3. **Structural string sweep of the one genuine head-unit binary** (`_install_work/NBTCarHU`, 3.8 MB ARM QNX) with the regex `^[a-z]+\.[A-Za-z][A-Za-z0-9]*$` over every string, plus case-insensitive searches for `cds`, `cardata`, `carinfo`.

### Where the two name lists came from (be precise about this)

The 266 names are **read from a file**, but that file is a transcription, not a disassembly. Header of `boostdeck-cds-survey/src/cds_properties.def`:

> `// Every Car Data Service property BMW defines, with its ident, from`  
> `// BimmerGestalt/IDriveConnectKit's CDSProperty -- the library that backs the RHMI clients.`

So the names' provenance is a third-party open-source library, transcribed by an earlier session. What makes them *evidence about this car* is the second, independent fact: **the car itself was asked about all 266 of them and answered**, and that answer is on disk. The idents are part of the same transcription.

## Controls

### (a) Does the method rediscover the three known names? YES - in the corpus that matters, NO in the binaries

| Known name | In the 266-name list | In the on-car available list | In `libBoostDeck.so` strings | In `NBTCarHU` strings |
|---|---|---|---|---|
| `engine.temperature` | yes (ident 52) | **yes** | yes | no |
| `cds.apiRegistry` | yes (ident 117) | **yes** | yes | no |
| `sensors.tirePressureWarning` | yes (ident 730) | **no - false negative** | yes | no |

Two consequences.

**The head-unit binary is void as a source.** `NBTCarHU` contains 0 of the 3 known names. Its 85 strings matching the CDS name shape are all OpenSSL/ASN.1 internals (`d.signedData`, `value.x509cert`, `u.addressRange`). **Any negative derived from `NBTCarHU` is worthless** - including 'CDS names are not in it', which is all I can honestly say about it. Also a trap for the next reader: `NBTCarHU` is full of `CDSYS*` symbols (`CDSYSMOSTServer`, `CDSYSDmsSqlProxy`, `CDSYSVersionManagerProxy`). That is `C` + `DSYS` - Harman's diagnostic-system class prefix. **Nothing to do with Car Data Service.**

**`cdsIsPropertyAvailable` has a demonstrated false negative.** `sensors.tirePressureWarning` was reported *not* available by the 266-name survey, yet it is one of the three properties confirmed to deliver a payload on this car. So the 67 'not available' names below are **unproven, not absent**.
### (b) Coverage per file searched

| File | Strings | CDS-shaped strings | Known CDS names found | Verdict |
|---|---|---|---|---|
| `_install_work/NBTCarHU` (3.8 MB, ARM QNX, stripped) | 13778 | 85 (all ASN.1/OpenSSL) | 0 of 3 | **insensitive - negatives void** |
| `_install_work/libBoostDeck.so` (our build, 2026-11-22) | 869 | 270 | 3 of 3 | sensitive, but the names are our own compiled-in guesses |
| `_install_work/libAppFramework.A.so` | 329 | 1 | 0 of 3 | link stub: 5 `cds*` mangled symbols, no names |
| `_install_work/libCoreFramework.A.so` | 655 | 1 | 0 of 3 | link stub, no names |
| `libsys_dsi_servicebroker.so.4` | 133 | 0 | 0 of 3 | no names |
| `libBootmod3Suite.so`, `libEngineCodes.so` | 315 / 698 | 1 / 1 | 0 of 3 | no names |
| `_install_work/cds-probe.txt` (on-car output) | 74 lines | - | 2 of 3 present as live results | **the actual source of this report** |
| `*/src/cds_properties.def` (3 copies) | 58 and 266 entries | - | 3 of 3 | **the name list** |

Of `libBoostDeck.so`'s 270 CDS-shaped strings, 268 are the tyre sweep's constructed guesses and only 3 overlap the BMW list - that is, the shipped plugin does **not** carry the 266-name list.

### (c) The two on-car instruments agree, which is why I trust them

The 58-name run reported 18 available; the 266-name run reported 199. Those look contradictory until you notice the first list was **lowercased**. Checking every one of the 40 lowercase failures: each is either a name whose canonical spelling contains a capital (`driving.speedactual` vs `driving.speedActual`, `engine.rpmspeed` vs `engine.RPMSpeed`, `vehicle.vin` vs `vehicle.VIN`), or a name the case-exact run *also* reported unavailable (`driving.mode`, `controls.convertibleTop`, `driving.drivingStyle`). **Zero inconsistencies.** And all 18 of the 'available' names are exactly those whose canonical form has no capitals. The two runs cross-validate, and they jointly prove `cdsIsPropertyAvailable` is case-sensitive.

The 266-name result is also discriminating rather than a stuck 'true': it withheld `controls.convertibleTop` on a coupe, withheld `replaying` and `api.*`, and withheld the front-camera, TV/video, online-navigation and `specialvehicle` blocks. All four repeats of the block are byte-identical.

## Domains that exist

Eighteen prefixes, from the case-exact list. This is the bound the project wanted: the namespace is not a guessing game, it is these eighteen.

| Domain | Names read | Reported available on this car |
|---|---|---|
| `api` | 2 | 0 |
| `atm` | 1 | 0 |
| `cds` | 1 | 1 |
| `climate` | 22 | 22 |
| `comfort` | 13 | 10 |
| `communication` | 21 | 20 |
| `controls` | 18 | 17 |
| `driving` | 42 | 34 |
| `engine` | 8 | 8 |
| `entertainment` | 56 | 45 |
| `hmi` | 9 | 3 |
| `mmi` | 1 | 0 |
| `navigation` | 30 | 12 |
| `rhmi` | 1 | 0 |
| `sensors` | 21 | 19 |
| `specialvehicle` | 1 | 0 |
| `vehicle` | 17 | 8 |
| `(no dot - `replaying`, `navigation_GPSRawData`)` | 2 | 0 |
| **total** | **266** | **199** |

Note `entertainment` nests a third level (`entertainment.tuner.*`, `entertainment.md.*`, `entertainment.drive.*`, `entertainment.rhmi.*`), so `<domain>.<camelCase>` is not the only shape. Two entries break the pattern entirely: `replaying` (ident 0, no dot) and `navigation_GPSRawData` (ident 700, underscore).

## The verdict on `engine.RPMSpeed`

**Real, and reported available on this car.** Two independent reads:

1. `cds_properties.def` (survey/poll copies), **ident 50**, case-exact `engine.RPMSpeed`, in the `engine` domain beside `engine.temperature` (52) and `engine.torque` (53).
2. `_install_work/cds-probe.txt` lines 33/44/55/66: it appears in the car's own reported-available list, in all four identical repeats.

The earlier `engine.rpmspeed` negative was a **case artefact**, nothing more - the same run also rejected `vehicle.vin` and `driving.speedactual`.

**The raw-to-RPM conversion is NOT resolvable from this machine.** Nothing here holds it: the only occurrences of the string `RPMSpeed` anywhere in the tree are the def and the car's available list, no value has ever been read (the 266-name survey died before its read phase), and there is no local copy of the `robbo73` project or of IDriveConnectKit. I am not going to supply a factor I cannot source.

What to measure, and the shape to expect. By the wrapper rule the reply should be keyed on the last segment: `{"RPMSpeed":...}`, possibly an object like `engine.temperature`'s. `engine.temperature` arrives pre-scaled in whole degrees C, so the plausible-but-**unverified** first hypothesis is that `RPMSpeed` is pre-scaled too and needs no conversion. Read it once at a known steady idle (B58 warm idle ~700-800 rpm) against the gauge and the factor falls out in one sample: ~750 means raw rpm, ~3000 means divide by 4, ~187 means multiply by 4.

## BoostDeck signal coverage - which signals get a dongle-immune channel

Signal list taken from `collector-v10/native/src/common/boost_signals.def` (33 `SIGNAL(...)` entries). 'CONFIRMED' means a payload has actually been seen on this car; 'PLAUSIBLE' means the name is reported available but no payload has ever been read.

| BoostDeck signal | CDS candidate | Status |
|---|---|---|
| Boost | NO | Nothing in the namespace carries manifold or charge pressure. Stays on UDS. |
| AFR / lambda | NO | No lambda, AFR or mixture property in any domain. |
| Oil temp | YES - CONFIRMED | `engine.temperature` -> `oil` field, degrees C whole numbers. Already working with the dongle in. Reads 0 until warm. |
| Oil pressure | NO | No pressure property of any kind outside the tyre-warning status. |
| Intake air temp | NO | Absent from the whole 266-name list (noted in the def header). Must stay on the gateway. |
| Gearbox temp | NO | Absent from the whole 266-name list. Must stay on the gateway. |
| Rail pressure | NO | Nothing fuel-pressure related. |
| Coolant | YES - CONFIRMED | `engine.temperature` -> `engine` field, degrees C. Already working with the dongle in. |
| Ethanol | NO | No fuel-composition property. |
| Battery voltage | PLAUSIBLE | `sensors.battery` (ident 68) available. Payload never read - may be state-of-charge rather than volts. `sensors.batteryTemp` (94) also available. |
| RPM | PLAUSIBLE - best new lead | `engine.RPMSpeed` (ident 50) reported available, case-exact. Payload and scaling unmeasured. |
| Road speed | PLAUSIBLE | `driving.speedActual` (42) and `driving.speedDisplayed` (43) both available. Case matters: the lowercase spelling pushed only `{"error":400}`. |
| Engine load | WEAK | No load property. `engine.torque` (53) and `engine.status` (51) / `engine.info` (47) are available and may carry a load-like figure; payloads unread. |
| MAP | NO | Absent. |
| MAF | NO | Absent. |
| Throttle position | NO | No throttle-plate property. `driving.acceleratorPedal` is the pedal, not the plate. |
| Pedal position | PLAUSIBLE | `driving.acceleratorPedal` (29) available. `driving.clutchPedal` (34) and `driving.brakeContact` (32) too. |
| Barometric pressure | NO | Absent. |
| Outside air temp | PLAUSIBLE | `sensors.temperatureExterior` (78) available; `sensors.temperatureInterior` (79) as well. |
| Fuel rate | PLAUSIBLE | `engine.consumption` (46) and `driving.averageConsumption` (30) available. Units unknown (l/100km vs l/h). |
| Fuel level | PLAUSIBLE | `sensors.fuel` (71) available. |
| Spark advance | NO | Absent. |
| Fuel trims | NO | Absent. |
| Catalyst temp | NO | Absent. |
| Tyre pressures | PARTIAL - CONFIRMED, status only | `sensors.tirePressureWarning` delivers `{"tirePressureWarning":{"status":N}}`. No per-wheel pressure exists anywhere: 268 constructed spellings were probed and all failed. |
| Tyre temperatures | NO | Absent, and 268 constructed spellings probed negative. |

Tally: **2 confirmed** (coolant, oil temp - both already in use), **1 partial confirmed** (tyre warning status), **8 newly plausible** (RPM, road speed, pedal position, fuel level, fuel rate, battery, outside air temp, and weakly engine load), **15 with no CDS path at all**.

The hard wall: **boost, MAP, MAF, AFR/lambda, oil pressure, rail pressure, intake air temp, gearbox temp, ethanol, spark advance, fuel trims, catalyst temp, barometric pressure, throttle plate and tyre pressures/temperatures do not exist anywhere in this namespace.** Those stay on UDS and stay exposed to the dongle. CDS cannot rescue the core tuning gauges - it can rescue the lap-timing and context layer.

### Worth taking even though BoostDeck does not list them

All reported available, all dongle-immune, all directly useful for time-attack logging: `driving.acceleration` (28), `driving.steeringWheel` (44), `driving.gear` (37), `driving.brakeContact` (32), `driving.DSCActive` (35), `driving.shiftIndicator` (41), `driving.odometer` (39), `driving.keyPosition` (38), `engine.torque` (53), `engine.status` (51), `engine.info` (47), `vehicle.VIN` (87), `vehicle.units` (86), `sensors.batteryTemp` (94).

A lap-timing overlay built on `driving.speedActual` + `driving.acceleration` + `driving.steeringWheel` + `driving.gear` + `engine.RPMSpeed` would keep running with the dongle plugged in and the gateway dead. That is a much better outcome than the two temperatures we have now.

## How to probe this safely

**A name in a file is not a property on this car.** Availability is per-vehicle and per-firmware; every name here needs `cdsIsPropertyAvailable` on this unit, and availability still does not prove a payload - of the 199 available names, exactly one (`engine.temperature`) has ever been read.

**Pace it: 4 to 8 availability calls per 1-second tick, maximum.** A synchronous walk of 266 properties previously killed the plugin, and the recovery wiped every plugin directory on the unit. The survey's own `cdsDumpStep()` already does the right thing - 4 reads per tick off a `RepeatingTask` - and the probe runs 5 s after `onInit` rather than on it. Reuse that, do not re-invent it.

Suggested order, highest value first:

1. `engine.RPMSpeed`, `driving.speedActual`, `driving.acceleratorPedal`, `sensors.fuel` - one read each, case-exact, pull the payload shape and scaling.
2. `sensors.battery`, `sensors.temperatureExterior`, `engine.consumption`, `engine.torque`, `engine.status`, `engine.info` - shape and units unknown, cheap to learn.
3. `driving.acceleration`, `driving.steeringWheel`, `driving.gear`, `driving.brakeContact`, `driving.DSCActive` - the lap-logging set.
4. Re-test the 67 'not available' names with a direct `cdsGetPropertyAsync` rather than trusting the availability call, since `sensors.tirePressureWarning` proves that call lies. Start with the ident-730+ band.
5. Read `cds.apiRegistry` repeatedly / with each known API owner. Its one observed reply named `startJSApp`, which is exactly def ident 119 `api.startJSApp` - so the registry looks like a directory of API providers and is the only lead for names the open-source library never learned.

## Names reported available on this car (199)

Ident, name. Case-exact - the spelling matters.


**climate**  
`1 climate.ACCompressor`  
`3 climate.ACMode`  
`4 climate.ACSystemTemperatures`  
`5 climate.driverSettings`  
`6 climate.passengerSettings`  
`7 climate.residualHeat`  
`8 climate.seatHeatDriver`  
`9 climate.seatHeatPassenger`  

**communication**  
`10 communication.currentCallInfo`  
`11 communication.lastCallInfo`  

**controls**  
`13 controls.cruiseControl`  
`15 controls.defrostRear`  
`16 controls.headlights`  
`18 controls.lights`  
`20 controls.startStopStatus`  
`21 controls.sunroof`  
`22 controls.turnSignal`  
`23 controls.windowDriverFront`  
`24 controls.windowDriverRear`  
`25 controls.windowPassengerFront`  
`26 controls.windowPassengerRear`  
`27 controls.windshieldWiper`  

**driving**  
`28 driving.acceleration`  
`29 driving.acceleratorPedal`  
`30 driving.averageConsumption`  
`31 driving.averageSpeed`  
`32 driving.brakeContact`  
`34 driving.clutchPedal`  
`35 driving.DSCActive`  
`36 driving.ecoTip`  
`37 driving.gear`  
`38 driving.keyPosition`  
`39 driving.odometer`  
`40 driving.parkingBrake`  
`41 driving.shiftIndicator`  
`42 driving.speedActual`  
`43 driving.speedDisplayed`  
`44 driving.steeringWheel`  

**engine**  
`46 engine.consumption`  
`47 engine.info`  
`50 engine.RPMSpeed`  
`51 engine.status`  
`52 engine.temperature`  
`53 engine.torque`  

**entertainment**  
`54 entertainment.multimedia`  
`55 entertainment.radioFrequency`  
`56 entertainment.radioStation`  

**navigation**  
`57 navigation.currentPositionDetailedInfo`  
`59 navigation.finalDestination`  
`60 navigation.finalDestinationDetailedInfo`  
`61 navigation.GPSExtendedInfo`  
`62 navigation.GPSPosition`  
`63 navigation.guidanceStatus`  
`65 navigation.infoToNextDestination`  
`66 navigation.nextDestination`  
`67 navigation.nextDestinationDetailedInfo`  

**sensors**  
`68 sensors.battery`  
`70 sensors.doors`  
`71 sensors.fuel`  
`72 sensors.PDCRangeFront`  
`73 sensors.PDCRangeRear`  
`74 sensors.PDCStatus`  
`76 sensors.seatOccupiedPassenger`  
`77 sensors.seatbelt`  
`78 sensors.temperatureExterior`  
`79 sensors.temperatureInterior`  
`81 sensors.trunk`  

**vehicle**  
`82 vehicle.country`  
`83 vehicle.language`  
`84 vehicle.type`  
`85 vehicle.unitSpeed`  
`86 vehicle.units`  
`87 vehicle.VIN`  

**engine**  
`88 engine.rangeCalc`  
`89 engine.electricVehicleMode`  

**driving**  
`91 driving.electricalPowerDistribution`  
`92 driving.displayRangeElectricVehicle`  

**sensors**  
`93 sensors.SOCBatteryHybrid`  
`94 sensors.batteryTemp`  

**hmi**  
`95 hmi.iDrive`  

**driving**  
`96 driving.ecoRangeWon`  

**climate**  
`97 climate.airConditionerCompressor`  

**controls**  
`98 controls.startStopLEDs`  

**driving**  
`99 driving.ecoRange`  
`100 driving.FDRControl`  
`101 driving.keyNumber`  

**navigation**  
`102 navigation.infoToFinalDestination`  
`103 navigation.units`  

**sensors**  
`104 sensors.lid`  
`105 sensors.seatOccupiedDriver`  
`106 sensors.seatOccupiedRearLeft`  
`107 sensors.seatOccupiedRearRight`  

**vehicle**  
`108 vehicle.systemTime`  
`109 vehicle.time`  

**navigation**  
`112 navigation.routeElapsedInfo`  

**hmi**  
`113 hmi.tts`  
`114 hmi.graphicalContext`  

**sensors**  
`115 sensors.PDCRangeFront2`  
`116 sensors.PDCRangeRear2`  

**cds**  
`117 cds.apiRegistry`  

**climate**  
`500 climate.seatHeatDRR`  
`501 climate.seatHeatPSR`  
`502 climate.seatClimate`  
`503 climate.seatClimatePassenger`  
`504 climate.seatClimateDRR`  
`505 climate.seatClimatePSR`  
`506 climate.fondSettings`  
`507 climate.ventilation`  
`508 climate.seatAutoClimateDR`  
`509 climate.seatAutoClimatePS`  
`510 climate.seatAutoClimateDRR`  
`511 climate.seatAutoClimatePSR`  
`512 climate.armRestHeating`  

**comfort**  
`521 comfort.seatControlPS`  
`522 comfort.seatControlDRR`  
`523 comfort.seatControlPSR`  
`524 comfort.seatMassageRL`  
`526 comfort.seatLumbarRL`  
`527 comfort.seatLumbarRR`  
`528 comfort.scentGenerator`  
`529 comfort.ambientLight`  
`530 comfort.ambientColour`  
`533 comfort.seatMemory`  

**communication**  
`540 communication.contactList`  
`541 communication.contactDetail`  
`542 communication.contactPicture`  
`543 communication.contactServiceProvider`  
`544 communication.controlCall`  
`545 communication.call`  
`546 communication.phoneStatus`  
`547 communication.callStatus0`  
`548 communication.callStatus1`  
`549 communication.controlPhone`  
`550 communication.phone`  
`551 communication.callDuration0`  
`552 communication.callDuration1`  
`553 communication.callInfo0`  
`554 communication.callInfo1`  
`555 communication.callAvailability`  
`556 communication.gsmSIAStatus`  
`557 communication.infoPlus`  

**controls**  
`580 controls.sunroof2`  
`581 controls.tcProxy`  
`582 controls.shadowingRoof`  
`583 controls.sunblind`  

**driving**  
`590 driving.mode35up`  
`591 driving.trafficSignInfo1`  
`592 driving.trafficSignInfo2`  
`593 driving.trafficSignInfo3`  
`594 driving.trafficSignInfo4`  
`595 driving.trafficSignInfoVisibility`  
`596 driving.rsConfigStatus`  
`597 driving.orNPITextMessage`  
`598 driving.orInfo`  
`599 driving.sliTextMessage`  
`600 driving.sliNextSpeedLimitRecognition`  
`601 driving.sliActualSpeedLimitInfo`  

**entertainment**  
`620 entertainment.descriptionCurrentSource`  
`621 entertainment.statusAvailableSources`  
`622 entertainment.statusAllowedSources`  
`623 entertainment.mediabrowsing`  
`624 entertainment.tuner.statusCurrentSource`  
`625 entertainment.tuner.statusPlayback`  
`626 entertainment.tuner.statusMetaInfo`  
`627 entertainment.tuner.info`  
`628 entertainment.tuner.playList`  
`629 entertainment.tuner.coverArt`  
`630 entertainment.tuner.epgEvent`  
`631 entertainment.tuner.signalQuality`  
`632 entertainment.rhmi.statusCurrentSource`  
`633 entertainment.rhmi.coverArt`  
`634 entertainment.rhmi.providerLogo`  
`635 entertainment.rhmi.statusMetaInfo`  
`636 entertainment.md.coverArt`  
`637 entertainment.md.statusCurrentSource`  
`638 entertainment.md.mediabrowsing`  
`639 entertainment.md.statusPlayback`  
`640 entertainment.md.controlPlayback`  
`641 entertainment.md.statusMetaInfo`  
`642 entertainment.md.playList`  
`643 entertainment.md.random`  
`644 entertainment.md.browsingCapabilities`  
`645 entertainment.md.playingCapabilities`  
`646 entertainment.drive.coverArt`  
`647 entertainment.drive.statusCurrentSource`  
`648 entertainment.drive.playList`  
`649 entertainment.drive.statusPlayback`  
`650 entertainment.drive.controlPlayback`  
`651 entertainment.drive.statusMetaInfo`  
`652 entertainment.drive.chapterList`  
`653 entertainment.drive.subtitle`  
`654 entertainment.drive.language`  
`655 entertainment.drive.videoAngle`  
`656 entertainment.drive.controlCurrentSource`  
`657 entertainment.drive.random`  
`658 entertainment.drive.colorButtonColorList`  
`659 entertainment.drive.pipSuppress`  
`660 entertainment.drive.blurayMemory`  
`661 entertainment.drive.mediabrowsing`  

## Names reported NOT available - unproven, not absent (67)

- `0 replaying`
- `12 controls.convertibleTop`
- `45 driving.mode`
- `90 driving.SOCHoldState`
- `110 driving.drivingStyle`
- `118 api.carcloud`
- `119 api.startJSApp`
- `525 comfort.seatControlRR`
- `531 comfort.bodyTraining`
- `532 comfort.bodyTrainingStatus`
- `558 communication.atmId`
- `602 driving.laneBoundariesLoFrq`
- `603 driving.laneBoundaries`
- `604 driving.laneChange`
- `605 driving.signRecognitionFrontCamera`
- `606 driving.envLearning`
- `662 entertainment.video.statusCurrentSource`
- `663 entertainment.video.statusPlayback`
- `664 entertainment.video.playList`
- `665 entertainment.video.statusMetaInfo`
- `666 entertainment.video.subtitle`
- `667 entertainment.video.language`
- `668 entertainment.video.controlCurrentSource`
- `669 entertainment.video.epgEvent`
- `670 entertainment.video.signalQuality`
- `671 entertainment.video.teletext`
- `672 entertainment.video.stationScan`
- `680 hmi.videolock`
- `681 hmi.spellerInput`
- `682 hmi.displayControl`
- `683 hmi.httpTransfer`
- `684 hmi.statistic`
- `685 hmi.seeAllInfo`
- `686 mmi.rseAccess`
- `687 rhmi.lumValues`
- `688 atm.atmSettings`
- `700 navigation_GPSRawData`
- `701 navigation.mapFeature`
- `702 navigation.triplist`
- `703 navigation.showDestination`
- `704 navigation.currentPositionCountry`
- `705 navigation.getCABUrl`
- `706 navigation.onlineStartUseCase.POIEnrichment`
- `707 navigation.onlineStartUseCase.PictureOnDestination`
- `708 navigation.onlineStartUseCase.OnlineSearch`
- `709 navigation.onlineStartUseCase.IntermodalInformation`
- `710 navigation.onlineStartUseCase.IntermodalRouteChange`
- `711 navigation.onlineStartUseCase.IntermodalRouteInfo`
- `712 navigation.onlineStartUseCase.CountryInformation`
- `713 navigation.onlineStartUseCase.RouteInfoUploadBrowser`
- `714 navigation.onlineStartUseCase.TripChoiceHMI`
- `715 navigation.requestJourneys`
- `716 navigation.onlineAppInformation`
- `717 navigation.poiCategorySearch`
- `718 navigation.naviguidanceinfo`
- `725 specialvehicle.menucontrol`
- `730 sensors.tirePressureWarning`
- `731 sensors.childSafetyLock`
- `740 vehicle.dayNightChangeOver`
- `741 vehicle.interactionDetection`
- `742 vehicle.powerStateHeadUnit`
- `743 vehicle.partialNetworkRequest`
- `744 vehicle.statePWF`
- `745 vehicle.userTimeZone`
- `746 vehicle.fasStatus`
- `747 vehicle.partType`
- `748 vehicle.fastCharging`

## Constructed names (hypotheses, already probed negative)

268 guessed tyre/wheel/RDC/TPMS spellings across `sensors` / `vehicle` / `driving` / `car` / `chassis`, machine-generated by an earlier session and compiled into the 2026-11-22 `libBoostDeck.so`. They are in the JSON with `evidence_type: CONSTRUCTED` so they are not re-probed. They rule out 268 spellings of one idea; they say nothing about the namespace.

## Files that were dead ends

- `NBTCarHU` - control (a) fails, see above.
- `libAppFramework.A.so` / `libCoreFramework.A.so` - confirmed link stubs. The 5 `cds*` entries are mangled symbols (`_ZN3bmw9PluginApp22cdsIsPropertyAvailableERNS_11BasicStringIcEE` and friends), no property names. Includes `cdsRemovePropertyChangedEventHandler`, which was not in the known API list.
- No `/opt/hmi` dump, no firmware extract and no other head-unit binary exists on this machine. Every other ELF in the tree (`build-out/`, `merged-out/`, `install-*/`, `source/native/build/`, `restore/`) is our own build output or a QNX runtime library (`libm`, `libsocket`, `libstdc++`).
- `packages/*.zip`, `source/`, `hud-probe/` - no CDS property names.

