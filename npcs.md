# NPCs — Macro population & embodiment

> **Сверка 2026-12-01 (HEAD `799597b5`):** переиспользование слотов пула ВЗВЕДЕНО —
> `pool.set_recycling(true)` (`src/app/main.cpp`). В `NpcPool` больше нет `level_`,
> `role_` и `attrs_` — у каждой записи теперь живая анкета `rpg_` (`RpgStats`,
> 12 Б, единая для игрока и толпы; `birth_record`, `deed_xp_step`, `rank_census`,
> сейв `v31`). Игрок и NPC делят походку (закон Фруда: ≈`3.06` / `6.12` м/с у опорного тела, своё — по росту и тяжести, `guide_step`),
> выстрел (`ranged_step`), утоление нужд (`serve_start`/`serve_step`) и путь
> смерти (S7; труп — `RagdollRoll`-проп с `Container`).

> **Status: macro pool + embodiment + one-live-floor streaming built; macro tick
> BUILT** (migration #10c + social #10d; `macroSim.step` runs every `kSimHz*2`
> ticks — though from inside the 125 Hz loop, which [problems.md](history/problems.md)
> §21 files as a law violation). Aggregate trade/economy still pending. Game layer (`src/game/`, the `giga_game` library), on top of the ECS
> ([ecs.md](history/ecs.md)) and macro simulation ([macrosim.md](history/macrosim.md)).
>
> - **Code:** [src/game/npc_pool.h](src/game/npc_pool.h) /
>   [.cpp](src/game/npc_pool.cpp), [src/game/embody.h](src/game/embody.h) /
>   [.cpp](src/game/embody.cpp), [src/game/population.h](src/game/population.h) /
>   [.cpp](src/game/population.cpp), [src/game/inventory.h](src/game/inventory.h),
>   [src/game/floor_stream.h](src/game/floor_stream.h) /
>   [.cpp](src/game/floor_stream.cpp) (embody / fold-back at floor granularity —
>   [floors.md](floors.md))
> - **Tests:** [tests/game_test.cpp](tests/game_test.cpp) (headless, links
>   `giga_game` only)

The NPC population is modelled **globally** across the whole floor stack, then
individual NPCs are **embodied** into full ECS entities only where they matter
(near the player / on the active floor).

- **Architecture:** [ARCHITECTURE.md](history/ARCHITECTURE.md) §L4

## The world is not player-oriented

The game does **not** start with a player and decorate the world around them.
The alife population exists **first**; entering a floor **materializes** that
floor's slice of records into ECS entities; and **the player is one of those
embodied records** that additionally receives a `CameraTag` + `Controller`.
There is **no player singleton** — the "player" is just the alife record
currently wearing the camera (the `NpcPlayer` flag bit). Aging, death, relations,
faction and stature apply to it exactly like any other NPC.

This is stronger than the reference prototype (`../gigahrush`), which keeps the
player as privileged "current-floor runtime state" bolted onto the world. Here
the player has no privileged execution path: it dies, folds back and embodies
through the same functions as everyone else.

Down the line this is what lets the character-creation screen work cleanly: the
player fills in name/sex/age/height/attributes/perks, that **writes an ordinary
alife record**, and floor design then embodies it into the 128³ module like any
pre-generated NPC. Switching characters (or dying into a new body) is just: fold
the old record back, embody the new one as player — the camera immediately sits
at the new body's stature.

## Model (planned)

- **Global macro population** — an aggregate model of who exists where across
  floors, advanced by the macro tick ([macrosim.md](history/macrosim.md)). Shared, not
  per-floor.
- **Per-floor modifiers** — a floor's rule-set ([floors.md](floors.md)) tweaks
  population-matrix weights (which kinds concentrate on this floor) — it does not
  own its own NPC catalog.
