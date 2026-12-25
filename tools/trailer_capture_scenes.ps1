#Requires -Version 5.1
<#
.SYNOPSIS
    Reproducible Steam trailer preview, 1080p60 live-capture, and clip verification launcher for GigaHrush 2.
.DESCRIPTION
    Uses ONLY verified CLI flags (src/app/app_cli.cpp) and console commands (src/app/console.cpp,
    src/app/console_put.cpp) on the current codebase:
    - Enforces repo root CWD (C:\gigahrush2) and verifies data\textures\*.ktx2 + gigahrush2.exe exist.
    - Removes fake --no-hud CLI flag; instead writes temporary gigahrush2.ui (crt 0, hud * 0, fullscreen 1
      in Live 1080p60 mode, render_scale 1.00, fps_cap 60) into EVERY config path the engine may read
      (isolated --save-dir prefDir + repo root + %APPDATA%\TenevikGames\gigahrush2), with guaranteed
      try/finally backup & restore even on Ctrl+C or error.
    - Never passes --pos on floors != 0 (uses arrival pose or console `goto cx cy cz` + `look yaw pitch`).
    - Eliminates all consecutive `put ... ahead` collisions by spacing spawns via explicit `look` yaw
      offsets / `wait` steps / distinct macro cells so no mob or prop fails with `no free place`.
    - Supports -Profile Trailer7 (7-scene 60-75s Steam cut) or Full14 (all 14 showcase scenes),
      -Mode Preview (deterministic --shot PNGs) or Live (1920x1080@60 fullscreen capture via OBS/ffmpeg),
      and -VerifyClips (runs scratch\trailer_w13\verify_clips.py on captured .mp4 clips).
.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\trailer_capture_scenes.ps1 -DryRun
.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\trailer_capture_scenes.ps1 -Profile Trailer7 -Mode Live
.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\trailer_capture_scenes.ps1 -VerifyClips -ClipsDir Temp\trailer_w13_clips
#>

