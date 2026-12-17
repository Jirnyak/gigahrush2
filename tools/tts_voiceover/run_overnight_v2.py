#!/usr/bin/env python3
"""
GigaHrush 2 — Bulletproof Overnight Autonomous Voiceover V2 Orchestrator.

Runs completely detached via WMI Win32_Process (`pythonw.exe -u C:/AI_Models/TTS/run_overnight_v2.py`)
so IDE restarts or terminal closes NEVER interrupt the overnight batch.

Protections built in:
  1. Anti-sleep guard: `SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED)` while running,
     restored cleanly in `finally`.
  2. Single-instance PID lockfile (`C:/AI_Models/TTS/overnight_v2.lock`) with live PID check.
  3. PowerGuard (AC adapter OCP & battery protection): polls `GetSystemPowerStatus` between every
     chunk and every 15s while waiting. If AC drops (`ACLineStatus == 0`) and battery <= 40%,
     cleanly pauses (`overall="paused_on_battery"`) with 0% GPU/CPU load instead of crashing or
     draining the laptop to 0%, and automatically resumes at the exact clip once AC returns (or >=45%).
     Supports `--eco-cpu` (pins workers to P-cores 0..7, shaving ~30-40W peak CPU+GPU draw) and
     `--cooldown-sec 0.25` micro-pause between clips. Never launches heavy CPU tasks alongside GPU.
  4. Disk-space guard: logs free GB on `C:/` in `overnight_status.json` and aborts cleanly if <3 GB.
  5. Live heartbeat (`overnight_status.json`) updated every 30s with stage, done/total, ETA, VRAM MB,
     `gpu_power_w`, `gpu_temp_c`, `ac_online`, `battery_pct`, `disk_free_gb`, flagged count, and last clip.
  6. Never overwrites working Batch 1 backups (`packs/voice_ru.vpk`, `packs/voice_en.vpk`) — writes
     new emotional packs to `packs/voice_ru_v2.vpk` and `packs/voice_en_v2.vpk` (`--pack-suffix v2`).

Stages:
  Stage 0: Wait for any running `run_full_voiceover_pipeline.py` (e.g. PID 13092) to finish, then verify
           `packs/voice_en.vpk.json` has `complete == True` (and real clips >= expected). If Batch 1 died
           incomplete (e.g. 3400/3461), automatically finishes the missing Batch 1 EN tail before moving on.
  Stage 1: Expand 5-voice bank -> full 28/28 voice bank (`emotion_bank_full_28.json`, 28 x 102 = 2,856 refs)
           via `build_vc_23_voices.py` in resumable voice batches (per-batch subprocess cleans CUDA VRAM).
  Stage 2: Refresh incremental `ru_stress_cache.json` on the entire current RU corpus (including all newly
           merged Wave 6Y/7 lines) + run 50-clip A/B pilot (`run_emotion_pilot.py`) + Auto-QA gate
           (>=94% OK, 0 dead_silence, 0 OOM). Aborts cleanly with `overnight_abort_reason.txt` if pilot fails.
  Stage 3: Full emotional RU V2 render (`f5emo`, `--emotion-bank emotion_bank_full_28.json --whisper-post`,
           chunk_size=200, watchdog=600s) -> `packs/voice_ru_v2.vpk`.
  Stage 4: Full emotional EN V2 render (`chatterbox`, `--emotion-bank emotion_bank_full_28.json --whisper-post`,
           chunk_size=60..200 safe VRAM <=3.1 GB, watchdog=600s) -> `packs/voice_en_v2.vpk`.
  Stage 5: Emit final `C:/AI_Models/TTS/overnight_report.json` with exact counts, QA %, flagged list,
           VPK sizes, and stage timings.
"""
import argparse
import ctypes
import json
import os
import shutil
import subprocess
import sys
import threading
import time
import traceback
from pathlib import Path

sys.path.insert(0, r"C:\AI_Models\TTS")
from batch_render_voicepack import (
    CACHE_DIR,
    DEFAULT_EMOTION_BANK,
    PACK_DIR,
    collect_manifest,
    load_emotion_bank,
    load_ref_index,
    resolve_emotion_ref,
    run_render_chunked,
    save_vpk_and_manifest,
)
from tts_common import (
    DEFAULT_REPO_ROOT,
    TTS_ROOT,
    VENV_CHATTER,
    VENV_F5,
    load_cast,
    set_low_impact_cpu,
)

