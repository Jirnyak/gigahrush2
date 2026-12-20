# Аудит голосовых паков `GH2VPK1` (V2+V3+V5) и схема проводки 3D-речи (`NEON-95`, 2026-12-20)

Документ фиксирует проверку 6 бинарных паков в `C:\AI_Models\TTS\packs` и локальной копии `data\voicepacks\`, тест покрытия всех 6 657 реплик `data/speech_lines.csv`, тест FNV-1a64 на кириллице, привязку голоса к телу NPC и точку стыковки с `NEON-93`. Этот слот не менял `src/audio/**`, `src/game/sound_cue.cpp`, `CMakeLists.txt` и `data/*.csv`.

## 1. Проверка бинарных паков `GH2VPK1`

Запущен скрипт `tools/verify_voicepacks.py --packs-dir data\voicepacks` (идентичен прогону по `C:\AI_Models\TTS\packs`). Все 6 файлов прошли сверку заголовка `GH2VPK1\0`, `version = 1`, `flags = 3`, `indexOffset = 32`, выравнивание `dataOffset` по 64 байтам, `headerCrc32`, строгую сортировку `uint64 clipKey`, границы данных, отсутствие пересечений, SHA-256 против манифестов `tools/tts_voiceover/audit/voicepacks_v{2,3,5}_release_*.json` и сверку `entries[].clip_key` между `.vpk` и `.vpk.json`.

| Пак | Клипов | Байт | SHA-256 | CRC32 | Сорт. ключ | OOB / перекрытия | `OggS` | Сырые Opus-пакеты | Макс. пакет | `voice_idx` | `gender_tag` (`0 / 1 / 2`) |
|---|---:|---:|:---:|:---:|:---:|:---:|---:|---:|---:|---:|---:|
| `voice_ru_v2.vpk` | 7 881 | 212 777 324 | OK | OK | OK | 0 / 0 | 0 | 7 881 / 7 881 | 172 Б | 0..27 | 7 778 / 83 / 20 |
| `voice_en_v2.vpk` | 7 881 | 156 054 098 | OK | OK | OK | 0 / 0 | 0 | 7 881 / 7 881 | 168 Б | 0..27 | 7 778 / 83 / 20 |
| `voice_unique_v3_ru.vpk` | 840 | 23 255 686 | OK | OK | OK | 0 / 0 | 0 | 840 / 840 | 155 Б | 28..47 | 52 / 660 / 128 |
| `voice_unique_v3_en.vpk` | 840 | 17 612 397 | OK | OK | OK | 0 / 0 | 0 | 840 / 840 | 159 Б | 28..47 | 52 / 660 / 128 |
| `voice_reactive_v5_ru.vpk` | 300 | 5 721 951 | OK | OK | OK | 0 / 0 | 0 | 300 / 300 | 152 Б | 0..25 | 0 / 172 / 128 |
| `voice_reactive_v5_en.vpk` | 300 | 4 330 412 | OK | OK | OK | 0 / 0 | 0 | 300 / 300 | 149 Б | 0..25 | 0 / 172 / 128 |

Итого: **18 042 клипа** (9 021 RU + 9 021 EN), **419 751 868 байт** (400.31 MiB). Состав V2 по префиксам ID: `sp = 6 357`, `dlg = 1 452`, `pa = 72`.

### Найденные особенности формата

1. **Внутри `GH2VPK1` нет страниц `OggS`.** Функция `pack_gh2vpk1` (`tools/tts_voiceover/tts_common.py:1019-1075`) снимает заголовки `OggS`, `OpusHead`, `OpusTags` и пишет подряд кадры `[uint16_t packetBytes][raw Opus payload]...` прямо для `opus_decode_float()`. Декодер в C++ не должен искать сигнатуру `OggS`.
2. **Поле `gender_tag` в V2 пустое у большинства строк.** В `voice_ru_v2.vpk` и `voice_en_v2.vpk` значение `0` стоит у 7 778 из 7 881 записей (`1`: 83, `2`: 20). В V3 `gender_tag == 0` относится только к 52 репликам существ (`SOBRANNYY`: 24, `EYE`: 6, `NIGHTMARE`: 6, `SPIRIT`: 6, `SHADOW`: 5, `TUMANNIK`: 5). Рантайм не должен отбрасывать клип V2 из-за `gender_tag == 0`.
3. **Несоответствий `voice_idx` нет.** Сверка `tools/tts_voiceover/voice_cast.csv` (28 актёров) с JSON-манифестами и бинарными таблицами V2/V3/V5 дала `0` расхождений.

## 2. Покрытие строк и тест `speech_causal_meta.csv`

Приоритет оверлея: `V5 > V3 > V2`. Ключ поиска в `by_text_hash`: `hex(fnv1a64(text_ru))`, далее бинарный поиск `clipKey` в отсортированном индексе `.vpk`.

| Источник | Всего | RU найдено в `.vpk` | EN найдено в `.vpk` | Примечание |
|---|---:|---:|---:|---|
| `data/speech_lines.csv` | 6 657 | 6 657 / 6 657 (100.00%) | 6 657 / 6 657 (100.00%) | V2: 6 357, V5: 300 |
| `assets/lore/unique_npc_speech_ru.csv` | 600 | 600 / 600 (100.00%) | 600 / 600 (100.00%) | Все в V3 (`voice_idx` 28..47) |
| `assets/lore/zombie_khton_vocal_ru.csv` | 240 | 240 / 240 (100.00%) | 240 / 240 (100.00%) | Все в V3 |

Отдельные факты по `assets/lore/speech_causal_meta.csv`:
- Столбец `text_hash` совпадает с `fnv1a64(text_ru)` на **6 657 / 6 657** строках.
- Столбец `vpk_clip_key` пуст у **300** строк (`row_idx` `6357..6656`, реактивная пачка V5), там же `vpk_has_ru_v2 != 1`. В бинарном `voice_reactive_v5_{ru,en}.vpk` все 300 клипов присутствуют.

## 3. Тест `FNV-1a64`: signed `char` против unsigned `uint8_t`

В кодовой базе существующие реализации FNV безопасны по знаку байта:
- `src/game/save.cpp:388`: `static_cast<std::uint32_t>(static_cast<std::uint8_t>(*p))` (FNV-1a32).
- `src/game/ai.h:72`: `static_cast<std::uint32_t>(static_cast<unsigned char>(*s))` (FNV-1a32).
- `src/game/interactor.cpp:14` и `src/render/verlet_pass.cpp:100`: `unsigned char` / `std::uint8_t` (FNV-1a64).
- Попутный дефект вне речи: `src/game/light_vis_bake.cpp:594` содержит константу `1469598103934665603ull` (19 цифр вместо `14695981039346656037ull` из `src/game/perceive.cpp:88`).

Доказательство расхождения для нового кода `vpk_voice` при ошибке `h ^= static_cast<uint64_t>(*p)` (знаковый `char` в MSVC/x64):
- ASCII `"Hello world"`: оба варианта дают `0x2713f785a33764c7` (совпадают).
- Кириллица, строка 0 `"Опять на лестнице натоптано, хоть раз бы кто тряпку взял."`, первые байты UTF-8 `[208, 158, 208, 191, 209, 143]`:
  - unsigned `uint8_t` (Python и верный C++): `0xc725d793f705e717`.
  - signed `char` (знаковое расширение `0xFFFFFFFFFFFFFFXX`): `0x76646a3ee1b6eb17`.
- Доля совпадений ошибочного signed-варианта на 6 657 строках `data/speech_lines.csv`: **0 / 6 657 (0.00%)**.

Требование к `vpk_voice`: всегда приводить байт через `static_cast<std::uint8_t>(b)` до XOR.

## 4. Привязка голоса к телу NPC (0 новых байт в `NpcPool`)

Функция `speech_voice_identity(const NpcPool& pool, NpcId id)` уже написана в `src/game/speech.h:110-146` и возвращает `SpeechVoiceIdentity{voiceIdx, pitchOffsetCents}`. Она вычисляет индекс актёра `0..25` и сдвиг высоты `-45..+45` центов детерминированно из `pool.faction(id)`, `pool.sex(id)`, `pool.age(id)`, `pool.look(id)` и `id` без расширения `NpcPool` (`src/game/npc_pool.h:239-277`). Порядок индексов `0..25` точно совпадает со строками `tools/tts_voiceover/voice_cast.csv`:
- `CITIZENS`: `0..6` (по 132..179 строк в V2+V5);
- `LIQUIDATORS`: `7..11` (по 203..251);
- `SCIENTISTS`: `12..16` (по 195..236);
- `CULTISTS`: `17..21` (по 207..235);
- `WILD`: `22..25` (по 267..285);
- `ANY`: все `0..25` (по 35..49).

**Важный факт для устранения смены голосов:** каждая строка `data/speech_lines.csv` озвучена ровно **одним** актёром (`Lines with >1 distinct voice_id: 0`). Проверка всех комбинаций `(situation, faction, voice_idx)` с учётом полки `ANY` показала: **338 / 338 (100.00%)** корзин содержат минимум 1 клип нужного актёра (`zero_exact = 0`).

Чтобы один NPC не говорил попеременно чужим голосом и полом:
1. В `speech_pick_conditional` / `speech_line_index` (`src/game/speech.cpp:166-240`) добавить необязательный фильтр по `voiceIdx` (предпочитать строки, чей `recordedVoiceIdx == speech_voice_identity(pool, speaker).voiceIdx`, с откатом к совпадению пола и затем ко всей корзине).
2. На воспроизведении передавать `pitch = std::exp2(out.voice.pitchOffsetCents / 1200.0f)` (`0.974..1.026`).
3. Для искажения по расстоянию, стенам и этажу использовать уже существующую `game::sound_eval_point()` (`src/game/sound_field.h:183`, `src/game/sound_field.cpp:1849`) и `AudioSystem::update()` (`src/audio/audio_system.cpp:202-265`). Для фильтра противогаза проверять надетый `head_gasmask` (`src/game/body_mesh_table.h:69, 101`) и гнать сэмплы через полосовой `StateVariableFilter` (`src/audio/dsp_math.h:73-127`).

## 5. Локальная установка и `.gitignore`

- Добавлены строки `*.vpk` и `/data/voicepacks/` в `.gitignore:118-120`.
- Создан загрузчик `tools/fetch_voicepacks.ps1` (Windows PowerShell 5.1, без `&&`, проверка AST: `0` ошибок). Режимы: `-FromLocalDir <path>` (мгновенное копирование без сети) и скачивание через `gh release download` из 3 релизов (`voicepacks-v2-2026-12-19`, `voicepacks-v3-2026-12-20`, `voicepacks-v5-2026-12-20`). Проверяет размер и SHA-256 по манифестам.
- Выполнено копирование всех 6 `.vpk` и 6 `.vpk.json` в `C:\gigahrush2\data\voicepacks\`. Проверка `git check-ignore -v data/voicepacks/voice_ru_v2.vpk` подтвердила правило `.gitignore:120:/data/voicepacks/`.

## 6. Точные точки проводки речи в игре (стыковка с `NEON-93`)

Существующие точки, где рождается и рисуется речь:
- **Выкрики NPC рядом (главный цикл):** `src/app/main.cpp:1671-1702` вызывает `game::nearest_speaker()` и `game::speech_say(..., &speechSit, &speechCond, game::kVerbNone, &lineIdx)`. В этой же области уже доступны `talker` (`NpcId`), `talkerEnt` (`Entity`), `lineIdx` (`uint16_t`), `speechLine` (`const char*`), `speechSit` и `activeLayer`.
- **Субтитр в HUD:** `src/app/app_ui_dispatch.cpp:348-350` передаёт `ctx.speechLine` в `hctx.speechLine`, отрисовка и затухание в `src/app/hud_ui.cpp:346-362`.
- **Диалог (реплика узла):** `src/game/conversation.cpp:114-187` (`say_node`) пишет текст в `ctx.line` (показ в `src/app/app_ui_dispatch.cpp:1819-1821`).

Готовая 15-строчная схема вставки в `src/app/main.cpp` сразу после строки `1699` (`speechAt = doneTick;`) после готовности `vpk_voice` от `NEON-93`:

```cpp
if (speechLine != nullptr && speechLine[0] != '\0' && lineIdx != game::kSpeechNoLine) {
    const game::SpeechOutcome so = game::speech_outcome_of(pool, talker, lineIdx);
    const std::uint64_t textHash = fnv1a64_utf8_unsigned(game::kSpeechText[lineIdx]);
    const vec3 mouthPos = (reg.valid(talkerEnt) && reg.all_of<Transform>(talkerEnt))
                              ? reg.get<const Transform>(talkerEnt).pos + vec3{0.0f, 0.0f, 1.55f}
                              : earTr->pos;
    const float pitchMult = std::exp2(static_cast<float>(so.voice.pitchOffsetCents) / 1200.0f);
    audioSys.play_voice_by_text_hash(
        textHash, mouthPos, activeLayer,
        so.levelDb, pitchMult,
        static_cast<std::uint32_t>(talkerEnt) + 1u,
        (so.flags & game::kSpeechFlagWhisper) != 0u);
}
```

Примечание: `game::speech_outcome_of()` (`src/game/speech.h:148-160`) уже вычисляет `levelDb` (`44` / `60` / `86` дБ), `flags` и `voice{voiceIdx, pitchOffsetCents}` без правки заголовков `src/game/`. Отдельно для `say_node()` в диалоге передаётся тот же `fnv1a64_utf8_unsigned(dialogue_text_ru)` и позиция головы `ctx.npcBody` (`src/app/app_ui_dispatch.cpp:294`).
