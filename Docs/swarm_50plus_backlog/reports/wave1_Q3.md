# ВОЛНА 1 · ОТЧЁТ СЛОТА Q3 — 4-State UI QA (GH2-0946..GH2-0955, READ-ONLY)

Дата: 2026-12-16 · HEAD: `856e88a` (origin/main) · Режим: READ-ONLY-QA (0 правок в `src/` и `data/`)
Слот: Q3 (`task/q3-4-state-ui-qa-gh2-0946-0955-read-only-pVahAarK`)

## 0. МЕТОД И ОГРАНИЧЕНИЕ ВЕРДИКТОВ

Окружение: Linux (Debian 13), поднята среда сборки: `glslc 2025.2`, Vulkan-заголовки,
`libvulkan`, software-драйвер Vulkan `llvmpipe` (lavapipe), X11/SDL3-зависимости,
`cmake -S . -B build -G Ninja` — configure УСПЕШЕН (SDL3/EnTT/ImGui скачаны FetchContent).

**Сборка падает на битом `origin/main`** — Core RFC-00 ниже. Бинарника нет, поэтому
*каждый* runtime-пункт DoD (скриншоты 1440×900 / 1280×800, замеры px, контраст 4.5:1,
ручной ввод кириллицы) не исполнен и честно помечен `RUNTIME:НЕВЕРИФИЦИРОВАНО`.
Все прочие вердикты — статические, по коду с точными `[файл:строка]`, снятыми с HEAD
`856e88a`. Ничего не выдумано: что не найдено в коде — помечено `NOT_FOUND`.

## RFC-00 · BLOCKER: маркеры конфликта git закоммичены в origin/main

- **Где:** `src/game/program_table.h` (22 строки-маркера: 16, 19, 22, 28, 38, 44, 54 …),
  `src/game/program_modules.h` (тот же дефект). Класс `core` (`src/game` вне
  `floors/`/`programs/`) — руками не правлю.
- **Источник:** merge `7c58da9` «Merge swarm/programs-all: GH2-0856..0879 …»
  (2026-12-16 01:07 UTC) — влит с неразрешённым конфликтом HEAD (kProgramCount=2)
  против `origin/swarm/programs-all` (kProgramCount=10).
- **Воспроизведение:** `cmake --build build` →
  `error: version control conflict marker in file` (первый — `program_table.h:16`),
  далее каскад redefinition/'kProgramCount' was not declared; `ninja: build stopped`.
  `git status` чистое — маркеры в самом коммите, `git show HEAD:src/game/program_table.h | grep -c '^<<<<<<<'` = 22.
- **Влияние:** не собирается `giga_game` и весь app на любой платформе; вся runtime-QA
  волны (не только Q3) заблокирована.
- **Маршрут фикса (ведущий ядра):** перерезать merge `7c58da9` по правилу ядра —
  программные таблицы пересобрать генератором из CSV (`gen_program_table*`, сторона
  `origin/swarm/programs-all`, kProgramCount=10), не руками. После починки — перегон
  съёмки Q3 по настоящему бинарнику.

---

## RFC-01 · BLOCKER: samosbor.cpp не собирается GCC (uint64_t vs 4ull в std::min)

- **Где:** `src/game/samosbor.cpp:328` — `const std::uint64_t s1 = std::min(cur.slot, s0 + 4ull);`
- **Корень (портабельность):** на Linux/GCC 14 `uint64_t` = `unsigned long`, а литерал
  `4ull` = `unsigned long long` — разные типы, вывод шаблона `std::min` не удаётся;
  на MSVC `uint64_t` = `unsigned long long`, поэтому Windows-сборка проходит.
  Коммит-источник: `9153703` («мотор, Б25 Я3»).
- **Repro:** `cmake -S . -B build -DCMAKE_CXX_FLAGS="-Wno-ignored-qualifiers" && cmake --build build`
  на Debian 13 / GCC 14.2 →
  `samosbor.cpp:328:38: error: no matching function for call to 'min(const uint64_t&, long long unsigned int)'`.
  Это **единственная** ошибка дерева: `ninja -k 0` падает только здесь (EnTT-ворнинг
  `-Wignored-qualifiers` из FetchContent-зависимости снят флагом конфигурации —
  это не ошибка исходников репо).
- **Фикс (одна строка, для линии ядра):**
  `std::min<std::uint64_t>(cur.slot, s0 + 4ull)` либо `s0 + std::uint64_t{4}`.
  READ-ONLY-слот src/ не правит.
- **Влияние:** снова нет бинарника → runtime-фаза Q3 (скриншоты 1440×900/1280×800)
  заблокирована. Статические вердикты выше остаются в силе.

