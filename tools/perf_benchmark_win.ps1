<#
.SYNOPSIS
    Automated Windows Vulkan/GPU benchmark harness for GigaHrush 2 (PS 5.1).

.DESCRIPTION
    Runs the 5 canonical scenes from performance.md (lines 358-375):
      floor 6: a1, a2, a3 (street view), down (look 0 -1.5), up (look 0 1.5)
    Optionally runs extra floors (e.g. -ExtraFloors 0,4,7) and/or interleaved
    A/B comparisons (-CompareExePath) across N rounds (default 3) per the
    anti-noise protocol in performance.md.

    Parses exact engine stderr lines:
      [report] GPU: ...
      [render] swapchain ...
      [gpu-shot] raster ... / [gpu-shot] frame ... (and any other GPU pass)
      [cpu-shot] wall frame median ...
    Captures live NVIDIA GPU telemetry via nvidia-smi (clocks, watts, temp,
    power/clock limit) before and after runs, and prints a ready-to-paste
    Markdown report comparing the measured GPU against Apple M2 Pro reference
    numbers from performance.md and iGPU target budgets.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\perf_benchmark_win.ps1 -DryRun

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\perf_benchmark_win.ps1 -ExtraFloors 0,4,7
#>
[CmdletBinding()]
param(
    [string]$ExePath = "build-win\gigahrush2.exe",
    [string]$CompareExePath = "",
    [int]$Frames = 200,
    [string[]]$ExtraFloors = @(),
    [int]$InterleaveRuns = 3,
    [string]$OutDir = "Temp\perf_bench_win",
    [string]$MarkdownOut = "",
    [switch]$DryRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# Reference Apple M2 Pro (19-core GPU, MoltenVK, 1280x720) medians from performance.md:291,379
$M2ProRef = @{
    "a1"   = "41.0-53.0"
    "a2"   = "41.0-53.0"
    "a3"   = "41.0-53.0"
    "down" = "14.0"
    "up"   = "33.0"
    "f4"   = "13.8"
    "f5"   = "7.4"
}

function Get-NvidiaSmiSnapshot {
    $smi = Get-Command "nvidia-smi" -ErrorAction SilentlyContinue
    if ($null -eq $smi) {
        return [PSCustomObject]@{
            Available     = $false
            Name          = "N/A (nvidia-smi not found)"
            ClockCurMHz   = "N/A"
            ClockMaxMHz   = "N/A"
            PowerDrawW    = "N/A"
            PowerLimitW   = "N/A"
            TempC         = "N/A"
            PState        = "N/A"
            ThrottleFlags = "N/A"
        }
    }

    # Try modern clocks_event_reasons.active first, then legacy clocks_throttle_reasons.active
    $queries = @(
        "name,clocks.current.graphics,clocks.max.graphics,power.draw,power.limit,temperature.gpu,pstate,clocks_event_reasons.active",
        "name,clocks.current.graphics,clocks.max.graphics,power.draw,power.limit,temperature.gpu,pstate,clocks_throttle_reasons.active",
        "name,clocks.current.graphics,clocks.max.graphics,power.draw,power.limit,temperature.gpu,pstate"
    )

    foreach ($q in $queries) {
        $raw = & $smi.Source "--query-gpu=$q" "--format=csv,noheader,nounits" 2>$null
        if ($LASTEXITCODE -eq 0 -and $raw) {
            $firstLine = ($raw | Select-Object -First 1).ToString().Trim()
            if ($firstLine -and ($firstLine -notmatch "Not Supported|Invalid")) {
                $parts = $firstLine -split "," | ForEach-Object { $_.Trim() }
                $throttle = if ($parts.Count -ge 8) { $parts[7] } else { "N/A" }
                return [PSCustomObject]@{
                    Available     = $true
                    Name          = $parts[0]
                    ClockCurMHz   = $parts[1]
                    ClockMaxMHz   = $parts[2]
                    PowerDrawW    = $parts[3]
                    PowerLimitW   = $parts[4]
                    TempC         = $parts[5]
                    PState        = $parts[6]
                    ThrottleFlags = $throttle
                }
            }
        }
    }

    return [PSCustomObject]@{
        Available     = $false
        Name          = "nvidia-smi query failed"
        ClockCurMHz   = "N/A"
        ClockMaxMHz   = "N/A"
        PowerDrawW    = "N/A"
        PowerLimitW   = "N/A"
        TempC         = "N/A"
        PState        = "N/A"
        ThrottleFlags = "N/A"
    }
}

function Parse-BenchmarkLog {
    param(
        [string[]]$Lines
    )

    $gpuReport = ""
    $swapchain = ""
    $rasterMs = $null
    $rasterPeakMs = $null
    $frameMs = $null
    $framePeakMs = $null
    $frameDrop = $null
    $cpuMedMs = $null
    $cpuP90Ms = $null
    $cpuPeakMs = $null
    $passes = @{}

    foreach ($line in $Lines) {
        if ($line -match '^\[report\] GPU:\s*(.+)$') {
            $gpuReport = $Matches[1].Trim()
        }
        elseif ($line -match '^\[render\] swapchain\s+(.+)$') {
            $swapchain = $Matches[1].Trim()
        }
        elseif ($line -match '^\[gpu-shot\]\s+frame\s+([0-9.]+)\s+ms\s+peak\s+([0-9.]+)\s+drop\s+([0-9]+)') {
            $frameMs = [double]$Matches[1]
            $framePeakMs = [double]$Matches[2]
            $frameDrop = [int]$Matches[3]
        }
        elseif ($line -match '^\[gpu-shot\]\s+([A-Za-z0-9_\-]+)\s+([0-9.]+)\s+ms\s+peak\s+([0-9.]+)') {
            $passName = $Matches[1]
            $pMed = [double]$Matches[2]
            $pPeak = [double]$Matches[3]
            $passes[$passName] = [PSCustomObject]@{ MedianMs = $pMed; PeakMs = $pPeak }
            if ($passName -eq "raster") {
                $rasterMs = $pMed
                $rasterPeakMs = $pPeak
            }
        }
        elseif ($line -match '^\[cpu-shot\] wall frame median\s+([0-9.]+)\s+ms\s+p90\s+([0-9.]+)\s+peak\s+([0-9.]+)') {
            $cpuMedMs = [double]$Matches[1]
            $cpuP90Ms = [double]$Matches[2]
            $cpuPeakMs = [double]$Matches[3]
        }
    }

    return [PSCustomObject]@{
        GpuReport    = $gpuReport
        Swapchain    = $swapchain
        RasterMs     = $rasterMs
        RasterPeakMs = $rasterPeakMs
        FrameMs      = $frameMs
        FramePeakMs  = $framePeakMs
        FrameDrop    = $frameDrop
        CpuMedianMs  = $cpuMedMs
        CpuP90Ms     = $cpuP90Ms
        CpuPeakMs    = $cpuPeakMs
        Passes       = $passes
    }
}

function Build-SceneList {
    param(
        [int]$FrameCount,
        [int[]]$MoreFloors,
        [int]$Rounds
    )

    $list = New-Object System.Collections.Generic.List[object]

    # Exact 5 canonical runs from performance.md:370-375
    $canonical = @(
        @{ Id = "a1";   Floor = 6; Exec = "";             Png = "a1.png";   Desc = "floor 6 street (run 1)" },
        @{ Id = "a2";   Floor = 6; Exec = "";             Png = "a2.png";   Desc = "floor 6 street (run 2)" },
        @{ Id = "a3";   Floor = 6; Exec = "";             Png = "a3.png";   Desc = "floor 6 street (run 3)" },
        @{ Id = "down"; Floor = 6; Exec = "look 0 -1.5";  Png = "down.png"; Desc = "floor 6 look down" },
        @{ Id = "up";   Floor = 6; Exec = "look 0 1.5";   Png = "up.png";   Desc = "floor 6 look up" }
    )
    foreach ($c in $canonical) {
        $list.Add([PSCustomObject]$c)
    }

    foreach ($fl in $MoreFloors) {
        for ($r = 1; $r -le $Rounds; $r++) {
            $list.Add([PSCustomObject]@{
                Id    = "f${fl}_r${r}"
                Floor = $fl
                Exec  = ""
                Png   = "f${fl}_r${r}.png"
                Desc  = "floor $fl default (run $r/$Rounds)"
            })
        }
    }

    return $list
}

function Format-ExeArgs {
    param(
        [object]$Scene,
        [int]$FrameCount,
        [string]$ShotDir,
        [string]$LabelPrefix
    )

    $pngName = if ($LabelPrefix) { "${LabelPrefix}_$($Scene.Png)" } else { $Scene.Png }
    $shotPath = Join-Path $ShotDir $pngName
    $argList = New-Object System.Collections.Generic.List[string]
    $argList.Add("--shot")
    $argList.Add($shotPath)
    $argList.Add("--frames")
    $argList.Add($FrameCount.ToString())
    $argList.Add("--floor")
    $argList.Add($Scene.Floor.ToString())
    $argList.Add("--no-hud")
    $argList.Add("--no-sound")
    if ($Scene.Exec) {
        $argList.Add("--exec")
        $argList.Add($Scene.Exec)
    }
    return $argList.ToArray()
}

function Invoke-SingleRun {
    param(
        [string]$Binary,
        [string[]]$ArgList,
        [string]$LogPath
    )

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = (Resolve-Path $Binary).Path
    # Proper Windows argument quoting
    $quoted = foreach ($a in $ArgList) {
        if ($a -match '\s|"') { '"' + ($a -replace '"', '\"') + '"' } else { $a }
    }
    $psi.Arguments = $quoted -join " "
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.WorkingDirectory = (Get-Location).Path

    $proc = New-Object System.Diagnostics.Process
    $proc.StartInfo = $psi
    [void]$proc.Start()
    $stderrText = $proc.StandardError.ReadToEnd()
    $stdoutText = $proc.StandardOutput.ReadToEnd()
    $proc.WaitForExit()

    $combined = ($stderrText + "`n" + $stdoutText) -split "`r?`n"
    [System.IO.File]::WriteAllLines($LogPath, $combined, (New-Object System.Text.UTF8Encoding($false)))

    $parsed = Parse-BenchmarkLog -Lines $combined
    return [PSCustomObject]@{
        ExitCode = $proc.ExitCode
        Parsed   = $parsed
        LogPath  = $LogPath
    }
}

function Format-Ms {
    param($Val)
    if ($null -eq $Val) { return "-" }
    return ("{0:F2}" -f [double]$Val)
}

function Get-M2RefForScene {
    param([object]$Scene)
    if ($M2ProRef.ContainsKey($Scene.Id)) {
        return $M2ProRef[$Scene.Id]
    }
    $fkey = "f$($Scene.Floor)"
    if ($M2ProRef.ContainsKey($fkey)) {
        return $M2ProRef[$fkey]
    }
    return "-"
}

function Parse-FloorList {
    param([string[]]$RawFloors)
    $parsed = New-Object System.Collections.Generic.List[int]
    foreach ($item in $RawFloors) {
        if ([string]::IsNullOrWhiteSpace($item)) { continue }
        foreach ($tok in ($item -split '[,;\s]+')) {
            $t = $tok.Trim()
            if ($t.Length -gt 0) {
                $parsed.Add([int]::Parse($t, [System.Globalization.CultureInfo]::InvariantCulture))
            }
        }
    }
    return ,$parsed.ToArray()
}

# ---- Main execution ---------------------------------------------------------
$repoRoot = (Get-Location).Path
$gitHead = "unknown"
$gitCmd = Get-Command "git" -ErrorAction SilentlyContinue
if ($null -ne $gitCmd) {
    $rev = & $gitCmd.Source rev-parse --short HEAD 2>$null
    if ($LASTEXITCODE -eq 0 -and $rev) {
        $gitHead = $rev.Trim()
    }
}

$smiBefore = Get-NvidiaSmiSnapshot
$parsedExtraFloors = Parse-FloorList -RawFloors $ExtraFloors
$scenes = Build-SceneList -FrameCount $Frames -MoreFloors $parsedExtraFloors -Rounds $InterleaveRuns
$abMode = [bool]($CompareExePath -and $CompareExePath.Trim().Length -gt 0)

Write-Host "[perf-bench] commit=$gitHead  frames=$Frames  scenes=$($scenes.Count)  ab=$abMode  dryRun=$DryRun"
Write-Host ("[perf-bench] GPU(before): {0} | clk {1}/{2} MHz | pwr {3}/{4} W | temp {5} C | {6} | limit {7}" -f `
    $smiBefore.Name, $smiBefore.ClockCurMHz, $smiBefore.ClockMaxMHz, `
    $smiBefore.PowerDrawW, $smiBefore.PowerLimitW, $smiBefore.TempC, `
    $smiBefore.PState, $smiBefore.ThrottleFlags)

if ($DryRun) {
    Write-Host "[perf-bench] DRY RUN: printing planned command matrix"
    $idx = 0
    foreach ($sc in $scenes) {
        $idx++
        if ($abMode) {
            $argsA = Format-ExeArgs -Scene $sc -FrameCount $Frames -ShotDir $OutDir -LabelPrefix "A"
            $argsB = Format-ExeArgs -Scene $sc -FrameCount $Frames -ShotDir $OutDir -LabelPrefix "B"
            Write-Host ("  [{0}A] {1} {2}" -f $idx, $ExePath, ($argsA -join " "))
            Write-Host ("  [{0}B] {1} {2}" -f $idx, $CompareExePath, ($argsB -join " "))
        }
        else {
            $argsA = Format-ExeArgs -Scene $sc -FrameCount $Frames -ShotDir $OutDir -LabelPrefix ""
            Write-Host ("  [{0}] {1} {2}" -f $idx, $ExePath, ($argsA -join " "))
        }
    }

    # Parser self-test against exact stderr format emitted by vk_device.cpp, vk_swapchain.cpp, app_render_frame.cpp
    $sampleLog = @(
        "[report] GPU: NVIDIA GeForce RTX 3060 Laptop GPU | discrete | api 1.3.280 | driver raw 560.94",
        "[render] swapchain 1280x720 (0.9 Mpx, FIFO, 3 imgs)",
        "[gpu-shot] lightgrid     0.180 ms  peak    0.310",
        "[gpu-shot] medium        0.420 ms  peak    0.690",
        "[gpu-shot] raster        6.840 ms  peak    7.910",
        "[gpu-shot] post          0.350 ms  peak    0.510",
        "[gpu-shot] frame         7.920 ms  peak    9.110  drop 0",
        "[cpu-shot] wall frame median 8.150 ms  p90 9.040  peak 10.220 (over 199 frames, first frame 38.4 ms excluded)"
    )
    $testParsed = Parse-BenchmarkLog -Lines $sampleLog
    if ($null -eq $testParsed.RasterMs -or $null -eq $testParsed.FrameMs -or $null -eq $testParsed.CpuMedianMs) {
        throw "Parser self-test failed: missing raster/frame/cpu fields."
    }
    if (-not $testParsed.GpuReport -or -not $testParsed.Swapchain) {
        throw "Parser self-test failed: missing [report] GPU or [render] swapchain."
    }
    Write-Host ("[perf-bench] parser self-test OK: raster={0} ms, frame={1} ms, cpu={2} ms, swapchain='{3}'" -f `
        (Format-Ms $testParsed.RasterMs), (Format-Ms $testParsed.FrameMs), (Format-Ms $testParsed.CpuMedianMs), $testParsed.Swapchain)

    Write-Host ""
    Write-Host "### DryRun Markdown Template (RTX 3060 vs Apple M2 Pro vs iGPU Target)"
    Write-Host ""
    Write-Host "| Scene | Floor | Measured raster (ms) | Measured frame (ms) | CPU wall (ms) | Apple M2 Pro raster (ms) | iGPU 30fps budget (ms) |"
    Write-Host "|---|---:|---:|---:|---:|---:|---:|"
    foreach ($sc in $scenes) {
        $m2 = Get-M2RefForScene -Scene $sc
        Write-Host ('| `{0}` ({1}) | {2} | (run) | (run) | (run) | {3} | <= 33.3 (<= 16.6 @60) |' -f $sc.Id, $sc.Desc, $sc.Floor, $m2)
    }
    exit 0
}

