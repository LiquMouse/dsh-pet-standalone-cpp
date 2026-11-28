<#
.SYNOPSIS
  End-to-end smoke test for the dsh-pet-ng packages.

.DESCRIPTION
  Repeatable pipeline (every step prints PASS/FAIL, the script ends with a summary):
    1. build the two artifacts (package-portable.ps1 + package-installer.ps1)
    2. extract the portable zip into %TEMP%, check the layout
    3. start the portable exe on a free loopback port, poll GET /health
    4. prove data went to <unzip>\data\dsh-pet-ng
    5. silent-install the setup into %TEMP% and start it, poll /health
    6. write fake data (main-config.jsonc + memory.json) into <install>\data\dsh-pet-ng
    7. run the setup again over the same directory (upgrade) and assert the data is intact
    8. start the upgraded exe again, then silently uninstall and assert the install dir,
       data and the HKCU uninstall entry are gone.

  The fake data contains no real API keys, session ids or memory content.
  If a real dsh-petNG installation is registered in HKCU the script refuses to run
  (it uses the production AppId so that the real installer is what gets tested).

.PARAMETER Version
  Product version (default: parsed from cpp/CMakeLists.txt).
.PARAMETER PortableZip
  Use an existing portable zip instead of the default dist\... path.
.PARAMETER SetupPath
  Use an existing setup exe instead of the default dist\... path.
.PARAMETER SkipPackage
  Reuse artifacts already in dist\ instead of running the packaging scripts.
.PARAMETER KeepTemp
  Keep the %TEMP% working directory even on success.
.PARAMETER Port
  Requested loopback port; 0 (default) picks a free one for every launch.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\package-smoke.ps1
#>
[CmdletBinding()]
param(
    [string]$Version,
    [string]$PortableZip,
    [string]$SetupPath,
    [switch]$SkipPackage,
    [switch]$KeepTemp,
    [int]$Port = 0
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Redirected logs are UTF-8 so the Chinese artifact names stay readable in docs;
# an interactive console keeps its own code page.
if ([Console]::IsOutputRedirected) {
    [Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
}

$Root = Split-Path -Parent $PSScriptRoot
$TempRoot = Join-Path $env:TEMP ("dsh-pet-ng-smoke-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
$UninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\cn.luoqingciya.dshpetng_is1'
# "README-<portable suffix>.txt" built from code points: the script stays pure ASCII and does
# not depend on the file encoding PowerShell happens to assume.
$ReadmeName = 'README-' + [char]0x4FBF + [char]0x643A + [char]0x7248 + '.txt'
$script:Proc = $null
$script:HealthPort = 0
$script:Checks = New-Object System.Collections.Generic.List[object]
$script:Failed = $false

function Get-ProjectVersion {
    $cmakeLists = Join-Path $Root 'cpp\CMakeLists.txt'
    $text = Get-Content -LiteralPath $cmakeLists -Raw
    if ($text -match 'project\s*\(\s*dsh-pet-ng\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
        return $Matches[1]
    }
    throw "cannot parse the project version from $cmakeLists"
}

function Get-SevenZip {
    foreach ($candidate in @('C:\Program Files\7-Zip\7z.exe', 'C:\Program Files (x86)\7-Zip\7z.exe')) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    $command = Get-Command 7z.exe -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    throw '7-Zip (7z.exe) not found; install 7-Zip or add 7z.exe to PATH'
}

function Check([string]$Name, [bool]$Ok, [string]$Detail = '') {
    $script:Checks.Add([pscustomobject]@{ Name = $Name; Ok = $Ok })
    if (-not $Ok) { $script:Failed = $true }
    $line = if ($Ok) { "PASS $Name" } else { "FAIL $Name" }
    if ($Detail) { $line = "$line ($Detail)" }
    Write-Host $line
}

function Show-LogTail([string]$Path, [int]$Lines = 20) {
    if (Test-Path -LiteralPath $Path) {
        Write-Host "[package-smoke] log tail: $Path"
        Get-Content -LiteralPath $Path -Tail $Lines -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "  $_" }
    }
}

function Get-FreePort {
    $listener = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Loopback, 0)
    $listener.Start()
    try { return ([System.Net.IPEndPoint]$listener.LocalEndpoint).Port }
    finally { $listener.Stop() }
}

function Wait-ForHealth([string]$Exe, [int]$RequestedPort, [string]$WorkDir, [int]$TimeoutSec = 45) {
    if ($script:Proc) { Stop-App | Out-Null }
    $script:Proc = Start-Process -FilePath $Exe -ArgumentList @('--port', "$RequestedPort") -WorkingDirectory $WorkDir -PassThru
    $script:HealthPort = $RequestedPort
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ($script:Proc.HasExited) { return $null }
        try {
            $response = Invoke-RestMethod -Uri ("http://127.0.0.1:{0}/health" -f $RequestedPort) -TimeoutSec 2
            if ($response -and $response.name) {
                $script:HealthPort = [int]$response.port
                return $response
            }
        }
        catch { }
        Start-Sleep -Milliseconds 250
    }
    return $null
}

