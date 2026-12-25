# Monsters — Global monster catalog

> **Сверка 2026-12-01 (HEAD `799597b5`):** «needs тикает только носителя камеры» — ЛОЖЬ:
> `needs_step` ([src/game/needs.h](src/game/needs.h)) двигает часы КАЖДОГО
> воплощённого тела. Видов **68** (`kMobKindCount == 68`, `data/mobs.csv`),
> `sizeof(MobDef) == 40` (включает `uint16_t killXp` из колонки `xp` и
> `uint32_t massG`). `MobCombat` снесён в S22 — окно атаки живёт в `Acting`;
> враждебность к телам вынесена в [src/game/prey.h](src/game/prey.h)
> (`mob_hostile_to`). Труп любого — `RagdollRoll`-проп с `Container` +
> `Interactable::Kind::Corpse`; `RoomBit`-фильтры мертвы с rooms-object F.

> **Status: catalog BUILT and generated from data; per-floor budgets BUILT; spawning
> BUILT and room-aware.** It lives in `giga_game` (`src/game/`), never `src/app/` -
> [AGENTS.md](AGENTS.md) requires gameplay macro-systems to link `giga_core` without
> SDL/Vulkan/ImGui so they stay headless-testable via `game_test`. Built on the ECS
> ([ecs.md](history/ecs.md)) and fields ([fields.md](history/fields.md)), on top of the item catalog
> ([items.md](items.md)).
>
> - **Code:** [src/game/mob_table.h](src/game/mob_table.h) /
>   [.cpp](src/game/mob_table.cpp) (generated) - spawning:
>   [src/game/mob_spawn.h](src/game/mob_spawn.h)
> - **Tests:** [tests/game_test.cpp](tests/game_test.cpp) `test_mob_table`,
>   `test_mob_spawn`, `test_mob_budget_v_shape` (headless, link `giga_game` only)
Monster definitions are a **single global table** shared by every floor. A floor
never redefines a monster — it only adjusts *how likely* each one is to appear
via its rule-set ([floors.md](floors.md)).

- **Architecture:** [ARCHITECTURE.md](history/ARCHITECTURE.md) §L4

## The table (built)

**68 monster kinds** (`kMobKindCount == 68`), ported from the TypeScript
reference (including `SCULPTURE` and `GNOME`).

- **Source of truth is [data/mobs.csv](data/mobs.csv).** Adding a monster is one
  row plus `python tools/gen_mob_table.py`, which regenerates
  `src/game/mob_table.cpp`. The generator is deliberately *not* wired into CMake —
  the generated file is committed, so the build needs no Python — and it hard-fails
  on an unknown token rather than silently mapping it to a default.
- **`MobDef` is a 40-byte POD row** (`sizeof(MobDef) == 40`), widest-first so
  there is no interior padding, with the six hot fields read every tick in the
  first 14 bytes, `uint16_t killXp` (from CSV column `xp`, scaling into
  `xp_for_monster_kill` → `deed_publish` / `deed_xp_step`), and `uint32_t massG`.
  The whole 68-row table is **2,720 B** and permanently cache-resident. Fractional
  reference values (speed 3.15, attackRate 0.24) are fixed-point, so the table
  is bit-identical across builds.
- **AI flags are split, not faithfully copied.** The reference declares 52 distinct
  `aiFlags` strings but only **four** are carried by more than one monster; the
  other 47 are per-kind bespoke scripts wearing a bitmask costume, and 14 of them
  have no flag reader at all (dispatched by `monsterKind ===` instead). A 51-bit
  mask would not fit `uint32_t`, would put 47 permanently-dead bits in every row,
  and would make AI dispatch 51 branch tests per tick. So `AiFlag` carries the four
  shared bits plus four structural ones (Ranged/Boss/Rare/Immobile), and the
  singletons become one `MobBehaviour` id — a jump table. 22 of 68 kinds are
  `Plain`.

## Per-floor budgets — the V-shape (built)

**Danger is V-shaped about the hub, not monotonic with depth.** Floor 0 is the safe
living hub; hostility rises in *both* directions — the roof (+) is
crowded-but-weak, the hell/void (−) crowded *and* elite. Three knobs:

