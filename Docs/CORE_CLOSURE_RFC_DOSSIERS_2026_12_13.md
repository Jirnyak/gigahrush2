> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# Core-Closure Mathematical & Empirical RFC Dossiers (`2026-12-13`)

> **Статус документа:** доказательное досье-предложение для хозяина ядра и Линий А/Б/В строго по `AGENTS.md` §5 («план по ядру — довод, а не очередь»; 0 правок в `core`, 0 выдуманных символов, 100% привязка к текущему дереву `HEAD` и реальным приборам/солверам).  
> **Единственный трекер статусов ядра:** [`markoaudit/plans/core-closure.md`](../markoaudit/plans/core-closure.md) §1 и [`NEXT_SESSION.md`](../NEXT_SESSION.md).

---

## RFC-1 — `Coop Phase 0`: Полная граф-матрица де-синглтонизации `CameraTag` и допущений «1 игрок на этаж»

### 1.1. Проверка закона базиса: что уже закрывают `Р1 (М1–М6)` и `Р17`

Сверка с [`markoaudit/plans/core-closure.md:45-85,1508-1580`](../markoaudit/plans/core-closure.md) показывает, что **значительная часть старого синглтона камеры уже вырезана Линией В в шагах `Р17.1–Р17.4`**:
- `Р17.1` ✓ — глаз стрелка и броска берётся через `body_eye` у всех тел (`CameraTag::eyeOffset` больше не читается боем).
- `Р17.2` ✓ — решатель (`decider_of`), чувства (`perceive.cpp`), взгляд (`look_step.h`), отчёт нужд (`needs_step.cpp`), причина смерти (`combat.cpp:184`) и консоль переведены с `CameraTag` на `Controller`.
- `Р17.3` ✓ — `yaw`/`pitch` перенесены в `Controller`; `CameraTag` сжат до `{fovY, eyeOffset}` (`src/ecs/components.h:70-73`), симуляция его не читает и не пишет (кроме `take_camera`).
- `Р17.4` ✓ — `input_steer_step@src/game/input_steer.cpp` пишет `Steer` для **всех** `Controller`, `guide_step` стал единым писателем скорости.
- **В очереди Линии В (`Р17.5`, `Р17.6`, `Р17.6а-0`, `Р17.6а` + `М1/М6`):** вынос камеры в отдельную сущность оболочки/рендера с якорем `S20.3`, снятие `Controller.fly`, перевод `player_throw_step` в действие `М3`, перевод `presence_set_centers` на тела с мозгом «ввод», снятие `view<CameraTag>` «первый найденный».

**Остаточный разрыв (то, что `Р17` и `М1` НЕ закрывают сами по себе для `Coop Phase 0`):**
1. Индексация пультов ввода (`ActorSlot`: какой клиент/устройство владеет каким `Controller`, вместо `for (auto ent : reg.view<Controller>()) break;`).
2. Исключение тела **только локального наблюдателя** в `src/render/body_instances.cpp:53` (сейчас `entt::exclude<CameraTag, StaticPropTag>` — в коопе на 2+ камеры это скроет тела всех удалённых игроков!).
3. Мульти-активные слои `LevelStack` и перенос поавторного состояния (`CraftingState`, `BarterOffer`, `Conversation`, `SamosborState`, `activeLayer`) из скалярных локальных переменных `src/app/main.cpp` в по-акторные/по-слоевые носители.

### 1.2. Полная перепись `CameraTag` на текущем `HEAD` (`13` вхождений в `5` файлах)

Снято прямым сканом `src/` и сверено графом `codebase-memory` (`project: "C-gigahrush2"`):

