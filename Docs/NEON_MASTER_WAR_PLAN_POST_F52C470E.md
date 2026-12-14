# БОЕВОЙ МАСТЕР-ПЛАН НЕОНОВ ПОСЛЕ РАЗБОРА ВОЛНЫ `f52c470e` (GigaHrush 2 · Эшелоны EPSILON-FINISH & ZETA)

> **Точка отсчёта:** база `origin/main` `f52c470e` (все 8 шагов разбора Jirnyak/Opus 5.5 + 6 срезов `--action` до стены `GIGA_ACTIONS=0/0` + снос сеялок ядра `37b07a60` + откат шейдеров `6c2b8f8e`).
> **Главная стратегия:** работать **без единого повода для ревью-отката**, с честными замерами железа и типа сборки в теле каждого коммита, забрать всё несправедливо или целиком снесённое в **чистом, канон-совместимом виде** (доказуемо быстрее и без хардкода) и добить все 5 задач нашей зоны из [marko-wave-2026-12-13.md](../../markoaudit/plans/marko-wave-2026-12-13.md).

---

## 0. ЧЕСТНЫЙ АУДИТ СДВИНУТОЙ БАЗЫ (`f2b93bf6..f52c470e`) — ЧТО ВЗЯТО, ЧТО СНЕСЕНО И КАК ЗАБИРАЕМ ОБРАТНО

### 0.1. Что уже принято в ядро и не подлежит пересмотру
- Контент открытых таблиц (`conditions +27`, `craft_recipes 42->107`, `containers +15`, `loot_profiles 38->91`, `transitions +48`, `dialogue_nodes +70`, `speech_lines +249`, `effects +140`, `perks ->253` с жёстким потолком `kPerkCount <= 0xFF` в `tools/gen_perk_table.py`).
- Этажи **`#3 collector`**, **`#7 boiler`**, **`#8 archive`** (геометрия, освещение, сети `network_add_*`) + **`#2 depot`** (интегрируется на базе `f52c470e`).
- Распил `src/app/main.cpp` (взято + дочищено `01daf7ae` + срезаны 31 `--action` до `5,153` строк!).
- Рендер-ядро: GPU-куллер `cull.comp`/`gpu_cull_pass`, `Unified Mega-VBO/IBO`, барьеры `VerletPass`/`GpuMediumPass`, потоковый PNG, регулятор VRAM (починен в `0043a36c`: релоад `reload_tier` ждёт остановки сима), `MAILBOX` swapchain, PID-бюджет теней.
- Удаление `floor_dress.*` и `spawn_floor_containers` (`37b07a60`): **теперь свет, станции и ящики на этаже ставит исключительно модуль этажа!**
- Правила приёмки любого нашего коммита отныне (чтобы не было ни одной претензии в ревью):
  1. Ни одного пустого тела коммита: указывать `Windows MSVC Release`, `RTX 3060 Laptop`, точные команды `ctest 11/11` и живого `--shot`/`--prof` (или `--exec`).
  2. Ноль предупреждений компиляции (`/W4 /WX` локально), каждый коммит в серии обязан собираться самостоятельно (под бисект!).
  3. Не трогать чужие активные линии (`Line A`: П2/Р18б/Р19/свет `4,5,6`; `Line V`: СТ4–СТ6/М1; `Kodoku`: звук; `core` файлы).
  4. **Блокнет заморожен до формы макромира; речь про конкретные этажи пока не добавлять (ждёт колонку `condition`).**

### 0.2. Что снесено/откачено и КАК вернуть лучшее честно (без конфликтов и просадки M2 Pro)

