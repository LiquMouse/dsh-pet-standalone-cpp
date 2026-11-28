<#
.SYNOPSIS
  Build the portable (unzip-and-run) dsh-pet-ng distribution as a zip.

.DESCRIPTION
  Layout inside the zip (no wrapper directory):
    dsh-pet-ng.exe, runtime DLLs, assets\ (config.jsonc + logo.png + webp/ fonts/
    memes/ pic/), LICENSE, README-<portable suffix>.txt

  The exe finds assets\config.jsonc next to itself, and stores user data in
  <unzip dir>\data\dsh-pet-ng (created on first run). The zip deliberately
  contains no data\, no .pdb, no test/demo exes, no .git/.scratch and no
  webm/ or preview/ assets.

  The staged exe and runtime DLLs are also written to dist\payload\, which
  package-installer.ps1 reuses so the zip and the setup contain the same
  binary bytes even while the shared build tree flips between Debug/Release.

.PARAMETER Version
  Product version (default: parsed from cpp/CMakeLists.txt).
.PARAMETER OutDir
  Output root (default: <repo>\dist). The zip lands directly in it.
.PARAMETER SkipBuild
  Do not try to build Release when build\windows-x64\dsh-pet-ng.exe is missing
  or is a Debug build.
.PARAMETER KeepStage
  Keep dist\portable\dsh-pet-ng-<version>-win-x64\ after zipping.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\package-portable.ps1
