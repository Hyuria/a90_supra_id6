<#
  install.ps1 - install Henry's A90 head-unit apps on another Supra over wired ENET.

  Installs complete plugin folders (BoostDeck, EngineCodes, MhdMaps) into
  /var/opt/hmi/data/ID5/Plugins, backing up any prior copy OUTSIDE Plugins, verifying
  every uploaded byte against the local file, then prompting for a parked iDrive restart.

  It installs only the app folders that exist under .\payload and are listed in -Apps.

  THE COMPATIBILITY GATE IS THE POINT. These are native QNX binaries linked against one
  exact HMI framework pair. On a car whose framework hashes differ, the apps install but
  crash the head unit on launch (the classic "apps menu opens, then it restarts"). The
  script reads the target's firmware code, screen resolution and the two framework
  SHA-256 hashes and refuses to install on a mismatch unless you pass -Force. payload\target.json
  records what the bundled binaries were built for.

  Read-only until you confirm. No car command is sent beyond reading identity + file I/O
  into the Plugins tree. It never flashes an ECU or changes drivetrain state.

  USAGE
    .\install.ps1 -HeadUnit 169.254.199.99
    .\install.ps1 -HeadUnit 169.254.199.99 -Apps BoostDeck,EngineCodes
    .\install.ps1 -HeadUnit 169.254.199.99 -Revert     # restore the last backup this script made

  Requires: Windows OpenSSH client (ssh.exe) on PATH, a wired ENET link to the car,
  temporary SSH enabled on the head unit, and root credentials (key or password).
#>

[CmdletBinding()]
param(
  [Parameter(Mandatory=$true)][string]$HeadUnit,          # head unit's 169.254.x.x ENET SSH IP
  [string]$Bind,                                           # this PC's ENET 169.254.x.x IP (auto-detected if omitted)
  [string]$Payload = (Join-Path $PSScriptRoot 'payload'),
  [string[]]$Apps = @('BoostDeck','EngineCodes','MhdMaps'),
  [string]$BackupDir,                                      # where prior Plugins copies are saved on the car
  [switch]$Force,                                          # install despite a framework/firmware/resolution mismatch (risks a boot loop)
  [switch]$Revert                                          # restore the most recent backup this script made, then stop
)

$ErrorActionPreference = 'Stop'
$Q  = [char]34
$SQ = [char]39
$PLUGINS = '/var/opt/hmi/data/ID5/Plugins'
if (-not $BackupDir) { $BackupDir = '/var/opt/hmi/data/ID5/_app_backups' }

# ---- SSH setup: legacy algorithms this NBT Evo still speaks, optional key, ENET bind ----
if (-not $Bind) {
  $ll = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue |
        Where-Object { $_.IPAddress -like '169.254.*' } | Select-Object -First 1
  if ($ll) { $Bind = $ll.IPAddress; Write-Host ("ENET bind auto-detected: " + $Bind) }
  else { throw "No 169.254.x.x ENET adapter found. Connect wired ENET, or pass -Bind." }
}
$KEY = Join-Path $env:USERPROFILE '.ssh\id_rsa'
$O = '-o ConnectTimeout=8 -o StrictHostKeyChecking=accept-new' +
     ' -b ' + $Bind +
     ' -o HostKeyAlgorithms=+ssh-rsa' +
     ' -o KexAlgorithms=+diffie-hellman-group14-sha1,diffie-hellman-group1-sha1' +
     ' -o Ciphers=+aes128-cbc,aes256-cbc,3des-cbc -o MACs=+hmac-sha1,hmac-sha1-96'
if (Test-Path $KEY) { $O += ' -i ' + $Q + $KEY + $Q + ' -o PubkeyAcceptedAlgorithms=+ssh-rsa -o IdentitiesOnly=yes' }
$HU = 'root@' + $HeadUnit

function Remote([string]$cmdline) { cmd /c ('ssh ' + $O + ' ' + $HU + ' ' + $Q + $cmdline + $Q) }
# Put one local file on the car at an absolute path, through the node that runs sshd.
function PushFile([string]$local, [string]$remote) {
  cmd /c ('ssh ' + $O + ' ' + $HU + ' ' + $Q + $RUN + ' sh -c ' + $SQ + 'cat > ' + $remote + $SQ + $Q + ' < ' + $Q + $local + $Q)
}

# ---- 1. identify the node (split-node units answer SSH on the Jacinto) ----
Write-Host "== identify head unit =="
$uname = (Remote 'uname -n') -join "`n"
if ($uname -match 'jacinto') { $RUN = 'on -f hu-omap'; Write-Host "  split-node: HMI commands run with 'on -f hu-omap'" }
else { $RUN = ''; Write-Host "  single-node OMAP" }
function Hmi([string]$c) { if ($RUN) { Remote ($RUN + ' sh -c ' + $SQ + $c + $SQ) } else { Remote $c } }