| Что снято в `f52c470e` | Реальная причина отката (`marko-wave-2026-12-13.md`) | Как правильно вернуть / исправить в Эшелоне ZETA |
|---|---|---|
| **Весь пакет 18 шейдеров (`6c2b8f8e`)** | 1) На M2 Pro **3-й half-res таргет для среды + `history` + `R16F`** дал `+4..+6.8 мс`; 2) `material_metallic` по номеру строки (запрещено ядром); 3) `kLampGlow=1.85` вместо `0.6`, ручное Z-AO, тон газа `0.58`, подмена `pbr_combine`, провод `1.7 см` при симе `4.4 см`, `B10G11R11` полосы. | **Разделить оптимизацию и магию!** 1) Забрать чистый **ALU/BW выигрыш БЕЗ 3-го полурезного таргета и БЕЗ `B10G11R11`**: `sample_hex_tap` 3->1 цикл + `prop.frag` 5×->1× `look_palette` (`OpImageSample 25->7`), `volumetric_fog`/`shadow_march`/`light_grid` сжатие ALU; 2) Забрать 4 фичи, **прямо одобренные Жирняком**: `roughness` из таблицы, нормаль в полурезном свете, однопроходный ACES и TPDF IGN-дизеринг; 3) Починить **чёрные дыры `acid`** точечно: в `GIGA_LIGHT_SAMPLED` проверять `uPagePool` для `cls==3u && kMatPhase==0u` (всплывающий `rubble`) — **0 лишних буферов, 0 дрейфа по M2!** |
| **`VulkanTextureArray`, стерео-репроекция, перцентили `GpuTimer` (`df7eec08`)** | Неиспользуемый код без читателей в игре. | НЕ воскрешать мёртвый код! Для ресайзов и скорости использовать `VkFence` в `vk_buffer.cpp` + выровненный единый `VkDeviceMemory` в `RaymarchPass` (строго под текущей 2-таргетной архитектурой!) и `vk_renderer`. |
| **8 строителей в `build_models.py` + `rebar_atlas.png` (`217cdfe2`)** | Перебивали CC0 или не сходились SHA; брак АК-47/ПМ, путаница `acid_barrel`/`water_barrel`, `bed_cot`/`lab_bench`/`FIRST AID`. | Прогнать чистый **переприём сырья через `ingest_prop_glb.py`** с полной фиксацией всех аргументов в `PROVENANCE.csv`, закрыть SHA в `bare_bulb_atlas.png`/`sofa_atlas.png` и привести вид к `materials.csv`. |
| **Скрабберы посева в модулях (`7c12511b`)** | После сноса сеялок `37b07a60` скрабберы стали мёртвыми и сносили кнопки лифта. | Скрабберы НЕ возвращать! Все комнаты, станции, ящики и свет ставить **исключительно самим модулем** с нуля на чистых клетках. |

---

## 1. РЕАНИМАЦИЯ НЕОНОВ ЭШЕЛОНА EPSILON (СТРОГО ПО ОТМАШКЕ ПОЛЬЗОВАТЕЛЯ)

> **Статус на `f52c470e`:** `NEON-19` (улучшения 6 этажей + химия `acid`/инертный шлюз) и `NEON-22` (новый 7-й этаж **`#2 depot`**) уже спасены, синхронизированы поверх `f52c470e` и собраны. `NEON-20` и `NEON-21` **запаркованы** в `scratch/epsilon_parked/` и требуют точной перенастройки цели при возрождении:

1. **Возрождение `NEON-20` (`Main.cpp Strangler Phase 3: 5,153 -> <= 3,200 строк + фикс --shot`):**
   - **Важное изменение базы:** ветки `--action` уже вырезаны Жирняком (`GIGA_ACTIONS=0/0`), а `app_fmt.h` уже есть. Проверить актуальный `main.cpp` целиком через `read_file`!
   - **Точный баг `--shot`, доказанный на живом стенде (`[src/app/main.cpp:4391-4401]`):** при смерти игрока до тика `shotFrames` (`!reg.valid(player)` — мобы на `--floor 7` или `--pos` в стене) код ставит `running = false;` и выходит с **`EXIT=0` без записи PNG и без ошибки!**
   - **Что делает `NEON-20` при возрождении:**
     1) Актуализирует черновики `app_render_frame.{h,cpp}` и `app_save_bridge.{h,cpp}` (из `scratch/epsilon_parked/neon20/`) строго под сигнатуры `f52c470e` (без `action`, с `app_fmt.h`, с назначенными инициализаторами как в `01daf7ae`, 0 дублей хелперов!).
     2) Дополнительно выносит `app_console_cmds.{h,cpp}` (регистрация команд консоли с явным `ConsoleCmdCtx&`), сжимая `src/app/main.cpp` до **`<= 3,200` строк**.
     3) Чинит `[src/app/main.cpp:4391-4401]` и `shotDone`: при несохранённом `--shot` печатает громкую диагностику в `stderr` и возвращает ненулевой код выхода (или для death-case принудительно снимает предсмертный кадр перед выходом), чтобы `--shot` никогда не врал `EXIT=0` при пустом файле.
