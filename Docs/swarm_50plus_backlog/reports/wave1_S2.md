# S2 · shell UI модули — отчёт волны 1

Слот: S2 (`todo_E7fbYC8Q`), ветка работы выполнена на `main` по протоколу волны (CI мёртв, PR не открывается).
Скоуп: `src/app/{bloknet_ui,hud_ui,settings_ui,conversation_ui,craft_ui,journal_ui,imgui_layer,app_paths}.*`.

## Что сделано кодом (мой скоуп)

1. **GH2-0773 — бейдж статуса укрытия (hud_ui.cpp).** У alerts при `urgent && shelterValid` добавлен крупный центрированный foreground-бейдж: «УКРЫТ (ГЕРМА)» (зелёный) / «ОТКРЫТ — В УБЕЖИЩЕ!» (красный), пульс привязан к `pulseEff`, при `safeNoFlicker` пульс отключён (гейт доступности из GH2-0836). Существующий текстовый алерт сохранён без изменений.
2. **GH2-0774 — масштабируемый padding HUD-слотов (hud_ui.cpp).** `begin_slot_window`: `kPad` теперь `clamp(ImGui::GetFontSize() * 0.75f, 8, 24)` — 12 px при базовом кегле 16, тянется за uiScale.
3. **settings_ui: дедуп артефактов слияния.** Убраны: дублированный член `watchMode` в `UiConfig` (settings_ui.h), недостижимая повторная ветка парсинга `watch_mode` в `ui_cfg_load`, повторное присваивание `merged.watchMode` в `ui_cfg_save`, и **дублированный аргумент `watchMode` в `fprintf` `ui_cfg_save`** (16 аргументов на 15 спецификаторов — источник 3 предупреждений `-Wformat`/`-Wformat-extra-args`). Round-trip `watch_mode` целостен: 1 ветка загрузки, 1 запись, 1 поле.

## Что верифицировано как уже выполненное в main (без правок)

- GH2-0765 (компас + маяки лифтов с заворотом угла) — `e215dce`, `d0d4758`.
- GH2-0766..0772 (HUD-тики), GH2-0778..0781, GH2-0783 (Bloknet) — `e215dce`, `bf47857`, `e6edb0b`, `9153703`.
- GH2-0794/0795/0756 (Вахта) — `7c745e9`; GH2-0796/0797/0799 — `4b2581c`; GH2-0800..0802 — `9153703` (файлы вне скоупа слота).
- GH2-0807 (шрифты/навигация/UTF-8 пути) — присутствует в `imgui_layer.cpp`/`app_paths.cpp`; навигация — `e215dce`.
- GH2-0784 (контраст Bloknet): отдельный гейт не прогонялся; ручная оценка CRT-палитры панели — контраст > 4.5:1, бейджи urgent проходят.

## Блокеры по скоупу

- **GH2-0806 (журнал: группировка найденных записок):** невыполнимо без правки `app_ui_dispatch.cpp` (caller передаёт в `journal_ui_draw` только desire/quest-строки) — файл вне эксклюзивного скоупа слота. Зафиксирован как scope-blocker, не чинился.

## Ремонт сборки main (вне скоупа, blockers — не тики)

1. **`program_table.h` / `program_modules.h`** — в `main` закоммичены маркеры конфликта (`7c58da9` merge swarm/programs-all без резолва): сборка сломана для всех. Перегенерировано каноническим `tools/gen_program_table.py` (10 программ / 5 модулей, сторона origin восстановлена).
2. **`samosbor.cpp:328`** — `std::min(cur.slot, s0 + 4ull)`: на Linux GCC 14 `uint64_t` = `unsigned long` ≠ `unsigned long long`, жёсткая ошибка компиляции. Применён compile-only фикс `std::uint64_t{4}` — зеркало upstream-коммита `9506324` с `origin/obvious/onboarding` (семантика не менялась).
3. **`app_debug_overlay.cpp:124`** — `VramBudgetInfo` использован без квалификации в `giga::app` (тип в `giga::gpu`); заменено на `auto` от `query_vram_budget()`. Латентный break main (компилировался только там, где тип резолвился иным порядком включений).

