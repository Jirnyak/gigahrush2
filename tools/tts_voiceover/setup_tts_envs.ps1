$ErrorActionPreference = "Stop"
$Root = "C:\AI_Models\TTS"
$VenvRoot = Join-Path $Root "venvs"
$Py313 = "C:\Users\Admin\AppData\Local\Programs\Python\Python313\python.exe"
$TorchIdx = "https://download.pytorch.org/whl/cu126"

New-Item -ItemType Directory -Force -Path $VenvRoot | Out-Null

Write-Host "=== GigaHrush 2 Local TTS Environment Setup (Python 3.13 + CUDA 12.6, system torch reuse) ==="

function Setup-TtsVenv {
    param(
        [string]$Name,
        [string[]]$Packages
    )
    $Dir = Join-Path $VenvRoot $Name
    $VPy = Join-Path $Dir "Scripts\python.exe"
    if (Test-Path $Dir) {
        $ver = & $VPy -c "import sys; print(f'{sys.version_info.major}.{sys.version_info.minor}')" 2>$null
        if ($ver -ne "3.13") {
            Write-Host "[CLEAN] Removing non-3.13 venv $Dir ($ver)"
            Remove-Item -Recurse -Force $Dir
        }
    }
    if (-not (Test-Path $VPy)) {
        Write-Host "`n[CREATE] $Name -> $Dir (Python 3.13 --system-site-packages)"
        & uv venv --python $Py313 --system-site-packages --seed $Dir
    } else {
        Write-Host "`n[EXISTS] $Name -> $Dir"
    }

    Write-Host "[INSTALL] $Name : torchaudio==2.6.0+cu126 + $($Packages -join ', ')"
    $allPkgs = @("torch==2.6.0+cu126", "torchaudio==2.6.0+cu126", "imageio-ffmpeg", "soundfile", "scipy") + $Packages
    & uv pip install --python $VPy --extra-index-url $TorchIdx --index-strategy unsafe-best-match @allPkgs
    if ($LASTEXITCODE -ne 0) {
        throw "uv pip install failed for $Name (rc=$LASTEXITCODE)"
    }
    & $VPy -c "import torch, torchaudio, soundfile, imageio_ffmpeg; assert torch.cuda.is_available(), 'CUDA NOT AVAILABLE'; print('OK', '$Name', 'torch=', torch.__version__, 'torchaudio=', torchaudio.__version__, 'cuda=', torch.cuda.is_available(), 'gpu=', torch.cuda.get_device_name(0))"
}

Setup-TtsVenv -Name "venv_f5" -Packages @("f5-tts", "ruaccent", "faster-whisper")
Setup-TtsVenv -Name "venv_qwen3" -Packages @("qwen-tts")
Setup-TtsVenv -Name "venv_chatterbox" -Packages @("chatterbox-tts")

Write-Host "`n=== ALL 3 ISOLATED CUDA TTS VENVS READY ==="
