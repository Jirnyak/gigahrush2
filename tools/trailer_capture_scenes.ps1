#Requires -Version 5.1
<#
.SYNOPSIS
    Reproducible 14-scene Steam trailer preview & live-capture launcher for GigaHrush 2.
.DESCRIPTION
    Uses ONLY verified CLI flags (src/app/app_cli.cpp) and console commands (src/app/console.cpp).
    - Mode Preview (default): captures deterministic 1280x720 PNG preview frames via --shot + stderr logs
      and prints a summary table (PNG bytes, duration, log warnings/errors, exit code).
    - Mode Live: launches interactive session without --shot (--sound --window-front) for 1920x1080@60
      OBS video capture and prints the exact console paste line if needed.
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\trailer_capture_scenes.ps1 -DryRun
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\trailer_capture_scenes.ps1 -Scenes 1,7,11,13
#>

[CmdletBinding()]
param(
    [string]$ExePath = (Join-Path (Split-Path -Parent $PSScriptRoot) "build-win\gigahrush2.exe"),
    [string]$OutDir = (Join-Path (Split-Path -Parent $PSScriptRoot) "Temp\trailer_previews"),
    [object[]]$Scenes = @(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14),
    [ValidateSet("Preview", "Live")]
    [string]$Mode = "Preview",
    [switch]$DryRun,
    [switch]$IncludeCrt,
    [switch]$SoundInPreview,
    [switch]$WindowFront
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$SceneTable = @(
    [PSCustomObject]@{
        Id     = 1
        Act    = "Act 1 (0:00-0:07)"
        Slug   = "hub_zero"
        Title  = "Hub 0 concrete avenue & pipes"
        Floor  = 0
        Seed   = 1337
        Pos    = @("33.0", "42.0", "7.0")
        Yaw    = "1.57"
        Pitch  = "0.08"
        Frames = 80
        Step   = 4
        Exec   = "god; wait 120"
    },
    [PSCustomObject]@{
        Id     = 2
        Act    = "Act 1 (0:07-0:13)"
        Slug   = "padic_corridor"
        Title  = "Padic corridor & stairwell shaft"
        Floor  = 4
        Seed   = 1337
        Pos    = @("49.0", "34.0", "13.0")
        Yaw    = "0.00"
        Pitch  = "0.04"
        Frames = 80
        Step   = 4
        Exec   = "god; wait 120"
    },
    [PSCustomObject]@{
        Id     = 3
        Act    = "Act 1 (0:13-0:20)"
        Slug   = "khrushi_night"
        Title  = "Khrushi night street & DDA shadows"
        Floor  = 6
        Seed   = 1337
        Pos    = @("95.0", "42.0", "7.0")
        Yaw    = "1.35"
        Pitch  = "0.12"
        Frames = 90
        Step   = 4
        Exec   = "god; wait 150"
    },
    [PSCustomObject]@{
        Id     = 4
        Act    = "Act 2 (0:20-0:29)"
        Slug   = "bazaar_crowd"
        Title  = "Bazaar tier-1 gallery over market pit"
        Floor  = 14
        Seed   = 1337
        Pos    = @("73.0", "73.0", "17.0")
        Yaw    = "0.78"
        Pitch  = "-0.22"
        Frames = 100
        Step   = 4
        Exec   = "god; put factions:citizens ahead 2; put factions:liquidators ahead; wait 160"
    },
    [PSCustomObject]@{
        Id     = 5
        Act    = "Act 2 (0:29-0:37)"
        Slug   = "cantina_life"
        Title  = "Cantina main hall & residents"
        Floor  = 19
        Seed   = 1337
        Pos    = @("81.0", "43.0", "7.0")
        Yaw    = "1.57"
        Pitch  = "-0.05"
        Frames = 100
        Step   = 4
        Exec   = "god; put factions:citizens ahead 2; wait 160"
    },
    [PSCustomObject]@{
        Id     = 6
        Act    = "Act 2 (0:37-0:45)"
        Slug   = "lift_cabin"
        Title  = "Soviet lift cabin & doors (Hub 0)"
        Floor  = 0
        Seed   = 1337
        Pos    = @("33.0", "39.0", "7.0")
        Yaw    = "-1.57"
        Pitch  = "0.00"
        Frames = 80
        Step   = 4
        Exec   = "god; wait 120"
    },
    [PSCustomObject]@{
        Id     = 7
        Act    = "Act 3 (0:45-0:54)"
        Slug   = "boiler_blast"
        Title  = "Boiler gas cylinder blast, carve & fire"
        Floor  = 7
        Seed   = 1337
        Pos    = @("67.0", "97.0", "7.0")
        Yaw    = "0.00"
        Pitch  = "-0.14"
        Frames = 120
        Step   = 4
        Exec   = "god; put props:gas_cylinder ahead; put props:fuel_barrel ahead; put items:grenade self 3; wait 20; grenade; wait 390; put materials:fire ahead 356; put materials:smoke ahead 904; wait 25"
    },
    [PSCustomObject]@{
        Id     = 8
        Act    = "Act 3 (0:54-1:02)"
        Slug   = "infirmary_shatter"
        Title  = "Infirmary glass shatter & lamp shadows"
        Floor  = 12
        Seed   = 1337
        Pos    = @("63.0", "89.0", "7.0")
        Yaw    = "0.00"
        Pitch  = "0.00"
        Frames = 90
        Step   = 4
        Exec   = "god; put items:ak47 self; put items:ammo_762 self 60; equip ak47 lmb; put props:glass_bottle ahead; wait 40; carve 7000; wait 80"
    },
    [PSCustomObject]@{
        Id     = 9
        Act    = "Act 3 (1:02-1:11)"
        Slug   = "khrushi_combat"
        Title  = "Khrushi firefight vs 3D-modeled mobs"
        Floor  = 6
        Seed   = 1337
        Pos    = @("33.0", "97.0", "7.0")
        Yaw    = "1.57"
        Pitch  = "0.00"
        Frames = 95
        Step   = 4
        Exec   = "god; put items:ak47 self; put items:ammo_762 self 90; equip ak47 lmb; put mobs:zombie ahead 2; put mobs:green_dog ahead 2; put mobs:eye ahead; put factions:liquidators ahead; wait 110"
    },
    [PSCustomObject]@{
        Id     = 10
        Act    = "Act 3 (1:11-1:20)"
        Slug   = "collector_acid"
        Title  = "Collector rotunda, water & glowing acid"
        Floor  = 3
        Seed   = 1337
        Pos    = @("97.0", "65.0", "7.0")
        Yaw    = "1.57"
        Pitch  = "-0.10"
        Frames = 100
        Step   = 4
        Exec   = "god; put materials:acid ahead 356; wait 140"
    },
    [PSCustomObject]@{
        Id     = 11
        Act    = "Act 4 (1:20-1:33)"
        Slug   = "samosbor_fog"
        Title  = "Padic Samosbor purple fog & panic (seed 5357)"
        Floor  = 4
        Seed   = 5357
        Pos    = @("33.0", "34.0", "13.0")
        Yaw    = "0.00"
        Pitch  = "0.00"
        Frames = 160
        Step   = 4
        Exec   = "god; put factions:citizens ahead 2; wait 40; put materials:samosbor_fog ahead 1563; wait 120"
    },
    [PSCustomObject]@{
        Id     = 12
        Act    = "Act 4 (1:33-1:45)"
        Slug   = "substation_horror"
        Title  = "Substation flashlight, betonnik & tvar in fog"
        Floor  = 13
        Seed   = 1337
        Pos    = @("41.0", "39.0", "7.0")
        Yaw    = "0.78"
        Pitch  = "0.05"
        Frames = 95
        Step   = 4
        Exec   = "god; put items:flashlight self; equip flashlight rmb; put mobs:betonnik ahead; put mobs:tvar ahead; put materials:samosbor_fog ahead 904; wait 80"
    },
    [PSCustomObject]@{
        Id     = 13
        Act    = "Act 5 (1:45-1:53)"
        Slug   = "vent_tower_scale"
        Title  = "Vent Tower 240m vertical shaft & turbines"
        Floor  = 17
        Seed   = 1337
        Pos    = @("105.0", "105.0", "55.0")
        Yaw    = "0.78"
        Pitch  = "-0.28"
        Frames = 90
        Step   = 4
        Exec   = "god; wait 120"
    },
    [PSCustomObject]@{
        Id     = 14
        Act    = "Act 5 (1:53-2:00)"
        Slug   = "reactor_finale"
        Title  = "Reactor bridge finale -> hermetic slam"
        Floor  = -2
        Seed   = 1337
        Pos    = @("73.0", "97.0", "29.0")
        Yaw    = "0.00"
        Pitch  = "-0.18"
        Frames = 90
        Step   = 4
        Exec   = "god; wait 120"
    }
)

$SceneIds = New-Object System.Collections.Generic.List[int]
foreach ($item in $Scenes) {
    $raw = [string]$item
    foreach ($tok in ($raw -split '[,;\s]+')) {
        $t = $tok.Trim()
        if (-not $t) { continue }
        if ($t -match '^(\d+)\.\.(\d+)$') {
            $lo = [int]$Matches[1]
            $hi = [int]$Matches[2]
            for ($n = $lo; $n -le $hi; $n++) { $SceneIds.Add($n) }
        } elseif ($t -match '^(\d+)-(\d+)$') {
            $lo = [int]$Matches[1]
            $hi = [int]$Matches[2]
            for ($n = $lo; $n -le $hi; $n++) { $SceneIds.Add($n) }
        } elseif ($t -match '^\d+$') {
            $SceneIds.Add([int]$t)
        } else {
            throw "Invalid scene token: '$t' (expected 1..14, e.g. 7,11 or 1..14)"
        }
    }
}

$Selected = @()
foreach ($id in $SceneIds) {
    $match = $SceneTable | Where-Object { $_.Id -eq $id }
    if ($null -eq $match) {
        throw "Unknown scene id: $id (valid range: 1..14)"
    }
    $Selected += $match
}

if (-not $DryRun) {
    if (-not (Test-Path -LiteralPath $ExePath)) {
        throw "Executable not found: $ExePath"
    }
    if (-not (Test-Path -LiteralPath $OutDir)) {
        New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
    }
}

$SaveRoot = Join-Path $OutDir "_save_isolated"
$Summary = New-Object System.Collections.Generic.List[object]

foreach ($sc in $Selected) {
    $tag = ("scene_{0:D2}_{1}" -f $sc.Id, $sc.Slug)
    $pngPath = Join-Path $OutDir ($tag + ".png")
    $logPath = Join-Path $OutDir ($tag + ".log")
    $saveDir = Join-Path $SaveRoot $tag

    $cliArgs = New-Object System.Collections.Generic.List[string]
    $cliArgs.Add("--floor"); $cliArgs.Add([string]$sc.Floor)
    $cliArgs.Add("--seed");  $cliArgs.Add([string]$sc.Seed)
    $cliArgs.Add("--pos");   $cliArgs.Add($sc.Pos[0]); $cliArgs.Add($sc.Pos[1]); $cliArgs.Add($sc.Pos[2])
    $cliArgs.Add("--yaw");   $cliArgs.Add($sc.Yaw)
    $cliArgs.Add("--pitch"); $cliArgs.Add($sc.Pitch)
    $cliArgs.Add("--no-hud")
    if (-not $IncludeCrt) {
        $cliArgs.Add("--no-crt")
    }
    $cliArgs.Add("--save-dir"); $cliArgs.Add($saveDir)
    if ($sc.Exec) {
        $cliArgs.Add("--exec"); $cliArgs.Add($sc.Exec)
    }

    if ($Mode -eq "Preview") {
        $cliArgs.Add("--shot");   $cliArgs.Add($pngPath)
        $cliArgs.Add("--frames"); $cliArgs.Add([string]$sc.Frames)
        $cliArgs.Add("--step");   $cliArgs.Add([string]$sc.Step)
        if ($SoundInPreview) {
            $cliArgs.Add("--sound")
        } else {
            $cliArgs.Add("--no-sound")
        }
        if ($WindowFront) {
            $cliArgs.Add("--window-front")
        }
    } else {
        $cliArgs.Add("--sound")
        $cliArgs.Add("--window-front")
    }

    $printableArgs = ($cliArgs | ForEach-Object {
        if ($_ -match '\s') { '"' + $_ + '"' } else { $_ }
    }) -join " "

    if ($DryRun) {
        Write-Host ("[{0:D2}] {1} | {2}" -f $sc.Id, $sc.Act, $sc.Title)
        Write-Host ("     `"{0}`" {1}" -f $ExePath, $printableArgs)
        $Summary.Add([PSCustomObject]@{
            Scene    = ("{0:D2}" -f $sc.Id)
            Slug     = $sc.Slug
            Floor    = $sc.Floor
            Seed     = $sc.Seed
            Mode     = $Mode
            ExitCode = 0
            PngKB    = 0
            Sec      = 0.0
            Issues   = 0
            Status   = "DRY-RUN"
        })
        continue
    }

    if (-not (Test-Path -LiteralPath $saveDir)) {
        New-Item -ItemType Directory -Path $saveDir -Force | Out-Null
    }
    if ($Mode -eq "Preview" -and (Test-Path -LiteralPath $pngPath)) {
        Remove-Item -LiteralPath $pngPath -Force
    }

    Write-Host ("==> [{0:D2}/14] {1} ({2})..." -f $sc.Id, $sc.Title, $Mode)
    if ($Mode -eq "Live") {
        Write-Host ("    Console paste if needed: {0}" -f $sc.Exec)
    }

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $exitCode = 0
    try {
        & $ExePath @cliArgs 2> $logPath | Out-Null
        $exitCode = $LASTEXITCODE
    } catch {
        $exitCode = 1
        $_ | Out-File -FilePath $logPath -Append -Encoding utf8
    }
    $sw.Stop()

    $pngKB = 0
    if ($Mode -eq "Preview" -and (Test-Path -LiteralPath $pngPath)) {
        $pngKB = [math]::Round(((Get-Item -LiteralPath $pngPath).Length / 1KB), 1)
    }

    $issueCount = 0
    if (Test-Path -LiteralPath $logPath) {
        $hits = Select-String -LiteralPath $logPath -Pattern 'ERROR|FAILED|ERR >|\[rooms\] WARN' -AllMatches
        if ($null -ne $hits) {
            $issueCount = @($hits).Count
        }
    }

    $status = "OK"
    if ($exitCode -ne 0) {
        $status = "EXIT_FAIL"
    } elseif ($Mode -eq "Preview" -and $pngKB -le 0) {
        $status = "NO_PNG"
    } elseif ($issueCount -gt 0) {
        $status = "OK_WITH_WARN"
    }

    $Summary.Add([PSCustomObject]@{
        Scene    = ("{0:D2}" -f $sc.Id)
        Slug     = $sc.Slug
        Floor    = $sc.Floor
        Seed     = $sc.Seed
        Mode     = $Mode
        ExitCode = $exitCode
        PngKB    = $pngKB
        Sec      = [math]::Round($sw.Elapsed.TotalSeconds, 1)
        Issues   = $issueCount
        Status   = $status
    })
}

Write-Host ""
Write-Host "=== STEAM TRAILER CAPTURE SUMMARY ($Mode) ==="
$Summary | Format-Table -AutoSize

$failed = @($Summary | Where-Object { $_.Status -eq "EXIT_FAIL" -or $_.Status -eq "NO_PNG" })
if ($failed.Count -gt 0) {
    exit 1
}
exit 0