# Hash the original SSH stdout bytes on Windows. The head unit has no sha256sum.
function ReadRemoteSha256([string]$Path, [switch]$HmiNode) {
  if ($Path -notmatch '^/[A-Za-z0-9_./-]+$') { throw "Invalid remote file path: $Path" }
  $readCommand = 'cat ' + $Path + ' 2>/dev/null'
  if ($HmiNode -and $RUN) { $readCommand = $RUN + ' sh -c ' + $SQ + $readCommand + $SQ }
  $info = New-Object System.Diagnostics.ProcessStartInfo
  $info.FileName = 'ssh.exe'
  $info.Arguments = $O + ' ' + $HU + ' ' + $Q + $readCommand + $Q
  $info.UseShellExecute = $false
  $info.RedirectStandardOutput = $true
  $process = [System.Diagnostics.Process]::Start($info)
  $sha = [System.Security.Cryptography.SHA256]::Create()
  try {
    $digest = $sha.ComputeHash($process.StandardOutput.BaseStream)
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) { return $null }
    return ([BitConverter]::ToString($digest) -replace '-', '').ToLowerInvariant()
  } finally {
    $sha.Dispose()
    $process.Dispose()
  }
}

if ($Revert) {
  Write-Host "== revert: restoring the most recent backup =="
  $last = (Hmi ('ls -1t ' + $BackupDir + ' 2>/dev/null | head -1')) -join ''
  if (-not $last) { throw "No backups found under $BackupDir." }
  foreach ($a in $Apps) {
    Hmi ('if test -d ' + $BackupDir + '/' + $last + '/' + $a + '; then rm -rf ' + $PLUGINS + '/' + $a +
         '; cp -r ' + $BackupDir + '/' + $last + '/' + $a + ' ' + $PLUGINS + '/' + $a + '; echo restored ' + $a + '; fi')
  }
  Write-Host ("Restored from backup " + $last + ". Restart iDrive while parked.")
  return
}

# ---- 2. compatibility gate ----
Write-Host "== read target identity =="
$fw  = ((Hmi 'cat /opt/sys/etc/nbt_version.txt 2>/dev/null || cat /etc/nbt_version.txt 2>/dev/null') -join "`n")
$fwCode = if ($fw -match 'NBTevo_([A-Z][0-9]{5}[A-Z])') { 'NBTevo_' + $Matches[1] } else { '' }
$fwHashes = @{}
foreach ($f in @('libAppFramework.A.so','libCoreFramework.A.so')) {
  $fwHashes[$f] = ReadRemoteSha256 ('/opt/hmi/ID5/lib/' + $f) -HmiNode
}
$res = ((Hmi 'export LD_LIBRARY_PATH=/opt/sys/lib:/usr/lib:/lib; /opt/sys/bin/LayerManagerControl get screen 0 2>/dev/null') -join "`n")
$resWH = if ($res -match '(?i)x\s*=\s*(\d+),\s*y\s*=\s*(\d+)') { $Matches[1] + 'x' + $Matches[2] } else { '' }
Write-Host ("  firmware:   " + $fwCode)
Write-Host ("  resolution: " + $resWH)
Write-Host ("  framework:  libAppFramework.A.so " + $fwHashes['libAppFramework.A.so'])
Write-Host ("              libCoreFramework.A.so " + $fwHashes['libCoreFramework.A.so'])

$targetFile = Join-Path $Payload 'target.json'
if (Test-Path $targetFile) {
  $t = Get-Content $targetFile -Raw | ConvertFrom-Json
  $mismatch = @()
  if ($t.firmware -ne $fwCode -or -not $fwCode) { $mismatch += "firmware '$fwCode' != built-for $($t.firmware)" }
  if ($t.resolution -ne $resWH -or -not $resWH) { $mismatch += "resolution '$resWH' != $($t.resolution)" }
  foreach ($f in @('libAppFramework.A.so','libCoreFramework.A.so')) {
    if (-not $t.frameworks.$f -or -not $fwHashes[$f]) { $mismatch += "$f hash unavailable" }
    elseif ($t.frameworks.$f -ne $fwHashes[$f]) { $mismatch += "$f hash differs" }
  }
  if ($mismatch.Count) {
    Write-Host ""
    Write-Host "FRAMEWORK / TARGET CHECK FAILED" -ForegroundColor Red
    $mismatch | ForEach-Object { Write-Host ("  - " + $_) -ForegroundColor Red }
    if (-not $Force) { throw "Refusing to install on a mismatched target. Re-run with -Force only if you know the frameworks are ABI-compatible." }
    Write-Host "-Force given: proceeding despite mismatch." -ForegroundColor Yellow
  } else { Write-Host "  compatibility OK (matches payload\target.json)" -ForegroundColor Green }
} else {
  Write-Host "  payload\target.json missing - cannot verify compatibility." -ForegroundColor Yellow
  if (-not $Force) { throw "No target.json to check against. Add one, or re-run with -Force to skip the gate." }
}

