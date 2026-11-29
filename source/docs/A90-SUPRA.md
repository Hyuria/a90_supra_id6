# A90 Supra BoostDeck development

This branch contains a source-level freshness correction for BoostDeck. Dynamic channels including engine RPM use the 2.5-second limit. Temperature channels use the upstream 3.5-second limit. Both limits include the age of the sample when the collector sent it.

## Vehicle observations

On one A90 NBT Evo ID6 installation, oil and coolant displayed while the other gauges stayed blank. An archived Car Data Service callback contained both temperatures. The development plugin on that car had a CDS fallback for those signals. The cause of the blank gauges under the HMI remains open. This branch has host-test coverage for sample age. Vehicle validation of this branch is pending.

## Reproduce the freshness test

From the repository root on Linux or WSL, run `make -C source/native build/test-core` followed by `./source/native/build/test-core`. The RPM fixture includes 100 milliseconds of age before receipt and checks both sides of the expiry boundary.