# Real run path
if (-not (Test-Path $ExePath)) {
    throw "Executable not found: $ExePath (build Release first via tools\win\build.bat)"
}
if ($abMode -and (-not (Test-Path $CompareExePath))) {
    throw "Compare executable not found: $CompareExePath"
}

if (-not (Test-Path $OutDir)) {
    [void](New-Item -ItemType Directory -Force -Path $OutDir)
}

$rows = New-Object System.Collections.Generic.List[object]
$gpuReportLine = ""
$swapchainLine = ""

foreach ($sc in $scenes) {
    $variants = if ($abMode) {
        @(
            @{ Tag = "A"; Bin = $ExePath },
            @{ Tag = "B"; Bin = $CompareExePath }
        )
    }
    else {
        @(
            @{ Tag = "A"; Bin = $ExePath }
        )
    }

    foreach ($v in $variants) {
        $prefix = if ($abMode) { $v.Tag } else { "" }
        $argList = Format-ExeArgs -Scene $sc -FrameCount $Frames -ShotDir $OutDir -LabelPrefix $prefix
        $logName = if ($abMode) { "$($v.Tag)_$($sc.Id).log" } else { "$($sc.Id).log" }
        $logPath = Join-Path $OutDir $logName
        Write-Host ("[perf-bench] running {0} [{1}] floor={2} ..." -f $sc.Id, $v.Tag, $sc.Floor)
        $res = Invoke-SingleRun -Binary $v.Bin -ArgList $argList -LogPath $logPath
        if ($res.ExitCode -ne 0) {
            Write-Warning ("Run {0} [{1}] exited with code {2}; see {3}" -f $sc.Id, $v.Tag, $res.ExitCode, $logPath)
        }
        if ($res.Parsed.GpuReport -and (-not $gpuReportLine)) { $gpuReportLine = $res.Parsed.GpuReport }
        if ($res.Parsed.Swapchain -and (-not $swapchainLine)) { $swapchainLine = $res.Parsed.Swapchain }
        $rows.Add([PSCustomObject]@{
            Variant   = $v.Tag
            Scene     = $sc
            ExitCode  = $res.ExitCode
            Parsed    = $res.Parsed
            M2Ref     = (Get-M2RefForScene -Scene $sc)
        })
    }
}

