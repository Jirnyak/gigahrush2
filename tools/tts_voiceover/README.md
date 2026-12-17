# tts_voiceover — GigaHrush 2 voiceover tooling (mirror of `C:\AI_Models\TTS`)

Copy of the scripts that live in `C:\AI_Models\TTS` (models, venvs, render cache and packs stay there and are NOT in git).
The running pipeline still executes from `C:\AI_Models\TTS`; this folder is the versioned copy. Keep them in sync.

## Stack
- RU: F5-TTS Russian Emotional + RUAccent turbo3.1 + custom stress dict → `packs/voice_ru.vpk`
- EN: Chatterbox Multilingual V3 → `packs/voice_en.vpk`
- Refs: 28 actor voices (Qwen3-1.7B VoiceDesign + 5 disguised seeds), one neutral ref per voice.

## 2026-12-17 changes
1. **Chatterbox speed fix** (`batch_render_voicepack.py`, `WORKER_CHATTERBOX`): `T3.inference()` creates a new
   `AlignmentStreamAnalyzer` per call and each registers 3 forward hooks (layers 9/12/13) that are never removed → render
   time grew per clip. Hooks are cleared after every `generate()`. Also: `set_per_process_memory_fraction(0.97)`
   (stops WDDM spilling to shared RAM), allocator GC threshold, `empty_cache()` every 20 clips.
   Measured: ~20 s/clip → ~3.3 s/clip in a quiet bench (30 clips, RTF 0.8, flat), ~5–7 s/clip in the live run.
   Not changed: weights, precision (fp32), sampling, seeds. bf16 autocast was tried and OOMs under the 6 GB cap.
2. **CPU placement** (`tts_common.set_low_impact_cpu`): workers now NORMAL priority, pinned to the 12 P-core logical CPUs
   (BELOW_NORMAL threads were steered to E-cores on the i7-12700H).
3. Audit tooling: `asr_*` (Whisper, only useful for intelligibility), `prosody_audit.py` + `analyze_prosody.py`
   (F0 / dynamics / pauses / loudness per clip), `emo_pilot_*` (emotion-reference pilot, unfinished).
   A PSOLA pitch-contour shaper was tried and **rejected** (no audible change); see the plan doc.

**Detailed findings, decisions and the full plan: [PLAN_INTONATION_AND_PIPELINE.md](PLAN_INTONATION_AND_PIPELINE.md).**

## Audit findings (see `audit/prosody_*.csv`; 3461 RU + ~1450 EN clips)
- Delivery does **not** follow the intended situation. Within-voice Spearman between situation arousal rank and
  F0 range/std/wobble ≈ 0.0–0.1 for both engines (RU f0_range COMBAT 10.4 st vs SLEEP 8.8 st).
  Only speech rate (RU) and loudness (post-process loudnorm) follow intent.
- "Whisper" situations (HIDE/FEAR) are not whispers: HNR ≈ same as normal speech.
- RU questions: final F0 slope is falling (−1.5 st/s), same as statements. EN questions rise (+0.85 st/s median).
- Cause: one neutral reference per voice. F5 copies ref prosody; its only per-situation knobs are `speed`/`nfe_step`.
  Chatterbox `exaggeration` has a weak measurable effect.
- 49 RU clips are QA-flagged (`audit/flagged_f5emo_ru.json`: too_long/too_slow, 13–22 s for ~78 chars). Whisper-small
  reads them back fine (mean CER 1.9%), but the pack currently includes them as-is.
- Cast/ref seeds in `audition_shootout.py` use Python `hash(vid)` (salted per process) → refs are not reproducible.

## Next (not done)
- Emotion-reference bank per voice (neutral / shout / whisper / fear / pain / sleepy / question) with a speaker-identity
  gate (Chatterbox VoiceEncoder cosine) → re-render RU+EN.
- Re-render the 49 flagged RU clips faster; stop packing flagged clips.
- Regression check: same seed/text old-vs-fixed Chatterbox must match (run when GPU is free).

## Owner documents
- [PLAN_INTONATION_AND_PIPELINE.md](PLAN_INTONATION_AND_PIPELINE.md): findings, decisions, proposals P0-P8
- [RECORDING_BRIEF_FOR_OWNER.md](RECORDING_BRIEF_FOR_OWNER.md): recording spec for the emotional takes (RU, for the owner), validate with `check_recordings.py`
- `whisper_convert.py`: LPC noise-excitation whisper post-process prototype (decided approach for whisper, see plan P4)
- [HANDOFF_FOR_GEMINI.md](HANDOFF_FOR_GEMINI.md): handoff for Gemini (gotchas, pipeline bugs, 34 owner recordings locations & next steps)
- [RECORDING_PHRASES_FULL.md](RECORDING_PHRASES_FULL.md) / `recording_phrases.json` / `split_recordings.py`: 17 emotions x 3 phrases x RU/EN + splitter
