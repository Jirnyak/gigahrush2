import fnmatch
import json
import os
import subprocess
import sys
import time
import traceback
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

from huggingface_hub import HfApi, get_token, hf_hub_url

ROOT = Path(r"C:\AI_Models\TTS")
ROOT.mkdir(parents=True, exist_ok=True)
LOG_PATH = ROOT / "download.log"
STATUS_PATH = ROOT / "status.json"
CREATE_NO_WINDOW = 0x08000000

TARGETS = [
    {
        "name": "f5-tts-russian-emotional",
        "repo_id": "Andreevai/f5-tts-russian-emotional",
        "dir": ROOT / "f5-tts-russian-emotional",
        "allow_patterns": None,
        "approx_gb": 1.26,
    },
    {
        "name": "f5-tts-russian-v4-winter",
        "repo_id": "Misha24-10/F5-TTS_RUSSIAN",
        "dir": ROOT / "f5-tts-russian-v4-winter",
        "allow_patterns": [
            "README.md",
            "F5TTS_v1_Base/vocab.txt",
            "F5TTS_v1_Base_v4_winter/model_212000.safetensors",
        ],
        "approx_gb": 1.29,
    },
    {
        "name": "Qwen3-TTS-Tokenizer-12Hz",
        "repo_id": "Qwen/Qwen3-TTS-Tokenizer-12Hz",
        "dir": ROOT / "Qwen3-TTS-Tokenizer-12Hz",
        "allow_patterns": None,
        "approx_gb": 0.64,
    },
    {
        "name": "Qwen3-TTS-12Hz-1.7B-Base",
        "repo_id": "Qwen/Qwen3-TTS-12Hz-1.7B-Base",
        "dir": ROOT / "Qwen3-TTS-12Hz-1.7B-Base",
        "allow_patterns": None,
        "approx_gb": 4.23,
    },
    {
        "name": "Qwen3-TTS-12Hz-1.7B-VoiceDesign",
        "repo_id": "Qwen/Qwen3-TTS-12Hz-1.7B-VoiceDesign",
        "dir": ROOT / "Qwen3-TTS-12Hz-1.7B-VoiceDesign",
        "allow_patterns": None,
        "approx_gb": 4.21,
    },
    {
        "name": "chatterbox-multilingual-v3",
        "repo_id": "ResembleAI/chatterbox",
        "dir": ROOT / "chatterbox-multilingual-v3",
        "allow_patterns": [
            "*.json",
            "*.md",
            "conds.pt",
            "ve.safetensors",
            "s3gen_v3.safetensors",
            "t3_mtl23ls_v3.safetensors",
        ],
        "approx_gb": 3.06,
    },
    {
        "name": "Qwen3-TTS-12Hz-0.6B-Base",
        "repo_id": "Qwen/Qwen3-TTS-12Hz-0.6B-Base",
        "dir": ROOT / "Qwen3-TTS-12Hz-0.6B-Base",
        "allow_patterns": None,
        "approx_gb": 2.34,
    },
]


def log(msg: str) -> None:
    ts = time.strftime("%Y-%m-%d %H:%M:%S")
    line = f"[{ts}] {msg}"
    with LOG_PATH.open("a", encoding="utf-8") as f:
        f.write(line + "\n")


def dir_size_mb(p: Path) -> float:
    if not p.exists():
        return 0.0
    total = 0
    for f in p.rglob("*"):
        if f.is_file() and ".cache" not in f.parts:
            try:
                total += f.stat().st_size
            except OSError:
                pass
    return round(total / (1024 * 1024), 1)


def write_status(state: dict) -> None:
    tmp = STATUS_PATH.with_suffix(".tmp")
    tmp.write_text(json.dumps(state, ensure_ascii=False, indent=2), encoding="utf-8")
    tmp.replace(STATUS_PATH)


def matches_patterns(rfilename: str, patterns: list[str] | None) -> bool:
    if not patterns:
        return True
    return any(fnmatch.fnmatch(rfilename, pat) for pat in patterns)