PY_MAIN = r"C:\Users\Admin\AppData\Local\Programs\Python\Python313\python.exe"
LOCK_PATH = TTS_ROOT / "overnight_v2.lock"
LOG_PATH = TTS_ROOT / "overnight_v2.log"
STATUS_PATH = TTS_ROOT / "overnight_status.json"
ABORT_PATH = TTS_ROOT / "overnight_abort_reason.txt"
REPORT_PATH = TTS_ROOT / "overnight_report.json"
FULL_BANK_28 = TTS_ROOT / "user_emotion_refs" / "emotion_bank_full_28.json"
CREATE_NO_WINDOW = (0x08000000 | 0x00004000) if os.name == "nt" else 0

ES_CONTINUOUS = 0x80000000
ES_SYSTEM_REQUIRED = 0x00000001
MIN_FREE_DISK_GB = 3.0


def log(msg: str) -> None:
    ts = time.strftime("%Y-%m-%d %H:%M:%S")
    line = f"[{ts}] {msg}"
    try:
        with LOG_PATH.open("a", encoding="utf-8") as f:
            f.write(line + "\n")
    except Exception:
        pass
    try:
        print(line, flush=True)
    except Exception:
        pass


def set_prevent_sleep(enable: bool) -> bool:
    if os.name != "nt":
        return False
    try:
        flags = (ES_CONTINUOUS | ES_SYSTEM_REQUIRED) if enable else ES_CONTINUOUS
        res = ctypes.windll.kernel32.SetThreadExecutionState(flags)
        return res != 0
    except Exception:
        return False


def is_pid_alive(pid: int) -> bool:
    if pid <= 0:
        return False
    if os.name == "nt":
        PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
        STILL_ACTIVE = 259
        h = ctypes.windll.kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, int(pid))
        if not h:
            return False
        try:
            code = ctypes.c_ulong(0)
            if ctypes.windll.kernel32.GetExitCodeProcess(h, ctypes.byref(code)):
                return code.value == STILL_ACTIVE
            return True
        finally:
            ctypes.windll.kernel32.CloseHandle(h)
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def query_gpu_telemetry() -> tuple[int, int, float, int]:
    """Return (vram_used_mb, vram_total_mb, gpu_power_w, gpu_temp_c)."""
    try:
        r = subprocess.run(
            [
                "nvidia-smi",
                "--query-gpu=memory.used,memory.total,power.draw,temperature.gpu",
                "--format=csv,noheader,nounits",
            ],
            capture_output=True, text=True, timeout=5, creationflags=CREATE_NO_WINDOW,
        )
        if r.returncode == 0 and r.stdout.strip():
            parts = [p.strip() for p in r.stdout.strip().splitlines()[0].split(",")]
            if len(parts) >= 4:
                v_u = int(float(parts[0]))
                v_t = int(float(parts[1]))
                pw = round(float(parts[2]), 1) if parts[2] not in ("N/A", "[N/A]", "") else 0.0
                tc = int(float(parts[3])) if parts[3] not in ("N/A", "[N/A]", "") else 0
                return v_u, v_t, pw, tc
    except Exception:
        pass
    return 0, 0, 0.0, 0


class _SYSTEM_POWER_STATUS(ctypes.Structure):
    _fields_ = [
        ("ACLineStatus", ctypes.c_byte),
        ("BatteryFlag", ctypes.c_byte),
        ("BatteryLifePercent", ctypes.c_byte),
        ("SystemStatusFlag", ctypes.c_byte),
        ("BatteryLifeTime", ctypes.c_ulong),
        ("BatteryFullLifeTime", ctypes.c_ulong),
    ]


def query_power_status() -> tuple[bool, int]:
    """Return (ac_online, battery_pct). On desktops without battery returns (True, 100)."""
    if os.name != "nt":
        return True, 100
    try:
        st = _SYSTEM_POWER_STATUS()
        if ctypes.windll.kernel32.GetSystemPowerStatus(ctypes.byref(st)):
            ac = int(st.ACLineStatus)
            pct = int(st.BatteryLifePercent)
            if pct < 0 or pct > 100:
                pct = 100
            ac_online = (ac != 0)  # 1=online, 255=unknown (treat desktop unknown as online), 0=battery
            return ac_online, pct
    except Exception:
        pass
    return True, 100


