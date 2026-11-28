<#
.SYNOPSIS
    M4 animation benchmark harness for dsh-pet-ng.

.DESCRIPTION
    Starts the application under test, lets it play one clip for N seconds with N pets, and
    reports avg fps / worst frame time / CPU / first frame latency / RSS as one JSON line plus
    one EXECPLAN benchmark-template line.

    Application-side contract (wired up by the C++ animation pipeline in M4b):

        dsh-pet-ng.exe --bench-anim --clip <file.webp> --seconds <N> --pets <N> --json

    and it prints exactly one JSON object on stdout, for example:

        {"status":"ok","clip":"...","seconds":30,"pets":1,"frames":1440,"fps":24.0,
         "worstFrameMs":18.2,"firstFrameMs":31}

    CPU time and memory are measured from the outside with Win32 process counters, so the
    application only has to report frame timing. Nothing here invents numbers: if the benchmark
    entry point is missing, the script prints "not-implemented: ..." and exits with code 2.

.PARAMETER Exe
    Executable to measure; a path relative to the current directory, or a command on PATH.

.PARAMETER Clip
    Animation file to play, normally assets/webp/<name>.webp.

.PARAMETER Seconds
    Measurement duration after the first presented frame (default 30).

.PARAMETER Pets
    Number of simultaneously visible pets (default 1; acceptance also checks 4).

.PARAMETER TimeoutSec
    Hard wall-clock limit for the whole run (default: Seconds + 120).

.PARAMETER OutJson
    Optional path; when set the single-line JSON is also written there (UTF-8, no BOM).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts/bench-anim.ps1 -Exe build/windows-x64/dsh-pet-ng.exe -Clip "assets/webp/鲸娘-待机眨眼.webp" -Seconds 30

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts/bench-anim.ps1 -Exe build/windows-x64/dsh-pet-ng.exe -Clip "assets/webp/鲸娘-待机眨眼.webp" -Pets 4
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Clip,
    [ValidateRange(1, 3600)][int]$Seconds = 30,
    [ValidateRange(1, 16)][int]$Pets = 1,
    [ValidateRange(0, 7200)][int]$TimeoutSec = 0,
    [string]$OutJson = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ScratchDir = Join-Path $RepoRoot ".scratch\bench-anim"
$null = New-Item -ItemType Directory -Force -Path $ScratchDir

function Exit-NotImplemented([string]$Reason) {
    Write-Host ("not-implemented: " + $Reason)
    exit 2
}

function Exit-Failure([string]$Reason) {
    Write-Host ("failed: " + $Reason)
    exit 1
}

function Resolve-FullPath([string]$PathLike, [string]$Base) {
    if ([System.IO.Path]::IsPathRooted($PathLike)) { return [System.IO.Path]::GetFullPath($PathLike) }
    return [System.IO.Path]::GetFullPath((Join-Path $Base $PathLike))
}

# ---------------------------------------------------------------- resolve inputs
if ($Exe -match "[\\/]") {
    $ExePath = Resolve-FullPath $Exe (Get-Location).Path
    if (-not (Test-Path -LiteralPath $ExePath)) {
        Exit-NotImplemented ("benchmark target does not exist yet: " + $ExePath)
    }
} else {
    $cmd = Get-Command $Exe -ErrorAction SilentlyContinue
    if ($null -eq $cmd) { Exit-NotImplemented ("benchmark target is not on PATH: " + $Exe) }
    $ExePath = $cmd.Source
}

$ClipPath = Resolve-FullPath $Clip (Get-Location).Path
if (-not (Test-Path -LiteralPath $ClipPath)) { Exit-Failure ("clip not found: " + $ClipPath) }
if ((Get-Item -LiteralPath $ClipPath).Length -le 0) { Exit-Failure ("clip is empty: " + $ClipPath) }

if ($TimeoutSec -le 0) { $TimeoutSec = $Seconds + 120 }
$Cores = [Environment]::ProcessorCount
$StdOut = Join-Path $ScratchDir "bench.stdout.txt"
$StdErr = Join-Path $ScratchDir "bench.stderr.txt"
Remove-Item -LiteralPath $StdOut, $StdErr -Force -ErrorAction SilentlyContinue

$benchArgs = @(
    "--bench-anim",
    "--clip", $ClipPath,
    "--seconds", [string]$Seconds,
    "--pets", [string]$Pets,
    "--json"
)

# ---------------------------------------------------------------- run + sample
$proc = $null
try {
    $proc = Start-Process -FilePath $ExePath -ArgumentList $benchArgs -PassThru -NoNewWindow -RedirectStandardOutput $StdOut -RedirectStandardError $StdErr
} catch {
    Exit-Failure ("could not start " + $ExePath + ": " + $_.Exception.Message)
}

$wall = [System.Diagnostics.Stopwatch]::StartNew()
$cpuStartMs = 0.0
$cpuEndMs = 0.0
$peakWorkingSet = [int64]0
$peakPrivate = [int64]0
try { $proc.Refresh(); $cpuStartMs = $proc.TotalProcessorTime.TotalMilliseconds } catch { }