def download_file_curl(repo_id: str, rfilename: str, expected_size: int, out_path: Path, token: str | None) -> bool:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    if out_path.exists() and (expected_size <= 0 or out_path.stat().st_size == expected_size):
        return True
    part_path = out_path.with_name(out_path.name + ".part")
    url = hf_hub_url(repo_id=repo_id, filename=rfilename)
    for attempt in range(1, 15):
        cmd = [
            "curl.exe", "-fSL", "-C", "-",
            "--connect-timeout", "20",
            "--speed-time", "25", "--speed-limit", "5000",
            "--retry", "3", "--retry-delay", "3",
            "-o", str(part_path),
        ]
        if token:
            cmd.extend(["-H", f"Authorization: Bearer {token}"])
        cmd.append(url)
        r = subprocess.run(cmd, creationflags=CREATE_NO_WINDOW, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode == 0 and part_path.exists():
            sz = part_path.stat().st_size
            if expected_size <= 0 or sz == expected_size:
                if out_path.exists():
                    out_path.unlink()
                part_path.replace(out_path)
                return True
        if part_path.exists() and expected_size > 0 and part_path.stat().st_size > expected_size:
            part_path.unlink()
        time.sleep(min(15, 2 * attempt))
    return False


def download_repo(t: dict, token: str | None) -> tuple[bool, float]:
    api = HfApi(token=token)
    info = api.model_info(t["repo_id"], files_metadata=True)
    files = [
        (f.rfilename, int(f.size or 0))
        for f in info.siblings
        if matches_patterns(f.rfilename, t["allow_patterns"])
    ]
    t0 = time.time()
    all_ok = True
    # Download up to 3 files concurrently per repo for higher aggregate throughput
    with ThreadPoolExecutor(max_workers=3) as pool:
        futs = {
            pool.submit(download_file_curl, t["repo_id"], rfn, sz, t["dir"] / rfn, token): rfn
            for rfn, sz in files
        }
        for fut in as_completed(futs):
            rfn = futs[fut]
            try:
                ok = fut.result()
            except Exception as e:
                ok = False
                log(f"  ERR {t['name']}/{rfn}: {e}")
            if not ok:
                all_ok = False
                log(f"  FAIL {t['name']}/{rfn}")
    return all_ok, time.time() - t0


def main() -> int:
    if sys.stdout is None:
        sys.stdout = open(os.devnull, "w", encoding="utf-8")
    if sys.stderr is None:
        sys.stderr = open(os.devnull, "w", encoding="utf-8")

    token = get_token()
    state = {
        "pid": os.getpid(),
        "engine": "curl_direct_https_resume",
        "auth": bool(token),
        "started_at": time.strftime("%Y-%m-%d %H:%M:%S"),
        "overall": "downloading",
        "models": {
            t["name"]: {
                "repo_id": t["repo_id"],
                "dir": str(t["dir"]),
                "approx_gb": t["approx_gb"],
                "status": "pending",
                "downloaded_mb": dir_size_mb(t["dir"]),
            }
            for t in TARGETS
        },
    }
    write_status(state)
    log(f"=== START CURL-HTTPS TTS DOWNLOADER (PID={os.getpid()}, auth={bool(token)}, models={len(TARGETS)}) ===")

    failed = []
    for idx, t in enumerate(TARGETS, 1):
        name = t["name"]
        state["models"][name]["status"] = "downloading"
        write_status(state)
        log(f"[{idx}/{len(TARGETS)}] Downloading {t['repo_id']} (~{t['approx_gb']} GB) -> {t['dir']}")
        try:
            ok, elapsed = download_repo(t, token)
            mb = dir_size_mb(t["dir"])
            state["models"][name]["downloaded_mb"] = mb
            state["models"][name]["elapsed_sec"] = round(elapsed, 1)
            state["models"][name]["status"] = "done" if ok else "failed"
            write_status(state)
            if ok:
                log(f"[{idx}/{len(TARGETS)}] DONE {name}: {mb} MB in {elapsed:.1f}s")
            else:
                failed.append(name)
                log(f"[{idx}/{len(TARGETS)}] PARTIAL/FAIL {name}: {mb} MB")
        except Exception as e:
            failed.append(name)
            state["models"][name]["status"] = "failed"
            write_status(state)
            log(f"[{idx}/{len(TARGETS)}] EXC {name}: {e}\n{traceback.format_exc().strip().splitlines()[-1]}")

    state["finished_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
    state["overall"] = "done" if not failed else f"partial_failed:{','.join(failed)}"
    write_status(state)
    log(f"=== FINISHED: {state['overall']} ===")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
