# Лазарет (этаж 12, карантинный корпус и хирургия)

Четырёхъярусный больнично-карантинный комплекс: два вертикальных карантинных атриума по 4 яруса (`kInfTierCount = 4`, 64 изоляционных бокса), хирургическое крыло с тремя операционными, палатные коридоры, 4 лифтовых приёмных холла и 4 гермоукрытия. Кирпич `brick` не используется. Версия генерации `kInfirmaryGenVersion = 15`.

## Файлы

| Файл | Назначение |
|---|---|
| `infirmary.h` | Константы: гравитация `kInfirmaryGravity = NegZ`, земля `kInfirmaryGroundCoord = 3`, версия `kInfirmaryGenVersion = 15`, объявления `infirmary_doorways`, `infirmary_rooms`, `infirmary_points`, `infirmary_apply_rules` |
| `infirmary_gen.cpp` | Четырёхъярусные карантинные атриумы `inf_stamp_quarantine_atriums`, хирургический блок, палаты, 4 гермоукрытия у хабов, разливы `inf_stamp_breach_spills` в `infirmary_apply_rules`, `infirmary_doorways` (68 проёмов), `infirmary_rooms`, `infirmary_points` |
| `infirmary_module.cpp` | `infirmary_place`: 136 парных кнопок `door_switch` (`PropId::LiftButton`), битовые маски `occupied` и `doorGuard`, напольный фолбэк в `inf_place_stand`, свет лифтовых холлов, атриумов, операционных и палат, больничная мебель, автоклавы, каталки и ящики |

## Планировка и координаты

- **Карантинные атриумы**: два колодца на 4 яруса (`ti = 0..3`, уровни пола `z = 3, 11, 19, 27`), по 8 изоляционных боксов на ярус в каждом атриуме (всего 64 бокса).
- **Хирургический блок и палаты**: операционные залы на нижнем ярусе (`z = 3`), наблюдательная галерея (`z = 11`) и палатные ряды.
- **Лифтовые приёмные и гермоукрытия**: 4 узла `(16, 16)`, `(80, 16)`, `(16, 80)`, `(80, 80)` с перекрытием `z = 10` и 4 гермоукрытиями (`kRoomTagHermetic` строго по внутреннему объёму, дверь шириной 1 клетка, ящики у западной стены вне прохода).

## Двери и свет

- `infirmary_doorways`: 68 проёмов (4 двери гермоукрытий у хабов + 64 двери карантинных боксов на всех четырёх ярусах `ti = 0..3`), все вырезы шириной 1 клетка совпадают с `Doorway`.
- `inf_place_door_switches`: 136 парных кнопок `PropId::LiftButton` (`door_switch`) с обеих сторон всех 68 переборок на высоте руки (`1.2 м`), с маской `doorGuard` вокруг проёмов и `occupied` против перекрытий.
- `inf_place_stand`: сначала ставит проп к стене через `inf_stand`, при открытом пространстве переходит на напольный фолбэк по высоте `prop_def(id).sizeZMm` с обёрткой координат `wrap_macro`/`wrap_pos`.
- Входной свет всех четырёх лифтовых холлов детерминирован на всех сидах: прожекторы на потолке `z = 10` и настенные маяки на наружных гранях шахты `z = 5`.

## Швы наружу

- `data/floors.csv`: строка `12,infirmary,0,...`, дверь `door_steel`, шахта `concrete`.
- `floor_gen.cpp` и `floor_modules.h`: регистрация `infirmary_*`.
- Материалы: `concrete`, `painted_concrete`, `dirty_concrete`, `white_ceramic_tile`, `ceramic_tile`, `terrazzo`, `tread`, `glass`, `plaster`, `pipe_metal`, `rust`, `tin`, `rubber_floor`, `rubble`, `alcohol`, `blood`, `rubble_glass`, `toxic_gas`, `door_steel`.
- Свет `data/lights.csv`: `drl_fluorescent`, `welding_floodlight`, `quartz_uv_lamp`, `duty_lantern`, `bunker_cage_lamp`, `emergency_red_plafon`, `lift_beacon_cyan`, `lift_beacon_red`, `flood_lamp`, `terminal`.

## Как проверять

Перед прогоном удалить `gigahrush2_save/`:

```
build-core-win\giga_headless.exe 12 200 1
build-core-win\giga_headless.exe 12 200 42
build-core-win\giga_headless.exe 12 200 1337
build-win\gigahrush2.exe --floor 12 --seed 42
```

Проверить лог `[infirmary] door switches: 136 placed, 0 missed`, свет четырёх приёмных холлов, наполнение мебелью операционных и атриумов, наличие и работу дверей на четвёртом ярусе карантинных боксов (`z = 27`).