| # | `[файл:строка]` | Конструкция в `HEAD` | Класс доступа | Влияние на Coop / Миграция |
|---|---|---|---|---|
| 1 | `src/ecs/components.h:70` | `struct CameraTag { float fovY; vec3 eyeOffset; };` | Data/ECS | Переезд в сущность камеры оболочки/рендера (`Р17.6а`) + поле `Entity anchor` / `ActorSlot` |
| 2 | `src/ecs/components.h:219` | `GIGA_ROW(giga::CameraTag);` | Data/ECS | Обновить/снять вместе с переездом компонента (`Р17.6а`) |
| 3 | `src/sim/camera.cpp:35` | `camera_eye_of(const Transform&, const CameraTag&, const GravityFrame&)` | Read-Only View | Чистая функция геометрии глаза; переносится вверх с `sim/camera` (`Р17.6а`) |
| 4 | `src/sim/camera.cpp:95,98` | `auto view = reg.view<Transform, CameraTag>(); ... break; // first camera wins` (`compute_camera_with`, L103) | Read-Only View (**Singleton!**) | Принимать явный `Entity cameraEntity` выбранной оболочкой камеры вместо `view` + `break` |
| 5 | `src/sim/camera.cpp:113,116` | `auto view = reg.view<Transform, CameraTag>(); ... break;` (`compute_stereo_with`, L130) | Read-Only View (**Singleton!**) | Принимать явный `Entity cameraEntity` вместо `view` + `break` |
| 6 | `src/sim/camera.cpp:183,187` | `auto view = reg.view<const Transform, const CameraTag>();` (`camera_eyes`) | Read-Only View | Уже мульти-камерный цикл (`cap`), но семантически центры присутствия должны идти от тел с `Controller`/мозгом «ввод» (`Р17.6а`) |
| 7 | `src/game/embody_player.cpp:21,23` | `CameraTag cam; ... reg.emplace_or_replace<CameraTag>(e, cam);` (`take_camera`) | **World/ECS Write** | Развести навес мозга «ввод» (`Controller` + `ActorSlot`) и навес локальной камеры (`Р17.6а`); входящие вызовы по графу `codebase-memory`: `main` → `FloorStreamer::{embody_crowd, ensure_loaded, prebuild_finish}`, `settle::embody_settled` |
| 8 | `src/render/body_instances.cpp:53` | `reg.view<const Transform, const AABB, const Renderable>(entt::exclude<CameraTag, StaticPropTag>)` | Read-Only Render (**Coop Bug!**) | Передавать `Entity hideEntity` (тело локальной камеры, `entt::null` для свободной/3rd-person камеры) вместо `entt::exclude<CameraTag>` |
| 9 | `src/app/main.cpp:7651` | `if (reg.valid(player)) reg.remove<CameraTag>(player);` | UI/Shell Write | Отцепление локальной сущности камеры от погибшего тела без привязки к синглтону `player` |

### 1.3. Полная перепись допущений «1 игрок / 1 контроллер / 1 активный этаж» в `src/`

| Категория | `[файл:строка]` | Факт в коде `HEAD` | Класс | Что нужно для `Coop Phase 0` |
|---|---|---|---|---|
| **Singleton `Controller` (`break` на первом)** | `src/input/input.cpp:295` | `auto view = reg.view<Controller>(); for (auto ent : view) { avatar = ent; break; }` | Shell Input Write | Передать `ActorSlot slot` (или явный `Entity avatar`) в `InputState::apply` |
| **Singleton `Controller` (`break` на первом)** | `src/game/combat.cpp:1524-1528` | `player_throw_step`: `for (auto e : reg.view<const Controller, const Transform>()) { ... thrower = e; break; }` | **World State Write** | Закрывается в `Р17.6` / `М3` (бросок — заявка действия любого тела) |
| **Multi-`Controller` (уже циклы, готовы к N)** | `src/game/input_steer.cpp:16`, `src/game/look_step.h:82`, `src/sim/controller.cpp:12` | Перебирают все сущности с `Controller` | Sim Read/Write | Готовы к N игрокам; проверить фильтрацию по `layer` и снятие `controller_step` (`Р17.5`) |
| **`Controller` как маркер человека в симе** | `src/game/ai.h:83`, `src/game/combat.cpp:184,249`, `src/game/door_crowd.cpp:21`, `src/game/needs_step.cpp:28`, `src/game/perceive.cpp:125`, `src/game/serve_step.cpp:69`, `src/game/sight_probe.h:228`, `src/game/steer_probe.h:98` | Проверяют `all_of<Controller>(e)` / `try_get<Controller>(e)` | Sim Read/Write | Мульти-игрок поддерживается (проверка по сущности `e`, не синглтон), но после `М1` ветки должны опираться на номер/свойства мозга |
| **Флаг `NpcPlayer` в пуле (`11` мест)** | `src/game/npc_pool.h:93,121,133-136`, `src/game/npc_pool.cpp:183,464`, `src/game/embody.cpp:141`, `src/game/embody_player.cpp:27`, `src/game/growth.cpp:30`, `src/app/main.cpp:2314` | Битовый флаг `NpcPlayer = 1<<3` (в `growth.cpp:30` запрещает авто-трату очков перков; в `main.cpp:2314` ищет единственного живого игрока на загрузке) | Pool State Write | Флаг уже по-записный (может стоять на `K` телах), но в `main.cpp:2314` нужен список `ActorSlot[kMaxPlayers]` вместо `break` на первом `is_player(i)` |
| **Волна самосбора вокруг одной камеры** | `src/game/mob_spawn.cpp:557`, `src/app/main.cpp:4191` | `samosbor_fog_tick` принимает скалярную точку `playerPos` | World State Write | Передавать `std::span<const vec3> centers` (все тела с мозгом «ввод» на слое) |
| **Центры присутствия** | `src/app/main.cpp:3628-3629`, `src/sim/presence.cpp:53` | `camera_eyes(...)` → `presence_set_centers(eyes, nEyes)` | Sim Budget Read | Интерфейс уже поддерживает массив `kMaxPresenceCenters`; заменить источник с `CameraTag` на тела с `Controller` (`Р17.6а`) |
| **Монолитные синглтоны оболочки** | `src/app/main.cpp` (`9,997` строк): `player` (`377` строк), `activeLayer` (`237` строк), `console.cpp` (`ctx.player` — `10` мест с `Controller`) | Скалярные `Entity player`, `LayerId activeLayer`, 1 `CraftingState`, 1 `SamosborState`, 1 UI-контекст | UI/HUD & Shell Write | Выделение `LocalViewer` (оболочка/HUD) отдельно от `PlayerSlot[kMaxPlayers]` (сервер/сим); симуляция по множеству `activeLayers` |