## ТИКЕТЫ

### GH2-0946 · UI: Главное меню + Загрузка
- **FILES:** — (read-only) · вердикт по `src/app/app_ui_dispatch.cpp`, `src/app/save_slot.cpp`
- **VERIFIED (статика):** RT-11 **ALREADY_DONE** (фикс `a242e0e`, GH2-0754/0755/0800):
  `format_slot_meta()` (`app_ui_dispatch.cpp:262-283`) зовёт `slot_read_meta()`
  (`save_slot.cpp:372`) и печатает «Эт.%d · %d/%d ЗДР · %d ₽» (+ «· Самосборов: %u»),
  фолбэк «(занят)» — размер файла в КБ игроку больше не показывается; вызовы в меню
  слотов `app_ui_dispatch.cpp:1745,1827` и в мосте `app_save_bridge.cpp:606,1073`.
  Первичная CTA: меню «НОВАЯ ВАХТА // СЛОТ» (`app_ui_dispatch.cpp:1769`) — один экран
  выбора слота. RUNTIME:НЕВЕРИФИЦИРОВАНО — «ровно 1 Primary CTA» и «0 клиппинга "…"»
  на 1440×900/1280×800 без бинарника не снимались; guard'ов Ellipsis/truncate в
  `app_ui_dispatch.cpp` grep'ом не найдено (NOT_FOUND).
- **NOTES:** вернуться к съёмке сразу после RFC-00.

### GH2-0947 · UI: Боевой HUD
- **FILES:** — (read-only) · вердикт по `src/app/hud_ui.cpp`
- **VERIFIED (статика):** газ/вода — `hud_ui.cpp:648-702` (порог `kWaterWarnSubs`,
  «deep» при ≥ kSubVoxels/2). ПСИ < 0.20: пульс-алерты и слухи/речь гейтятся
  `safeNoFlicker` (`hud_ui.cpp:782,841,855,873`), плавное дыхание 0.4 Гц без
  стробоскопа — `:673-675,798`. Свободный курсор: подсказка «Tab» — `hud_ui.cpp:318`.
  RUNTIME:НЕВЕРИФИЦИРОВАНО — «0px шума в норме» и контраст ≥ 4.5:1 не измерялись.
- **NOTES:** состояние «перегруз >95%» в `hud_ui.cpp` NOT_FOUND (по «перегр/overload/
  0.95/нагруз»): единственный найденный `overloaded` — в debug-оверлее
  (`app_debug_overlay.cpp:367`), не в боевом HUD. Либо состояние называется иначе,
  либо индикатора сети в HUD нет — уточнить у владельца тикета; на HUD-состояниях
  «низкие ОЗ/ПСИ» код есть (см. выше).

### GH2-0948 · UI: Инвентарь + Контейнер + Персонаж
- **FILES:** — (read-only) · вердикт по `src/render/inventory_ui.cpp`
- **VERIFIED (статика):** четыре ролевых слота подтверждаются: `FormRole::Grasp`
  «рука (ЛКМ / ПКМ)», `Rigid` «тело», `Sense` «голова», `Core` «пояс (артефакт)»
  (`inventory_ui.cpp:70-72,91-107`); раскладка по ролям — `:218,307,312`.
  RUNTIME:НЕВЕРИФИЦИРОВАНО — ячейки ≥ 48 px, иконки и 0 обрезаний на двух резолюциях
  не измерялись (нет бинарника).
- **NOTES:** `inventory_ui.*` — замороженная зона POST-P4A; READ-ONLY соблюдён.

### GH2-0949 · UI: Блокнет / Хрущнет
- **FILES:** — (read-only) · вердикт по `src/app/bloknet_ui.cpp`
- **VERIFIED (статика):** ровно 6 вкладок — `kTabOrder` (`bloknet_ui.cpp:1193-1200`):
  Bred, Samosbor, Liquidator, Trade, Zhek, All. Фильтр текущего этажа:
  `state.filterCurrentFloor` + `thread_floor_match(...)` (`:1207-1212`). ПСИ-тред
  при `psi01 < 0.50`: `psi_stage_of` (`:58-60`) + «ПСИ-газлайтинг» фантомных постов
  (`:719-737`). Навигация при вводе текста гейтится `WantTextInput` (`:1330,1654`).
  RUNTIME:НЕВЕРИФИЦИРОВАНО — «0 ухода за край», «0 протекания чужих этажей» и
  открытый тред скриншотами не проверены; статика RT-09 (протечка фильтра по чужим
  `#N`) — фикс включён в `b28087b`, отдельной ревизии сопоставления по `op.floorTag`
  поверх `thread_floor_match` не видел.
