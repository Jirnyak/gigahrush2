# Аудит мостов оболочки `src/app/` (NEON-59D)

## Зона работы

Правки внесены строго в пять открытых файлов оболочки (`shell` по `tools/core_boundary.txt`):

- `src/app/app_light_bridge.cpp`
- `src/app/app_particle_bridge.cpp`
- `src/app/app_render_frame.cpp`
- `src/app/app_floor_setup.cpp`
- `src/app/app_save_bridge.cpp`

Заголовки `.h`, `src/app/main.cpp`, `src/render/*`, `src/game/*`, таблицы `data/*`, скрипты `tools/*` и тесты `tests/*` не менялись.

## Аудит бюджета ламп и горячего кадра

Проверил путь доставки света от перестроенных этажей (160–220 ламп на этаж) до `GpuLightGrid`:

- Потолок статической таблицы `gpu::kRootLights = 131072`, сетка `64×64×64` держит до `63` индексов на клетку `4×4×4 м`. Переполнения по общему числу ламп нет.
- `GpuLightGrid::update_and_dispatch` проверяет маску живости `staticAliveBits_` на интервале `[copyLo, copyHi)` и пропускает лишний dispatch при неизменной активности статичных ламп.
- Риск возникал в двух случаях: при заданном бюджете `GIGA_LIGHT_BUDGET` обычные светильники могли занять первые слоты раньше критических маяков (`lift_beacon_red`, `lift_beacon_cyan`, `emergency_red_plafon`), а статическая лампа без выданного слота (`pl.slot == kNoLightSlot`) тихо гасла без запасного динамического пути.
- В `app_light_bridge.cpp` добавил двухпроходную раскладку слотов в `rebuild_static_light_table` (маяки лифта и аварийные плафоны получают слоты первыми), поднял приоритет таких маяков до `tier 1` в `collect_scene_lights` и добавил запасную подачу статической лампы без слота в динамический список по видимости.

## Список изменений (ДО -> ПОСЛЕ)

| Файл и строки | Проблема (ДО) | Решение (ПОСЛЕ) |
|---|---|---|
| `src/app/app_light_bridge.cpp:30-39, 114-128, 305-334` | Порядок раздачи слотов зависел от обхода ECS: при узком `GIGA_LIGHT_BUDGET` маяки лифта и аварийные плафоны могли отброситься; статическая лампа без слота теряла свет полностью; динамические маяки шли в `tier 2`. | Добавил `is_priority_beacon` (`lift_beacon_red`, `lift_beacon_cyan`, `emergency_red_plafon`), двухпроходное выделение слотов в `rebuild_static_light_table`, приоритет `tier 1` и динамический резерв при `pl.slot >= lampTable.level.size()`. |
| `src/app/app_particle_bridge.cpp:225-260` | `upload_wires` и `upload_cloths` дёргали `std::getenv("GIGA_WIRE_DBG")` на каждой смене этажа и перестройке антуража. | Кэшировал проверку переменной окружения в `static const bool`. |
| `src/app/app_render_frame.cpp:102-108` | В `pace_frame_to_cap` при `0 < remain < 0.0005` вычитание `remain - 0.0005` давало отрицательный `double`, который при касте в `std::uint64_t` переполнялся и мог усыпить поток в `SDL_DelayNS`. | Защитил `SDL_DelayNS` условием `if (remain > 0.0005)`. |
| `src/app/app_render_frame.cpp:199-221, 426-428, 735-736, 883-885` | Векторы кадра `wirePinsFrame`, `wireAliveFrame`, `clothPinsFrame`, `clothAliveFrame` и `pushBodies` росли инкрементально через `push_back` без `reserve`; в расчёте `cubeMs`/`bodyMs` был неявный каст `uint64_t`; в `shot_handle_early_player_death` два неиспользуемых параметра давали `C4100` под `/W4`. | Добавил предварительный `reserve`, явный каст `static_cast<double>`, убрал имена неиспользуемых параметров без смены сигнатуры. |
| `src/app/app_floor_setup.cpp:87-128, 165-177` | `npc_title` не проверял `pool.valid(id)` и не защищал обрезку UTF-8 на границе буфера; `report_floor_places` суммировал возврат `std::snprintf` без защиты от переполнения буфера `1024` байт. | Добавил проверку `pool.valid(id)`, `utf8_trim_incomplete` и безопасный учёт длины записи в `report_floor_places`. |
| `src/app/app_save_bridge.cpp:21-25, 198-250, 278, 514-525, 600, 711, 742, 904, 1185, 1270, 1380` | Дублирующийся `#include "app/settings_ui.h"`; неквалифицированный `kTriggerJournalMax` в `fill_run_state` ломал компиляцию вне `namespace giga::game`; 12 читающих обращений к ECS шли без `const`; `fill_run_state`, `do_ride` и `step_lift_ride_machine` читали компоненты без `try_get`-страховки; в тексте режима Вахты стояла мета-метка `(#6/#14/#-1)`. | Удалил дубль `#include`, поставил `game::kTriggerJournalMax`, перевёл все читающие обращения на `const` и `try_get<const T>`, заменил `(#6/#14/#-1)` на `(Хрущи, Рынок, Метро)`. |

## Инварианты и проверки

- Сигнатуры всех функций в `.h` сохранены (`codebase-memory` `trace_path` подтвердил точки вызова `collect_scene_lights`, `rebuild_static_light_table`, `render_frame_record`, `process_save_and_run_requests`).
- Новых аллокаций в горячем кадре, исключений (`try`/`catch`) и `dynamic_cast` нет.
- Итоги `MSVC /Zs /W4 /WX`, `check_core_lock.cmake` и `lint_russian_slop.py --strict` приложены в отчёте сдачи L1.
