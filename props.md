# Пропы — интерактивные объекты этажа

> **Актуализировано по коду (HEAD `799597b5`):** в `data/props.csv` — 20 строк;
> `AngularVelocity`/`Rotation` и `prop_ragdoll_step` мертвы — оба CPU-режима
> падения (`SimpleFall`, `RagdollRoll`) используют единое твердотело ядра
> (`RigidBody` / `ContactForm` / `rigid_body_step`), а `GpuHandoff` уходит в
> осколки `ParticleKind::Shard` + `ParticleKind::Dust` пула `VerletPass`;
> `Charge`/`ChargeArmed` вынесены в отдельный навес L5 (`src/game/charge.h`),
> `serve_prop_verb` — в `src/game/prop_verb.h` (лестница S33); статику и
> динамику рисует единый `PropPass` (`MeshSet::Static` и `MeshSet::Dynamic`
> через `collect_body_instances`, `BodyPass` снесён). П0 построен (2b8abfc7:
> `thing_census`, строка `[вещь]`), П4 — шаг 0; что ещё в плане
> (`items-as-props.md` П1–П4, `bodies.md` И5/1б/2в) — выделено ниже.

> **Status: BUILT (S32: П0 построен, П4 шаг 0 исполнен; П1–П4 и И5/И6 в плане).** Каталог — `data/props.csv` →
> `tools/gen_prop_table.py` → `src/game/prop_table.h/.cpp`; сущности и якоря —
> `src/game/prop_system.h/.cpp`; глагол вещи — `src/game/prop_verb.h`;
> заряд — `src/game/charge.h`; отрисовка — `src/render/prop_pass.h` +
> `src/render/prop_mesh.h` + `src/render/body_instances.h`.
> Tests: `tests/suite_props.inl`, `tests/suite_props_game.inl` ·
> Related: [antourage.md](antourage.md), [destruct.md](destruct.md),
> [ecs.md](ecs.md), [floors.md](floors.md)

Проп — интерактивный, физический или декоративный ОБЪЕКТ: отдельная сущность
ECS с координатами (`Transform`, `SubVoxelAnchor`), которая может двигаться,
реагировать на физику и быть разрушенной, оставаясь при этом прикреплённой к
субвоксельной геометрии мира.

**Проп ≠ антураж.** Трубы, провода и шторы — это не пропы, а запечённый
[антураж](antourage.md): плоские строки меша, ноль сущностей, ноль тика.
Разделение записано кровью: старая система держала `Pipe`/`Grate`/`Railing`
в таблице форм пропов и спавнила сто сущностей на одну длинную трубу.

## Таблица — единственный источник истины

`data/props.csv` (сейчас **20 строк**) задаёт на каждую строку: форму меша,
режим падения, вид интерактива, эмиссию, материал, цвет, массу, габариты,
свет/мерцание, заряд, глаголы и станцию крафта. Кодоген превращает CSV в
`enum class PropId` и плоскую таблицу; `spawn_prop_from_id()` — единственный
способ поставить проп, и он берёт из таблицы всё, кроме процедурного
(позиция, `yaw`, фаза анимации, флаги). (По чертежу `items-as-props.md` П4
смысловые колонки `interact`/`verbs`/`craft_station`/`light_*` планируется
вынести в таблицы навесов, оставив в `props.csv` только описание модели и
физики тела. `explosive_g`/`charge_trigger` П4 НЕ переносит: решение «ВСЁ —
МАТЕРИЯ» (0e62cae9, чертёж §7) — навеса «заряд» нет, `Charge` растворяется в
материалах модели.)

**Масса — колонка `mass_g`, ЦЕЛЫЕ ГРАММЫ** (`uint32`), и это та же колонка с
тем же именем и той же единицей, что в `data/mobs.csv` и `data/items.csv`
([items.md]). Ноль запрещён — безмассовый проп молча выпадает из `E = m·v²/2`.
Колонка `reach_mm` снесена 2026-11-07: досягаемость выводится из роста
смотрящего (`body_reach@src/game/embody.h`).

Вид интерактива — строка данных: `data/interactables.csv` → `InteractKind`
(`interact_table.h`). Новый интерактив = строка CSV, а не правка enum в C++.