### 1.4. Пошаговый безопасный план перехода на `ActorSlot` (строго после `СТ6` и `М1`)

1. **Предусловие (очередь Линии В):** закрыть `СТ6`, `Р17.6а-0` (универсальная поза корня в пуле), `Р17.6а` (камера = отдельная сущность оболочки), `М1` (мозг «ввод» в `brains.csv`).
2. **Шаг C0.1 (`ActorSlot` POD + `InputState`):** добавить `std::uint8_t slot = 0;` в `Controller` (или компонент `ActorSlot { std::uint8_t slot; }`, `GIGA_ROW`). `InputState::apply(reg, dt)` сохраняет дефолтный `slot = 0`, добавляется перегрузка `apply_slot(reg, slot, dt)`.
3. **Шаг C0.2 (Рендер без ослепления удалённых тел):** заменить `entt::exclude<CameraTag, StaticPropTag>` в `src/render/body_instances.cpp:53` на `entt::exclude<StaticPropTag>` + параметр `Entity skipEntity` (локальное тело вида).
4. **Шаг C0.3 (Убрать последний `break` в симе):** `player_throw_step@src/game/combat.cpp:1524` сносится в `М3` (заявка действия); `samosbor_fog_tick@src/game/mob_spawn.cpp:557` принимает `std::span<const vec3> centers`.
5. **Шаг C0.4 (Стенд `М6` на два места):** headless-тест в `game_test` — два `Controller` (`slot = 0`, `slot = 1`) на одном слое с раздельными `PlayerCommand`, раздельным `Steer`/`Look`/`HandTrigger` и проверкой, что смерть/выход `slot = 0` не снимает ввод и не сбрасывает камеру `slot = 1`.
6. **Шаг C0.5 (Мульти-слоевой `LevelStack` в оболочке):** перевести `activeLayer` в `main.cpp` на `LocalViewer::layer` (рендер/аудио) + `std::span<const LayerId>` активных слоёв симуляции (по 1 слою на каждого воплощённого игрока).

---

## RFC-2 — Математический контракт переноса `SubVoxelAnchor` и стоячих тел при движении массивов материи (`Core Closure §Р2`)

### 2.1. Точная опора на живой код `HEAD`

- **Тороидальная решётка субвокселей:** `kMacroDim = 128`, `kSubDim = 8`, `kCellSize = 2.0f м`, `kVoxelSize = 0.25f м`, `kWorldExtent = 256.0f м` (`src/world/types.h:10-22`), `kSubGridDim = 1024`, `kSubGridMask = 1023` (`src/world/destruct.h:16-17`), `wrap_macro` / `wrap_delta3` / `wrap_pos` (`src/core/wrap.h:8-58`).
- **Якорь субвокселя:** `SubVoxelAnchor { int cx, cy, cz; uint8 subX, subY, subZ; uint8 face; }` (`src/world/anchor.h:19-25`), проба опоры `anchor_alive(const World&, const SubVoxelAnchor&)` проверяет окно `2×2` субвокселей `(u0..u0+1, v0..v0+1)` вдоль оси `face` на наличие любого атома с `material_bears_load(mt)` (`src/world/anchor.h:45-85`).
- **Валидация якорей и пинов:** `anchor_validate_step` (`src/game/prop_system.cpp:362-452`) обходит `AnchorBins` по `dirtyCells`, срывает пропы и рвёт `JointLink` с `SubVoxelAnchor` при `!anchor_alive(...)`. `prop_pins_sync` (`src/game/prop_system.cpp:542-600`) держит `PropPin` (`pos, q, half, layer`) в `MacroGrid::pin_add/pin_remove`.
- **Писатель геометрии:** `GeomWriter::Samosbor` (`src/game/geom_writer.h:30,69`) даёт долг `kDebtMirror | kDebtMedium | kDebtRebake | kDebtDiffusion | kDebtEmitters | kDebtAnchors | kDebtAntourage | kDebtBodies` (`geom_debt`, L74-85).
- **Текущий частный перенос (лифт):** `cabin_depart` / `cabin_arrive` (`src/game/elevator.cpp:144-309`) переносят динамические тела, `CarriedBy`, `BodySegment`, `BodyParts`, кватернионы `RigidBody::q` и `PropMesh::q` через `cabin_frame_rotation(fromFrame, dstFrame)`, но **игнорируют** `StaticPropTag` (`L161-163`: `anchored(e)` пропускаются!) и не переносят материю.

