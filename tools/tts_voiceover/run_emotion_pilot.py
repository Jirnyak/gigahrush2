"""
GigaHrush 2 — Short Emotional V2 A/B Pilot (50 clips RU + EN on 5 disguised seed voices).

Compares Batch 1 (flat single neutral ref, v3_t31) vs Batch 2 (102-phrase emotional bank
v4_emo with fnv1a64 % 3 rotation + V2 HP280Hz whisper blend on HIDE/FEAR) and generates an
interactive side-by-side listening page:
  C:/AI_Models/TTS/audition/emotion_v2_pilot/index.html

Usage (run ONLY after PID 13092 finishes voice_en.vpk 3461/3461!):
  Dry-run (0 GPU, validates selection & cache lookup):
    python run_emotion_pilot.py --dry-run
  Render 50-clip RU + EN A/B pilot (~4-5 min on RTX 3060):
    python run_emotion_pilot.py
"""
import argparse
import html
import json
import shutil
import sys
import time
from pathlib import Path

sys.path.insert(0, r"C:\AI_Models\TTS")
from batch_render_voicepack import (
    CACHE_DIR,
    DEFAULT_EMOTION_BANK,
    cache_key_for,
    classify_emotion_key,
    collect_manifest,
    load_emotion_bank,
    load_ref_index,
    resolve_emotion_ref,
    run_render_chunked,
)
from tts_common import DEFAULT_REPO_ROOT, TTS_ROOT, load_cast

PILOT_DIR = TTS_ROOT / "audition" / "emotion_v2_pilot"
SEED_VOICES = ("liq_m_cmd", "sci_m_nervous", "cul_m_hush", "wld_m_raspy", "pa_soviet_announcer")
TARGET_EMOTIONS = (
    "question", "shout", "command", "panic", "fear", "whisper",
    "pain", "aftermath", "sleepy", "hunger", "thirst", "relief",
    "work", "pa", "hypnotic", "threat", "neutral",
)


def pick_pilot_clips(manifest: list[dict], per_lang: int = 25) -> list[dict]:
    """Select diverse clips across all 5 seed voices and as many of the 17 emotions as possible."""
    by_voice = [m for m in manifest if m["voice_id"] in SEED_VOICES and 18 <= len(m["text"]) <= 120]
    picked = []
    seen_ids = set()

    # Pass 1: at least one clip per emotion key across the 5 seed voices
    for emo in TARGET_EMOTIONS:
        for m in by_voice:
            if m["id"] in seen_ids:
                continue
            if classify_emotion_key(m) == emo:
                picked.append(m)
                seen_ids.add(m["id"])
                break
        if len(picked) >= per_lang:
            return picked[:per_lang]

    # Pass 2: balance voices & add extra ? / HIDE / COMBAT / FEAR takes to test fnv1a64 % 3 rotation
    priority_emos = ("question", "whisper", "fear", "shout", "command", "pain", "hypnotic", "pa")
    for emo in priority_emos:
        for vid in SEED_VOICES:
            if len(picked) >= per_lang:
                return picked[:per_lang]
            for m in by_voice:
                if m["id"] in seen_ids or m["voice_id"] != vid:
                    continue
                if classify_emotion_key(m) == emo:
                    picked.append(m)
                    seen_ids.add(m["id"])
                    break

    # Pass 3: fill any remaining slots
    for m in by_voice:
        if len(picked) >= per_lang:
            break
        if m["id"] not in seen_ids:
            picked.append(m)
            seen_ids.add(m["id"])
    return picked[:per_lang]