# ---- 3. what will be installed + connector-id conflict check ----
$present = @()
foreach ($a in $Apps) { if (Test-Path (Join-Path $Payload $a)) { $present += $a } else { Write-Host ("  (payload missing " + $a + " - skipping)") -ForegroundColor Yellow } }
if (-not $present.Count) { throw "No requested app folders found under $Payload." }
$connIds = @{ BoostDeck='100'; EngineCodes='102'; MhdMaps='103' }
Write-Host ("== will install: " + ($present -join ', ') + " ==")
$existing = (Hmi ('ls -1 ' + $PLUGINS + ' 2>/dev/null'))
foreach ($a in $present) {
  foreach ($other in ($existing | Where-Object { $_ -and $_ -ne $a })) {
    $xid = ((Hmi ('grep -o "<id>[0-9]*</id>" ' + $PLUGINS + '/' + $other + '/*.manifest 2>/dev/null | head -1')) -join '')
    if ($connIds[$a] -and $xid -match (">" + $connIds[$a] + "<")) {
      throw "Connector id $($connIds[$a]) for $a is already used by $other on this car. Resolve before installing."
    }
  }
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
Write-Host ""
Write-Host ("About to install " + ($present -join ', ') + " to " + $HeadUnit + ". Prior copies are saved under " + $BackupDir + "/" + $stamp + ".")
$go = Read-Host "Type YES to proceed"
if ($go -ne 'YES') { Write-Host "Aborted."; return }

# ---- 4. per app: stage outside Plugins, upload+verify every file, back up, move in ----
Hmi ('mkdir -p ' + $BackupDir + '/' + $stamp + ' /dev/shmem/_stage')
foreach ($a in $present) {
  Write-Host ("== " + $a + " ==")
  $localDir = Join-Path $Payload $a
  $stage = '/dev/shmem/_stage/' + $a
  Hmi ('rm -rf ' + $stage + '; mkdir -p ' + $stage)
  $ok = $true
  foreach ($lf in (Get-ChildItem -File $localDir)) {
    $rt = $stage + '/' + $lf.Name
    PushFile $lf.FullName $rt
    $localHash = (Get-FileHash $lf.FullName -Algorithm SHA256).Hash.ToLower()
    $remoteHash = ReadRemoteSha256 $rt -HmiNode
    if ($localHash -ne $remoteHash) { Write-Host ("   MISMATCH " + $lf.Name + " (" + $remoteHash + ")") -ForegroundColor Red; $ok = $false }
    else { Write-Host ("   ok " + $lf.Name + "  " + $lf.Length + " B") }
  }
  if (-not $ok) { Hmi ('rm -rf ' + $stage); throw "Upload verification failed for $a - nothing moved into Plugins." }
  # workers (files with no dot in the name) must be executable
  Hmi ('for x in ' + $stage + '/*; do case "$x" in *.*) : ;; *) chmod 755 "$x" ;; esac; done; chmod 755 ' + $stage + '/*.so 2>/dev/null; true')
  # back up any existing copy, then swap the staged folder in
  Hmi ('if test -d ' + $PLUGINS + '/' + $a + '; then cp -r ' + $PLUGINS + '/' + $a + ' ' + $BackupDir + '/' + $stamp + '/' + $a + '; fi')
  Hmi ('rm -rf ' + $PLUGINS + '/' + $a + '; mv ' + $stage + ' ' + $PLUGINS + '/' + $a)
}

# ---- 5. verify final state ----
Write-Host "== installed =="
Hmi ('ls -l ' + ($present | ForEach-Object { $PLUGINS + '/' + $_ }) -join ' ')
Write-Host ""
Write-Host ("Backups saved on the car under " + $BackupDir + "/" + $stamp + ".")
Write-Host "Restart iDrive while parked: hold the volume knob until the screen goes dark, let it come back,"
Write-Host "then open My Vehicle and check the apps. Revert with:  .\install.ps1 -HeadUnit $HeadUnit -Revert"
