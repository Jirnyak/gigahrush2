#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "core/tick.h"
#include "core/prof.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/barter.h"
#include "game/conversation.h"
#include "game/sound_cue.h"
#include "game/vendor.h"
#include "game/container.h"
#include "game/core.h"
#include "game/floor_crates.h"
#include "game/combat.h"
#include "game/look.h"
#include "game/look_step.h"
#include "game/body_pose_step.h"
#include "game/loot_roll.h"
#include "game/embody.h"
#include "game/embody_player.h"
#include "game/needs_step.h"
#include "game/serve_step.h"
#include "game/settle.h"
#include "game/elevator.h"
#include "game/impact.h"
#include "game/fast_travel.h"

#include "game/event_bus.h"
#include "game/trigger.h"
#include "game/faction.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/faction_relations.h"
#include "game/prey.h"
#include "game/floor_spec.h"
#include "game/mob_table.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/loot.h"
#include "game/prop_system.h"
#include "game/ranged_pick.h"
#include "game/ranged_table.h"

#include "game/weapon_table.h"
#include "game/mob_spawn.h"
#include "game/floor_stream.h"
#include "game/inventory.h"
#include "game/npc_pool.h"
#include "game/wander.h"
#include "game/guide.h"
#include "game/guide_step.h"
#include "game/population.h"
#include "game/encumbrance.h"
#include "game/patrol.h"
#include "game/noise.h"
#include "game/room.h"
#include "game/rpg.h"
#include "game/sound_field.h"
#include "game/zone_nav.h"
#include "world/clearance.h"
#include "world/destruct.h"
#include "world/los.h"
#include "world/material_props.h"
#include "world/matter_stamp.h"
#include "world/stain.h"
#include "world/surface.h"
#include "game/witness.h"
#include "game/xp.h"
#include "game/condition.h"
#include "game/speech.h"
#include "game/door.h"
#include "game/door_crowd.h"
#include "game/place.h"

#include "sim/cell_bins.h"
#include "sim/drag.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "world/medium.h"
#include "world/floor_awaken.h"
#include "game/prop_table.h"
#include "game/prop_light.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/nav.h"
#include "world/world.h"

using namespace giga;
using namespace giga::game;

namespace {
int g_fails = 0;
int g_checks = 0;
}

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_fails;                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,       \
                         #cond);                                               \
        }                                                                      \
    } while (0)

#define CHECK_LOOP(bad, cond)                                                  \
    do {                                                                       \
        if (!(cond)) {                                                         \
            if ((bad) < 8)                                                     \
                std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,   \
                             #cond);                                           \
            ++(bad);                                                           \
        }                                                                      \
    } while (0)

static RpgStats neutral_rpg(std::uint8_t level = 1) {
    RpgStats r;
    for (std::uint8_t& a : r.attr) a = 0;
    r.level = level;
    r.psi = max_psi(r);
    return r;
}

#include "suite_props_game.inl"
#include "suite_saveload.inl"
#include "suite_npcpool.inl"
#include "suite_chronicle.inl"
#include "suite_rpg.inl"
#include "suite_gravity_regimes.inl"
#include "suite_shotsub.inl"

static void test_npc_ref_generation() {
    NpcPool pool;
    pool.init();
    pool.set_recycling(true);
    Registry reg;
    const NpcId id = pool.spawn();
    Entity e = embody(reg, pool, id, 0);
    const NpcRef ref = reg.get<NpcRef>(e);
    CHECK(npc_ref_current(pool, ref));
    pool.kill(id);
    const NpcId heir = pool.spawn();
    CHECK(heir == id);
    CHECK(!npc_ref_current(pool, ref));
    // fold_back со стейл-ссылкой: тело уничтожено, строка наследника цела.
    pool.cx(heir) = 7;
    reg.get<Transform>(e).pos.x = 100.0f; // клетка 50 — НЕ должна записаться
    fold_back(reg, pool, ref, e);
    CHECK(!reg.valid(e));
    CHECK(pool.cx(heir) == 7);
    // Свежая ссылка на наследника — текущая, fold_back пишет как всегда.
    Entity e2 = embody(reg, pool, heir, 0);
    const NpcRef ref2 = reg.get<NpcRef>(e2);
    CHECK(npc_ref_current(pool, ref2));
    reg.get<Transform>(e2).pos.x = 100.0f;
    fold_back(reg, pool, ref2, e2);
    CHECK(pool.cx(heir) == 50);
}