def build_ab_html(pairs: list[dict], out_dir: Path) -> Path:
    rows = []
    for p in pairs:
        old_rel = Path(p["old_file"]).name if p.get("old_file") else ""
        new_rel = Path(p["new_file"]).name if p.get("new_file") else ""
        old_tag = f"<audio controls src='{html.escape(old_rel)}'></audio>" if old_rel else "<i>нет в v3 кэше</i>"
        new_tag = f"<audio controls src='{html.escape(new_rel)}'></audio>" if new_rel else "<i>не срендерено</i>"
        rows.append(
            f"<tr>"
            f"<td><code>{html.escape(p['lang'].upper())}</code><br><b>{html.escape(p['voice_id'])}</b></td>"
            f"<td><code>{html.escape(p['situation'])}</code> → <b style='color:#7ee787'>{html.escape(p['emotion_key'])}</b><br>"
            f"<small>{html.escape(p['ref_id'])}</small></td>"
            f"<td>{html.escape(p['text'])}</td>"
            f"<td>{old_tag}</td>"
            f"<td>{new_tag}</td>"
            f"</tr>"
        )
    doc = f"""<!doctype html>
<html lang="ru"><head><meta charset="utf-8"><title>GigaHrush 2 — Emotion V2 A/B Pilot ({len(pairs)} clips)</title>
<style>
body{{background:#101214;color:#e6edf3;font-family:Segoe UI,system-ui,sans-serif;margin:20px}}
table{{border-collapse:collapse;width:100%}}
th,td{{border:1px solid #2b3138;padding:8px 10px;text-align:left;vertical-align:top}}
th{{background:#161b22;position:sticky;top:0}}
audio{{height:32px;width:230px}}
small{{color:#8b949e}}
</style></head><body>
<h1>GigaHrush 2 — Emotion Pipeline V2 Pilot (Old flat v3_t31 vs New 102-ref v4_emo)</h1>
<p>Сгенерировано: {time.strftime('%Y-%m-%d %H:%M:%S')} · Пар: {len(pairs)} (RU F5-TTS + EN Chatterbox V3, 5 голосов-семян, ротация <code>fnv1a64 % 3</code>, V2 HP280Hz whisper blend).</p>
<table>
<tr><th>Язык / Голос</th><th>Ситуация → Эмоция / Реф</th><th>Реплика</th><th>Batch 1 (Flat v3_t31)</th><th>Batch 2 (Emotion V2)</th></tr>
{''.join(rows)}
</table></body></html>"""
    idx = out_dir / "index.html"
    idx.write_text(doc, encoding="utf-8")
    return idx


def main() -> int:
    ap = argparse.ArgumentParser(description="50-clip RU + EN Emotion V2 A/B Pilot")
    ap.add_argument("--per-lang", type=int, default=25, help="Clips per language (default 25 RU + 25 EN = 50)")
    ap.add_argument("--emotion-bank", type=Path, default=DEFAULT_EMOTION_BANK)
    ap.add_argument("--no-whisper-post", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    cast = load_cast()
    bank = load_emotion_bank(args.emotion_bank)
    ref_index = load_ref_index(cast)
    PILOT_DIR.mkdir(parents=True, exist_ok=True)

    plan = []
    for lang, engine in (("ru", "f5emo"), ("en", "chatterbox")):
        manifest = collect_manifest(lang, "all", cast, repo_root=DEFAULT_REPO_ROOT)
        picked = pick_pilot_clips(manifest, per_lang=args.per_lang)
        emos = {}
        for m in picked:
            ek, rw, rt, rid, from_b = resolve_emotion_ref(m, engine, lang, bank, ref_index)
            emos[ek] = emos.get(ek, 0) + 1
            assert from_b and Path(rw).exists() and rt.strip(), f"Bad bank ref for {m['id']}: {rw}"
        print(f"[PILOT {lang.upper()}/{engine}] picked={len(picked)} emotions({len(emos)})={dict(sorted(emos.items()))}", flush=True)
        plan.append((lang, engine, picked))

    if args.dry_run:
        print("[PILOT DRY-RUN] 0 GPU touched; all 50 pilot clips resolved cleanly from 510-ref bank.")
        return 0

    pairs = []
    for lang, engine, picked in plan:
        records = run_render_chunked(
            picked,
            engine=engine,
            lang=lang,
            cast=cast,
            chunk_size=len(picked),
            max_retries=3,
            checkpoint_every_chunks=0,
            emotion_bank=bank,
            whisper_post=(not args.no_whisper_post),
        )
        by_id = {r["id"]: r for r in records}
        for m in picked:
            old_hash = cache_key_for(m, engine, lang, ref_id=None)
            old_ogg = CACHE_DIR / lang / engine / f"{m['id']}_{old_hash}.ogg"
            rec = by_id.get(m["id"])
            new_ogg = Path(rec["ogg_path"]) if rec else None

            old_dst = PILOT_DIR / f"{lang}_{m['id']}_old.ogg"
            new_dst = PILOT_DIR / f"{lang}_{m['id']}_new.ogg"
            if old_ogg.exists():
                shutil.copy2(old_ogg, old_dst)
            if new_ogg and new_ogg.exists():
                shutil.copy2(new_ogg, new_dst)
            ek, _, _, rid, _ = resolve_emotion_ref(m, engine, lang, bank, ref_index)
            pairs.append({
                "lang": lang,
                "id": m["id"],
                "voice_id": m["voice_id"],
                "situation": m["situation"],
                "emotion_key": ek,
                "ref_id": rid,
                "text": m["text"],
                "old_file": str(old_dst) if old_dst.exists() else "",
                "new_file": str(new_dst) if new_dst.exists() else "",
            })

    (PILOT_DIR / "pilot_manifest.json").write_text(json.dumps(pairs, ensure_ascii=False, indent=2), encoding="utf-8")
    idx = build_ab_html(pairs, PILOT_DIR)
    print(f"[PILOT DONE] {len(pairs)} A/B pairs -> {idx}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