- **Embodiment (built, floor-granular).** Entering a floor instantiates its
  crowd as ECS entities with the universal components ([ecs.md](history/ecs.md)), driven
  by the same [controller.md](history/controller.md) / [physics.md](history/physics.md) systems
  as the player; **leaving a floor de-embodies (`fold_back`) the whole crowd**
  back into the cold pool. This is the one-live-floor streaming seam
  ([floors.md](floors.md), `src/game/floor_stream.h`): only ~one floor is embodied
  at a time, so the sim tick stays O(live entities). NPCs are never faked or
  frozen — only their execution unit changes. (Granularity is a whole floor
  today; a near-player radius is a later refinement.)

## Scale & storage — dense flat tables, ~1 M NPCs

The population is **large — on the order of a million NPCs** — and stored the
data-oriented way: **flat, dense, parallel arrays** (SoA), one row per NPC, not
objects. This is the same dense-over-sparse stance as the rest of the engine
([performance.md](performance.md)); a million NPCs in flat arrays is a few
hundred MB, comfortably inside the RAM budget, and a macro pass over them is a
single O(n) sweep of contiguous memory.

The pool is **fixed at `2^20 = 1,048,576` slots** (`kNpcPoolSize`) — a power of
two so an id masks/indexes without a divide and the table is a fixed rectangle.
**The id *is* the slot index**, stable for the NPC's whole life, so lookup is
O(1) and the arrays stay dense. Slots are **bump-allocated** from a monotonic
high-water mark (`count()`); кап макропопуляции — сам прямоугольник пула
(`kNpcPoolSize = 2^20`, решение владельца 16.12.2026): отдельной константы
«активного населения» больше нет — `kNpcActiveTarget` снесён, его доктрина
живёт здесь, а не в коде. Незаполненный хвост — резерв пустых строк под
спавн во время игры.

**The dead are never reclaimed BY DEFAULT.** `kill()` clears the `NpcAlive` bit but
keeps the slot and id forever; new NPCs come from the reserve (bump the tail), not by
reusing a dead slot. Procedural and authored NPCs share this one linear store, told
apart only by the `NpcDesign` flag bit — never separate arrays.

`NpcPool` now also has an **opt-in** `set_recycling(true)`, which threads a dead slot
onto an intrusive FIFO free list so a birth stops being a one-way draw on a finite
reserve. It is ARMED in the shipping binary — `src/app/main.cpp` calls
`pool.set_recycling(true)`, which became safe once all bare-`NpcId`-across-time
stores were converted to generation-checked `NpcHandle`s (including
`FloorModule::candidate`, `MacroSim::Journey::gen`, and `Relationship::pad`; the
contract system and its `Contract::giver` are gone since 2026-11-08). Reuse is
generation-tagged via `NpcHandle` / `handle_valid()`, which is the tool any code
holding an id across ticks should be using.

Each NPC row carries (`src/game/npc_pool.h`):

- **Identity** — `name` / `surname` as fixed-width `char[24]` arrays (inline in
  the SoA row, no heap strings); the stable id is the slot index itself.
- **Relationships** — a fixed **16-slot** inline array (`kRelSlots`) per NPC
  (target id, signed personal `affinity`, `debt` and `fallen` — BASIS.md, раздел 1, «Долг»). A hard cap keeps
  the row fixed-size and the table a flat rectangle — no per-NPC allocation, O(1)
  to scan an NPC's relations.
- **State** — flags, hp, faction, floor label + macro cell (cx/cy/cz),
  plus `Needs` (`16 Б`, `kNeedsWire = 15` — шесть u16-фикспоинтов 0..65535,
  где 65535 = 100%, + seeded; решение владельца 16.12.2026). Максимум HP —
  **вычисляемый** ([npcs.md], решение владельца 16.12.2026): источник один —
  `max_hp(id)` читается из RPG-листа записи, как в MMORPG; колонка
  `maxHp_` и её body-потолок снесены вместе с ней.
