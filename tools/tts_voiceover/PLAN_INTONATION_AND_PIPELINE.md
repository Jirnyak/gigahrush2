# Voiceover: intonation audit, decisions and detailed plan (2026-12-17)

Scope: GigaHrush 2 RU/EN voiceover, 28 actor voices, 3461 lines/language. Hardware: RTX 3060 Laptop 6 GB, i7-12700H (6P+8E), 32 GB RAM.
Working dir of the live pipeline: `C:\AI_Models\TTS` (models, venvs, cache, packs). This folder is the versioned copy.

---------------------------------------------------------------------------------------------------

## 0. Status snapshot (23:57)

| Item | State |
|---|---|
| RU (F5-TTS Russian Emotional + RUAccent) | 3461 / 3461 rendered, `voice_ru.vpk` 82.6 MB. 49 clips QA-flagged but **still packed**. |
| EN (Chatterbox Multilingual V3) | ~1570 / 3461, resumable from `render_cache`. |
| EN speed | 20 s/clip before the fix → 3.3 s (quiet bench) / 5–8 s (live). Slows to 11–20 s when something else eats the CPU (observed: an unrelated `ffmpeg libx264` job at ~13 cores). |
| Content drift | The game repo grew 3437 → 3461 lines while rendering; the pipeline picks new lines up on every (re)start. |
| Git | `tools/tts_voiceover/` committed and pushed to `origin/main`. |

Restart recipe (detached, survives IDE restarts):
`Invoke-CimMethod Win32_Process Create 'pythonw.exe -u C:\AI_Models\TTS\run_full_voiceover_pipeline.py'`.
Never kill workers with a `CommandLine -match` that also matches your own shell command line (it kills the shell; it happened twice).

## 0a. Owner decisions (2026-12-18 00:02)
1. EN render: **option A**, let the flat EN finish; intonation work is for later (P3, after the render).
2. Recording: the owner will record emotional takes for the seed voices; written brief:
   [RECORDING_BRIEF_FOR_OWNER.md](RECORDING_BRIEF_FOR_OWNER.md), validator `check_recordings.py`.
3. Whisper: **post-processing** (P4), not recorded/generated whisper refs. Prototype `whisper_convert.py` already built, see P4.
4. Flagged-clip speed-up (open question 3 below) was not answered yet.

---------------------------------------------------------------------------------------------------

## 1. Findings (measured, not heard)

I cannot listen to audio. Everything below is signal measurement on the rendered clips
(`prosody_audit.py` → `audit/prosody_ru.csv`, `audit/prosody_en.csv`; summaries by `analyze_prosody.py`).
Whisper ASR was run once: it only proves intelligibility (49 flagged RU clips: mean CER 1.9 %) and says nothing about acting.

### 1.1 Delivery does not follow the intended situation
Within-voice Spearman between situation arousal rank (SLEEP < HIDE < AFTER < AMBIENT < ... < COMBAT < FOG) and the metric,
voice mean removed. +1 = perfectly follows intent, 0 = unrelated.

| metric | RU (F5) | EN (Chatterbox) |
|---|---|---|
| F0 range (st) | +0.04 | +0.05 |
| F0 std | +0.03 | +0.06 |
| F0 wobble (liveliness) | +0.04 | +0.09 |
| energy dynamics | +0.02 | +0.20 |
| spectral centroid (brightness) | −0.05 | −0.05 |
| HNR (breathiness) | −0.09 | +0.05 |
| speech rate | +0.44 | −0.20 |
| loudness (LUFS) | +0.38 | +0.46 |

Only speech rate (RU) and loudness follow intent, and loudness is imposed afterwards by `loudnorm` per energy class
(`ENERGY_LUFS`), it is not performance. Example RU F0 range: COMBAT 10.4 st vs SLEEP 8.8 st vs AMBIENT 8.9 st.

### 1.2 "Whisper" is not a whisper
HIDE/FEAR carry `energy=whisper`, but their HNR (12–14 dB RU, 11.9 EN) equals AMBIENT (13.8 / 12.3). A real whisper has
almost no voiced frames and HNR near 0–5 dB. They are just quieter normal speech.