// Count solid (non-air) macro cells — a cheap fingerprint of a floor's geometry.
static std::size_t solid_cells(const World& w) {
    std::size_t n = 0;
    for (CellType t : w.grid().types())
        if (t != kCellAir) ++n;
    return n;
}

static void test_floor_gen() {
    World a;
    World b;
    generate_floor(a, 5, floor_spec(FloorKind::Padic), 1u);
    generate_floor(b, 99, floor_spec(FloorKind::Padic), 7u); // dirty b first
    generate_floor(b, 5, floor_spec(FloorKind::Padic), 1u);
    CHECK(a.grid().types() == b.grid().types());
    CHECK(solid_cells(a) > 0);

    // The floor NUMBER is folded into the seed, so a sibling residential floor
    // gets a different layout from the same world seed.
    World c;
    generate_floor(c, 6, floor_spec(FloorKind::Padic), 1u);
    CHECK(a.grid().types() != c.grid().types());
}

static void test_elevator() {
    Registry reg;
    NpcPool pool;
    pool.init();
    FloorRegistry registry;

    const LayerId l0 = 0, l1 = 1;
    registry.assign(0, static_cast<ModuleId>(0));
    registry.set_resident(static_cast<ModuleId>(0), l0);
    registry.assign(1, static_cast<ModuleId>(1));
    registry.set_resident(static_cast<ModuleId>(1), l1);

    NpcId id = pool.spawn();
    CHECK(id != kInvalidNpc);
    pool.cx(id) = 40;
    pool.cy(id) = 50;
    pool.cz(id) = 1;
    pool.height_mm(id) = 1750;

    Entity p = embody_as_player(reg, pool, id, l0);
    CHECK(p != entt::null);
    CHECK(pool.is_player(id));

    struct RideWitness { std::uint32_t v; };
    reg.emplace<RideWitness>(p, RideWitness{0xC0FFEEu});
    {
        Equipped& eq = reg.get_or_emplace<Equipped>(p);
        eq.at[slot_row(hand_slot(false))] = 3;
        eq.at[slot_row(hand_slot(true))] = 5;
        eq.at[slot_row(kTorsoSlot)] = 7;
    }
    auto membership = [&](Entity e) {
        std::vector<entt::id_type> ids;
        for (auto&& [tid, st] : reg.storage())
            if (st.contains(e)) ids.push_back(tid);
        std::sort(ids.begin(), ids.end());
        return ids;
    };
    const std::vector<entt::id_type> bodyBefore = membership(p);

    // Ride up: floor 0 -> 1. Same record, same body, now on layer 1.
    RideResult up = ride_elevator(reg, pool, registry, p, /*from=*/0, /*dir=*/+1,
                                  kArrivalCoord);
    CHECK(up.moved);
    CHECK(up.floor == 1);
    CHECK(up.layer == l1);
    CHECK(up.player == p);  // та же сущность: тело едет, а не пересоздаётся
    CHECK(reg.valid(p));
    CHECK(membership(p) == bodyBefore); // ни один компонент не пропал и не вырос
    CHECK(reg.all_of<RideWitness>(p) && reg.get<RideWitness>(p).v == 0xC0FFEEu);
    CHECK(equip_cell(reg.get<Equipped>(p), hand_slot(false)) == 3 &&
          equip_cell(reg.get<Equipped>(p), hand_slot(true)) == 5 &&
          equip_cell(reg.get<Equipped>(p), kTorsoSlot) == 7);
    p = up.player;
    CHECK(reg.get<NpcRef>(p).id == id);       // it is the very same record
    CHECK(reg.get<Transform>(p).layer == l1); // now on the destination layer
    CHECK(pool.is_player(id));                // still the player
    CHECK(pool.embodied(id));
    CHECK(pool.cx(id) == 40); // tangent coordinates kept
    CHECK(pool.cy(id) == 50);
    // Dropped onto the arrival storey ALONG the module's gravity axis.
    CHECK(pool.cz(id) == kArrivalCoord);

    // Ride up again: floor 2 is not loaded -> no-op, player untouched.
    RideResult none = ride_elevator(reg, pool, registry, p, /*from=*/1,
                                    /*dir=*/+1, kArrivalCoord);
    CHECK(!none.moved);
    CHECK(none.floor == 1);
    CHECK(none.player == p);
    CHECK(reg.valid(p));
    CHECK(reg.get<Transform>(p).layer == l1);

    // Ride back down: floor 1 -> 0.
    RideResult down = ride_elevator(reg, pool, registry, p, /*from=*/1,
                                    /*dir=*/-1, kArrivalCoord);
    CHECK(down.moved);
    CHECK(down.floor == 0);
    CHECK(down.layer == l0);
    p = down.player;
    CHECK(reg.get<NpcRef>(p).id == id);
    CHECK(reg.get<Transform>(p).layer == l0);
    CHECK(pool.is_player(id));
}