- **Inventory** — a full **inline 8×8 `Inventory`** ([items.md](history/items.md)),
  carried by *every* NPC in the macro row, not just embodied ones (`512 B` =
  `8 B × 64` slots with `u16 count` and `u16 charge`). No macro/embodied
  special case: embodiment shares the same pool row. See [src/game/inventory.h](src/game/inventory.h).

Because the tables are flat and dense they **serialize verbatim** with the save:
сейв макропопа — дамп его записи одной парой `MacroSim::dump` / `raise` (v62):
шапка (магия, отпечаток раскладки, счётчики, часы), занятые строки `[0, count)`
каждого столбца пула и макропопа сырыми байтами, столб этажей целиком, пути.
Производное — вёдра этажей, счётчики «этаж × фракция», счётчик воплощённых —
пересчитывается при подъёме.

### Запись выделена целиком; кап воплощённых (решения владельца 16.12.2026 и В7 19.12.2026)

Все столбцы записи выделяются **один раз**, при первом `init()`, на весь
`kNpcPoolSize`: один `calloc` на всю запись — 1028 Б × 2^20 ≈ 1,0 ГБ адресного
пространства. Страницы приходят нулевыми лениво, физическая память занимается по
мере заполнения записей (В7: «2^20 — хардкап для памяти», заполнение задают
начальные условия). Повторный `init()` блок не освобождает, а обнуляет занятые
строки `[0, count)`. Воплощённое тело читает и пишет ту же строку столбца, второго
яруса нет. Кап воплощённых `kEmbodiedCap = 2^14` держит счётчик пула: `set_embodied`
отказывает сверх капа, и `embody` отказывает в воплощении.

## Character-sheet fields (live SoA)

Every record — player and NPC alike — carries the character-sheet fields in
`NpcPool`, so character creation and crowd seeding write into the **same store**:

- **`age`** (`u8`, 1..100) and **`sex`** (`NpcSex`: unset/male/female).
- **`height_mm`** (`u16`) — stature in millimetres, derived from age at seeding
  (children scale up, adults settle ~1.75 m with variation). Stature is not
  flavour: it **drives the embodied body** (see below).
- **`rpg_` (`RpgStats`, 12 B, `kRpgRowWire = 11`)** — unified character sheet
  ([src/game/rpg.h](src/game/rpg.h)) for every record in `NpcPool` (`pool.rpg(id)`,
  `pool.level(id)`). The old `level_` (1 B) and `role_` (`RoleId`) columns are
  deleted (`src/game/role.h` is gone). Cold and embodied sheets are seeded via
  the birth door `birth_record` (`population.h`), earn XP from `EventType::Deed` via `deed_xp_step`
  (`src/game/xp.h`), and feed `rank_census` (`xp_total + inventory_value`).
  Starting pockets are rolled through `loot_profile_pick` + `loot_query_of` +
  `loot_roll` + `record_wealth` ([src/game/loot_roll.h](src/game/loot_roll.h),
  [data/loot_profiles.csv](data/loot_profiles.csv)).

### Безымянного блока атрибутов в пуле НЕТ (решение владельца 2026-10-12)

**Перки вернулись 2026-12-03 иначе (CANON S34 Б8):** маска `RpgStats::perks` в
листе (колонка `rpg_`; с 2026-12-10 — 384 бита, лист 64 Б, +48 Б на строку — 48 МиБ на 2²⁰) и строки `data/perks.csv` с
читателем `body_quantity` ([src/game/effect.h](src/game/effect.h)). Ниже — история
сноса прежнего безымянного блока.

Здесь стоял **восьмислотовый generic attribute block** — безымянная колонка байтов,
адресуемая индексом, «fixed-width skeleton, not named columns», под будущие
атрибуты, перки и трейты. **Снесён 2026-10-12** решением владельца: «перков пока
нет и не будет до пострелиза, пока они только планы и никакого кода, вес лишний
вырезаем».

