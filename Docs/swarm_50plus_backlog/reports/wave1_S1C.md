# Отчёт слота S1C (app_ui_dispatch, T2-MED) — волна 1

Тикет GH2-0880 — панель мини-игры `valve_balance`, последний открытый тикет бэклога.
База истины: `origin/main` @ `956d513` (2026-12-16). Эксклюзивный скоуп:
`src/app/app_ui_dispatch.cpp` — другие файлы не тронуты.

## Вердикт

| TICKET | FILES | VERDICT / VERIFIED | NOTES |
|---|---|---|---|
| GH2-0880 | `src/app/app_ui_dispatch.cpp` | DONE | Пульт «КОНТУР ДАВЛЕНИЯ // БАЛАНСИР»: 4 вертикальных манометра (шкала 0..100, риски каждые 25), зелёная зона нормы `45..55` из слотов `ValveNormLo/Hi` — штриховка диагональными штрихами (читаемо при дальтонизме, зона не кодируется только цветом) + крупная цифра значения у каждого манометра; стрелка уровня зелёная `crt::kPhosphor` в норме / красная `crt::kDanger` вне. Кнопки на каждый манометр: `+` накачать (`valve_pump_base+i`), `-` сброс (`valve_drain_base+i`), `=` перепуск (`valve_link_base+i`), 48×40. Строка-подсказка `+ НАКАЧАТЬ  - СБРОС  = ПЕРЕПУСК`. Окно 460×420 через `begin_program_window` — зажато в рабочий стол, на `1280×800` вписывается |

## Как подключено (важно для L1)

- Четвёртый пульт по образцу трёх пультов S1B (`41a8961`): сеанс ищется через
  `program_board_session(ctx, 4u)` — модуль 4 = `valve_balance` в
  `kProgramModule` (`program_table.h`, оба варианта программы: `valve_balance`,
  `valve_balance_tight`); окно открывается рядом с разговором, пока сеанс жив.
- Состояние читается ТОЛЬКО слотами модуля (`valve_balance_slot`:
  `ValveBar0..3`, `ValveMoves`, `ValveWager`, `ValvePayout`, `ValveNormLo/Hi`),
  ходы уходят ТОЛЬКО через `session_move` — ответ ИИ доигрывается штатным
  `autoFinishAi`. Реестр и состояние программ UI напрямую не трогает.
- Включение добавлено: `game/programs/valve_balance.h`. Никаких новых
  `//`-комментариев (единственное `//` в диффе — внутри строкового литерала
  заголовка окна, стиль трёх пультов S1B), никаких `switch`.
- Зона нормы берётся из слотов, а не из констант UI: вариант `tight`
  (`48..52`) рисуется тем же кодом.

## Гейты (Debian 13, g++ 12, дерево = рабочая копия)

| Гейт / проверка | Результат |
|---|---|
| `g++ -fsyntax-only -std=c++23 -Wall -Wextra -fno-rtti -fno-exceptions` (+ entt v3.14.0 / imgui v1.91.5 / SDL3 3.4.22 / Vulkan-Headers через `-isystem`) на `src/app/app_ui_dispatch.cpp` | EXIT 0, 0 ошибок, 0 предупреждений (MSVC `cl /Zs /W4` в среде нет — заменено по условию тикета) |
| `cmake -P tools/check_source_rules.cmake` | PASS files_scanned=559 (GIGA_COMMENTS lines=1946/2425, tails=1916/2212 — только вниз) |
| `cmake -DGIGA_ROOT=$(pwd) -P tools/check_core_lock.cmake` | PASS files=1463 rules=25 core=407 open=877 shell=132 gen=47 locked=17 |
| `cmake -DGIGA_ROOT=$(pwd) -P tools/check_ladder.cmake` | PASS files=491 modules=220 wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 board=off writers=237/240 |

## Не проверено здесь (за интегратором)

Прогон игры и визуальная приёмка пульта на `1280×800` и в 4 режимах
дальтонизма — GPU/окно в среде слота нет (та же оговорка, что в отчёте S1B);
все состояния выводятся из реальных слотов сеанса, ходы — только `session_move`.