static void test_fast_travel() {
    World shaftWorld;
    generate_floor(shaftWorld, 0, floor_spec(FloorKind::Padic), 4242u);
    const MacroGrid& g = shaftWorld.grid();
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t cx = 0, cy = 0;
        fast_hub_cell(hub, cx, cy);
        const LiftEntrance e =
            lift_entrance(FloorKind::Padic, 0, hub, 4242u);
        // Кабина: шахта — воздух на storey входа, пол под ней — твердь.
        CHECK(g.cell(cx, cy, e.h) == kCellAir);
        CHECK(g.cell(cx, cy, e.h - 1) != kCellAir);
        CHECK(g.cell(cx, cy, wrap_macro(e.h + 1)) != kCellAir);
        // Кольцо на storey входа: ровно один проём, остальные 7 — стены.
        int airRing = 0;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                if (g.cell(static_cast<int>(cx) + dx,
                           static_cast<int>(cy) + dy, e.h) == kCellAir)
                    ++airRing;
            }
        CHECK(airRing == 1);
        // Столб замкнут по ВСЕМУ тору: вдали от входа — глухое кольцо
        // вокруг открытой шахты.
        const int zAway = wrap_macro(e.h + 40);
        CHECK(g.cell(cx, cy, zAway) == kCellAir);
        int solidAway = 0;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if ((dx != 0 || dy != 0) &&
                    g.cell(static_cast<int>(cx) + dx,
                           static_cast<int>(cy) + dy,
                           zAway) != kCellAir)
                    ++solidAway;
        CHECK(solidAway == 8);
    }
    std::printf("[shaft] %d closed lift pillars probed: cabin+ring+torus\n",
                kFastHubsPerFloor);
}

// Count records whose id is in [lo, hi) that are currently live ECS entities
// standing on `layer` — i.e. the crowd of one streamed floor.
static int live_on_layer(Registry& ecs, NpcId lo, NpcId hi, LayerId layer) {

    int n = 0;
    auto view = ecs.view<NpcRef, Transform>();
    for (auto e : view) {
        const NpcRef& ref = view.get<NpcRef>(e);
        const Transform& tr = view.get<Transform>(e);
        if (ref.id >= lo && ref.id < hi && tr.layer == layer) ++n;
    }
    return n;
}

