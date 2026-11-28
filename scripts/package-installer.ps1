<#
.SYNOPSIS
  Compile the Inno Setup installer for dsh-pet-ng.

.DESCRIPTION
  Wraps cpp\installer\dsh-pet-ng.iss: finds ISCC.exe, passes the product version
  (from cpp/CMakeLists.txt) and the output directory, then prints the artifact
  path, size and SHA256.

  The exe/DLLs come from dist\payload\ (written by package-portable.ps1) so the
  portable zip and the setup ship identical bytes; if it is missing, the script
  builds dsh-pet-ng in Release and populates it.

  Inno Setup 6 is installed per-user with winget (see docs/packaging.md); ISCC is
  looked up in this order: -IsccPath, $env:ISCC_EXE, %LOCALAPPDATA%\Programs\
  Inno Setup 6\ISCC.exe, Program Files, <repo>\.scratch\inno\ISCC.exe.

.PARAMETER Version
  Product version (default: parsed from cpp/CMakeLists.txt).
.PARAMETER OutDir
  Output directory (default: <repo>\dist).
.PARAMETER AppIdSuffix
  Appended to the installer AppId. Used by package-smoke.ps1 to keep a test
  installation isolated from a real one; never set it for release builds.
.PARAMETER IsccPath
  Explicit path to ISCC.exe.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\package-installer.ps1
