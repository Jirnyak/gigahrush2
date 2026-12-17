"""Step 1 of blind ASR test: dump (id, voice, text, ogg) for every already-rendered clip of a language.
Run with the MAIN python (it imports batch_render_voicepack). Output: asr_manifest_<lang>.json"""
import json
import sys
from pathlib import Path

sys.path.insert(0, r"C:\AI_Models\TTS")
from batch_render_voicepack import CACHE_DIR, cache_key_for, collect_manifest
from tts_common import DEFAULT_REPO_ROOT, load_cast

lang = sys.argv[1]
engine = "f5emo" if lang == "ru" else "chatterbox"
cast = load_cast()
man = collect_manifest(lang, "all", cast, repo_root=DEFAULT_REPO_ROOT)
rows = []
for it in man:
    h = cache_key_for(it, engine, lang)
    p = CACHE_DIR / lang / engine / f"{it['id']}_{h}.ogg"
    if p.exists() and p.stat().st_size > 512:
        rows.append({"id": it["id"], "voice_id": it["voice_id"], "situation": it.get("situation", ""),
                     "text": it["text"], "ogg": str(p)})
out = Path(rf"C:\AI_Models\TTS\audition\asr_manifest_{lang}.json")
out.write_text(json.dumps(rows, ensure_ascii=False), encoding="utf-8")
print(f"{lang}: manifest={len(man)} rendered={len(rows)} -> {out}")