// Defect 2 — apply_damage never destroys; finalize_deaths is the only place a
// life ends, and the event is published while the victim can still be read.
static void test_death_goes_through_one_finalizer() {
    LevelStack deathStack;
    deathStack.push_layer();
    NpcPool pool;
    pool.init();
    Registry reg;
    EventBus bus;
    bus.init();

    NpcId id = pool.spawn();
    pool.hp(id) = 10;
    Entity e = embody(reg, pool, id, 0);

    DamageResult r = apply_damage(reg, pool, e, 50, DamageChannel::Kinetic,
                                  entt::null);
    CHECK(r.lethal);
    // Tagged, not destroyed. This is what gives loot / quest / A-Life hooks a
    // chance to run — the reference's P0 was that they could be skipped.
    CHECK(reg.valid(e));
    CHECK(reg.all_of<Dead>(e));
    CHECK(pool.alive(id));        // the record is not killed until finalize either

    // A second hit on a corpse-in-waiting is a no-op, so a death cannot be
    // double-counted by two systems in the same tick.
    DamageResult again = apply_damage(reg, pool, e, 50, DamageChannel::Kinetic,
                                      entt::null);
    CHECK(!again.hit && again.applied == 0);

    CHECK(finalize_deaths(reg, deathStack, pool, bus, /*tick=*/7u) == 1);
    CHECK(reg.all_of<Corpse>(e));         // now it rests as a persistent corpse
    CHECK(!pool.alive(id));       // and the record is dead
    CHECK(pool.valid(id));        // but its id stays valid forever ([npcs.md])

    std::uint32_t died = 0;
    for (std::size_t i = 0; i < bus.size(); ++i) {
        const Event& ev = bus.events()[i];
        if (ev.type != EventType::NpcDied) continue;
        ++died;
        CHECK(ev.a == id);
        CHECK(ev.tick == 7u);
    }
    CHECK(died == 1);
    CHECK(finalize_deaths(reg, deathStack, pool, bus, 8u) == 0);   // idempotent
}

static void test_footsteps_from_physics() {
    NpcPool pool;
    pool.init();
    Registry reg;
    LevelStack stack;
    const LayerId layer = stack.push_layer();
    FloorSpec uniform{};
    uniform.name = "uniform";
    uniform.population = 4;
    for (std::size_t f = 0; f < kSocietyCount; ++f) uniform.factionMix[f] = 1;
    uniform.minAge = 1;
    uniform.maxAge = 100;
    seed_floor_from_spec(pool, 0, uniform, 3u);
    NoiseField nf;
    Entity bodies[4];
    for (int i = 0; i < 4; ++i) {
        bodies[i] = embody(reg, pool, static_cast<NpcId>(i), 0);
        CHECK(bodies[i] != entt::null);
        reg.get<GravityAffected>(bodies[i]).grounded = true;
        reg.emplace_or_replace<Velocity>(bodies[i],
                                         Velocity{vec3{2.0f, 0.0f, 0.0f}});
        const vec3 p = reg.get<Transform>(bodies[i]).pos;
        const vec3 h = reg.get<AABB>(bodies[i]).half;
        for (int dx = -1; dx <= 1; ++dx)
            put_cell(stack.layer(layer).grid(), stack.layer(layer).get_or_create_sub_material(), cell_of_metres(p.x) + dx, cell_of_metres(p.y),
                                                cell_of_metres(p.z - h.z - 0.5f * kVoxelSize),
                                                material_row("concrete"));
    }
    // Камера на первом теле: игрок обязан быть слышен ТЕМ ЖЕ законом.
    reg.emplace<Controller>(bodies[0]);

    auto steps_of = [&](std::uint32_t actor) {
        int n = 0;
        for (const Noise& s : nf.slot)
            if (s.id != 0 &&
                s.source == static_cast<std::uint8_t>(NoiseSource::Footstep) &&
                s.actor == actor)
                ++n;
        return n;
    };
    auto run = [&](std::uint64_t t0) {
        for (std::uint64_t t = 0; t < 64; ++t) {
            gait_step(reg, stack, layer, kSimDt);
            encumbrance_step(reg, pool, layer, kSimDt, t0 + t, &nf, &stack.layer(layer));
        }
    };

    run(0);
    for (std::uint32_t i = 0; i < 4; ++i)
        CHECK(steps_of(game::noise_actor_token(
                  static_cast<std::uint32_t>(entt::to_integral(bodies[i])))) >=
              1);

    // В воздухе — немота, у всех: прыжок и полёт не топают.
    noise_clear(nf);
    for (int i = 0; i < 4; ++i)
        reg.get<GravityAffected>(bodies[i]).grounded = false;
    run(100);
    CHECK(nf.live() == 0);

    // Стоящее на земле тело тоже немо: звук — от ДВИЖЕНИЯ, не от существования.
    for (int i = 0; i < 4; ++i) {
        reg.get<GravityAffected>(bodies[i]).grounded = true;
        reg.emplace_or_replace<Velocity>(bodies[i], Velocity{});
    }
    run(200);
    CHECK(nf.live() == 0);
}