Цена, которую снял снос: **8 Б × 1 048 576 строк = 8 МиБ** таблицы и **8 Б в
каждой строке сейва** (провод строки пула 385 → 377 Б, сейв v23 → v24). Писатель
был **один** — посев `seed_floor_from_spec`, катавший туда 3..15 из хеша;
читателей в `src/` — **ноль**. Несущая балка, на которой ничего не стояло.

Не путать: `RpgStats::attr[3]` (STR/AGI/INT каждого жителя и носителя камеры,
[src/game/rpg.h](src/game/rpg.h)) — другой, живой стор: с v31 он живёт в колонке
`NpcPool::rpg_` у каждой записи (и воплощается компонентой `RpgStats` на любом
теле), читается боёвкой, носимым весом, `body_pace` и `deed_xp_step`, и едет в
сейве. Снос касался только безымянного восьмислотового блока в пуле.

Вернётся **пострелизом вместе с перками** — и тогда сразу с читателем, иначе это
снова 8 МиБ молчания. От молчаливого воскрешения стоит гейт-надгробие (правило
«БЛОК ПЕРКОВ В ПУЛЕ МЁРТВ» в `tools/check_source_rules.cmake`).

## Embodiment — the alife↔ECS seam ([src/game/embody.h](src/game/embody.h))

`embody(reg, pool, id, layer)` materializes one record into an ECS entity:
Transform, Velocity, an **AABB whose half-height comes from `height_mm`**,
`Mass`, `Climb` (via `body_forces`), `BodyPlan{FormId::Humanoid}`, `RpgStats`
(copied from `pool.rpg(id)`), and an `NpcRef{id, gen}` linking the
entity back to its cold row (validated via `npc_ref_current`). `hp`/`inventory`/
`needs` stay canonical in the pool row, while transient ECS state (position,
`RpgStats`) folds back on `fold_back`. Actual placement on floor entry is
computed from the live geometry and zones by **settlement** (`embody_settled` in
[src/game/settle.h](src/game/settle.h), using `RoomTargetAnchor` / `FloorRooms`
rather than blind cold `cx/cy/cz`). `Look` is not attached here: `look_step`
([src/game/look.h](src/game/look.h)) emplaces it lazily on first visit.

`embody_as_player(...)` does the above **and** attaches a `CameraTag` — whose
`eyeOffset.z` is derived from the same `height_mm` — plus a `Controller`
(initialized with `kWalkSpeedMps` ≈ 3.06, unified gait with AI), and sets
the `NpcPlayer` bit. This is the *only* thing that makes a record the player.
Because eye height tracks stature, embodying a shorter or taller record views the
world from that character's height, and **body-swaps / respawns pick up the new
stature automatically** — the reference-style "camera at the new character's
eyes" behaviour, for free. Notice that `transfer_player_progression` moves only
cumulative kill/shot counters (`PlayerMelee::kills`, `PlayerRanged::shots`/`hits`):
`RpgStats` stays with each body (`NpcPool::rpg_`).

`fold_back(...)` writes the live entity's cell and `RpgStats` back into the
record, clears `NpcEmbodied`/`NpcPlayer`, and destroys the entity — freezing the
record where it stood. `kill()` clears embodiment too, so a dead record is never
left live.