#>
[CmdletBinding()]
param(
    [string]$Version,
    [string]$OutDir,
    [switch]$SkipBuild,
    [switch]$KeepStage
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
$ReleaseExe = Join-Path $BuildDir 'dsh-pet-ng.exe'
if (-not $OutDir) { $OutDir = Join-Path $Root 'dist' }

$RuntimeDlls = @('spdlog.dll', 'fmt.dll', 'libwebp.dll', 'libwebpdemux.dll', 'libsharpyuv.dll')
$AssetDirs = @('webp', 'fonts', 'memes', 'pic')
# "README-<portable suffix>.txt" built from code points: the script stays pure ASCII and does
# not depend on the file encoding PowerShell happens to assume.
$ReadmeName = 'README-' + [char]0x4FBF + [char]0x643A + [char]0x7248 + '.txt'

function Fail([string]$Message) {
    Write-Host "[package-portable] FAIL: $Message"
    exit 1
}

function Get-ProjectVersion {
    $cmakeLists = Join-Path $Root 'cpp\CMakeLists.txt'
    if (-not (Test-Path -LiteralPath $cmakeLists)) { Fail "missing $cmakeLists" }
    $text = Get-Content -LiteralPath $cmakeLists -Raw
    if ($text -match 'project\s*\(\s*dsh-pet-ng\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
        return $Matches[1]
    }
    Fail "cannot parse the project version from $cmakeLists"
}

function Get-SevenZip {
    foreach ($candidate in @('C:\Program Files\7-Zip\7z.exe', 'C:\Program Files (x86)\7-Zip\7z.exe')) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    $command = Get-Command 7z.exe -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    Fail '7-Zip (7z.exe) not found; install 7-Zip or add 7z.exe to PATH'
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

if (-not $Version) { $Version = Get-ProjectVersion }
if ($Version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') { Fail "invalid version '$Version'" }
Write-Host "[package-portable] dsh-pet-ng $Version"

# --- Release build --------------------------------------------------------
function Invoke-ReleaseBuild {
    $buildBat = Join-Path $Root 'scripts\win-build.bat'
    if (Test-Path -LiteralPath $buildBat) {
        Write-Host '[package-portable] running scripts\win-build.bat Release'
        & $buildBat Release
        if ($LASTEXITCODE -ne 0) {
            Write-Host "[package-portable] WARN: win-build.bat Release failed (exit $LASTEXITCODE)"
        }
    }
    $version = ''
    if (Test-Path -LiteralPath $ReleaseExe) {
        $version = (& $ReleaseExe --version 2>&1 | Out-String).Trim()
    }
    if ($version -notmatch '\bRelease\b') {
        Write-Host '[package-portable] building only the dsh-pet-ng target in Release (avoids half-done demo/test targets)'
        $cmake = Get-CMake
        if (-not $cmake) { Fail 'cmake.exe not found; set DSH_CMAKE or run scripts\win-build.bat Release' }
        & $cmake --build $BuildDir --config Release --target dsh-pet-ng --parallel
        if ($LASTEXITCODE -ne 0) { Fail "cmake build of dsh-pet-ng (Release) failed with exit $LASTEXITCODE" }
    }
}

$versionText = ''
if (Test-Path -LiteralPath $ReleaseExe) {
    $versionText = (& $ReleaseExe --version 2>&1 | Out-String).Trim()
}
if ($versionText -notmatch '\bRelease\b') {
    if ($SkipBuild) {
        Fail "build\windows-x64\dsh-pet-ng.exe is not a Release build ($versionText); run scripts\win-build.bat Release or drop -SkipBuild"
    }
    Invoke-ReleaseBuild
    if (-not (Test-Path -LiteralPath $ReleaseExe)) { Fail "Release exe still missing after build: $ReleaseExe" }
    $versionText = (& $ReleaseExe --version 2>&1 | Out-String).Trim()
}
Write-Host "[package-portable] exe: $versionText"
if ($versionText -notmatch '\bRelease\b') {
    Fail "build\windows-x64\dsh-pet-ng.exe is not a Release build ($versionText); run scripts\win-build.bat Release"
}

$dlls = @{}
foreach ($dll in $RuntimeDlls) {
    $path = Join-Path $BuildDir $dll
    if (-not (Test-Path -LiteralPath $path)) { Fail "runtime DLL missing: $path" }
    $dlls[$dll] = $path
}

$sevenZip = Get-SevenZip
Write-Host "[package-portable] 7-Zip: $sevenZip"

# --- stage ----------------------------------------------------------------
$stem = "dsh-pet-ng-$Version-win-x64"
$Stage = Join-Path (Join-Path $OutDir 'portable') $stem
if (Test-Path -LiteralPath $Stage) { Remove-Item -LiteralPath $Stage -Recurse -Force }
$stageAssets = Join-Path $Stage 'assets'
New-Item -ItemType Directory -Path $stageAssets -Force | Out-Null

Copy-Item -LiteralPath $ReleaseExe -Destination $Stage -Force
$stagedExe = Join-Path $Stage 'dsh-pet-ng.exe'
$stagedExeHash = (Get-FileHash -LiteralPath $stagedExe -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host "[package-portable] exe sha256: $stagedExeHash"
foreach ($dll in $RuntimeDlls) { Copy-Item -LiteralPath $dlls[$dll] -Destination $Stage -Force }
foreach ($file in @('config.jsonc', 'logo.png')) {
    $source = Join-Path $Root "assets\$file"
    if (-not (Test-Path -LiteralPath $source)) { Fail "asset file missing: $source" }
    Copy-Item -LiteralPath $source -Destination $stageAssets -Force
}
foreach ($dir in $AssetDirs) {
    $source = Join-Path $Root "assets\$dir"
    if (-not (Test-Path -LiteralPath $source)) { Fail "asset directory missing: $source" }
    Copy-Item -LiteralPath $source -Destination $stageAssets -Recurse -Force
}
foreach ($file in @('LICENSE')) {
    $source = Join-Path $Root $file
    if (-not (Test-Path -LiteralPath $source)) { Fail "missing $source" }
    Copy-Item -LiteralPath $source -Destination $Stage -Force
}
$readmeSource = Join-Path $Root (Join-Path 'cpp\installer' $ReadmeName)
if (-not (Test-Path -LiteralPath $readmeSource)) { Fail "missing $readmeSource" }
Copy-Item -LiteralPath $readmeSource -Destination $Stage -Force

# --- shared binary payload ------------------------------------------------
# package-installer.ps1 reuses these exact bytes, so the zip and the setup can
# never disagree even while the shared build tree flips between Debug/Release.
$PayloadDir = Join-Path $OutDir 'payload'
if (Test-Path -LiteralPath $PayloadDir) { Remove-Item -LiteralPath $PayloadDir -Recurse -Force }
New-Item -ItemType Directory -Path $PayloadDir -Force | Out-Null
Copy-Item -LiteralPath $stagedExe -Destination $PayloadDir -Force
foreach ($dll in $RuntimeDlls) { Copy-Item -LiteralPath (Join-Path $Stage $dll) -Destination $PayloadDir -Force }
Write-Host "[package-portable] binary payload: $PayloadDir"

# --- zip ------------------------------------------------------------------
$zip = Join-Path $OutDir "$stem-portable.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
Write-Host "[package-portable] compressing $Stage -> $zip"
Push-Location -LiteralPath $Stage
try {
    & $sevenZip a -tzip -mx=1 -mmt=on $zip '.\*' | Out-Null
    if ($LASTEXITCODE -ne 0) { Fail "7z failed with exit $LASTEXITCODE" }
}
finally {
    Pop-Location
}

# --- verify ---------------------------------------------------------------
# Read the archive through .NET instead of parsing `7z l` output: 7z writes its
# console output in the system code page, so Chinese entry names would not survive
# a UTF-8 console/redirect mismatch. ZipArchive gives real Unicode names.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$paths = New-Object System.Collections.Generic.List[string]
$archive = [System.IO.Compression.ZipFile]::OpenRead($zip)
try {
    foreach ($entry in $archive.Entries) {
        if ($entry.FullName) { $paths.Add(($entry.FullName -replace '/', '\')) }
    }
}
finally {
    $archive.Dispose()
}
if ($paths.Count -lt 2) { Fail 'the zip listing is empty' }

$required = @('dsh-pet-ng.exe', 'assets\config.jsonc', 'assets\logo.png', 'LICENSE', $ReadmeName)
$missing = @($required | Where-Object { -not $paths.Contains($_) })
if ($missing.Count -gt 0) { Fail "zip layout is missing: $($missing -join ', ')" }

$webpSource = @(Get-ChildItem -LiteralPath (Join-Path $Root 'assets\webp') -File -Filter '*.webp')
$webpArchive = @($paths | Where-Object { $_ -match '^assets\\webp\\[^\\]+\.webp$' })
if ($webpArchive.Count -ne $webpSource.Count) {
    Fail "webp count mismatch: source $($webpSource.Count), zip $($webpArchive.Count)"
}
foreach ($dir in @('fonts', 'memes', 'pic')) {
    $count = @($paths | Where-Object { $_ -match ("^assets\\$dir\\") }).Count
    if ($count -lt 1) { Fail "zip has no assets\$dir\ files" }
}

$forbidden = @(
    '\.pdb$',
    '(^|\\)\.git(\\|$)',
    '\.scratch(\\|$)',
    '_tests\.exe$',
    '-demo\.exe$',
    'crash_probe',
    '\.webm$',
    '^assets\\preview(\\|$)',
    'spdlogd\.dll$',
    'fmtd\.dll$'
)
foreach ($pattern in $forbidden) {
    $hit = @($paths | Where-Object { $_ -match $pattern })
    if ($hit.Count -gt 0) { Fail "zip contains a dev artifact ($pattern): $($hit -join ', ')" }
}

$sizeBytes = (Get-Item -LiteralPath $zip).Length
$sizeMiB = [math]::Round($sizeBytes / 1MB, 1)
$sha256 = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host "[package-portable] PASS layout: dsh-pet-ng.exe + assets ($($webpArchive.Count) webp) + LICENSE + $ReadmeName"
Write-Host "[package-portable] PASS exclusions: no .pdb/.git/.scratch/tests/demo/webm/preview/debug DLLs"
Write-Host "[package-portable] PASS entries: $($paths.Count)"
Write-Host "[package-portable] artifact: $zip"
Write-Host "[package-portable] size: $sizeMiB MiB ($sizeBytes bytes)"
Write-Host "[package-portable] sha256: $sha256"

if (-not $KeepStage) {
    Remove-Item -LiteralPath $Stage -Recurse -Force
}

exit 0
