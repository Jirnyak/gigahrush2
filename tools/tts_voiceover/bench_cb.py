"""Chatterbox EN worker micro-benchmark (fp32 vs bf16), writes to scratch dir only."""
import json
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, r"C:\AI_Models\TTS")
import batch_render_voicepack as b

N = int(sys.argv[2]) if len(sys.argv) > 2 else 30
variant = sys.argv[1]  # fp32 | bf16
src = json.loads(Path(r"C:\AI_Models\TTS\render_cache\_jobs\job_chatterbox_en_c002.json").read_text(encoding="utf-8"))
jobs = src["jobs"][:N]
out = Path(r"C:\AI_Models\TTS\audition\bench2") / variant
out.mkdir(parents=True, exist_ok=True)
for j in jobs:
    j["ogg_path"] = str(out / f"{j['id']}.ogg")
    j["raw_wav"] = str(out / f"{j['id']}.wav")
    j["pa_dsp_preview"] = ""
cfgp = out / "job.json"
resp = out / "res.json"
cfgp.write_text(json.dumps({"engine": "chatterbox", "lang": "en", "max_retries": 3, "bf16": variant == "bf16",
                            "jobs": jobs, "result_json": str(resp)}, ensure_ascii=False), encoding="utf-8")
t0 = time.time()
rc = subprocess.run([str(b.VENV_CHATTER), "-c", b.WORKER_CHATTERBOX, str(cfgp)]).returncode
res = json.loads(resp.read_text(encoding="utf-8"))
rs = [r["render_sec"] for r in res]
du = [r["duration"] for r in res]
print(f"VARIANT {variant} rc={rc} n={len(res)} wall={time.time()-t0:.0f}s")
for i in range(0, len(rs), 10):
    sl = rs[i:i + 10]
    print(f"  clips {i:2d}-{i+len(sl)-1:2d}: avg render {sum(sl)/len(sl):5.1f}s  avg dur {sum(du[i:i+10])/len(sl):4.1f}s")
print(f"  TOTAL render {sum(rs):.0f}s for {sum(du):.0f}s audio  RTF={sum(rs)/sum(du):.2f}  ok={sum(1 for r in res if r['ok'])}/{len(res)}")
