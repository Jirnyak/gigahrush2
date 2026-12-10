# Floors — Modules on the level stack

> **Сверка 2026-12-01 (HEAD `799597b5`):** резидентов ТРИ (`FloorKind`: `Padic`
> этаж 4, `Blame` этаж 5, `Khrushi` этаж 6 = `start_floor_number()`); в
> `floor_gen.cpp` ДЕСЯТЬ таблиц диспетча (добавлена `kFloorRules` для
> манифестных `FloorSpec`, `floor_spec.cpp` хранит только V-кривую глубины).
> `nav::AsyncBake`, `FloorNav` и `nav_cache` СНЕСЕНЫ — нав по зонам
> (`ZoneNav`) и видимость света (`LightVisBake`) печёт `RebakeScheduler`
> ([rebake.h](src/game/rebake.h)). Сериализация холодного пула
> (`NpcPool::save_rows`), `PropRecord`/`CorpseRecord` и `Chronicle` СДЕЛАНА
> (`save.h` `kSaveVersion = 31u`); `FloorRegistry` не сериализуется —
> пересобирается из каталога этажей каждый запуск. Раздел `room_zone` ниже описывает снесённую
> систему (теперь [room.h](src/game/room.h) `FloorRooms` + `RoomFeature`/
> `RoomRecord` и [settle.h](src/game/settle.h) `Settlement` / `RoomTargetAnchor`).

> **Status: built** (game layer, `src/game` / `giga_game`). The engine provides
> the substrate ([world.md](world.md)); the module system, floor-number
> indirection, per-floor generator, rule-sets, elevator, and one-live-floor
> streaming described here are implemented on top of it — **not** in `giga_core`.
>
> - **Code:** [src/game/floor_registry.h](src/game/floor_registry.h) /
>   [.cpp](src/game/floor_registry.cpp) (number↔module↔layer indirection),
>   [src/game/floor_spec.h](src/game/floor_spec.h) /
>   [.cpp](src/game/floor_spec.cpp) (rule-set catalog),
>   [src/game/floor_gen.h](src/game/floor_gen.h) /
>   [.cpp](src/game/floor_gen.cpp) (per-floor generator),
>   [src/game/floor_stream.h](src/game/floor_stream.h) /
>   [.cpp](src/game/floor_stream.cpp) (one-live-floor streaming),
>   [src/game/elevator.h](src/game/elevator.h) /
>   [.cpp](src/game/elevator.cpp) (adjacent travel).
> - **Tests:** [tests/game_test.cpp](tests/game_test.cpp) (headless; links
>   `giga_game` only).

A **floor is a module**: a chartered, self-contained unit that owns one 128³
world plus everything specific to that floor — geometry, quests, NPCs, mechanics,
and its own **rule-set** (spawn-weight multipliers, population-matrix tweaks,
gravity overrides). The engine's `128³` grid is only its spatial substrate.

- **Substrate:** [world.md](world.md) (`LevelStack`, `World`)
- **Architecture:** [ARCHITECTURE.md](ARCHITECTURE.md) §L4

## Core distinction — storage slot ≠ floor number

Three separate identifiers, deliberately decoupled:

| Concept | What it is | Mutable? |
|---------|-----------|----------|
| `LayerId` | Raw storage slot in `LevelStack` | Engine-managed |
| `ModuleId` | Stable identity of a loaded module (its content) | Fixed per module |
| **Floor number** | In-game label the macro-system assigns to a module | **Yes — reassignable at runtime** |

A floor's number is **not** hardcoded in the module. The module ships with no
number; the macro-system assigns "this module is floor N". Elevators travel to a
*number*, which resolves through `floor number → ModuleId → LayerId`. Because
that mapping is data, floors can be **renumbered or reshuffled mid-game** without
touching module content. Design everything against the number-indirection, never
against `LayerId`.

```
elevator target (floor number)  ──►  FloorRegistry  ──►  ModuleId  ──►  LayerId (resident world)
                                      (remappable at runtime)
```

## Layout

- Floors occupy an array indexed roughly **−127 … 127**, **sparsely populated** —
  not every slot is filled; modules load/unload on demand.
- Game starts at **`start_floor_number()`** (`6`, khrushi — claimed in
  `floor_catalog.cpp`). An elevator ride takes a DIRECTION (`FloorStreamer::travel`),
  not an offset: `next_labelled_floor` reaches the **nearest labelled floor** on
  that side, because the stack is deliberately sparse (today: `4` padic, `5`
  blame, `6` khrushi). See [elevators.md](elevators.md) for the `2×2` lift
  cabins (`kLiftGridDim = 2`, `kFastHubsPerFloor = 4`, centres `{16, 80}²`) on
  the 4×4 structural lattice.
