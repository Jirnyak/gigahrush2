"""
Build & audit C:/AI_Models/TTS/ru_stress_cache.json for ALL Russian voiceover texts
(+ all 28 ref_text strings) in one CPU-throttled RUAccent turbo3.1 pass.
Leaves >=30% CPU free for Windows/network via BELOW_NORMAL + affinity + 4 ORT threads,
and checkpoints every 250 lines so it resumes cleanly if interrupted.
"""
import json
import os
import re
import time
from collections import Counter
from pathlib import Path

os.environ["OMP_NUM_THREADS"] = "4"
os.environ["MKL_NUM_THREADS"] = "4"

import sys
sys.path.insert(0, r"C:\AI_Models\TTS")

import onnxruntime as ort
_orig_sess = ort.InferenceSession.__init__


def _throttled_sess_init(self, path_or_bytes, sess_options=None, providers=None, **kwargs):
    if sess_options is None:
        sess_options = ort.SessionOptions()
    sess_options.intra_op_num_threads = 4
    sess_options.inter_op_num_threads = 1
    return _orig_sess(self, path_or_bytes, sess_options=sess_options, providers=providers, **kwargs)


ort.InferenceSession.__init__ = _throttled_sess_init

from batch_render_voicepack import collect_manifest, load_ref_index
from tts_common import (
    DEFAULT_REPO_ROOT,
    RU_F5_CUSTOM_DICT,
    TTS_ROOT,
    _clean_f5_ru_stresses,
    load_cast,
    set_low_impact_cpu,
)


def main() -> int:
    used_c, tot_c = set_low_impact_cpu(keep_free_frac=0.30, torch_threads=4)
    print(f"[STRESS] CPU affinity={used_c}/{tot_c} cores, ORT intra_op=4, BELOW_NORMAL", flush=True)
    t0 = time.time()
    from ruaccent import RUAccent

    acc = RUAccent()
    acc.load(
        omograph_model_size="turbo3.1",
        use_dictionary=True,
        custom_dict=RU_F5_CUSTOM_DICT,
        tiny_mode=False,
    )
    print(f"[STRESS] Loaded RUAccent turbo3.1 in {time.time() - t0:.2f}s", flush=True)

    cast = load_cast()
    manifest = collect_manifest("ru", "all", cast, repo_root=DEFAULT_REPO_ROOT)
    ref_idx = load_ref_index(cast)

    texts = []
    seen = set()
    for it in manifest:
        t = it["text"]
        c = re.sub(r"\s+", " ", t.strip()).replace("—", ", ").replace("–", ", ")
        c = re.sub(r"\s+,", ",", c)
        if c and c not in seen:
            seen.add(c)
            texts.append((t, c))
    for v in ref_idx.values():
        t = v["ref_text"]
        c = re.sub(r"\s+", " ", t.strip()).replace("—", ", ").replace("–", ", ")
        c = re.sub(r"\s+,", ",", c)
        if c and c not in seen:
            seen.add(c)
            texts.append((t, c))

    out_path = TTS_ROOT / "ru_stress_cache.json"
    cache = json.loads(out_path.read_text(encoding="utf-8")) if out_path.exists() else {}

    t1 = time.time()
    multi_plus = []
    unstressed_multi_syl = []
    vowels = set("аеёиоуыэюяАЕЁИОУЫЭЮЯ")

    for i, (orig, clean) in enumerate(texts):
        if clean in cache:
            final = _clean_f5_ru_stresses(cache[clean])
        else:
            try:
                raw_acc = acc.process_all(clean)
            except Exception:
                raw_acc = clean
            final = _clean_f5_ru_stresses(raw_acc)
        cache[orig] = final
        cache[clean] = final

        for tok in re.findall(r"[А-Яа-яЁё+]+(?:-[А-Яа-яЁё+]+)*", final):
            if tok.count("+") >= 2:
                multi_plus.append(tok)
            bare = tok.replace("+", "")
            vcount = sum(1 for ch in bare if ch in vowels)
            if vcount >= 2 and "+" not in tok and "ё" not in bare.lower():
                unstressed_multi_syl.append(tok)

        if (i + 1) % 250 == 0:
            out_path.write_text(json.dumps(cache, ensure_ascii=False, indent=2), encoding="utf-8")
            print(f"  [STRESS] {i+1}/{len(texts)} ({time.time()-t1:.1f}s)", flush=True)

    out_path.write_text(json.dumps(cache, ensure_ascii=False, indent=2), encoding="utf-8")
    audit = {
        "unique_lines": len(texts),
        "elapsed_sec": round(time.time() - t1, 2),
        "multi_plus_total": len(multi_plus),
        "multi_plus_top40": Counter(multi_plus).most_common(40),
        "unstressed_2plus_syllable_total": len(unstressed_multi_syl),
        "unstressed_2plus_syllable_top40": Counter(unstressed_multi_syl).most_common(40),
    }
    audit_path = TTS_ROOT / "ru_stress_audit.json"
    audit_path.write_text(json.dumps(audit, ensure_ascii=False, indent=2), encoding="utf-8")
    print(
        f"[STRESS] DONE {len(texts)} lines in {time.time()-t1:.1f}s -> {out_path.name} "
        f"(multi_plus={len(multi_plus)}, unstressed_multi={len(unstressed_multi_syl)})",
        flush=True,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
