> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# 🔧 БОЕВОЙ ПЛАН НА СЕГОДНЯ: 4 ВОЛНЫ (`2× NEON` [УМНЫЕ] + `2× HYDROGEN` [КОНВЕЙЕР]) — КОПАЕМСЯ В РЕАЛЬНОМ ГОВНЕ (БЕЗ ТРЕЙЛЕРА)

> **ЖИВОЙ СТАТУС (`2026-12-16`, `HEAD d0d4758d`) — ИСТОРИЧЕСКИ ВЫПОЛНЕН НА ~90%!**
> Большинство задач ниже уже влиты в `origin/main` в волнах 1–4 (`79106eaf..d0d4758d`): переписаны все **15 модулей этажей**, добавлены `#7 Котельная`, VRAM-щит по `VK_EXT_memory_budget`, Windows-упаковка (`gigahrush2.ico`, `.rc`), 101 GLB + 145 слоёв `body_atlas`, перки/квесты/крафт/921 реплика/53+31 CC0 WAV, вынесен `bloknet_ui`.
> **Актуальная очередь теперь перенесена в:** [`19_NEON_ARMY_WAVE_4_5_6_EXECUTION_PLAYBOOK.md`](design_audits/19_NEON_ARMY_WAVE_4_5_6_EXECUTION_PLAYBOOK.md), [`20_DEEP_GAMEDESIGN_BLINDSPOTS_AND_NEXT_BREAKTHROUGHS.md`](design_audits/20_DEEP_GAMEDESIGN_BLINDSPOTS_AND_NEXT_BREAKTHROUGHS.md) и [`H_WAVE_DATA_AND_AUDIO_SWEEP.md`](hydrogen_blueprints/H_WAVE_DATA_AND_AUDIO_SWEEP.md) (`H-1`/`H-3` по `items.csv` ждут окончания заморозки `П3–П4а` Жирняка).

> **Архивная дата плана:** `2026-12-13` · **База создания:** `HEAD d393a651` (`main`) · **Устав роя:** [`Docs/PROMT_DOLBEZHKI_GH2_COMPACT.md`](PROMT_DOLBEZHKI_GH2_COMPACT.md).
> **Правильное разделение моделей:**
> - **NEON (Волны N1 и N2 — УМНЫЕ):** сложная инженерия, архитектура 3D-инжест пайплайна, хирургия планировок `khrushi`/`blame`/`padic` под `StandField`, новый этаж-модуль в 48 словах `module_words.txt`, вынос `bloknet` из `main.cpp`, VRAM-щит `VK_EXT_memory_budget`, Windows-упаковка и глубокий дебаг багов ядра `[файл:строка]`.
> - **HYDROGEN (Волны H1 и H2 — ПРОЩЕ / КОНВЕЙЕР ПО РЕЛЬСАМ):** чёткие шаблонные задачи без архитектурной импровизации — массовый прогон скачанных CC0 3D-моделей через готовый скрипт `tools/ingest_prop_glb.py`, наполнение открытых таблиц `data/*.csv` строго по шаблону колонок (перки, эффекты, квесты, диалоги, рецепты, лут), 2D-атласы нарядов `looks.csv` и прогон сборок/скриншотов `capture_showcase.py`.

---

## 0. КАРТА РАЗДЕЛА: ЧТО ЗАБРАЛ СЕБЕ ЖИРНЯК vs ЧТО ОН НЕ ЗАБРАЛ (100% НАШЕ СЕГОДНЯ!)

### Забрано линиями Жирняка (туда НЕ лезем, чтобы 0 конфликтов):
- **Линия А:** `П2 → П2б → П2в` (вещь в руке), потом `Р18б` (отсвет в симе), `Р19` (палитра 256 веществ / 8 бит атом), `Р16`, `Р2`, «зоны покрывают весь воздух».
- **Линия Б:** `ЗВ-Н` (звуки дверей/ящиков/трупов), `ЗВ5б-2` (Сэбин по узлам + FDN), `ЗВ7` (музыка/фоны), снос `spawn_ball`, снос 31 ветки `--action` из `main.cpp` (`GIGA_ACTIONS`).
- **Линия В:** `СТ4` (ведение в окно `zones.stand`), `СТ5`, `СТ6`, `СТ4½` («ноги — сила»), `Р17 6а` (камера над миром + якорь `S20.3`), `Р14 шаг 5`, `М3 г3–д → М1` (мозги).
- **Kodoku:** сэмплы выстрелов (`ТТ/Наган/ППШ/пулемёты`), остаток шагов по покрытиям, музыка.

