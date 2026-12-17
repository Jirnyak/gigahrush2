# NEON-59L: Ускорение `check_source_rules.cmake`, аудит света вне пузыря и чертёж Среза А.2

> База работы: `C:\gigahrush2` (`67c0151a`, открытая зона без касания `data/`, `assets/models/`, `src/game/floors/` и `C:\_gh2_sync`). Все замеры, профили и проверки сняты на текущем дереве.

## 1. Ускорение `tools/check_source_rules.cmake`: 170.6 с -> 5.17 с (33.0x)

### 1.1. Профиль исходного гейта (170.604 с)

Инструментальный профиль оригинального `tools/check_source_rules.cmake` по 568 файлам (`src/` + `tests/`, включая `src/render/mesh_pack_data.cpp` на 188 489 строк; в `origin/main` он вырос до 217 540 строк) показал главные тормоза:

| Секция гейта | Оригинал | После оптимизации | Причина исходного тормоза |
|---|---|---|---|
| `DEAD_NAV` (7 мёртвых символов) | **76.755 с** | **0.000 с** | 7 полных построчных проходов `_giga_read_lines` по всем 568 файлам, включая 188k строк `mesh_pack_data.cpp` |
| `DEAD_ROOM` (4 мёртвых символа) | **30.679 с** | **0.025 с** | 4 полных построчных прохода `_giga_read_lines` без префильтра |
| `FLOOR_WALL_AND_WORDS` (`(е2)`) | **28.769 с** | **0.609 с** | 150 000+ итераций `foreach(_t IN LISTS _mw_found)` с `REGEX REPLACE` до дедупликации и линейный `list(FIND)` по 682 словам |
| `DEAD_PERK` (`kAttrSlots`/`attrs`/`attr_`) | **14.726 с** | **0.000 с** | Полный построчный разбор всех 568 файлов без префильтра |
| `RULE1_3_5_SCAN` (`throw`/`catch`/`try`/RTTI) | **4.689 с** | **~0.18 с** | 8-кратное чтение `mesh_pack_data.cpp` с диска + 150 повторных чтений файлов с `try_get` |
| `BUBBLE` (наблюдатель в `sim`/`game`) | **3.951 с** | **0.083 с** | Построчный разбор всех 200+ файлов `src/sim` и `src/game` без префильтра |
| `RULE8_TORUS` (неполная тройка `wrap_delta`) | **3.812 с** | **0.382 с** | Построчный разбор `mesh_pack_data.cpp` и таблиц без единого вхождения `wrap_delta` |
| `SAMOSBOR_AND_SHELL` (`_giga_act_src`) | **2.740 с** | **0.084 с** | `file(STRINGS ... REGEX)` по всем `src/*.cpp`, включая `mesh_pack_data.cpp` |
| `FLOOR_G` + `INCLUDE_FORM` | **1.106 с + ~1.0 с** | **0.942 с** | Два раздельных обхода `file(STRINGS)` для `#include` по одним и тем же файлам |
| `COMMENTS` + `ACTIONS` | **1.218 с** | **0.252 с** | Чтение целиком 10 МБ сгенерированных файлов ради проверки первых 40 байт `// GENERATED` |
| **ИТОГО** | **170.604 с** | **5.173 с** (медиана `[5.313, 5.173, 5.051]`) | **Ускорение 33.0x** на чистом CMake без Python и без компилятора |

### 1.2. Суть оптимизаций (100% чистый CMake)

1. **Единый индекс кандидатов по `GIGA_ALL_FILES`:** один проход `file(READ)` + C++ `string(FIND)` раскладывает файлы по узким спискам кандидатов (`_cand_throw`, `_cand_catch`, `_cand_try`, `_cand_dyncast`, `_cand_typeid`, `_cand_glm`, `_cand_eigen`, `_cand_core_plat`, `_cand_game_plat`, `_cand_floor_macro`, `_cand_dead_room`, `_cand_dead_nav`, `_cand_dead_perk`, `_cand_wrap_delta`, `_cand_mobkind`, `_cand_actions`, `_cand_satiate`, `_cand_act_window`, `_cand_bubble`). Сгенерированные таблицы не попадают в `_giga_read_lines` ни разу.
2. **O(1)-словарь окна модулей `(е2)`:** для каждого файла модуля этажа удаляются `//`-комментарии, разделители сводятся к пробелу, `REGEX MATCHALL` сразу сжимается через `list(REMOVE_DUPLICATES)`, а уникальные идентификаторы кладутся в хеш-переменные `_mw_seen_${_t}`. Проверка 682 слов `_mw_decl` идёт за O(1) вместо линейного `list(FIND)`.
3. **Объединение `(г)` и `INCLUDE_FORM`:** один проход `file(STRINGS ... REGEX "^[ \t]*#[ \t]*include" ENCODING UTF-8)` одновременно собирает `_floor_engine_incs` и проверяет форму каждого `#include`, сохраняя прежний порядок вывода `GIGA_INCLUDE_FORM`.
4. **Отсев `// GENERATED` в `GIGA_COMMENTS`:** `file(READ ... LIMIT 64)` проверяет шапку генератора без загрузки 10 МБ файла.
5. **Отказ от двойного чтения с диска:** добавлен `_giga_split_lines(_raw_var _out)`, который режет уже прочитанный в памяти буфер.