function Stop-App {
    if (-not $script:Proc) { return $true }
    $procId = $script:Proc.Id
    if (-not $script:Proc.HasExited) {
        try { Invoke-RestMethod -Method Post -Uri ("http://127.0.0.1:{0}/shutdown" -f $script:HealthPort) -TimeoutSec 2 | Out-Null }
        catch { }
        Start-Sleep -Milliseconds 700
    }
    if (-not $script:Proc.HasExited) {
        & taskkill /PID $procId /T /F | Out-Null
        Start-Sleep -Milliseconds 500
    }
    $script:Proc = $null
    return ($null -eq (Get-Process -Id $procId -ErrorAction SilentlyContinue))
}

function Write-Fixture([string]$InstallDir) {
    $dataDir = Join-Path $InstallDir 'data\dsh-pet-ng'
    New-Item -ItemType Directory -Path $dataDir -Force | Out-Null
    $config = "{`r`n  // package-smoke fixture: user config, must survive the upgrade`r`n  `"sleepAfterSec`": 300`r`n}`r`n"
    $memory = "{`"rounds`":[]}`r`n"
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText((Join-Path $dataDir 'main-config.jsonc'), $config, $utf8)
    [System.IO.File]::WriteAllText((Join-Path $dataDir 'memory.json'), $memory, $utf8)
    Write-Host "[package-smoke] fixture written: $dataDir"
}

function Get-DataHashes([string]$InstallDir) {
    $dataDir = Join-Path $InstallDir 'data\dsh-pet-ng'
    $hashes = @{}
    foreach ($name in @('main-config.jsonc', 'memory.json')) {
        $hashes[$name] = (Get-FileHash -LiteralPath (Join-Path $dataDir $name) -Algorithm SHA256).Hash
    }
    return $hashes
}

function Wait-PathGone([string]$Path, [int]$TimeoutSec = 60) {
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if (-not (Test-Path -LiteralPath $Path)) { return $true }
        Start-Sleep -Milliseconds 500
    }
    return (-not (Test-Path -LiteralPath $Path))
}

New-Item -ItemType Directory -Path $TempRoot -Force | Out-Null
Write-Host "[package-smoke] temp root: $TempRoot"

