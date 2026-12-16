# ВОЛНА 1 · СЛОТ S1 — app-ui-dispatch · ОТЧЁТ

Тикеты: GH2-0752..GH2-0753, GH2-0759..GH2-0762. Скоуп: `src/app/app_ui_dispatch.cpp` (эксклюзивно) + неизбежные починки ботч-мержа (см. NOTES).
База на старте: `856e88a`. Машина: Linux-песочница, GCC 14.2 (Debian), `-std=c++23 -fno-exceptions -fno-rtti -Wall -Wextra`. MSVC /W4 недоступен (нет Windows-стенда, CI мёртв — биллинг): ноль предупреждений подтверждён эквивалентным прогоном GCC по всей единице сборки `app_ui_dispatch.cpp` (EXIT 0, пустой stderr). Полная `cmake`-сборка не идёт в песочнице: `find_package(Vulkan)` не находит SDK (apt без root) — компиляция проверена по-старому слота S4: отдельный `-fsyntax-only` с `-I src -I _deps/imgui-src -I _deps/entt-src/single_include -I Vulkan-Headers -I SDL3/include`.

## GH2-0752 | FILES: src/app/app_ui_dispatch.cpp | VERDICT: DONE (остаток после ALREADY_DONE)
Сверка `floor_raid_dossier()` с фактическими `attach_prop_interact(...)` всех модулей (`grep -o 'interact_row("[a-z_]*")' <floor>_module.cpp | sort | uniq -c`, каждый из 15 этажей).
ALREADY_DONE-часть: `61792da` (правда о Падике #4 и Базаре #14). Остаток, найденный моей сверкой: **Conduit #1** — модуль ставит `lab_bench` (`src/game/floors/conduit/conduit_module.cpp:91` `interact_row("lab_bench")`, `:245` `attach_prop_interact(ctx.reg, lab, iLab)`), строка досье лгала молчанием. ДО: «Терминал Хрущнета, Токарка, Верстак, Койки, спецсхроны.» ПОСЛЕ: «Терминал Хрущнета, Лаборатория, Токарка, Верстак, Койки, спецсхроны.» — порядок единого столбца 61792da сохранён.

Сверка 15/15 (модуль → досье): reactor ✓, metro ✓, conduit ← исправлен, depot ✓, collector ✓, padic ✓, blame ✓, boiler ✓, archive ✓, hydroponics ✓, infirmary ✓, substation ✓, slaughterhouse ✓, khrushi ✓, bazaar ✓. Пропущенных станций 0.

## GH2-0753 | FILES: src/app/app_ui_dispatch.cpp | VERDICT: ALREADY_DONE (61792da), сверено независимо
Строки станций верхних этажей #7/#8/#9/#12/#13/#15 совпадают с модулями 1:1 (сверка п. выше). `needsMask` правдив по амбиентным опасностям: true — котельная (МЕТАН под сводами), коллектор (кислотные отстойники `kCoAcidSumps`, collector_module.cpp:44), гидропоника (споры), ствол (газовые камеры), санчасть (дезгаз/ПСИ-эхо), скотобойня (кровь+кислота=хлор), реактор (фон/ПСИ-резонанс); false — падик, бездна, хрущи, депо, подстанция, базар (кислородные баллоны/канистры там — обыскные пропы, не амбиент; то же у падика/базара в текущем состоянии). Предупреждение «голова открыта» срабатывает только там, где головному предмету есть что ловить.

## GH2-0759 | FILES: — | VERDICT: ALREADY_DONE
Именованный жаргон отсутствует: `grep -n "№ u\|2x2\|\[s\]\|UUID\|%016lX\|0x%"` по `app_ui_dispatch.cpp` — 0 попаданий в пользовательских строках (единственный `oldToNew[s]` — код, не строка). Сырых кодов секций нет; все метки ImGui — диегетический русский («ЭВМ-86», «Слот %d», «паспорт»). `[торг] t=%llu` — `fprintf(stderr)`, журнал разработки, не UI.

## GH2-0760 | FILES: src/app/app_ui_dispatch.cpp | VERDICT: DONE (остаток: закрытие по Esc)
Подтверждения уже стояли (`61792da`-эпоха): перезапись занятого слота (`pendingOverwriteSlot`, страница «Новая вахта»), удаление забега (`pendingDeleteSlot`, страница «Загрузить»), загрузка в паузе (`pendingPauseLoad`) — «Отмена» слева от CTA, затирание одним кликом невозможно. Остаток по DoD — «модалка закрывается по Esc»: добавлено `!ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)` → сброс ожидающего подтверждения во всех трёх блоках (тот же паттерн, что в терминале, `draw_craft_modal`).
VERIFIED: `git diff` прочитан; компиляция EXIT 0, 0 предупреждений.

## GH2-0761 | FILES: — | VERDICT: ALREADY_DONE (5af1933), сверено
Вкладки «ПРОГРАММЫ / ХРУЩНЕТ / СБОРКА» в окне «ТЕРМИНАЛ // ЭВМ-86» (`###terminal_win`) стоят; размер окна фиксирован `SetNextWindowSize` + `termCond` — прыжка высоты при переключении нет; `NoScrollbar` только на вкладке Хрущнета. Кости — ростер `data/programs.csv`. Слоты под `tape_decrypt`/`relay_logic`: сами программы слиты (GH2-0856..0879, `7c58da9`), диегетических дев-заглушек в UI не ставлю — их ростер честнее наполнить отдельным тикетом по окну программ.

## GH2-0762 | FILES: — | VERDICT: ALREADY_DONE (5af1933), сверено числами
Бейдж `[СТАРТ]` у #6 (`kStartFloorNumber = 6`, floor_kind.h:108), `[ЗДЕСЬ]` + янтарный у текущего, `crt::kDanger` для глубоких/гермо-этажей (`deepFloor = f <= 1 || f == 15` — ровно #-2, #-1, #1, #15). Контраст на фоне `kBackdrop(2,8,3)`, формула WCAG: kDanger 5.43:1, kMuted 5.43:1, kAmber 12.53:1, kPhosphor 13.78:1 — все ≥ 4.5:1. Досье наведённого этажа рисуется через `floor_raid_dossier()` (правая панель).

## NOTES (дефекты вне скоупа, найденные по ходу)
1. **Ботч-мерж сломал сборку всего дерева** (P0): `7c58da9` «Merge swarm/programs-all» закоммитил неразрешённые конфликтные маркеры в сгенерированных `src/game/program_table.h` (строки 16/19/22/28/38…) и `src/game/program_modules.h` (включения `tape_decrypt.h`/`relay_logic.h`/`signal_tuner.h`/`valve_balance.h` внутри `<<<<<<< HEAD`). Это класс `gen`: руками не правится — перегенерировано из CSV: `python3 tools/gen_program_table.py` ×2, sha256 второго прогона `c224cacf…` совпал с первым, маркеров 0 (`grep -c '<<<<<<<\|>>>>>>>'` → 0). Генератор: «wrote 10 programs of 5 modules». Тот же ботч: `src/app/settings_ui.h` нёс двойной член `bool watchMode = true;` (строки 59 и 63) — дубль снят, остался один (с поясняющим комментарием). Компиляция всего дерева до этих правок была невозможна ни у одного слота.
2. **`-Wswitch` ×8 в `app_ui_dispatch.cpp`** — легаси от слияния новых этажей: `Vent_tower`/`Laundry`/`Cantina`/`Clinic_lab` не имели кейсов в `floor_title_ru()` и `floor_raid_dossier()` (мой эксклюзивный файл, закон 0 warnings). Добавлены: заголовки из `data/floors.csv` («Вентбашня», «Прачечная», «Столовая», «Закрытый корпус»), досье — по факту модулей: вентбашня — терминал/токарка/верстак, needsMask=false; прачечная — терминал, паровые котлы и дезкамеры, needsMask=true; столовая — терминал/касса, needsMask=false; закрытый корпус — терминал/лаборатория, карантинный изолятор, needsMask=true.
3. Полная `ctest`-прогонка недоступна в песочнице (нет Vulkan SDK, apt без root). Прогнаны компиляторные-эквивалент и все текстовые гейты:
   - `source_rules`: **PASS** files_scanned=559 (GIGA_COMMENTS lines=1945/2425, tails=1912/2212 — оба в потолке);
   - `core_lock`: **PASS** files=1463 rules=25 writers=1;
   - `ladder`: **PASS** up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=237/240;
   - `csv_columns`: **PASS** covered=30/42 dead=8 (без изменений).
4. MSVC /W4 — BLOCKED(hw), как и у всех слотов волны; подтверждение на Windows — после оживления CI (биллинг).