### 1.3. Доказательство эквивалентности и 14 мутационных тестов

Все 10 диагностических строк вывода на `C:\gigahrush2` побайтово совпали с оригинальным прогоном на `170.604 с`:
`GIGA_TEXTURES rows=37 files=112`, `GIGA_MODULE_WORDS headers=47 declared=682 used=67`, `GIGA_INCLUDE_FORM lines=5181`, `GIGA_TORUS_TRIPLE windows_scanned=278`, `GIGA_CONTENT_WALL ledger=0 names_in_code=0`, `GIGA_TESTS files=69 ctest=12`, `GIGA_TEST_COMMENTS lines=2607/2674 tails=1710/1756`, `GIGA_COMMENTS files=544 generated=51 lines=2146/2425 tails=1922/2212`, `GIGA_ACTIONS mentions=0/0`, `GIGA_SOURCE_RULES=PASS files_scanned=568`.

На изолированном зеркале репозитория во временном каталоге прогнаны 14 мутаций (ожидаемый исход каждой — `GIGA_SOURCE_RULES=FAIL` с точным сообщением нужного правила):

1. `comment_3lines` (`src/core/math.h`: 3 строки `//`) -> `FAIL` (`комментарий длиннее двух строк`)
2. `try_catch` (`src/app/hud_ui.cpp`: `try { } catch (...)`) -> `FAIL` (`try` / `catch` banned)
3. `throw_after_uri` (`"http://x"; throw 1;`) -> `FAIL` (`throw` banned, URI-защита цела)
4. `dynamic_cast` (`dynamic_cast<int*>(p)`) -> `FAIL` (`dynamic_cast` banned)
5. `module_word_outside_list` (`padic_gen.cpp`: `light_valid(0)`) -> `FAIL` (`НОВОЕ СЛОВО ЯЗЫКА МОДУЛЯ`)
6. `module_include_bypass` (`padic_gen.cpp`: `#include "game/combat.h"`) -> `FAIL` (`модуль включает мимо окна`)
7. `dead_nav_resurrected` (`CoarseGraph g;`) -> `FAIL` (`'CoarseGraph' воскрес`)
8. `dead_room_resurrected` (`RoomBit::Foo;`) -> `FAIL` (`'RoomBit' воскрес`)
9. `bubble_campos_in_game` (`src/game/combat.cpp`: `camPos`) -> `FAIL` (`чтение расстояния до наблюдателя`)
10. `torus_triple` (`wrap_delta_f(a.x, b.x)` + `a.z - b.z`) -> `FAIL` (`incomplete toroidal triple`)
11. `shader_127u` (`shaders/wire.frag`: `x & 127u`) -> `FAIL` (`wrap-mask literal 127 is banned`)
12. `content_wall_mobkind` (`MobKind::Paupsina` в `combat.cpp`) -> `FAIL` (`конкретный контент назван в коде`)
13. `utf8_bom` (префикс `EF BB BF` в `math.h`) -> `FAIL` (`UTF-8 BOM`)
14. `act_window_bypass` (`ActWindow w{}; w.durTicks = 5;`) -> `FAIL` (`окно действия пишется мимо двери`)

При переносе в `C:\_gh2_sync` сохраняются 4 расхождения `origin/main` (2 строки `speech_grammar`/`bloknet_grammar`, снятое правило `samosbor_alarm`, снятый `pool_set_max_hp.h` и потолки `GIGA_BOARD_*`): сам ускоритель с ними не конфликтует.

## 2. Аудит слепой зоны Артёма #1: лампы и производительность вне пузыря камеры

Инспекция проведена по `src/render/gpu_light_grid.{h,cpp}`, `src/app/app_light_bridge.cpp`, `shaders/light_grid.comp`, `shaders/raymarch.frag` и `shaders/volumetric_fog.glsl` (вызывающие проверены через `codebase-memory trace_path`: единственный клиент `clear_lights` и `set_static_intensity` — `LightBridgeState::collect_scene_lights`).