#>
[CmdletBinding()]
param(
    [string]$Version,
    [string]$OutDir,
    [string]$AppIdSuffix,
    [string]$IsccPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Redirected logs are UTF-8 so the Chinese artifact names stay readable in docs;
# an interactive console keeps its own code page.
if ([Console]::IsOutputRedirected) {
    [Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
}

$Root = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $Root 'build\windows-x64'
$Iss = Join-Path $Root 'cpp\installer\dsh-pet-ng.iss'
$RuntimeDlls = @('spdlog.dll', 'fmt.dll', 'libwebp.dll', 'libwebpdemux.dll', 'libsharpyuv.dll')
if (-not $OutDir) { $OutDir = Join-Path $Root 'dist' }

function Fail([string]$Message) {
    Write-Host "[package-installer] FAIL: $Message"
    exit 1
}

function Get-ProjectVersion {
    $cmakeLists = Join-Path $Root 'cpp\CMakeLists.txt'
    $text = Get-Content -LiteralPath $cmakeLists -Raw
    if ($text -match 'project\s*\(\s*dsh-pet-ng\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
        return $Matches[1]
    }
    Fail "cannot parse the project version from $cmakeLists"
}

function Get-IsccVersion([string]$Iscc) {
    $key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1'
    try {
        if (Test-Path -LiteralPath $key) {
            $value = (Get-ItemProperty -LiteralPath $key).DisplayVersion
            if ($value) { return $value }
        }
    } catch { }
    try {
        $value = (Get-Item -LiteralPath $Iscc).VersionInfo.FileVersion
        if ($value -and $value -ne '0.0.0.0') { return $value }
    } catch { }
    return 'unknown'
}

function Get-CMake {
    if ($env:DSH_CMAKE -and (Test-Path -LiteralPath $env:DSH_CMAKE)) { return $env:DSH_CMAKE }
    $candidates = @('D:\Program Files\CMake\bin\cmake.exe')
    if ($env:ProgramFiles) { $candidates += (Join-Path $env:ProgramFiles 'CMake\bin\cmake.exe') }
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    $command = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    return $null
}

function Get-HeadRevision {
    $git = Get-Command git.exe -ErrorAction SilentlyContinue
    if (-not $git) { return '' }
    try {
        return (& $git.Source -C $Root rev-parse --short HEAD 2>$null | Out-String).Trim()
    } catch { return '' }
}

function Find-Iscc {
    if ($IsccPath) {
        if (-not (Test-Path -LiteralPath $IsccPath)) { Fail "ISCC.exe not found: $IsccPath" }
        return $IsccPath
    }
    $candidates = @()
    if ($env:ISCC_EXE) { $candidates += $env:ISCC_EXE }
    if ($env:LOCALAPPDATA) { $candidates += (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe') }
    $candidates += 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe'
    $candidates += 'C:\Program Files\Inno Setup 6\ISCC.exe'
    $candidates += (Join-Path $Root '.scratch\inno\ISCC.exe')
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    Fail 'ISCC.exe (Inno Setup 6) not found. Install it with: winget install -e --id JRSoftware.InnoSetup --accept-package-agreements --accept-source-agreements (see docs/packaging.md)'
}

if (-not $Version) { $Version = Get-ProjectVersion }
if ($Version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') { Fail "invalid version '$Version'" }
if (-not (Test-Path -LiteralPath $Iss)) { Fail "missing $Iss" }
Write-Host "[package-installer] dsh-pet-ng $Version"

# --- payload sanity -------------------------------------------------------
$payload = @((Join-Path $BuildDir 'dsh-pet-ng.exe'))
foreach ($dll in $RuntimeDlls) { $payload += (Join-Path $BuildDir $dll) }
$payload += (Join-Path $Root 'assets\config.jsonc')
$payload += (Join-Path $Root 'assets\logo.png')
$payload += (Join-Path $Root 'LICENSE')
$missing = @($payload | Where-Object { -not (Test-Path -LiteralPath $_) })
if ($missing.Count -gt 0) {
    Fail ("payload missing: " + ($missing -join ', ') + '. Run scripts\win-build.bat Release first.')
}
$webpCount = @(Get-ChildItem -LiteralPath (Join-Path $Root 'assets\webp') -File -Filter '*.webp').Count
if ($webpCount -lt 1) { Fail 'assets\webp has no .webp files' }

$OutDir = [System.IO.Path]::GetFullPath($OutDir)
if (-not (Test-Path -LiteralPath $OutDir)) { New-Item -ItemType Directory -Path $OutDir -Force | Out-Null }

$iscc = Find-Iscc
$isccVersion = Get-IsccVersion $iscc
Write-Host "[package-installer] ISCC ${isccVersion}: $iscc"

$isccArgs = @()
if ($AppIdSuffix) {
    $isccArgs += "/DAppIdSuffix=$AppIdSuffix"
    Write-Host "[package-installer] isolated AppId suffix: $AppIdSuffix"
}
$isccArgs += "/DAppVersion=$Version"
$isccArgs += "/DOutputDir=`"$OutDir`""

# The shared build tree also serves Debug builds, and ISCC needs about two minutes
# to compress the payload. package-portable.ps1 therefore leaves the exact
# packaged binaries in dist\payload; reuse them so the zip and the setup ship
# identical exe/DLL bytes. If the payload is missing or stale (different git
# revision), build Release once and repopulate it.
$PayloadDir = Join-Path $Root 'dist\payload'
function Test-ReleasePayload([string]$Dir) {
    $exe = Join-Path $Dir 'dsh-pet-ng.exe'
    if (-not (Test-Path -LiteralPath $exe)) { return '' }
    foreach ($dll in $RuntimeDlls) {
        if (-not (Test-Path -LiteralPath (Join-Path $Dir $dll))) { return '' }
    }
    $text = (& $exe --version 2>&1 | Out-String).Trim()
    if ($text -notmatch '\bRelease\b') { return '' }
    $head = Get-HeadRevision
    if ($head -and $text -match 'rev ([0-9a-f]+)' -and $Matches[1] -ne $head) {
        Write-Host "[package-installer] WARN: dist\payload was built from rev $($Matches[1]), HEAD is $head; reusing it (run package-portable.ps1 to refresh)"
    }
    return $text
}
function Update-ReleasePayload([string]$Dir) {
    $cmake = Get-CMake
    if (-not $cmake) { return '' }
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        Write-Host "[package-installer] dist\payload missing or stale; building dsh-pet-ng (Release), attempt $attempt"
        & $cmake --build $BuildDir --config Release --target dsh-pet-ng --parallel 2>&1 | ForEach-Object { Write-Host "  $_" }
        $exe = Join-Path $BuildDir 'dsh-pet-ng.exe'
        $text = ''
        if (Test-Path -LiteralPath $exe) { $text = (& $exe --version 2>&1 | Out-String).Trim() }
        if ($text -notmatch '\bRelease\b') { Start-Sleep -Seconds 2; continue }
        if (Test-Path -LiteralPath $Dir) { Remove-Item -LiteralPath $Dir -Recurse -Force }
        New-Item -ItemType Directory -Path $Dir -Force | Out-Null
        Copy-Item -LiteralPath $exe -Destination $Dir -Force
        foreach ($dll in $RuntimeDlls) { Copy-Item -LiteralPath (Join-Path $BuildDir $dll) -Destination $Dir -Force }
        $text = Test-ReleasePayload $Dir
        if ($text) { return $text }
        Start-Sleep -Seconds 2
    }
    return ''
}
$payloadVersion = Test-ReleasePayload $PayloadDir
if (-not $payloadVersion) { $payloadVersion = Update-ReleasePayload $PayloadDir }
if (-not $payloadVersion) {
    Fail 'dist\payload has no usable Release binaries. Run scripts\win-build.bat Release, then scripts\package-portable.ps1.'
}
$payloadExe = Join-Path $PayloadDir 'dsh-pet-ng.exe'
$payloadHash = (Get-FileHash -LiteralPath $payloadExe -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host "[package-installer] exe: $payloadVersion"
Write-Host "[package-installer] payload: $PayloadDir"
Write-Host "[package-installer] exe sha256: $payloadHash"
$isccArgs += "/DPayloadDir=`"$PayloadDir`""
$isccArgs += "`"$Iss`""
Write-Host ("[package-installer] ISCC " + ($isccArgs -join ' '))

$stdoutLog = Join-Path $env:TEMP ("dsh-pet-ng-iscc-" + [guid]::NewGuid().ToString('N').Substring(0, 8) + '.log')
$stderrLog = $stdoutLog + '.err'
$compiler = Start-Process -FilePath $iscc -ArgumentList $isccArgs -Wait -PassThru -NoNewWindow -RedirectStandardOutput $stdoutLog -RedirectStandardError $stderrLog
$code = $compiler.ExitCode
$stdout = @()
if (Test-Path -LiteralPath $stdoutLog) { $stdout = @(Get-Content -LiteralPath $stdoutLog -ErrorAction SilentlyContinue) }
$stderr = @()
if (Test-Path -LiteralPath $stderrLog) { $stderr = @(Get-Content -LiteralPath $stderrLog -ErrorAction SilentlyContinue) }
Remove-Item -LiteralPath $stdoutLog, $stderrLog -Force -ErrorAction SilentlyContinue
foreach ($line in ($stdout | Select-Object -Last 15)) { Write-Host "  $line" }
foreach ($line in $stderr) { Write-Host "  $line" }
if ($code -ne 0) { Fail "ISCC failed with exit code $code" }

$setup = Join-Path $OutDir "dsh-pet-ng-$Version-win-x64-setup.exe"
if (-not (Test-Path -LiteralPath $setup)) { Fail "ISCC reported success but the artifact is missing: $setup" }
$sizeBytes = (Get-Item -LiteralPath $setup).Length
$sizeMiB = [math]::Round($sizeBytes / 1MB, 1)
$sha256 = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host "[package-installer] PASS payload: exe + 5 runtime DLLs + assets ($webpCount webp) + LICENSE"
Write-Host "[package-installer] PASS compiled: $setup"
Write-Host "[package-installer] size: $sizeMiB MiB ($sizeBytes bytes)"
Write-Host "[package-installer] sha256: $sha256"

exit 0