### НЕ ЗАБРАНО ЖИРНЯКОМ — ГОРИТ ПРЯМО СЕЙЧАС И ПОЛНОСТЬЮ В НАШЕЙ ЗОНЕ (`open` + `shell`):
1. **Сломанные планировки всех 3 этажей (`src/game/floors/{khrushi,blame,padic}/`)** — Жирняк прямо списал их на модули (`СТ2`/`СТ3`):
   - На **`F6 khrushi`** мебель запирает **43% комнат (`82%` санузлов, `80%` кухонь!)** — жители не могут зайти, `StandField` честно показывает 438 комнат без места покоя!
   - На **`F5 blame`** после `СТ3` из 20 021 клетки разбилось на **242 изолированных острова** (главная компонента — всего **2 зоны**!), потому что раньше «связь» шла по вертикальным стволам 3×3 пилонов, куда тело не залезет!
   - На **`F4 padic`** нужно вычистить тесные/заблокированные пролёты и довести интерьеры под новые 3D-пропы.
2. **40 из 51 пропа в `data/props.csv` — всё ещё убогие `Box` и `CylinderZ`** (`bed_cot`, `kitchen_stove`, `kitchen_table`, `sofa`, `toilet_pan`, `sink`, `radiator`, `electrical_shield`, `water_valve`, `fuel_barrel`, `acid_barrel`, `water_barrel`, `gas_cylinder`, `grenade`, `breach_charge`, `workbench`, `lathe`, `lab_bench`, `medicine_cabinet`, `notice_board`, `drinking_fountain`, `street_lamp`, `flood_lamp` и др.) — **наша 100% зона!**
3. **Новый 4-й открытый этаж-модуль (`src/game/floors/` + `data/floors.csv`)** — Жирняк прямо написал: *«новые этажи-модули — можно, больше этажей — лучше»* (строго в 48 словах `tools/module_words.txt`, 0 правок ядра!).
4. **Разнообразие толпы и одежды (`assets/models/looks.csv`, `data/look_rules.csv`, `data/faction_gamut.csv`)** — Жирняк это не трогает, а новые `256×256` атласы нарядов/головных уборов (ватник, роба ЖЭК, химзащита, халат, кожанка) мгновенно оживят 600 тел на этаже!
5. **Прямой долг Хрущнета в `main.cpp` → `src/app/bloknet_ui.{h,cpp}` + CSV с `ru`** — Жирняк прямо попросил вынести `+120` строк логики Хрущнета из `main.cpp` и убрать русские литералы постов из C++ (`CANON S27.4`).
6. **VRAM-щит Windows/4 ГБ GPU (`VK_EXT_memory_budget` автопрофиль `2K/1K/512`) + Windows Release упаковка (`tools/win/`, `cmake/GigaPackaging.cmake`)** — Жирняк на Mac с unified memory, за Windows-игроков на 4 ГБ видеокартах и чистый `.exe` без консоли/SDK отвечаем мы (`problems.md §90.5`).
7. **Пустые/полупустые открытые таблицы контента (`data/*.csv`):**
   - `quests.csv` — всего **1 строка**!
   - `craft_recipes.csv` — всего **42 рецепта**!
   - `perks.csv` + `effects.csv` — после **`Б8`** (`c3b2ddb8`) маска выросла до **384 бит** и ожили все 12 величин — можно заливать десятки рабочих перков!
   - `dialogue_nodes.csv`, `dialogue_answers.csv`, `speech_lines.csv`, `loot_profiles.csv`, `containers.csv`, `materials.csv` (новые вещества в конец!).
8. **Глубокий QA-дебаг реальных дыр ядра** (`[файл:строка] + --exec + замер`): Жирняк сам просит присылать реальные найденные баги (как `prop_wall_yaw` и 1 ГиБ на F4).

---

## 1. ГОТОВЫЙ 3D-ПАЙПЛАЙН (НЕ ГЕНЕРИМ ГЕОМЕТРИЮ РУКАМИ В PYTHON!)

