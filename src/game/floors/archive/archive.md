# Архив (этаж 8, картотека и аквариумы)

Четырёхъярусное ведомственное хранилище документации с двумя двусветными залами-аквариумами ЭВМ, стеллажными коридорами, двумя читальными залами, кабинетом начальника, четырьмя лифтовыми фойе и четырьмя гермоубежищами. Кирпич `brick` на этаже не используется. Версия генерации `kArchiveGenVersion = 17`.

## Файлы

| Файл | Назначение |
|---|---|
| `archive.h` | Константы: гравитация `kArchiveGravity = NegZ`, земля `kArchiveGroundCoord = 3`, версия `kArchiveGenVersion = 17`, объявления `archive_doorways`, `archive_rooms`, `archive_points`, `archive_apply_rules` |
| `archive_gen.cpp` | Плиты четырёх ярусов (`z = 3, 11, 19, 27`), 2 двусветных аквариума с 1-клеточными проёмами, 4 лифтовых фойе с гермоубежищами, кабинет начальника с фальшстеной, тайники `s1Zone`/`s2Zone`, `archive_doorways` (20 проёмов), `archive_rooms`, `archive_points` (с точками `is_viktor` и `is_chief_ministry`) |
| `archive_module.cpp` | `archive_place`: 40 парных кнопок `door_switch` (`PropId::LiftButton`), маска `doorGuard`, свет фойе, аквариумов и стеллажей, терминалы, картотечные шкафы, столы и ящики; расстановка по комнатам |

## Планировка и координаты

- **Ярусы**: нижний рабочий уровень `z = 3`, верхняя галерея аквариумов `z = 11`, верхние стеллажные ярусы `z = 19, 27`, перекрытие между первым и вторым ярусами `z = 10`.
- **Лифтовые фойе**: 4 узла `(16, 16)`, `(80, 16)`, `(16, 80)`, `(80, 80)` с открытым проёмом фойе `hx ± 3` и примыкающими гермоубежищами (`kRoomTagHermetic`, внутренний объём `x0+1..x1-1, y0+1..y1-1, z 3..5`, дверь 1 клетка).
- **Два аквариума ЭВМ**: западный `(24..54, 8..40)` и восточный `(88..118, 72..104)` двусветные залы со стойками ЭВМ, 1-клеточными входами с четырёх сторон на ярусах `z = 3` и `z = 11` и световым вырезом `openWest` / `openEast` (`x0+3..x1-3`) в перекрытии `z = 10`.
- **Кабинет начальника и тайники**: замурованный кабинет `(60..63, 30..35)` с фальшстеной на `x = 60` (`military_locker` в свободном углу `(62, 34, 3)`), примыкающий открытый деловой зал `(64..73, 30..39)` и два разрушаемых тайника `s1Zone`, `s2Zone` (без `kRoomTagHermetic`, точный внутренний бокс `6x5x4`).

## Двери, свет и сюжетные точки

- `archive_doorways`: 20 проёмов (4 гермоубежища у хабов + 16 входов в два аквариума на ярусах `z = 3` и `z = 11`), все вырезы строго 1-клеточные и совпадают с `Doorway`.
- `ar_place_door_switches`: 40 парных кнопок `PropId::LiftButton` (`door_switch`) с обеих сторон всех 20 переборок на высоте руки (`1.2 м`), с учётом плинтусов фойе `wz = 0` и маской `doorGuard`.
- Свет фойе детерминирован на всех сидах: потолочные лампы на `(hx + 4, hy, 10)` и `(hx - 4, hy + 4, 10)` и маяки на `(hx ± 1, hy, 5)`. Четыре входных `duty_lantern` аквариумов стоят на целой плите перекрытия `z = 10` в `(ox + 2, oy + 16, 10)` и `(ox + 28, oy + 16, 10)` вне световых вырезов.
- `archive_points`: привязаны две именные точки Первого Часа через `SpawnWho::ResidentCond` и `spawn_cond`: `is_viktor` (`viktor_seeker`, западный аквариум ЭВМ `(26, 10, 3)`) и `is_chief_ministry` (`chief_ministry`, открытый зал руководства и читальня `(64, 30, 3)` смежно с кабинетом начальника).

## Швы наружу

- `data/floors.csv`: строка `8,archive,0,...`, дверь `door_steel`, шахта `concrete`.
- `floor_gen.cpp` и `floor_modules.h`: регистрация `archive_*`.
- Материалы: `concrete`, `dirty_concrete`, `painted_concrete`, `slab_tan`, `terrazzo`, `rubber_floor`, `rubber`, `lino`, `tread`, `wood`, `painted_wood`, `wallpaper`, `plaster`, `tin`, `pipe_metal`, `plastic`, `glass`, `asphalt`, `rust`, `rubble`, `rubble_wood`, `water`, `acid`, `door_steel`.
- Свет `data/lights.csv`: `drl_fluorescent`, `duty_lantern`, `sodium_depot_lamp`, `flat_bulb`, `emergency_red_plafon`, `cherenkov_blue`, `quartz_uv_lamp`, `lift_beacon_cyan`, `lift_beacon_red`, `terminal`.

## Как проверять

Перед прогоном удалить `gigahrush2_save/`:

```
build-core-win\giga_headless.exe 8 200 1
build-core-win\giga_headless.exe 8 200 42
build-core-win\giga_headless.exe 8 200 1337
build-win\gigahrush2.exe --floor 8 --seed 42
```

Проверить лог `[archive] door switches: 40 placed, 0 missed`, строки воплощения `is_viktor` и `is_chief_ministry`, ширину всех 16 дверных проёмов аквариумов, работу входных ламп `duty_lantern` на `z = 10` и доступность ящика `military_locker` в кабинете начальника.