static void test_grenade() {
    LevelStack stack;
    LayerId layer = stack.push_layer();
    generate_floor(stack.layer(layer), 1, floor_spec(FloorKind::Padic), 5u);
    for (int z = 20; z <= 24; ++z)
        for (int y = 16; y <= 24; ++y)
            for (int x = 16; x <= 30; ++x)
                stack.layer(layer).grid().clear_cell(x, y, z);
    for (int y = 16; y <= 24; ++y)
        for (int x = 16; x <= 30; ++x)
            put_cell(stack.layer(layer).grid(), stack.layer(layer).get_or_create_sub_material(), x, y, 19, material_row("concrete"));

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();

        SubVoxelAnchor anchor{};
        anchor.cx = 22;
        anchor.cy = 20;
        anchor.cz = 19;   // бетонный пол полой комнаты, построенный выше
        anchor.subX = 4;
        anchor.subY = 4;
        anchor.subZ = 7;
        anchor.face = 0;
        const PropId barrelId = prop_id_by_string("fuel_barrel");
        CHECK(prop_valid(barrelId));

        Entity shooter = reg.create();       // атрибуция — стрелявшему

        auto count_near = [&](const vec3& p, CellType mat) {
            int n = 0;
            const int pcx = cell_coord(p.x), pcy = cell_coord(p.y),
                      pcz = cell_coord(p.z);
            for (int dz = -1; dz <= 1; ++dz)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        for (int b = 0; b < kSubVoxels; ++b)
                            if (sub_material_at(stack.layer(layer), pcx + dx,
                                                pcy + dy, pcz + dz, b % kSubDim,
                                                (b / kSubDim) % kSubDim,
                                                b / (kSubDim * kSubDim)) == mat)
                                ++n;
            return n;
        };

        const vec3 boomPos{56.0f, 41.0f, 40.5f};
        SubVoxelAnchor boomAnchor = anchor;
        boomAnchor.cx = cell_coord(boomPos.x);
        Entity boomBarrel = spawn_prop_from_id(reg, stack.layer(layer), boomPos,
                                               boomAnchor, barrelId, layer);
        CHECK(reg.valid(boomBarrel));
        const PropDef& bd = prop_def(barrelId);
        reg.emplace<ChargeArmed>(
            boomBarrel, ChargeArmed{980u, shooter,
                                    static_cast<std::uint8_t>(
                                        DamageChannel::Kinetic)});
        const int fireBefore = count_near(boomPos, material_row("fire"));
        CarveProposalQueue boomCarves;
        std::vector<std::uint32_t> boomDirty;
        CHECK(charge_step(reg, pool, stack, layer, 980u, &boomCarves, nullptr,
                          nullptr, &bus, &boomDirty) == 1u);
        CHECK(!reg.valid(boomBarrel));
        CHECK(boomCarves.count == 1);
        CHECK(boomCarves.items[0].pourMat == material_row("fire"));
        CHECK(boomCarves.items[0].pourAtoms == prop_fill_atoms(bd));
        // До слива материи нет: продукт едет в предложении, а не в мире.
        CHECK(count_near(boomPos, material_row("fire")) == fireBefore);
        CarveScratch boomScratch;
        CarveResult boomRes;
        const CarveApplied ap = apply_carve_proposal(
            stack.layer(layer), boomCarves.items[0], boomScratch, boomRes,
            boomDirty);
        CHECK(ap.removed > 0);                       // воронка есть
        CHECK(ap.poured == static_cast<int>(prop_fill_atoms(bd)));
        const int fireAfter = count_near(boomPos, material_row("fire"));
        CHECK(fireAfter - fireBefore == static_cast<int>(prop_fill_atoms(bd)));
    }
}