Точный контракт из `tools/gen_mesh_pack.py:177-252` и `tools/gen_prop_table.py:192-199`:
- `assets/models/props/<id>.glb` — ровно 1 узел `name == <id>`, без `translation/rotation/scale/matrix`, `mode=4` треугольники, `POSITION`/`NORMAL`/`TEXCOORD_0` + `indices`, оси glTF (`+X` лево, `+Y` верх, `+Z` перёд), опциональные пустышки `muzzle`/`grip2`/`lamp`.
- `assets/models/props/<id>_atlas.png` — строго **`256×256` RGB 8-bit PNG**.
- В `data/props.csv`: `shape = Model`, колонки `size_x_m, size_y_m, size_z_m` пустые → `python tools/gen_mesh_pack.py; python tools/gen_prop_table.py`.

**3-канальный пайплайн без ручного «говно-моделинга»:**
1. **Канал 1 (Главный — CC0 из сети):** **Poly Haven API** (`api.polyhaven.com/assets?t=models`), **Quaternius / Kenney (CC0)**, **Sketchfab API** (строго `downloadable=true`, `license=cc0`), **OpenGameArt CC0** → даёт 75–80% всей мебели, бочек, канистр, станков, сантехники и ламп с нулём AI Disclosure!
2. **Канал 2 (Image-to-3D для уникальной советской хтони):** наш `image-generator` (Nano Banana) → чистый реф → **Hunyuan3D-2 / TRELLIS / TripoSR** → сырой `.glb` с UV и текстурой (для чугунной батареи МС-140, щитка ЩРН, тушёнки ГОСТ, аптечки АИ-2, `breach_charge`).
3. **Канал 3 (Авто-нормализатор `tools/ingest_prop_glb.py` + Blender CLI / GitHub `ahujasid/blender-mcp`):** ставим `winget install BlenderFoundation.Blender` + `pip install trimesh pygltflib requests` → **одной командой** превращает любой скачанный `.glb`/`.obj` в 100% валидный ассет движка (слияние в узел `<id>`, запекание матриц, масштаб в реальные метры `props.csv`, `Decimate` до `350–900` tris, пережим/бейк текстуры в `256×256` RGB PNG, запись лицензии в `assets/models/props/PROVENANCE.csv`, автопроверка `gen_mesh_pack.py`).

---

## 2. ЧЕТЫРЕ БОЕВЫЕ ВОЛНЫ НА СЕГОДНЯ (`2× NEON` [УМНЫЕ] + `2× HYDROGEN` [КОНВЕЙЕР])

### 🧠 ВОЛНА N1 (**NEON — УМНЫЕ**, 4 слота параллельно) — «3D-ПАЙПЛАЙН, ХИРУРГИЯ ПЛАНИРОВОК `F6/F5` ПОД `СТ3` И ВЫНОС ХРУЩНЕТА»

*Почему первым идёт Neon:* здесь нужна тяжёлая инженерная голова — починить 82% запертых комнат, связать 242 острова `F5 Blame`, построить 3D-автоконвертер для Hydrogen и аккуратно развязать `bloknet_ui` с `main.cpp`!

