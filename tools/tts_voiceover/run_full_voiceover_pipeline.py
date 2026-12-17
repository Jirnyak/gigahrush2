"""
GigaHrush 2 — Unattended Survivable Full Voiceover Production Pipeline (RU + EN).

Runs completely detached (WMI Win32_Process + pythonw.exe) so closing/restarting Antigravity
NEVER kills the render. 100% resumable after reboot via SHA256 render_cache.

Stages:
  1. Generate ALL 28 actor reference voices (23 alien Qwen3-VoiceDesign + 5 disguised owner seeds) & refresh index.html.
  2. Render ALL 3,413 Russian clips (speech + dialogue + 72 Samosbor PA/radio) via F5-TTS RU Emotional (MIT)
     + RUAccent turbo3.1 + 135-word GigaHrush stress dict -> pack voice_ru.vpk + 72 PA DSP previews.
  3. Render ALL 3,413 English clips (speech + dialogue + 72 Samosbor PA/radio) via Chatterbox Multilingual V3 (MIT)
     -> pack voice_en.vpk + 72 PA DSP previews.
"""
import json
import os
import subprocess
import sys
import time
import traceback
from pathlib import Path

sys.path.insert(0, r"C:\AI_Models\TTS")
from batch_render_voicepack import (
    CACHE_SCHEMA_VER,
    collect_manifest,
    run_render_chunked,
    save_vpk_and_manifest,
)
from tts_common import DEFAULT_REPO_ROOT, TTS_ROOT, load_cast, set_low_impact_cpu

LOG_PATH = TTS_ROOT / "production.log"
STATUS_PATH = TTS_ROOT / "production_status.json"
CREATE_NO_WINDOW = (0x08000000 | 0x00004000) if os.name == "nt" else 0
PY_MAIN = r"C:\Users\Admin\AppData\Local\Programs\Python\Python313\python.exe"


def log(msg: str) -> None:
    ts = time.strftime("%Y-%m-%d %H:%M:%S")
    line = f"[{ts}] {msg}"
    with LOG_PATH.open("a", encoding="utf-8") as f:
        f.write(line + "\n")


