# Installer payload

`install.ps1` installs these three plugin folders onto a Supra NBT Evo head unit. Each folder's
binaries (the `.so`, the `*-qnx` workers and the `*_ALL_Images.zip`) are **not** committed here —
they are generated native outputs, assembled locally from a build or staged from the device, and
excluded by `.gitignore`. What is tracked: each plugin's `*.manifest`, `target.json` (the build's
firmware/resolution/framework the compatibility gate checks), and `SHA256SUMS` (expected hashes).

Per folder the installer expects:
- **BoostDeck/** libBoostDeck.so, boostdeck-collector-qnx, BoostDeck.xml, BoostDeck_ALL_Images.zip, BoostDeck.manifest  (build 73e0e02)
- **EngineCodes/** libEngineCodes.so, engine-codes-qnx, EngineCodes.xml, EngineCodes_ALL_Images.zip, EngineCodes.manifest  (patched: functional clear, 6fb1964)
- **MhdMaps/** libMhdMaps.so, mhd-maps-qnx, exhaust-flap-worker-qnx, MhdMaps.xml, MhdMaps_ALL_Images.zip, MhdMaps.manifest  (2cea7ba)

Build target: NBTevo_T20454I, 1280×480 (see target.json). A car with a different framework pair
needs its own build; the installer refuses a mismatch.
