# Аудит данных: интерактивы, аномалии Самосбора и звуковые таблицы (Волна 3C)

Дата: 2026-12-17. Роль: NEON-56.
Область правок: `data/interactables.csv`, `data/anomalies.csv`, `data/sounds.csv`, `data/sound_cues.csv` и сгенерированные таблицы `src/game/interact_table.{h,cpp}`, `src/game/anomaly_table.h`, `src/game/sound_table.h`, `src/game/sound_cue_table.h`.

## 1. Итоги аудита (ДО и ПОСЛЕ)

| Таблица | Строк (ДО → ПОСЛЕ) | SLOP_SCORE (ДО → ПОСЛЕ) | Мета-жаргон (ДО → ПОСЛЕ) | Длинные тире (ДО → ПОСЛЕ) | Целостность ссылок |
|---|---|---|---|---|---|
| `data/interactables.csv` | 24 → 24 | 36.2 → 0.0 | 5 → 0 | 29.2% → 0.0% | 20/20 `interact_row(...)` из кода и всех 20 этажей, 0 битых |
| `data/anomalies.csv` | 7 → 7 | 0.0 → 0.0 | 0 → 0 | 0.0% → 0.0% | 7/7 видов, ID, порядок сейва и числовые колонки сохранены |
| `data/sounds.csv` | 42 → 42 | 49.1 → 0.0 | 6 → 0 | 35.7% → 0.0% | 222/222 WAV в `data/sounds/` существуют, 0 клиппинга |
| `data/sound_cues.csv` | 21 → 25 | 20.4 → 0.0 | 0 → 0 | 28.6% → 0.0% | 25/25 ссылок на `actions.csv`, `items.csv`, `sounds.csv` валидны |

Проверочные гейты пройдены без ошибок:
1. `lint_russian_slop.py --strict` по 4 таблицам и этому отчёту: `SLOP_SCORE=0.0`, `HARD_ERRORS=0`.
2. `check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS` (`files=1626`, `core=412`, `open=1030`, `shell=133`, `gen=51`).
3. `check_csv_columns.cmake`: `GIGA_CSV_COLUMNS=PASS` (`covered=30/45`, `columns=285`, `live=230`, `gen=45`).
4. Двойной прогон всех четырёх генераторов `tools/gen_*.py` дал побайтно идентичные SHA-256 на 5 файлах `src/game/*_table.{h,cpp}`.

## 2. Таблица `data/interactables.csv`

Проверены все обращения `interact_row("...")` по `src/`, `tests/` и 20 модулям этажей `src/game/floors/`. Все 20 используемых строковых имён найдены в `data/interactables.csv`, пропусков нет. Ещё 4 строки (`corpse`, `light_bulb`, `loot`, `npc`) используются через `InteractKind` и ABI-ординал 2 (`light_bulb`).

Что изменено в таблице:
1. Уточнены пользовательские подписи (`prompt`): `СТАНОК` стал `ТОКАРНЫЙ СТАНОК`, `ЛАБСТОЛ` стал `ХИМСТОЛ` (единообразно с `src/app/craft_ui.cpp`), а 7 бытовых точек нужды получили конкретные действия вместо безликого `ИСПОЛЬЗОВАТЬ`: `ПРИГОТОВИТЬ` (`kitchen_stove`), `ПОЕСТЬ` (`kitchen_table`), `УБОРНАЯ` (`toilet_pan`), `ОТДОХНУТЬ` (`bed_cot`), `ПРИЛЕЧЬ` (`sofa`), `УМЫТЬСЯ И ПОПИТЬ` (`sink`), `ПРИСЕСТЬ` (`bench`). Контракт `tests/suite_props_game.inl:1906` проверен: `serve` сохранил `ИСПОЛЬЗОВАТЬ`, а `bed_cot` возвращает `ОТДОХНУТЬ`, что не совпадает с `kActionNames[kVerbSleep]` (`сон`).
2. Из колонки `note` убраны мета-жаргон (`крафт`, `лут`, `S14.1`), канцелярит и лишние длинные тире. Ординалы, `kind`, `verbs`, `actions`, `disassemble`, `pose_node`, `requires` и `need_item` не тронуты.

## 3. Таблица `data/anomalies.csv`

Все 7 типов Самосбора (`classic`, `wet`, `electric`, `meat`, `maronary`, `istotit`, `veretar`) сохранили идентификаторы, порядок строк (сериализуемый в сейве как `uint8_t`) и числовые параметры (`weight`, `duration_pct`, `spawn_pct`, `seal_shift_s`).

В колонках `effect_ru` и `note` убраны повторяющиеся процентные вставки `(108%)`, `(115%)`, `(118%)`, `(82%)`, `(52%)`, которые дублировали числовые колонки. Тексты переписаны через конкретные физические признаки в кадре и коридоре: мокрый конденсат на бетоне, запах сварки и лопающиеся плафоны, тёплые потеющие стены, чужая сумка в руках, ранний срыв гермодверей и тёплый белый песок на месте пропавших вещей. Отдельная проверка всех трёх текстовых столбцов (`name_ru`, `effect_ru`, `note`) показала 0 нарушений по всем правилам линтера.