| Слот | Модель & Роль | Disjoint File Scope | Задача и измеримый DoD |
|---|---|---|---|
| **N1-1** | **NEON** · `3D-Pipeline Architect` | `tools/ingest_prop_glb.py` *(new)*, `tools/fetch_cc0_models.py` *(new)*, `assets/models/props/PROVENANCE.csv` *(new)*, `Docs/3D_ASSET_PIPELINE_SKILL.md` *(new)* | Построить **готовый 3D-пайплайн под ключ**: 1) `fetch_cc0_models.py` — автопоиск и скачивание CC0 `.glb` с Poly Haven API / Quaternius / Sketchfab CC0; 2) `ingest_prop_glb.py` — нормализация любого `.glb`/`.obj` (1 узел `<id>`, 0 матриц, `mode=4`, масштаб в метры `props.csv`, `Decimate <= 900 tris` через Blender CLI / `trimesh`, авто-атлас `256×256` RGB PNG, пустышки `muzzle`/`grip2`/`lamp`, тест `gen_mesh_pack.py`); 3) `PROVENANCE.csv` (лицензия/URL каждой модели); 4) пошаговая инструкция-рельсы для Hydrogen. Прогнать вживую на 2 CC0-моделях (`fuel_barrel`, `kitchen_table`) до зелёного `gen_mesh_pack.py`! |
| **N1-2** | **NEON** · `Floor Surgeon (F6 Khrushi)` | `src/game/floors/khrushi/khrushi_gen.cpp`, `src/game/floors/khrushi/khrushi_module.cpp` | **Главный фикс геймплея по диагнозу `СТ3`:** сейчас на `F6` мебель запирает **43% комнат (`82%` санузлов, `80%` кухонь!)** и даёт **438 комнат без места покоя**. Прочитать целиком → перестроить расстановку унитазов/раковин/плит/столов/коек так, чтобы в КАЖДОЙ комнате оставалось чистое место покоя `StandField` `(4×4×8 атомов)` + проход `>= 1.0 м` от двери! Не добавлять слов вне `tools/module_words.txt`. **DoD:** `ctest 11/11`, замер `[zones]`/`[stoyanie]` — падение числа недостижимых комнат в разы! |
| **N1-3** | **NEON** · `Floor Surgeon (F5 Blame + F4 Padic)` | `src/game/floors/blame/blame_gen.cpp`, `src/game/floors/blame/blame_module.cpp`, `src/game/floors/padic/padic_gen.cpp` | **Второй фикс диагноза `СТ3`:** в `F5 Blame` из-за вертикальных 3×3 стволов лобби распалось на **242 изолированных острова (главная компонента = всего 2 зоны!)**. Связать ключевые ярусы и лобби `F5` проходимыми мостками/лестничными переходами (строго в 48 словах `module_words.txt`), плюс прочистить узкие места мебели на `F4 Padic`. **DoD:** `ctest 11/11`, рост главной связной компоненты `[zones]` на `F5` с 2 зон до реальной связной сети! |
| **N1-4** | **NEON** · `Bloknet Decoupler + Core Bug Hunter` | `src/app/bloknet_ui.{h,cpp}`, `data/bloknet_posts.csv` *(new)*, минимальный срез в `src/app/main.cpp` + read-only аудит в `markoaudit/plans/risk-register-2026-12-13.md` | 1) **Прямой долг от Жирняка:** вынести сборку `BloknetLiveSnap` и логику из `main.cpp` в `bloknet_ui.cpp` (в `main.cpp` — только вызов 1 функции!) и убрать русские литералы постов из `bloknet_ui.cpp:212-402` в `data/bloknet_posts.csv` с колонкой `ru` (`CANON S27.4`). 2) Сдать 3–5 реальных воспроизводимых багов ядра в формате `[файл:строка] + --exec + замер` (599k клеток без узла звука на F4, `light_vis_bake` 1040 мс, MSVC `/W4` ворнинги). |

---

### ⚙️ ВОЛНА H1 (**HYDROGEN — КОНВЕЙЕР ПО РЕЛЬСАМ**, 6 слотов параллельно) — «ЗАМЕНА 26 КОРОБОК НА 3D `.glb` + НАПОЛНЕНИЕ ПУСТЫХ CSV»

*Почему здесь Hydrogen:* после того как Neon (`N1-1`) выдал готовый скрипт `tools/ingest_prop_glb.py` + `fetch_cc0_models.py`, а `Б8` и `quests.csv` имеют строгие готовые схемы колонок — Hydrogen спокойно и массово гонит конвейер без риска сломать архитектуру!

