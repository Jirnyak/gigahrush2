"""
Build & audit C:/AI_Models/TTS/ru_stress_cache.json incrementally for ALL Russian voiceover texts:
  - speech_lines.csv + dialogue_nodes.csv + samosbor_pa_lines.csv
  - all 28 neutral ref_text strings
  - all 51 Russian owner-acted emotion ref_text strings (user_emotion_refs/transcripts.json)

Features:
  - Incremental: only invokes RUAccent turbo3.1 for lines missing from cache (or when --force).
  - Always re-applies `_clean_f5_ru_stresses()` to cached entries so new RU_F5_CUSTOM_DICT rules
    take effect immediately in <1s without re-running ONNX on 3,500+ unchanged lines.
  - Supports `--ecores` (affinity 0xF0000, IDLE priority, 0% GPU) for background runs alongside GPU renders.
"""
import argparse
import ctypes
import json
import os
import re
import sys
import time
from collections import Counter
from pathlib import Path

os.environ["OMP_NUM_THREADS"] = "4"
os.environ["MKL_NUM_THREADS"] = "4"
sys.path.insert(0, r"C:\AI_Models\TTS")

from batch_render_voicepack import collect_manifest, load_ref_index
from tts_common import (
    DEFAULT_REPO_ROOT,
    RU_F5_CUSTOM_DICT,
    TTS_ROOT,
    _clean_f5_ru_stresses,
    load_cast,
    set_low_impact_cpu,
)

EMOTION_TRANSCRIPTS = TTS_ROOT / "user_emotion_refs" / "transcripts.json"

DOMAIN_WATCH = {
    "переход", "перехода", "переходе", "переходу", "переходом",
    "обком", "обкома", "обкоме", "обкому",
    "партком", "парткома", "парткоме", "парткому",
    "щитовая", "щитовой", "щитовую",
    "стояк", "стояка", "стояке", "стояку", "стояки",
    "макарыч", "макарыча", "макарычем",
    "патроны", "патронов", "патронам",
    "самосбор", "самосбора", "самосборе", "самосбором",
    "хрущи", "хрущей", "хрущах", "хруща", "гигахрущ", "гигахруща",
    "блокнет", "блокнета", "блокнете", "хрущнет",
    "криосвод", "криосвода", "криосводе",
    "паёк", "пайка", "пайку", "пайки", "пайков",
    "засов", "засова", "засове", "засовы",
    "замок", "замка", "замке", "замки", "замков",
    "шлюз", "шлюза", "шлюзе", "шлюзы", "шлюзов",
    "пропуск", "пропуска", "пропуску", "пропусков",
    "приказ", "приказа", "приказу", "приказы",
    "отсек", "отсека", "отсеке", "отсеки", "отсеков",
    "наряд", "наряда", "наряде", "наряды",
    "гудок", "гудка", "гудку", "гудке",
    "герма", "герму", "герме", "гермодверь", "гермодвери", "гермодверью",
    "комендатура", "комендатуры", "комендатуре", "комендатуру",
    "дежурка", "дежурке", "дежурку", "дежурной",
    "талон", "талона", "талоны", "талонов",
    "вещмешок", "вещмешка", "вещмешке",
    "сухпай", "сухпая", "сухпаи", "тушёнка", "тушёнку", "тушенка", "тушенку",
    "кипяток", "кипятка", "кипятку",
    "санчасть", "санчасти", "санпост", "санпоста", "медпост", "медпоста",
    "пролёт", "пролёта", "пролета", "пролёте", "пролете",
    "клапан", "клапана", "вентиль", "вентиля", "маховик", "маховика",
    "задвижка", "задвижку", "задвижки", "рубильник", "рубильника",
    "щиток", "щитка", "щитке", "подъезд", "подъезда", "подъезде",
    "переборка", "переборке", "переборку", "тамбур", "тамбура", "тамбуре",
    "ликвидатор", "ликвидаторы", "ликвидаторов", "культист", "культисты", "культистов",
    "спецотдел", "спецотдела", "спецпропуск", "спецпаёк", "спецспирт",
}


def _pin_ecores(mask: int = 0xF0000) -> None:
    if os.name != "nt":
        return
    try:
        k32 = ctypes.windll.kernel32
        k32.GetCurrentProcess.restype = ctypes.c_void_p
        k32.SetPriorityClass.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        k32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        h = k32.GetCurrentProcess()
        k32.SetPriorityClass(h, 0x00000040)
        k32.SetProcessAffinityMask(h, mask)
    except Exception:
        pass


def _clean_line(t: str) -> str:
    c = re.sub(r"\s+", " ", (t or "").strip()).replace("—", ", ").replace("–", ", ")
    return re.sub(r"\s+,", ",", c)