Рождение вещи — ОДНА дверь (`spawn_prop_from_id`), а путей к ней два, и оба
принадлежат этажу:

1. **ПОЛОСА ВЕСОВ строки этажа** — удобство для редкой россыпи по всему тору:
   `seed_wall_interactables` (панели на стенах), `seed_floor_standing_devices`
   (станции на полу спиной к стене), `seed_ceiling_lights` (плафоны по решётке
   из досягаемости эталонной лампы). ЧТО и С КАКОЙ плотностью — колонки
   `FloorSpec::wallDevices`/`floorDevices`/`ceilingLights` ([floor_spec.h]);
   сами сеялки агностичны и по видам этажей не ветвятся.
2. **РАССТАНОВЩИК МОДУЛЯ** — `floor_place_content` ([floor_gen.h], строка
   `kContentPlacers`): хук после объявления комнат, видит `FloorRooms` и
   ставит вещи ПО СВОИМ КООРДИНАТАМ, сколько и где решит сам модуль.

Оба пути зовут одни и те же три глагола постановки ([prop_system.h]):
`place_prop_on_wall` (панель заподлицо), `place_prop_standing` (вещь на полу
спиной к стене), `place_prop_hanging` (подвес под опорой). Глагол называет
ОПОРУ — клетку и её грань, — а отказ отдаёт ЗНАЧЕНИЕМ (`entt::null`), когда
грань не экспонирована: мебель, висящая в воздухе, невыразима.

### Мебель — строки МОДУЛЯ, соответствие по ГЛАГОЛУ

Общего мебельного сидера «вид комнаты → проп» НЕТ и не будет: вида комнаты не
существует (CANON S12.2), есть вектор глаголов. Мебель ставит модуль
(`kKhrushiFurniture` в `khrushi_module.cpp`, `kPadicFurniture` в
`padic_module.cpp`) — список пропов, а место каждому ищет `prop_fits_room`:
вещь годится комнате, когда та ОБЪЯВИЛА глагол вещи не слабее самой вещи
(`FloorRooms::room_declared` из `RoomFeature::declaredArchetype` в `room.h`,
против колонки `verbs` строки `props.csv` в `kPropVerbs`). Порог выведен из
данных, не назначен: койка даёт `sleep 17`, спальня объявила 30 — койка её; зал
объявил `sleep 10` (диван вполсилы) — койки в зале нет, он этим глаголом не
живёт. Клетку под вещь отдаёт `room_stand_spots` (воздух + опора + стена,
порядок хешем, принадлежность проверяется через `room_at`).

Для интеракции человека (клавиша F, S27.1) табличный выбор глагола пропа
вынесен по лестнице S33 в отдельный модуль `src/game/prop_verb.h`
(`serve_prop_verb(PropId)` — аргмакс `kPropVerbs` среди глаголов со строкой
деяния в `kVerbAction`).

Мебель тут не декорация, а **то, что делает решение ИИ видимым**: глагольный
вектор пропа входит в предложение комнаты (S12.4), то есть именно он притягивает
к себе выбор цели.

Замеры 2026-11-08 (прибытие на этаж, не кадр): падиковский этаж 0 — **15 708
вещей из 15 708 заказанных** в 14 742 зонах, 108 мс; этаж хрущей — **4560 из
5700** в 5700 зонах, 8 мс, ни одной зоны без места. Недобор у хрущей честный и
виден в приборе: кухня заказывает две вещи, а одноклеточная кухня отдаёт одно
место.

## Три режима падения (`PropFallMode`)

