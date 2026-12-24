# Supra head-unit apps — installer

One-command install of **BoostDeck**, the **patched Engine Fault Codes** plugin, and the
**MHD+ Suite (MhdMaps)** onto an A90 Supra NBT Evo head unit over wired ENET. All three read
the MHD+ MG1 monitor data, so MhdMaps is installed alongside the other two.

This installs **prebuilt** plugin folders — no QNX toolchain needed on the install laptop.

## The one hard rule: framework match

These are native QNX binaries linked against **one exact HMI framework pair**. If the target
car's framework hashes differ from the build, the apps install but **crash the head unit on
launch**. The installer reads the car's firmware code, screen resolution, and the two
framework SHA-256 hashes and **refuses if a match cannot be verified** (override with
`-Force`). Windows computes the hashes from an SSH binary readback. The bundled build
target is recorded in `payload/target.json`.

- Bundled binaries here are built for **NBTevo_T20454I** (this car's framework pair), 1280×480.
- A Supra with a different framework pair needs the apps **rebuilt** for it (porting), not copied.
  Check the target first; if it differs, don't force it.

## What's in the bundle

```
install.ps1
payload/
  target.json                 # firmware / resolution / framework hashes these binaries match
  SHA256SUMS
  BoostDeck/                  # libBoostDeck.so, boostdeck-collector-qnx, BoostDeck.xml,
                              #   BoostDeck_ALL_Images.zip, BoostDeck.manifest   (build 73e0e02)
  EngineCodes/                # libEngineCodes.so, engine-codes-qnx, EngineCodes.xml,
                              #   EngineCodes_ALL_Images.zip, EngineCodes.manifest  (patched: functional clear)
  MhdMaps/                    # libMhdMaps.so, mhd-maps-qnx, exhaust-flap-worker-qnx, MhdMaps.xml,
                              #   MhdMaps_ALL_Images.zip, MhdMaps.manifest
```

The installer installs only the app folders present under `payload/` and listed in `-Apps`.

## Patched Engine Fault Codes — what's different

Reads codes with a longer timeout and falls back to pending/confirmed if the full read is
refused. For clearing: it tries the DME-only clear as before, and if both routes return
"conditions not correct" (NRC 22) it sends **one** clear to every module over Ethernet
(functional), shown as an "All units: N ok, M refused" row. That functional clear **erases
every module's fault memory, not just the engine's.** Nothing has been confirmed on a car yet.

## Use

On a Windows laptop with the OpenSSH client, wired ENET to the parked car, iDrive awake, and
temporary SSH enabled on the head unit:

```powershell
.\install.ps1 -HeadUnit <car's 169.254.x.x SSH IP>
# subset:
.\install.ps1 -HeadUnit <ip> -Apps BoostDeck,EngineCodes
# undo the last install this script did:
.\install.ps1 -HeadUnit <ip> -Revert
```

It auto-detects the laptop's ENET address, handles split-node units (SSH on the Jacinto,
HMI on the OMAP), backs up any prior copy **outside** `Plugins/` before swapping folders in,
verifies every uploaded byte by SHA-256, and prompts for a parked iDrive restart.

After it finishes: hold the volume knob until the screen goes dark, let it come back, then
check **My Vehicle**. A menu appearing is not proof a command works — get authorization
before testing anything that changes ECU or drivetrain state.

## Notes / limits

- Credentials: uses `~/.ssh/id_rsa` if present, otherwise prompts for the root password per call.
- If apps install but don't appear, some units need REMOTE_HMI / A4A / A4A_REMOTE_APS set active
  in the 3000 HMI coding — a separate step this script does not do.
- Not a flasher. It never touches the signed instrument-cluster firmware or changes a tune.