Seeding lives in [src/game/population.h](src/game/population.h):
`seed_floor_from_spec(pool, floor, spec, seed)` bump-allocates `spec.population`
records with deterministic demographics through the birth door `birth_record`, and `seed_pocket`
(`data/loot_profiles.csv`) and **returns the record chosen as the player candidate** —
which becomes the player only once `embody_as_player` flips its bit. The floor
streamer ([floors.md](floors.md)) calls `seed_module_once` **once** per module,
which labels every seeded record with the floor's number; every later visit
re-embodies whoever is **currently** in that floor's `pool.floor_bucket(number)`
(the per-floor inverted index, #10b), so the roster is live — a macro migration
onto/off the floor is honoured — while the head-count stays steady because seeding
is once-only. This is the streaming invariant that keeps the 2²⁰ population from
growing per visit.

## Behaviour — migration, trade, honest projectiles

- **Migration & trade between floors.** The macro tick moves NPCs across the floor
  stack — **built** as a budgeted-cursor journey pass (#10c): a bounded ring-scan
  starts multi-tick inter-floor journeys that relabel cold records on arrival
  (through the per-floor bucket index), so any floor's roster is live the next time
  it loads. Aggregate trade/economy is still pending ([macrosim.md](history/macrosim.md)).
- **Relationships grow off-screen.** A second budgeted-cursor pass (#10d-ii,
  [macrosim.md](history/macrosim.md)) lazily fills each NPC's 16-slot `rel_` block with
  edges to co-floor peers, seeded from the [faction matrix](history/macrosim.md) (#10d-i)
  so acquaintances start faction-consistent (Citizens warm, Wild cold). The graph
  is thus already populated when the crowd embodies — the #12 `social` intent
  ([ai.md](history/ai.md)) has real edges to act on rather than a world of strangers.
- **Embodied NPCs are ordinary entities.** An embodied NPC fires through the
  same `ranged_step` (`src/game/combat.cpp`), `Equipped` (`handL`/`handR`/
  `armor`), and `HandTrigger` path as a camera-holder — **spawning a projectile
  entity** that flies under [physics.md](history/physics.md) and can hit *anyone* —
  including the shooter itself. Combat, gait (`gait_speed`: ≈`3.06` walk / `6.12`
  run, Froude law, `guide_step`), and XP (`deed_xp_step`) are identical for every body; the
  player is not privileged ([ecs.md](history/ecs.md)).
- **Embodied brain (#12 — [ai.md](history/ai.md); #12a/#12b/#12c BUILT — the crowd
  moves).** On the live floor each embodied NPC runs a **utility-AI**: needs
  decay (`16 Б` `Needs`: шесть целых баров u16 0..65535 = 100%), `perceive_step` fills `Senses`, a pure scorer ranks 13
  intents, argmax + hysteresis picks one, and per-frame steering passes (`ai_step`,
  `ai_patrol_step`, `place_errand_step`, `ai_fight_step`, `perceive_step`,
  `wander_step`) submit ranked `Steer` claims to the single horizontal `Velocity`
  writer `guide_step` ([src/game/guide.h](src/game/guide.h)). Re-plan cadence
  is an identity-hash stagger, so the crowd spreads across frames with no
  scheduling queue. **#12a ([src/game/needs.h](src/game/needs.h)):**
  the `Needs` SoA column + `needs_step` (runs for every embodied body, no
  attribute scaling). **#12b:** `score_intents` and `select_intent` (single
  `kSwitchMargin = 7.0f`). **#12c:** `ai_step` + `Needs`/`AiBrain`
  (the player carries them too; `ai_step` and `guide_step` skip camera-holders
  via `decider_of`). **ОБНОВЛЕНО (S24–S33):** цикл «захотеть → прийти → СДЕЛАТЬ»
  замкнут: `place_errand_step` ведёт к зоне по `RoomTargetAnchor` (`errand_target_cell`),
  а `serve_start` / `serve_step` ([src/game/serve.h](src/game/serve.h)) ведёт
  потоковое утоление нужд для любого тела через `Acting` и `needs_satisfy`.

## Baked, not searched

Anything an NPC needs to path or decide is **baked at load** — nav/flow fields
over the sub-voxel space, distance fields, relationship lookups — so the macro
and embodied ticks do O(1) reads, never per-NPC BFS/A* in the hot path
([performance.md](performance.md)).

## Global vs. local

| Global | Per-floor (rule-set) |
|--------|----------------------|
| Population model & NPC kinds | Population-matrix weight tweaks |
| Macro tick behavior | Which kinds cluster on this floor |

## Connections

Advanced by [macrosim.md](history/macrosim.md); shares monster kinds with
[monsters.md](history/monsters.md); weighted by [floors.md](floors.md); embodied onto
[ecs.md](history/ecs.md) systems.