def main() -> int:
    ap = argparse.ArgumentParser(description="Incremental RUAccent turbo3.1 stress cache builder & domain auditor")
    ap.add_argument("--repo-root", type=Path, default=DEFAULT_REPO_ROOT)
    ap.add_argument("--ecores", action="store_true", help="Pin to E-cores (0xF0000, IDLE priority)")
    ap.add_argument("--force", action="store_true", help="Re-run RUAccent on all lines, ignoring cached entries")
    args = ap.parse_args()

    if args.ecores:
        _pin_ecores(0xF0000)
        print("[STRESS] Pinned to E-cores (0xF0000, IDLE priority, 0% GPU)", flush=True)
    else:
        used_c, tot_c = set_low_impact_cpu(keep_free_frac=0.30, torch_threads=4)
        print(f"[STRESS] CPU affinity={used_c}/{tot_c} cores, ORT intra_op=4", flush=True)

    cast = load_cast()
    manifest = collect_manifest("ru", "all", cast, repo_root=args.repo_root)
    ref_idx = load_ref_index(cast)

    texts: list[tuple[str, str]] = []
    seen: set[str] = set()

    def _add(t: str) -> None:
        c = _clean_line(t)
        if c and c not in seen:
            seen.add(c)
            texts.append((t, c))

    for it in manifest:
        _add(it["text"])
    for v in ref_idx.values():
        _add(v["ref_text"])
    if EMOTION_TRANSCRIPTS.exists():
        tr = json.loads(EMOTION_TRANSCRIPTS.read_text(encoding="utf-8"))
        for v in tr.values():
            if v.get("lang") == "ru":
                _add(v.get("full_text", ""))
                _add(v.get("f5_text", ""))

    out_path = TTS_ROOT / "ru_stress_cache.json"
    cache = json.loads(out_path.read_text(encoding="utf-8")) if out_path.exists() else {}

    need_run = [pair for pair in texts if args.force or pair[1] not in cache]
    print(f"[STRESS] unique_lines={len(texts)} cached={len(texts)-len(need_run)} to_accent={len(need_run)}", flush=True)

    acc = None
    if need_run:
        import onnxruntime as ort
        _orig_sess = ort.InferenceSession.__init__

        def _throttled_sess_init(self, path_or_bytes, sess_options=None, providers=None, **kwargs):
            if sess_options is None:
                sess_options = ort.SessionOptions()
            sess_options.intra_op_num_threads = 4
            sess_options.inter_op_num_threads = 1
            return _orig_sess(self, path_or_bytes, sess_options=sess_options, providers=providers, **kwargs)

        ort.InferenceSession.__init__ = _throttled_sess_init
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

    t1 = time.time()
    multi_plus = []
    unstressed_multi_syl = []
    domain_forms: dict[str, Counter] = {}
    vowels = set("аеёиоуыэюяАЕЁИОУЫЭЮЯ")
    newly_accented = 0
    last_ckpt = 0

    for i, (orig, clean) in enumerate(texts):
        if (not args.force) and clean in cache:
            final = _clean_f5_ru_stresses(cache[clean])
        else:
            try:
                raw_acc = acc.process_all(clean)
            except Exception:
                raw_acc = clean
            final = _clean_f5_ru_stresses(raw_acc)
            newly_accented += 1
        cache[orig] = final
        cache[clean] = final

        for tok in re.findall(r"[А-Яа-яЁё+]+(?:-[А-Яа-яЁё+]+)*", final):
            bare = tok.replace("+", "")
            bl = bare.lower()
            if bl in DOMAIN_WATCH:
                domain_forms.setdefault(bl, Counter())[tok.lower()] += 1
            if tok.count("+") >= 2:
                multi_plus.append(tok.lower())
            if sum(1 for ch in bare if ch in vowels) >= 2 and "+" not in tok and "ё" not in bl and len(bare) >= 4:
                unstressed_multi_syl.append(bl)

        if newly_accented - last_ckpt >= 250:
            last_ckpt = newly_accented
            tmp = out_path.with_suffix(".tmp")
            tmp.write_text(json.dumps(cache, ensure_ascii=False, indent=2), encoding="utf-8")
            tmp.replace(out_path)
            print(f"  [STRESS] +{newly_accented}/{len(need_run)} ({time.time()-t1:.1f}s)", flush=True)

    tmp = out_path.with_suffix(".tmp")
    tmp.write_text(json.dumps(cache, ensure_ascii=False, indent=2), encoding="utf-8")
    tmp.replace(out_path)

    # Flag any domain word with multiple stress variants or missing stress
    domain_issues = {}
    for w, cnts in sorted(domain_forms.items()):
        keys = list(cnts.keys())
        has_unstressed = any(("+" not in k and "ё" not in k and sum(1 for ch in k if ch in vowels) >= 2) for k in keys)
        if len(keys) > 1 or has_unstressed:
            domain_issues[w] = dict(cnts)

    audit = {
        "unique_lines": len(texts),
        "newly_accented": newly_accented,
        "elapsed_sec": round(time.time() - t1, 2),
        "multi_plus_total": len(multi_plus),
        "multi_plus_top40": Counter(multi_plus).most_common(40),
        "unstressed_2plus_syllable_total": len(unstressed_multi_syl),
        "unstressed_2plus_syllable_top60": Counter(unstressed_multi_syl).most_common(60),
        "domain_watch_found": len(domain_forms),
        "domain_issues": domain_issues,
        "domain_all": {k: dict(v) for k, v in sorted(domain_forms.items())},
    }
    audit_path = TTS_ROOT / "ru_stress_audit.json"
    audit_path.write_text(json.dumps(audit, ensure_ascii=False, indent=2), encoding="utf-8")
    print(
        f"[STRESS] DONE {len(texts)} lines (+{newly_accented} new) in {time.time()-t1:.1f}s | "
        f"multi_plus={len(multi_plus)} unstressed_2+={len(unstressed_multi_syl)} domain_issues={len(domain_issues)}",
        flush=True,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