2. **Возрождение `NEON-21` (`GPU Frame-Graph Sync & Pool Sub-Allocation строго на базе 6c2b8f8e`):**
   - **Критично:** старый патч `neon21_render.patch` был под 3 полурезных таргета до `6c2b8f8e` — **НЕ накатывать вслепую!**
   - **Что делает `NEON-21` при возрождении (0 конфликтов с `6c2b8f8e`):**
     1) `vk_buffer.cpp` (`VkFence` + `vkCmdFillBuffer`) уже принят — не дублировать.
     2) В `RaymarchPass` (текущие 2 таргета, 80 Б UBO) — суб-аллокация `halfImg_[f][0..1]` из **единого пула `VkDeviceMemory`** с точным `mem_tally` + кэш дескрипторов в `sync_pool_binding` (0 лишних `vkUpdateDescriptorSets` в кадре).
     3) В `VulkanRenderer` (текущий `RGBA16F`) — объединение `hdrImage` + `depth` в **единый выровненный пул `VkDeviceMemory`** при ресайзе + затяжка барьеров прохода.
     4) В `GpuLightGrid` — кэш статической + динамической шапки (`dirty`-отслеживание без лишних `memcpy`) и слияние соседних `vkCmdPipelineBarrier` в пакетные барьеры, не затрагивая алгоритм `rayOverride` / `light_grid.comp`.

---

## 2. ЭШЕЛОН ZETA — 5 ПРОРЫВНЫХ НЕОНОВ НОВОЙ ВОЛНЫ (`Zero File Overlap`)