$smiAfter = Get-NvidiaSmiSnapshot

$md = New-Object System.Collections.Generic.List[string]
$md.Add(('### Benchmark Windows GPU (`{0}`, {1} frames, --no-hud --no-sound)' -f $gitHead, $Frames))
$md.Add("")
$md.Add(('- **GPU (`[report] GPU`):** {0}' -f $gpuReportLine))
$md.Add(('- **Swapchain (`[render] swapchain`):** {0}' -f $swapchainLine))
$md.Add(('- **nvidia-smi (before -> after):** {0} | clock {1} -> {2} / {3} MHz | power {4} -> {5} / {6} W | temp {7} -> {8} C | limit `{9}` -> `{10}`' -f `
    $smiBefore.Name, $smiBefore.ClockCurMHz, $smiAfter.ClockCurMHz, $smiBefore.ClockMaxMHz, `
    $smiBefore.PowerDrawW, $smiAfter.PowerDrawW, $smiBefore.PowerLimitW, `
    $smiBefore.TempC, $smiAfter.TempC, $smiBefore.ThrottleFlags, $smiAfter.ThrottleFlags))
$md.Add("")

if ($abMode) {
    $md.Add("| Variant | Scene | Floor | raster (ms) | raster peak | frame (ms) | frame peak | drop | CPU wall med (ms) | M2 Pro raster (ms) |")
    $md.Add("|---|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    foreach ($r in $rows) {
        $p = $r.Parsed
        $dropVal = if ($null -ne $p.FrameDrop) { $p.FrameDrop } else { "-" }
        $md.Add(('| {0} | `{1}` | {2} | {3} | {4} | {5} | {6} | {7} | {8} | {9} |' -f `
            $r.Variant, $r.Scene.Id, $r.Scene.Floor, `
            (Format-Ms $p.RasterMs), (Format-Ms $p.RasterPeakMs), `
            (Format-Ms $p.FrameMs), (Format-Ms $p.FramePeakMs), `
            $dropVal, (Format-Ms $p.CpuMedianMs), $r.M2Ref))
    }
}
else {
    $md.Add("| Scene | Floor | raster (ms) | raster peak | frame (ms) | frame peak | drop | CPU wall med (ms) | M2 Pro raster (ms) | Speedup vs M2 (47 ms ref) |")
    $md.Add("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
    foreach ($r in $rows) {
        $p = $r.Parsed
        $dropVal = if ($null -ne $p.FrameDrop) { $p.FrameDrop } else { "-" }
        $speedup = "-"
        if ($null -ne $p.RasterMs -and $p.RasterMs -gt 0.0) {
            if ($r.Scene.Id -in @("a1", "a2", "a3")) {
                $speedup = ("{0:F2}x" -f (47.0 / $p.RasterMs))
            }
            elseif ($r.Scene.Id -eq "down") {
                $speedup = ("{0:F2}x" -f (14.0 / $p.RasterMs))
            }
            elseif ($r.Scene.Id -eq "up") {
                $speedup = ("{0:F2}x" -f (33.0 / $p.RasterMs))
            }
        }
        $md.Add(('| `{0}` ({1}) | {2} | {3} | {4} | {5} | {6} | {7} | {8} | {9} | {10} |' -f `
            $r.Scene.Id, $r.Scene.Desc, $r.Scene.Floor, `
            (Format-Ms $p.RasterMs), (Format-Ms $p.RasterPeakMs), `
            (Format-Ms $p.FrameMs), (Format-Ms $p.FramePeakMs), `
            $dropVal, (Format-Ms $p.CpuMedianMs), $r.M2Ref, $speedup))
    }
}

$reportText = $md -join "`r`n"
Write-Host ""
Write-Host $reportText

if ($MarkdownOut) {
    $outParent = Split-Path -Parent $MarkdownOut
    if ($outParent -and (-not (Test-Path $outParent))) {
        [void](New-Item -ItemType Directory -Force -Path $outParent)
    }
    [System.IO.File]::WriteAllText($MarkdownOut, $reportText + "`r`n", (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "[perf-bench] saved Markdown report to $MarkdownOut"
}
