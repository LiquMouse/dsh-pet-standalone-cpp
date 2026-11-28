<#
.SYNOPSIS
  Contract diff harness (M0).

  Starts the target app with a fresh, isolated data dir on a fixed port, waits for /health,
  replays every case in tests/contract/spec.mjs, normalizes the responses and compares them
  with the fixtures in tests/fixtures/golden/. Prints one PASS/FAIL line per case, then
  'contract diff: N differences', and exits with N (0 = pass).

.DESCRIPTION
  -Exe <path>  start the app under test (the new C++ build). DSH_HOME points at a fresh
               scratch dir and --port pins the port.
  -Self        start the legacy packaged Electron app (dsh-pet-ng-app). It is copied into a
               per-run scratch dir (.scratch/legacy-app-<RunId>) first, so the read-only legacy
               checkout is never written and leftovers from a previous run cannot collide.
               Use it to prove fixtures + cases + assertions are 0-diff on the old app.

  Cleanup is best effort: removing a busy directory or killing a process only warns, and the
  script always reports residual processes at the end.

  NOTE: keep this file ASCII-only. Windows PowerShell 5.1 reads .ps1 as ANSI unless the
  file has a UTF-8 BOM, so non-ASCII text here would break parsing on some machines.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Self
  powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Exe build/windows-x64/dsh-pet-ng.exe