| Режим | Кто | Что происходит при отрыве (`detach_single_prop`) |
|---|---|---|
| `SimpleFall` | тяжёлое: терминалы, щитки, мебель | Снимает `SubVoxelAnchor`, переводит `StaticPropTag` → `DynamicBodyTag`, крепит `RigidBody` + `ContactForm` (`rigid_attach_box`) и `SelfIntegrating`; падает и поворачивается в `rigid_body_step` |
| `RagdollRoll` | гранаты, бочки (`grenade`, `fuel_barrel`) | То же, но при примерно равногабаритном силуэте (`hMax <= hMin * 1.25`) крепит сферу (`rigid_attach_sphere`, без `ContactForm`), а при вытянутом — бокс (`rigid_attach_box`); кувырок выводится из рычага крепления `arm × impulse / rg²` |
| `GpuHandoff` | лампы и лампочки (`bare_bulb`, `flood_lamp`, `padic_stair_bulb`, `street_lamp`) | Сущность уничтожается сразу (снимая `supply_prop_at`), а в `ParticleBurstQueue` уходят 5 ориентированных черепков `ParticleKind::Shard` и 3 пыли `ParticleKind::Dust` с `matId` пропа в пул `VerletPass` |

Оба CPU-режима интегрируются единым твердотелом `rigid_body_step` (`src/sim/rigid.h/.cpp`);
`AngularVelocity`, `Rotation` и `prop_ragdoll_step` удалены. Сорванный или
брошенный проп можно подобрать и бросить через `CarriedBy` (`carry_nearest_body`
/ `drop_carried`).

## Разрушение — якорь решает

У статичного пропа есть `SubVoxelAnchor` (макро-ячейка + субвоксель + грань
опоры, `[world/anchor.h]`). После любой мутации геометрии — carve ([destruct.md])
или уехавшая дверь — вызывающий прогоняет `anchor_validate_step(reg, world,
layer, bus, dirtyCells, bursts, seed)`: через персистентные `AnchorBins`
проверяются пропы задетых клеток слоя, чья опора не держит нагрузку
(`anchor_alive`), отрываются согласно своему режиму (только отрыв: заряд
`ChargeArmed` потеря опоры не взводит — его взводит попадание снаряда,
`check_projectile_prop_hits` / `projectile_step`, и бросок `spawn_grenade`),
публикуется `PropDetached`, а ненулевой возврат поднимает перепаковку
статического набора `PropPass`.

Ровно тот же долг у запечённого убранства — `antourage_carve_step()`
([antourage.md]).

## Отрисовка и что в плане

`PropPass` (`src/render/prop_pass.h`) — единая пассивная шкура над одним
разделяемым буфером инстансов (`PropInstance` **64 Б** с кватернионом `rot`)
и двумя наборами (`MeshSet`):

- **Статический набор (`MeshSet::Static`):** собирается при постройке/ребилде
  (`collect_static_prop_mesh_instances` над `<Transform, PropMesh, StaticPropTag>`
  + антураж `AntourageInstance`), корневой кап `kRootPropInstances = 2^17 = 131072`,
  рисуется indirect-вызовами с GPU-куллингом (`GpuCullPass` / `cull.comp`) через
  `prop.vert` + `prop.frag`.
- **Динамический набор (`MeshSet::Dynamic`):** тела и сорванные пропы
  (`DynamicBodyTag`), пересобирается каждый кадр сборщиком
  `collect_body_instances` (`src/render/body_instances.h`), корневой кап
  `kMaxBodies = 2^17 = 131072` (`BodyPass` и `shaders/body.vert` снесены
  2026-11-30), рисуется через `prop.vert` + `prop.frag` — одна фрагментная стадия
  со статикой с шага 2в (2026-12-01, `cube.frag` снесён).

Ограничение на HEAD: `PropMesh` (и `PropMeshInstance`) по-прежнему хранит один
скаляр `yaw` (`prop_wall_yaw`), а `collect_body_instances` ещё не получает номер
меча из строки пропа (оторванная бочка/граната рисуется боксом/сферой физики).
Каталог `PropShape` содержит 5 процедурных форм (`Box`, `CylinderX`, `CylinderY`,
`CylinderZ`, `Sphere`, `gen_prop_table.py` допускает первые 4); офлайн-ассеты
`.glb` и PS1-атласы уже лежат в `assets/models/` (`looks.csv`,
`faces/face_stamps.csv`, `src/build_models.py`), но рантайм-загрузчик ещё в
плане.

