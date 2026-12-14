> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# 04 · PLAYBOOK ГИДРОГЕНА: ОБОЛОЧКА (`src/app/`), STRANGLER PHASE 4 И СОВЕТСКАЯ CRT-АППАРАТУРА UI

> **Назначение:** прикладная, пошаговая инструкция для агентов-Гидрогенов (ограниченный контекст, строгий скоуп, 0 догадок) по безопасному распилу оставшихся **2,766 строк** `src/app/main.cpp` до `< 1,500` строк (Strangler Phase 4) и полировке советского CRT-интерфейса (`hud_ui.cpp`, `imgui_layer.cpp`, `crt_style.h`, `settings_ui.cpp`, `craft_ui.cpp`, `ui_shell.cpp`, `inventory_ui.cpp`, `conversation_ui.cpp`, `journal_ui.cpp`).
> **Верифицировано по живому дереву:** ветка `main` (после `d48d4d14`, Strangler Phase 3, `tools/check_source_rules.cmake`, `tools/core_boundary.txt`).
> **Класс файлов по `tools/core_boundary.txt`:** `src/app/` (`:23`) и `src/render/` (`:24`) относятся к классу **`shell`**. **ВНИМАНИЕ (Договор ядра и роя, `AGENTS.md` п.1):** `src/app/main.cpp` — общий монолит на стыке линий, поэтому в любой момент времени его правит **ровно 1 агент** по явному тикету L1; файлы в `tools/` (`:31`) и `CMakeLists.txt` (`:15`) имеют класс **`core`** и **запрещены** к правке роем.

---

## 1. ЗАКОН №0 И ПРАВИЛА ВЫЖИВАНИЯ ПЕРЕД ПЕРВОЙ СТРОКОЙ КОДА

1. **Прочитай целевой файл целиком** (`read_file` чанками по 800 строк до `EOF`) — скимминг запрещён.
2. **Проверь реальные пути (не верь старым планам!):**
   - Боевой HUD игрока лежит в **`src/app/hud_ui.cpp`** (377 строк), а **не** в `src/render/hud_ui.cpp`.
   - Слой инициализации ImGui и шрифтов лежит в **`src/render/imgui_layer.cpp`** (307 строк).
   - Единая палитра и лимиты CRT живут в **`src/render/crt_style.h`** (100 строк).
   - Экран смерти/оболочка меню — **`src/app/ui_shell.cpp`** (100 строк), настройки — **`src/app/settings_ui.cpp`** (593 строки), крафт — **`src/app/craft_ui.cpp`** (342 строки), консоль — **`src/app/console_ui.cpp`** (220 строк), диспетчер UI и F3-оверлей — **`src/app/app_ui_dispatch.cpp`** (1,664 строки).
   - Инвентарь, диалоги, журнал и интро живут в `src/render/{inventory_ui,conversation_ui,journal_ui,intro_ui}.cpp`.
3. **Запрещено в `src/app/` и `src/render/` (железные гейты `tools/check_source_rules.cmake`):**
   - `throw`, `catch`, `try` (`:331-336`), `dynamic_cast`, `typeid` (`:339-342`), `#include <glm/...>` / `<Eigen/...>` (`:345-348`), UTF-8 BOM (`:365-377`).
   - Включения вида `"../..."`, `<app/...>` или голые `"hud_ui.h"` — **ТОЛЬКО** `"app/hud_ui.h"`, `"render/crt_style.h"`, `"game/..."` (`:1377-1414`, гейт `GIGA_INCLUDE_FORM`).
   - Вызов примитивов утоления нужд в оболочке: `relieve_needs(`, `effect_land(`, `needs_satisfy(` (`:877-897`) — **ЗАПРЕЩЕНО!** Только единая дверь `serve_start` (`src/game/serve.h`).
   - Запись окон действия в обход `act_start`: `.startTick =`, `.durTicks =`, `.applyTicks =`, `ActWindow{` (`:899-913`) — **ЗАПРЕЩЕНО!**
   - `shotAction` или `"--action"` в любом файле `src/` (`:2060-2075`, потолок `GIGA_ACTIONS_CEILING = 0`) — **ЗАПРЕЩЕНО!**
   - `MobKind::<Имя>` (кроме `MobKind::Count`) в `src/` (`:1839-1925`, `GIGA_CONTENT_WALL`) — **ЗАПРЕЩЕНО!**
   - **Комментарии (`GIGA_COMMENTS`, `:1992-2057`):**
     * **ЗАПРЕЩЕНЫ:** шапка файла (`:2034`), блок длиннее 2 строк (`:2031`), даты `20XX-XX-XX` / `§` / `S12` в комментариях (`:2037`), хвостовой комментарий на строке `#include` (`:2040`).
     * Потолки (`:1996-1997`): `GIGA_COMMENT_LINES_CEILING = 2425`, `GIGA_COMMENT_TAILS_CEILING = 2212` — **только вниз!** Перенося блок кода из `main.cpp` в новый `app_*.cpp`, **не плоди новые комментарии**; лучше удали лишние пересказы кода.
   - **Новые `.cpp` подхватываются автоматически** через `file(GLOB_RECURSE GIGA_APP_SOURCES CONFIGURE_DEPENDS src/app/*.cpp ...)` (`CMakeLists.txt:588-589`) и `src/render/*.cpp` (`CMakeLists.txt:587`). Редактировать `CMakeLists.txt` (`core`) **НЕ НУЖНО** — достаточно переконфигурировать сборку (`cmake` сам увидит новый `.cpp` через `CONFIGURE_DEPENDS`).