- W does not wrap ([world.md](world.md)); floors have a genuine top and bottom.

## Global vs. local — the rule-set boundary

**Global (engine-wide singletons), shared by all floors:**

- Monster tables ([monsters.md](monsters.md))
- Loot tables ([items.md](items.md))
- Prop tables ([props.md](props.md))
- Macro NPC population model ([macrosim.md](macrosim.md), [npcs.md](npcs.md))

**Local (per-module rule-set), layered on top — never redefines the tables:**

- Spawn-weight **multipliers** over the global monster/loot tables
- Population-**matrix** weight tweaks
- Floor-specific geometry, quests, NPCs, mechanics
- Optional gravity `region` override ([gravity.md](gravity.md)), fluid seeding,
  custom fields ([fields.md](fields.md))

A module contributes *modifiers*; it does not fork the global data. This keeps
balance centralized while letting each floor feel distinct.

## Room zones — what a room MEANS, and where the nearest one is

`floor_room_mask(kind, number, rx, ry)` has always answered "what kind of room is
this" — a pure hash of the room's identity on the X/Y lattice at
`floor_room_stride` (4 cells today), keyed deliberately NOT on the world seed so
the mob spawner, the container spawner and everything else agree about room 5.
~~[room_zone.h](src/game/room_zone.h) is what finally made that answer
*usable*~~ — **ФАЙЛА В ДЕРЕВЕ НЕТ** (снесён с rooms-object F); весь раздел
ниже — история. Живое: `Room`/`FloorRooms` ([src/game/room.h](src/game/room.h)),
комнаты объявляет МОДУЛЬ, предложение — вектор глаголов (CANON S12), мебель —
CANON S23.

- **`kRoomAffordance`** — intent → the RoomBit mask that satisfies it
  (eat/drink → Kitchen, toilet → Bathroom, sleep → Living). This is the table
  that ended "IntentFlee is the only owning intent" ([ai.md], [problems.md] §27).
- **`kRoomRecovery`** — RoomBit → what one second inside does to a `Needs` row,
  ported from the reference's `needs.ts:253-280`. The kitchen CHARGES for itself:
  it queues the digestion that later wins `IntentToilet`, so kitchen → bathroom
  is a loop produced by two data rows and no state machine. **ЭТА ПЕТЛЯ ВЕРНУЛАСЬ ЖИВОЙ 2026-11-08 (CANON S24.3), но без `kRoomRecovery`:** очередь пищеварения заполняет само деяние нужды теми же долями (`kFeedPooShare` в `needs_satisfy`), ОБА пути — и «съел предмет из ящика», и «поел у плиты», — иначе у одного деяния было бы два исхода. Живой прогон: 14 сортирных деяний из 327.
- ~~**`kRoomFurniture`** — RoomBit → the props that stand in it~~ — **УМЕРЛО**
  вместе с `room_zone.h` (rooms-object F); «вид комнаты» отменён CANON S12.2.
  С 2026-11-08 мебель ставят СТРОКИ МОДУЛЯ (`kKhrushiFurniture`/`kPadicFurniture`)
  через хук `floor_place_content`, а годность ищется ПО ГЛАГОЛУ —
  `prop_fits_room` ([props.md], CANON S23).
- **One dense 128³ flow field per affordance bit**, baked by the same
  multi-source BFS as `nav::bake_fine` and seeded from every walkable cell of
  that room kind at once. ~2 MiB per bit, 6.0 MiB and 44 ms on a Residential
  floor, **0 on an Industrial one** — its room mix rolls none of those kinds, so
  the degradation is a property of the DATA and not a branch anywhere.

**Walkability here is STRICTER than nav's, and that is load-bearing.** `nav` calls
a cell traversable unless it is fully solid — a 1-in-512 bar. Collision is exact
against sub-voxels and an NPC's collider is 4×4×7 of them, so a cell with one
carved voxel passes nav's test and stops a body dead: measured, 62 of 63 bodies on
an errand were pinned against geometry the field called open. `room_body_walkable`
demands a centred 4×4 footprint clear over 7 consecutive sub-layers. Stricter in
the SAFE direction — every cell it accepts, nav accepts too.

