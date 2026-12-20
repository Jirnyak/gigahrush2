param(
    [string]$DestDir = "data\voicepacks",
    [ValidateSet("ru", "en", "both")]
    [string]$Lang = "both",
    [string]$FromLocalDir = "",
    [switch]$SkipJson
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
$AuditDir = Join-Path $RepoRoot "tools\tts_voiceover\audit"

if (-not [System.IO.Path]::IsPathRooted($DestDir)) {
    $DestDir = Join-Path $RepoRoot $DestDir
}

if (-not (Test-Path -LiteralPath $DestDir)) {
    New-Item -ItemType Directory -Path $DestDir -Force | Out-Null
}

$ReleaseSpecs = @(
    @{
        Tag = "voicepacks-v2-2026-12-19"
        Manifest = (Join-Path $AuditDir "voicepacks_v2_release_2026_12_19.json")
        Files = @{
            ru = @("voice_ru_v2.vpk", "voice_ru_v2.vpk.json")
            en = @("voice_en_v2.vpk", "voice_en_v2.vpk.json")
        }
    },
    @{
        Tag = "voicepacks-v3-2026-12-20"
        Manifest = (Join-Path $AuditDir "voicepacks_v3_release_2026_12_20.json")
        Files = @{
            ru = @("voice_unique_v3_ru.vpk", "voice_unique_v3_ru.vpk.json")
            en = @("voice_unique_v3_en.vpk", "voice_unique_v3_en.vpk.json")
        }
    },
    @{
        Tag = "voicepacks-v5-2026-12-20"
        Manifest = (Join-Path $AuditDir "voicepacks_v5_release_2026_12_20.json")
        Files = @{
            ru = @("voice_reactive_v5_ru.vpk", "voice_reactive_v5_ru.vpk.json")
            en = @("voice_reactive_v5_en.vpk", "voice_reactive_v5_en.vpk.json")
        }
    }
)

$LangList = if ($Lang -eq "both") { @("ru", "en") } else { @($Lang) }

function Get-ExpectedMeta {
    param([string]$ManifestPath)
    $map = @{}
    if (-not (Test-Path -LiteralPath $ManifestPath)) {
        throw "Manifest not found: $ManifestPath"
    }
    $raw = Get-Content -LiteralPath $ManifestPath -Raw -Encoding UTF8
    $json = $raw | ConvertFrom-Json
    foreach ($p in $json.packs) {
        if ($null -ne $p.sha256 -and "$($p.sha256)".Length -gt 0) {
            $map[$p.name] = @{
                Sha256 = "$($p.sha256)".ToUpperInvariant()
                Bytes = [int64]$p.bytes
            }
        }
    }
    return $map
}

function Test-FileIntegrity {
    param(
        [string]$Path,
        [hashtable]$ExpectedMap,
        [string]$FileName
    )
    if (-not (Test-Path -LiteralPath $Path)) {
        throw "Missing destination file: $Path"
    }
    if ($ExpectedMap.ContainsKey($FileName)) {
        $exp = $ExpectedMap[$FileName]
        $item = Get-Item -LiteralPath $Path
        if ($exp.Bytes -gt 0 -and $item.Length -ne $exp.Bytes) {
            throw "Byte size mismatch for ${FileName}: got $($item.Length), expected $($exp.Bytes)"
        }
        $actual = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToUpperInvariant()
        if ($actual -ne $exp.Sha256) {
            throw "SHA-256 mismatch for ${FileName}: got $actual, expected $($exp.Sha256)"
        }
        return "SHA256 OK ($($item.Length) B)"
    }
    $item = Get-Item -LiteralPath $Path
    return "copied ($($item.Length) B, no manifest hash)"
}

$VerifiedCount = 0
$CopiedCount = 0
$SourceMode = if ($FromLocalDir.Length -gt 0) { "local: $FromLocalDir" } else { "GitHub Releases (gh)" }
Write-Host "=== GigaHrush 2 Voicepack Fetch ($SourceMode) ==="
Write-Host "Destination: $DestDir | Lang: $Lang"

foreach ($spec in $ReleaseSpecs) {
    $expected = Get-ExpectedMeta -ManifestPath $spec.Manifest
    $wanted = New-Object System.Collections.Generic.List[string]
    foreach ($l in $LangList) {
        foreach ($fname in $spec.Files[$l]) {
            if ($SkipJson -and $fname.EndsWith(".json")) {
                continue
            }
            $wanted.Add($fname)
        }
    }
    if ($wanted.Count -eq 0) {
        continue
    }

    if ($FromLocalDir.Length -gt 0) {
        if (-not (Test-Path -LiteralPath $FromLocalDir)) {
            throw "Local source dir not found: $FromLocalDir"
        }
        foreach ($fname in $wanted) {
            $src = Join-Path $FromLocalDir $fname
            $dst = Join-Path $DestDir $fname
            if (-not (Test-Path -LiteralPath $src)) {
                throw "Missing source file in ${FromLocalDir}: $fname"
            }
            $needCopy = $true
            if ((Test-Path -LiteralPath $dst) -and $expected.ContainsKey($fname)) {
                $dstItem = Get-Item -LiteralPath $dst
                if ($dstItem.Length -eq $expected[$fname].Bytes) {
                    $dstHash = (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash.ToUpperInvariant()
                    if ($dstHash -eq $expected[$fname].Sha256) {
                        $needCopy = $false
                    }
                }
            }
            if ($needCopy) {
                Copy-Item -LiteralPath $src -Destination $dst -Force
                $CopiedCount++
            }
            $status = Test-FileIntegrity -Path $dst -ExpectedMap $expected -FileName $fname
            Write-Host "[OK] $($spec.Tag) / $fname -> $status"
            $VerifiedCount++
        }
    }
    else {
        $ghCmd = Get-Command "gh" -ErrorAction SilentlyContinue
        if ($null -eq $ghCmd) {
            throw "GitHub CLI (gh) not found in PATH. Install gh or pass -FromLocalDir."
        }
        foreach ($fname in $wanted) {
            $dst = Join-Path $DestDir $fname
            $needDownload = $true
            if ((Test-Path -LiteralPath $dst) -and $expected.ContainsKey($fname)) {
                $dstItem = Get-Item -LiteralPath $dst
                if ($dstItem.Length -eq $expected[$fname].Bytes) {
                    $dstHash = (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash.ToUpperInvariant()
                    if ($dstHash -eq $expected[$fname].Sha256) {
                        $needDownload = $false
                    }
                }
            }
            if ($needDownload) {
                & gh release download $spec.Tag --pattern $fname --dir $DestDir --clobber
                if ($LASTEXITCODE -ne 0) {
                    throw "gh release download failed for $($spec.Tag) / $fname (exit $LASTEXITCODE)"
                }
                $CopiedCount++
            }
            $status = Test-FileIntegrity -Path $dst -ExpectedMap $expected -FileName $fname
            Write-Host "[OK] $($spec.Tag) / $fname -> $status"
            $VerifiedCount++
        }
    }
}

Write-Host "=== Done: verified=$VerifiedCount transferred=$CopiedCount ==="
