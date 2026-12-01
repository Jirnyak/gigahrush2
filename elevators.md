# Elevators — Floor traversal & fast travel

> **Status: adjacent travel built, fast travel + diegetic 2×2 lift machine
> BUILT (HEAD `799597b5`)** (game layer, `src/game` / `giga_game`), on top of
> [floors.md](floors.md) / [world.md](world.md). Fast travel ships as **4
> planar lift cabins** (`kLiftGridDim = 2`, `kFastHubsPerFloor = 4`, centers
> `{16, 80}²`, [markoaudit/plans/elevators-2x2.md](markoaudit/plans/elevators-2x2.md):
> 4×4 was too dense; the other 12 columns stay plain shafts without cabins)
> — stamped with `stamp_lift_pillars` + `stamp_lift_protection`, with
> `LiftButton` / `LiftPanel` portals (`dress_lift_portals`), discovery-unlock,
> async Prebuild + `LiftRide::WaitFresh` (cabin doors open when `nav.ready()`,
> `!mediumPass.wakes_pending()`, and `!voxelMirror.entry_upload_pending()`).
> Console `ride` and `[` / `]` bindings were removed (2026-11-30); dev console
> keeps `teleport`/`tp` and `fasttravel`/`ft`.
>
> - **Code:** [src/game/elevator.h](src/game/elevator.h) /
>   [.cpp](src/game/elevator.cpp) (`ride_elevator`, `landHub`), driven load-first
>   by [src/game/floor_stream.h](src/game/floor_stream.h)
>   (`FloorStreamer::travel` / `::teleport`, `prebuild_begin` / `prebuild_finish`);
>   [src/game/fast_travel.h](src/game/fast_travel.h) /
>   [.cpp](src/game/fast_travel.cpp) (`FastTravelState`, `fast_travel_gate`,
>   `on_fast_hub`, `fast_hub_cell`, `fast_hub_near`); console `fasttravel` /
>   `ft` ([src/game/console.cpp](src/game/console.cpp)).
> - **Tests:** [tests/game_test.cpp](tests/game_test.cpp) (`test_elevator`,
>   `test_floor_travel`, `test_fast_travel`),
>   [tests/suite_console.inl](tests/suite_console.inl) (the gate's refusal set).

Elevators are how entities move along **W** — between floors. Because W does not
wrap ([world.md](world.md)), travel is bounded by the top and bottom of the
stack.

- **Substrate:** [world.md](world.md) (`above`/`below`), [floors.md](floors.md)
  (number indirection)
- **Architecture:** [ARCHITECTURE.md](ARCHITECTURE.md) §L4

## Two travel modes (hybrid boarding — owner 2026-07-28)

- **Transition (a DIRECTION, not `±1`) — built.** `FloorStreamer::travel` resolves
  the direction to the **nearest labelled floor** on that side
  (`next_labelled_floor`, over the active registered floors: `4` padic, `5` blame,
  `6` khrushi; game starts at `start_floor_number() = 6`).
  `ride_elevator` resolves the target **number** to its resident module/layer
  through the `FloorRegistry` and moves the **SAME entity** across layers
  (updating `Transform::layer` and `Transform::pos`, resetting `Velocity` and
  removing `Impact` — no `fold_back` / re-embody rebuild, preserving camera,
  `NpcRef`, and `RpgStats`). The rider keeps x/y (or lands in the chosen cabin
  when `landHub >= 0`) and arrives at `arrivalCoord` (`kFloorArrivalCoord = 3`
  in `floor_gen.h`, `kArrivalCoord = 3` in `save.h`). `FloorStreamer::travel` /
  `teleport` load the destination on demand first.
- **Fast travel — the planar cabins (built 2026-08-04; grid cut to `2×2` = 4
  lifts 2026-08-27, elevators-2x2.md).** A **teleport** to
  any *already-unlocked* floor number, skipping intermediate floors — usable
  **only while standing on a hub cabin** (`on_fast_hub`, an exact lattice centre
  in the two coordinates tangent to the module's gravity axis). A floor joins the
  network the first time you board a cabin on it (**discovery-unlock**, a dense
  bitset over `FloorRegistry` labels); the start floor is pre-unlocked, and the
  destination of a successful ride is unlocked too. Resolves the destination
  number through the same `FloorRegistry` chain. The landing plants the rider on
  the **same hub index** on the destination floor, so a fast ride is
  positionally stable up and down the stack. Refusals are a typed enum
  (`NotInCabin` / `Locked` / `NoFloor` / `SameFloor`), not a bool.
  Still design-only: boarding a *specific* `iz` node rather than the storey the
  rider is on, and the unlocked-floor UI menu.

## Elevators target *numbers*, not slots

An elevator stores a destination **floor number**. At use time the game resolves
`number → ModuleId → resident LayerId` through the `FloorRegistry`
([floors.md](floors.md)). If floors have been renumbered/reshuffled, the same
elevator naturally leads to whatever module now holds that number — the elevator
definition never changes.

## The 4×4 structural lattice & 2×2 lift cabins

A **fixed, seed-independent** structural lattice of **4×4** shaft/corridor
columns per floor module (`kLatticeDim = 4`, spacing 32, centres
`{16, 48, 80, 112}`), while **active lift cabins** sit on its **2×2 subset**
(`kLiftGridDim = 2`, `kFastHubsPerFloor = 4`, centres `{16, 80}²`,
[src/game/fast_travel.h](src/game/fast_travel.h)). `stamp_lift_pillars` and
`stamp_lift_protection` (`floor_gen.cpp`) stamp and shield all 4 lift shafts
across Z with an opening and cabin floor/ceiling at `kFloorArrivalCoord = 3`.
(Note: the old 4×4×4 = 64-node `FloorNav` / `route_step` lattice bake was deleted
on 2026-10-12 and replaced by `ZoneNav` in [zone_nav.h](src/game/zone_nav.h)
via `RebakeScheduler`.)

## Transition mechanics

**Resolved (adjacent travel):**

- **Landing.** The rider keeps the two coordinates tangent to the module's
  gravity axis (or lands on the chosen cabin when `landHub >= 0`) and moves to
  the destination's `arrivalCoord` (`kFloorArrivalCoord = 3`), on the **same
  entity** (`Transform::layer`/`pos`, `Velocity` cleared, `Impact` removed).
- **Unloaded destination.** `ride_elevator` alone no-ops if the target floor
  isn't resident; `FloorStreamer::travel`/`teleport` load the destination
  **first** (or the lift machine builds it asynchronously via
  `prebuild_begin` / `prebuild_finish`), then move the entity, then `keep_only`
  to unload the departed floor ([floors.md](floors.md) streaming).

**Resolved (fast travel, 2026-08-04):**

- **Two-mode + boarding.** Transition = ride-from-anywhere, mirrored landing;
  fast = teleport from a hub cabin to any unlocked floor number, landing on the
  same hub index there. `landHub = -1` on every non-fast path keeps the mirrored
  coordinates, so the `±1` ride is bit-for-bit what it was.
- **Discovery-unlock.** `FastTravelState` — a 32-byte dense bitset over floor
  labels, no heap and no tick work. Boarding is the discover act; the start floor
  is pre-unlocked.
- **The gate is pure.** `fast_travel_gate` mutates nothing and hands back the
  boarding hub; the app performs the ride. Same client-proposes/app-disposes
  shape as the rest of the console seam.

**Built 2026-08-12 — the shaft menu (`L`), and the layout decision behind it.**

The manifesto ([ARCHITECTURE.md](ARCHITECTURE.md) §Манифест п.4) asked for **48
columns**: 4×4 fixed fast-travel, 4×4 procedural down, 4×4 procedural up. Owner's
decision: **keep the planar hubs and let each cabin offer all three** (2×2 = 4
lift cabins on `{16, 80}²`, while the remaining 12 columns of the 4×4 lattice
stay plain shafts). Three KINDS of transition do not require three SETS of
columns.

(Historical note: the 4×4×4 fine `nav::kNodes` / `kNavCoarseWire == 13056` bake
cited in earlier versions of this doc was deleted in 2026-10-12 in favour of
`ZoneNav`.)

The window adds a place to CHOOSE, not a mechanism: ВНИЗ/ВВЕРХ and the fast-travel
rows all start the lift machine from the cabin (`Prebuilding` → `SwapRefresh` →
`SwapDoorsNav` → `SwapUpload` → `WaitFresh` → `Idle`, opening the cabin doors on
`nav.ready() && !mediumPass.wakes_pending() && !voxelMirror.entry_upload_pending()`).
The console `ride up/down` and the `[`/`]` keys that used to sit beside it were a
second ride past the machine and its doors; `ride` was removed 2026-11-30 (owner),
the keys long before. Dev jumps remain `tp`/`ft`, and a synchronous arrival into
a cabin waits for the same `WaitFresh` signal as the machine.

Two seams had to be made honest first:

- `on_fast_hub` accepts only the exact centre cell — correct for *landing*
  (`fast_hub_cell` inverts it), useless for *"is the player in the shaft"*, since a
  body is 0.8 m wide in a 6 m column. Hence `fast_hub_near`, a second question with
  its own answer rather than a loosened first one.
- The shaft radii were **locals in `padic_gen.cpp`** while the gameplay test lived
  in `fast_travel.h`, so geometry and gameplay agreed at one cell out of nine by
  coincidence. They are now one constant, and a test asks the generated grid
  whether every cell the menu accepts is really air (`144 cells across 16 shafts`).

**Still to design / build:**

- Whether the unlock set survives a `samosbor` world-wipe. (It survives a SAVE
  since version 10 / SAVCLOCK — 32 bytes in `run.sav`; the older claim here that it
  "lives in `main`, not in the save" was true when written and is not now.)
- Boarding a specific **`iz` node** instead of the storey the rider is standing
  on, i.e. the third axis of the 4×4×4 lattice.
- Gravity/rule changes on arrival ([gravity.md](gravity.md),
  [floors.md](floors.md) rule-set).

## Connections

Moves along [world.md](world.md) `W`; resolves through the [floors.md](floors.md)
registry and [doors.md](doors.md) lift portals (`dress_lift_portals`). Moves
entities' `Transform::layer` ([ecs.md](ecs.md)) and waits on `RebakeScheduler`
(`ZoneNav` / `WaitFresh`).
