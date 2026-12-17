import sys
import numpy as np
import pandas as pd

pd.set_option("display.width", 250)
pd.set_option("display.max_columns", 40)
AUD = r"C:\AI_Models\TTS\audition"
ORDER = ["SLEEP", "HIDE", "AFTER", "AMBIENT", "HUNGER", "THIRST", "WORK", "SOCIAL", "FEAR", "WOUNDED", "COMBAT", "FOG"]
RANK = {s: i for i, s in enumerate(ORDER)}
M = ["f0_range_st", "f0_std_st", "f0_wobble", "dyn_db", "cps", "lufs", "centroid_hz", "hnr_db", "pause_frac"]

dfs = {}
for lang in sys.argv[1:]:
    d = pd.read_csv(rf"{AUD}\prosody_{lang}.csv", encoding="utf-8-sig")
    d["lang"] = lang
    d["rank"] = d["situation"].map(RANK)
    dfs[lang] = d
    print(f"\n===== {lang.upper()}  n={len(d)}  voices={d.voice_id.nunique()}  situations={d.situation.nunique()}")
    g = d.groupby("situation")[M + ["dur"]].median().round(2)
    g["n"] = d.groupby("situation").size()
    print(g.reindex([s for s in ORDER if s in g.index]).to_string())

    # within-voice Spearman (removes cast/voice confound): demean each metric by voice, correlate with arousal rank
    rows = []
    for m in M:
        dd = d[["voice_id", "rank", m]].dropna().copy()
        dd[m] = dd[m] - dd.groupby("voice_id")[m].transform("mean")
        rows.append((m, round(dd["rank"].corr(dd[m], method="spearman"), 3)))
    print("\nwithin-voice Spearman vs intended arousal rank (SLEEP..FOG); +1 = perfectly follows intent:")
    print("  " + "  ".join(f"{m}={r:+.2f}" for m, r in rows))

    ok = d[(d.dur >= 2.0) & d.f0_std_st.notna()]
    mono = ok[(ok.f0_std_st < 2.0) | (ok.f0_wobble < 0.25)]
    print(f"\nflat/monotone clips (dur>=2s, f0_std<2st or wobble<0.25st/frame): {len(mono)}/{len(ok)} = {100*len(mono)/max(1,len(ok)):.1f}%")
    print("  f0_std_st quantiles p5/p25/p50/p75/p95:", ok.f0_std_st.quantile([.05, .25, .5, .75, .95]).round(2).tolist())
    print("  by voice, % flat:", (mono.groupby('voice_id').size() / ok.groupby('voice_id').size() * 100).round(0).dropna().sort_values(ascending=False).head(8).to_dict())

    print("\nfinal F0 slope (st/s, last 30% voiced) by end punctuation  [? should be > 0, . should be < 0]:")
    print(d.groupby("punct")["end_slope_st_s"].agg(["median", "mean", "count"]).round(2).to_string())

    vv = d.groupby("voice_id")["f0_med"].agg(["median", "std", "count"])
    vv["cv_%"] = (100 * vv["std"] / vv["median"]).round(1)
    print("\nvoice identity: median F0 Hz per voice and spread across all its clips (cv%, lower=more stable):")
    print(vv.round(1).sort_values("cv_%", ascending=False).head(10).to_string())
    print("\nloudness: LUFS std overall =", round(d.lufs.std(), 2), "| by situation range of medians =",
          round(g.lufs.max() - g.lufs.min(), 2), "dB")

if len(dfs) == 2:
    r, e = dfs["ru"], dfs["en"]
    a = r.groupby("voice_id")[["f0_med", "f0_range_st", "dyn_db", "cps"]].median()
    b = e.groupby("voice_id")[["f0_med", "f0_range_st", "dyn_db", "cps"]].median()
    j = a.join(b, lsuffix="_ru", rsuffix="_en", how="inner")
    j["f0_ratio_ru/en"] = (j.f0_med_ru / j.f0_med_en).round(2)
    print("\n===== RU vs EN per voice (same actor should keep register: ratio ~1.0)")
    print(j.round(1).to_string())