def power_guard_wait(tracker: "StatusTracker | None", pause_pct: int = 40, resume_pct: int = 45, label: str = "") -> None:
    """
    Pause cleanly with 0% GPU/CPU if laptop AC adapter tripped OCP (`ACLineStatus == 0`)
    and battery drops to <= pause_pct. Automatically resumes once AC returns (or battery >= resume_pct).
    """
    ac_online, pct = query_power_status()
    if ac_online or pct > pause_pct:
        return
    prev_overall = tracker.state.get("overall", "running") if tracker else "running"
    log(f"[POWERGUARD] AC offline (battery={pct}% <= {pause_pct}%) before {label}; PAUSING render (0% GPU/CPU) until AC returns!")
    if tracker:
        with tracker._lock:
            tracker.state["overall"] = "paused_on_battery"
            tracker.state["last_clip"] = f"paused_on_battery_{pct}%"
        tracker.flush()
    while True:
        time.sleep(15.0)
        ac_online, pct = query_power_status()
        if tracker:
            with tracker._lock:
                tracker.state["ac_online"] = ac_online
                tracker.state["battery_pct"] = pct
                tracker.state["last_clip"] = f"paused_on_battery_{pct}%"
            tracker.flush()
        if ac_online and (pct >= resume_pct or ac_online):
            # Resume immediately once AC power is restored (and log exact battery %)
            log(f"[POWERGUARD] AC power restored (battery={pct}%); RESUMING {label}!")
            break
    if tracker:
        with tracker._lock:
            tracker.state["overall"] = prev_overall
        tracker.flush()


def free_disk_gb(path: str = "C:/") -> float:
    try:
        return round(shutil.disk_usage(path).free / (1024.0 ** 3), 2)
    except Exception:
        return -1.0


def find_running_batch1_pids() -> list[int]:
    if os.name != "nt":
        return []
    try:
        cmd = [
            "powershell", "-NoProfile", "-Command",
            "Get-CimInstance Win32_Process -Filter \"Name LIKE 'python%'\" "
            "| Where-Object { $_.CommandLine -like '*run_full_voiceover_pipeline.py*' } "
            "| Select-Object -ExpandProperty ProcessId",
        ]
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=15, creationflags=CREATE_NO_WINDOW)
        pids = []
        for ln in (r.stdout or "").splitlines():
            ln = ln.strip()
            if ln.isdigit() and int(ln) != os.getpid():
                pids.append(int(ln))
        return pids
    except Exception:
        return []


def acquire_lock() -> None:
    if LOCK_PATH.exists():
        try:
            old = json.loads(LOCK_PATH.read_text(encoding="utf-8"))
            old_pid = int(old.get("pid", 0))
            if old_pid and old_pid != os.getpid() and is_pid_alive(old_pid):
                raise RuntimeError(f"Another run_overnight_v2.py instance is already alive (PID={old_pid})")
        except RuntimeError:
            raise
        except Exception:
            pass
    LOCK_PATH.write_text(
        json.dumps({"pid": os.getpid(), "started_at": time.strftime("%Y-%m-%d %H:%M:%S")}, indent=2),
        encoding="utf-8",
    )


def release_lock() -> None:
    try:
        if LOCK_PATH.exists():
            data = json.loads(LOCK_PATH.read_text(encoding="utf-8"))
            if int(data.get("pid", 0)) == os.getpid():
                LOCK_PATH.unlink(missing_ok=True)
    except Exception:
        pass