- **NOTES:** — 

### GH2-0950 · UI: Крафт и Разбор
- **FILES:** — (read-only) · вердикт по `src/app/craft_ui.cpp`
- **VERIFIED (статика):** «×1 / ×5 / Макс (%d)» — `craft_ui.cpp:458-463`; фильтры
  категорий — `kCategoryFilters` (`:71-90`, счётчик `:84-85`); текстовый поиск
  `recipeFilter` (`:135`). RUNTIME:НЕВЕРИФИЦИРОВАНО — «0 "…" в названиях 145
  рецептов» на двух резолюциях не снималось; Ellipsis-guard в `craft_ui.cpp` NOT_FOUND.
- **NOTES:** вкладка разбора — на прогоне после RFC-00.

### GH2-0951 · UI: Диалоги и Журнал
- **FILES:** — (read-only) · вердикт по `src/render/conversation_ui.cpp`, `src/render/journal_ui.cpp`
- **VERIFIED (статика):** навигация W/S (`conversation_ui.cpp:119-129`) и Enter
  (`:238,351`) гейтится `navAllowed = !WantTextInput` (`:119`) — сырые тех-имена
  `cond` в ввод не проваливаются. Журнал: вкладок **три**, не четыре — «Поручения»,
  «К сдаче», «Справка» (`journal_ui.cpp:113-115`, TabBar `:120`, табы `:121,135,147`).
  RUNTIME:НЕВЕРИФИЦИРОВАНО — узлы `ask_block`/`ask_floors` с 10..16 ответами и
  «0 скрытых опций» скриншотами не проверены (статика: потолок 16/16 — RT-21,
  `conversation.cpp:25-34`, опции физически помещаются в лимит).
- **NOTES:** расхождение тикета с кодом: «все 4 вкладки Журнала» — в коде 3. Ведущему:
  либо тикет устарел, либо 4-я вкладка ждёт своей формы.

### GH2-0952 · UI: Настройки
- **FILES:** — (read-only) · вердикт по `src/app/settings_ui.cpp`, `src/render/imgui_layer.cpp`
- **VERIFIED (статика):** вкладок **пять**, не шесть — `kTabs`
  (`settings_ui.cpp:603-610`): Экран, Звук, Игра, Управление, Доступность. Отдельной
  вкладки «Графика» нет: графика внутри «Экран» (тикет перечисляет обе —
  расхождение тикета). `uiScale`: хранение/кламп 0.75..1.75
  (`settings_ui.cpp:240-242,788`; `imgui_set_user_scale` `imgui_layer.cpp`), итог
  `compute_ui_scale` клампит 0.75..2.5 и знает Deck-резолюцию 1280×800
  (boost 1.08). `watchMode` — тумблер в UI есть (`settings_ui.cpp:120,581-586`) —
  RT-12 закрыт. **fpsCap — RT-10 ALREADY_DONE**: читатель появился, пейсер кадра
  по `ui_runtime_config().fpsCap` — `app_render_frame.cpp:86-89` (SDL_DelayNS).
  RUNTIME:НЕВЕРИФИЦИРОВАНО — «0 обрезанных слайдеров» и индикатор VRAM на
  uiScale 0.85/1.0/1.25/1.35 скриншотами не проверены.
- **NOTES:** «читаемый индикатор VRAM» — по коду настроек NOT_FOUND (нет вхождений
  VRAM/видеопамять); находится ли он на вкладке «Экран» из рендера — на прогоне.

### GH2-0953 · UI: Лифт, RunOver, Интро
- **FILES:** — (read-only) · вердикт по `src/app/app_ui_dispatch.cpp`
- **VERIFIED (статика):** досье: «СЕКТОРА СТОЯКА (наведите для досье)»
  (`app_ui_dispatch.cpp:1390`), «ПАСПОРТ ЭВМ-86 // #%d %s» (`:1451`) — синхронизация
  паспорта лифта RT-08 включена в `b28087b`. Точка возврата на RunOver — RT-27
  **ALREADY_DONE** (фикс `a242e0e`): под кнопкой «ПРОДОЛЖИТЬ С СОХРАНЕНИЯ»
  печатается «Эт.%d · %d/%d ЗДР · %d ₽ · запись: %s» (`app_ui_dispatch.cpp:2003-2017`,
  причина из `save_reason_label_ru` `:286-293`). Интро: `AppScreen::Intro`
  (`app_ui_dispatch.cpp:1613-1656`). RUNTIME:НЕВЕРИФИЦИРОВАНО — «все 15 досье без
  клиппинга» на двух резолюциях не снималось.
- **NOTES:** — 

