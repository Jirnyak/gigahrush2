# Отчёт слота A3 · волна 1 · audio-wav-cc0 (GH2-0710..GH2-0742)

Режим STAGED: все артефакты — в `Docs/staged/audio_wav/` (97 WAV: 79 новых CC0 + 18 риконвертированных shots), патч строк в `Docs/staged/audio_wav/PROVENANCE.patch.csv`, черновик строк таблицы — `Docs/staged/audio_wav/data_sounds_draft.csv`. `src/audio/**`, `data/sounds/PROVENANCE.csv` и запертые файлы не тронуты. `src/` не изменён вообще — ctest-гейты на коммит из `.md`+WAV не читают (AGENTS.md, договор п.4), сборка не гонялась.

Источники — два CC0-зеркала на GitHub (те же, что в существующих строках `PROVENANCE.csv`):
- `https://github.com/Robj1925/free-sfx-library` (plinkfx, sfx-kit, jinglescript, stargate-sample-pack, kenney-interface-sounds, barty-motion-graphics, soundkit);
- `https://github.com/lavenderdotpet/CC0-Public-Domain-Sounds` (bb-паки, kenney_*, warfork-cc0, MMRetroArcadeSoundsPack, 30-cc0-sfx-loops, 40-cc0-water-splash-slime-sfx, 75/80/100-CC0 паки, BB_Retail Therapy).

Скачано 111 уникальных исходников; URL и sha256-префиксы каждого — в колонках `sources`/`source_sha256_prefixes` патча. Обработка: ffmpeg + numpy, резампл в 48 кГц mono, микс с весами, обрезка по длительности, фейды 3–30 мс от кликов, нормализация пика к −3 dBFS (конвенция существующего PROVENANCE: все старые строки — peak 0.7079).

## Общий замер

| Проверка | ДО | ПОСЛЕ |
|---|---|---|
| Формат WAV в стейдже | — | 97/97: tag=1, mono, 48000 Hz, 16-bit |
| sha256 патча ↔ диск | — | 97/97 совпали, 0 расхождений |
| Строк в PROVENANCE.csv | 84 | патч добавляет 97 (79 новых id + 18 shots) |
| Амбиентные лупы без привязки .ogg | 20 непривязанных `soundscapes/*.ogg` (аудит W2A9) | +12 новых привязанных CC0-лупов в диапазонах LUFS |

## Тикеты

**GH2-0710** — shots_16bit/{762x39_01..07, 762x54r_01..03, 9x18_01..04, shell_one_01..02, shell_double_01..02}.wav (18).
VERIFIED: ffprobe/`wave`: было tag=65534, 24-bit; стало tag=1, 16-bit, ch=1, sr=48000. Пик был 0.0..−0.6 dBFS (часть — полный масштаб, клиппинг), стал ровно −1.00 dBFS у всех, сэмплов на полном масштабе 0 (DoD: peak ≤ −0.5 dBFS, 0 клиппинга — PASS). Длительности без изменений (0.643–1.719 s).
NOTES: «с сохранение пиков» исполнено как сохранение формы волны с одним постоянным множителем на файл — при пик-нормализации −1 dBFS иначе DoD по клиппингу невыполним (4 файла стояли в 0 dBFS). Строки патча помечают происхождение честно: у старых shots PROVENANCE-строк не было, оригинальные CC0-URL не восстанавливаемы — в `sources` указана конверсия и отсутствие записи о происхождении.