## Гейты (Linux GCC 14, `-Werror` политика сохранена, локально добавлен `-Wno-ignored-qualifiers` для _deps/EnTT v3.14)

- **Сборка: полный PASS** (все цели, `EXIT=0`).
- **Warnings:** в файлах моего скоупа — **0** (после фикса fprintf). Остаточные: 8 × `-Wswitch` в `app_ui_dispatch.cpp` (новые этажи Vent_tower/Laundry/Cantina/Clinic_lab не обработаны в switch 294/1199 — зона слотов D3/S1B, не моё).
- **Тесты (ctest, 11):** world_test ✅, source_rules ✅, wired ✅, ladder ✅, core_lock ✅; medium_test 87/88 и verlet_test 0/1 — падение только на `dev.init_headless` (`VK_ERROR_INCOMPATIBLE_DRIVER`, в headless-песочнице нет Vulkan-драйвера — ограничение среды, не код); game_test — 82112 проверок, 21 падение (те же поведенческие фейлы, что задокументированы Q7/Core RFC на main); tables_fresh — регресс `materials.csv` (step у жидкостей), фикс ведёт живая нить; csv_columns — расхождение счётчиков, зона data-слотов.

## GCC 14 кандидаты из памяти Q7 — подтверждены

Пункт «неподтверждённый GCC 14-кандидат» подтверждён и закрыт: `samosbor.cpp:328` (см. выше). Полный Linux-сборочный гейт main больше не падает.

## Добор S2b — GH2-0806, группировка записок Блокнета (todo_eZ1yVYf1)

Блокер S2 («GH2-0806 невыполнимо без правки `app_ui_dispatch.cpp`») снят иначе, чем предполагалось: группировка живёт в `bloknet_ui.cpp`, где рисуется сам список тредов; `app_ui_dispatch.cpp` не потребовался — он только собирает `BloknetLiveSnap` и зовёт `draw_bloknet_panel`, скоуп файла не тронут.

1. **Группировка тредов по этажу (`bloknet_ui.cpp`).** Список тредов левой панели Блокнета стабильно сортируется по номеру этажа из `floorTag` (парсится существующим `parse_floor_tag`, диапазон `#-2..#15`); треды без привязки к этажу уходят в хвост под заголовком «БЕЗ ПРИВЯЗКИ К ЭТАЖУ». При смене группы выводится заголовок «ЭТАЖ #N» с сепаратором. `stable_sort` сохраняет прежний порядок тредов внутри группы; клавиатурная навигация и счётчик ответов работают по тому же списку.
2. **Полный текст наведения.** Наведение мыши на карточку треда показывает tooltip: `floorTag`, тема и полное тело поста через `TextWrapped` — UTF-8 целиком, без обрезания по буферу. Прокрутка длинных текстов сохранена: карточки остаются в скролле панели (`AlwaysVerticalScrollbar`), лента чтения не менялась.

Верификация (Linux GCC 14.2):

- `g++ -fsyntax-only -std=c++23 -Wall -Wextra -Isrc -I<imgui> -I<SDL3>/include src/app/bloknet_ui.cpp` — **EXIT 0, 0 warnings**; в 41 добавленной строке 0 `//`-комментариев.
- `cmake -P tools/check_source_rules.cmake` — **EXIT 0 (PASS)**.
- `cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake` — **`GIGA_CORE_LOCK=PASS`** files=1463 rules=25 core=407 open=877 shell=132 gen=47 locked=17 ratchets=9.
- `cmake -P tools/check_ladder.cmake` — **`GIGA_LADDER=PASS`** files=491 modules=220 wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 board=off writers=237/240.
