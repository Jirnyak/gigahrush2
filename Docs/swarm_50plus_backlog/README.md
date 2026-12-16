> **ЗАКОН ЯДРА:** [`Docs/00_CORE_LAW_READ_FIRST.md`](../00_CORE_LAW_READ_FIRST.md) · **УСТАВ:** [`00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md`](00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md)

# ДИСПЕТЧЕРСКАЯ ДОСКА РОЯ 50+ АГЕНТОВ (`Docs/swarm_50plus_backlog/`)

Этот пакет содержит **1000 атомарных, непересекающихся задач (`GH2-0001 .. GH2-1000`)**, рассчитанных на одновременную работу **50+ агентов разной мощности** без единого конфликта между собой и без нарушения границ ядра Жирняка (`S34/S35`, `tools/core_boundary.txt`, `tools/core_lock.txt`, заморозка `П3 → П4а`).

---

## 1. Карта 7 файлов пакета

1. [`README.md`](README.md) — этот файл: матрица рассадки 50+ слотов, шаблоны промтов для T1/T2/T3, правила приёмки L1.
2. [`00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md`](00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md) — 30-секундный онбординг, Красная Стена, заморозка `П3–П4а`, все потолки таблиц, золотые пины `ctest`, Zero-Conflict Sharding.
3. [`01_SHARD_FLOORS_MACRO_MESO_MICRO_300_TASKS.md`](01_SHARD_FLOORS_MACRO_MESO_MICRO_300_TASKS.md) — **`GH2-0001 .. GH2-0300`** (`300` задач): 15 существующих этажей (Макро/Мезо/Микро) + 5 новых будущих модулей (`#10, #11, #16, #17, #-3`).
4. [`02_SHARD_DATA_LORE_ECONOMY_DIALOGUES_250_TASKS.md`](02_SHARD_DATA_LORE_ECONOMY_DIALOGUES_250_TASKS.md) — **`GH2-0301 .. GH2-0550`** (`250` задач): все открытые `data/*.csv` и `assets/lore/*.tsv` + отложенная `POST-P4A` очередь `data/items.csv`.
5. [`03_SHARD_3D_2D_AUDIO_ART_200_TASKS.md`](03_SHARD_3D_2D_AUDIO_ART_200_TASKS.md) — **`GH2-0551 .. GH2-0750`** (`200` задач): CC0 3D-пропы, 3D-люди, Nano Banana 2D-текстуры (`body_atlas <= 255`), CC0 48 кГц WAV и аудит `data/textures/*.ktx2`.
6. [`04_SHARD_SHELL_UI_SHADERS_PERF_150_TASKS.md`](04_SHARD_SHELL_UI_SHADERS_PERF_150_TASKS.md) — **`GH2-0751 .. GH2-0900`** (`150` задач): открытые `src/app/`, `src/render/`, `shaders/`, мини-игры `src/game/programs/` + `POST-P4A` (`П4б`, `inventory_ui`, `input`).
7. [`05_SHARD_QA_VERIFICATION_STEAM_AND_CORE_RFC_100_TASKS.md`](05_SHARD_QA_VERIFICATION_STEAM_AND_CORE_RFC_100_TASKS.md) — **`GH2-0901 .. GH2-1000`** (`100` задач): 45 визуальных QA-проходов по 15 этажам, 4-State UI, Steam clean-room/VRAM, профилирование, доказательные Core RFC для Жирняка.

---

## 2. Матрица безопасной рассадки 50+ агентов (0 пересечений по файлам)

