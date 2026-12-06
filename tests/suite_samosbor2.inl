#include "core/tick.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/door.h"
#include "game/embody.h"
#include "game/floor_gen.h"
#include "game/mob_spawn.h"
#include "game/room.h"
#include "game/samosbor.h"
#include "game/wander.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/world.h"

namespace samosbor2_detail {

inline const int kTestGroundZ = giga::game::floor_ground_z();

inline giga::game::SamosborState active_state(giga::game::SamosborVariant v,
                                              std::uint16_t count) {
    giga::game::SamosborState st;
    st.phase = static_cast<std::uint8_t>(giga::game::SamosborPhase::Active);
    st.variant = static_cast<std::uint8_t>(v);
    st.activeMs = 60u * 1000u;
    st.phaseMs = 45u * 1000u;
    st.phaseTotalMs = 60u * 1000u;
    st.count = count;
    st.sealed = false;
    return st;
}

// The transition a caller sees on an ordinary mid-phase tick: nothing crossed.
inline giga::game::SamosborTransition quiet_tr() {
    return giga::game::SamosborTransition{};
}

inline float torus_dist(const giga::vec3& a, const giga::vec3& b) {
    const float dx = giga::wrap_delta_f(a.x, b.x, giga::kWorldExtent);
    const float dy = giga::wrap_delta_f(a.y, b.y, giga::kWorldExtent);
    const float dz = giga::wrap_delta_f(a.z, b.z, giga::kWorldExtent);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// A cell centre on the ground storey, which is where an anchor has to sit for the
// fog spawner's z-consistency test to have any legal candidates at all.
inline giga::vec3 ground_pos(int cx, int cy) {
    return giga::vec3{(static_cast<float>(cx) + 0.5f) * giga::kCellSize,
                      (static_cast<float>(cy) + 0.5f) * giga::kCellSize,
                      static_cast<float>(kTestGroundZ) * giga::kCellSize + 0.9f};
}

inline int annulus_air(const giga::World& w, int acx, int acy) {
    int n = 0;
    for (int dy = -giga::game::kThreatOuterRadiusCells;
         dy <= giga::game::kThreatOuterRadiusCells; ++dy)
        for (int dx = -giga::game::kThreatOuterRadiusCells;
             dx <= giga::game::kThreatOuterRadiusCells; ++dx) {
            const int r2 = dx * dx + dy * dy;
            if (r2 < giga::game::kThreatNearRadiusCells *
                         giga::game::kThreatNearRadiusCells)
                continue;
            if (r2 > giga::game::kThreatOuterRadiusCells *
                         giga::game::kThreatOuterRadiusCells)
                continue;
            if (w.grid().cell(acx + dx, acy + dy, kTestGroundZ) == giga::kCellAir) ++n;
        }
    return n;
}

} // namespace samosbor2_detail

static void test_samosbor2_all() {
    using namespace samosbor2_detail;

    { // ---- test_samosbor2_cadence_is_derived_from_the_tick ------------------
        static_assert(kFogSpawnPeriodTicks == 250u);
        static_assert(kFogSpawnPeriodTicks == 2u * static_cast<std::uint64_t>(kSimHz));

        CHECK(std::fabs(static_cast<float>(kSimStepMs) - kSimDt * 1000.0f) < 1e-4f);
        static_assert(kSimStepMs * kSimHz == 1000);
    }

    { // ---- test_samosbor2_ride_preserves_count ------------------------------
        constexpr std::uint32_t kSeed = 0x5A303B0Du;
        SamosborState st;
        samosbor_sync_floor(st, kSeed, 0, 0ull);
        CHECK(st.count == 0);

        // Survive five samosbors, the honest way: the count only moves on cycleEnded.
        st.count = 5;
        st.variant = static_cast<std::uint8_t>(SamosborVariant::Meat);
        st.sealed = true;

        const SamosborScheduleSample deepSample =
            samosbor_sample_at(kSeed, -50, kSamosborSlotTicks);
        SamosborState deep = st;
        samosbor_sync_floor(deep, kSeed, -50, kSamosborSlotTicks);
        CHECK(deep.count == 5);                 // the ride carries progression
        CHECK(deep.phase == static_cast<std::uint8_t>(SamosborPhase::Idle));
        CHECK(!deep.sealed);                    // a fresh cycle, not the old one
        CHECK(!samosbor_active(deep));
        CHECK(deep.phaseMs >= kSamosborMinIdleMs);
        CHECK(deep.phaseMs <=
              (deepSample.phaseEndTick - kSamosborSlotTicks) *
                  static_cast<std::uint64_t>(kSimStepMs));

        std::uint32_t deepActive = 0, surfActive = 0;
        std::uint64_t deepIdleSum = 0, surfIdleSum = 0;
        std::uint32_t deepIdleN = 0, surfIdleN = 0;
        std::uint32_t surfMaxIdleMs = 0;
        bool carried = true;
        SamosborState walk = st;
        for (int i = 0; i < 256; ++i) {
            const int z = (i % 2 == 0) ? -50 : 0;
            const std::uint32_t seed = kSeed + static_cast<std::uint32_t>(i) * 7919u;
            const std::uint64_t tick =
                kSamosborSlotTicks * (1ull + static_cast<std::uint64_t>(i)) +
                static_cast<std::uint64_t>(i) * 1009ull;
            samosbor_sync_floor(walk, seed, z, tick);
            if (walk.count != 5) carried = false;
            if (samosbor_active(walk)) {
                if (z == -50) ++deepActive;
                else ++surfActive;
            }
            if (walk.phase == static_cast<std::uint8_t>(SamosborPhase::Idle)) {
                if (z == -50) {
                    deepIdleSum += walk.phaseTotalMs;
                    ++deepIdleN;
                } else {
                    surfIdleSum += walk.phaseTotalMs;
                    ++surfIdleN;
                    if (walk.phaseTotalMs > surfMaxIdleMs)
                        surfMaxIdleMs = walk.phaseTotalMs;
                }
            }
        }
        CHECK(carried);
        CHECK(deepActive > surfActive * 5u);
        CHECK(surfIdleN > 0u);
        CHECK(surfMaxIdleMs > 21u * 60u * 1000u);
        if (deepIdleN > 0u)
            CHECK(surfIdleSum / surfIdleN > (deepIdleSum / deepIdleN) * 3u);
    }

    { // ---- test_samosbor2_kind_gate_excludes_at_count_zero ------------------
        const MobDef& guard = mob_def(MobKind::Safeguard);
        CHECK(guard.minSamosbor == 7);
        CHECK(!samosbor_allows_kind(guard, 0));
        CHECK(!samosbor_allows_kind(guard, 6));
        CHECK(samosbor_allows_kind(guard, 7));
        CHECK(samosbor_allows_kind(guard, 8));

        // The 99 sentinel means never, within any reachable count.
        CHECK(!samosbor_allows_kind(mob_def(MobKind::Creator), 98));
        CHECK(mob_def(MobKind::Creator).minSamosbor == 99);
    }

    { // ---- test_samosbor2_fog_roster_relaxation -----------------------------
        CHECK(mob_def(MobKind::Sculpture).spawnWeightX10 == 1);
        CHECK(mob_def(MobKind::Sculpture).minSamosbor == 2);

        const FogRoster deep0 = samosbor_fog_roster(-50, 0);
        CHECK(deep0.n == 3u);
        CHECK(deep0.effCount == 2);
        CHECK(deep0.relaxed);
        CHECK(deep0.total > 0u);
        CHECK(deep0.total == deep0.cumWeight[deep0.n - 1u]);

        const FogRoster deep1 = samosbor_fog_roster(-50, 1);
        CHECK(deep1.n == 3u);
        CHECK(deep1.effCount == 2);
        CHECK(deep1.relaxed);

        // At the floor's own minimum the gate stops being relaxed and starts being
        // the gate. Same roster, different reason — which is the point.
        const FogRoster deep2 = samosbor_fog_roster(-50, 2);
        CHECK(deep2.n == 3u);
        CHECK(deep2.effCount == 2);
        CHECK(!deep2.relaxed);

        CHECK(samosbor_fog_roster(-50, 3).n == 9u);
        CHECK(samosbor_fog_roster(-50, 4).n == 14u);
        CHECK(samosbor_fog_roster(-50, 5).n == 15u);
        CHECK(samosbor_fog_roster(-50, 7).n == 16u);
        CHECK(samosbor_fog_roster(-50, 99).n == 16u);   // the whole habitat roster

        auto roster_has = [](const FogRoster& r, MobKind k) {
            for (std::uint32_t i = 0; i < r.n; ++i)
                if (r.kind[i] == static_cast<std::uint8_t>(k)) return true;
            return false;
        };
        CHECK(!roster_has(deep0, MobKind::Safeguard));
        CHECK(roster_has(samosbor_fog_roster(-50, 7), MobKind::Safeguard));
        // The two kinds a fresh run at ZMinus50 actually gets.
        CHECK(roster_has(deep0, MobKind::Shadow));
        CHECK(roster_has(deep0, MobKind::TonkayaTen));
        // CREATOR is habitat-legal at ZMinus50 and must never appear: spawn weight 0
        // means hand-placed, and the weight filter runs before the unlock.
        CHECK(!roster_has(samosbor_fog_roster(-50, 99), MobKind::Creator));
        CHECK(roster_has(samosbor_fog_roster(-50, 99), MobKind::Sculpture));

        const int kAnchors[] = {-50, -36, -26, 0, 14, 30};
        bool monotone = true;
        bool neverEmpty = true;
        for (int z : kAnchors) {
            std::uint32_t prev = 0;
            for (int c = 0; c <= 8; ++c) {
                const FogRoster r = samosbor_fog_roster(z, static_cast<std::uint16_t>(c));
                if (r.n < prev) monotone = false;
                if (r.n == 0u) neverEmpty = false;
                prev = r.n;
            }
        }
        CHECK(monotone);
        CHECK(neverEmpty);

        const FogRoster mid0 = samosbor_fog_roster(-26, 0);
        CHECK(mid0.n == 1u);
        CHECK(mid0.effCount == 0);
        CHECK(!mid0.relaxed);
        CHECK(roster_has(mid0, MobKind::Betonoed));
        // 41, was 42: the legacy-content purge removed one kind from this band.
        CHECK(samosbor_fog_roster(-26, 99).n == 41u);
        CHECK(samosbor_fog_roster(-36, 0).n == 4u);
        CHECK(samosbor_fog_roster(-36, 99).n == 29u);
        CHECK(samosbor_fog_roster(0, 0).n == 12u);
        CHECK(samosbor_fog_roster(0, 0).effCount == 1);
        CHECK(samosbor_fog_roster(0, 99).n == 42u);
        CHECK(samosbor_fog_roster(14, 0).n == 10u);
        CHECK(samosbor_fog_roster(30, 0).n == 2u);
    }

    { // ---- test_samosbor2_fog_tick_gates ------------------------------------
        // Everything that must make the tick a no-op, so the one call site in
        // main.cpp can be unconditional.
        World w;
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        generate_floor(w, -50, spec, 11u);
        const std::uint8_t danger = danger_for_hostility(spec.hostility);
        CHECK(danger == 5);                        // Derelict is the high-risk floor
        CHECK(danger >= kFogHighRiskDanger);

        Registry reg;
        const LayerId layer = 0;
        const vec3 anchor = ground_pos(64, 64);    // centre cell, ground storey
        CHECK(annulus_air(w, 64, 64) > 200);

        // 1. Not Active -> nothing, and no census either. The Idle/Warning/Aftermath
        //    phases are 100% of a surface floor's wall clock minus 1.6%.
        SamosborState idle;
        const FogTickReport off =
            samosbor_fog_tick_at(reg, w, idle, quiet_tr(), layer, anchor, -50, danger,
                                 kFogSpawnPeriodTicks);
        CHECK(!off.censused);
        CHECK(off.spawned == 0u);
        CHECK(off.despawned == 0u);

        // 2. Active but off cadence -> nothing, and again no O(n) sweep. This is 249
        //    of every 250 ticks, so it is the branch that actually runs.
        const SamosborState act = active_state(SamosborVariant::Classic, 0);
        const FogTickReport skipped = samosbor_fog_tick_at(
            reg, w, act, quiet_tr(), layer, anchor, -50, danger,
            kFogSpawnPeriodTicks + 1u);
        CHECK(!skipped.censused);
        CHECK(skipped.spawned == 0u);

        SamosborTransition began;
        began.changed = true;
        began.steps = 1;
        began.activeBegan = true;
        began.to = static_cast<std::uint8_t>(SamosborPhase::Active);
        const FogTickReport forced = samosbor_fog_tick_at(
            reg, w, act, began, layer, anchor, -50, danger,
            kFogSpawnPeriodTicks + 1u);
        CHECK(forced.censused);
        CHECK(forced.target == 7);                 // lerp(3,7,1.0) * classic 1.00
        CHECK(forced.rosterN == 3);
        CHECK(forced.effCount == 2);
        CHECK(forced.relaxed);

        // 4. An invalid anchor is a no-op rather than a crash, so main.cpp needs no
        //    reg.valid(player) guard around the call.
        const FogTickReport noAnchor =
            samosbor_fog_tick(reg, w, act, began, layer, entt::null, -50, danger,
                              kFogSpawnPeriodTicks);
        CHECK(noAnchor.spawned == 0u);
        CHECK(!noAnchor.censused);
    }

    { // ---- test_samosbor2_below_target_spawns_at_target_does_not ------------
        World w;
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        generate_floor(w, -50, spec, 11u);
        const std::uint8_t danger = danger_for_hostility(spec.hostility);
        const SamosborState act = active_state(SamosborVariant::Classic, 0);
        const LayerId layer = 0;
        const vec3 anchor = ground_pos(64, 64);
        CHECK(annulus_air(w, 64, 64) > 200);
        const std::uint8_t target = samosbor_threat_target(-50, SamosborVariant::Classic,
                                                           danger >= kFogHighRiskDanger);
        CHECK(target == 7);

        {
            Registry reg;
            for (int i = 0; i < 7; ++i) {
                Entity e = reg.create();
                Transform tr;
                // 30 m out: inside the 40 m outer radius, outside the 24 m near one,
                // so withinNear stays 0 and the near brake cannot be what refuses.
                tr.pos = vec3{anchor.x + static_cast<float>(i) * 0.1f, anchor.y + 30.0f,
                              anchor.z};
                tr.layer = layer;
                reg.emplace<Transform>(e, tr);
                reg.emplace<MobRef>(e, MobRef{0, 1, 10, 10});
            }
            const FogTickReport full = samosbor_fog_tick_at(
                reg, w, act, quiet_tr(), layer, anchor, -50, danger,
                kFogSpawnPeriodTicks);
            CHECK(full.censused);
            CHECK(full.census.withinOuter == 7);
            CHECK(full.census.withinNear == 0);
            CHECK(full.headroom > 0);          // the back-off would have allowed more
            CHECK(full.wanted == 0);           // demand is what refuses
            CHECK(full.spawned == 0u);
            CHECK(count_layer_fog_mobs(reg, layer) == 0u);
        }

        // --- BELOW the target: three hostiles at 30 m leaves demand 4 and headroom
        //     min(10-3, 4-0) = 4, so the tick spawns.
        {
            Registry reg;
            for (int i = 0; i < 3; ++i) {
                Entity e = reg.create();
                Transform tr;
                tr.pos = vec3{anchor.x + static_cast<float>(i) * 0.1f, anchor.y + 30.0f,
                              anchor.z};
                tr.layer = layer;
                reg.emplace<Transform>(e, tr);
                reg.emplace<MobRef>(e, MobRef{0, 1, 10, 10});
            }
            const FogTickReport open = samosbor_fog_tick_at(
                reg, w, act, quiet_tr(), layer, anchor, -50, danger,
                kFogSpawnPeriodTicks);
            CHECK(open.census.withinOuter == 3);
            CHECK(open.headroom == 4);
            CHECK(open.wanted == 4);
            CHECK(open.spawned > 0u);
            CHECK(open.spawned <= 4u);
            CHECK(count_layer_fog_mobs(reg, layer) == open.spawned);

            std::vector<Entity> fogHeads;
            for (auto e : reg.view<const FogSpawn>()) fogHeads.push_back(e);
            CHECK(static_cast<std::uint32_t>(fogHeads.size()) == open.spawned);

            bool wholeMob = true;
            bool inAnnulus = true;
            bool steered = true;
            for (Entity e : fogHeads) {
                if (!reg.all_of<Transform, Velocity, AABB, Renderable, MobRef,
                                Acting>(e))
                    wholeMob = false;
                const MobRef& m = reg.get<const MobRef>(e);
                if (m.pack != 0) wholeMob = false;          // fog arrivals walk alone
                if (m.maxHp <= 0 || m.hp != m.maxHp) wholeMob = false;
                const float d = torus_dist(anchor, reg.get<const Transform>(e).pos);
                if (d < kThreatNearRadiusM - 0.01f) inAnnulus = false;
                if (d > kThreatOuterRadiusM + 0.01f) inAnnulus = false;
                if (!has_flag(kMobTable[m.kind].aiFlags, AiFlag::Immobile) &&
                    !reg.all_of<WanderTarget>(e))
                    steered = false;
            }
            CHECK(wholeMob);
            CHECK(inAnnulus);
            CHECK(steered);

            const ThreatCensus after = samosbor_census(reg, layer, anchor);
            CHECK(static_cast<std::uint32_t>(after.withinOuter) == 3u + open.spawned);

            // Run the cadence forward and the population CONVERGES on the target
            // rather than oscillating around it or climbing past it.
            std::uint32_t maxSeen = after.withinOuter;
            for (std::uint32_t k = 2; k <= 40; ++k) {
                const FogTickReport rep = samosbor_fog_tick_at(
                    reg, w, act, quiet_tr(), layer, anchor, -50, danger,
                    kFogSpawnPeriodTicks * k);
                if (static_cast<std::uint32_t>(rep.census.withinOuter) > maxSeen)
                    maxSeen = rep.census.withinOuter;
            }
            const ThreatCensus settled = samosbor_census(reg, layer, anchor);
            CHECK(settled.withinOuter == target);
            CHECK(maxSeen <= static_cast<std::uint32_t>(target));
            CHECK(count_layer_fog_mobs(reg, layer) ==
                  static_cast<std::uint32_t>(target) - 3u);
            // And once settled it stays settled: the next tick is a pure no-op.
            const FogTickReport quiet = samosbor_fog_tick_at(
                reg, w, act, quiet_tr(), layer, anchor, -50, danger,
                kFogSpawnPeriodTicks * 41u);
            CHECK(quiet.wanted == 0);
            CHECK(quiet.spawned == 0u);
        }
    }

    { // ---- test_samosbor2_fog_population_is_bounded_by_the_phase ------------
        World w;
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        generate_floor(w, -50, spec, 11u);
        const std::uint8_t danger = danger_for_hostility(spec.hostility);
        const LayerId layer = 0;

        Registry reg;
        rooms_declare(reg.ctx().emplace<FloorRooms>(), -50, spec, 11u);
        // A real floor population underneath, capped, so the despawn has something
        // it must NOT touch.
        const std::uint32_t floorHeads =
            spawn_floor_mobs(reg, w, -50, danger, layer, /*seed=*/77u,
                             /*tick=*/0, /*cap=*/24u);
        CHECK(floorHeads > 0u);
        CHECK(count_layer_fog_mobs(reg, layer) == 0u);

        vec3 anchor{0.0f, 0.0f, 0.0f};
        bool haveAnchor = false;
        for (int cy = 4; cy < kMacroDim && !haveAnchor; cy += 9)
            for (int cx = 4; cx < kMacroDim && !haveAnchor; cx += 9) {
                const vec3 p = ground_pos(cx, cy);
                if (samosbor_census(reg, layer, p).withinOuter != 0) continue;
                if (annulus_air(w, cx, cy) <= 200) continue;
                anchor = p;
                haveAnchor = true;
            }
        CHECK(haveAnchor);

        const SamosborState act = active_state(SamosborVariant::Classic, 3);
        std::uint32_t added = 0;
        for (std::uint32_t k = 1; k <= 20; ++k)
            added += samosbor_fog_tick_at(reg, w, act, quiet_tr(), layer, anchor, -50,
                                          danger, kFogSpawnPeriodTicks * k)
                         .spawned;
        CHECK(added > 0u);
        CHECK(count_layer_fog_mobs(reg, layer) == added);
        CHECK(count_layer_mobs(reg, layer) == floorHeads + added);

        // activeEnded despawns the fog population and only the fog population.
        SamosborTransition ended;
        ended.changed = true;
        ended.steps = 1;
        ended.activeEnded = true;
        SamosborState after = act;
        after.phase = static_cast<std::uint8_t>(SamosborPhase::Aftermath);
        const FogTickReport cleared = samosbor_fog_tick_at(
            reg, w, after, ended, layer, anchor, -50, danger,
            kFogSpawnPeriodTicks * 21u);
        CHECK(cleared.despawned == added);
        CHECK(cleared.spawned == 0u);
        CHECK(count_layer_fog_mobs(reg, layer) == 0u);
        CHECK(count_layer_mobs(reg, layer) == floorHeads);

        for (std::uint32_t k = 30; k <= 34; ++k)
            samosbor_fog_tick_at(reg, w, act, quiet_tr(), layer, anchor, -50, danger,
                                 kFogSpawnPeriodTicks * k);
        const std::uint32_t stragglers = count_layer_fog_mobs(reg, layer);
        CHECK(stragglers > 0u);

        SamosborTransition warned;
        warned.changed = true;
        warned.steps = 1;
        warned.warningBegan = true;
        SamosborState warning = act;
        warning.phase = static_cast<std::uint8_t>(SamosborPhase::Warning);
        const FogTickReport swept = samosbor_fog_tick_at(
            reg, w, warning, warned, layer, anchor, -50, danger,
            kFogSpawnPeriodTicks * 40u);
        CHECK(swept.despawned == stragglers);
        CHECK(swept.spawned == 0u);
        CHECK(!swept.censused);                     // Warning is not Active
        CHECK(count_layer_fog_mobs(reg, layer) == 0u);
        CHECK(count_layer_mobs(reg, layer) == floorHeads);
    }

    { // ---- test_samosbor2_unsheltered_damage_is_still_one_shot --------------
        constexpr std::uint32_t kSeed = 0xA5A5A5A5u;
        SamosborState st;
        samosbor_sync_floor(st, kSeed, -50, 0ull);
        std::uint32_t seals = 0;
        std::uint32_t cycles = 0;
        std::int32_t billed = 0;
        const std::uint64_t steps = static_cast<std::uint64_t>(40 * 60) *
                                    static_cast<std::uint64_t>(kSimHz);
        for (std::uint64_t t = 0; t < steps; ++t) {
            const SamosborTransition tr =
                samosbor_step_floor(st, kSeed, -50, t, t + 1ull);
            if (tr.sealed) {
                ++seals;
                billed += samosbor_unsheltered_pressure(
                              static_cast<SamosborVariant>(st.variant))
                              .hpDamage;
            }
            if (tr.cycleEnded) ++cycles;
        }
        CHECK(cycles >= 1u);
        // One seal per cycle, plus at most the in-progress one.
        CHECK(seals >= cycles);
        CHECK(seals <= cycles + 1u);
        CHECK(billed == static_cast<std::int32_t>(seals) * kSamosborUnshelteredHp);
        // The separation. A DoT over the same 40 minutes bills
        // 0.9375 * 300000 * 4 = 1,125,000 HP.
        CHECK(billed < 100);
        CHECK(billed > 0);
        // The accessor agrees with the constants it fronts, so replacing the raw
        // constant at the call site changed nothing but the number's owner.
        const SamosborPressure p = samosbor_unsheltered_pressure(SamosborVariant::Meat);
        CHECK(p.hpDamage == kSamosborUnshelteredHp);
        CHECK(p.psiDamage == kSamosborUnshelteredPsi);
        CHECK(p.fogRadiusCells == kSamosborFogRadiusCells);
    }

    {
        constexpr std::uint32_t kSeed = 0x5A303B0Du;
        const int kFloorZ = -50;
        SamosborScheduleSample waveSample{};
        for (std::uint64_t t = 0; t < 2000000ull; t += 200ull) {
            const SamosborScheduleSample probe =
                samosbor_sample_at(kSeed, kFloorZ, t);
            if (probe.hasWave) {
                waveSample = probe;
                break;
            }
        }
        CHECK(waveSample.hasWave);
        CHECK(waveSample.waveStartTick < waveSample.activeStartTick);
        CHECK(waveSample.activeStartTick <= waveSample.sealTick);
        CHECK(waveSample.sealTick <= waveSample.activeEndTick);
        CHECK(waveSample.activeEndTick < waveSample.cycleEndTick);

        const SamosborScheduleSample repeat =
            samosbor_sample_at(kSeed, kFloorZ, waveSample.sealTick);
        CHECK(repeat.slot == waveSample.slot);
        CHECK(repeat.sealTick == waveSample.sealTick);
        CHECK(repeat.variant == waveSample.variant);

        SamosborState stA;
        const std::uint64_t tStart =
            waveSample.waveStartTick > 10ull ? waveSample.waveStartTick - 10ull : 0ull;
        samosbor_sync_floor(stA, kSeed, kFloorZ, tStart);
        const SamosborTransition trWarn = samosbor_step_floor(
            stA, kSeed, kFloorZ, tStart, waveSample.waveStartTick);
        CHECK(trWarn.warningBegan);
        const SamosborTransition trSeal = samosbor_step_floor(
            stA, kSeed, kFloorZ, waveSample.waveStartTick, waveSample.sealTick);
        CHECK(trSeal.activeBegan);
        CHECK(trSeal.sealed);
        CHECK(stA.sealed);

        SamosborState stSync;
        samosbor_sync_floor(stSync, kSeed, kFloorZ, waveSample.sealTick);
        CHECK(stSync.phase == stA.phase);
        CHECK(stSync.variant == stA.variant);
        CHECK(stSync.sealed == stA.sealed);

        const SamosborTransition trEnd = samosbor_step_floor(
            stA, kSeed, kFloorZ, waveSample.sealTick, waveSample.cycleEndTick);
        CHECK(trEnd.activeEnded);
        CHECK(trEnd.cycleEnded);
        CHECK(stA.count == 1u);
    }

    {
        LevelStack stack;
        const LayerId layer = stack.push_layer();
        World& w = stack.layer(layer);
        Registry reg;
        NpcPool pool;
        pool.init();
        FloorRooms rooms;
        rooms_reset(rooms);

        const RoomBox box{20u, 20u, static_cast<std::uint8_t>(kTestGroundZ), 4u, 4u, 1u};
        const RoomId hermId = room_declare(rooms, &box, 1, kRoomTagHermetic, 0u);
        const RoomBox openBox{30u, 20u, static_cast<std::uint8_t>(kTestGroundZ), 4u, 4u, 1u};
        const RoomId plainId = room_declare(rooms, &openBox, 1, 0u, 0u);
        CHECK(hermId != kNoRoom);
        CHECK(plainId != kNoRoom);

        SubMask full;
        for (int b = 0; b < kSubVoxels; ++b) full.set(b);
        MaskGroup door;
        door.props = kMaskDoor;
        door.mat = kMatDoorSteel;
        door.mechanism = 0u;
        door.cells.push_back(MaskCell{
            static_cast<std::uint32_t>(macro_index(19, 22, kTestGroundZ)),
            full});
        std::vector<std::uint32_t> dirty;
        CHECK(door_close(w, door, reg, layer, dirty));
        CHECK(door_closed(w, door));

        const std::span<const MaskGroup> doors(&door, 1);
        CHECK(room_hermetic_sealed(w, rooms, doors, &door_closed, hermId));
        CHECK(!room_hermetic_sealed(w, rooms, doors, &door_closed, plainId));

        const vec3 insideHerm = ground_pos(22, 22);
        const vec3 insidePlain = ground_pos(32, 22);
        CHECK(body_is_sheltered(w, rooms, doors, {}, &door_closed, insideHerm));
        CHECK(!body_is_sheltered(w, rooms, doors, {}, &door_closed, insidePlain));

        const NpcId residentId = pool.spawn();
        CHECK(residentId != kInvalidNpc);
        pool.hp(residentId) = 100;
        const Entity e = embody(reg, pool, residentId, layer);
        CHECK(e != entt::null);
        reg.get<Transform>(e).pos = insideHerm;
        const std::int16_t hpBefore = pool.hp(residentId);

        const SamosborSealReport safeRep = samosbor_apply_seal(
            reg, pool, w, rooms, doors, {}, &door_closed, layer,
            SamosborVariant::Classic, 100ull);
        CHECK(safeRep.tested == 1u);
        CHECK(safeRep.sheltered == 1u);
        CHECK(safeRep.hit == 0u);

        door_open(w, door, dirty);
        CHECK(!door_closed(w, door));
        CHECK(!room_hermetic_sealed(w, rooms, doors, &door_closed, hermId));
        CHECK(!body_is_sheltered(w, rooms, doors, {}, &door_closed, insideHerm));

        const SamosborSealReport hitRep = samosbor_apply_seal(
            reg, pool, w, rooms, doors, {}, &door_closed, layer,
            SamosborVariant::Classic, 101ull);
        CHECK(hitRep.tested == 1u);
        CHECK(hitRep.sheltered == 0u);
        CHECK(hitRep.hit == 1u);
        CHECK(pool.hp(residentId) < hpBefore);
    }
}