### 2.2. Формализация дискретного переноса на торе $\mathbb{T}_{1024}^3$

Определим глобальную целочисленную координату субвокселя $g = (g_x, g_y, g_z) \in \mathbb{T}_{1024}^3 = (\mathbb{Z}/1024\mathbb{Z})^3$ с биекцией:
$$g_\alpha = (\mathrm{wrap\_macro}(c_\alpha) \ll 3) + s_\alpha, \qquad c_\alpha = (g_\alpha \ \& \ 1023) \gg 3, \quad s_\alpha = g_\alpha \ \& \ 7.$$
Любой шаг переноса связного или заданного множества атомов $S \subset \mathbb{T}_{1024}^3$ (поезд, лифтовая кабина, змея перекрытий, аномалия `GeomWriter::Samosbor`) задаётся **жёстким решёточным движением** $\mathcal{M} = (g_0,\; R,\; \Delta g)$:
- опорный центр $g_0 \in \mathbb{Z}^3$ (целый субвоксель, шаг $h = \text{kVoxelSize} = 0.25\text{ м}$);
- дискретный поворот $R \in O_h \subset SO(3)$ ($|O_h| = 24$, перестановки осей со знаками, $\det R = +1$, кватернион $q_R \in \mathbb{H}_1$) — гарантирует точное отображение $1:1$ без субвоксельного ресэмплинга и алиасинга;
- целочисленный сдвиг $\Delta g \in \mathbb{Z}^3$.

Отображение атома и непрерывной точки $\mathbf{p} \in [0, 256)^3$:
$$T_{\text{sub}}(g) = \bigl(g_0 + R(g - g_0) + \Delta g\bigr) \bmod 1024,$$
$$T_{\text{pos}}(\mathbf{p}) = \mathrm{wrap\_pos}\Bigl(\mathbf{p}_0 + R \cdot \mathrm{wrap\_delta3}(\mathbf{p}_0, \mathbf{p}, 256) + h \cdot \Delta g,\; 256\Bigr), \quad \mathbf{p}_0 = h \cdot (g_0 + \tfrac{1}{2}\mathbf{1}).$$

### 2.3. Пять жёстких инвариантов переноса (`I1–I5`)