Carve invalidates these fields exactly the way it invalidates nav's, and for the
same reason: a flood FROM a room kind across the whole grid has no partial rebake.
Stale means mis-steered, never crashed.

## As built

A floor module is **not** one fat struct — it is the intersection of small,
orthogonal pieces, so identity, content, and residency stay decoupled:

- **`FloorCatalog`** ([src/game/floor_catalog.h](src/game/floor_catalog.h)) is
  the index ABOVE the registry: "number → the module that claimed it", and
  nothing else. **A floor exists only by a module's explicit claim** (owner,
  2026-11-29: every floor is its own module) — padic 4, blame 5, khrushi 6;
  `claimed(n)` answers `nullptr` for every other number, and the caller has to
  live with "no floor there". The pattern rows ("every `|n| % 5 == 4` is
  industrial"), the Residential fallback, the `floor_spec_for` chain and the
  app's 13-row demo stack were all deleted the same day: they handed unclaimed
  numbers another module's look by formula, which is a theme by another name.
  A SECOND claim on one number is **refused at registration and recorded** —
  `tests/suite_floorcatalog.inl` pins the default catalog collision-free and
  sweeps all 255 numbers for phantoms. The app registers a `FloorStreamer`
  module for each claim and starts on `start_floor_number()`.
- **`FloorRegistry`** ([src/game/floor_registry.h](src/game/floor_registry.h))
  owns only the mapping. `assign(number, module)` / `clear_number(number)` move
  the mutable label; `set_resident(module, layer)` / `evict(module)` track where
  a module currently lives; `layer_at(number)` resolves the whole
  `number → ModuleId → LayerId` chain for an elevator (`kInvalidLayer` when the
  target isn't resident). `module_at(number)` / `number_of(module)` /
  `layer_of(module)` expose the individual hops. Sparse over `[-127, 127]`
  (`kFloorSlots = 255`, `kMaxModules = 256`), dense fixed arrays, no divide.
- **`FloorStreamer`** ([src/game/floor_stream.h](src/game/floor_stream.h)) owns
  the load/unload lifecycle and each module's build recipe. `add_module(reg,
  number, kind, seed)` registers a module's identity + how to (re)build it,
  without loading it; `ensure_loaded(number)` materializes it on demand;
  `travel(...)` rides the elevator load-first. See **Streaming** below.
- **`FloorSpec`** ([src/game/floor_spec.h](src/game/floor_spec.h)) is a module's
  rule-set row (population, faction mix, hostility, age window, device bands,
  crate mix) — the "local modifiers" of the boundary above. **Each row lives in
  its module's manifest** (`kPadicRules`, `kBlameRules`, `kKhrushiRules`);
  `floor_gen.cpp` (`kFloorRules`) hands it out as `floor_spec(kind)`, while
  `floor_spec.cpp` holds the V-shape depth math (`floor_depth01` /
  `floor_danger` / `floor_mob_count` / `floor_mob_tier`). `FloorKind` names
  MODULES only — one value per folder (`Padic`, `Blame`, `Khrushi`), held
  one-to-one by `source_rules` (owner, 2026-11-29: the four folderless
  archetypes Residential/Commercial/Industrial/Derelict, all drawn by padic under
  different rules, and the mob themes keyed by them, were cut). `generate_floor`
  ([src/game/floor_gen.h](src/game/floor_gen.h)) turns `(seed, number, spec)` into
  the module's whole 128³ interior. 
  
  > **Load-time Generation Freedom:** `generate_floor` is a **pure function**, so a 
  > recycled `World` regenerates bit-for-bit and nothing has to be persisted. 
  > However, because it runs **only at load time** (which is unbounded), you are 
  > completely free to use **arbitrarily complex, branching, O(N³) algorithms** here 
  > (fractals, cellular automata, standalone Python-like generators). As long as it 
  > outputs a dense 128³ 3D geometry array at the end, it strictly obeys the engine's 
  > rule of "bake at load, tick in O(N)".

The `World` itself stays a plain engine substrate in a `LevelStack` slot; the
module system above never subclasses or wraps it.

## Module folders — one directory per floor

**The folder is the module.** Everything specific to a floor lives under
`src/game/floors/<name>/` and nowhere else — its geometry generator, special
loot, carvers, story NPCs, quests, events, interactive objects — plus a
`<name>.h` manifest that states the module's kind and its explicit floor-number
claim. First resident: [src/game/floors/padic/](src/game/floors/padic/)
(`padic.h` manifest, `padic_gen.cpp` geometry, `padic_module.cpp` registration —
claims number **4**).

The padic geometry (rebuilt 2026-07-31 to the owner's sketch) is the dormitory
tower: 3-cell (6 m) storeys whose top cell carries a **two-slab sandwich** —
sub-layer 6 is the storey's plaster ceiling, sub-layer 7 the next storey's
lino/parquet floor, one `sub_material` page per sandwich cell (~700 MB RAM and
a correspondingly large floor save per resident padic floor — an accepted
cost); 2-cell corridors along the elevator lattice lines so every lobby is a
crossing; BSP apartment blocks (solid apartment walls, doored rooms, the two
smallest rooms lino); two-flight stair shafts (11 steps + landing = 12 risers a
flight, 24 per storey, 2/8-thick sloped slabs, vertically continuous, some
flights buried in rubble); bar grates over corridor voids; ragged per-storey
floor holes. **One floor, one seed:** door_build derives its doorway list from
`streamer.floor_seed_of()` — the exact seed the geometry was generated from —
never from a parallel constant (the deleted `kDoorSeed` kept ~5% of padic's
doors, the ones that matched by coincidence). A `--shot x.png --floor 4` run is
the standing proof (--floor rides the console-teleport seam, so it reaches
floors --ride's descent-only hops cannot).

**Modularity beats DRY here, deliberately.** A floor folder spells its content
out in full even where it repeats another folder's pattern, so modules stay
independently editable, deletable, and copy-pasteable as templates — no shared
"floor utils" layer to tangle them. A module touches exactly three PLACES
outside its folder, all of it data rows: its value in `FloorKind` (one per
folder, held by `source_rules`), its claim in `build_default_floor_catalog`
([floor_catalog.cpp](src/game/floor_catalog.cpp), by the manifest constant
`k<Name>FloorNumber`) and its rows in `floor_gen.cpp`'s per-kind dispatch
tables — **ten of them as of 2026-11-29**: `kGenerators`, `kRuleDeclarers`,
`kRuleAppliers`, `kGravityFrames`, `kRoomDeclarers`, `kDoorwayEnumerators`,
`kContentPlacers`, `kAntourageExtras`, `kModuleGenVersions`, `kFloorRules`.
Delete the folder + those rows and the floor is gone cleanly. CMake globs
`src/game/*.cpp` recursively, so a new folder needs no build edit.

**The wall is the compiler's (owner, 2026-11-29: modules never cross, no theme
layer above them).** CMake gives every `.cpp` of `src/game/floors/<name>/` the
definition `GIGA_FLOOR_SELF_<name>`, and the seam (`floor_gen.cpp`,
`floor_catalog.cpp`) plus the module tests (`game_test`, `e2e_test`)
`GIGA_FLOOR_SEAM`; each module header opens with `#error` unless one of the two
is defined. So another module, or engine code, including a module header does
not COMPILE — the app asks the seam for its start floor
(`start_floor_number()`), it does not include a manifest. `source_rules` guards
what the compiler cannot see: the wall line in every module header, no
hand-written `#define` of a pass, the pass only on the pinned CMake lines, every
folder under `floors/` a registered module, and no header that only modules
include (that is a theme layer moved out of `floors/`). Code two floors need is
a copy in each folder.

**The module sees the game through ONE WINDOW** (`src/game/floor_window.h`,
2026-11-29; owner: "a floor module is a code editor — it writes the floor in C
with the game's doors, dictionaries and verbs"; pattern — timaert's squad-module
window). From the game layer a module file includes only the window — the seam
contract (`floor_seam.h`: `FloorPlaceCtx`, `floor_room_owner`, f79c9069; the
window does not include the assembler `floor_gen.h`), its rules row (`floor_spec.h`), rooms (`room.h`), the
placement verbs (`prop_system.h`), the mob birth door (`mob_spawn.h`), the lift
lattice footprint (`fast_travel.h`) and antourage — plus the world substrate
(`world/`, `core/`, `ecs/`, `sim/`) and its own folder. The window's include list
is pinned verbatim in `source_rules`: widening it widens every module at once and
is a visible decision. The floor catalog is NOT in the window — the seam claims
each module's number from its manifest constant (`k<Name>FloorNumber`), so a
module cannot look up another floor.

## Streaming — one live floor at a time

The stack can name floors from −127 to 127, but only a tiny window is ever
**embodied** — by default **exactly one floor**. `FloorStreamer.init(stack,
keepRadius = 0)` reserves `2*keepRadius + 2` recyclable `LevelStack` slots (enough
for the momentary overlap during a ride) and keeps the rest of the population cold
in the `NpcPool` ([npcs.md](npcs.md)).

- **Enter** (`ensure_loaded(number)` / `prebuild_begin` + `prebuild_finish`): the
  first time a module is entered its crowd is seeded **once** into the cold
  pool via `seed_module_once` (`seed_floor_from_spec`), labelling every seeded
  record with the floor's number (into `pool.floor_bucket(number)`); a free
  slot is allocated; `build_world_half` brings up the world (laws →
  restore-or-generate → rules → `floor_awaken` + `floor_open_frontier` →
  `bake_antourage` + `floor_antourage_extra`); `declare_zones` (`rooms_build`)
  declares `FloorRooms`; `stamp_protection` shields lift shafts and hermetic zones
  with their doorways in one pass; and `embody_crowd`
  materializes whoever is currently in `pool.floor_bucket(number)` through
  **settlement** (`settle_begin` + `embody_settled` in [settle.h](src/game/settle.h),
  using `FloorRooms` & live geometry rather than cold coordinates). Records
  already embodied elsewhere are **skipped**. The first ever load — before any
  player exists — designates `FloorModule::candidate` (generation-checked
  `NpcHandle`) as the player and runs `needs_new_trip`. (`FloorNav`,
  `nav_at`, `set_nav_bake`, `set_nav_cache_dir`, and `nav::AsyncBake` were all
  deleted in 2026-09/10; `RebakeScheduler` bakes `ZoneNav` and `LightVisBake`
  on a `ClearanceField`/`MacroGrid` snapshot after `floor_declare_doors` and
  `floor_place_content`.)
- **Leave** (`unload` / `keep_only`): every embodied body on the floor is
  `fold_back`'d into its cold record (position and `RpgStats` persist), orphan
  layer entities are destroyed, the layer is freed, and the slot returns to the
  free-list.
- **Travel** (`travel(...)` / `teleport(...)`): load the destination on demand →
  `ride_elevator` ([elevators.md](elevators.md), moves the **same entity** across
  layers without destroying/re-embodying it) → adopt it into the destination
  module's `bodies` → `keep_only` prunes back to the kept window. (In-cabin lift
  machine rides use `prebuild_begin` on a background worker + `prebuild_finish`
  + `LiftRide::WaitFresh`.)

**The population never grows per visit.** Re-entering a floor re-embodies its
**current roster** — the live `floor_bucket` — not a fresh crowd: seeding is
once-only (guarded by a `seeded` flag), so only *membership* is live, never the
head-count. The geometry regenerates **bit-for-bit** from `(seed, number)` —
nothing is persisted floor-to-floor except the folded-back records themselves.
This is what makes the 2²⁰ target affordable: the sim tick is O(live entities),
and only ~one floor is ever live.

Because exactly one floor is live, its size is fixed at **N = 128** — depth comes
from the many-floor W-stack, not a bigger floor — and *that* one floor is where
the real-time engine runs: ~16k embodied **agents on the CPU**, every cellular
**field on the GPU** ([performance.md](performance.md) §The compute split,
§Active-floor sizing).

> **Migration-ready roster (built 2026-07-28, #10b).** The streamer re-embodies by
> a maintained **per-floor bucket index** over the pool's floor label
> (`pool.floor_bucket`, [npcs.md](npcs.md) / [macrosim.md](macrosim.md)), not a
> fixed id range. So when the macro tick relabels an NPC onto (or off) a floor, the
> destination materializes them on next load and the origin no longer does — the
> membership is live, `set_floor`/`kill` keep it in O(1). Seeding stays once-only,
> so the population is still steady per visit.


### A floor entry is four steps, and the second one is a fork

Generation and rules used to be fused inside the module's generator. Splitting
them is what makes a floor an honest **sub-game with its own laws**, and what lets
a **visited floor be its snapshot** instead of being rebuilt
([floor_gen.h](src/game/floor_gen.h)):

| Step | What | When |
|---|---|---|
| 1. `floor_declare_rules` | the module's **LAWS** — gravity frame, registries | **always**, before any geometry exists |
| 2. `generate_floor` **or** a snapshot restore | the **GEOMETRY** | one or the other, never both |
| 3. `floor_apply_rules` | the module's rules laid **on top** — fluids, seeded content | **always**, after geometry is final |
| 4. `floor_awaken` + `floor_open_frontier` | ОБХОД И ФРОНТИР РОЖДЕНИЯ: агрегаты клетки (`medium_level` + `medium_mobile`), инвариант страницы (CANON S16.9) и раскрытие подвижного фронтира — [world/floor_awaken.h](src/world/floor_awaken.h) | **always**, ОБЕИМИ ветками, после того как содержимое стало окончательным |

Дальше приложение объявляет зоны (`rooms_declare`), двери (`floor_declare_doors`,
`floor_dress_lift_portals`), расставляет контент модуля (`floor_place_content` на
generate-ветке) и запускает `RebakeScheduler` (`ZoneNav` + `LightVisBake`).

The frame is a property of the **module**, not of the saved bytes, which is
exactly why the snapshot does not carry it and why a restored floor still needs
step 1. Steps 1 and 3 are idempotent and deterministic in `(seed, number)`, like
the geometry. A module supplies all three as data rows in `floor_gen.cpp`'s
dispatch tables — never a branch.

**Why the fork exists at all.** Attaching anything to geometry that is about to
change under it is the bug class this closes: pipes were routed and lamps hung
against pristine geometry, and only then did the snapshot turn their anchors back
into the holes the player had blown ([problems.md](problems.md) §42).

**Шаг 4 не имеет ветки restore/generate сознательно.** До 2026-09-23 агрегаты
сред печёл `medium_revive` только на restore, а генераторы считали их сами —
и ровно на этом шве терялся закон (будильник этажа спрашивал фазу вместо
строки материала, отчего висящая куча рыхлого из сейва не просыпалась ничем).
Вопрос «что в этой клетке» не зависит от того, пришла она с диска или из
генератора. Прежде обходов такого рода было ЧЕТЫРЕ независимых, и каждый
разрешал ту же страницу: 2015 мс на этаже в 1.54 млн страниц (problems.md §76).

**Measured** (floor 0, Release, printed by every run as TWO lines —
`[floor] N: laws … | … | rules …` and `[floor] N: awaken … | … страниц, …
схлопнуто, … клеток с подвижной материей`):

```
laws 0.7 ms | generated  164.4 ms | rules 1.5 ms    first visit
laws 0.6 ms | RESTORED  6595.5 ms | rules 1.4 ms    revisit — no generation at all
```

**The snapshot is deliberately WHOLE, and cheap because of its ENCODING.** Pages
are run-length encoded (`kFloorFileVersion` 2): measured **736.2 → 125.5 MB** and
**6595 → 1329 ms**, with the material model untouched — a page may still hold any
mix of atoms, flaked plaster and blast craters included, it just costs more runs.

Two alternatives were rejected on purpose and are recorded so they are not
revived:

- **Promoting common sub-voxel mixes to their own `CellType`.** Cell types are a
  finite vocabulary and atom combinations are not, so this hardcodes an arbitrary
  subset of mixes and breaks the first time a surface chips. It also destroys the
  premise that a floor is LEGO built from destructible atoms with the geometry
  rules doing the composing.
- **Storing only the DELTA from a deterministic regeneration.** It collapses
  properly (change something back and it cancels) and is bounded by the whole
  snapshot, so it is not the spaghetti-of-edits it first looks like — but it makes
  the generator a permanent part of the save format. Touch the generator, even to
  fix a bug, and every existing save silently decodes into a subtly different
  floor. A whole snapshot does not care what the generator becomes tomorrow.

## Status of formerly open questions

- Serialization of the cold `NpcPool` (`save_rows`), `FastTravelState`,
  `Chronicle`, and per-floor `PropRecord`/`CorpseRecord` is **DONE** (`save.h`,
  `kSaveVersion = 31u`). The `FloorRegistry` is not serialized: it is rebuilt
  from the floor catalog on every launch.
- **OPEN:** larger `keepRadius` beyond `0`. `FloorStreamer` reserves
  `2*keepRadius + 2` slots, but `main.cpp` still calls
  `streamer.init(stack, /*keepRadius=*/0)`; `Prebuild` (`prebuild_begin` /
  `prebuild_finish`) builds the ONE chosen floor at the moment of the ride, not a
  resident neighbourhood.

## Connections

Built on [world.md](world.md); consumes global [monsters.md](monsters.md) /
[items.md](items.md) / [macrosim.md](macrosim.md); reached via
[elevators.md](elevators.md); bakes [antourage.md](antourage.md) and
`ZoneNav` + `LightVisBake` (`RebakeScheduler`) on load; places [props.md](props.md);
may install [gravity.md](gravity.md) / [fields.md](fields.md) overrides.