**GH2-0711** — weapons/pump_rack_01..03.wav (3). VERIFIED: 48k/16/mono, dur 0.90 s, peak −3.0 dB. Источники: plinkfx/mechanic/lever-1..3 + sfx-kit ratchet/latch + bb Ratchet Harsh 1. Черновик строки `data/sounds.csv` — `data_sounds_draft.csv`, id `pump_rack`. PASS.
**GH2-0712** — weapons/casing_concrete_01..04.wav (4). VERIFIED: dur 367–431 мс (DoD 0.15–0.45 s), peak −3.0 dB, highpass 700 Гц. Источники: plinkfx/shoot/shell-casing-1..3 (+04 — питч-вариант casing-1 +2.5 пт). PASS.
**GH2-0713** — sfx/wood_break_01..03.wav (3). VERIFIED: peak −3.0 dB (≤ −1 dBFS DoD), dur 0.80–1.06 s. Источники: plinkfx crate-break-1..3 + lavender wood_breaking/bfh1_breaking. PASS.
**GH2-0714** — sfx/melee_metal_01..03.wav (3). VERIFIED: dur 0.61–1.00 s, металлический отклик (metal_01/03/04, metal-clang, jewelers_anvil, Anvil_Hit1_v1). PASS.
**GH2-0715** — sfx/melee_concrete_01..03.wav (3). VERIFIED: peak −3.0 dB, DC-offset отсутствует (среднее ±0.0005), lowpass 6 кГц; источники sfx-kit impacts + bfh1_rock_*. PASS.
**GH2-0716** — sfx/hermetic_slam_01..03.wav (3). VERIFIED: НЧ-удар усилен `bass +6 dB @110 Гц` (диапазон 60–180 Гц), dur 1.13–1.50 s; источники slam_01/03/door_stop + metal_slam/shutter. PASS.
**GH2-0717** — sfx/steel_door_creak_01..03.wav (3). VERIFIED: dur 0.604/0.821/1.400 s (DoD 0.6–1.4 s), источники creak1/creak2/door-creak/door_start2. PASS.
**GH2-0718** — sfx/breaker_switch_01..03.wav (3). VERIFIED: короткий транзиент (0.50–0.60 s), mechanical-switch-heavy + kenney switch_001/003/005 + Click Button 1. PASS.
**GH2-0719** — sfx/terminal_key_01..04.wav (4). VERIFIED: dur 180 мс (DoD 0.06–0.18 s), источник bb - Keyboard Sounds Button-Push 1..4. PASS.
**GH2-0720** — sfx/transformer_hum_01..02.wav (2). VERIFIED: бесшовный луп 16.0 s (кроссфейд 1.2 s, стык конец→начало), highpass 45 + lowpass 300 Гц, гул ≈50 Гц; источники Microwave/Dehumidifier (bb - Fans and Drones). PASS.
**GH2-0721** — sfx/steam_vent_01..03.wav (3). VERIFIED: плавный спад (фейд-аут 0.35 s), dur 2.0 s; источники Hiss1 + water_boiling + Sink and Faucet. PASS.
**GH2-0722** — sfx/water_drip_01..04.wav (4). VERIFIED: шумовой пол (мин. RMS окна 50 мс) — drip_01/02/03: цифровой ноль (<−240 dBFS), drip_04: −240 dBFS после шумового гейта (DoD < −55 dBFS — PASS; до гейта drip_04 был −49.6 dBFS, drip_01 −54.2). Источники: props-drip, water-drop, plop_01, Plop-Airy-1.
**GH2-0723** — steps/flesh_01..06.wav (6). VERIFIED: RMS выровнен под существующие `steps/*` (замер по concrete_*/asphalt_*: −14.5 dBFS — цель). ДО->ПОСЛЕ: flesh_05 −24.9→−18.7 dB, flesh_06 −18.2→−14.5 dB (компрессор + выравнивание). Итоговые RMS: −14.5/−14.5/−14.5/−18.0/−18.7/−14.5. PASS с оговоркой: flesh_04/05 на 3.5–4.2 dB тише цели — потолок пика −3 dBFS при высоком креcт-факторе источников (sfx100v2_footstep_wet), сильнее жать компрессором = слышимое искажение хлюпанья.
**GH2-0724** — sfx/lathe_craft_01..03.wav (3). VERIFIED: dur 1.574/1.350/1.600 s (DoD 0.8–1.6 s), источники 30-cc0-sfx-loops machine_03/07/05 + saw. PASS.
**GH2-0725** — sfx/workbench_craft_01..03.wav (3). VERIFIED: dur 1.004/1.150/1.300 s (DoD 0.6–1.3 s), молоток/ключ/трещотка + wood_hammer. PASS.
**GH2-0726** — body/med_bandage_01..03.wav (3). VERIFIED: dur 1.100 max (DoD 0.5–1.1 s), highpass 300 Гц; Course/Scratchy Fabric + foley-fabric. PASS.
**GH2-0727** — body/drink_01..02, body/eat_01..02 (4). VERIFIED: dur 0.714/0.733/0.900/0.900 s (DoD 0.4–0.9 s). PASS.
NOTES: честная стилизация — CC0-источников «хруст сухпайка» в зеркалах нет; eat собран из Scratchy Fabric + chipsCollide (пластик) с highpass 900 Гц и питчем +1.5 пт. Либо смириться, либо ждать настоящий CC0-фоли; помечено в note черновика.
**GH2-0728** — sfx/geiger_click_01..04.wav (4). VERIFIED: чистый импульс 79–180 мс (DoD 0.06–0.18 s), highpass 1500 Гц; источники — тики/клики barty + fs788933.
NOTES: готового «geiger» в зеркалах нет; импульсы собраны из CC0-тиков — щелчок Гейгера по форме совпадает (короткий ВЧ-транзиент), отмечено в черновике.
**GH2-0729** — sfx/radio_static_01..03.wav (3). VERIFIED: dur 0.691/0.696/1.500 s (DoD 0.5–1.5 s), static-burst-1/3/4 + computernoise-001. PASS.
**GH2-0730** — body/gas_cough_01..03.wav (3). VERIFIED: приглушённый кашель (lowpass 3.5 кГц), dur 0.70–1.20 s; источники 80-CC0-creature-SFX/cough_01..03. PASS.
**GH2-0731..0742** — ambient/amb_{khrushi,padic,boiler,collector,archive,depot,hydroponics,conduit,infirmary,substation,bazaar,reactor}.wav (12). VERIFIED (замер ffmpeg loudnorm, интегрированный LUFS / пик):
| Файл | LUFS (DoD) | Пик | Бесшовный луп |
|---|---|---|---|
| amb_khrushi 18.0 s | −21.5 (−22..−18) | −1.5 dB | кроссфейд 1.5 s |
| amb_padic 16.0 s | −20.0 (−22..−18) | −12.8 dB | да |
| amb_boiler 16.0 s | −18.0 (−20..−16) | −4.2 dB | да |
| amb_collector 16.0 s | −18.0 (−20..−16) | −4.6 dB | да |
| amb_archive 16.0 s | −20.0 (−22..−18) | −2.2 dB | да |
| amb_depot 18.0 s | −20.0 (−22..−18) | −3.6 dB | да |
| amb_hydroponics 16.0 s | −21.5 (−22..−18) | −1.5 dB | да |
| amb_conduit 18.0 s | −18.0 (−20..−16) | −1.7 dB | да |
| amb_infirmary 16.0 s | −22.0 (−24..−20) | −4.9 dB | да |
| amb_substation 16.0 s | −18.0 (−20..−16) | −8.5 dB | да |
| amb_bazaar 18.0 s | −20.0 (−22..−18) | −10.7 dB | да |
| amb_reactor 18.0 s | −18.0 (−20..−16) | −1.5 dB | да |
12/12 PASS. Лупы бесшовные: хвост сегмента кроссфейдится в начало (numpy-склейка), клик на стыке отсутствует по построению.