| Слот | Модель & Роль | Disjoint File Scope | Задача по жёстким рельсам и DoD |
|---|---|---|---|
| **H1-1** | **HYDROGEN** · `3D Ingest: Квартира (8 шт.)` | `assets/models/props/{bed_cot,kitchen_table,kitchen_stove,sofa,bench,toilet_pan,sink,radiator}.{glb,_atlas.png}` | По рельсам `Docs/3D_ASSET_PIPELINE_SKILL.md` скачать CC0-модели (`radiator` через Nano Banana/Image-to-3D) → прогнать `tools/ingest_prop_glb.py` → записать источники в `PROVENANCE.csv`. Проверка каждого файла через `gen_mesh_pack.py`! |
| **H1-2** | **HYDROGEN** · `3D Ingest: Пром и Бочки (10 шт.)` | `assets/models/props/{fuel_barrel,acid_barrel,water_barrel,gas_cylinder,fuel_canister,acid_canister,electrical_shield,water_valve,workbench,lathe}.{glb,_atlas.png}` | Прогнать 10 промышленных и 3D-Noita пропов через `fetch_cc0_models.py` + `ingest_prop_glb.py` с контрастными `256×256` атласами (различимые цвета/трафареты для топлива, кислоты, воды, газа!). |
| **H1-3** | **HYDROGEN** · `3D Ingest: Бой, Лампы, Быт (8 шт.)` | `assets/models/props/{grenade,breach_charge,concrete_breaker_grenade,notice_board,medicine_cabinet,drinking_fountain,street_lamp,flood_lamp}.{glb,_atlas.png}` | Прогнать 8 моделей взрывчатки, ламп (с пустышкой `lamp`) и настенных объектов через `ingest_prop_glb.py`. *(L1 подключает все 26 моделей в `data/props.csv` + `gen_mesh_pack.py` + `gen_prop_table.py` одним зелёным коммитом!)* |
| **H1-4** | **HYDROGEN** · `CSV: Перки и Эффекты Б8` | `data/perks.csv`, `data/effects.csv`, `data/conditions.csv` (строки СТРОГО В КОНЕЦ!) | Под оживший **`Б8`** (`384` бита, все 12 величин живы!) добавить `+30–40` сбалансированных перков и эффектов с точным выводом чисел в колонке `note` (4 ветки: бой / инженерия / скрытность / выживание). `0` мёртвых колонок, зелёный `csv_columns`! |
| **H1-5** | **HYDROGEN** · `CSV: Квесты, Диалоги, Речь` | `data/quests.csv`, `data/dialogue_nodes.csv`, `data/dialogue_answers.csv`, `data/speech_lines.csv` (строки СТРОГО В КОНЕЦ!) | Сейчас в `quests.csv` **всего 1 строка**! Добавить `+12–15` рабочих желаний на существующих атомах `conditions.csv`, расширить ветки ответов по 6 фракциям и докинуть `+150` живых реплик в `speech_lines.csv` (быт, страх, бой, аварии сетей, Самосбор). |
| **H1-6** | **HYDROGEN** · `CSV: Крафт и Лут` | `data/craft_recipes.csv`, `data/loot_profiles.csv`, `data/containers.csv` (строки СТРОГО В КОНЕЦ!) | Расширить `craft_recipes.csv` с 42 до ~80 осмысленных рецептов на 8 осях `craft_axes.csv` и живых `items.csv` (фильтры, бинты, патроны, факелы, гранаты, ремкомплекты, взрывчатка), проверить отсутствие бесконечного арбитража цен! |

---

### 🧠 ВОЛНА N2 (**NEON — УМНЫЕ**, 4 слота параллельно) — «НОВЫЙ 4-Й ЭТАЖ, VRAM-ЩИТ ДЛЯ 4 ГБ GPU, WINDOWS-УПАКОВКА И ДИВЕРСИФИКАЦИЯ ТОЛПЫ»

*Почему здесь снова Neon:* чистая инженерия высокого уровня в наших разрешённых зонах `open` + `shell`, делающая игру на порядок глубже, красивее и запускаемой на обычных ПК!

| Слот | Модель & Роль | Disjoint File Scope | Задача и измеримый DoD |
|---|---|---|---|
| **N2-1** | **NEON** · `New Floor Architect (Этаж #7: Техблок / Котельная)` | `src/game/floors/boiler/` *(new: `boiler.h`, `boiler_gen.cpp`, `boiler_module.cpp`)*, `data/floors.csv` (строка в конец) | Построить **новый полноценный 4-й этаж-модуль** строго на 48 закрытых словах `tools/module_words.txt` (0 правок ядра!): высокие многоуровневые залы с мостками и лесенками (прямой запрос игроков ГХ1!), 4 живые сети (`power/water/gas/vent`), бочки/баллоны/станки, гарантированная связность `StandField` и гермоблок. |
| **N2-2** | **NEON** · `VRAM Shield Engineer (Shell)` | `src/render/material_textures.{h,cpp}`, `src/render/vk_device.{h,cpp}`, `src/app/ui_shell.{h,cpp}` | Реализовать **автопрофиль `tex_mip_skip` по `VK_EXT_memory_budget`** при старте (`>= 5.2 ГБ` → `2K`, `2.4–5.2 ГБ` → `1K` `-444 MiB`, `< 2.4 ГБ` → `512` `-555 MiB`) + живой переключатель качества текстур в меню настроек + безопасный OOM-откат, чтобы 4 ГБ видеокарты Windows не захлёбывались! |
| **N2-3** | **NEON** · `Windows Release & Packaging Engineer` | `tools/win/*`, `cmake/GigaPackaging.cmake`, `assets/icon/*` | Добить чистую автономную сборку Windows: подсистема `WIN32` (без чёрной консоли в релизе), иконка `.ico`, `PerMonitorV2` DPI-манифест, 100% проверка кириллических путей (`SDL_GetPrefPath`), полное копирование 158 звуков Kodoku + `assets/models` + `assets/lore` + `data/textures` в `dist/gigahrush2`! |
| **N2-4** | **NEON** · `Crowd & Look Visual Engineer` | `assets/models/looks.csv`, `data/look_rules.csv`, `data/faction_gamut.csv`, новые `256×256` атласы одежды/маски в `assets/models/` | Добавить **6–8 новых советских нарядов** (ватник, синяя роба ЖЭК, химзащита ОЗК, медицинский халат, кожанка мародёра, куртка-спецовка) с масками слотов `R = slot × 16` под `gen_mesh_pack.py` — 600 жителей перестанут быть одинаковыми клонами! |