| Knob | Driven by | Where |
|---|---|---|
| **COUNT** | `\|floor\|` alone, trimmed by module hostility and danger | `mob_count_for_floor` / `floor_mob_count` |
| **LEVEL** | `f(\|floor\|) + danger`, clamped | `mob_level_for_floor` / `floor_mob_tier` |
| **danger 1–5** | authored per floor | `FloorSpec::hostility` |

These are the reference's own shipped formulas, not a reinvention — it already
implements the V-shape on a signed axis of ±50. Two honest caveats:

- **LEVEL currently tops out at 11, not 12.** The floor curve maxes at
  `1 + 8 + (5-1)·0.55 = 11.2`. The reference reaches 12 only via a per-zone bonus,
  and gigahrush2 has no zones yet.
- **HP scaling uses `base · (1 + 0.12·(L−1))`.** The reference has two disagreeing
  curves; this is the one its `balance.md` documents, and it keeps a level-1
  monster at exactly its authored base HP.

## Spawning and melee (built)

- **`spawn_floor_mobs`** ([src/game/mob_spawn.h](src/game/mob_spawn.h)) builds a
  floor's roster from every row whose `floorMask` includes this floor's nearest
  signed anchor and whose spawn weight is nonzero — which correctly excludes the
  hand-placed kinds (`CREATOR` and `PSEUDOLIFT` carry weight 0) — taking `tick`
  to seed initial `Acting` windows. Placement is rejection sampling for air on
  standable cells. Deterministic per (floor, seed), so a floor looks the same
  every visit.
- **Aggro and pursuit** ([src/game/wander.h](src/game/wander.h)): inside the
  kind's aggro radius (`kAggroRadius = 20.0f` overridden by `behaviour_aggro_radius`,
  plus `prey.h`'s `mob_hostile_to` check against `body_row`), a mob pursues its
  target (`SteerRank::Chase` via `steer_pursue`); outside it, mobs roam via
  `ZoneNav` (`SteerRank::Walk`), and `perceive_step` can divert them toward noise
  (`SteerRank::Noise`). All movement claims resolve through `guide_step`.
- **Predation on the crowd** ([src/game/hunt.h](src/game/hunt.h),
  [src/game/prey.h](src/game/prey.h)) — monsters hunt residents (filtered by
  `mob_hostile_to`: Cultists are +50 in `kMobVsFaction`), and the design is the
  **rate**, not the targeting. Scarcity of hunters is the whole restraint: the
  camera holder outranks the crowd inside `kHuntRadius` (6 m), and only **1
  monster in 32** (`kHuntShare = 32`) holds a hunting licence in a
  `kHuntEpochTicks` (2400-tick) epoch — a pure hash of (entity id, epoch), so
  there is no hunt state anywhere and the steering and attack passes agree via
  `fill_npc_bins_8m` + `nearest_prey`. A monster's projectile can hit a resident
  too (`Projectile` carries `source` for attribution only, never exclusion).
- **Melee & ranged attacks** ([src/game/combat.h](src/game/combat.h)) run
  through `Acting` (`kActMaul` / `kActShot`, replacing the deleted `MobCombat`
  component), **one** `apply_damage` function, **one** `finalize_deaths`
  path (which publishes `NpcDied` and `deed_publish(kVerbKill, ..., price)` for
  `deed_xp_step` and `witness_step`), and **one** timing mechanism (`Acting` windows).
- **Death is not a special case.** The player is whatever entity holds a
  `CameraTag` ([npcs.md](npcs.md)), so dying means losing it and gaining it
  elsewhere — you wake up as another resident of the same floor. The building
  carries on.

Immobile kinds (the four with speed 0 — `IDOL`, `BORSHCHEVIK`,
`KANTSELYARSKIY_IDOL`, `BLOOD_PLANT`) get no gravity and no wander target: they are
architecture, not bodies in it.

## Built & current status (verified HEAD `799597b5`)

