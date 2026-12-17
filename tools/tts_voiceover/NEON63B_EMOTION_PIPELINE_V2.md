# NEON-63B — Эмоциональный пайплайн V2 (`--emotion-bank`), фикс `whisper_convert` и готовность `ChatterboxVC`

**Дата:** 2026-12-18  
**Статус GPU:** 0% вмешательства — EN-рендер (`PID 13092`, WMI `pythonw.exe`) стабильно дошёл до **`2298` `.ogg` в кэше (`2284/3461` = 66.0% по чекпоинту, 0 OOM)** и спокойно идёт к `3461/3461`.  
**Синхронизация (`C:\AI_Models\TTS\` ⇄ `C:\gigahrush2\tools\tts_voiceover\`):** SHA-256 `OK` на всех 4 обновлённых/новых скриптах, `py_compile` 6/6 зелёный.

---

## 1. Эмоциональный движок V2 в `batch_render_voicepack.py`

Добавлены флаги `--emotion-bank <manifest.json>` (по умолчанию **OFF**, чтобы текущий базовый EN-рендер и кэш `v3_t31` не задевались) и `--whisper-post`.

### 1.1. Как работает резолвер (`classify_emotion_key` + `resolve_emotion_ref`)
- **Все 17 актёрских эмоций:** `neutral`, `shout`, `panic`, `fear`, `pain`, `sleepy`, `question`, `aftermath`, `hunger`, `thirst`, `relief`, `work`, `pa`, `hypnotic`, `whisper`, `threat`, `command`.
- **Фикс плоских RU-вопросов:** любая реплика с `?` (кроме боевого крика/паники/ранения/шёпота/PA) маршрутизируется в `question` (`184` RU / `176` EN клипов).
- **Ролевые и фракционные перекрытия:** `pa_*` → `pa`; `liq_m_cmd`/`liq_f_sgt` в `COMBAT`/`FOG` → `command`; `CULTISTS` в `AMBIENT`/`SOCIAL` → `hypnotic`; `WILD`/`LIQUIDATORS` с угрозами → `threat`.
- **Ротация всех 3 фраз каждой эмоции:** детерминированный выбор `takes[fnv1a64(clip_id) % len(takes)]` — 100% актёрских записей владельца в деле.
- **Автовыбор длины под движок:** `f5emo`/`f5v4` (RU) берёт `bank_f5/` (`<=9.09s` + точный `f5_text` из `transcripts.json`); `chatterbox` (EN) берёт `bank/` (полные необрезанные фразы).
- **Отдельный инкрементальный кэш `v4_emo`:** хэш кэша включает `v4_emo|...|ref_id|text`, поэтому вторая партия НЕ сталкивается со старым плоским кэшем `v3_t31`, а при добавлении сотен/тысяч новых фраз (`3461 -> 3681 -> 4200+`) старые реплики мгновенно переиспользуются без перегенерации.

### 1.2. Dry-run на живом расширенном корпусе (`3681` реплик с учётом `Wave 6Y` +220 строк!)

| Метрика | RU (`f5emo`) | EN (`chatterbox`) |
|---|---|---|
| Реплик в манифесте (`all`) | **3681** | **3681** |
| Охвачено эмоций из 17 | **17 / 17** | **17 / 17** |
| Попадания в текущий 5-голосовой банк (510 рефов) | **639 / 3681** | **639 / 3681** |
| `missing_refs` / `empty_ref_text` | **0 / 0** | **0 / 0** |
| Ротация 3 фраз (`fnv1a64 % 3`) | `{t1: 206, t2: 222, t3: 211}` | `{t1: 206, t2: 222, t3: 211}` |

Раскладка RU по 17 эмоциям: `neutral: 1311`, `hypnotic: 244`, `shout: 249`, `panic: 195`, `whisper: 193`, `question: 184`, `fear: 179`, `work: 178`, `pain: 168`, `thirst: 138`, `aftermath: 134`, `sleepy: 131`, `hunger: 130`, `relief: 127`, `pa: 57`, `command: 41`, `threat: 22`.

---

## 2. Фикс `whisper_convert.py` и ушная проверка на E-ядрах (`0xF0000`, 0 GPU)

### 2.1. Что изменено
- В `to_whisper()` добавлены:
  - 4th-order Butterworth **high-pass 280 Гц** на LPC-синтез (срезает мужской грудной бубнёж 150–450 Гц);
  - 4th-order Butterworth **low-pass 6.5 кГц** + мягкий `hf_tilt=0.22` + расширение полосы полюсов (`gamma=0.97`), убирающие резкий свистящий ВЧ-шум «ветра/радио»;
  - настраиваемый мягкий бленд **`whisper_amount`** (`0.65` для `HIDE`, `0.38` для `FEAR`, `1.0` чистый LPC) поверх HP-200 Гц сухого голоса.

### 2.2. Прослушивание ушами (`read_file`, 3 мужских клипа `1250`, `1252`, `1272`)
- **Первая итерация V2 (`hf_tilt=0.50`, без LPF):** НЧ-гул «Дарт Вейдер» исчез, но на `pure100` вылезло слишком резкое ВЧ-шипение, размывающее согласные.
- **Финальная итерация V2b (`hp=280 Гц`, `lp=6.5 кГц`, `hf_tilt=0.22`, `gamma=0.97`):**
  - `v2b_hide65` (`whisper_amount=0.65`) — **лучший баланс**: 100% разборчивость слов на мужских голосах, НЧ-гул убран, слышен живой придыхательный шёпот без металлического/ветрового мусора.
  - `v2b_fear38` (`whisper_amount=0.38`) — лёгкий нервный полушёпот для `FEAR`.
  - В сочетании с живым `whisper`-рефом владельца (который уже задаёт правильный тихий ритм) даст естественный шёпот без робота.

---

## 3. Готовые скрипты для запуска сразу после финиша `PID 13092`

1. **`build_vc_23_voices.py`** (`venv_chatterbox`, dry-run зелёный):
   - Переносит все **102 актёрские фразы владельца** на тембры остальных **23 вымышленных голосов** (`audition/refs/<voice_id>.wav`, `missing_target_refs = []`) через `ChatterboxVC` (`s3gen_v3.safetensors`) с автоматическим замером `VoiceEncoder` cosine (`ve.safetensors`) и чекпоинтом `bank_manifest.json` после каждого голоса.
   - Короткий пилот (`--pilot`, 3 голоса `cit_f_warm`, `cul_m_elder`, `liq_m_rookie` × 6 эмоций × 2 дубля = 72 конверсии):
     `C:\AI_Models\TTS\venvs\venv_chatterbox\Scripts\python.exe C:\AI_Models\TTS\build_vc_23_voices.py --pilot`
   - Полный прогон (23 голоса × 102 фразы = **2,346 конверсий**, доводит банк до **28 × 102 = 2,856 рефов**):
     `C:\AI_Models\TTS\venvs\venv_chatterbox\Scripts\python.exe C:\AI_Models\TTS\build_vc_23_voices.py`
2. **`run_emotion_pilot.py`** (dry-run зелёный: `25 RU + 25 EN = 50` клипов, 17/17 эмоций RU, 16/17 EN, 0 ошибок):
   - Рендерит 50-клиповый A/B пилот на 5 голосах-семенах (Batch 1 flat `v3_t31` vs Batch 2 emotional `v4_emo` + V2 whisper) и собирает страницу `C:\AI_Models\TTS\audition\emotion_v2_pilot\index.html`:
     `C:\Users\Admin\AppData\Local\Programs\Python\Python313\python.exe C:\AI_Models\TTS\run_emotion_pilot.py`