static bool bucket_has(const NpcPool& pool, std::int16_t label, NpcId id) {
    for (NpcId x : pool.floor_bucket(label))
        if (x == id) return true;
    return false;
}

static void test_stream_migration_reembodies() {
    Registry ecs;
    const auto tower = std::make_unique<Tower>();
    NpcPool& pool = tower->pool;
    FloorRegistry& reg = tower->registry;
    LevelStack stack;
    FloorStreamer stream;
    stream.init(stack, tower->floors, /*keepRadius=*/0);
    world_birth(*tower, /*worldSeed=*/1234u);
    const int home = tower->floors.numbers[0];
    const int away = tower->floors.numbers[1];

    // A player parked on an unrelated layer so no crowd member is claimed as the
    // player (keeps the migration assertions about the crowd, not the camera).
    NpcId dummy = pool.spawn();
    pool.height_mm(dummy) = 1750;
    embody_as_player(ecs, pool, dummy, /*layer=*/999);
    NpcId playerId = dummy;

    const std::int16_t homeLabel = static_cast<std::int16_t>(home);
    const std::vector<NpcId> roster = pool.floor_bucket(homeLabel);
    const std::size_t pop = roster.size();
    CHECK(pop > 0);
    stream.ensure_loaded(stack, reg, ecs, pool, home, playerId);

    stream.unload(stack, reg, ecs, pool, home);
    std::size_t stillEmbodied = 0;
    for (NpcId id : roster) stillEmbodied += pool.embodied(id) ? 1u : 0u;
    CHECK(stillEmbodied == 0);

    NpcId newcomer = pool.spawn();
    pool.height_mm(newcomer) = 1700;
    pool.rpg(newcomer) = neutral_rpg(); pool.hp(newcomer) = 100;
    pool.set_floor(newcomer, homeLabel);
    NpcId emigrant = roster.front();
    pool.set_floor(emigrant, static_cast<std::int16_t>(away));

    CHECK(pool.floor_bucket(homeLabel).size() == pop);
    CHECK(bucket_has(pool, homeLabel, newcomer));
    CHECK(!bucket_has(pool, homeLabel, emigrant));

    LoadResult r2 = stream.ensure_loaded(stack, reg, ecs, pool, home, playerId);
    CHECK(r2.layer != kInvalidLayer);
    CHECK(pool.embodied(newcomer));
    CHECK(live_on_layer(ecs, newcomer, newcomer + 1, r2.layer) == 1);
    CHECK(!pool.embodied(emigrant));
    CHECK(live_on_layer(ecs, emigrant, emigrant + 1, r2.layer) == 0);
    CHECK(live_on_layer(ecs, 0, pool.count(), r2.layer) ==
          (int)pool.floor_bucket(homeLabel).size());
}

int main() {
    // Unbuffered stdio so redirected CI/agent runs show suite progress live
    // instead of looking hung at the first long suite (npcpool).
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    test_npc_ref_generation();
    test_floor_gen();
    test_elevator();
    test_fast_travel();
    test_death_goes_through_one_finalizer();
    test_footsteps_from_physics();
    test_grenade();
    test_shot_carves_updown();
    test_saveload_all();
    test_npcpool_all();
    test_chronicle_all();
    test_rpg_all();
    test_gravity_regimes_all();
    test_stream_migration_reembodies();
    test_props_game_all();

    std::printf("game_test: %d checks, %d failures\n", g_checks, g_fails);

    if (g_fails == 0) {
        std::printf(
            "game_test: all checks passed. If ctest reports this target FAILED, the pinned count\n"
            "           in CMakeLists.txt no longer matches the total above. A RISING count with\n"
            "           zero failures means tests were ADDED, not that a guard broke: update the\n"
            "           PASS_REGULAR_EXPRESSION to the number above and say so in the commit.\n"
            "           A FALLING count is the case that matters - it means a suite stopped\n"
            "           running, which is exactly what this pin exists to catch.\n");  // giga-check: allow — the English word "catch" inside a printf literal, not a handler; first use of the hatch, and it dates from the day check_source_rules stopped being blind past the first `[` in a file
    }
    return g_fails == 0 ? 0 : 1;
}