try {
    if (-not $Version) { $Version = Get-ProjectVersion }
    Write-Host "[package-smoke] dsh-pet-ng $Version"

    # --- 1. package -------------------------------------------------------
    if (-not $SkipPackage) {
        Write-Host '[package-smoke] STEP 1/8 package portable zip + installer'
        & (Join-Path $Root 'scripts\package-portable.ps1') -Version $Version
        if ($LASTEXITCODE -ne 0) { throw 'scripts\package-portable.ps1 failed' }
        & (Join-Path $Root 'scripts\package-installer.ps1') -Version $Version
        if ($LASTEXITCODE -ne 0) { throw 'scripts\package-installer.ps1 failed' }
    }
    if (-not $PortableZip) { $PortableZip = Join-Path $Root "dist\dsh-pet-ng-$Version-win-x64-portable.zip" }
    if (-not $SetupPath) { $SetupPath = Join-Path $Root "dist\dsh-pet-ng-$Version-win-x64-setup.exe" }
    if (-not (Test-Path -LiteralPath $PortableZip)) { throw "portable zip not found: $PortableZip" }
    if (-not (Test-Path -LiteralPath $SetupPath)) { throw "setup not found: $SetupPath" }
    Check 'artifacts exist (portable zip + setup)' $true

    if (Test-Path -LiteralPath $UninstallKey) {
        throw 'a real dsh-petNG installation is registered in HKCU; uninstall it before running package-smoke'
    }

    $sevenZip = Get-SevenZip

    # --- 2-4. portable -----------------------------------------------------
    Write-Host '[package-smoke] STEP 2/8 extract portable zip'
    $portableDir = Join-Path $TempRoot 'portable'
    New-Item -ItemType Directory -Path $portableDir -Force | Out-Null
    & $sevenZip x -y $PortableZip "-o$portableDir" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw '7z extraction failed' }
    $portableExe = Join-Path $portableDir 'dsh-pet-ng.exe'
    $portableLayout = (Test-Path -LiteralPath $portableExe) -and
        (Test-Path -LiteralPath (Join-Path $portableDir 'assets\config.jsonc')) -and
        (Test-Path -LiteralPath (Join-Path $portableDir 'LICENSE')) -and
        (Test-Path -LiteralPath (Join-Path $portableDir $ReadmeName))
    Check 'portable layout: exe + assets + LICENSE + README' $portableLayout
    if (-not $portableLayout) { throw 'portable layout is incomplete' }
    $portableExeHash = (Get-FileHash -LiteralPath $portableExe -Algorithm SHA256).Hash

    $port = if ($Port -gt 0) { $Port } else { Get-FreePort }
    Write-Host "[package-smoke] STEP 3/8 start portable exe on 127.0.0.1:$port"
    $health = Wait-ForHealth -Exe $portableExe -RequestedPort $port -WorkDir $portableDir
    if (-not $health) {
        Show-LogTail (Join-Path $portableDir 'data\dsh-pet-ng\app.log')
        throw 'portable exe did not answer /health'
    }
    Write-Host ('[package-smoke] health: ' + ($health | ConvertTo-Json -Compress))
    Check 'portable /health responds' $true "name=$($health.name) version=$($health.version) port=$($health.port)"

    Write-Host '[package-smoke] STEP 4/8 check portable data location'
    $portableData = Join-Path $portableDir 'data\dsh-pet-ng'
    Check 'portable data dir is <unzip>\data\dsh-pet-ng' (Test-Path -LiteralPath (Join-Path $portableData 'app.log'))
    Check 'portable process stopped' (Stop-App)

    # --- 5. install --------------------------------------------------------
    Write-Host '[package-smoke] STEP 5/8 silent install into temp directory'
    $installDir = Join-Path $TempRoot 'install'
    $installLog = Join-Path $TempRoot 'install-1.log'
    $installArgs = @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', '/NOICONS', '/MERGETASKS=!desktopicon', "/DIR=`"$installDir`"", "/LOG=`"$installLog`"")
    $setupProc = Start-Process -FilePath $SetupPath -ArgumentList $installArgs -Wait -PassThru
    Check 'installer exit code 0' ($setupProc.ExitCode -eq 0) "exit=$($setupProc.ExitCode)"
    if ($setupProc.ExitCode -ne 0) { Show-LogTail $installLog 40; throw 'silent install failed' }
    $installedExe = Join-Path $installDir 'dsh-pet-ng.exe'
    $installedLayout = (Test-Path -LiteralPath $installedExe) -and
        (Test-Path -LiteralPath (Join-Path $installDir 'assets\config.jsonc')) -and
        (Test-Path -LiteralPath (Join-Path $installDir 'unins000.exe'))
    Check 'installed layout: exe + assets + unins000.exe' $installedLayout
    if (-not $installedLayout) { Show-LogTail $installLog 40; throw 'installed layout is incomplete' }
    $installedExeHash = (Get-FileHash -LiteralPath $installedExe -Algorithm SHA256).Hash
    Check 'portable exe and installed exe are the same build' ($portableExeHash -eq $installedExeHash) "portable=$($portableExeHash.Substring(0, 12)) installed=$($installedExeHash.Substring(0, 12))"
    Check 'uninstall registry entry created' (Test-Path -LiteralPath $UninstallKey)

    $port = if ($Port -gt 0) { $Port } else { Get-FreePort }
    Write-Host "[package-smoke] start installed exe on 127.0.0.1:$port"
    $health = Wait-ForHealth -Exe $installedExe -RequestedPort $port -WorkDir $installDir
    if (-not $health) {
        Show-LogTail (Join-Path $installDir 'data\dsh-pet-ng\app.log')
        throw 'installed exe did not answer /health'
    }
    Write-Host ('[package-smoke] health: ' + ($health | ConvertTo-Json -Compress))
    Check 'installed /health responds' $true "name=$($health.name) version=$($health.version) port=$($health.port)"
    $dataDir = Join-Path $installDir 'data\dsh-pet-ng'
    Check 'installed data dir created under install dir' (Test-Path -LiteralPath (Join-Path $dataDir 'app.log'))
    Check 'installed process stopped' (Stop-App)

    # --- 6. fixtures -------------------------------------------------------
    Write-Host '[package-smoke] STEP 6/8 write fake data into the install dir'
    Write-Fixture $installDir
    $hashesBefore = Get-DataHashes $installDir
    Check 'fake data written (main-config.jsonc + memory.json)' ($hashesBefore.Count -eq 2)

    # --- 7. upgrade --------------------------------------------------------
    Write-Host '[package-smoke] STEP 7/8 install again (upgrade) and verify data survived'
    $upgradeLog = Join-Path $TempRoot 'install-2.log'
    $upgradeArgs = @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', '/NOICONS', '/MERGETASKS=!desktopicon', "/DIR=`"$installDir`"", "/LOG=`"$upgradeLog`"")
    $upgradeProc = Start-Process -FilePath $SetupPath -ArgumentList $upgradeArgs -Wait -PassThru
    Check 'upgrade installer exit code 0' ($upgradeProc.ExitCode -eq 0) "exit=$($upgradeProc.ExitCode)"
    if ($upgradeProc.ExitCode -ne 0) { Show-LogTail $upgradeLog 40; throw 'upgrade install failed' }
    $hashesAfter = Get-DataHashes $installDir
    $fixturesIntact = ($hashesAfter['main-config.jsonc'] -eq $hashesBefore['main-config.jsonc']) -and ($hashesAfter['memory.json'] -eq $hashesBefore['memory.json'])
    Check 'user data survives the upgrade (fixture hashes unchanged)' $fixturesIntact
    $keepDir = Join-Path $TempRoot 'dsh-pet-ng-data-keep'
    Check 'data-keep staging dir cleaned up' (-not (Test-Path -LiteralPath $keepDir))
    $guardLines = @(Get-Content -LiteralPath $upgradeLog -ErrorAction SilentlyContinue | Where-Object { $_ -match 'dsh-pet-ng: user data' })
    foreach ($line in $guardLines) { Write-Host "[package-smoke] guard: $line" }
    Check 'installer data guard ran (move aside + restore)' ($guardLines.Count -ge 2)

    $port = if ($Port -gt 0) { $Port } else { Get-FreePort }
    Write-Host "[package-smoke] start upgraded exe on 127.0.0.1:$port"
    $health = Wait-ForHealth -Exe $installedExe -RequestedPort $port -WorkDir $installDir
    if (-not $health) {
        Show-LogTail (Join-Path $installDir 'data\dsh-pet-ng\app.log')
        throw 'upgraded exe did not answer /health'
    }
    Check 'upgraded exe /health responds' $true "name=$($health.name) version=$($health.version) port=$($health.port)"
    Check 'data still present after the upgrade launch' ((Test-Path -LiteralPath (Join-Path $dataDir 'main-config.jsonc')) -and (Test-Path -LiteralPath (Join-Path $dataDir 'memory.json')))
    Check 'upgraded process stopped' (Stop-App)

    # --- 8. uninstall ------------------------------------------------------
    Write-Host '[package-smoke] STEP 8/8 silent uninstall'
    $uninstaller = Join-Path $installDir 'unins000.exe'
    if (-not (Test-Path -LiteralPath $uninstaller)) { throw "missing uninstaller: $uninstaller" }
    $uninstallProc = Start-Process -FilePath $uninstaller -ArgumentList @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART') -Wait -PassThru
    Check 'uninstaller exit code 0' ($uninstallProc.ExitCode -eq 0) "exit=$($uninstallProc.ExitCode)"
    Check 'install directory removed' (Wait-PathGone $installDir 60)
    Check 'data directory removed with the install dir' (-not (Test-Path -LiteralPath (Join-Path $installDir 'data')))
    Check 'uninstall registry entry removed' (-not (Test-Path -LiteralPath $UninstallKey))
}
catch {
    Write-Host "[package-smoke] FAIL: $($_.Exception.Message)"
    $script:Failed = $true
}
finally {
    try { Stop-App | Out-Null } catch { }
}

$passed = @($script:Checks | Where-Object { $_.Ok }).Count
$total = $script:Checks.Count
Write-Host ''
if (-not $script:Failed -and $total -gt 0 -and $passed -eq $total) {
    Write-Host "package-smoke summary: $passed/$total checks passed"
    $exitCode = 0
}
else {
    Write-Host "package-smoke summary: $passed/$total checks passed (FAIL)"
    $exitCode = 1
}

if ($KeepTemp -or $exitCode -ne 0) {
    Write-Host "[package-smoke] temp kept for inspection: $TempRoot"
}
else {
    Remove-Item -LiteralPath $TempRoot -Recurse -Force -ErrorAction SilentlyContinue
}

exit $exitCode