1. **Инвариант `I1` (Атомарная двухфазная консервация материи и уважение щита `kMaskShield`):**
   - **Предпроверка щита:** перед записью проверяется каждое целевое $g' = T_{\text{sub}}(g)$ на отсутствие бита `kMaskShield` (гермозоны лифтовых шахт на `16/80`, `core-closure.md:177`). Столкновение с щитом — либо отказ шага (поезд упёрся в закрытую переборку), либо клиппинг конкретного атома с явным счётчиком `skippedShield` (как в `MatterWriteResult@world/destruct.h:106-114`).
   - **Двухфазный буфер (защита от самозатирания при $S \cap S' \neq \emptyset$):**
     * Фаза A (Snapshot): скопировать пары `(g, mat(g))` всех занятых атомов $g \in S$ в предвыделенный scratch-буфер (0 аллокаций в 125 Гц тике!).
     * Фаза B (Clear & Write): стереть $g \in S \setminus S'$ (с пересчётом `settle_sub_page` в `world/destruct.h:88`), записать все не-щитовые $g' \in S'$ с исходным `CellType` через `sub_material` при неоднородной клетке.
     * Собрать объединённый набор грязных макро-клеток $D = \{\mathrm{cell}(g) : g \in S\} \cup \{\mathrm{cell}(g') : g' \in S'\}$ и сдать один раз в `GeomWriter::Samosbor` (все производные долги `kDebtMirror..kDebtBodies` гасятся стандартной дверью).

2. **Инвариант `I2` (Ковариантный перенос `SubVoxelAnchor` ДО `anchor_validate_step`):**
   - **Критическая ловушка порядка вызовов:** если вызвать `anchor_validate_step(reg, world, layer, bus, D)` (`prop_system.cpp:362`) до переноса якорей, то все пропы на освободившихся клетках $S \setminus S'$ немедленно получат `anchor_alive == false` и сорвутся на первом же тике!
   - **Правило переноса:** внутри `matter_transfer_step` (ДО сдачи $D$ в `anchor_validate_step`) обходятся только клетки из `AnchorBins` в множестве $\{\mathrm{cell}(g) : g \in S\}$:
     * Для каждого `SubVoxelAnchor a` с $g(a) \in S$:
       1. $g'(a) = T_{\text{sub}}(g(a))$ → обновляются `(a.cx, a.cy, a.cz)` и `(a.subX, a.subY, a.subZ)` через `wrap_macro(g' >> 3)` и `g' & 7`.
       2. Грань опоры: $\hat{n}' = R \cdot \hat{n}(a.\text{face})$, `a.face = anchor_face_pack(axis', dir')` (для чистого переноса $R = I$: `a.face` инвариантен).
       3. Позиция и поворот: `tr.pos = T_pos(tr.pos)`, `pm.q = quat_normalize(quat_mul(qR, pm.q))`.
       4. Когерентность пинов и пространственного индекса: при наличии `PropPin` снять старый `PropPin` (`reg.remove<PropPin>(e)` ставит его в `PinQueue::unstamp`, `prop_system.cpp:468`), затем перештамповать на новой позе через `prop_pins_sync` (`prop_system.cpp:542`); пометить `AnchorBins::dirty = true`.

3. **Инвариант `I3` (Граничный случай дробления маски `SubMask` и отрыва якоря):**
   - `anchor_alive` (`world/anchor.h:61-77`) проверяет окно $2\times 2$ по касательным $(u_0..u_0+1, v_0..v_0+1)$ и глубину $s \in [0..7]$ вдоль `dir`.
   - Если движущаяся область $S$ разрезает макро-клетку пополам (часть атомов едет, часть остаётся статичной):
     * Найти ближайший к поверхности (минимальный $i$ в порядке `s = dir > 0 ? 7 - i : i`) занятый несущий атом $g_{\text{surf}}$ в окне $2\times 2$ опоры `a`.
     * Если $g_{\text{surf}} \in S$ → якорь принадлежит движущейся части и переносится по `I2`.
     * Если $g_{\text{surf}} \notin S$ → якорь остаётся на статичной части.
   - Если в целевой точке $g'(a)$ перенесённый атом был отброшен щитом (или раздавлен внешней разрушкой в том же тике), следующий за переносом штатный вызов `anchor_validate_step(..., D)` видит `!anchor_alive(world, a)` и честно срывает проп (`detach_single_prop`) с нормальным импульсом $\hat{n}'$, **сохраняя массу (`Mass`/`RigidBody::mass`) и актуальный кватернион `PropMesh::q`**!

4. **Инвариант `I4` (Стоячие/сидячие тела, swept-AABB и сведение `cabin_depart`/`cabin_arrive`):**
   - Тело `e` (`Transform`, `AABB`, `GravityAffected` или `RigidBody`) считается стоящим на $S$, если в слое 1 субвоксель ниже подошвы (по `-up` его `GravityFrame`) хотя бы один опорный атом контакта принадлежит $S$, либо его `Pose/Seat` привязан к пропу с перенесённым якорем.
   - Сдвиг тела $\Delta\mathbf{p} = \mathrm{wrap\_delta3}(\mathbf{p}, T_{\text{pos}}(\mathbf{p}), 256)$ исполняется **через swept-AABB** против статического остатка $W \setminus S'$:
     * При свободном пути тело сдвигается точно на $T_{\text{pos}}(\mathbf{p})$ без дрейфа и микро-провалов в пол (поезд везёт жильца на скорости $\Delta g \cdot h / \Delta t$).
     * При клине о статическую стену (например, голова упёрлась в притолоку тоннеля) тело сдвигается до контакта и получает импульс отталкивания/сброса, без проталкивания внутрь твёрдой стены.
     * При $R \neq I$ (смена ориентации / гравитационного фрейма): поворачиваются `Look::dir`, `RigidBody::q`, `BodyParts::part[k].{pos,q}` и оси `AABB::half` ровно по формуле `src/game/elevator.cpp:265-286` — это сводит `cabin_depart`/`cabin_arrive` к частному случаю общего закона переноса (`fromLayer != dstLayer`).

5. **Инвариант `I5` (`JointLink` и провода/подвесы):**
   - `JointLink` с `SubVoxelAnchor` (`prop_system.cpp:419-449`) переносит точку крепления по `I2`, если $g(a) \in S$, и будит `rigid_wake_body(jl.a)` / `rigid_wake_body(jl.b)`. Если второй конец связи остался на статичной геометрии и расстояние `wrap_dist` превысило предел растяжения (или сменился слой, как в `elevator.cpp:178-193`), связь рвётся без висячих ссылок.

---

## RFC-3 — Формальный графовый/симплекс-аудит экономики `econ_sim` на живых `data/*.csv`

**Исходный набор данных (`HEAD`):** `471` предмет (`data/items.csv`), `77` источников знаний (`data/craft_recipes.csv`), `8` осей банка (`data/craft_axes.csv`), `19` контейнеров (`data/containers.csv`), `55` профилей лута (`data/loot_profiles.csv`), `24` интерактора (`data/interactables.csv`), `44` ствола (`data/weapons_ranged.csv`), `68` мобов (`data/mobs.csv`).  
**Методика:** 100% воспроизведение целочисленной арифметики `src/game/craft.cpp:27-67,167-183,314-331`, `src/game/barter.cpp:27-36`, `src/game/vendor.h:17-23`, `src/game/economy.cpp:10-42`, `src/game/loot_roll.cpp:13-37` + **двойственный сертификат и SciPy HiGHS Simplex LP** над $942$ переменными $(d_0..d_{470}, c_0..c_{470})$ и $8$ ограничениями по осям.

### 3.1. Теорема 1 — Отсутствие арбитража по математическому ожиданию (ДОКАЗАНО)

- **Прямой крафт (`value_rub > Σ craft_cost_i · axis_price_i`):** **`0 / 471`** предметов.
- **Двойственный сертификат (теневые цены $\pi_a = \text{price\_rub}_a$ из `craft_axes.csv`, цена предмета $v_i = \text{value\_rub}_i$):** **`0` нарушений** по всем 471 предметам:
  - $\max_i \frac{\text{sell}(i)}{\text{buy}(i)} = 1.000000$ (`ruble`, `par_pct = 100`; среди товаров с `par_pct = 0` потолок $0.92 / 1.15 = 0.800000$);
  - $\max_i \frac{\mathbb{E}[\text{disasm\_rub}(i)]}{\text{buy}(i)} = 0.500000$ (`zhelemish_raw`);
  - $\max_i \frac{\text{sell}(i)}{\sum_a \text{cost}_{i,a} \cdot p_a} = 0.916908$ (`gravity_beam_emitter`).
- **SciPy HiGHS Simplex LP (`EXPECTED_YIELD`, бюджет `1000 ₽`, `471×2` переменных):**
  - Оптимальная чистая прибыль: **`0.000000 ₽`** (`ROI = 0.00%` — бесконечных ожидаемых циклов нет).
  - Самый близкий к безубыточности принудительный цикл на `1000 ₽`: покупка `1000× ballot` (`buy = 1 ₽`, `val = 1 ₽`) → разбор → крафт `5.2632× raionsovet_floor_pass` (`sell = 87 ₽`) → возврат **`457.8947 ₽`** (чистый убыток **`-542.11 ₽`**, коэффициент `0.457895`, строго ниже теоретического предела $0.5 \times 0.92 = 0.46$).
- **Ремонт изношенного предмета → продажа (`craft_repair_item` vs `worn_value`):** **`0`** предметов с `sell(mint) - sell(worn@1) > repair_axis_rub`.

### 3.2. Находка №1 (КРИТИЧНО) — Живой эксплойт `F5/F9` Save-Scum арбитража через `rollKey = simTick`

**Корень проблемы в коде:** `src/app/main.cpp:7090-7092` передаёт `static_cast<std::uint32_t>(simTick)` в `craft_disassemble(..., rollKey)`. В `src/game/craft.cpp:174-177` дробный остаток `rem / (2*den)` разыгрывается независимым броском Бернулли от `hash3(simTick, salt ^ item, axis)`. При `F5` → подождать `k` тиков → разобрать дешёвый предмет → `F9` при нулевом выходе, игрок детерминированно получает верхнюю грань `y_max = ceil(num / (2*den))`:
- **`364 / 471`** предметов имеют `max_roll_axis_rub > buy_price`.
- **`73`** предмета образуют прямые одноосевые циклы прибыли `Buy X → lucky disassemble → Craft Y → Sell Y`.
- **SciPy HiGHS Simplex LP (`MAX_ROLL_SAVESCUM`, бюджет `1000 ₽`):**
  - Оптимальная чистая прибыль: **`+165,986.02 ₽` на `1000 ₽` входа (`+16,598.60% ROI`)** (`43.09× ammo_9mm + 27.64× plastic_sheet + 90.24× ruble + 139.84× wet_rag_bundle` → `0.813× granit4u_belt_shotgun` + `27.97× raionsovet_floor_pass`).

Топ уязвимых строк (вывод солвера `audit_econ_arbitrage.py`):

| `item_id` | `value_rub` | `buy_rub` | `max_axis_rub` | `delta_pct` | `P(max)` | Чистый 1-осевой цикл (`out_rub`) |
|---|---:|---:|---:|---:|---:|---|
| `ruble` | 1 | 1 | 513 | `+51,200.0%` | `9.75e-4` | 1 ед. `metal` (`513 ₽`) за `1 ₽` |
| `ammo_9mm` | 3 | 3 | 842 | `+27,966.7%` | `3.33e-6` | `chemical + metal` |
| `rawmeat` | 1 | 1 | 267 | `+26,600.0%` | `1.87e-3` | `bio` |
| `ballot` / `note` | 1 | 1 | 19 | `+1,800.0%` | `2.63e-2` | `17.4 ₽` (`+1,640%`) через `raionsovet_floor_pass` |
| `water` / `glass_shard` | 2 | 2 | 19 | `+850.0%` | `5.26e-2` | `17.4 ₽` (`+770%`) через `raionsovet_floor_pass` |
| `boiler_water` / `tea` | 3 | 3 | 348 | `+11,500.0%` | `9.00e-5` | `20.4 ₽` (`+580%`) |
| `bread` / `soup_cube` | 3 | 3 | 286 | `+9,433.3%` | `1.11e-4` | `18.4 ₽` (`+513%`) |

**Минимальный системный фикс (2 правки без смены цен CSV):**
1. Заменить вероятностный бросок в `craft_disassemble` на **детерминированный накопитель дробного остатка** (`uint32_t frac[8]` в `CraftingState` в милли-единицах оси, либо сохранённый монотонный `disasmNonce` вместо `simTick`) — полностью убивает `F5/F9`-скам, сохраняя точное математическое ожидание $0.5 \cdot v_i$.
2. Запретить разбор денежных единиц с `par_pct > 0` (`ruble` не должен разбираться в слиток металла на `513 ₽`).

### 3.3. Находка №2 — Искажение стоимости крафта дешёвых предметов (`184 / 471` предметов `>= 10×` цены)

Из-за порога `max(1, ceil(...))` в `src/game/craft.cpp:64-65` при высоких ценах осей (`electronics = 1026 ₽`, `metamatter = 875 ₽`, `psimatter = 522 ₽`, `metal = 513 ₽`, `mechanics = 390 ₽`, `chemical = 329 ₽`, `bio = 267 ₽`) крафт дешёвых расходников и деталей становится экономически абсурдным:

| `item_id` | `value_rub` | `craft_in_rub` | Переплата | Вектор `cost[8]` |
|---|---:|---:|---:|---|
| `ruble` | 1 | 513 | `513.0×` | `[0,0,0,0,0,1,0,0]` |
| `ammo_9mm` | 3 | 842 | `280.7×` | `[0,0,0,0,1,1,0,0]` |
| `rawmeat` | 1 | 267 | `267.0×` | `[0,0,0,1,0,0,0,0]` |
| `plastic_sheet` | 7 | 1,539 | `219.9×` | `[0,1,0,0,0,1,0,0]` |
| `cracked_sample_jar` | 3 | 596 | `198.7×` | `[0,0,0,1,1,0,0,0]` |
| `bottle_empty` | 2 | 329 | `164.5×` | `[0,0,0,0,1,0,0,0]` |
| `chalk` | 6 | 903 | `150.5×` | `[1,0,0,0,0,1,0,0]` |
| `lamp_bulb` | 12 | 1,416 | `118.0×` | `[1,1,0,0,0,0,0,0]` |
| `boiler_water` / `tea` | 3 | 348 | `116.0×` | `[0,0,1,0,1,0,0,0]` |
| `wet_rag_bundle` | 4 | 409 | `102.2×` | `[1,0,1,0,0,0,0,0]` |

**Минимальный системный фикс:** пакетный выход `batch_out = max(1, floor(in_rub / value_rub))` для стакуемых предметов (`stack_max > 1`, например 1 крафт `ammo_9mm` за `1 chem + 1 metal = 842 ₽` даёт пачку, кратную `value_rub`, с округлением вниз, сохраняя $\text{out\_rub} \le \text{in\_rub}$ и теорему 1!).

### 3.4. Находка №3 — Граф достижимости рецептов и предметов (`9` мёртвых источников, `38` недостижимых рецептов, `22` недобываемых предмета)

Замыкание графа достижимости от `default_survival_basics` (8 рецептов) + всех `55` профилей `data/loot_profiles.csv` (прямой дроп + `cash_item` + патроны к стволам `mags_per_gun`) + проверка `data/quests.csv`, `data/dialogue_answers.csv`, `src/game/floors/*` выявили:

- **Ссылочная целостность CSV:** `0` битых ссылок в `craft_recipes.csv` (`77/77`), `0` в `containers.csv` (`19/19`), `0` в `loot_profiles.csv` (`55/55`). Все 4 станции крафта (`workbench` — 248, `lathe` — 97, `lab_bench` — 83, `terminal` — 19; голые руки — 24) реально ставятся модулями этажей.
- **Покрытие знаний:** из `471` предмета `404` обучаются хотя бы одним из `77` источников, **`67` предметов вообще не имеют обучающего источника** в `craft_recipes.csv`.
- **`9` полностью недостижимых источников в `data/craft_recipes.csv` (блокируют `38` обученных рецептов!):** их `unlock_item` имеет `spawn_w_milli = 0` в `data/items.csv`, не выдаётся ни в `quests.csv`, ни в `dialogue_answers.csv`, ни в `src/game/floors/*`:

| `source_id` (`craft_recipes.csv`) | `unlock_item` (`spawn_w_milli = 0`) | Особенность | Блокируемые рецепты |
|---|---|---|---|
| `item_blueprint_t3_folder` | `blueprint_t3_folder` | Нет источника дропа | `psi_stabilizer`, `ammo_energy`, `radio_headset_liquidator`, `gravity_beam_emitter` |
| `item_fibrous_capsule_cut` | `fibrous_capsule_cut` | Нет источника дропа | `anti_spore_inhaler`, `antibiotic`, `sanitary_kit`, `antifungal_ointment` |
| `item_chernobog_liquidator_memo` | `chernobog_liquidator_memo` | Учится только через мёртвый `chernobog_cell_map` | `armor_light`, `armor_medium`, `ammo_shells`, `ammo_762`, `ammo_12g_slug`, `ammo_12g_incendiary`, `sledgehammer` |
| `item_strange_clot` | `strange_clot` | Нет источника дропа | 9 боевых ПСИ-сгустков (`psi_beam`, `psi_storm`, `psi_control`, `psi_brainburn`, ...) |
| `item_brown_slime_cleanup_act` | `brown_slime_cleanup_act` | **Самозамыкание!** Учит сам себя | `slime_sample_brown`, `zinc_slime_bucket`, `brown_slime_cleanup_act` и др. (8 рецептов) |
| `item_chernobog_cell_map` | `chernobog_cell_map` | Нет источника дропа | 8 рецептов ветки ЧБ-0 (в т.ч. `chernobog_liquidator_memo`, `meat_rune`, `idol_chernobog`, `maronary_shaving`) |
| `item_diver_route_tag` | `diver_route_tag` | Нет источника дропа | `harpoon_gun`, `ammo_harpoon`, `metal_water`, `shark_scale` и др. (8 рецептов) |
| `item_quarantine_medcard` | `quarantine_medcard` | Нет источника дропа | `clean_health_cert`, `official_quarantine_clearance`, `ai2_medkit` и др. (9 рецептов) |
| `item_pneumomail_capsule` | `pneumomail_capsule` | **Самозамыкание!** Учит сам себя | `pneumomail_capsule`, `metro_ticket`, `caravan_route` и др. (8 рецептов) |

- **`22` полностью недобываемых предмета** (ни в одном из `55` профилей лута и ни в одном достижимом рецепте): `arena_gold_trophy`, `bleached_document` (`val=0`), `blueprint_t3_folder`, `brown_slime_cleanup_act`, `chernobog_cell_map`, `chernobog_confiscation_act`, `chernobog_external_cell_index`, `chernobog_liquidator_memo`, `chernobog_redacted_central_note`, `chernobog_witness_correction`, `diver_route_tag`, `fibrous_capsule_cut`, `govnyak_courier_package`, `key_tutorial_apartment` (`val=0`), `maronary_shaving`, `pneumomail_capsule`, `quarantine_medcard`, `sand_spoiled_ration` (`val=0`), `slime_sample_brown`, `strange_clot`, `tut_cafe_key` (`val=0`), `zinc_slime_bucket`.
- **Минимальный контентный фикс (`data/items.csv`, не трогая ядро):** выставить ненулевой `spawn_w_milli` (`15–80`) для 8 корневых носителей знаний (`blueprint_t3_folder`, `fibrous_capsule_cut`, `strange_clot`, `brown_slime_cleanup_act`, `chernobog_cell_map`, `diver_route_tag`, `quarantine_medcard`, `pneumomail_capsule`) — это **одним действием разблокирует все 9 источников, все 38 рецептов и 16 из 22 недобываемых предметов** (оставшиеся 6 — туториальные/сюжетные предметы).

### 3.5. Находка №4 — Аудит `19` контейнеров (`data/containers.csv`)

- **Битые ссылки:** `0 / 19`.
- **Контейнеры без постановки в текущих модулях этажей (`src/game/floors/*` + `floor_crates.cpp`):** **`5 / 19`** (`public_box` → `crate_public`, `safe` → `crate_safe`, `weapon_crate` → `crate_weapon`, `medical_crate` → `crate_medical`, `military_locker` → `crate_military`). По правилу владельца 2026-12-10 («контент вперёд использования — можно») удалять их не нужно, но их профили лута (`crate_safe` 100% бюджета, `crate_weapon` 2 ствола + магазины, `crate_military` броня/стволы) сейчас не участвуют в спавне на активных этажах и готовы к постановке в новых/текущих модулях этажей.