## 4. Звуковые таблицы `data/sounds.csv` и `data/sound_cues.csv`

Факт по устройству движка: генератор `tools/gen_sound_table.py` и `AudioSystem::load_sound_files()` берут WAV-дубли из `data/sounds/` (каталога `assets/sounds/` в репозитории нет). В `data/sounds.csv` нет колонок `gain` и `dist`: движок рассчитывает затухание и дальность физически по `level_db` на 1 м через `SoundField` (1/r, преграды, углы, полосы частот) с жёстким лимитером `master_limiter` в `AudioMixer`.

Результаты проверки WAV на диске и ссылок:
1. В `data/sounds.csv` описаны 42 строки и 222 уникальных пути WAV. Все 222 файла существуют в `data/sounds/`, битых путей 0.
2. По сэмплам PCM проверены все 222 файла: файлов с клиппингом (сэмплы >= 32767) нет (`0`), тихих файлов с пиком ниже 0.15 нет (`0`). Самый высокий пик без перегруза у `steps/lino_01.wav` (0.9955) и `steps/lino_11.wav` (0.9958).
3. Уровни `level_db` физически согласованы: сирены Самосбора 118 / 124 / 132 дБ (ревун, активная фаза, Печать Шва), дверь 77 дБ, разбитие стекла 98 дБ, шипение кислоты 72 дБ, газ 78 дБ, выстрелы 125–137 дБ, шаги 52–73 дБ.
4. Все ссылки из `data/materials.csv` (`step`, `impact`, `blast_sound`) и `data/sound_cues.csv` (`action`, `item`, `sound`) валидны, битых связок 0.
5. В `data/sound_cues.csv` обнаружен пробел в озвучке тяжёлого оружия из `data/weapons_ranged.csv`: пулемёты `machinegun` (ПКМ 7.62×54R), `rpl23_lmg` (РПЛ-23), `p41_heavy_mg` (6П41 7.62×54R) и противотанковое ружьё `ptrs_liquidator` (14.5×114) не имели своих строк и стреляли звуком пистолета ПМ 9×18 (125 дБ). Добавлены 4 строки в `data/sound_cues.csv`: `machinegun`, `p41_heavy_mg`, `ptrs_liquidator` привязаны к `shot_762x54r` (136 дБ), `rpl23_lmg` к `shot_762x39` (133 дБ).
6. Из `note` в `data/sounds.csv` и `data/sound_cues.csv` убраны коды `#1`, `#3/#15`, `#7`, `#13`, `#2`, `S1`, `S2`, `RFC-12` и избыточные длинные тире.

Наблюдения вне текущей зоны (для следующих звуковых волн):
1. На диске в `data/sounds/` лежат 65 неиспользуемых WAV-файлов (20 групп: `hermetic_slam`, `gas_cough`, `med_bandage`, `drink`, `eat`, `geiger_click`, `steam_vent`, `water_drip`, `pump_rack`, `workbench_craft`, `lathe_craft`, `terminal_key`, `breaker_switch`, `steel_door_creak`, `wood_break`, `melee_concrete`, `melee_metal`, `radio_static`, `casing_concrete`, `steps/flesh`). Все они в формате моно 48 кГц с чистыми пиками 0.63–0.89 и готовы к подключению в шагах ядра `ЗВ1–ЗВ8`.
2. Часть старых шагов в `data/sounds/steps/` (119 файлов) записана в стерео 44.1 кГц; `AudioSystem::load_sound_files` конвертирует их в моно 48 кГц на старте через `SDL_ConvertAudioSamples` без ошибок, но их можно перекодировать оффлайн ради ускорения старта.

## 5. Проверка идемпотентности кодогенерации (SHA-256)

Все 4 генератора (`gen_interact_table.py`, `gen_anomaly_table.py`, `gen_sound_table.py`, `gen_sound_cue_table.py`) запущены дважды подряд. Хэши первого и второго прогонов совпали на 100%:

| Сгенерированный файл | SHA-256 (прогон 1 = прогон 2) |
|---|---|
| `src/game/interact_table.h` | `0d384b630db0139d12552ba7d81a5912e1c5e715e49a82461a35069a69d7c662` |
| `src/game/interact_table.cpp` | `382f535f2dde10fb915a6b875e14636a5c737fb3016397f9994bf80d97dbaa75` |
| `src/game/anomaly_table.h` | `89171d13257b5f4f0a046994ef40ac61a517b7c7f0c383d8234682d79de6fd23` |
| `src/game/sound_table.h` | `00ad6faccf7b3d36871a57ca4dad616a42e93754b192acf60fc726a1a7cec154` |
| `src/game/sound_cue_table.h` | `5c25580fe7e34d87ff1d8b56dd41fd6c990fd5df2739cc9f73d3696e3fb8a94f` |
