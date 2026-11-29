# Working on this project

[AgentReadMe](../AgentReadMe.md) covers setup, automation, and unlisted firmware.

- Read [PORTING.md](docs/PORTING.md), [SIGNALS.md](docs/SIGNALS.md), and [BUILD.md](docs/BUILD.md) before changing diagnostic definitions or head-unit compatibility.
- [A90-NBTEVO.md](docs/A90-NBTEVO.md) is the single reference for the A90 Supra: every measured decode, the dongle's effect, the architecture constraints, and what is still unconfirmed. Anything not stated there as measured is not established, whatever an older note said.
- **Keep it current, in place.** Every new finding about this car goes into A90-NBTEVO.md as part of the same change that produced it. A finding that contradicts what is written replaces it — correct or delete the wrong statement, never leave both. A finding that extends what is written is folded into the section that covers it. Do not start a second A90 document; `A90-SUPRA.md` on `a90-development` is the duplicate this rule exists to prevent. State branch- or version-dependent values with their branch.
- Start with host tests. Keep live checks parked and bounded. Use the read-only probe for signal discovery. Ask the owner before a live installation, reboot, or ECU write if the current request has not authorized it. Map switching is a separate opt-in parked test.
- Keep firmware/ABI, display layout, and ECU signal changes separate. Use a known working control read, record raw request and response, and validate the candidate against an independent reading. Preserve the existing profile and leave unverified values blank.
- Keep application names, model and action IDs, and connectors consistent across generators, manifests, and code. Regenerate the resource archives after layout changes.
- Keep VINs, credentials, personal captures, proprietary framework binaries, and generated native outputs outside the public source commit. Use only the required local files for ABI work.