[CmdletBinding()]
param(
    [string]$RepoRoot = "",
    [string]$ExePath = "",
    [string]$OutDir = "",
    [ValidateSet("Full14", "Trailer7")]
    [string]$Profile = "Full14",
    [object[]]$Scenes = @(),
    [ValidateSet("Preview", "Live")]
    [string]$Mode = "Preview",
    [switch]$DryRun,
    [switch]$IncludeCrt,
    [switch]$SoundInPreview,
    [switch]$WindowFront,
    [switch]$VerifyClips,
    [string]$ClipsDir = "",
    [int]$TargetWidth = 1920,
    [int]$TargetHeight = 1080,
    [int]$TargetFps = 60
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if (-not $RepoRoot) {
    $scriptDir = $PSScriptRoot
    if (-not $scriptDir) {
        $scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
    }
    $RepoRoot = Split-Path -Parent $scriptDir
}
$RepoRoot = (Resolve-Path -LiteralPath $RepoRoot).Path
if (-not $ExePath) {
    $ExePath = Join-Path $RepoRoot "build-win\gigahrush2.exe"
}
if (-not $OutDir) {
    $OutDir = Join-Path $RepoRoot "Temp\trailer_previews"
}
if (-not $ClipsDir) {
    $ClipsDir = Join-Path $RepoRoot "Temp\trailer_w13_clips"
}

$VerifyScript = Join-Path $RepoRoot "scratch\trailer_w13\verify_clips.py"

function Get-CleanUiConfigText {
    param(
        [bool]$UseFullscreen,
        [bool]$UseCrt,
        [int]$FpsCap
    )
    $crtVal = 0
    if ($UseCrt) { $crtVal = 1 }
    $fsVal = 0
    if ($UseFullscreen) { $fsVal = 1 }
    $lines = @(
        ("fullscreen {0}" -f $fsVal),
        ("crt {0}" -f $crtVal),
        "render_scale 1.00",
        ("fps_cap {0}" -f $FpsCap),
        "pause_on_focus_lost 0",
        "hud crosshair 0",
        "hud health 0",
        "hud needs 0",
        "hud psi 0",
        "hud hands 0",
        "hud time 0",
        "hud status 0",
        "hud interact 0",
        "hud alerts 0",
        "hud deed 0",
        "hud anchor 0"
    )
    return ($lines -join "`r`n") + "`r`n"
}

function Backup-AndWriteUiConfig {
    param(
        [string]$TargetFile,
        [string]$Content,
        [System.Collections.Generic.List[object]]$Registry
    )
    $parent = Split-Path -Parent $TargetFile
    if ($parent -and (-not (Test-Path -LiteralPath $parent))) {
        New-Item -ItemType Directory -Path $parent -Force | Out-Null
    }
    $existed = Test-Path -LiteralPath $TargetFile
    $backupPath = $null
    if ($existed) {
        $backupPath = "{0}.trailer_bak_{1}" -f $TargetFile, $PID
        Copy-Item -LiteralPath $TargetFile -Destination $backupPath -Force
    }
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($TargetFile, $Content, $utf8NoBom)
    $Registry.Add([PSCustomObject]@{
        Path       = $TargetFile
        Existed    = $existed
        BackupPath = $backupPath
    })
}

function Restore-UiConfigs {
    param(
        [System.Collections.Generic.List[object]]$Registry
    )
    for ($i = $Registry.Count - 1; $i -ge 0; $i--) {
        $entry = $Registry[$i]
        try {
            if ($entry.Existed -and $entry.BackupPath -and (Test-Path -LiteralPath $entry.BackupPath)) {
                Move-Item -LiteralPath $entry.BackupPath -Destination $entry.Path -Force
            } elseif (-not $entry.Existed) {
                if (Test-Path -LiteralPath $entry.Path) {
                    Remove-Item -LiteralPath $entry.Path -Force
                }
            }
        } catch {
            Write-Warning ("Failed to restore UI config '{0}': {1}" -f $entry.Path, $_.Exception.Message)
        }
    }
}

function Test-NoConsecutiveAhead {
    param(
        [string]$ExecLine
    )
    if (-not $ExecLine) { return $true }
    $cmds = @($ExecLine -split ';' | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' })
    $prevWasAhead = $false
    foreach ($c in $cmds) {
        $isPutAhead = ($c -match '^put\s+(props|containers|mobs|factions|items):\S+\s+ahead(\s|$)')
        if ($isPutAhead -and $prevWasAhead) {
            return $false
        }
        if ($isPutAhead) {
            $prevWasAhead = $true
        } elseif ($c -match '^(look|goto)\s+') {
            $prevWasAhead = $false
        }
    }
    return $true
}

# Verified CLI flags (src/app/app_cli.cpp):
#   --floor --seed --pos (floor 0 only!) --yaw --pitch --exec --save-dir
#   --shot --frames --step --no-crt --window-front --sound --no-sound
# Verified console commands (src/app/console.cpp, src/app/console_put.cpp):
#   god, noclip, wait <ticks>, goto <cx> <cy> <cz>, look <yaw> <pitch>,
#   put <props|containers|mobs|factions|materials|items>:<id> <ahead|self|cx cy cz> [count],
#   equip <item> <lmb|rmb>, grenade, carve <joules>, pos
#
# All non-floor-0 scenes omit --pos (uses arrival spawn or console `goto`/`look`),
# use bright verified seeds (1337; 5357 for early Samosbor on floor 4),
# and separate every `put ... ahead` with `look` yaw turns or explicit cells.
$SceneTable = @(
    [PSCustomObject]@{
        Id         = 1
        TrailerCut = 1
        Act        = "Hook (0:00-0:08)"
        Slug       = "boiler_blast"
        Title      = "Boiler gas cylinder blast, voxel collapse & fire (HOOK)"
        Floor      = 7
        Seed       = 1337
        Pos        = $null
        Yaw        = "0.00"
        Pitch      = "-0.12"
        Frames     = 120
        Step       = 4
        Exec       = "god; goto 33 48 3; look 0.00 -0.12; wait 15; put props:gas_cylinder ahead; look 0.48 -0.12; wait 4; put props:fuel_barrel ahead; look 0.24 -0.12; put items:grenade self 3; wait 20; grenade; wait 360; put materials:fire ahead 356; look 0.55 -0.08; put materials:smoke ahead 904; wait 25"
    },
    [PSCustomObject]@{
        Id         = 2
        TrailerCut = 2
        Act        = "Act 1 (0:08-0:18)"
        Slug       = "khrushi_courtyard"
        Title      = "Khrushi bright Soviet panel courtyard & living residents"
        Floor      = 6
        Seed       = 1337
        Pos        = $null
        Yaw        = "1.35"
        Pitch      = "0.10"
        Frames     = 90
        Step       = 4
        Exec       = "god; goto 48 21 3; look 1.35 0.10; wait 150"
    },
    [PSCustomObject]@{
        Id         = 3
        TrailerCut = 3
        Act        = "Act 1 (0:18-0:27)"
        Slug       = "cantina_life"
        Title      = "Cantina warm dining hall, residents & hermetic doors"
        Floor      = 19
        Seed       = 1337
        Pos        = $null
        Yaw        = "1.57"
        Pitch      = "-0.05"
        Frames     = 100
        Step       = 4
        Exec       = "god; goto 40 22 3; look 1.57 -0.05; wait 15; put factions:citizens ahead 2; look 2.15 -0.05; wait 145"
    },
    [PSCustomObject]@{
        Id         = 4
        TrailerCut = 4
        Act        = "Act 2 (0:27-0:36)"
        Slug       = "hydroponics_archive"
        Title      = "Hydroponics green glass gallery & coolant mist"
        Floor      = 9
        Seed       = 1337
        Pos        = $null
        Yaw        = "0.78"
        Pitch      = "-0.04"
        Frames     = 90
        Step       = 4
        Exec       = "god; look 0.78 -0.04; wait 140"
    },
    [PSCustomObject]@{
        Id         = 5
        TrailerCut = 5
        Act        = "Act 3 (0:36-0:46)"
        Slug       = "samosbor_fog"
        Title      = "Padic Samosbor siren, purple fog & panic (seed 5357)"
        Floor      = 4
        Seed       = 5357
        Pos        = $null
        Yaw        = "0.00"
        Pitch      = "0.00"
        Frames     = 160
        Step       = 4
        Exec       = "god; goto 16 17 6; look 0.00 0.00; wait 15; put factions:citizens ahead 2; look -0.55 0.00; wait 35; put materials:samosbor_fog ahead 1563; look 0.00 0.00; wait 110"
    },
    [PSCustomObject]@{
        Id         = 6
        TrailerCut = 6
        Act        = "Act 3 (0:46-0:57)"
        Slug       = "khrushi_combat"
        Title      = "Khrushi close-up monster encounter & AK-47 firefight"
        Floor      = 6
        Seed       = 1337
        Pos        = $null
        Yaw        = "1.57"
        Pitch      = "0.00"
        Frames     = 95
        Step       = 4
        Exec       = "god; goto 16 48 3; look 1.57 0.00; put items:ak47 self; put items:ammo_762 self 90; equip ak47 lmb; wait 10; put mobs:tvar ahead; look 2.10 0.00; wait 4; put mobs:zombie ahead 2; look 1.05 0.00; wait 4; put mobs:green_dog ahead 2; look 2.55 0.00; wait 4; put mobs:eye ahead; look 0.55 0.00; wait 4; put factions:liquidators ahead; look 1.57 0.00; wait 100"
    },
    [PSCustomObject]@{
        Id         = 7
        TrailerCut = 7
        Act        = "Act 4 (0:57-1:08)"
        Slug       = "hub_zero_collapse"
        Title      = "Hub 0 concrete collapse, lift cabin & title card"
        Floor      = 0
        Seed       = 1337
        Pos        = @("33.0", "42.0", "7.0")
        Yaw        = "1.57"
        Pitch      = "0.06"
        Frames     = 100
        Step       = 4
        Exec       = "god; wait 25; carve 9000; wait 95"
    },
    [PSCustomObject]@{
        Id         = 8
        TrailerCut = 0
        Act        = "Extra (B-roll)"
        Slug       = "archive_mainframe"
        Title      = "Archive computer hall & amber lamp rows"
        Floor      = 8
        Seed       = 1337
        Pos        = $null
        Yaw        = "0.00"
        Pitch      = "0.02"
        Frames     = 90
        Step       = 4
        Exec       = "god; look 0.00 0.02; wait 130"
    },
    [PSCustomObject]@{
        Id         = 9
        TrailerCut = 0
        Act        = "Extra (B-roll)"
        Slug       = "bazaar_crowd"
        Title      = "Bazaar tier-1 gallery over market pit"
        Floor      = 14
        Seed       = 1337
        Pos        = $null
        Yaw        = "0.78"
        Pitch      = "-0.22"
        Frames     = 100
        Step       = 4
        Exec       = "god; goto 36 36 8; look 0.78 -0.22; wait 15; put factions:citizens ahead 2; look 1.45 -0.22; wait 4; put factions:liquidators ahead; look 0.78 -0.22; wait 145"
    },
    [PSCustomObject]@{
        Id         = 10
        TrailerCut = 0
        Act        = "Extra (B-roll)"
        Slug       = "lift_cabin"
        Title      = "Soviet lift cabin & doors (Hub 0)"
        Floor      = 0
        Seed       = 1337
        Pos        = @("33.0", "39.0", "7.0")
        Yaw        = "-1.57"
        Pitch      = "0.00"
        Frames     = 80
        Step       = 4
        Exec       = "god; wait 120"
    },
    [PSCustomObject]@{
        Id         = 11
        TrailerCut = 0
        Act        = "Extra (B-roll)"
        Slug       = "infirmary_shatter"
        Title      = "Infirmary cold teal glass shatter & lamp shadows"
        Floor      = 12
        Seed       = 1337
        Pos        = $null
        Yaw        = "0.00"
        Pitch      = "0.00"
        Frames     = 90
        Step       = 4
        Exec       = "god; goto 31 44 3; look 0.00 0.00; put items:ak47 self; put items:ammo_762 self 60; equip ak47 lmb; wait 10; put props:glass_bottle ahead; wait 30; carve 7000; wait 80"
    },
    [PSCustomObject]@{
        Id         = 12
        TrailerCut = 0
        Act        = "Extra (B-roll)"
        Slug       = "collector_acid"
        Title      = "Collector rotunda, water & glowing acid"
        Floor      = 3
        Seed       = 1337
        Pos        = $null
        Yaw        = "1.57"
        Pitch      = "-0.10"
        Frames     = 100
        Step       = 4
        Exec       = "god; goto 48 32 3; look 1.57 -0.10; wait 15; put materials:acid ahead 356; wait 130"
    },
    [PSCustomObject]@{
        Id         = 13
        TrailerCut = 0
        Act        = "Extra (B-roll)"
        Slug       = "substation_horror"
        Title      = "Substation flashlight, betonnik & tvar in fog"
        Floor      = 13
        Seed       = 1337
        Pos        = $null
        Yaw        = "0.78"
        Pitch      = "0.05"
        Frames     = 95
        Step       = 4
        Exec       = "god; goto 20 19 3; look 0.78 0.05; put items:flashlight self; equip flashlight rmb; wait 10; put mobs:betonnik ahead; look 1.38 0.05; wait 4; put mobs:tvar ahead; look 1.08 0.05; wait 4; put materials:samosbor_fog ahead 904; wait 75"
    },
    [PSCustomObject]@{
        Id         = 14
        TrailerCut = 0
        Act        = "Extra (B-roll)"
        Slug       = "vent_tower_scale"
        Title      = "Vent Tower 240m vertical shaft & turbines"
        Floor      = 17
        Seed       = 1337
        Pos        = $null
        Yaw        = "0.78"
        Pitch      = "-0.28"
        Frames     = 90
        Step       = 4
        Exec       = "god; goto 52 52 27; look 0.78 -0.28; wait 120"
    }
)

if ($VerifyClips) {
    if (-not (Test-Path -LiteralPath $VerifyScript)) {
        throw "Verification script not found: $VerifyScript"
    }
    if (-not (Test-Path -LiteralPath $ClipsDir)) {
        throw "Clips directory not found: $ClipsDir"
    }
    Write-Host ("==> Verifying clips in '{0}' ({1}x{2}@{3}fps, mean >= 8.0)..." -f $ClipsDir, $TargetWidth, $TargetHeight, $TargetFps)
    & python $VerifyScript --clips-dir $ClipsDir --width $TargetWidth --height $TargetHeight --min-fps 58.0 --min-mean 8.0
    exit $LASTEXITCODE
}

if ($Scenes.Count -eq 0) {
    if ($Profile -eq "Trailer7") {
        $Scenes = @(1, 2, 3, 4, 5, 6, 7)
    } else {
        $Scenes = @(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14)
    }
}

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
            throw "Invalid scene token: '$t' (expected 1..14, e.g. 1..7 or 1,5,6)"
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

# Static self-checks (run even in -DryRun so misconfigurations fail immediately)
$TexDir = Join-Path $RepoRoot "data\textures"
if (-not (Test-Path -LiteralPath $TexDir)) {
    throw "Texture directory missing: $TexDir (refusing to capture untextured procedural walls)"
}
$KtxFiles = @(Get-ChildItem -LiteralPath $TexDir -Filter "*.ktx2" -File -ErrorAction SilentlyContinue)
if ($KtxFiles.Count -lt 1) {
    throw "No data\textures\*.ktx2 files found in $TexDir (refusing to capture untextured procedural walls)"
}

foreach ($sc in $Selected) {
    if ($sc.Floor -ne 0 -and $null -ne $sc.Pos) {
        throw ("Scene {0:D2} ({1}) defines --pos on floor {2}; --pos is only valid on floor 0" -f $sc.Id, $sc.Slug, $sc.Floor)
    }
    if (-not (Test-NoConsecutiveAhead -ExecLine $sc.Exec)) {
        throw ("Scene {0:D2} ({1}) has consecutive `put ... ahead` without intervening look/goto" -f $sc.Id, $sc.Slug)
    }
}

if (-not $DryRun) {
    if (-not (Test-Path -LiteralPath $ExePath)) {
        throw "Executable not found: $ExePath (rebuild build-win\gigahrush2.exe first)"
    }
    if (-not (Test-Path -LiteralPath $OutDir)) {
        New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
    }
}

$SaveRoot = Join-Path $OutDir "_save_isolated"
$Summary = New-Object System.Collections.Generic.List[object]
$UiBackups = New-Object System.Collections.Generic.List[object]
$PrevLocation = (Get-Location).Path

try {
    Set-Location -LiteralPath $RepoRoot

    $useFullscreen = ($Mode -eq "Live")
    $useCrt = [bool]$IncludeCrt
    $uiConfigText = Get-CleanUiConfigText -UseFullscreen $useFullscreen -UseCrt $useCrt -FpsCap $TargetFps

    if (-not $DryRun) {
        # Back up & write clean gigahrush2.ui in repo root and SDL prefDir (%APPDATA%\TenevikGames\gigahrush2)
        # Note: per src/app/app_paths.cpp:233, --save-dir overrides prefDir, so each scene saveDir also gets it.
        $rootUiFile = Join-Path $RepoRoot "gigahrush2.ui"
        Backup-AndWriteUiConfig -TargetFile $rootUiFile -Content $uiConfigText -Registry $UiBackups

        if ($env:APPDATA) {
            $sdlUiFile = Join-Path $env:APPDATA "TenevikGames\gigahrush2\gigahrush2.ui"
            Backup-AndWriteUiConfig -TargetFile $sdlUiFile -Content $uiConfigText -Registry $UiBackups
        }
    }

    foreach ($sc in $Selected) {
        $tag = ("scene_{0:D2}_{1}" -f $sc.Id, $sc.Slug)
        $pngPath = Join-Path $OutDir ($tag + ".png")
        $logPath = Join-Path $OutDir ($tag + ".log")
        $saveDir = Join-Path $SaveRoot $tag

        $cliArgs = New-Object System.Collections.Generic.List[string]
        $cliArgs.Add("--floor"); $cliArgs.Add([string]$sc.Floor)
        $cliArgs.Add("--seed");  $cliArgs.Add([string]$sc.Seed)
        if ($sc.Floor -eq 0 -and $null -ne $sc.Pos) {
            $cliArgs.Add("--pos")
            $cliArgs.Add($sc.Pos[0])
            $cliArgs.Add($sc.Pos[1])
            $cliArgs.Add($sc.Pos[2])
        }
        if ($sc.Yaw) {
            $cliArgs.Add("--yaw");   $cliArgs.Add($sc.Yaw)
        }
        if ($sc.Pitch) {
            $cliArgs.Add("--pitch"); $cliArgs.Add($sc.Pitch)
        }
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
            Write-Host ("     CWD: {0} | KTX2: {1} | UI-Config: fullscreen={2} crt={3} hud=0 ({4}x{5}@{6})" -f $RepoRoot, $KtxFiles.Count, $(if ($useFullscreen) { 1 } else { 0 }), $(if ($useCrt) { 1 } else { 0 }), $TargetWidth, $TargetHeight, $TargetFps)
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
        # Crucial: src/app/app_paths.cpp:233 makes --save-dir the active prefDir where ui_config_file() reads gigahrush2.ui!
        $sceneUiFile = Join-Path $saveDir "gigahrush2.ui"
        Backup-AndWriteUiConfig -TargetFile $sceneUiFile -Content $uiConfigText -Registry $UiBackups

        if ($Mode -eq "Preview" -and (Test-Path -LiteralPath $pngPath)) {
            Remove-Item -LiteralPath $pngPath -Force
        }

        Write-Host ("==> [{0:D2}/{1:D2}] {2} ({3}, {4}x{5}@{6})..." -f $sc.Id, $Selected.Count, $sc.Title, $Mode, $TargetWidth, $TargetHeight, $TargetFps)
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
        $texMissing = $false
        if (Test-Path -LiteralPath $logPath) {
            $hits = Select-String -LiteralPath $logPath -Pattern 'ERROR|FAILED|ERR >|\[rooms\] WARN|no free place' -AllMatches
            if ($null -ne $hits) {
                $issueCount = @($hits).Count
            }
            $texHits = Select-String -LiteralPath $logPath -Pattern 'data/textures|procedural fallback|KTX2.*fail' -SimpleMatch:$false
            if ($null -ne $texHits) {
                $texMissing = $true
                $issueCount += @($texHits).Count
            }
        }

        $status = "OK"
        if ($exitCode -ne 0) {
            $status = "EXIT_FAIL"
        } elseif ($texMissing) {
            $status = "TEX_WARN"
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
} finally {
    Restore-UiConfigs -Registry $UiBackups
    Set-Location -LiteralPath $PrevLocation
}

Write-Host ""
Write-Host ("=== STEAM TRAILER CAPTURE SUMMARY ({0} | {1} | {2}x{3}@{4}fps) ===" -f $Mode, $Profile, $TargetWidth, $TargetHeight, $TargetFps)
$Summary | Format-Table -AutoSize

$failed = @($Summary | Where-Object { $_.Status -eq "EXIT_FAIL" -or $_.Status -eq "NO_PNG" -or $_.Status -eq "TEX_WARN" })
if ($failed.Count -gt 0) {
    exit 1
}
exit 0