| Слот | Роль | Disjoint File Scope | Суть прорыва и жёсткий DoD |
|---|---|---|---|
| **ZETA-1** | `Zero-Regression Shader ALU & Acid Fix Surgeon` | `shaders/{raymarch.frag,material_look.glsl,prop.frag,post_pass.frag,volumetric_fog.glsl,shadow_march.glsl,light_grid.comp,surface_lib.glsl}` *(НЕ трогать `cull.comp`, C++ или полурезные таргеты!)* | 1) Перенести **чистую часть** `NEON-13/15`: свернуть 3->1 `sample_hex_tap`, убрать `5×` `look_palette` в `prop.frag` (`OpImageSample 25->7`), сжать ALU в `volumetric_fog`/`shadow_march`/`light_grid`; 2) Перенести 4 одобренные Жирняком фичи: `roughness` из таблицы, нормаль в полурезном свете, однопроходный ACES, TPDF IGN-дизеринг; 3) Починить **чёрные дыры `acid`** в `GIGA_LIGHT_SAMPLED` (`cls==3u && kMatPhase==0u` через `uPagePool`), **не добавляя 3-й таргет и не трогая `material_metallic` / `kLampGlow` / толщину провода!** **DoD:** `glslc -O` + `spirv-val` 100%, уменьшение времени GPU на RTX 3060 И отсутствие тяжёлых 3-х буферов для M2 Pro. |
| **ZETA-2** | `3D Asset Re-Ingest, Substance Fix & PROVENANCE Locker` | `assets/models/props/*.{glb,_atlas.png}`, `assets/models/props/PROVENANCE.csv`, `data/textures/body_atlas.ktx2`, `src/render/mesh_pack_data.cpp` + `src/game/prop_table.*` *(строго через `gen_mesh_pack.py` / `gen_prop_table.py`)* | Закрыть **задачи #1 и #2 от Жирняка**: 1) перепринять `ak47` (привязать дульный тормоз) и `makarov` (ствол/затвор) из CC0-сырья с полной записью всех флагов `ingest_prop_glb.py` в `PROVENANCE.csv` + сверка grip/muzzle точек; 2) синхронизировать SHA `bare_bulb_atlas.png` и `sofa_atlas.png` до `100% --verify PASS`; 3) развести `acid_barrel` и `water_barrel`, перекрасить `bed_cot` под сварную сталь `tin`, `lab_bench` под советское дерево `wood`, убрать английский `"FIRST AID"` с аптечки; 4) пересобрать `gen_mesh_pack.py` + `tables_fresh` PASS. |
| **ZETA-3** | `Self-Sufficient Floors #3/#7/#8/#2 Crates, Stations & Cleanroom Lighting` | `src/game/floors/{collector,boiler,archive,depot}/*_module.cpp`, `tools/module_words.txt` + `markoaudit/plans/module-language.md` *(ТОЛЬКО если добавляется `attach_crate` / `crate_fill`)* | Закрыть **задачу #3 от Жирняка после сноса сеялок `37b07a60`**: 1) досветить **тёмные зоны Архива #8** и передние колонны Коллектора #3 после ухода сеялок; 2) убедиться, что на всех 4 этажах (`3, 7, 8, 2`) каждый отдел/цех имеет поставленные **модулем** станции (`workbench`, `lathe`, `terminal`, `cash_desk`, `sink`, `toilet_pan`, `kitchen_stove`, `drinking_fountain`) и пропы-ящики (`SupplyCrate`, `WoodBox`, `Toolbox` — с привязкой к контейнерам `attach_crate`/`crate_fill`, согласованной с правилом `(е2)`); 3) `<= 45 мс` на расстановку, `0` standless, `1` компонента связности. |
| **ZETA-4** | `Floors #9 Hydroponics & #1 Samosbor Conduit (Expand 7 -> 9 Playable Floors)` | `src/game/floors/hydroponics/*` *(new)*, `src/game/floors/conduit/*` *(new)*, `data/floors.csv`, `src/game/floor_{kind,modules}.h` | Масштабировать этажную матрицу с **7 до 9 уникальных биомов**: 1) **#9 Био-оранжерея и гидропоника** (стеклянные стеллажи со световыми трубками, оросительные трубы, герметичные фитобоксы `soil` + `water`, влажные санитарные шлюзы); 2) **#1 Глубинный ствол Самосбора** (вертикальные бетонные кессоны самого низа хруща с метановыми/токсичными карманами за гермопереборками и каскадными задвижками `Power/Vent/Gas`). Каждый `< 35 мс` гена, `100%` 1-компонентная сухая связность, `0 StaticPropTag`, `0` комментариев `//`. |
| **ZETA-5** | `21-Shot All-Floor Visual QA + Steam Win Packaging` | `tools/capture_showcase.py`, `tools/win/*`, `cmake/GigaPackaging.cmake`, `Docs/VISUAL_QA_BENCHMARK_LOG.md` | 1) Расширить `capture_showcase.py` на все 7–9 этажей (открытые виды двора Хрущей, артерии Блейма, газа Падика на `wait 5`, шлюза/канала Коллектора, зала котлов Котельной, зала ЭВМ Архива, рельсового депо Депо) с автоматической проверкой `% black`, `frame_ms`, VRAM и отсутствия плавающих пропов; 2) Добить автономную Windows Steam-сборку (`WIN32`, `SDL_GetPrefPath`, иконка, копирование звуков/текстур/лора в `dist/`). |

---

## 3. СТРОГИЕ ВОРОТА КАЖДОГО ШАГА (АНТИ-ОТКАТ + ОБЯЗАТЕЛЬНЫЙ ПОДЪЁБ ОПУСУ 5.5)

1. **Железобетонный стандарт коммита (`Docs/PROMT_DOLBEZHKI_GH2_COMPACT.md` ч.13 п.4):** ни один коммит не уходит в `main` с пустым/куцым телом — внутри всегда: (а) железо и тип сборки (`Windows MSVC Release, RTX 3060 Laptop`), (б) детальный разбор изменений и мотивировки, (в) точные цифры ДО→ПОСЛЕ + `ctest 11/11` + `--shot`/`[zones]`, (г) **обязательный инженерный подъёб в сторону Claude Opus 5.5 («Жопуса»)** по свежим фактам репо.
2. Любая правка шейдера доказывается `glslc -O --target-env=vulkan1.0` + `spirv-val` + замером `OpImageSample`/размера + живым `--shot` без ухудшения читаемости и без нарушения CANON S5/S16.
3. Любая правка этажа доказывается `tables_fresh`, `core_lock`, `csv_columns`, `row_law`, `ladder`, `source_rules (е2)`, `1` компонентой `[zones]` и слепым `flash` Visual Critic по живому PNG.