---

### ⚙️ ВОЛНА H2 (**HYDROGEN — КОНВЕЙЕР QA & ДОБИВКА**, 4 слота параллельно) — «ОСТАТОК 3D-ПРОПОВ, 12-SHOT SHOWCASE И СЛЕПЫЕ КРИТИКИ»

*Почему в финале дня Hydrogen:* добить оставшиеся `Box`/`CylinderZ` пропы по уже обкатанному конвейеру + прогнать автоматический визуальный харнесс и 2 независимых слепых критика (проверить глазами всё, что наворотили волны `N1 + H1 + N2`!).

| Слот | Модель & Роль | Disjoint File Scope | Задача и DoD |
|---|---|---|---|
| **H2-1** | **HYDROGEN** · `3D Ingest: Остаток пропов (8–10 шт.)` | `assets/models/props/{lab_bench,lift_button,lift_panel,bare_bulb,padic_stair_bulb,bundle,fuel_canister,napalm_canister,toxic_canister,wood_box}.{glb,_atlas.png}` | Добить оставшиеся примитивы из `data/props.csv` через `ingest_prop_glb.py` — вывести покрытие 3D-моделей пропов с `11/51` (21%) до **`45+/51` (~90%)**! |
| **H2-2** | **HYDROGEN** · `Showcase Harness 12-Shot` | `tools/capture_showcase.py` | Расширить `capture_showcase.py` до 12 ракурсов (добавить `boiler` этаж #7, крупные планы новой мебели/бочек/толпы, паритет `1K`/`512` и авто-вывод `[zones]`/`[stoyanie]` + `[report]` VRAM). Прогнать полный захват на Release-билде! |
| **H2-3** | **HYDROGEN** · `Blind Visual Critic Alpha` | Read-only осмотр 12 PNG из `_tmp_qa/` (свежий контекст `< 150k`!) | Слепой осмотр всех новых 3D-моделей, раздвинутых комнат `F6`/`F5`, нового этажа и нарядов по 8 осям (`0` парящих пропов, `0` протыканий стен, `0` битых атласов/мадженты). Вердикт `PASS / FAIL` + конкретный список `Sev-1/Sev-2`. |
| **H2-4** | **HYDROGEN** · `Blind Visual Critic Beta + Sync Docs` | Read-only осмотр 12 PNG + обновление `Docs/TRAILER_ONE_PAGE_PLAN.md` | Второй независимый критик + фиксация всех замеренных цифр ДО → ПОСЛЕ (число 3D-моделей, связность `[zones]` F6/F5, VRAM `2K/1K/512`, список багов ядра для Жирняка). |

---

## 3. КОНВЕЙЕРНЫЙ ПОРЯДОК ЗАПУСКА СЕГОДНЯ

1. **Подготовка (2 мин):** поставить `Blender` (`winget install BlenderFoundation.Blender`) + `pip install trimesh pygltflib requests` (или стартануть `N1` параллельно, пока качается!).
2. **Запуск Волны N1 (4× NEON):** мгновенно без предварительного `ctest`.
3. Как только `N1-1` сдал `tools/ingest_prop_glb.py` + `fetch_cc0_models.py` → L1 коммитит `--only` и **тут же пускает Волну H1 (6× HYDROGEN)** на массовый 3D-инжест и CSV-таблицы!
4. После сдачи `N1-2/3/4` и `H1` → L1 собирает единый `build-win/`, гоняет `gen_mesh_pack.py` / `gen_prop_table.py` + `ctest 11/11`, коммитит `--only`, пушит в `origin/main` → **пускает Волну N2 (4× NEON)** → и закрывает день **Волной H2 (4× HYDROGEN)** с полным Visual QA!