- **The crowd fights back and ticks needs.** Residents are no longer passive prey:
  `perceive_step` (`perceive.h`) feeds `Senses` and `Perception`, `ai_step`
  (`ai.h`) picks `IntentCombat` or `IntentFlee`, `ai_fight_step` claims
  `SteerRank::Fight` and pulls the trigger of a loaded gun or of a swing hand (`swing_step`), `ranged_step` (`combat.cpp`) fires for any body
  with a gun and `HandTrigger`, and `needs_step` ticks every embodied body's
  `Needs` (`40 B`). Ambient recovery by room kind is dead (`needs.cpp`); needs are
  satisfied by the separate `serve_step` pass (`serve_start`/`serve_step`, `serve.h`).
- **Ranged attacks.** The 13 `Ranged` kinds honour `shotRangeMm` / `minRangeMm` /
  `windupMs` via `Acting` (`kActShot`): outside the dead zone a mob telegraphs,
  then `spawn_projectile` (`combat.cpp`) puts a real projectile in flight
  (`ProjType::Bullet` or `ProjType::Web` for `PAUPSINA`).
- **`MobBehaviour` dispatch.** `frozen_by_gaze` freezes `WeepingAngel`,
  `behaviour_aggro_radius`, `pursuit_offset`, `behaviour_move_mult`,
  `behaviour_damage_mult`, `behaviour_claims_damage`, `facing_damage_mult`,
  `burst_phase` / `burst_damage_mult`, `behaviour_melee_reach`, and
  `wall_query_needed` are wired across `wander.cpp` and `combat.cpp`, as are
  `behaviour_hurt_move_mult` (`wander.cpp`) and `behaviour_incoming_mult`
  (`combat.cpp`); remaining light/item/fog/wet/state behaviours in
  `mob_behaviour.h` wait on their world queries.
- **Armour.** `sync_monster_armour` (from `monster_traits.csv`) and `sync_armour`
  (via `Equipped`) feed `apply_damage` (`DamageChannel`).
- **Pack resolution.** `mob_spawn.cpp` branches on `MobPackMode`; only the
  samosbor fog spawner (`samosbor_fog_tick`) deliberately ignores it.
- **Instantiation.** `mob_spawn.cpp` creates the entity with `BodyKind`/`OwnSheet`/`Acting`
  (`MobCombat` was removed in S22) plus the universal components ([ecs.md](history/ecs.md));
  movement goes through `guide_step` and [physics.md](history/physics.md) — no special-case
  mover.
- **Corpse & Loot.** 65 of the 68 kinds still have *no* general loot table in the
  reference (a content limitation, not a code gap). On death, `finalize_deaths`
  turns corpses into `RagdollRoll` props (`Corpse` + `Container` +
  `Interactable::Kind::Corpse`), and `loot_dead_mobs` ([src/game/loot.h](src/game/loot.h))
  fills their `Container` via `roll_mob_loot_slots` (calling `supply_item_at`).
- **Respawn** does not exist in the reference and is forbidden by its
  `ecology.md`; a killed monster is gone for the visit.
## Global vs. local (the boundary)

| Global | Per-floor (rule-set) |
|--------|----------------------|
| Monster stat/behaviour definitions (built) | Spawn-weight multipliers |
| Base spawn weights + rarity gate | Count / tier (depth + danger) |
| aiFlags behaviour families | Optional floor-only nudges |

## Loot on death (built, #13c)

Each kind's death drops are **data**, in a parallel `MobLoot` table keyed by the
same `MobKind` ([loot_table.h](src/game/loot_table.h), [items.md](items.md)):
`rareDrops` (first-hit-single, player-kill-gated) + `lootTable` (independent
rolls, cap 3, on three kinds). `roll_mob_loot(kind, seed, killerIsPlayer)` decides
the drops deterministically; #13d spawns them as ground entities.

## Connections

Drops loot from [items.md](items.md) via [loot_table.h](src/game/loot_table.h).
Population governed by [macrosim.md](history/macrosim.md) / [npcs.md](npcs.md). Weight
modifiers come from [floors.md](floors.md). Runs on [ecs.md](history/ecs.md) systems.