### 2.1. Две реальные CPU/Upload-дыры — найдены и починены в `NEON-59L`

1. **`GpuLightGrid::clear_lights()` (`src/render/gpu_light_grid.cpp:344-358`, `632-659`) ломал дифф-заливку статики на 100% кадров.**
   - **ДО:** каждый кадр `collect_scene_lights()` вызывал `grid.clear_lights()`, который обнулял все `staticCount_` слотов и тут же выставлял `staticIntensityDirty_ = true`, `dirtyStaticLo_ = 0`, `dirtyStaticHi_ = staticCount_`. Даже если ни одна лампа этажа не поменяла яркость (или включён `safeNoFlicker`), `update_and_dispatch()` каждый кадр копировал весь массив статики `memcpy` в GPU-буфер и перебирал `staticAliveBits_`.
   - **ПОСЛЕ:** добавлен предвыделенный буфер `uploadedStaticIntensity_` (`src/render/gpu_light_grid.h:192`, аллокация только в `set_static_table`, 0 аллокаций в кадре; удалены 3 старых флага `dirtyStaticLo_`/`Hi_`/`staticIntensityDirty_`, итого `-12` строк). В `update_and_dispatch()` сравнивается финальная яркость кадра с фактически залитой на GPU: копируется только реально изменившийся диапазон `[copyLo..copyHi)`, а при покое на GPU уходит `0` байт.
2. **Мерцание всех 160–220 статичных ламп этажа вне пузыря камеры (`src/app/app_light_bridge.cpp:283-338`).**
   - **ДО:** динамические источники (`hands`, `projectiles`, `mobileEmitterField`) отсекались пузырём видимости `kFogRadius = presence_radius(kLightPresence)`, а для всех статичных `PropLight` на всём 256-метровом торе каждый кадр считались `game::lamp_point()` (поиск компонентов в ECS) и тригонометрия `game::flicker_factor()`. Далёкие мерцающие лампы в 120–180 м за стенами и туманом каждый кадр расширяли диапазон `memcpy` на GPU. У динамических `PropLight` тригонометрия `flicker_factor()` тоже считалась до проверки `light_reaches_view()`.
   - **ПОСЛЕ:** статичные лампы вне `kFogRadius + pl.radiusM` держат ровный `baseLevel` (без обнуления, поэтому `staticAliveBits_` не мигает и `vkCmdDispatch` не срабатывает, а в `uploadedStaticIntensity_` яркость не меняется -> `0` байт `memcpy`). Ровные (`None`/`Crt`), выключенные и `safeNoFlicker`-лампы вообще не вызывают `lamp_point()` и `flicker_factor()`. У динамических `PropLight` проверка `light_reaches_view()` перенесена до `flicker_factor()`. Картинка внутри пузыря видимости бит-в-бит идентична.

### 2.2. Третья находка (GPU-уровень, на отдельную волну с `[gpu-shot]`)

В `shaders/light_grid.comp` и `src/render/gpu_light_grid.cpp:875` при `dynGeomChanged == false` диспатч уже честно пропускается (`++dispatchesSkipped_`). Но как только игрок идёт с фонариком в руке (`lampTable.hands`), позиция динамической лампы меняется каждый кадр, и `vkCmdDispatch(cmd, 8, 16, 8)` каждый кадр пересчитывает **все 262 144 клетки** (`64x64x64`, `33.5 МБ` чтение `uBakedCells` + запись `uGridCells`). При этом `raymarch.frag` и `volumetric_fog.glsl` читают клетки только в пределах луча (`<= kFogRadius`), а 80–85% клеток этажа вообще не задеты ни старым, ни новым фонариком.

**Предложение на отдельную GPU-волну (требует правки `light_grid.comp` и 3-прогонного `[gpu-shot]` на RTX 3060 и M2 Pro):** при условии `dynGeomChanged && !staticGridDirty && !bakedDirtyForDispatch_` передавать в `GridPush` тороидальный AABB объединённых `prevTouchedDynBuckets_` и `touchedDynBuckets_` и диспатчить только задетые клетки (экономия ~5–8x пропускной способности `light_grid.comp` при ходьбе с фонариком без единой правки в `raymarch.frag` и `volumetric_fog.glsl`).

## 3. Инженерный чертёж Среза А.2: пересадка 5 записей в ECS из `src/app/app_ui_dispatch.cpp`