| Группа слотов | Кол-во слотов | Рекомендуемый Tier | Шард | Правило непересечения |
|---|---:|---|---|---|
| `FLOOR-01 .. FLOOR-15` | 15 | `T2-MED` / `T3-HARD` | Shard 01 (`GH2-0001..0270`) | Строго **1 агент = 1 папка** `src/game/floors/<floor>/`. |
| `FLOOR-NEW-1 .. 5` | 5 | `T3-HARD` | Shard 01 (`GH2-0271..0300`) | 5 новых папок (`cantina`, `clinic_lab`, `vent_tower`, `laundry`, `cryo_vault`), staging без правки `floors.csv` до приёмки L1. |
| `DATA-CSV-01 .. 10` | 10 | `T1-EASY` / `T2-MED` | Shard 02 (`GH2-0301..0490`) | 1 агент = 1 уникальный файл (`quests`, `dialogue_nodes`, `dialogue_answers`, `speech_lines`, `loot_profiles`, `containers`, `craft_recipes`, `perks`, `effects`, `conditions`/`transitions`/`materials`/`lights`/`mobs`). |
| `LORE-TSV-01 .. 02` | 2 | `T1-EASY` | Shard 02 (`GH2-0441..0475`) | 1 агент на `bloknet_board.tsv`, 1 агент на `bloknet_feed.tsv`. |
| `ART-3D-01 .. 05` | 5 | `T2-MED` | Shard 03 (`GH2-0551..0640`) | Каждый качает/режет свой набор GLB в `%TEMP%\gh2_prop_<slot>_staged\`. |
| `ART-2D-01 .. 04` | 4 | `T1-EASY` / `T2-MED` | Shard 03 (`GH2-0641..0705`) | Свои файлы PNG/KTX2 + патч `looks.csv`/`face_stamps.csv` в `%TEMP%\`. |
| `AUDIO-01 .. 02` | 2 | `T1-EASY` | Shard 03 (`GH2-0706..0750`) | Свои WAV в `%TEMP%\gh2_audio_<slot>_staged\` + патч для `PROVENANCE.csv` (0 правок `src/audio/`!). |
| `SHELL-UI-01 .. 04` | 4 | `T2-MED` / `T3-HARD` | Shard 04 (`GH2-0751..0815`) | 1 агент = 1 модуль (`hud_ui`, `bloknet_ui`, `craft_ui`, `settings_ui`/`conversation_ui`/`journal_ui`/`imgui_layer`). |
| `SHADER-01 .. 02` | 2 | `T3-HARD` | Shard 04 (`GH2-0816..0855`) | 1 агент на `post_pass`/`volumetric_fog`/`eye_medium`, 1 на `raymarch`/`prop`/`material_look` (по очереди с GPU-замером). |
| `PROG-01 .. 02` | 2 | `T3-HARD` | Shard 04 (`GH2-0856..0880`) | Новые мини-игры в `src/game/programs/` (`tape_decrypt`, `relay_logic` и др.). |
| `QA-RFC-01 .. 04` | 4 | `T1-EASY` / `T3-HARD` | Shard 05 (`GH2-0901..1000`) | Read-only анализ/замеры, отчёты в `Docs/swarm_50plus_backlog/reports/`. |
| **ИТОГО АКТИВНЫХ** | **55 слотов** | T1 + T2 + T3 | Шарды 01–05 | **0 общих файлов на запись!** |

*(Поток `POST-P4A`: тикеты `GH2-0491..0550` и `GH2-0881..0900` включаются в работу сразу после пуша Жирняка `П4а`.)*

---

## 3. Готовый копируемый микро-промт для выдачи любому из 50+ агентов

```text
Ты — слот <SLOT_ID> (Tier: <T1-EASY | T2-MED | T3-HARD>) в рое GigaHrush 2 (C:\gigahrush2).
1. ПРОЧТИ ЦЕЛИКОМ до первой правки:
   - Docs/swarm_50plus_backlog/00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md
   - Твой файл шарда и целевой файл(ы) из скоупа тикетов: <GH2-XXXX .. GH2-YYYY>.
2. ЭКСКЛЮЗИВНЫЙ СКОУП (Disjoint): ТОЛЬКО <указать точный файл/папку>.
   АБСОЛЮТНЫЙ БАН: core-файлы (tools/core_boundary.txt), main.cpp, src/audio/*, заморозка П3-П4а
   (items.csv, poses.csv, нехвостовой props.csv, app_console_cmds.cpp, inventory_ui.*, input.*),
   git add/commit/push/stash, запуск cmake --build build-win.
3. Выполни тикеты строго по DoD. После правок CSV прогони соответствующий tools/gen_*.py дважды.
   После правок этажа бампни k*GenVersion, проверь 0 `//` комментариев и 0 warnings.
4. Сдай L1: TICKET | FILES | VERIFIED (реальные команды и числа ДО->ПОСЛЕ) | NOTES.
```

---

## 4. Скрипт мгновенной проверки целостности бэклога (1000 уникальных ID)

```powershell
python -c "import glob, re; ids=[]; [ids.extend(re.findall(r'^\|\s*(GH2-\d{4})\s*\|', open(p, encoding='utf-8').read(), re.M)) for p in sorted(glob.glob('Docs/swarm_50plus_backlog/0*.md'))]; print('Total:', len(ids), 'Unique:', len(set(ids)), 'Dupes:', len(ids)-len(set(ids)), 'Min:', min(ids), 'Max:', max(ids))"
```