### 1.3 Questions
RU: final F0 slope (last 30 % of voiced frames) is falling for `?` (−1.5 st/s), same as `.` (−1.8) → no question intonation.
EN: `?` rises (+0.85 st/s median, n=55), `!` and `.` fall.

### 1.4 Flagged clips
49 RU clips fail QA (`too_long` 17–22 s, `too_slow` 4–5.8 cps, 3 `tail_cutoff`); they are mostly cultist lines. ASR reads them
back cleanly, so they are not garbage, they are drawled and too long for in-game barks. `run_render_chunked` appends every
existing OGG to the pack regardless of `qa_ok`.

### 1.5 Voice identity
Per-voice median F0 spread across all clips (CV) is 7–17 %. Acceptable, but it is the baseline for the identity gate in 3.3.

### 1.6 Root cause
`load_ref_index` yields exactly one neutral reference per voice (28 refs, 6–14 s). F5-TTS and Chatterbox both copy the
prosody of the reference. F5 gets only `speed` and `nfe_step` per situation; Chatterbox `exaggeration`/`cfg_weight` moves
the output very little (table 1.1). The pipeline cannot act, it can only read in the reference's manner at different volume.

### 1.7 QA is blind to acting
`qa_check_wav` checks duration, chars/sec, tail RMS, clipping and spectral flatness. It would pass a perfectly flat read.

---------------------------------------------------------------------------------------------------

## 2. Rejected: PSOLA pitch-contour shaper (`prosody_shape.py`, removed)
Idea: rescale F0 range per situation and add a rise on `?` via Praat Manipulation.
Result: on 15 clips F0 range moved by roughly ±1–4 st, the `?` rise did not overcome the existing fall
(end slope −5.6 → −2.8, one clip +8.3 → +11.2), and the owner listened to the A/B page: **audibly nothing changes**.
Why it cannot work: acted emotion is energy, timbre, breath, rhythm and phrasing, not only the F0 contour of an otherwise
neutral take. Do not revisit as a primary approach. The file was deleted from the repo.

---------------------------------------------------------------------------------------------------

## 3. Proposals

### P0. Finish the EN render (or consciously stop it) — DECISION NEEDED
Remaining ≈ 1900 clips. At 5–8 s/clip ≈ 3–4 h (more if the CPU is shared).
Everything rendered now with the single neutral ref is **flat** and would be thrown away if P3 succeeds.

| Option | Sequence | Time to final EN | Interim playable EN |
|---|---|---|---|
| A. finish flat EN first | EN flat 3.5 h → refs 2–3 h → RU 5 h + EN 6 h re-render | ~17 h | yes (flat) tonight |
| B. stop EN now, build refs first | refs 2–3 h → RU 5 h + EN 6 h | ~13 h | no EN until the end (RU already exists) |

B finishes ~4 h earlier and wastes no GPU time; A keeps a complete (but flat) English pack in between.
The owner objected strongly to an unannounced pause; **I will not pause the render again without an explicit yes.**

### P1. QA gate and the 49 flagged RU clips (cheap, do first, ~30–60 min)
- `run_render_chunked`: do not pack a clip whose last attempt failed QA while a retry budget remains; add a 4th attempt
  with `speed` +0.10…+0.14, sentence-split for text > 60 chars, new seed. If it still fails ship the best-scoring attempt and
  list it in a `flagged_shipped.json` instead of silently packing it.
- Re-render the 49 lines (≈ 49 × 5 s). Acceptance: 0 clips with `too_long`/`too_slow`; mean duration for those lines ≤ 11 s.

### P2. Replace blind QA with prosody gates (cheap, needs P1 code path)
Add to `qa_check_wav` (or a post-render scorer using `prosody_audit.analyse`):
- flatness vs the voice's own distribution: reject `f0_std_st` below the voice's 10th percentile for that situation class;
- identity: Chatterbox `VoiceEncoder` cosine between clip and the voice's neutral ref must be ≥ τ, τ = 5th percentile of
  same-voice cosines measured on the existing 3.4 k clips (compute it, do not guess);