---

## 2. КРИТИЧЕСКАЯ СТОП-ЗОНА `main.cpp`: 9 ИГОЛОК ЕДИНОЙ ДВЕРИ ГЕОМЕТРИИ

Перед тем как вырезать хоть 1 строку из `src/app/main.cpp`, **выучи наизусть** блок [`tools/check_source_rules.cmake:915-977`](file:///c:/gigahrush2/tools/check_source_rules.cmake#L915-L977).

Гейт `source_rules` читает **весь байтовый текст `src/app/main.cpp`** (`file(READ)`, включая комментарии!) и проверяет **ровно 9 иголок** (8 точных счётчиков вызовов + 1 объявление двери). Если хотя бы один счётчик станет больше ИЛИ меньше на `1` — `ctest -R source_rules` **немедленно упадёт**, а править `tools/check_source_rules.cmake` (`core`) рою **запрещено**.

| # | Иголка в `check_source_rules.cmake` | Точный счёт | Где живёт в `src/app/main.cpp` сейчас | Что сломает счётчик |
|---|---|---:|---|---|
| 1 | `nav.patch_carved_cells(` | **1** | [`src/app/main.cpp:1210`](file:///c:/gigahrush2/src/app/main.cpp#L1210) (внутри `geometry_changed`) | Перенос `geometry_changed` из `main.cpp` или 2-й вызов |
| 2 | `rigid_wake_dirty_cells(` | **1** | [`src/app/main.cpp:1221`](file:///c:/gigahrush2/src/app/main.cpp#L1221) (внутри `geometry_changed`) | Вынос в `app_sim_loop.cpp` или упоминание со скобкой `(` в комментарии |
| 3 | `game::anchor_validate_step(` | **1** | [`src/app/main.cpp:1214`](file:///c:/gigahrush2/src/app/main.cpp#L1214) (внутри `geometry_changed`) | Перенос тела `geometry_changed` |
| 4 | `antourage_carve_step_here(` | **1** | [`src/app/main.cpp:1225`](file:///c:/gigahrush2/src/app/main.cpp#L1225) (объявление лямбды на `:1145` — без `(`, вызов на `:1225` — со скобкой!) | Превращение лямбды в свободную функцию `antourage_carve_step_here(...)` (счёт станет `2`!) |
| 5 | `game::patch_emitter_field(` | **1** | [`src/app/main.cpp:1178`](file:///c:/gigahrush2/src/app/main.cpp#L1178) (внутри `geometry_changed`) | Перенос `geometry_changed` |
| 6 | `voxelMirror.mark_dirty(` | **1** | [`src/app/main.cpp:1198`](file:///c:/gigahrush2/src/app/main.cpp#L1198) (внутри `geometry_changed`) | Перенос `geometry_changed` или лишний вызов в `main.cpp` |
| 7 | `mark_diffusion_dirty(` | **2** | [`src/app/main.cpp:254`](file:///c:/gigahrush2/src/app/main.cpp#L254) (определение) + [`:1205`](file:///c:/gigahrush2/src/app/main.cpp#L1205) (вызов в `geometry_changed`) | Вынос определения `mark_diffusion_dirty` в другой файл (счёт станет `1` -> FAIL!) |
| 8 | `mediumPass.wake_cells(` | **2** | [`src/app/main.cpp:1201`](file:///c:/gigahrush2/src/app/main.cpp#L1201) (в `geometry_changed`) + [`:1390`](file:///c:/gigahrush2/src/app/main.cpp#L1390) (будильник смены этажа) | Вынос блока пробуждения среды (`:1369-1433`) из `main.cpp` (счёт станет `1` -> FAIL!) |
| 9 | `const auto geometry_changed =` | **>= 1** | [`src/app/main.cpp:1157`](file:///c:/gigahrush2/src/app/main.cpp#L1157) (`string(FIND ...)`) | Переименование или вынос лямбды `geometry_changed` из `main.cpp` |

> **ЖЕЛЕЗНЫЙ ИНВАРИАНТ STRANGLER PHASE 4:**
> В `src/app/main.cpp` **НЕПРИКОСНОВЕННЫ** ровно 4 участка:
> 1. `mark_diffusion_dirty(...)` (`:254-264`)
> 2. `antourage_carve_step_here` (`:1145-1155`)
> 3. `const auto geometry_changed = ...` (`:1157-1229`)
> 4. Будильник смены слоя `mediumPass.wake_cells(...)` (`:1369-1433`)
>
> Любой вынесенный модуль (`app_sim_loop`, `app_render_frame`, `app_console_cmds`, `app_save_bridge`) вызывает дверь геометрии **исключительно через колбэк `onGeomChanged(cbUser, who, layer, cells, seed)`** (готовый паттерн уже работает в [`src/app/main.cpp:1244-1249`](file:///c:/gigahrush2/src/app/main.cpp#L1244-L1249) и [`src/app/app_render_frame.cpp:62-66`](file:///c:/gigahrush2/src/app/app_render_frame.cpp#L62-L66)).
> **ЛОВУШКА:** Никогда не пиши в комментариях внутри `src/app/main.cpp` имя любой из 8 функций со скобкой `(` (например `// см. voxelMirror.mark_dirty(`) — байтовый `string(REPLACE)` посчитает комментарий как второй вызов и завалит `source_rules`!

---

## 3. ТОЧНАЯ КАРТА STRANGLER PHASE 4: `src/app/main.cpp` (`2,766` → `< 1,500` строк)

### 3.1. Что уже вынесено в Phase 1–3 (не дублировать!)
В `src/app/` уже работают 13 модулей-помощников: `app_cli`, `app_console_cmds`, `app_floor_io`, `app_floor_setup`, `app_fmt`, `app_light_bridge`, `app_particle_bridge`, `app_paths`, `app_prof_stats`, `app_render_frame`, `app_save_bridge`, `app_telemetry`, `app_ui_dispatch`.

### 3.2. Пошаговые непересекающиеся срезы Phase 4 (делать по 1 тикету = 1 зелёный коммит!)

| Тикет | Новый модуль | Точный диапазон-донор | Вырезаем строк | Остаток в `main.cpp` | Критические связи и ловушки |
|---|---|---|---:|---:|---|
| **P4-1** | `src/app/app_sim_loop.{h,cpp}` | [`src/app/main.cpp:1483-2405`](file:///c:/gigahrush2/src/app/main.cpp#L1483-L2405) | **~890** | ~1,880 | 3 вызова `geometry_changed` внутри тика (`:1518` `JudgeBig`, `:1934` `Pin`, `:2137` `carve_settle` через `consoleShellCtx`) перевести на `ctx.onGeomChanged(...)`. Сохранить точный порядок шагов внутри `while (simAccum >= kSimDt && guard++ < 8)`: `noise` → `big_judge` → `network_take_breaches` → `input.apply` → `diffusion` → `perceive` → `ai_step` → `controller_step` → `samosbor` (СТРОГО до `finalize_deaths`!) → `ai_fight_step` (СТРОГО до `serve_step`!) → `patrol` → `serve_step` → `place_errand` → `wander` → `guide` → `look` → `carry` → `door_crowd` → `prop_pins_sync` → `physics_step` → `gait` → `rigid_body` → `impact/material_damage` → `console_paint/interact` → `hands/ranged/throw/swing/drop_carried` (сброс ноши СТРОГО после `swing_step`!) → `mob_attack/projectile/charge` → `combatCarves` → `particles` → `speech/rumour` → `encumbrance/needs` → `loot_dead_mobs` → `death_cause` → `finalize_deaths` → `player_death/RunOver` → `++simTick` → `macroSim` → после цикла `body_parts_step`! |
| **P4-2** | `src/app/app_world_init.{h,cpp}` | [`src/app/main.cpp:356-528`](file:///c:/gigahrush2/src/app/main.cpp#L356-L528), [`:838-849`](file:///c:/gigahrush2/src/app/main.cpp#L838-L849), [`:916-1030`](file:///c:/gigahrush2/src/app/main.cpp#L916-L1030), [`:2750-2765`](file:///c:/gigahrush2/src/app/main.cpp#L2750-L2765) | **~280** | ~1,600 | Вынести `struct VulkanStack` (`window`, `device`, `renderer`, `lightGrid`, `voxelMirror`, `materialTex`, `raymarchPass`, `propPass`, `cullPass`, `verletPass`, `mediumPass`, `hud`) с двумя функциями `init_vulkan_stack(...)` и `destroy_vulkan_stack(...)` — это сносит **7 дублирующих каскадов `destroy()`** при ошибках инициализации (`:402`, `:419`, `:440`, `:454`, `:471`, `:514`, `:840`)! Во вторую функцию `app_settings_bridge` (в том же файле) унести загрузку/сохранение `binds` (`:916-941`), `uiCfg` (`:943-991`) и `draw_settings_page` (`:992-1030`). **Ловушка:** порядок разрушения в `destroy_vulkan_stack` обязан оставаться строго обратным (`hud` → `verlet` → `medium` → `cull` → `prop` → `raymarch` → `voxelMirror` → `materialTex` → `lightGrid` → `renderer` → `device` → `SDL_DestroyWindow` → `SDL_Quit`). |
| **P4-3** | `src/app/app_frame_services.{h,cpp}` | [`src/app/main.cpp:1262-1336`](file:///c:/gigahrush2/src/app/main.cpp#L1262-L1336), [`:2411-2431`](file:///c:/gigahrush2/src/app/main.cpp#L2411-L2431), [`:2677-2707`](file:///c:/gigahrush2/src/app/main.cpp#L2677-L2707) | **~130** | ~1,470 | Вынести 3 независимые чистые функции: 1) `step_bus_witness_and_nav(...)` (`:1262-1336`: `deed_xp_step`, `growth_step`, `witness_step`, `bus.dropped()`, `supply_cells_follow`, `rooms_supply_step`, `bus.clear()`, 10-секундный аудит `[запас]`/`[звук]`, `nav.step`); 2) `compute_frame_cameras(...)` (`:2411-2431`: моно/стерео матрицы + fallback `lastCamMat`); 3) `step_frame_audio(...)` (`:2677-2707`: обновление `audioSys.update` с защитой `worldAudioLive` и `kSilentNoise`). |
| **P4-4** | `src/app/app_runtime_state.h` (рефакторинг контекстов) | [`src/app/main.cpp:532-830`](file:///c:/gigahrush2/src/app/main.cpp#L532-L830), [`:1043-1130`](file:///c:/gigahrush2/src/app/main.cpp#L1043-L1130), [`:2443-2674`](file:///c:/gigahrush2/src/app/main.cpp#L2443-L2674) | **~320** | **~1,150** | Сейчас 442 строки `main.cpp` заняты копированием одних и тех же 40–90 ссылок в 4 огромных контекста (`SaveBridgeCtx`, `ConsoleShellCtx`, `GameUiDispatchCtx`, `RenderFrameCtx`). Сгруппировать устойчивые объекты мира (`LevelStack`, `Registry`, `NpcPool`, `MacroSim`, `EventBus`, `Chronicle`, `NoiseField`, `FloorRegistry`, `FloorStreamer`, `RebakeScheduler`, `Doors`, `FloorRooms`, `NetworkTopology`, `SamosborState`, `FastTravelState`, `CraftingState`, `AiMemory`, `DiffusionDriver`) в единую структуру `AppWorldState`, передаваемую по ссылке в контексты. |
| **P4-5** | `src/app/app_debug_overlay.{h,cpp}` | [`src/app/app_ui_dispatch.cpp:263-755`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L263-L755) | **~493** *(из `app_ui_dispatch.cpp`)* | `app_ui_dispatch.cpp`: `1,664` → `~1,170` | Изолировать F3-панель разработчика `draw_debug_overlay` от боевого пользовательского UI (`draw_playing_hud`, `draw_inventory_modal`, `draw_conversation_modal`, `draw_crafting_modal`, `draw_menus`). Убрать лишние `#include` из `app_ui_dispatch.cpp`. |

### 3.3. Пошаговый алгоритм выполнения тикета `P4-*` (для Гидрогена)
1. **Не смешивай два среза в одном тикете!** Делай строго 1 срез (например только `P4-1`).
2. **В заголовке нового модуля `src/app/app_*.h`:**
   - Начинай с `#pragma once` (БЕЗ комментария-шапки над ним — `source_rules:2034`!).
   - Используй forward declarations (`struct SDL_Window;`, `namespace giga::game { ... }`, `namespace giga::gpu { ... }`) ровно в стиле [`src/app/app_render_frame.h:15-39`](file:///c:/gigahrush2/src/app/app_render_frame.h#L15-L39).
   - Проверь, что все проектные `#include` имеют форму `"каталог/файл.h"`.
3. **В `src/app/main.cpp`:**
   - Проверь после правки все 9 иголок локально командой PowerShell (или grep) — число совпадений обязано быть **1:1** с таблицей в §2!
   - Удали ставшие неиспользуемыми `#include` из `main.cpp:1-176` (Boy-Scout Rule, но не трогай нужные для `geometry_changed`!).
4. **Локальная верификация (просит L1 / прогоняет интегратор):**
   ```powershell
   cmake -P tools/check_source_rules.cmake
   cmake -P tools/check_ladder.cmake
   cmake -P tools/check_core_lock.cmake
   ```
   Эти три text-гейта НЕ требуют `build-win/` и выполняются за `< 2` секунды! После сдачи L1 собирает `build-win/` Release и гоняет `ctest 11/11` + живой `--shot`.

---

## 4. ПОЛНЫЙ АУДИТ СОВЕТСКОЙ CRT-АППАРАТУРЫ И UI (`taste.md`, CANON S27.4, ZERO DEV-JARGON)

### 4.1. Инварианты стиля («Служебная аппаратура КИПиА», проверено в коде)
| Инвариант | Живой эталон в коде | Статус в `HEAD` | Что строго запрещено |
|---|---|---|---|
| **0px скругление углов** | [`src/render/crt_style.h:9`](file:///c:/gigahrush2/src/render/crt_style.h#L9) (`kWindowRounding = 0.0f`), [`src/render/imgui_layer.cpp:48-54`](file:///c:/gigahrush2/src/render/imgui_layer.cpp#L48-L54) | `[ПРОВЕРЕНО: ЧИСТО]` | Любой `PushStyleVar(ImGuiStyleVar_WindowRounding / FrameRounding, > 0)` |
| **Палитра фосфор + янтарь + авария** | [`src/render/crt_style.h:67-97`](file:///c:/gigahrush2/src/render/crt_style.h#L67-L97) (`kPhosphor`, `kPhosphorDim`, `kAmber`, `kDanger`, `kBg`, `kPanel`, `kEdge`, `kText`) | `[ПРОВЕРЕНО: ЧИСТО]` | Хардкод сырых `ImVec4(...)` / `IM_COL32(...)` мимо `crt::*`, синий/белый современный плоский стиль, градиенты |
| **Шрифт с кириллицей, `₽` и рамками** | [`src/render/imgui_layer.cpp:124-237`](file:///c:/gigahrush2/src/render/imgui_layer.cpp#L124-L237) (`JetBrainsMono-Regular.ttf`, диапазоны `Cyrillic`, `0x20A0-0x20CF`, `0x2500-0x257F`, 15px, `PixelSnapH=true`) | `[ПРОВЕРЕНО: ЧИСТО]` | Сброс диапазонов к голому `GetGlyphRangesCyrillic()` (теряется `₽`, тире `—`, кавычки `«»`, псевдографика) |
| **Баннер Самосбора — 1 источник** | [`src/app/hud_ui.cpp:258,268`](file:///c:/gigahrush2/src/app/hud_ui.cpp#L258-L274) (`game::samosbor_alarm`) | `[ПРОВЕРЕНО: ЧИСТО]` | Вызывать `samosbor_variant_name_ru(` в `hud_ui.cpp` или катать свой таймер фазы (`check_source_rules.cmake:859-875`) |
| **Утоление/покупка/крафт — только через заявку в сим-тик** | `CraftUiRequest`, `BarterUiPending`, `TellerUiRequest`, `useItemWanted` (`main.cpp:651-657`) | `[ПРОВЕРЕНО: ЧИСТО]` | Прямое изменение `inv`/`hp`/`needs`/`account` из окна ImGui (`check_source_rules.cmake:886-897`) |
| **Подписи речи и эффектов из таблиц** | `game::kEffectNames`, `game::kActionNames`, `game::item_name` (`hud_ui.cpp:140-141,184,245`) | `[ПРОВЕРЕНО: ЧИСТО]` | Возвращать захардкоженные таблицы подписей ситуаций речи (были снесены в `f52c470e`, `marko-wave-2026-12-13.md:40`) |

### 4.2. Подтверждённые живым аудитом дефекты и задачи полировки UI для Гидрогенов

Каждая строка ниже проверена `read_file` на текущем дереве (`HEAD`). Задачи расположены в порядке «максимум пользы игроку при 0 риске регрессии»:

| Тикет | Файл и точные строки | Реальная проблема (факт с диска) | Конкретное исправление (DoD) |
|---|---|---|---|
| **UI-1** | [`src/app/ui_shell.cpp:61-64`](file:///c:/gigahrush2/src/app/ui_shell.cpp#L61-L64), [`src/render/conversation_ui.cpp:149-151`](file:///c:/gigahrush2/src/render/conversation_ui.cpp#L149-L151), [`src/render/inventory_ui.cpp:383`](file:///c:/gigahrush2/src/render/inventory_ui.cpp#L383), [`src/app/craft_ui.cpp:309`](file:///c:/gigahrush2/src/app/craft_ui.cpp#L309) | **1) Дев-жаргон на экране смерти:** `ui_shell.cpp:61-63` выводит игроку строку `"Тактов вахты"` с сырым `d.survivedTicks` (125 Гц тики движка!). **2) Разнобой валюты:** `craft_ui.cpp:309` пишет `"%d ₽"`, а `ui_shell.cpp:64` и `inventory_ui.cpp:383` пишут `"руб."`, `conversation_ui.cpp:149,151` — `"руб"`. | 1) В `ui_shell.cpp:61-63` заменить сырые `survivedTicks` на игровую вахту `watch_cycle(d.survivedTicks)` + `watch_watch_digit` + `watch_tact_digit` (`"Вахта %llu.%d.%d"`, как в `hud_ui.cpp:100-102`) или убрать дублирующую строку «тактов», оставив `"Прожито в секторе"` (`мин с`). 2) Унифицировать отображение денег во всех пользовательских окнах на **`₽`** (глиф `U+20BD` гарантированно загружен в `imgui_layer.cpp:130`). |
| **UI-2** | [`src/app/main.cpp:368`](file:///c:/gigahrush2/src/app/main.cpp#L368) | Заголовок окна приложения — `"gigahrush2 — voxel core"` (техническое имя движка, нарушает запрет дев-жаргона для игрока и Steam-релиза). | Сменить на `"GigaHrush 2"` (или `"ГИГАХРУЩ 2"` / `"GigaHrush 2"` — проверить кодировку заголовка Windows UTF-8 в SDL3, безопасно `"GigaHrush 2"`). |
| **UI-3** | [`src/app/settings_ui.cpp:37-58`](file:///c:/gigahrush2/src/app/settings_ui.cpp#L37-L58) | В таблице переназначения клавиш игрока вперемешку с ходьбой и инвентарём стоят отладочные команды `"Консоль"`, `"Служебная панель"`, `"Полёт сквозь стены"`, `"Полёт: вверх"`, `"Полёт: вниз"`, `"Полёт: вниз (доп.)"` (`:39-40,44,53-55`). | Разделить список клавиш на 2 понятные группы: основные игровые клавиши (верх таблицы, всегда на виду) и свёрнутый по умолчанию `ImGui::CollapsingHeader("Служебные и отладка")` для `console`, `hud`, `fly*`, не ломая при этом `KeybindTable` и `rebindCapture`. |
| **UI-4** | [`src/app/hud_ui.cpp:69,83-90,109,138-157,334-346`](file:///c:/gigahrush2/src/app/hud_ui.cpp#L49-L160) | 1) В `draw_health` (`:63`) и `draw_deed` (`:241`) ширина прогресс-бара жёстко `160.0f`, шрифт всегда `15.0f` (`imgui_layer.cpp:177`) — на высоких разрешениях 1440p/4K и узких окнах `< 1024px` стоит проверить обрезание и читаемость; 2) В `draw_needs` (`:83-90`) три показателя слипаются одной строкой без визуального разделения (`ЕДА 84 ВОДА 91 СОН 77`) и при 100% норме не применяют принцип «спокойный приглушённый `kPhosphorDim` / акцент только при предупреждении» (проверка: при `> warnAt` уже `kPhosphorDim`, это хорошо, добавить аккуратные разделители `|` в стиле КИПиА и индикатор перегруза при `overloaded`). | Проверить на 2 разрешениях (`1280x720` и `1920x1080`) через `--shot`: 0 клиппинга `...`, 0 наезда центрального слота `##hud_c` (`:335`, `ds.y * 0.5f + 48.0f`) на нижние слоты `##hud_bl`/`##hud_br`, читаемый контраст всех 4 слотов поверх ярких и тёмных сцен (пол `kHudBgAlpha = 0.78f` + рамка `crt::kEdge`). |
| **UI-5** | [`src/render/inventory_ui.cpp:277-460`](file:///c:/gigahrush2/src/render/inventory_ui.cpp#L277-L460), [`src/render/conversation_ui.cpp:69-215`](file:///c:/gigahrush2/src/render/conversation_ui.cpp#L69-L215), [`src/render/journal_ui.cpp:10-53`](file:///c:/gigahrush2/src/render/journal_ui.cpp#L10-L53) | Проверка переполнения текста и клавиатурной навигации: 1) `conversation_ui.cpp:124` (`"стрелки | Enter | Esc"`) и `:210` (`"Enter внести всё | T снять 1000 | Esc уйти"`) — проверить привязку к реальным клавишам и отсутствие обрезания длинных узлов диалога; 2) `inventory_ui.cpp` — проверить перенос длинных описаний и 0 наезда на кнопки действий (`Использовать`/`Надеть`/`Выбросить`); 3) `craft_ui.cpp:56-59` использует `static` переменные состояния окна (не сбрасываются при смене забега/станции — сбросить `recipeFilter` при закрытии или перенести в `CraftUiState`). | Вынести `static` состояние окна `craft_ui.cpp:56-59` в чистую структуру; проверить в живом `--shot` с открытыми окнами инвентаря/крафта/диалога отсутствие горизонтального скролла и обрезанных кнопок. |
| **UI-6 (отложено до формы ядра)** | Все 30 строк кириллицы в `hud_ui.cpp`, 66 в `settings_ui.cpp`, 43 в `craft_ui.cpp`, 56 в `inventory_ui.cpp`, 16 в `ui_shell.cpp` | **CANON S27.4:** игровые и UI-тексты должны мигрировать из C++-литералов в таблицу локализации (`id,ru,en`). **НО:** создание новой CSV и кодогена `gen_*_table.py` — это класс **`core`** (`tools/core_boundary.txt:31`). | **Для Гидрогена сейчас:** 1) **Не добавлять новых хардкодных кириллических описаний контента** (мобов, предметов, ситуаций речи, этажей — всё брать из `*_table.h`); 2) Не плодить новых систем строк в обход таблицы; 3) `src/app/bloknet_ui.cpp` (37 строк кириллицы, 1,220 строк) — **НЕ РАСТИТЬ** (заморожен до формы макромира, `marko-wave-2026-12-13.md:71`). |

### 4.3. Проверка UI перед сдачей тикета
1. **Запрет самоприёмки без PNG:** любая правка `hud_ui.cpp`, `imgui_layer.cpp`, `crt_style.h`, `settings_ui.cpp`, `craft_ui.cpp`, `inventory_ui.cpp`, `conversation_ui.cpp`, `ui_shell.cpp` обязана сопровождаться живым `--shot` (`--floor 6`, `--frames 120`, с открытым окном через `--exec` при правке модалки) и проверкой PNG слепым `flash` Visual Critic (см. чеклист в Плейбуке 05 §4).
2. **Обязательные 3 гейта без сборки:**
   ```powershell
   cmake -P tools/check_source_rules.cmake
   cmake -P tools/check_ladder.cmake
   cmake -P tools/check_core_lock.cmake
   ```
3. **Запрещено трогать в рамках UI-тикетов:** `src/game/*`, `src/sim/*`, `src/world/*`, `shaders/*`, `data/*`, `tools/*`, `CMakeLists.txt`.