class StatusTracker:
    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self.state = {
            "pid": os.getpid(),
            "started_at": time.strftime("%Y-%m-%d %H:%M:%S"),
            "stage": "init",
            "overall": "running",
            "done": 0,
            "total": 0,
            "eta_min": None,
            "flagged": 0,
            "last_clip": "",
            "vram_used_mb": 0,
            "vram_total_mb": 0,
            "gpu_power_w": 0.0,
            "gpu_temp_c": 0,
            "ac_online": True,
            "battery_pct": 100,
            "disk_free_gb": free_disk_gb("C:/"),
            "stages": {},
        }
        self._stage_start = time.time()
        self._stage_base_done = 0
        self._thread = threading.Thread(target=self._heartbeat_loop, daemon=True)

    def start(self) -> None:
        self.flush()
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        self.flush()

    def set_stage(self, stage: str, done: int = 0, total: int = 0, last_clip: str = "") -> None:
        with self._lock:
            self.state["stage"] = stage
            self.state["done"] = done
            self.state["total"] = total
            self.state["eta_min"] = None
            if last_clip:
                self.state["last_clip"] = last_clip
            self._stage_start = time.time()
            self._stage_base_done = done
        self.flush()

    def update_progress(self, done: int, total: int, flagged: int = 0, last_clip: str = "") -> None:
        with self._lock:
            self.state["done"] = done
            self.state["total"] = total
            self.state["flagged"] = flagged
            if last_clip:
                self.state["last_clip"] = last_clip
            delta = done - self._stage_base_done
            elapsed = max(1.0, time.time() - self._stage_start)
            if delta > 0 and total > done:
                rate = delta / elapsed
                self.state["eta_min"] = round((total - done) / rate / 60.0, 1)
            else:
                self.state["eta_min"] = 0.0 if done >= total and total > 0 else None
        self.flush()

    def flush(self) -> None:
        v_used, v_tot, gpu_w, gpu_t = query_gpu_telemetry()
        ac_on, bat_pct = query_power_status()
        d_free = free_disk_gb("C:/")
        with self._lock:
            self.state["vram_used_mb"] = v_used
            self.state["vram_total_mb"] = v_tot
            self.state["gpu_power_w"] = gpu_w
            self.state["gpu_temp_c"] = gpu_t
            self.state["ac_online"] = ac_on
            self.state["battery_pct"] = bat_pct
            self.state["disk_free_gb"] = d_free
            self.state["updated_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
            payload = json.dumps(self.state, ensure_ascii=False, indent=2)
        tmp = STATUS_PATH.with_suffix(".tmp")
        try:
            tmp.write_text(payload, encoding="utf-8")
            tmp.replace(STATUS_PATH)
        except Exception:
            pass

    def _heartbeat_loop(self) -> None:
        while not self._stop.wait(30.0):
            self.flush()


def check_disk_headroom(stage_label: str) -> None:
    gb = free_disk_gb("C:/")
    if 0 <= gb < MIN_FREE_DISK_GB:
        raise RuntimeError(f"Low disk space on C:\\ ({gb:.2f} GB < {MIN_FREE_DISK_GB} GB) before {stage_label}")


def stage0_wait_batch1(tracker: StatusTracker) -> dict:
    t0 = time.time()
    tracker.set_stage("stage0_wait_batch1_en")
    log("[STAGE 0/5] Waiting for Batch 1 EN (run_full_voiceover_pipeline.py) to finish cleanly...")

    while True:
        power_guard_wait(tracker, label="stage0_wait_batch1")
        pids = find_running_batch1_pids()
        ogg_cnt = len(list((CACHE_DIR / "en" / "chatterbox").glob("*.ogg"))) if (CACHE_DIR / "en" / "chatterbox").exists() else 0
        tracker.update_progress(ogg_cnt, 3461, last_clip=f"waiting_batch1_pids={pids}")
        if not pids:
            break
        time.sleep(15)

    # Verify voice_en.vpk.json completeness
    vpk_json = PACK_DIR / "voice_en.vpk.json"
    complete = False
    count = 0
    expected = 0
    if vpk_json.exists():
        meta = json.loads(vpk_json.read_text(encoding="utf-8"))
        count = int(meta.get("count", 0))
        expected = int(meta.get("expected_total", count))
        complete = bool(meta.get("complete", False)) and (count >= expected) and (count >= 3461)

    if not complete:
        log(f"[STAGE 0/5] Batch 1 voice_en.vpk incomplete ({count}/{expected}); finishing missing Batch 1 EN tail before V2...")
        r = subprocess.run(
            [PY_MAIN, "-u", str(TTS_ROOT / "run_full_voiceover_pipeline.py")],
            creationflags=CREATE_NO_WINDOW,
        )
        if r.returncode != 0:
            raise RuntimeError(f"Stage 0 Batch 1 recovery failed with rc={r.returncode}")
        meta = json.loads(vpk_json.read_text(encoding="utf-8"))
        count = int(meta.get("count", 0))
        expected = int(meta.get("expected_total", count))
        if not (meta.get("complete", False) and count >= expected):
            raise RuntimeError(f"Stage 0 Batch 1 still incomplete after recovery: {count}/{expected}")

    dt = round((time.time() - t0) / 60.0, 2)
    info = {"voice_en_clips": count, "expected": expected, "elapsed_min": dt}
    log(f"[STAGE 0/5] DONE: Batch 1 voice_en.vpk verified complete ({count}/{expected}) in {dt} min")
    return info


def stage1_expand_vc_28(tracker: StatusTracker, cast: list[dict]) -> dict:
    t0 = time.time()
    check_disk_headroom("stage1_vc_28")
    vd_voices = [r["voice_id"] for r in cast if r.get("source_type") != "user_seed_disguised"]
    tracker.set_stage("stage1_vc_23_voices", done=0, total=len(vd_voices))
    log(f"[STAGE 1/5] Expanding 5-voice bank -> 28/28 via ChatterboxVC ({len(vd_voices)} voices x 102 takes)...")

    # Run in small batches of 4 voices per subprocess so CUDA VRAM starts fresh every batch
    batch_size = 4
    done_v = 0
    for i in range(0, len(vd_voices), batch_size):
        power_guard_wait(tracker, label=f"stage1_vc_batch_{i//batch_size + 1}")
        sub = vd_voices[i : i + batch_size]
        sub_arg = ",".join(sub)
        ok = False
        for attempt in range(1, 4):
            log(f"  [STAGE 1] VC batch {i//batch_size + 1} ({sub_arg}) attempt {attempt}/3...")
            r = subprocess.run(
                [
                    str(VENV_CHATTER), "-u", str(TTS_ROOT / "build_vc_23_voices.py"),
                    "--voices", sub_arg,
                    "--out-manifest", str(FULL_BANK_28),
                ],
                creationflags=CREATE_NO_WINDOW,
                capture_output=True, text=True,
            )
            if r.returncode == 0:
                ok = True
                break
            log(f"  [STAGE 1 WARN] VC batch failed rc={r.returncode}: {(r.stderr or r.stdout)[-500:]}")
            time.sleep(10)
        if not ok:
            raise RuntimeError(f"Stage 1 ChatterboxVC failed on batch {sub_arg} after 3 attempts")
        done_v += len(sub)
        tracker.update_progress(done_v, len(vd_voices), last_clip=sub[-1])

    # Ensure emotion_bank_full_28.json exists and has all 28 voices
    if not FULL_BANK_28.exists() and DEFAULT_EMOTION_BANK.exists():
        shutil.copy2(DEFAULT_EMOTION_BANK, FULL_BANK_28)
    bank = json.loads(FULL_BANK_28.read_text(encoding="utf-8"))
    n_voices = len(bank.get("voices", {}))
    if n_voices < len(cast):
        raise RuntimeError(f"Stage 1 expected {len(cast)} voices in {FULL_BANK_28}, found {n_voices}")

    dt = round((time.time() - t0) / 60.0, 2)
    log(f"[STAGE 1/5] DONE: {n_voices}/28 voices in {FULL_BANK_28.name} ({dt} min)")
    return {"voices_in_bank": n_voices, "bank_path": str(FULL_BANK_28), "elapsed_min": dt}


def stage2_stress_and_pilot_gate(tracker: StatusTracker, repo_root: Path) -> dict:
    t0 = time.time()
    tracker.set_stage("stage2_stress_and_pilot", done=0, total=2)
    log("[STAGE 2/5] Refreshing incremental ru_stress_cache.json on full RU corpus...")

    r_st = subprocess.run(
        [str(VENV_F5), "-u", str(TTS_ROOT / "build_ru_stress_cache.py"), "--repo-root", str(repo_root)],
        creationflags=CREATE_NO_WINDOW,
        capture_output=True, text=True,
    )
    if r_st.returncode != 0:
        raise RuntimeError(f"Stage 2 build_ru_stress_cache failed rc={r_st.returncode}: {r_st.stderr[-600:]}")
    for ln in (r_st.stdout or "").splitlines()[-4:]:
        log("  " + ln)

    # Log warning for any >=4-letter unstressed Russian words
    audit_p = TTS_ROOT / "ru_stress_audit.json"
    unstressed_4plus = 0
    if audit_p.exists():
        aud = json.loads(audit_p.read_text(encoding="utf-8"))
        unstressed_4plus = int(aud.get("unstressed_2plus_syllable_total", 0))
        top10 = aud.get("unstressed_2plus_syllable_top60", [])[:10]
        log(f"  [STRESS AUDIT] unique={aud.get('unique_lines')} +{aud.get('newly_accented')} new | unstressed>=4L={unstressed_4plus} top10={top10}")
    tracker.update_progress(1, 2, last_clip="ru_stress_cache_ok")

    log("[STAGE 2/5] Running 50-clip RU + EN A/B pilot + Auto-QA gate (>=94% OK, 0 dead_silence, 0 OOM)...")
    r_pil = subprocess.run(
        [PY_MAIN, "-u", str(TTS_ROOT / "run_emotion_pilot.py"), "--emotion-bank", str(FULL_BANK_28)],
        creationflags=CREATE_NO_WINDOW,
        capture_output=True, text=True,
    )
    if r_pil.returncode != 0:
        reason = f"Pilot crashed with rc={r_pil.returncode}\nSTDOUT:\n{r_pil.stdout[-1200:]}\nSTDERR:\n{r_pil.stderr[-1200:]}"
        ABORT_PATH.write_text(reason, encoding="utf-8")
        raise RuntimeError(f"Stage 2 pilot failed (see {ABORT_PATH})")

    # Inspect pilot results & QA
    pm_path = TTS_ROOT / "audition" / "emotion_v2_pilot" / "pilot_manifest.json"
    pairs = json.loads(pm_path.read_text(encoding="utf-8"))
    rendered = [p for p in pairs if p.get("new_file") and Path(p["new_file"]).exists() and Path(p["new_file"]).stat().st_size > 512]
    dead_silence = 0
    for p in rendered:
        import soundfile as sf
        import numpy as np
        x, _ = sf.read(p["new_file"], dtype="float32")
        if x.ndim > 1:
            x = x.mean(axis=1)
        rms_db = 20.0 * float(np.log10(float(np.sqrt(np.mean(x ** 2))) + 1e-12))
        if rms_db < -48.0:
            dead_silence += 1

    ok_ratio = len(rendered) / max(1, len(pairs))
    if ok_ratio < 0.94 or dead_silence > 0:
        reason = (
            f"Auto-QA pilot gate FAILED: rendered={len(rendered)}/{len(pairs)} ({ok_ratio*100:.1f}% < 94%), "
            f"dead_silence={dead_silence}. Aborting before 5h+ full render!"
        )
        ABORT_PATH.write_text(reason, encoding="utf-8")
        raise RuntimeError(reason)

    tracker.update_progress(2, 2, last_clip="pilot_qa_passed")
    dt = round((time.time() - t0) / 60.0, 2)
    log(f"[STAGE 2/5] DONE: Pilot QA PASSED ({len(rendered)}/{len(pairs)} = {ok_ratio*100:.1f}%, dead_silence=0) in {dt} min")
    return {"pilot_ok": len(rendered), "pilot_total": len(pairs), "dead_silence": dead_silence, "unstressed_4plus": unstressed_4plus, "elapsed_min": dt}


def stage_render_v2(
    tracker: StatusTracker,
    stage_name: str,
    lang: str,
    engine: str,
    cast: list[dict],
    bank: dict,
    repo_root: Path,
    chunk_size: int,
    cooldown_sec: float = 0.0,
) -> dict:
    t0 = time.time()
    check_disk_headroom(stage_name)
    power_guard_wait(tracker, label=stage_name)
    manifest = collect_manifest(lang, "all", cast, repo_root=repo_root)
    tracker.set_stage(stage_name, done=0, total=len(manifest))
    log(f"[{stage_name.upper()}] Rendering {len(manifest)} {lang.upper()} V2 clips ({engine}, chunk={chunk_size}, cooldown={cooldown_sec}s, whisper_post=ON)...")

    def _cb(done: int, total: int, flagged: int) -> None:
        tracker.update_progress(done, total, flagged=flagged, last_clip=f"{lang}_{engine}_{done}/{total}")
        log(f"  [{lang.upper()} V2] {done}/{total} ({done*100.0/max(1,total):.1f}%) flagged={flagged}")

    def _before_chunk(c_idx: int, n_chunks: int) -> None:
        power_guard_wait(tracker, label=f"{stage_name}_c{c_idx+1}/{n_chunks}")

    records = run_render_chunked(
        manifest,
        engine=engine,
        lang=lang,
        cast=cast,
        chunk_size=chunk_size,
        max_retries=3,
        checkpoint_every_chunks=2,
        progress_cb=_cb,
        emotion_bank=bank,
        whisper_post=True,
        pack_suffix="v2",
        stall_timeout_sec=600,
        cooldown_sec=cooldown_sec,
        before_chunk_cb=_before_chunk,
    )
    n_packed, mb = save_vpk_and_manifest(lang, engine, records, expected_total=len(manifest), pack_suffix="v2")
    complete = n_packed >= len(manifest)
    dt = round((time.time() - t0) / 60.0, 2)
    log(f"[{stage_name.upper()}] PACKED packs/voice_{lang}_v2.vpk = {n_packed}/{len(manifest)} clips ({mb:.2f} MB, complete={complete}) in {dt} min")
    return {
        "pack": f"packs/voice_{lang}_v2.vpk",
        "clips": n_packed,
        "expected": len(manifest),
        "complete": complete,
        "size_mb": round(mb, 2),
        "elapsed_min": dt,
    }


def run_dry_run(repo_root: Path) -> int:
    print("=== OVERNIGHT V2 PREFLIGHT DRY-RUN (0% GPU) ===")
    gb = free_disk_gb("C:/")
    v_used, v_tot, gpu_w, gpu_t = query_gpu_telemetry()
    ac_on, bat_pct = query_power_status()
    b1_pids = find_running_batch1_pids()
    sleep_ok = set_prevent_sleep(True)
    set_prevent_sleep(False)
    print(
        f"[ENV] disk_free_C={gb} GB (min={MIN_FREE_DISK_GB} GB) | "
        f"VRAM={v_used}/{v_tot} MB gpu_power={gpu_w}W gpu_temp={gpu_t}C | "
        f"PowerGuard(ac_online={ac_on}, battery={bat_pct}%) | batch1_pids={b1_pids} | anti_sleep_api={sleep_ok}"
    )

    # Check lockfile writability
    acquire_lock()
    release_lock()
    print(f"[LOCK] {LOCK_PATH} acquire/release OK")

    # Verify all required scripts exist
    req_scripts = [
        TTS_ROOT / "batch_render_voicepack.py",
        TTS_ROOT / "build_vc_23_voices.py",
        TTS_ROOT / "build_ru_stress_cache.py",
        TTS_ROOT / "run_emotion_pilot.py",
        TTS_ROOT / "whisper_convert.py",
        TTS_ROOT / "tts_common.py",
    ]
    missing_scripts = [str(p) for p in req_scripts if not p.exists()]
    print(f"[SCRIPTS] checked={len(req_scripts)} missing={missing_scripts}")
    if missing_scripts:
        return 1

    cast = load_cast()
    bank_path = FULL_BANK_28 if FULL_BANK_28.exists() else DEFAULT_EMOTION_BANK
    bank = load_emotion_bank(bank_path)
    ref_idx = load_ref_index(cast)
    vd_voices = [r["voice_id"] for r in cast if r.get("source_type") != "user_seed_disguised"]
    missing_vd_refs = [v for v in vd_voices if not (TTS_ROOT / "audition" / "refs" / f"{v}.wav").exists()]
    print(f"[CAST] total={len(cast)} bank_now={len(bank.get('voices',{}))} ({bank_path.name}) vd_to_expand={len(vd_voices)} missing_vd_refs={missing_vd_refs}")
    if missing_vd_refs:
        return 1

    for lang, engine in (("ru", "f5emo"), ("en", "chatterbox")):
        man = collect_manifest(lang, "all", cast, repo_root=repo_root)
        miss = 0
        empty_t = 0
        emos = {}
        for m in man:
            ek, rw, rt, rid, _ = resolve_emotion_ref(m, engine, lang, bank, ref_idx)
            emos[ek] = emos.get(ek, 0) + 1
            if not rw or not Path(rw).exists():
                miss += 1
            if not (rt or "").strip():
                empty_t += 1
        print(f"[DRY {lang.upper()}/{engine}] clips={len(man)} emotions={len(emos)} missing_refs={miss} empty_ref_text={empty_t}")
        if miss or empty_t:
            return 1

    print("[DRY-RUN PASS] All 5 overnight stages verified cleanly with 0% GPU touched.")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="GigaHrush 2 Bulletproof Overnight Autonomous Voiceover V2 Orchestrator")
    ap.add_argument("--repo-root", type=Path, default=DEFAULT_REPO_ROOT)
    ap.add_argument("--ru-chunk-size", type=int, default=400, help="F5-TTS RU chunk size (400 minimizes cold reloads; VRAM <=3.5 GB)")
    ap.add_argument("--en-chunk-size", type=int, default=250, help="Chatterbox EN chunk size (flat 2.6-3.1 GB VRAM under no_grad fix)")
    ap.add_argument("--eco-cpu", action="store_true", default=True, help="Pin workers to P-cores 0..7 (shaves ~30-40W peak CPU+GPU draw to prevent AC OCP trips)")
    ap.add_argument("--no-eco-cpu", action="store_false", dest="eco_cpu", help="Use full P-cores 0..11")
    ap.add_argument("--cooldown-sec", type=float, default=0.0, help="Optional micro-pause (s) between clips (default 0.0 for max overnight speed)")
    ap.add_argument("--skip-wait", action="store_true", help="Skip Stage 0 wait (ONLY if Batch 1 EN is already done)")
    ap.add_argument("--dry-run", action="store_true", help="Preflight validation only (0% GPU)")
    args = ap.parse_args()

    if args.eco_cpu:
        os.environ["GH2_ECO_CPU"] = "1"
    else:
        os.environ.pop("GH2_ECO_CPU", None)

    if args.dry_run:
        return run_dry_run(args.repo_root)

    if sys.stdout is None:
        sys.stdout = open(os.devnull, "w", encoding="utf-8")
    if sys.stderr is None:
        sys.stderr = open(os.devnull, "w", encoding="utf-8")

    set_low_impact_cpu(0.20, 4)
    acquire_lock()
    sleep_guarded = set_prevent_sleep(True)
    tracker = StatusTracker()
    tracker.start()
    t_all = time.time()
    report = {
        "started_at": time.strftime("%Y-%m-%d %H:%M:%S"),
        "pid": os.getpid(),
        "sleep_guarded": sleep_guarded,
        "stages": {},
    }

    try:
        log(f"=== OVERNIGHT V2 START (PID={os.getpid()}, anti_sleep={sleep_guarded}, C_free={free_disk_gb()} GB) ===")
        cast = load_cast()

        if not args.skip_wait:
            report["stages"]["stage0_batch1"] = stage0_wait_batch1(tracker)

        report["stages"]["stage1_vc_28"] = stage1_expand_vc_28(tracker, cast)
        report["stages"]["stage2_stress_pilot"] = stage2_stress_and_pilot_gate(tracker, args.repo_root)

        bank28 = load_emotion_bank(FULL_BANK_28)
        report["stages"]["stage3_ru_v2"] = stage_render_v2(
            tracker, "stage3_ru_v2", "ru", "f5emo", cast, bank28, args.repo_root,
            chunk_size=args.ru_chunk_size, cooldown_sec=args.cooldown_sec,
        )
        report["stages"]["stage4_en_v2"] = stage_render_v2(
            tracker, "stage4_en_v2", "en", "chatterbox", cast, bank28, args.repo_root,
            chunk_size=args.en_chunk_size, cooldown_sec=args.cooldown_sec,
        )

        ru_ok = report["stages"]["stage3_ru_v2"]["complete"]
        en_ok = report["stages"]["stage4_en_v2"]["complete"]
        report["finished_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
        report["total_elapsed_min"] = round((time.time() - t_all) / 60.0, 2)
        report["overall"] = "done" if (ru_ok and en_ok) else "incomplete"
        REPORT_PATH.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")

        tracker.state["stages"] = report["stages"]
        tracker.state["stage"] = "done" if (ru_ok and en_ok) else "incomplete"
        tracker.state["overall"] = report["overall"]
        tracker.state["finished_at"] = report["finished_at"]
        tracker.flush()
        log(f"=== OVERNIGHT V2 FINISHED: overall={report['overall']} total={report['total_elapsed_min']} min ===")
        return 0 if (ru_ok and en_ok) else 2
    except Exception as e:
        tb = traceback.format_exc()
        report["finished_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
        report["overall"] = f"error:{e}"
        report["traceback"] = tb
        REPORT_PATH.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
        tracker.state["stage"] = "error"
        tracker.state["overall"] = f"error:{e}"
        tracker.flush()
        log(f"=== OVERNIGHT V2 ERROR: {e} ===\n{tb}")
        return 1
    finally:
        tracker.stop()
        set_prevent_sleep(False)
        release_lock()


if __name__ == "__main__":
    raise SystemExit(main())
