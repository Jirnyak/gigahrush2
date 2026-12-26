# Гидропоника (этаж 9, теплицы и орошение)

Производственный оранжерейный этаж с двухуровневой высотой перекрытий (`roofZ = 10` и `roofZ = 17`), грядками-каналами, ирригационными магистралями, стеклянными перегородками, обходными галереями, 4 лифтовыми хабами и 4 гермоукрытиями. Кирпич `brick` не используется. Версия генерации `kHydroponicsGenVersion = 14`.

## Файлы

| Файл | Назначение |
|---|---|
| `hydroponics.h` | Константы: гравитация `kHydroponicsGravity = NegZ`, земля `kHydroponicsGroundCoord = 3`, версия `kHydroponicsGenVersion = 14`, объявления `hydroponics_doorways`, `hydroponics_rooms`, `hydroponics_points`, `hydroponics_apply_rules` |
| `hydroponics_gen.cpp` | Тепличные залы с переменным потолком (`z = 10` запад, `z = 17` восток), каналы воды и кислоты, лестничные колодцы, 4 гермоукрытия `hp_room_plan`, `hydroponics_doorways` (4 проёма), `hydroponics_rooms`, `hydroponics_points` |
| `hydroponics_module.cpp` | `hydroponics_place`: 8 парных кнопок `door_switch` (`PropId::LiftButton`) на 4 гермодверях, свет лифтовых узлов, теплиц и галерей, стойки, насосное оборудование, мебель и ящики по комнатам с обёрткой тора `wrap_macro`/`wrap_pos` |

## Планировка и координаты

- **Зонирование по высоте**: западная половина (`hx = 16`) имеет перекрытие `roofZ = 10`, восточная (`hx = 80`) перекрытие `roofZ = 17`. Лестничный колодец в `{12, 40}` выходит под `roofZ = 17`.
- **Лифтовые узлы**: 4 шахты `(16, 16)`, `(80, 16)`, `(16, 80)`, `(80, 80)`, прибытие `z = 3`.
- **Гермоукрытия (`kRoomTagHermetic`)**: 4 герметичных поста (`hp_room_plan`), тег задан строго по внутреннему объёму без стен и потолка `z = 7`.

## Двери и свет

- `hydroponics_doorways`: 4 проёма в гермоукрытия (`(9, 16)`, `(73, 16)`, `(9, 80)`, `(73, 80)` на `z = 3..4`), ширина каждого выреза 1 клетка совпадает с `Doorway`.
- `hp_place_door_switches`: ставит ровно 8 парных кнопок `PropId::LiftButton` (`door_switch`) с обеих сторон всех 4 переборок на высоте руки (`1.2 м`) с проверкой свободного воздуха и отметкой в `budget.occupied` (`8 placed, 0 missed`).
- Входной свет во всех четырёх лифтовых узлах детерминирован на всех сидах: светильники `lift_beacon_cyan`, `sodium_depot_lamp` и `drl_fluorescent` привязаны к реальной высоте перекрытия (`z = 10` у `hx = 16` и `z = 17` у `hx = 80`).
- Свет обходных галерей (`hp_place_service_and_secret_s1`): все 15 точек привязаны к целым плитам перекрытий — проблемные точки вынесены из лифтовых шахт `(16, 16)`, `(80, 16)`, `(16, 80)` и лестничного колодца `{12, 40}` на ближайшие целые плиты `(16, 24, 10)`, `(80, 24, 17)`, `(12, 80, 10)` и `(16, 48, 10)`.

## Швы наружу

- `data/floors.csv`: строка `9,hydroponics,0,...`, дверь `door_steel`, шахта `concrete`.
- `floor_gen.cpp` и `floor_modules.h`: регистрация `hydroponics_*`.
- Материалы: `concrete`, `painted_concrete`, `dirty_concrete`, `glass`, `ceramic_tile`, `pipe_metal`, `rust`, `soil`, `water`, `door_steel`.
- Свет `data/lights.csv`: `drl_fluorescent`, `sodium_depot_lamp`, `lift_beacon_cyan`, `duty_lantern`, `bunker_cage_lamp`, `emergency_red_plafon`.

## Как проверять

Перед прогоном удалить `gigahrush2_save/`:

```
build-core-win\giga_headless.exe 9 200 1
build-core-win\giga_headless.exe 9 200 42
build-core-win\giga_headless.exe 9 200 1337
build-win\gigahrush2.exe --floor 9 --seed 42
```

Проверить лог `[hydroponics] door switches: 8 placed, 0 missed`, освещение четырёх лифтовых хабов и всех 15 ламп галерей (`z = 10` и `z = 17`, `overflow 0`), работу кнопок с обеих сторон всех 4 гермодверей и целостность гермоукрытий.

## Живые долги

- Явных блокирующих долгов по дверям, свету, гермозонам и обёртке тора не выявлено.