#>
param(
  [string]$Exe,
  [switch]$Self,
  [string]$LegacyApp = 'D:\dsh-pet-standalone\dist\dsh-pet-ng-app',
  [int]$Port = 7451,
  [string]$DataRoot,
  [string]$RunId,
  [int]$ReadyTimeoutSec = 120,
  [switch]$KeepRunning,
  [switch]$KeepArtifacts,
  [string]$Node = 'C:\Program Files\nodejs\node.exe'
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
# Print everything as UTF-8 (the node runner emits UTF-8; the .NET exception texts are Unicode)
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

$RepoRoot = Split-Path -Parent $PSScriptRoot
$Runner = Join-Path $RepoRoot 'tests\contract\run-cases.mjs'
$AssetsConfig = Join-Path $RepoRoot 'assets\config.jsonc'
$Base = "http://127.0.0.1:$Port"

if (-not (Test-Path $Runner)) { throw "case runner not found: $Runner" }
if (-not (Test-Path $Node)) { throw "node.exe not found: $Node (pass -Node <path>)" }
if (-not $RunId) { $RunId = Get-Date -Format 'yyyyMMdd-HHmmss' }

# ---------- small helpers ----------

function Remove-PathSafe([string]$path, [string]$why) {
  if (-not $path) { return }
  if (-not (Test-Path -LiteralPath $path)) { return }
  try {
    Remove-Item -LiteralPath $path -Recurse -Force -ErrorAction Stop
  } catch {
    Write-Warning ("could not remove " + $path + " (" + $why + "): " + $_.Exception.Message)
  }
}

function Wait-Health([string]$base, [int]$timeoutSec) {
  $deadline = (Get-Date).AddSeconds($timeoutSec)
  $last = ''
  while ((Get-Date) -lt $deadline) {
    try {
      $res = Invoke-WebRequest -Uri "$base/health" -UseBasicParsing -TimeoutSec 3
      if ($res.StatusCode -eq 200) { return ($res.Content | ConvertFrom-Json) }
      $last = "status $($res.StatusCode)"
    } catch {
      $last = $_.Exception.Message
    }
    Start-Sleep -Milliseconds 300
  }
  throw "timeout after $timeoutSec s waiting for $base/health : $last"
}

# Same-name processes that belong to THIS run only (match the executable path, never kill user instances)
function Get-OurProcess([string]$name, [string]$fullPath) {
  $out = @()
  $list = @(Get-Process -Name $name -ErrorAction SilentlyContinue)
  foreach ($item in $list) {
    try {
      if ($item.Path -and ($item.Path.ToLowerInvariant() -eq $fullPath.ToLowerInvariant())) { $out += $item }
    } catch {
      # cannot read Path (permissions): skip instead of risking a wrong kill
    }
  }
  return $out
}

function Stop-Target($proc, [string]$base, [string]$name, [string]$fullPath) {
  try { Invoke-WebRequest -Method Post -Uri "$base/shutdown" -UseBasicParsing -TimeoutSec 5 | Out-Null } catch { }
  $deadline = (Get-Date).AddSeconds(10)
  while ((Get-Date) -lt $deadline) {
    try { $proc.Refresh() } catch { }
    if ($proc.HasExited) { break }
    Start-Sleep -Milliseconds 250
  }
  # main process still alive: kill the whole tree (Electron renderer/gpu children live under it)
  try {
    if (-not $proc.HasExited) { & taskkill.exe /PID $proc.Id /T /F 2>&1 | Out-Null }
  } catch {
    Write-Warning ("taskkill failed for pid " + $proc.Id + ": " + $_.Exception.Message)
  }
  Start-Sleep -Milliseconds 400
  # parent exited but children may be orphaned: only kill those whose executable path is our target
  foreach ($left in @(Get-OurProcess $name $fullPath)) {
    try { & taskkill.exe /PID $left.Id /T /F 2>&1 | Out-Null } catch { Write-Warning ("taskkill failed for pid " + $left.Id) }
  }
}

# ---------- target selection ----------

$Proc = $null
$RunDir = $null
$PetDataDir = $null
$DshHome = $null
$TargetLabel = ''
$TargetName = ''

if ($Self -and $Exe) { throw '-Self and -Exe are mutually exclusive' }
if (-not $Self -and -not $Exe) { throw 'pass -Exe <path> (app under test) or -Self (legacy self-check)' }

if ($Self) {
  if (-not (Test-Path $LegacyApp)) { throw "legacy app dir not found: $LegacyApp (pass -LegacyApp <dir>)" }
  $RunDir = Join-Path $RepoRoot (".scratch\legacy-app-" + $RunId)
  $legacyExe = Join-Path $RunDir 'dsh-petNG.exe'
  if (-not (Test-Path $legacyExe)) {
    Remove-PathSafe $RunDir 'stale run dir'
    New-Item -ItemType Directory -Path $RunDir -Force | Out-Null
    Write-Host "[diff] copying legacy app to isolated dir: $RunDir"
    & robocopy.exe $LegacyApp $RunDir /E /XD data /NFL /NDL /NJH /NJS /NP /MT:16 | Out-Null
    if ($LASTEXITCODE -gt 7) { throw "robocopy failed with exit code $LASTEXITCODE" }
  }
  $Exe = $legacyExe
  $DshHome = Join-Path $RunDir 'data'
  Remove-PathSafe $DshHome 'previous run data dir'
  $PetDataDir = Join-Path $DshHome 'dsh-pet-ng'
  New-Item -ItemType Directory -Path $PetDataDir -Force | Out-Null
  Set-Content -LiteralPath (Join-Path $PetDataDir '.initialized') -Value '1970-01-01T00:00:00.000Z' -Encoding ASCII
  $env:DSH_PET_SKIP_MIGRATION = '1'
  $env:DSH_PET_UPDATE_DELAY_MS = '600000'
  $TargetLabel = 'legacy-electron-1.0.2'
} else {
  if (-not (Test-Path $Exe)) { throw "app under test not found: $Exe" }
  $Exe = (Resolve-Path $Exe).Path
  if (-not $DataRoot) {
    $DataRoot = Join-Path $RepoRoot (".scratch\contract-diff\run-" + $RunId)
  }
  Remove-PathSafe $DataRoot 'previous run data dir'
  $DshHome = $DataRoot
  $PetDataDir = Join-Path $DshHome 'dsh-pet-ng'
  New-Item -ItemType Directory -Path $PetDataDir -Force | Out-Null
  # Isolated dir must not adopt real legacy data; -Self sets this too (src/main/index.ts:519).
  $env:DSH_PET_SKIP_MIGRATION = '1'
  $TargetLabel = 'target-exe'
}

$TargetName = Split-Path -Leaf $Exe
$env:DSH_HOME = $DshHome
$env:DSH_PET_APP_PORT = [string]$Port

Write-Host "[diff] run id      : $RunId"
Write-Host "[diff] target      : $Exe"
Write-Host "[diff] DSH_HOME    : $DshHome"
Write-Host "[diff] port        : $Port"

$diffCount = 1
try {
  $Proc = Start-Process -FilePath $Exe -ArgumentList @('--port', [string]$Port) -WorkingDirectory (Split-Path -Parent $Exe) -PassThru
  $health = Wait-Health $Base $ReadyTimeoutSec
  Write-Host "[diff] /health ok  : $($health | ConvertTo-Json -Compress)"
  Write-Host ''
  & $Node $Runner --base $Base --mode diff --data-dir $PetDataDir --dsh-home $DshHome --assets $AssetsConfig --source $TargetLabel
  $diffCount = $LASTEXITCODE
  if ($null -eq $diffCount) { $diffCount = 1 }
} catch {
  Write-Host ''
  Write-Host ("[diff] harness failed: " + $_.Exception.Message)
  $diffCount = 1
} finally {
  if ($Proc) {
    if ($KeepRunning) {
      Write-Host "[diff] -KeepRunning: target still running (pid $($Proc.Id))"
    } else {
      Stop-Target $Proc $Base $TargetName $Exe
    }
  }
  $residual = @(Get-OurProcess $TargetName $Exe)
  if ($residual.Count -eq 0) {
    Write-Host '[diff] residual processes: none'
  } else {
    Write-Host ("[diff] residual processes: " + (($residual | ForEach-Object { $_.Id }) -join ', '))
  }
  if ($Self -and -not $KeepArtifacts -and -not $KeepRunning) {
    if ($residual.Count -eq 0) { Remove-PathSafe $RunDir 'end of run' }
    else { Write-Warning "run dir kept because residual processes still hold files: $RunDir" }
  }
}

Write-Host ''
Write-Host "[diff] contract diff: $diffCount differences (exit code = difference count; 0 = pass)"
exit ([Math]::Min($diffCount, 250))