def write_status(state: dict) -> None:
    state["updated_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
    tmp = STATUS_PATH.with_suffix(".tmp")
    tmp.write_text(json.dumps(state, ensure_ascii=False, indent=2), encoding="utf-8")
    tmp.replace(STATUS_PATH)


def main() -> int:
    if sys.stdout is None:
        sys.stdout = open(os.devnull, "w", encoding="utf-8")
    if sys.stderr is None:
        sys.stderr = open(os.devnull, "w", encoding="utf-8")
    set_low_impact_cpu(0.20, 4)

    state = {
        "pid": os.getpid(),
        "schema": CACHE_SCHEMA_VER,
        "started_at": time.strftime("%Y-%m-%d %H:%M:%S"),
        "stage": "init",
        "overall": "running",
        "refs_ready": 0,
        "refs_total": 28,
        "ru": {"engine": "f5emo", "done": 0, "total": 0, "flagged": 0, "vpk_clips": 0, "vpk_mb": 0.0},
        "en": {"engine": "chatterbox", "done": 0, "total": 0, "flagged": 0, "vpk_clips": 0, "vpk_mb": 0.0},
    }
    write_status(state)
    log(f"=== START FULL GIGAHRUSH 2 VOICEOVER PRODUCTION (PID={os.getpid()}, schema={CACHE_SCHEMA_VER}) ===")

    try:
        # STAGE 1: Ensure all 28 actor reference voices exist (23 VoiceDesign + 5 disguised seeds)
        state["stage"] = "stage1_refs_28"
        write_status(state)
        log("[STAGE 1/3] Generating all 28 actor reference voices via Qwen3-1.7B-VoiceDesign...")
        t0 = time.time()
        r1 = subprocess.run(
            [PY_MAIN, str(TTS_ROOT / "audition_shootout.py"), "--stage", "refs"],
            creationflags=CREATE_NO_WINDOW,
            capture_output=True,
            text=True,
        )
        if r1.returncode != 0:
            log(f"[STAGE 1 ERR] rc={r1.returncode}\n{r1.stderr[-1500:]}")
            raise RuntimeError(f"Stage 1 refs failed rc={r1.returncode}")
        for ln in (r1.stdout or "").splitlines():
            if "VoiceDesign" in ln or "[REF]" in ln:
                log("  " + ln.strip())

        refs_count = len(list((TTS_ROOT / "audition" / "refs").glob("*.wav")))
        state["refs_ready"] = refs_count
        write_status(state)
        log(f"[STAGE 1/3] DONE: {refs_count}/28 reference voices ready in {time.time()-t0:.1f}s")

        # Refresh index.html with all 28 reference players
        subprocess.run(
            [PY_MAIN, str(TTS_ROOT / "audition_shootout.py"), "--stage", "html"],
            creationflags=CREATE_NO_WINDOW,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )

        cast = load_cast()

        # STAGE 2: Full Russian Voiceover via F5-TTS RU Emotional (MIT) + RUAccent turbo3.1
        state["stage"] = "stage2_ru_f5emo"
        ru_manifest = collect_manifest("ru", "all", cast, repo_root=DEFAULT_REPO_ROOT)
        state["ru"]["total"] = len(ru_manifest)
        write_status(state)
        log(f"[STAGE 2/3] Rendering RU ({len(ru_manifest)} clips) via F5-TTS RU Emotional (MIT) + turbo3.1...")
        t_ru = time.time()

        def ru_progress(done: int, total: int, flagged: int) -> None:
            state["ru"]["done"] = done
            state["ru"]["total"] = total
            state["ru"]["flagged"] = flagged
            write_status(state)
            log(f"  [RU PROGRESS] {done}/{total} ({done*100.0/max(1,total):.1f}%) flagged={flagged}")

        ru_records = run_render_chunked(
            ru_manifest,
            engine="f5emo",
            lang="ru",
            cast=cast,
            chunk_size=300,
            max_retries=3,
            checkpoint_every_chunks=2,
            progress_cb=ru_progress,
        )
        n_ru, mb_ru = save_vpk_and_manifest("ru", "f5emo", ru_records, expected_total=len(ru_manifest))
        state["ru"]["done"] = n_ru
        state["ru"]["vpk_clips"] = n_ru
        state["ru"]["vpk_mb"] = round(mb_ru, 2)
        write_status(state)
        log(f"[STAGE 2/3] DONE RU: voice_ru.vpk = {n_ru}/{len(ru_manifest)} clips, {mb_ru:.2f} MB in {(time.time()-t_ru)/60:.1f} min")

        # STAGE 3: Full English Voiceover via Chatterbox Multilingual V3 (MIT)
        state["stage"] = "stage3_en_chatterbox"
        en_manifest = collect_manifest("en", "all", cast, repo_root=DEFAULT_REPO_ROOT)
        state["en"]["total"] = len(en_manifest)
        write_status(state)
        log(f"[STAGE 3/3] Rendering EN ({len(en_manifest)} clips) via Chatterbox Multilingual V3 (MIT)...")
        t_en = time.time()

        def en_progress(done: int, total: int, flagged: int) -> None:
            state["en"]["done"] = done
            state["en"]["total"] = total
            state["en"]["flagged"] = flagged
            write_status(state)
            log(f"  [EN PROGRESS] {done}/{total} ({done*100.0/max(1,total):.1f}%) flagged={flagged}")

        en_records = run_render_chunked(
            en_manifest,
            engine="chatterbox",
            lang="en",
            cast=cast,
            chunk_size=60,
            max_retries=3,
            checkpoint_every_chunks=4,
            progress_cb=en_progress,
        )
        n_en, mb_en = save_vpk_and_manifest("en", "chatterbox", en_records, expected_total=len(en_manifest))
        state["en"]["done"] = n_en
        state["en"]["vpk_clips"] = n_en
        state["en"]["vpk_mb"] = round(mb_en, 2)
        ru_ok = n_ru >= len(ru_manifest)
        en_ok = n_en >= len(en_manifest)
        if ru_ok and en_ok:
            state["stage"] = "done"
            state["overall"] = "done"
            state["finished_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
            write_status(state)
            log(f"[STAGE 3/3] DONE EN: voice_en.vpk = {n_en}/{len(en_manifest)} clips, {mb_en:.2f} MB in {(time.time()-t_en)/60:.1f} min")
            log("=== ALL GIGAHRUSH 2 VOICEOVER PACKS COMPLETE ===")
            return 0
        state["stage"] = "incomplete"
        state["overall"] = f"incomplete:ru={n_ru}/{len(ru_manifest)},en={n_en}/{len(en_manifest)}"
        state["finished_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
        write_status(state)
        log(f"[INCOMPLETE] RU={n_ru}/{len(ru_manifest)} EN={n_en}/{len(en_manifest)} — NOT marking done!")
        return 2
    except Exception as e:
        state["overall"] = f"error:{e}"
        write_status(state)
        log(f"=== PIPELINE ERROR: {e} ===\n{traceback.format_exc()}")
        return 1


if __name__ == "__main__":
    sys.exit(main())