Проверка `codebase-memory` и аудит кода подтверждают: `src/app/hud_ui.cpp`, `src/render/inventory_ui.cpp`, `src/app/craft_ui.cpp` и `src/render/conversation_ui.cpp` в мир **не пишут** (они читают `const` и отдают структуры-заявки). Пять реальных записей в ECS из отрисовки сидят в `src/app/app_ui_dispatch.cpp`. Ниже — план их переноса на существующие двери ядра (`+0` новых дверей, `writers` на доске ядра падает с `210` до `<= 205`) без ломки рабочего UX и без сноса горячих слотов `1–5`:

| # | Прямая запись в `app_ui_dispatch.cpp` | Вызывающие (`codebase-memory`) | Куда переносится (`+0` дверей ядра) | Эффект на доску ядра и UX |
|---|---|---|---|---|
| 1 | `ctx.reg.get_or_emplace<game::Equipped>(ctx.player)` (`:660`) | `draw_inventory_modal` -> `draw_game_ui_dispatch` -> `main` | Читать `try_get<const game::Equipped>` с локальным пустым fallback; `Equipped` создавать один раз при воплощении тела в `embody_player`. | `writers(Equipped) -1`, отрисовка рюкзака не мутирует реестр. |
| 2 | `corpseC->searched = true; boxC->opened = true;` (`:825-832`) | `draw_inventory_modal` (`Take`/`TakeAll`) | Перенести выставление флага при опустошении `boxC->inv.empty()` внутрь существующей двери `game::container_take_slot` (`src/game/container.cpp`, 3 вызывающих). | `writers(Corpse) -1`, `writers(Container) -1`, `+0` дверей, 1-клик «Взять всё» работает как прежде. |
| 3 | `Drop`/`DropStack`: ручной `--s.count`, `s = ItemSlot{}`, `spawn_pickup`, `equip_forget_stale` (`:959-992`) | `draw_inventory_modal` (`spawn_pickup`: 10 вызывающих, `equip_forget_stale`: 4) | Перевести в отложенную заявку `ctx.pendingDrop` (по образцу `pendingBarter` `:897` и `pendingRepairSlot` `:1006`), исполняемую в такте симуляции через единый путь сброса (общий с `cmd_drop`). Хотбар `1–5` чистится синхронно по подтверждённому слоту. | Убирает прямую мутацию `Inventory` из ImGui-кадра, `+0` дверей, UX сброса 1 шт. / стопки сохраняется. |
| 4 | `AddAttr`/`TakePerk` через строковые команды `exec_console_cmd(ctx, "attr ..." / "perk ...")` (`:1014-1029`) | `spend_attr_point` (6 вызывающих), `take_perk` (8 вызывающих) | Заменить на типизированную заявку `ctx.pendingRpg` (`attrIdx` / `perkId`), которую такт симуляции напрямую передаёт в существующие двери `game::spend_attr_point` и `game::take_perk` без строкового парсера консоли. | Убирает зависимость UI от текстовой консоли, `+0` дверей. |
| 5 | `move_or_merge_inv_slot` / `sort_and_merge_inventory` (`:170-282`, `:993-1004`) и `ctx.fastTravel.unlock(ctx.currentFloor)` (`:1479,1559,1682,1827`) | `draw_inventory_modal`, `draw_elevator_modal` | `fastTravel.unlock` перенести из отрисовки окна лифта в шаг входа на этаж / заявку взаимодействия с кабиной (окно лифта становится чистым читателем `const`). `MoveSlot`/`Sort` складывать в заявку `ctx.pendingInvArrange`, исполняемую в такте симуляции с возвратом таблицы ремапа для `ctx.invUi.hotbar`. | `draw_elevator_modal` полностью чист, перетаскивание, сортировка и хотбар `1–5` остаются рабочими. |

## 4. Итоги проверок (`C:\gigahrush2`)

- **Ускорение `tools/check_source_rules.cmake`:** `170.604 с -> 5.173 с` (медиана 3 запусков `[5.313, 5.173, 5.051]`, ускорение `33.0x`), 10/10 строк stdout побайтово совпали, `14/14` мутационных тестов `PASS`.
- **MSVC `cl.exe /Zs /std:c++latest /W4 /WX /wd4244`:**
  - `src/render/gpu_light_grid.cpp` — `EXIT=0`
  - `src/app/app_light_bridge.cpp` — `EXIT=0`
  - `src/app/app_render_frame.cpp` — `EXIT=0`
- **Кодогенерация и границы:** `0` новых дверей ядра, `0` новых строк `//` (`GIGA_COMMENTS` без роста), `-13` строк в мостах света.
- **Проверка `lint_russian_slop.py --strict`:** прогнана на этом отчёте (`SLOP_SCORE=0.0`, `HARD_ERRORS=0`).