$timedOut = $false
while (-not $proc.HasExited) {
    try {
        $proc.Refresh()
        if ($proc.WorkingSet64 -gt $peakWorkingSet) { $peakWorkingSet = $proc.WorkingSet64 }
        $private = [int64]$proc.PrivateMemorySize64
        if ($private -gt $peakPrivate) { $peakPrivate = $private }
    } catch { }
    if ($wall.Elapsed.TotalSeconds -ge $TimeoutSec) { $timedOut = $true; break }
    Start-Sleep -Milliseconds 200
}
$wall.Stop()

try { $proc.Refresh(); $cpuEndMs = $proc.TotalProcessorTime.TotalMilliseconds } catch { $cpuEndMs = $cpuStartMs }
if ($timedOut) {
    try { $proc.Kill() } catch { }
    Exit-Failure ("benchmark run exceeded " + $TimeoutSec + "s and was killed")
}
try { $proc.WaitForExit() } catch { }

# ---------------------------------------------------------------- parse application output
$rawOut = ""
if (Test-Path -LiteralPath $StdOut) { $rawOut = Get-Content -LiteralPath $StdOut -Raw -Encoding UTF8 }
$rawErr = ""
if (Test-Path -LiteralPath $StdErr) { $rawErr = Get-Content -LiteralPath $StdErr -Raw -Encoding UTF8 }
if ($null -eq $rawOut) { $rawOut = "" }
if ($null -eq $rawErr) { $rawErr = "" }

if ($rawOut -match "not-implemented") {
    Exit-NotImplemented "the application reported that --bench-anim is not wired up yet"
}

$bench = $null
foreach ($line in ($rawOut -split "\r?\n")) {
    $trimmed = $line.Trim()
    if ($trimmed.StartsWith("{") -and $trimmed.EndsWith("}")) {
        try { $bench = $trimmed | ConvertFrom-Json } catch { $bench = $null }
        if ($null -ne $bench) { break }
    }
}

$exitCode = $proc.ExitCode
if ($null -eq $bench) {
    if ($exitCode -eq 2) { Exit-NotImplemented "the application exited 2 without benchmark JSON" }
    Exit-NotImplemented ("no --bench-anim JSON on stdout (exit code " + $exitCode + "); stderr: " + (($rawErr -replace "\s+", " ").Trim()))
}

$names = $bench.PSObject.Properties.Name
foreach ($key in @("fps", "worstFrameMs", "firstFrameMs")) {
    if (-not ($names -contains $key)) {
        Exit-NotImplemented ("benchmark JSON is missing field " + $key)
    }
}

# ---------------------------------------------------------------- derive metrics
$runSeconds = [math]::Max($wall.Elapsed.TotalSeconds, 0.001)
$cpuMs = [math]::Max($cpuEndMs - $cpuStartMs, 0.0)
$cpuPct = [math]::Round(($cpuMs / ($runSeconds * 1000.0 * $Cores)) * 100.0, 2)
$rssMiB = [math]::Round($peakWorkingSet / 1MB, 1)
$privateMiB = [math]::Round($peakPrivate / 1MB, 1)
$framesValue = $null
if ($names -contains "frames") { $framesValue = [int]$bench.frames }

$clipName = [System.IO.Path]::GetFileNameWithoutExtension($ClipPath)
$date = (Get-Date).ToString("yyyy-MM-dd")
$result = [ordered]@{
    status         = "ok"
    date           = $date
    clip           = $clipName
    clip_path      = $ClipPath
    exe            = $ExePath
    pets           = $Pets
    seconds        = $Seconds
    frames         = $framesValue
    fps            = [double]$bench.fps
    worst_frame_ms = [double]$bench.worstFrameMs
    first_frame_ms = [double]$bench.firstFrameMs
    cpu_pct        = $cpuPct
    rss_mib        = $rssMiB
    private_mib    = $privateMiB
    wall_seconds   = [math]::Round($runSeconds, 2)
    cores          = $Cores
}

$json = $result | ConvertTo-Json -Compress -Depth 4
Write-Host $json

$template = "date={0} clip={1} fps={2} worst_frame_ms={3} cpu_pct={4} first_frame_ms={5} rss_mib={6} pets={7}" -f $date, $clipName, $result["fps"], $result["worst_frame_ms"], $cpuPct, $result["first_frame_ms"], $rssMiB, $Pets
Write-Host $template

if ($OutJson -ne "") {
    $outPath = Resolve-FullPath $OutJson (Get-Location).Path
    $outDir = Split-Path -Parent $outPath
    if ($outDir -and -not (Test-Path -LiteralPath $outDir)) { $null = New-Item -ItemType Directory -Force -Path $outDir }
    [System.IO.File]::WriteAllText($outPath, $json + [Environment]::NewLine, (New-Object System.Text.UTF8Encoding($false)))
}

exit 0