### GH2-0954 · UI/Shader: Safe Mode и Дальтонизм
- **FILES:** — (read-only) · вердикт по `src/app/hud_ui.cpp`, `src/render/vk_renderer.cpp`, `src/render/imgui_layer.cpp`, `src/app/app_render_frame.cpp`
- **VERIFIED (статика):** `safeNoFlicker` глушит: зерно рендера
  (`vk_renderer.cpp:852-857`), HUD-пульсы и мигания (`hud_ui.cpp:87,122,131,210,
  673-675,782,798,841,855,873`), post_pass (`app_render_frame.cpp:604`).
  `colorblindMode` 0..3 — кламп (`imgui_layer.cpp:200-205`), палитра применяется
  стилем (`:267,441-445`); пресеты: 1 — протанопия «сине-жёлтый», 2 — дейтеранопия
  «бирюзово-золотой», 3 — триданопия «бирюзово-коралловый»
  (`imgui_layer.cpp:115-190`). RUNTIME:НЕВЕРИФИЦИРОВАНО — серия кадров с
  `safeNoFlicker=true` (туман, ДРЛ-лампы, ПСИ post_pass — 0 мигания) и различимость
  маяков лифта/кислоты на `#6`/`#3` в 4 пресетах не снимались.
- **NOTES:** «ДРЛ-лампы» grep'ом по src/ и shaders/ NOT_FOUND как строка —
  мигание ламп именуется иначе (генераторы света этажей); кадр-в-кадр сравнение
  возможно только на бинарнике.

### GH2-0955 · UI/Input: Кириллица и WantTextInput
- **FILES:** — (read-only) · вердикт по `src/render/imgui_layer.cpp`, `src/input/input.cpp`
- **VERIFIED (статика):** шрифт: кириллические диапазоны + расширение (₽, Latin-Ext,
  рамки, знаки препинания) — `imgui_layer.cpp:275-278`; «ё» (U+0451), «ъ», «ш» внутри
  `GetGlyphRangesCyrillic` (0x0400-0x052F). Гвард шрифта: «no TTF … Cyrillic/₽
  glyphs will be missing» — `:383`. Alt+Tab: `SDL_EVENT_WINDOW_FOCUS_LOST` →
  `clear_transient_()` + `warpGuard_` (`input.cpp:124-128`); `clear_transient_`
  сбрасывает мышь, прыжок, jump-буфер, тапы и обе зажатые руки (`input.h:92-107`) —
  «курсор освобождается, бег не залипает» подтверждается кодом. Гейты
  `WantTextInput` стоят в диалогах, инвентаре, Блокнете и консоли
  (`conversation_ui.cpp:119`, `inventory_ui.cpp:1832,1863,2373`,
  `bloknet_ui.cpp:1330,1654`, `app_console_cmds.cpp:330`). RUNTIME:НЕВЕРИФИЦИРОВАНО —
  ручной ввод «ш/ё/ъ» в Блокнете, консоли и фильтрах не исполнялся (нет бинарника);
  протокол PASS/FAIL по каждому сценарию сдать на прогоне после RFC-00.
- **NOTES:** — 

## ИТОГ

| Тикет | Вердикт |
|---|---|
| GH2-0946 | ЧАСТИЧНО (RT-11 ALREADY_DONE, `a242e0e`); съёмка — после RFC-00 |
| GH2-0947 | ЧАСТИЧНО; «перегруз >95%» NOT_FOUND в hud_ui — вопрос |
| GH2-0948 | ЧАСТИЧНО; роли Grasp/Rigid/Sense/Core в коде |
| GH2-0949 | ЧАСТИЧНО; 6 вкладок, фильтр этажа, ПСИ-тред в коде |
| GH2-0950 | ЧАСТИЧНО; ×1/×5/Макс и фильтры в коде |
| GH2-0951 | ЧАСТИЧНО; Журнал — 3 вкладки, не 4 (тикет устарел?) |
| GH2-0952 | ЧАСТИЧНО; вкладок 5, не 6; RT-10 ALREADY_DONE (пейсер), RT-12 закрыт |
| GH2-0953 | ЧАСТИЧНО; RT-27/RT-08 ALREADY_DONE (`a242e0e`, `b28087b`) |
| GH2-0954 | ЧАСТИЧНО; safeNoFlicker и 4 пресета дальтонизма в коде |
| GH2-0955 | ЧАСТИЧНО; FOCUS_LOST-сброс и кириллица шрифта в коде |

Ни один тикет не закрыт вердиктом DONE: весь runtime-план DoD заблокирован RFC-00
(битые `program_table.h`/`program_modules.h` в `origin/main`, merge `7c58da9`).
src/ и data/ не тронуты; всё изменение — этот отчёт.