- emotion conformity (see 3.3 acceptance table) once emotional refs exist;
- best-of-N: generate N=2 candidates for high-arousal and whisper situations, keep the best score. Cost ×2 only for ~25 % of lines.

### P3. Emotion reference bank per voice (the real fix; biggest cost)
Goal: give F5 and Chatterbox a reference that already has the target delivery, because both copy it.

3.1 Emotion classes (7): `neutral`, `shout` (COMBAT, FOG, PA), `whisper` (HIDE), `fear` (FEAR), `pain` (WOUNDED, AFTER),
`sleepy` (SLEEP, HUNGER, THIRST), `question` (RU/EN lines ending in `?`, chosen by punctuation, overrides situation).
Mapping lives next to `SITUATION_PROFILES`; ref selection in `load_ref_index(voice, emotion)` with fallback to `neutral`.

3.2 Sources, in order of quality:
1. **Real acting for the 5 seed voices** (owner's own voice, then the existing disguise): 7 takes × 6–9 s per voice,
   ~10 min of recording per voice. Highest quality, no identity risk. Needs the owner.
2. **Qwen3-TTS VoiceDesign**, same `qwen_voice_design_prompt` + an `Delivery:` instruction, **fixed seed per voice**, N=2–4
   candidates per (voice, emotion), pick by the gates below. Pilot script `emo_pilot_gen.py` / `emo_pilot_measure.py`
   exists; the first 2 of 28 pilot clips took ~24 s each (CPU-bound, GPU 15 %), so the full bank is
   28 voices × 6 emotions × N=2 ≈ 336 generations ≈ 2.2 h (N=4: 4.5 h). Does not run alongside the EN render (VRAM).
   Caveat: VoiceDesign timbre may drift between emotions → identity gate is mandatory.
3. **Chatterbox self-expansion** (EN only): clone the neutral ref with high `exaggeration`/low `cfg_weight` to create an
   expressive ref of the same identity. Cheap fallback if source 2 drifts.

3.3 Acceptance (measure with `prosody_audit.py` + `analyze_prosody.py`, same tool as the baseline above):

| check | baseline | target |
|---|---|---|
| within-voice Spearman, F0 range vs arousal rank | +0.04 / +0.05 | ≥ +0.30 |
| `whisper` clips: median HNR | 13.9 dB | ≤ 8 dB and ≥ 4 dB below AMBIENT |
| `shout` vs AMBIENT spectral centroid | ≈ +0 % | ≥ +10 % |
| RU `?` final F0 slope (median) | −1.5 st/s | > +1.0 st/s |
| identity cosine vs neutral ref | measure | ≥ τ on 95 % of clips |
| owner blind A/B, 20 pairs (old vs new), preference | – | ≥ 80 % new |
Numbers are targets chosen from the baseline spread, not literature values; adjust once the first ref bank is measured.

3.4 Render impact: cache key must include the ref id → full re-render. Measured costs: RU F5 mean 5.3 s/clip
(median 4 s, 1857-clip sample) → ≈ 5 h; EN Chatterbox ≈ 5–8 s/clip → ≈ 5–8 h. Pilot on 4 voices first, ~100 lines, listen, then commit to the full run.

### P4. Real whisper by LPC noise excitation (post-process) — DECIDED, prototype built
For `whisper` clips (HIDE; FEAR as a partial blend): LPC source-filter analysis (order 22, 25 ms Hann frames, 6.25 ms hop),
replace the glottal excitation by noise filtered through the same LPC envelope with the frame energy preserved, de-emphasis + slight
high-frequency lift, then loudnorm to the whisper target. This changes what a listener actually hears (voicing), unlike F0 scaling (section 2).

**Prototype result** (`whisper_convert.py`, 8 RU `HIDE` clips, one per voice, signal measurements only):
voiced-frame fraction median 0.58 → 0.01, HNR median 13.2 dB → −0.8 dB (a real whisper sits near 0–5 dB),
faster-whisper-small CER 0.00 → 0.18 (individual clips 0.04–0.80). Part of the CER loss is the ASR model itself being poor on whispered speech,
part may be real intelligibility loss from the synthesis; **not yet judged by ear** — listening page: `C:\AI_Models\TTS\audition\whisper_ab\index.html`
(per-clip metrics are printed under each pair). The owner must confirm: (a) it sounds like a whisper, (b) words stay understandable.
Next steps if (a)+(b) pass: tune order/tilt on the worst-CER clips, add a `whisper_amount` blend (0.5 for FEAR), apply as a pack-stage
post-pass on cached OGGs (decode → convert → re-encode Opus; one extra lossy generation at 28 kbps) or inside `encode_opus_48k` before the next re-render.
Acceptance: median HNR ≤ 5 dB on HIDE/whisper, CER (ASR large-v3-class, not small) degradation ≤ +10 pts vs the normal take, owner listening test.

### P5. Chatterbox parameter sweep (after the render, GPU needed)
8 lines × 6 emotion classes × grid `exaggeration` {0.35, 0.6, 0.85, 1.1} × `cfg_weight` {0.2, 0.35, 0.5} × `temperature`
{0.7, 0.9}; score with the audit metrics; adopt only settings that raise F0 range/dynamics without hurting identity.
The current clamp `exaggeration ∈ [0.35, 0.85]` may itself be the limit.

### P6. Determinism and regression safety
- `audition_shootout.py` seeds with Python `hash(vid)` (salted per process) → VoiceDesign refs are not reproducible. Use `fnv1a64`
  from `tts_common`. Existing refs on disk stay valid; only regeneration changes.
- Equivalence test for the Chatterbox speed fix: same text, same seed, same ref, old code vs patched worker; compare duration,
  log-mel distance and waveform correlation on ≥ 6 clips. Requires a free GPU. Expected identical by construction
  (stale hooks only recorded attention for dead analyzers; weights, fp32, sampling, seeds unchanged) but **not yet measured**.
- Keep `.bak_20261217` of `batch_render_voicepack.py` until this passes.

### P7. Model bake-off (only after P3, otherwise it compares reference quality, not models)
Candidates from the owner's list, with what I could and could not confirm by web search on 2026-12-17:
- ZONOS3-Mini (Zyphra): exists; 800M MoE / 100M active, 43 languages incl. Russian, Apache-2.0, GGUF runtime. Russian quality only vendor-benchmarked.
- Fish Audio Drama 3: exists (35B-A3B, int4 ≈ 21 GB) → not feasible on 6 GB; non-OSI licence (commercial above US$500k revenue).
- OmniVoice (k2-fsa): exists; search gave ~6.6 GB VRAM at idle, not the 3–5 GB claimed → tight on 6 GB.
- Kitten TTS 2, VoXtream3, Audio8-TTS, Gradium Phonon, Ming-3.0-tts, soundbox: not verified; Russian support and the leaderboard WER numbers quoted in the list are unconfirmed.
Method: identical 40 lines × 6 emotion classes × 4 voices, same refs, metrics from 3.3, then blind A/B by the owner. Intelligibility
leaderboards (WER) say nothing about acting or Russian stress, so they are not a selection criterion here.

### P8. Operations
- Keep workers on the P-cores / normal priority (`tts_common.set_low_impact_cpu`); do not run heavy CPU jobs (ffmpeg re-encodes, Whisper)
  at the same time. Background audits go on E-cores via `start /low /affinity F0000`.
- When any GPU experiment is needed, say so first; the render is the critical path.

---------------------------------------------------------------------------------------------------

## 4. Open decisions for the owner
1. ~~P0: A or B~~ → A chosen.
2. ~~Recording~~ → yes, brief written. Pending: the recordings themselves.
3. May `flagged` clips be re-rendered with +10…14 % speed (P1), or must the slow drawl stay for cultists? (open)
4. ~~Whisper~~ → post-processing; pending the owner's ear check of the prototype.