**Чётко: что уже в коде vs что в плане:**
- **В коде (HEAD `799597b5`):** `PropPass` со статическим/динамическим наборами и
  64 B `PropInstance` (`bodies.md` шаги 1а, 2а, 2б), единая физика отрыва на
  `RigidBody`, `Charge` в `charge.h`, `serve_prop_verb` в `prop_verb.h`.
- **В плане (`markoaudit/plans/bodies.md` и `markoaudit/plans/items-as-props.md`):**
  - `bodies.md` **шаг 2в**: единый ACES-тонмап/шейдер для статики и динамики;
  - `bodies.md` **шаг 3 (И5)** и **И6**: загрузка `.glb`/UV/атласов/штампов,
    плечи `0.20`, оружие в руке + вид от первого лица;
  - `bodies.md` **шаг 1б**: полный кватернион в `PropMesh`/`AntourageInstance`;
  - `items-as-props.md` **П1–П4** (**П0** — прибор числа пикапов и вещей в руках —
    ПОСТРОЕН 2b8abfc7, `thing_census`, строка `[вещь]`): **П4** (очистка `props.csv`
    до модели, перенос смысла и света в таблицы навесов; шаг 0 — сеялки в
    `floor_dress` — исполнен; заряд П4 не переносит — «ВСЁ — МАТЕРИЯ», 0e62cae9), **П1** (выроненный предмет = проп своей строки вместо 0.32 м
    золотого куба, мост меша в `Renderable`), **П2/П2б/П2в** (вещь в гнезде
    `grasp` в `BodyParts`, видимые руки камеры, выпадение при смерти), **П3**
    (надетая одежда по решению владельца).

## Заряды: пропы, которые взрываются

Одна система, перенесённая по лестнице S33 в отдельный навес L5
**[src/game/charge.h](src/game/charge.h)** (срез 5 лестницы, до 2026-12-01
жила в `combat.h`):

* `explosive_g` — масса ВВ в граммах, единственная правда о силе. Урон и радиус
  выводятся (`charge_dmg` ∝ m, `charge_radius_m` ∝ √m; калибровка Ф-1: 60 г =
  90 урона / 5.0 м).
* `charge_trigger` — как срабатывает: `none` (взводится извне — фитиль гранаты
  взводит бросающий, `spawn_grenade`) или `damage` (выстрел в `check_projectile_prop_hits`
  взводит `ChargeArmed` вместо детача — `fuel_barrel`, с атрибуцией килла стрелявшему).
* Фитиль — `fuse_s` в `weapons_ranged.csv`, оружейная строка называет проп
  (`thrownPropId`; в плане П1 переезжает в общую колонку `prop` в `items.csv`).

Механика: `Charge` + `ChargeArmed` (абсолютный сим-тик `atTick` + `source`) →
`charge_step` → `detonate()` (`combat.h`: `los_clear`-гейт, линейный спад,
carve-предложение, шум, частицы).

## Известные границы (честно)

* **Каталог тонкий** — 20 строк в `data/props.csv`.
* **Заряды транзиентны в сейве** — взведённая граната в полёте сейв не переживает.
* **Impact-триггер (нажимной/чувствительный заряд) не построен.**
* **Цепная детонация** (бочка рвёт соседнюю бочку) пока не подключена.
* **Потолок габарита** — `mass_g` это `uint32` (до ~4294 т), а `sizeXMm`/`sizeYMm`/`sizeZMm`
  остались `uint16` (до 65.5 м).
* **`PropDetached` без игровых подписчиков** (звук падения, реакция NPC на
  разбитое не заведены; в `main.cpp` используется лишь флаг ребилда статики при
  выстреле).
* **Деяние нужды не выбирает ВЕЩЬ** (CANON S24.7): место утоления — комната,
  вещь на прицеле F даёт лишь глагол через `serve_prop_verb` (`prop_verb.h`).
* **Модели в игре ещё процедурные**: `.glb`-ассеты `assets/models/` не подключены
  к рантайму до `bodies.md` И5 / `items-as-props.md` П1–П2.

## Связи

Расставляются генератором этажа ([floors.md](floors.md)), симулируются
[physics.md](physics.md), хранятся как сущности [ecs.md](ecs.md), реагируют на
[destruct.md](destruct.md), рисуются [render.md](render.md).