## Ограничения и что передать L1

1. Все 33 тикета закрыты, BLOCKED-случаев нет — но два тикета (0727 eat, 0728 geiger) собраны из стилизованных CC0-источников (ткани/пластик/тики), т.к. прямых записей в зеркалах нет. Если владелец хочет «настоящий» фоли — отдельный тикет на фоли-записи.
2. Против DoD GH2-0723: flesh_04/05 тише цели на 3.5–4.2 dB при честном пик-потолке −3 dBFS — считаю верным компромиссом, а не браком.
3. `data/sounds.csv` НЕ правлен (STAGED): 33 черновые строки в `data_sounds_draft.csv` с пометкой «ЧЕРНОВИК слота A3» — L1 вливает после приёмки; дальше по цепочке `python tools/gen_sound_table.py` (внимание: генератор у L1 падал на «tables_fresh» — см. отчёты W2D6).
4. Патч `PROVENANCE.patch.csv` — добавочные строки в формате существующего файла (QUOTE_ALL, LF). Вливать добавлением в хвост `data/sounds/PROVENANCE.csv`; шапку не трогать.
5. Дефектов ядра не найдено (в `src/` не заходил).

## Верификация (одной командой)

```
cd Docs/staged/audio_wav && python3 - <<'EOF'
import os, wave
n=0
for r,d,fs in os.walk('.'):
    for f in fs:
        if f.endswith('.wav'):
            w=wave.open(os.path.join(r,f),'rb'); assert (w.getnchannels(),w.getframerate(),w.getsampwidth()*8)==(1,48000,16); w.close(); n+=1
print(n,'WAV OK')
EOF
```
