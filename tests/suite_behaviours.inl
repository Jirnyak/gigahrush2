#include "core/watch.h"
#include "game/ai.h"
#include "game/hunt.h"
#include "game/look.h"
#include "game/mob_behaviour.h"
#include "game/mob_spawn.h"
#include "game/wander.h"
#include "world/field.h"
#include "world/macro_grid.h"
#include "world/nav.h"

namespace behaviours_detail {

// A mob's own table speed in m/s — the denominator every ratio below divides by.
inline float table_speed(MobKind k) {
    return static_cast<float>(kMobTable[static_cast<std::size_t>(k)].speedMmps) *
           0.001f;
}

inline float flat_speed(const Velocity& v) {
    return std::sqrt(v.v.x * v.v.x + v.v.y * v.v.y);
}

inline bool near_eq(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

// A mob at `pos` on `layer`, ready for wander_init. Level 1 so nothing is HP-scaled;
// the steering pass reads only kind and pack.
inline Entity spawn_at(Registry& reg, LayerId layer, MobKind k, const vec3& pos) {
    const Entity e = reg.create();
    Transform tr;
    tr.pos = pos;
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{});
    reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(k), 1, 100, 100});
    reg.emplace<Acting>(e, Acting{});
    return e;
}

inline Entity spawn_viewer(Registry& reg, LayerId layer, const vec3& pos) {
    const Entity e = reg.create();
    Transform tr;
    tr.pos = pos;
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{});
    reg.emplace<CameraTag>(e, CameraTag{});
    return e;
}

inline Entity spawn_looker(Registry& reg, LayerId layer, const vec3& pos,
                           NpcId id, const vec3& lookDir) {
    const Entity e = reg.create();
    Transform tr;
    tr.pos = pos;
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{});
    reg.emplace<NpcRef>(e, NpcRef{id});
    reg.emplace<Look>(e, Look{lookDir});
    return e;
}

inline float vec_len(const vec3& v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline void steer_tick(Registry& reg, const MacroGrid& grid, NpcPool& pool,
                       const ZoneNav& zn, LayerId layer, std::uint64_t t) {
    const LookTick lt = look_step(reg, layer, steer_frame_of(nullptr), 0);
    CHECK(lt.moved + lt.held + lt.human == lt.bodies);
    CHECK(lt.born <= lt.bodies);
    (void)gaze_lock_step(reg, pool, layer, t);
    wander_step(reg, grid, pool, zn, layer, t);
    const GuideTick gt = guide_step(reg, zn, layer, t, nullptr, nullptr);
    CHECK(gt.bogus == 0u);
    CHECK(gt.unresolved == 0u);
    CHECK(gt.foreign == 0u);
}

inline std::uint64_t licensed_epoch_start(std::uint32_t mobId) {
    for (std::uint64_t t = 1; t < kHuntEpochTicks * 4096u; ++t)
        if (!mob_hunts_npcs(mobId, t - 1) && mob_hunts_npcs(mobId, t)) return t;
    return 0;
}

} // namespace behaviours_detail

static void test_wall_probe(MacroGrid& grid) {
    // Клетка (50,50,50) далеко от арены блоков ниже (те живут у (100,110)).
    const vec3 at{101.0f, 101.0f, 101.0f}; // центр клетки (50,50,50)
    CHECK(!body_wall_adjacent(grid, at)); // пустота — стен нет

    // Панель в один субвоксель у ближней грани соседа +x. Тип клетки НЕ
    // ставится — по старому закону она «воздух» и стены не было вовсе.
    for (int sy = 0; sy < kSubDim; ++sy)
        for (int sz = 0; sz < kSubDim; ++sz)
            grid.mask(51, 50, 50).set(sub_bit(0, sy, sz));
    CHECK(body_wall_adjacent(grid, at));
    grid.mask(51, 50, 50).clear_all();

    // Колонна в ДАЛЬНЕЙ половине типизированной клетки-соседа: старый закон
    // читал тип и кричал «стена», хотя до материи 1.5 м и тело проходит.
    grid.set_cell(51, 50, 50, kMatConcrete);
    for (int sy = 0; sy < kSubDim; ++sy)
        for (int sz = 0; sz < kSubDim; ++sz) {
            grid.mask(51, 50, 50).set(sub_bit(6, sy, sz));
            grid.mask(51, 50, 50).set(sub_bit(7, sy, sz));
        }
    CHECK(!body_wall_adjacent(grid, at));
    grid.mask(51, 50, 50).clear_all();
    grid.set_cell(51, 50, 50, kCellAir);
    std::printf("[behaviours] проба стены: панель видна, дальняя колонна — нет\n");
}

static void test_behaviours_all() {
    using namespace behaviours_detail;

    const LayerId layer = 0;

    MacroGrid grid;
    grid.fill_cell(56, 50, 1, kMatConcrete);   // the ONE wall in the arena

    test_wall_probe(grid); // прибирает за собой — арена блоков не задета

    ZoneNav zn;
    zone_fixture::arm_zones_one(zn);
    CHECK(zn.built());               // иначе wander_step вернётся на первой строке
    // И идти ОТСЮДА некуда: таблица знает одну зону, соседок у неё ноль.
    CHECK(zone_of_body(zn, 50, 55, 1) == static_cast<RoomId>(1));
    CHECK(zone_walk_dir(zn, 1, 1, 50, 55, 1, 2) == kZoneFlowNone);

    NpcPool pool;
    pool.init();

    CHECK(grid.cell(56, 50, 1) != kCellAir);
    CHECK(grid.cell(55, 50, 1) == kCellAir);   // where the braced mobs stand
    CHECK(grid.cell(54, 50, 1) == kCellAir);
    CHECK(grid.cell(55, 51, 1) == kCellAir);
    CHECK(grid.cell(55, 49, 1) == kCellAir);
    CHECK(grid.cell(50, 55, 1) == kCellAir);   // where the open mobs stand
    CHECK(grid.cell(51, 55, 1) == kCellAir);
    CHECK(grid.cell(49, 55, 1) == kCellAir);
    CHECK(grid.cell(50, 56, 1) == kCellAir);
    CHECK(grid.cell(50, 54, 1) == kCellAir);

    const vec3 viewerAt{100.0f, 100.0f, 3.0f};
    const vec3 bracedAt{110.0f, 100.0f, 3.0f};   // cell 55,50,1 — wall on +x
    const vec3 openAt{100.0f, 110.0f, 3.0f};     // cell 50,55,1 — air on all four

    CHECK(near_eq(bracedAt.x - viewerAt.x, 10.0f));
    CHECK(near_eq(openAt.y - viewerAt.y, 10.0f));

    {
        const MobDef& rebar = mob_def(MobKind::Rebar);
        CHECK(rebar.behaviour == static_cast<std::uint8_t>(MobBehaviour::DebrisLurker));
        // Арматура carries BOTH, which is the whole reason `MoveMult::claimed` exists.
        CHECK(has_flag(rebar.aiFlags, AiFlag::WallBias));

        const MobDef& panelnik = mob_def(MobKind::Panelnik);
        CHECK(panelnik.behaviour == static_cast<std::uint8_t>(MobBehaviour::WallBrace));
        // ...and Панельник carries NEITHER shared wall flag, so before wave 2 it got
        // exactly x1.0 in both states.
        CHECK(!has_flag(panelnik.aiFlags, AiFlag::WallBias));
        CHECK(panelnik.meleeReachMm == 2320);
        CHECK(mob_def(MobKind::Sborka).meleeReachMm == 2400);

        const MobDef& carpet = mob_def(MobKind::SporeCarpet);
        CHECK(carpet.behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::LurkingFurniture));
        // Not Immobile: speed 1.64, so it really does appear in wander_step's view and
        // "it did not move" is a decision rather than a missing component.
        CHECK(!has_flag(carpet.aiFlags, AiFlag::Immobile));
        CHECK(carpet.speedMmps == 1640);

        // Тварь is a PLAIN kind that carries WallBias — the control that separates
        // "the behaviour took precedence" from "the flag stopped working".
        const MobDef& tvar = mob_def(MobKind::Tvar);
        CHECK(tvar.behaviour == static_cast<std::uint8_t>(MobBehaviour::Plain));
        CHECK(has_flag(tvar.aiFlags, AiFlag::WallBias));

        // The radius kinds, and that they are mobile enough to observe.
        CHECK(mob_def(MobKind::Pechateed).behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::DocumentHunter));
        CHECK(mob_def(MobKind::Kontorshchik).behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::DocumentScent));
        CHECK(mob_def(MobKind::Protokolnik).behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::ProtocolPressure));
        CHECK(mob_def(MobKind::Lishennyy).behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::LightFollower));
        CHECK(mob_def(MobKind::PomoynyRoy).behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::GarbageSurround));
        CHECK(mob_def(MobKind::Sborka).behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::Plain));

        // Wave 3's four carriers, and that each is mobile enough to observe.
        const MobDef& tresk = mob_def(MobKind::Treskotnik);
        CHECK(tresk.behaviour == static_cast<std::uint8_t>(MobBehaviour::FractureSprint));
        CHECK(!has_flag(tresk.aiFlags, AiFlag::Immobile));
        CHECK(tresk.speedMmps == 5500);
        CHECK(static_cast<float>(tresk.speedMmps) * 0.001f * kFractureSprintMult > 15.0f);
        // It also carries no wall flag and is not a wall behaviour, so the burst
        // multiplier and the wall-adjacency pace can never both apply to it.
        CHECK(!has_flag(tresk.aiFlags, AiFlag::WallBias));
        CHECK(!wall_query_needed(tresk.aiFlags,
                                 static_cast<MobBehaviour>(tresk.behaviour)));

        const MobDef& paup = mob_def(MobKind::Paupsina);
        CHECK(paup.behaviour == static_cast<std::uint8_t>(MobBehaviour::WebSpitter));
        CHECK(!has_flag(paup.aiFlags, AiFlag::Immobile));
        CHECK(paup.dmg == 0);
        CHECK(paup.minRangeMm == 6800);          // мёртвая зона, м × 1000
        CHECK(paup.shotRangeMm == 23000);        // дальность выстрела, м × 1000
        CHECK(kWebStandoff > static_cast<float>(paup.minRangeMm) * 0.001f);
        CHECK(kWebStandoff < static_cast<float>(paup.shotRangeMm) * 0.001f);

        CHECK(mob_def(MobKind::Olgoy).behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::MeatWorm));
        CHECK(!has_flag(mob_def(MobKind::Olgoy).aiFlags, AiFlag::Immobile));
        CHECK(mob_def(MobKind::LozhnyyDukh).behaviour ==
              static_cast<std::uint8_t>(MobBehaviour::FalsePhase));
        CHECK(!has_flag(mob_def(MobKind::LozhnyyDukh).aiFlags, AiFlag::Immobile));

        // Безэхий, for the facing-damage block. Its 9 damage and 7.5 m sight are what
        // make x1.55-from-behind the entire kind rather than a bonus.
        const MobDef& bez = mob_def(MobKind::Bezekhiy);
        CHECK(bez.behaviour == static_cast<std::uint8_t>(MobBehaviour::DeadEcho));
        CHECK(bez.dmg == 9);

        CHECK(has_flag(mob_def(MobKind::KantselyarskiyIdol).aiFlags, AiFlag::Immobile));
        CHECK(has_flag(mob_def(MobKind::Borshchevik).aiFlags, AiFlag::Immobile));
        CHECK(has_flag(mob_def(MobKind::BloodPlant).aiFlags, AiFlag::Immobile));
    }

    {
        std::size_t answered = 0, dead = 0, neither = 0;
        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);

            // "Answered" = at least one function in mob_behaviour.h returns something
            // other than what a Plain mob would get. Measured, not declared.
            const PursuitOffset off = pursuit_offset(b, 42u, 7u, 1.0f, 0.0f);
            const bool steers = (off.x != 0.0f || off.y != 0.0f);
            const bool sees = (behaviour_aggro_radius(b, kAggroRadius) != kAggroRadius);
            const bool paces = behaviour_move_mult(b, true).claimed ||
                               behaviour_move_mult(b, false).claimed;
            const bool hits = behaviour_damage_mult(b, true) != 1.0f ||
                              behaviour_damage_mult(b, false) != 1.0f;
            const bool faces =
                facing_damage_mult(b, vec3{1.0f, 0.0f, 0.0f}, -1.0f, 0.0f,
                                   0.0f) != 1.0f ||
                facing_damage_mult(b, vec3{1.0f, 0.0f, 0.0f}, 1.0f, 0.0f,
                                   0.0f) != 1.0f;
            const bool bursts = burst_phase(b, 42u, 0u, 1.0f) != BurstPhase::Idle;
            const bool reaches = behaviour_melee_reach(b, 1200u, true) !=
                                     behaviour_melee_reach(b, 1200u, false);
            const bool soaks = behaviour_incoming_mult(b, true) != 1.0f ||
                               behaviour_incoming_mult(b, false) != 1.0f;
            const bool hurts = behaviour_hurt_move_mult(b, 50, 100) != 1.0f ||
                               behaviour_hurt_move_mult(b, 100, 100) != 1.0f;
            const bool any = steers || sees || paces || hits || faces ||
                             bursts || reaches || soaks || hurts;

            // Четыре подтверждённо мёртвых поведения не смеет отвечать никто —
            // список выписан ЗДЕСЬ, там, где он проверяется.
            const bool declaredDead = b == MobBehaviour::Melee ||
                                      b == MobBehaviour::WeakWallBreach ||
                                      b == MobBehaviour::RangedClause ||
                                      b == MobBehaviour::SourceSwarm;
            if (declaredDead) CHECK(!any);

            const bool reachable = steers || sees || paces || bursts ||
                                   hurts;
            const bool unreachableOnly = any && !reachable;
            CHECK(!unreachableOnly);

            if (declaredDead) ++dead;
            else if (any) ++answered;
            else ++neither;
        }
        std::fprintf(stderr,
                     "[behaviours] of %zu enumerators: %zu answered, %zu dead, "
                     "%zu authored-and-blocked\n",
                     static_cast<std::size_t>(MobBehaviour::Count), answered, dead,
                     neither);
        static_assert(static_cast<std::size_t>(MobBehaviour::Count) == 46u);
        CHECK(answered == 19u);
        CHECK(dead == 4u);
        CHECK(neither == 23u);   // 22 blocked, plus Plain itself

        CHECK(behaviour_aggro_radius(MobBehaviour::SourceSwarm, kAggroRadius) ==
              kAggroRadius);

        // The eight new radii, exactly. Cheap to assert and the only place the ported
        // constants are compared against anything.
        CHECK(behaviour_aggro_radius(MobBehaviour::LurkingFurniture, 20.0f) == 2.15f);
        CHECK(behaviour_aggro_radius(MobBehaviour::RootedPlant, 20.0f) == 7.5f);
        CHECK(behaviour_aggro_radius(MobBehaviour::RootHive, 20.0f) == 8.25f);
        CHECK(behaviour_aggro_radius(MobBehaviour::GarbageSurround, 20.0f) == 13.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::OfficeField, 20.0f) == 23.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::DocumentHunter, 20.0f) == 24.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::ProtocolPressure, 20.0f) == 26.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::DocumentScent, 20.0f) == 28.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::LightFollower, 20.0f) == 30.0f);
        // Wave 1's two are untouched.
        CHECK(behaviour_aggro_radius(MobBehaviour::DeadEcho, 20.0f) == 7.5f);
        CHECK(behaviour_aggro_radius(MobBehaviour::CloseReveal, 20.0f) == 6.0f);
        // Wave 3's three, which came from the reference's SECOND detect site rather
        // than from `monsterDetectSq` — see the wave 3 note in [mob_behaviour.h].
        CHECK(behaviour_aggro_radius(MobBehaviour::FractureSprint, 20.0f) == 18.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::MeatWorm, 20.0f) == 24.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::FalsePhase, 20.0f) == 24.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::FractureSprint, kAggroRadius) <
              kAggroRadius);

        // The pace pair, and that a behaviour without one does not claim.
        CHECK(behaviour_move_mult(MobBehaviour::DebrisLurker, true).claimed);
        CHECK(behaviour_move_mult(MobBehaviour::DebrisLurker, true).mult == 1.22f);
        CHECK(behaviour_move_mult(MobBehaviour::DebrisLurker, false).mult == 0.68f);
        CHECK(behaviour_move_mult(MobBehaviour::WallBrace, true).mult == 1.02f);
        CHECK(behaviour_move_mult(MobBehaviour::WallBrace, false).mult == 0.90f);
        CHECK(!behaviour_move_mult(MobBehaviour::Plain, true).claimed);
        CHECK(behaviour_move_mult(MobBehaviour::Plain, true).mult == 1.0f);
        CHECK(behaviour_damage_mult(MobBehaviour::DebrisLurker, true) == 1.25f);
        CHECK(behaviour_damage_mult(MobBehaviour::DebrisLurker, false) == 0.75f);
        CHECK(behaviour_damage_mult(MobBehaviour::Plain, true) == 1.0f);

        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);
            const bool varies = behaviour_damage_mult(b, true) != 1.0f ||
                                behaviour_damage_mult(b, false) != 1.0f;
            CHECK(behaviour_claims_damage(b) == varies);
        }
        CHECK(near_eq(kDebrisCoverDamage * kWallBiasDamage, 1.5f));
        CHECK(!near_eq(kDebrisCoverDamage, kDebrisCoverDamage * kWallBiasDamage, 0.01f));
        CHECK(behaviour_claims_damage(MobBehaviour::DebrisLurker));
        CHECK(!behaviour_claims_damage(MobBehaviour::WallBrace));
        CHECK(behaviour_move_mult(MobBehaviour::WallBrace, true).claimed);
        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);
            if (!behaviour_claims_damage(b)) continue;
            CHECK(behaviour_move_mult(b, true).claimed);
            CHECK(wall_query_needed(0u, b));
        }

        // The gate: 5 of 69 kinds, and it is the flag OR the behaviour.
        const std::uint32_t wb = static_cast<std::uint32_t>(AiFlag::WallBias);
        CHECK(wall_query_needed(wb, MobBehaviour::Plain));
        CHECK(wall_query_needed(0u, MobBehaviour::DebrisLurker));
        CHECK(wall_query_needed(0u, MobBehaviour::WallBrace));
        CHECK(!wall_query_needed(0u, MobBehaviour::Plain));
        std::size_t queried = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k)
            if (wall_query_needed(kMobTable[k].aiFlags,
                                  static_cast<MobBehaviour>(kMobTable[k].behaviour)))
                ++queried;
        std::fprintf(stderr, "[behaviours] wall query: %zu of %zu kinds\n", queried,
                     kMobKindCount);
        CHECK(queried == 5u);   // Тварь, Шовник, Арматура, Бетоноед + Панельник
    }

    // ---- 3. WallBrace: Панельник's pace, against Plain at the same cell -----
    {
        Registry reg;
        spawn_viewer(reg, layer, viewerAt);
        const Entity bracedPan = spawn_at(reg, layer, MobKind::Panelnik, bracedAt);
        const Entity openPan = spawn_at(reg, layer, MobKind::Panelnik, openAt);
        const Entity bracedPlain = spawn_at(reg, layer, MobKind::Sborka, bracedAt);
        const Entity openPlain = spawn_at(reg, layer, MobKind::Sborka, openAt);
        CHECK(wander_init(reg, layer) == 4u);   // the viewer is skipped

        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, pool, zn, layer, t);

        const float panSp = table_speed(MobKind::Panelnik);
        const float plainSp = table_speed(MobKind::Sborka);
        const float bracedRatio = flat_speed(reg.get<const Velocity>(bracedPan)) / panSp;
        const float openRatio = flat_speed(reg.get<const Velocity>(openPan)) / panSp;
        const float bracedPlainRatio =
            flat_speed(reg.get<const Velocity>(bracedPlain)) / plainSp;
        const float openPlainRatio =
            flat_speed(reg.get<const Velocity>(openPlain)) / plainSp;
        std::fprintf(stderr,
                     "[behaviours] WallBrace: braced x%.4f open x%.4f | Plain at the "
                     "same two cells x%.4f / x%.4f\n",
                     bracedRatio, openRatio, bracedPlainRatio, openPlainRatio);

        CHECK(near_eq(bracedRatio, kWallBraceSpeed));
        CHECK(near_eq(openRatio, kWallBraceOpenSpeed));
        CHECK(near_eq(bracedPlainRatio, 1.0f));
        CHECK(near_eq(openPlainRatio, 1.0f));
        // And the two states are genuinely apart, which "x1.02" alone would not say if
        // the wall query were stuck returning one answer.
        CHECK(bracedRatio > openRatio * 1.1f);
        // Both are chasing at all — a zero here would make every ratio above 0/sp.
        CHECK(flat_speed(reg.get<const Velocity>(bracedPan)) > 0.0f);
        CHECK(flat_speed(reg.get<const Velocity>(openPan)) > 0.0f);
    }

    {
        Registry reg;
        spawn_viewer(reg, layer, viewerAt);
        const Entity coverRebar = spawn_at(reg, layer, MobKind::Rebar, bracedAt);
        const Entity openRebar = spawn_at(reg, layer, MobKind::Rebar, openAt);
        // Тварь: Plain behaviour, WallBias flag. Same query, the flag's own numbers.
        const Entity coverTvar = spawn_at(reg, layer, MobKind::Tvar, bracedAt);
        const Entity openTvar = spawn_at(reg, layer, MobKind::Tvar, openAt);
        CHECK(wander_init(reg, layer) == 4u);

        // Та же пара: приоритет поведения над флагом решается в ЗАЯВКЕ, и
        // ратио ниже видят её только через единственного писателя.
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, pool, zn, layer, t);

        const float rSp = table_speed(MobKind::Rebar);
        const float tSp = table_speed(MobKind::Tvar);
        const float coverR = flat_speed(reg.get<const Velocity>(coverRebar)) / rSp;
        const float openR = flat_speed(reg.get<const Velocity>(openRebar)) / rSp;
        const float coverT = flat_speed(reg.get<const Velocity>(coverTvar)) / tSp;
        const float openT = flat_speed(reg.get<const Velocity>(openTvar)) / tSp;
        std::fprintf(stderr,
                     "[behaviours] DebrisLurker: cover x%.4f open x%.4f | WallBias-only "
                     "Plain kind at the same cells x%.4f / x%.4f\n",
                     coverR, openR, coverT, openT);

        // The behaviour's numbers, not the flag's, for a kind that carries both.
        CHECK(near_eq(coverR, kDebrisCoverSpeed));
        CHECK(near_eq(openR, kDebrisOpenSpeed));
        CHECK(!near_eq(coverR, kWallBiasSpeedNear, 0.01f));
        CHECK(!near_eq(coverR, kDebrisCoverSpeed * kWallBiasSpeedNear, 0.01f));
        CHECK(!near_eq(openR, kWallBiasSpeedOpen, 0.01f));
        CHECK(near_eq(coverT, kWallBiasSpeedNear));
        CHECK(near_eq(openT, kWallBiasSpeedOpen));
        // The spread is the point of the kind: 1.22 vs 0.68 is a 1.79x swing on where
        // it is standing, against the flag's 1.28x.
        CHECK(coverR / openR > coverT / openT * 1.3f);
    }

    {
        Registry reg;
        spawn_viewer(reg, layer, viewerAt);
        // 5 m away: inside every other kind's 20 m and outside the carpet's 2.15 m.
        const vec3 fiveM{105.0f, 100.0f, 3.0f};
        const Entity carpet = spawn_at(reg, layer, MobKind::SporeCarpet, fiveM);
        const Entity plain = spawn_at(reg, layer, MobKind::Sborka, fiveM);
        CHECK(wander_init(reg, layer) == 2u);

        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, pool, zn, layer, t);

        const float carpetV = flat_speed(reg.get<const Velocity>(carpet));
        const float plainV = flat_speed(reg.get<const Velocity>(plain));
        std::fprintf(stderr,
                     "[behaviours] LurkingFurniture at 5 m: carpet |v| = %.4f m/s, "
                     "Plain |v| = %.4f m/s\n",
                     carpetV, plainV);
        // The whole mechanic, in two lines: same arena, same cell, same distance.
        CHECK(plainV > 0.0f);
        CHECK(carpetV == 0.0f);
        CHECK(near_eq(plainV / table_speed(MobKind::Sborka), 1.0f));

        // It is a trap, not a statue: step inside 2.15 m and it comes for you. Without
        // this the block would also pass for a carpet that never moves at all.
        reg.get<Transform>(carpet).pos = vec3{101.5f, 100.0f, 3.0f};
        reg.get<Velocity>(carpet).v = vec3{-3.0f, 5.0f, 0.0f};
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, pool, zn, layer, t);
        const float wokenV = flat_speed(reg.get<const Velocity>(carpet));
        std::fprintf(stderr, "[behaviours] ...and at 1.5 m: |v| = %.4f m/s\n", wokenV);
        CHECK(wokenV > 0.0f);
        CHECK(near_eq(wokenV / table_speed(MobKind::SporeCarpet), 1.0f));
    }

    {
        Registry reg;
        NpcPool crowd;
        crowd.init();
        const NpcId local = crowd.spawn();
        crowd.hp(local) = 100;
        crowd.max_hp(local) = 100;
        crowd.faction(local) = static_cast<std::uint16_t>(Faction::Citizens);
        // The prey gate is `mob_hostile_to`, resolved from the BODY's row. If Citizens
        // ever stopped being prey this block would pass vacuously.
        CHECK(mob_hostile_to(crowd, local));

        Entity resident = reg.create();
        Transform rt;
        rt.pos = vec3{105.0f, 100.0f, 3.0f};
        rt.layer = layer;
        reg.emplace<Transform>(resident, rt);
        reg.emplace<Velocity>(resident, Velocity{});
        reg.emplace<NpcRef>(resident, NpcRef{local});

        const vec3 hunterAt{100.0f, 100.0f, 3.0f};
        const Entity carpet = spawn_at(reg, layer, MobKind::SporeCarpet, hunterAt);
        const Entity plain = spawn_at(reg, layer, MobKind::Sborka, hunterAt);
        CHECK(wander_init(reg, layer) == 3u);   // the resident wanders too

        const std::uint32_t carpetId =
            static_cast<std::uint32_t>(entt::to_integral(carpet));
        const std::uint32_t plainId =
            static_cast<std::uint32_t>(entt::to_integral(plain));

        const std::uint64_t plainWindow = licensed_epoch_start(plainId);
        const std::uint64_t carpetWindow = licensed_epoch_start(carpetId);
        CHECK(plainWindow != 0u);
        CHECK(carpetWindow != 0u);
        CHECK(mob_hunts_npcs(plainId, plainWindow + kWanderPeriod - 1));
        CHECK(mob_hunts_npcs(carpetId, carpetWindow + kWanderPeriod - 1));

        reg.get<Velocity>(plain).v = vec3{0, 0, 0};
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, crowd, zn, layer, plainWindow + t);
        const float plainV = flat_speed(reg.get<const Velocity>(plain));

        reg.get<Velocity>(carpet).v = vec3{0, 0, 0};
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, crowd, zn, layer, carpetWindow + t);
        const float carpetV = flat_speed(reg.get<const Velocity>(carpet));

        std::fprintf(stderr,
                     "[behaviours] prey clamp, resident at 5 m and no viewer: Plain "
                     "|v| = %.4f m/s, carpet |v| = %.4f m/s (kHuntRadius %.1f, carpet "
                     "radius %.2f)\n",
                     plainV, carpetV, kHuntRadius,
                     behaviour_aggro_radius(MobBehaviour::LurkingFurniture,
                                            kAggroRadius));
        // A Plain mob eats the local. The carpet does not see it, so it does not.
        CHECK(plainV > 0.0f);
        CHECK(carpetV == 0.0f);
        CHECK(behaviour_aggro_radius(MobBehaviour::LightFollower, kAggroRadius) >
              kHuntRadius);
    }

    {
        struct Case {
            MobKind kind;
            float dist;
            bool shouldChase;
            const char* why;
        };
        const Case cases[] = {
            // Notice you EARLIER than 20 m. A Plain mob at the same distance does not.
            {MobKind::Pechateed, 22.0f, true, "DocumentHunter 24 m"},
            {MobKind::Protokolnik, 24.0f, true, "ProtocolPressure 26 m"},
            {MobKind::Kontorshchik, 26.0f, true, "DocumentScent 28 m"},
            {MobKind::Lishennyy, 28.0f, true, "LightFollower 30 m"},
            // Notice you LATER. A Plain mob at 16 m chases; Помойный Рой does not.
            {MobKind::PomoynyRoy, 16.0f, false, "GarbageSurround 13 m"},
            // Wave 3. Two more that notice you earlier...
            {MobKind::Olgoy, 22.0f, true, "MeatWorm 24 m"},
            {MobKind::LozhnyyDukh, 22.0f, true, "FalsePhase 24 m"},
            {MobKind::Treskotnik, 19.0f, false, "FractureSprint 18 m"},
        };

        for (const Case& c : cases) {
            Registry reg;
            spawn_viewer(reg, layer, viewerAt);
            const vec3 at{viewerAt.x + c.dist, viewerAt.y, viewerAt.z};
            const Entity subject = spawn_at(reg, layer, c.kind, at);
            const Entity control = spawn_at(reg, layer, MobKind::Sborka, at);
            CHECK(wander_init(reg, layer) == 2u);

            for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
                steer_tick(reg, grid, pool, zn, layer, t);

            const float sv = flat_speed(reg.get<const Velocity>(subject));
            const float cv = flat_speed(reg.get<const Velocity>(control));
            std::fprintf(stderr,
                         "[behaviours] %-24s at %.0f m: |v| = %.3f, Plain control "
                         "|v| = %.3f\n",
                         c.why, c.dist, sv, cv);
            // The subject and the control must DISAGREE. Asserting only the subject
            // would pass for a change that moved kAggroRadius instead.
            CHECK((sv > 0.0f) == c.shouldChase);
            CHECK((cv > 0.0f) == !c.shouldChase);
        }
    }

    {
        Registry reg;
        spawn_viewer(reg, layer, viewerAt);
        const vec3 nearAt{viewerAt.x, viewerAt.y + 3.0f, viewerAt.z};        // inside
        const vec3 holdAt{viewerAt.x, viewerAt.y + kWebStandoff, viewerAt.z};// exactly on
        const vec3 farAt{viewerAt.x, viewerAt.y + 12.0f, viewerAt.z};        // outside
        const Entity nearWeb = spawn_at(reg, layer, MobKind::Paupsina, nearAt);
        const Entity holdWeb = spawn_at(reg, layer, MobKind::Paupsina, holdAt);
        const Entity farWeb = spawn_at(reg, layer, MobKind::Paupsina, farAt);
        const Entity nearPlain = spawn_at(reg, layer, MobKind::Sborka, nearAt);
        const Entity farPlain = spawn_at(reg, layer, MobKind::Sborka, farAt);
        CHECK(wander_init(reg, layer) == 5u);

        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, pool, zn, layer, t);

        const vec3 nv = reg.get<const Velocity>(nearWeb).v;
        const vec3 hv = reg.get<const Velocity>(holdWeb).v;
        const vec3 fv = reg.get<const Velocity>(farWeb).v;
        const vec3 npv = reg.get<const Velocity>(nearPlain).v;
        const vec3 fpv = reg.get<const Velocity>(farPlain).v;
        std::fprintf(stderr,
                     "[behaviours] WebSpitter standoff %.2f m: at 3 m v.y = %+.3f, at "
                     "%.2f m v.y = %+.3f, at 12 m v.y = %+.3f | Plain at 3 m %+.3f, at "
                     "12 m %+.3f (+y is away from the viewer)\n",
                     kWebStandoff, nv.y, kWebStandoff, hv.y, fv.y, npv.y, fpv.y);

        // The viewer is at lower y, so v.y > 0 is retreat and v.y < 0 is approach.
        CHECK(nv.y > 0.0f);    // inside the standoff: it backs off
        CHECK(fv.y < 0.0f);    // outside it: it still closes
        CHECK(npv.y < 0.0f);
        CHECK(fpv.y < 0.0f);

        const float webSp = table_speed(MobKind::Paupsina);
        CHECK(hv.y == 0.0f);
        CHECK(near_eq(std::fabs(hv.x), webSp));
        // The tangential term is present at every distance, or the "strafing" half of
        // the claim is unproven and the mob merely walks in and out on a line.
        CHECK(std::fabs(nv.x) > 0.0f);
        CHECK(std::fabs(fv.x) > 0.0f);
        // No pace multiplier: WebSpitter claims none, so all three move at the table
        // speed and only their DIRECTION differs from a Plain mob's.
        CHECK(near_eq(flat_speed(reg.get<const Velocity>(nearWeb)), webSp));
        CHECK(near_eq(flat_speed(reg.get<const Velocity>(farWeb)), webSp));
        CHECK(!behaviour_move_mult(MobBehaviour::WebSpitter, true).claimed);

        // Both halves of the offset, at the function level, so a sign flip in either is
        // attributable. dir is the normalised approach; the radial term must oppose it.
        const PursuitOffset even = pursuit_offset(MobBehaviour::WebSpitter, 4u, 0u,
                                                  1.0f, 0.0f);
        const PursuitOffset odd = pursuit_offset(MobBehaviour::WebSpitter, 5u, 0u,
                                                 1.0f, 0.0f);
        CHECK(near_eq(even.x, -kWebStandoff));
        CHECK(near_eq(odd.x, -kWebStandoff));
        // The two id parities take opposite sides, which is what keeps a group from
        // stacking into one orbit lane.
        CHECK(near_eq(even.y, -kWebStrafeSide));
        CHECK(near_eq(odd.y, kWebStrafeSide));
        CHECK(even.y * odd.y < 0.0f);
        // Degenerate approach must not divide by zero, same contract as the flank.
        const PursuitOffset zero = pursuit_offset(MobBehaviour::WebSpitter, 4u, 0u,
                                                  0.0f, 0.0f);
        CHECK(zero.x == 0.0f && zero.y == 0.0f);
    }

    {
        Registry reg;
        const vec3 gazeViewerAt{60.0f, 60.0f, 3.0f};   // клетка 30,30,1
        const Entity viewer = spawn_viewer(reg, layer, gazeViewerAt);
        const vec3 aheadAt{gazeViewerAt.x + 10.0f, gazeViewerAt.y,
                           gazeViewerAt.z};
        const Entity watched = spawn_at(reg, layer, MobKind::Sculpture, aheadAt);
        CHECK(grid.cell(30, 30, 1) == kCellAir);
        CHECK(grid.cell(35, 30, 1) == kCellAir);
        CHECK(has_flag(mob_def(MobKind::Sculpture).aiFlags, AiFlag::GazeLocksMove));
        CHECK(has_flag(mob_def(MobKind::Sculpture).aiFlags, AiFlag::GazeLocksAct));
        CHECK(behaviour_aggro_radius(
                  static_cast<MobBehaviour>(mob_def(MobKind::Sculpture).behaviour),
                  kAggroRadius) == kAggroRadius);
        CHECK(wander_init(reg, layer) == 1u);   // смотрящий пропущен
        CHECK(reg.get<const CameraTag>(viewer).yaw == 0.0f);
        CHECK(gaze_holds(vec3{1.0f, 0.0f, 0.0f},
                             10.0f, 0.0f, 0.0f));

        // СЕНТИНЕЛЬ, иначе «погасили» не отличить от «не тронули»: именно так
        // этот блок прошёл бы при писателе, который заморозку вообще не знает.
        reg.get<Velocity>(watched).v = vec3{4.0f, -4.0f, 0.0f};
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, pool, zn, layer, t);
        CHECK(reg.get<const Look>(viewer).dir.x == 1.0f);
        CHECK(reg.get<const Look>(viewer).dir.y == 0.0f);
        CHECK(reg.get<const Look>(viewer).dir.z == 0.0f);
        CHECK(flat_speed(reg.get<const Velocity>(watched)) == 0.0f);
        CHECK(reg.get<const Velocity>(watched).v.x == 0.0f);
        CHECK(reg.get<const Velocity>(watched).v.y == 0.0f);

        reg.get<CameraTag>(viewer).yaw = 3.14159265f;   // смотрит в −x
        for (std::uint64_t t = kWanderPeriod; t < 2u * kWanderPeriod; ++t)
            steer_tick(reg, grid, pool, zn, layer, t);
        CHECK(reg.get<const Look>(viewer).dir.x < 0.0f);
        const float freeV = flat_speed(reg.get<const Velocity>(watched));
        std::fprintf(stderr,
                     "[behaviours] WeepingAngel: под взглядом |v| = 0, "
                     "отвернулся |v| = %.4f м/с (таблица %.4f)\n",
                     freeV, table_speed(MobKind::Sculpture));
        CHECK(freeV > 0.0f);
        CHECK(near_eq(freeV / table_speed(MobKind::Sculpture), 1.0f));
        // Тело идёт НА смотрящего (−x), а не от него: заморозка снята, а не
        // перевёрнута в бегство.
        CHECK(reg.get<const Velocity>(watched).v.x < 0.0f);
    }

    {
        Registry reg;
        const vec3 gazeViewerAt{60.0f, 60.0f, 3.0f};
        const Entity viewer = spawn_viewer(reg, layer, gazeViewerAt);
        const vec3 aheadAt{gazeViewerAt.x + 10.0f, gazeViewerAt.y,
                           gazeViewerAt.z};
        const Entity watched = spawn_at(reg, layer, MobKind::Sculpture, aheadAt);
        CHECK(wander_init(reg, layer) == 1u);
        CHECK(reg.get<const CameraTag>(viewer).yaw == 0.0f);

        GravityField sideways;
        sideways.regime = GravityRegime::PosX;
        sideways.global = vec3{9.81f, 0.0f, 0.0f};
        reg.get<Velocity>(watched).v = vec3{0.125f, 3.0f, 4.0f};
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t) {
            const LookTick lt = look_step(reg, layer, steer_frame_of(&sideways), 0);
            CHECK(lt.moved + lt.held + lt.human == lt.bodies);
            wander_step(reg, grid, pool, zn, layer, t, &sideways);
            const GuideTick gt = guide_step(reg, zn, layer, t, &sideways, nullptr);
            CHECK(gt.bogus == 0u);
            CHECK(gt.unresolved == 0u);
            CHECK(gt.foreign == 0u);
        }
        const vec3 fv = reg.get<const Velocity>(watched).v;
        std::fprintf(stderr,
                     "[behaviours] WeepingAngel под PosX: v = (%+.3f, %+.3f, "
                     "%+.3f) — ось гравитации x нетронута, плоскость y/z в нуле\n",
                     fv.x, fv.y, fv.z);
        CHECK(fv.x == 0.125f);   // падение принадлежит физике, а не взгляду
        CHECK(fv.y == 0.0f);
        CHECK(fv.z == 0.0f);
    }

    {
        const vec3 up{0.0f, 0.0f, 1.0f};
        const vec3 down{0.0f, 0.0f, -1.0f};
        const vec3 ahead{1.0f, 0.0f, 0.0f};

        CHECK(!gaze_holds(up, 0.0f, 0.0f, -10.0f));
        CHECK(gaze_holds(down, 0.0f, 0.0f, -10.0f));

        CHECK(!gaze_holds(ahead, 10.0f, 0.0f, -15.0f));
        // ...а умеренный уклон конуса не закрывает: 10 вперёд, 5 вниз — cos 0.89.
        CHECK(gaze_holds(ahead, 10.0f, 0.0f, -5.0f));

        CHECK(!gaze_holds(down, 0.0f, 0.0f, -26.0f));
        CHECK(gaze_holds(down, 0.0f, 0.0f, -24.0f));
        std::printf("[behaviours] конус трёхмерен: зенит не морозит пол, "
                    "26 м по вертикали вне дальности\n");
    }

    {
        const vec3 blind{0.0f, 0.0f, 0.0f};
        const vec3 seeing{1.0f, 0.0f, 0.0f};

        CHECK(!gaze_holds(blind, 10.0f, 0.0f,
                              0.0f));
        CHECK(!gaze_holds(blind, 0.0f, 0.0f,
                              1.0f));
        // ...и отказ принадлежит ВЗГЛЯДУ, а не пеленгу: тот же пеленг с
        // ненулевым взглядом морозит.
        CHECK(gaze_holds(seeing, 10.0f, 0.0f,
                             0.0f));

        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, blind, -1.0f, 0.0f,
                                 0.0f) == kDeadEchoFacedDamage);
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, blind, 1.0f, 0.0f,
                                 0.0f) == kDeadEchoFacedDamage);
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, blind, 0.0f, 0.0f,
                                 -40.0f) == kDeadEchoFacedDamage);
        // ...и ветка спины ЖИВА при том же пеленге со зрячей жертвой — иначе
        // блок прошёл бы для функции, вернувшей 0.72 на все углы сразу.
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, seeing, -1.0f, 0.0f,
                                 0.0f) == kDeadEchoBackDamage);
        static_assert(kDeadEchoBackDamage / kDeadEchoFacedDamage > 2.0f,
                      "слепота жертвы не смеет стоить двух с лишним крат урона");
    }

    {
        const vec3 residentAt{140.0f, 140.0f, 3.0f};   // клетка 70,70,1
        const vec3 mobAt{141.5f, 140.0f, 3.0f};        // 1.5 м по +x
        CHECK(grid.cell(70, 70, 1) == kCellAir);

        const MobDef& bez = mob_def(MobKind::Bezekhiy);
        CHECK(bez.behaviour == static_cast<std::uint8_t>(MobBehaviour::DeadEcho));
        const float baseDmg = static_cast<float>(mob_hp_at_level(bez.dmg, 1));
        CHECK(baseDmg > 0.0f);
        // 1.5 м — внутри досягаемости, посчитанной ТЕМ ЖЕ примитивом, которым
        // её считает прод: иначе блок мерил бы промах и прошёл бы нулями.
        CHECK(1.5f < behaviour_melee_reach(MobBehaviour::DeadEcho,
                                           bez.meleeReachMm, false));
        const std::int16_t expectBack =
            static_cast<std::int16_t>(baseDmg * kDeadEchoBackDamage);
        const std::int16_t expectFaced =
            static_cast<std::int16_t>(baseDmg * kDeadEchoFacedDamage);
        const std::int16_t expectBlind = static_cast<std::int16_t>(baseDmg);

        NpcPool crowd;
        crowd.init();

        auto applied_on_resident = [&](const vec3* lookDir) -> std::int16_t {
            Registry reg;
            EventBus bus;
            const NpcId local = crowd.spawn();
            crowd.hp(local) = 100;
            crowd.max_hp(local) = 100;
            crowd.faction(local) = static_cast<std::uint16_t>(Faction::Citizens);
            CHECK(mob_hostile_to(crowd, local));

            const Entity resident = spawn_looker(
                reg, layer, residentAt, local,
                lookDir != nullptr ? *lookDir : vec3{1.0f, 0.0f, 0.0f});
            if (lookDir == nullptr) reg.remove<Look>(resident);
            CHECK(reg.all_of<Look>(resident) == (lookDir != nullptr));
            CHECK(!reg.all_of<CameraTag>(resident));
            CHECK(!reg.all_of<MobRef>(resident));

            const Entity mob = spawn_at(reg, layer, MobKind::Bezekhiy, mobAt);
            const std::uint32_t mobId =
                static_cast<std::uint32_t>(entt::to_integral(mob));
            const std::uint64_t window = licensed_epoch_start(mobId);
            CHECK(window != 0u);
            CHECK(mob_hunts_npcs(mobId, window));
            // Носителя камеры в сцене НЕТ — проверка, а не допущение: один
            // забытый `spawn_viewer` вернул бы блок к измерению игрока.
            std::size_t cameras = 0;
            for (auto ce : reg.view<const CameraTag>()) {
                (void)ce;
                ++cameras;
            }
            CHECK(cameras == 0u);

            const std::uint32_t swings = mob_attack_step(
                reg, grid, crowd, bus, layer, 0.008f, window);
            CHECK(swings == 1u);   // удар состоялся, а не «цель не найдена»
            return static_cast<std::int16_t>(100 - crowd.hp(local));
        };

        const vec3 away{-1.0f, 0.0f, 0.0f};     // смотрит ОТ монстра — в спину
        const vec3 toward{1.0f, 0.0f, 0.0f};    // смотрит НА монстра — в лицо
        const std::int16_t gotBack = applied_on_resident(&away);
        const std::int16_t gotFaced = applied_on_resident(&toward);
        const std::int16_t gotBlind = applied_on_resident(nullptr);
        std::fprintf(stderr,
                     "[behaviours] DeadEcho против ЖИТЕЛЯ: спина %d (ждём %d), "
                     "лицом %d (ждём %d), без взгляда %d (таблица %d)\n",
                     static_cast<int>(gotBack), static_cast<int>(expectBack),
                     static_cast<int>(gotFaced), static_cast<int>(expectFaced),
                     static_cast<int>(gotBlind), static_cast<int>(expectBlind));
        CHECK(gotBack == expectBack);
        CHECK(gotFaced == expectFaced);
        CHECK(gotBlind == expectBlind);
        CHECK(gotBack > gotBlind);
        CHECK(gotFaced < gotBlind);
    }

    {
        Registry reg;
        NpcPool crowd;
        crowd.init();
        const NpcId local = crowd.spawn();
        crowd.hp(local) = 100;
        crowd.max_hp(local) = 100;
        crowd.faction(local) = static_cast<std::uint16_t>(Faction::Citizens);
        CHECK(mob_hostile_to(crowd, local));

        const vec3 residentAt{160.0f, 160.0f, 3.0f};
        const vec3 angelAt{164.0f, 160.0f, 3.0f};   // 4 м по +x: внутри kHuntRadius
        CHECK(grid.cell(80, 80, 1) == kCellAir);
        CHECK(grid.cell(82, 80, 1) == kCellAir);
        // Житель смотрит НА Скульптуру (она на +x от него).
        const Entity resident =
            spawn_looker(reg, layer, residentAt, local, vec3{1.0f, 0.0f, 0.0f});
        const Entity angel = spawn_at(reg, layer, MobKind::Sculpture, angelAt);
        CHECK(wander_init(reg, layer) == 2u);   // моб и житель, камеры нет
        const std::uint32_t angelId =
            static_cast<std::uint32_t>(entt::to_integral(angel));
        const std::uint64_t window = licensed_epoch_start(angelId);
        CHECK(window != 0u);
        // Лицензия обязана держаться ОБЕ фазы, иначе вторая половина измерила
        // бы «охота кончилась» и назвала бы это «отвернулся».
        CHECK(mob_hunts_npcs(angelId, window + 2u * kWanderPeriod - 1u));

        // СЕНТИНЕЛЬ, та же дисциплина, что в 8b: ноль обязан быть ВЛАДЕЕМЫМ.
        reg.get<Velocity>(angel).v = vec3{4.0f, -4.0f, 0.0f};
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t)
            steer_tick(reg, grid, crowd, zn, layer, window + t);
        CHECK(reg.get<const Look>(resident).dir.x == 1.0f);
        CHECK(flat_speed(reg.get<const Velocity>(resident)) == 0.0f);
        CHECK(flat_speed(reg.get<const Velocity>(angel)) == 0.0f);
        CHECK(reg.get<const Velocity>(angel).v.x == 0.0f);
        CHECK(reg.get<const Velocity>(angel).v.y == 0.0f);

        reg.get<Look>(resident).dir = vec3{-1.0f, 0.0f, 0.0f};
        for (std::uint64_t t = kWanderPeriod; t < 2u * kWanderPeriod; ++t)
            steer_tick(reg, grid, crowd, zn, layer, window + t);
        const float freeV = flat_speed(reg.get<const Velocity>(angel));
        std::fprintf(stderr,
                     "[behaviours] WeepingAngel и ЖИТЕЛЬ: под взглядом |v| = 0, "
                     "отвернулся |v| = %.4f м/с (таблица %.4f)\n",
                     freeV, table_speed(MobKind::Sculpture));
        CHECK(freeV > 0.0f);
        CHECK(near_eq(freeV / table_speed(MobKind::Sculpture), 1.0f));
        // Идёт НА жителя (−x), а не от него: заморозка снята, а не перевёрнута.
        CHECK(reg.get<const Velocity>(angel).v.x < 0.0f);
    }

    {
        Registry reg;
        CHECK(grid.cell(90, 90, 1) == kCellAir);

        auto spawn_bare = [&](const vec3& at, const vec3& v) -> Entity {
            const Entity e = reg.create();
            Transform tr;
            tr.pos = at;
            tr.layer = layer;
            reg.emplace<Transform>(e, tr);
            reg.emplace<Velocity>(e, Velocity{v});
            reg.emplace<NpcRef>(e, NpcRef{static_cast<NpcId>(
                                    entt::to_integral(e))});
            return e;
        };

        const Entity walker =
            spawn_bare(vec3{180.0f, 180.0f, 3.0f}, vec3{kWalkSpeedMps, 0.0f, 0.0f});
        const Entity stander =
            spawn_bare(vec3{184.0f, 180.0f, 3.0f}, vec3{0.0f, 0.0f, 0.0f});
        const Entity human = spawn_viewer(reg, layer, vec3{188.0f, 180.0f, 3.0f});
        reg.get<CameraTag>(human).yaw = 1.5707963f;   // +y
        reg.get<CameraTag>(human).pitch = 0.0f;
        reg.get<Velocity>(human).v = vec3{5.0f, 0.0f, 0.0f};   // идёт в +x
        // ПРОП: `Transform` есть, тождества нет. Взгляда он не получает, и это
        // закон, а не экономия — обломок и снаряд не смотрят.
        const Entity prop = reg.create();
        {
            Transform tr;
            tr.pos = vec3{192.0f, 180.0f, 3.0f};
            tr.layer = layer;
            reg.emplace<Transform>(prop, tr);
            reg.emplace<Velocity>(prop, Velocity{vec3{3.0f, 0.0f, 0.0f}});
        }

        const LookTick born = look_step(reg, layer, steer_frame_of(nullptr), 0);
        std::fprintf(stderr,
                     "[behaviours] look_step: тел %u, рождены %u, ход %u, "
                     "держат %u, камера %u\n",
                     born.bodies, born.born, born.moved, born.held, born.human);
        CHECK(born.bodies == 3u);    // проп не тело
        CHECK(born.born == 3u);
        CHECK(born.moved == 1u);
        CHECK(born.held == 1u);
        CHECK(born.human == 1u);
        CHECK(!reg.all_of<Look>(prop));

        // ИДЁТ — ВЗГЛЯД ПО ХОДУ.
        CHECK(near_eq(reg.get<const Look>(walker).dir.x, 1.0f));
        CHECK(reg.get<const Look>(walker).dir.y == 0.0f);
        CHECK(reg.get<const Look>(walker).dir.z == 0.0f);
        const vec3 standDir = reg.get<const Look>(stander).dir;
        CHECK(near_eq(vec_len(standDir), 1.0f));
        CHECK(standDir.z == 0.0f);
        // НОСИТЕЛЬ КАМЕРЫ — из камеры, ТОЙ ЖЕ единственной формулой, и ход
        // (5,0,0) его взгляд не сдвинул ни на столько.
        const vec3 camWant = camera_forward(1.5707963f, 0.0f);
        CHECK(reg.get<const Look>(human).dir.x == camWant.x);
        CHECK(reg.get<const Look>(human).dir.y == camWant.y);
        CHECK(reg.get<const Look>(human).dir.z == camWant.z);
        CHECK(near_eq(reg.get<const Look>(human).dir.y, 1.0f));
        CHECK(std::fabs(reg.get<const Look>(human).dir.x) < 1e-3f);
        reg.get<CameraTag>(human).pitch = -0.6f;   // смотрит ВНИЗ
        const LookTick pitched = look_step(reg, layer, steer_frame_of(nullptr), 0);
        CHECK(pitched.human == 1u);
        const vec3 wantDown = camera_forward(1.5707963f, -0.6f);
        CHECK(reg.get<const Look>(human).dir.z == wantDown.z);
        CHECK(reg.get<const Look>(human).dir.z < 0.0f);

        reg.get<Velocity>(walker).v = vec3{0.0f, 0.0f, 0.0f};
        const LookTick stopped = look_step(reg, layer, steer_frame_of(nullptr), 0);
        CHECK(stopped.born == 0u);   // второй раз никто не рождается
        CHECK(stopped.moved == 0u);
        CHECK(stopped.held == 2u);
        CHECK(stopped.human == 1u);
        CHECK(near_eq(reg.get<const Look>(walker).dir.x, 1.0f));
        CHECK(near_eq(vec_len(reg.get<const Look>(walker).dir), 1.0f));

        reg.get<Velocity>(walker).v =
            vec3{0.0f, kWalkSpeedMps * kLookMovingFrac * 0.5f, 0.0f};
        const LookTick creep = look_step(reg, layer, steer_frame_of(nullptr), 0);
        CHECK(creep.moved == 0u);
        CHECK(creep.held == 2u);
        CHECK(near_eq(reg.get<const Look>(walker).dir.x, 1.0f));
        reg.get<Velocity>(walker).v =
            vec3{0.0f, kWalkSpeedMps * kLookMovingFrac * 2.0f, 0.0f};
        const LookTick crawl = look_step(reg, layer, steer_frame_of(nullptr), 0);
        CHECK(crawl.moved == 1u);
        CHECK(near_eq(reg.get<const Look>(walker).dir.y, 1.0f));

        GravityField sideways;
        sideways.regime = GravityRegime::PosX;
        sideways.global = vec3{9.81f, 0.0f, 0.0f};
        reg.get<Velocity>(walker).v = vec3{5.0f, kWalkSpeedMps, 0.0f};
        const LookTick side = look_step(reg, layer, steer_frame_of(&sideways), 0);
        CHECK(side.moved == 1u);
        const vec3 sideDir = reg.get<const Look>(walker).dir;
        CHECK(sideDir.x == 0.0f);
        CHECK(near_eq(sideDir.y, 1.0f));
        CHECK(near_eq(vec_len(sideDir), 1.0f));

        reg.get<CameraTag>(human).yaw = 0.0f;
        reg.get<CameraTag>(human).pitch = 0.0f;   // ровно вдоль оси гравитации
        const LookTick sideHuman =
            look_step(reg, layer, steer_frame_of(&sideways), 0);
        CHECK(sideHuman.human == 1u);
        CHECK(reg.get<const Look>(human).dir.x == 1.0f);
        CHECK(near_eq(vec_len(reg.get<const Look>(human).dir), 1.0f));
    }

    {
        CHECK(burst_phase(MobBehaviour::Plain, 7u, 0u, 1.0f) == BurstPhase::Idle);
        // The range gate: at the boundary it winds up, one millimetre past it does not.
        CHECK(burst_phase(MobBehaviour::FractureSprint, 7u, 0u, kFractureRange) !=
              BurstPhase::Idle);
        CHECK(burst_phase(MobBehaviour::FractureSprint, 7u, 0u,
                          kFractureRange + 0.001f) == BurstPhase::Idle);
        // Which means a Трескотник closing from its own 18 m sight is an ordinary
        // monster for the first 10.5 m of it.
        CHECK(burst_phase(MobBehaviour::FractureSprint, 7u, 0u, 18.0f) ==
              BurstPhase::Idle);

        std::uint64_t win = 0, spr = 0, stag = 0, idle = 0;
        for (std::uint64_t t = 0; t < kFractureCycleTicks; ++t) {
            switch (burst_phase(MobBehaviour::FractureSprint, 7u, t, 2.0f)) {
                case BurstPhase::Windup:  ++win;  break;
                case BurstPhase::Sprint:  ++spr;  break;
                case BurstPhase::Stagger: ++stag; break;
                case BurstPhase::Idle:    ++idle; break;
            }
        }
        std::fprintf(stderr,
                     "[behaviours] FractureSprint cycle %llu ticks = %.3f s: windup "
                     "%llu, sprint %llu, stagger %llu, idle %llu\n",
                     static_cast<unsigned long long>(kFractureCycleTicks),
                     static_cast<double>(kFractureCycleTicks) /
                         static_cast<double>(kSimHz),
                     static_cast<unsigned long long>(win),
                     static_cast<unsigned long long>(spr),
                     static_cast<unsigned long long>(stag),
                     static_cast<unsigned long long>(idle));
        CHECK(win == kFractureWindupTicks);
        CHECK(spr == kFractureSprintTicks);
        CHECK(stag == kFractureStaggerTicks);
        CHECK(idle == 0u);   // in range, every tick belongs to some phase
        const float cycleSec =
            static_cast<float>(kFractureCycleTicks) / static_cast<float>(kSimHz);
        const float authored =
            kFractureWindupSec + kFractureSprintSec + kFractureStaggerSec;
        CHECK(std::fabs(cycleSec - authored) < 3.0f / static_cast<float>(kSimHz));

        // Deterministic: the same (id, tick) is the same phase, always. This is the
        // property that lets two systems read the cycle without sharing state.
        for (std::uint64_t t = 0; t < 64u; ++t)
            CHECK(burst_phase(MobBehaviour::FractureSprint, 7u, t, 2.0f) ==
                  burst_phase(MobBehaviour::FractureSprint, 7u, t, 2.0f));
        // ...and periodic, so it cannot drift over a long session.
        CHECK(burst_phase(MobBehaviour::FractureSprint, 7u, 5u, 2.0f) ==
              burst_phase(MobBehaviour::FractureSprint, 7u, 5u + kFractureCycleTicks,
                          2.0f));
        CHECK(burst_phase(MobBehaviour::FractureSprint, 7u, 5u, 2.0f) ==
              burst_phase(MobBehaviour::FractureSprint, 7u,
                          5u + kFractureCycleTicks * 4096u, 2.0f));

        std::size_t phaseSeen[4] = {0, 0, 0, 0};
        for (std::uint32_t id = 0; id < 64u; ++id)
            ++phaseSeen[static_cast<std::size_t>(
                burst_phase(MobBehaviour::FractureSprint, id, 500u, 2.0f))];
        std::fprintf(stderr,
                     "[behaviours] ...64 identities on one tick: idle %zu, windup %zu, "
                     "sprint %zu, stagger %zu\n",
                     phaseSeen[0], phaseSeen[1], phaseSeen[2], phaseSeen[3]);
        CHECK(phaseSeen[0] == 0u);   // all in range, so none idle
        CHECK(phaseSeen[1] > 0u);
        CHECK(phaseSeen[2] > 0u);
        CHECK(phaseSeen[3] > 0u);

        // The multipliers, and the fact that the two frozen phases really are zero.
        CHECK(burst_speed_mult(BurstPhase::Idle) == 1.0f);
        CHECK(burst_speed_mult(BurstPhase::Windup) == 0.0f);
        CHECK(burst_speed_mult(BurstPhase::Sprint) == kFractureSprintMult);
        CHECK(burst_speed_mult(BurstPhase::Stagger) == 0.0f);
        CHECK(burst_damage_mult(BurstPhase::Sprint) == kFractureBurstDamage);
        CHECK(burst_damage_mult(BurstPhase::Idle) == 1.0f);
        CHECK(burst_damage_mult(BurstPhase::Windup) == 1.0f);
        CHECK(burst_damage_mult(BurstPhase::Stagger) == 1.0f);

        float sum = 0.0f;
        for (std::uint64_t t = 0; t < kFractureCycleTicks; ++t)
            sum += burst_speed_mult(
                burst_phase(MobBehaviour::FractureSprint, 7u, t, 2.0f));
        const float meanMult = sum / static_cast<float>(kFractureCycleTicks);
        std::fprintf(stderr,
                     "[behaviours] ...mean speed over one cycle: x%.4f (frozen %.0f%% "
                     "of it)\n",
                     meanMult,
                     100.0 * static_cast<double>(kFractureWindupTicks +
                                                 kFractureStaggerTicks) /
                         static_cast<double>(kFractureCycleTicks));
        CHECK(meanMult < 1.0f);
        CHECK(meanMult > 0.5f);   // and not so slow that it never arrives
        // Out of range it is exactly unmodified — the 68 other kinds and every
        // approaching Трескотник must be bit-for-bit what they are today.
        CHECK(burst_speed_mult(burst_phase(MobBehaviour::FractureSprint, 7u, 500u,
                                          40.0f)) == 1.0f);
        CHECK(burst_speed_mult(burst_phase(MobBehaviour::Plain, 7u, 500u, 1.0f)) ==
              1.0f);
    }

    {
        const vec3 fwdX{1.0f, 0.0f, 0.0f};
        // Behind the viewer: the delta from viewer to monster opposes the forward.
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, fwdX, -1.0f, 0.0f, 0.0f) ==
              kDeadEchoBackDamage);
        // In front of it: the weak branch.
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, fwdX, 1.0f, 0.0f, 0.0f) ==
              kDeadEchoFacedDamage);
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, fwdX, kDeadEchoBackDot,
                                 -std::sqrt(1.0f - kDeadEchoBackDot *
                                                       kDeadEchoBackDot),
                                 0.0f) == kDeadEchoBackDamage);
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, fwdX,
                                 kDeadEchoBackDot + 0.01f,
                                 -std::sqrt(1.0f - kDeadEchoBackDot *
                                                       kDeadEchoBackDot),
                                 0.0f) == kDeadEchoFacedDamage);
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, fwdX, 0.0f, 0.0f, 0.0f) ==
              kDeadEchoFacedDamage);
        CHECK(facing_damage_mult(MobBehaviour::DeadEcho, fwdX, -40.0f, 0.0f, 0.0f) ==
              kDeadEchoBackDamage);
        // Every other behaviour is untouched, all 47 checked rather than a sample.
        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);
            if (b == MobBehaviour::DeadEcho) continue;
            CHECK(facing_damage_mult(b, fwdX, -1.0f, 0.0f, 0.0f) == 1.0f);
        }
        static_assert(kDeadEchoBackDamage > 1.0f,
                      "back-turned must be a real bonus, not merely no penalty");
        static_assert(kDeadEchoFacedDamage < 1.0f,
                      "facing it must be a real defence, not merely no bonus");

        std::size_t frozenCount = 0, backCount = 0;
        for (int deg = 0; deg < 360; ++deg) {
            const float a = static_cast<float>(deg) * 3.14159265f / 180.0f;
            const float dx = std::cos(a) * 10.0f;   // 10 m out, inside kGazeRange
            const float dy = std::sin(a) * 10.0f;
            const bool frozen =
                gaze_holds(fwdX, dx, dy, 0.0f);
            const bool back = facing_damage_mult(MobBehaviour::DeadEcho, fwdX, dx, dy,
                                                 0.0f) == kDeadEchoBackDamage;
            CHECK(!(frozen && back));
            if (frozen) ++frozenCount;
            if (back) ++backCount;
        }
        std::fprintf(stderr,
                     "[behaviours] facing bands over 360 bearings: gaze-freeze %zu, "
                     "DeadEcho back-turned %zu, overlap 0\n",
                     frozenCount, backCount);
        CHECK(frozenCount > 80u && frozenCount < 100u);
        CHECK(backCount > 140u && backCount < 180u);

        std::size_t frozenV = 0, backV = 0;
        for (int deg = 0; deg < 360; ++deg) {
            const float a = static_cast<float>(deg) * 3.14159265f / 180.0f;
            const float dx = std::cos(a) * 10.0f;
            const float dz = std::sin(a) * 10.0f;
            const bool frozen =
                gaze_holds(fwdX, dx, 0.0f, dz);
            const bool back = facing_damage_mult(MobBehaviour::DeadEcho, fwdX, dx, 0.0f,
                                                 dz) == kDeadEchoBackDamage;
            CHECK(!(frozen && back));
            if (frozen) ++frozenV;
            if (back) ++backV;
        }
        std::fprintf(stderr,
                     "[behaviours] ...и в вертикальной плоскости: заморозка %zu, "
                     "спина %zu (горизонталь: %zu / %zu)\n",
                     frozenV, backV, frozenCount, backCount);
        CHECK(frozenV == frozenCount);
        CHECK(backV == backCount);
    }

    {
        const MobDef& pan = mob_def(MobKind::Panelnik);
        const MobBehaviour wb = MobBehaviour::WallBrace;

        const float asCombatDoesIt =
            static_cast<float>(pan.meleeReachMm) * 0.001f;
        CHECK(behaviour_melee_reach(wb, pan.meleeReachMm, false) == asCombatDoesIt);
        // ...and so must every other behaviour, in BOTH wall states — a reach override
        // that leaked onto another enumerator would be a silent buff to a live kind.
        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);
            if (b == wb) continue;
            CHECK(behaviour_melee_reach(b, pan.meleeReachMm, true) == asCombatDoesIt);
            CHECK(behaviour_melee_reach(b, pan.meleeReachMm, false) == asCombatDoesIt);
        }

        const float braced = behaviour_melee_reach(wb, pan.meleeReachMm, true);
        const float open = behaviour_melee_reach(wb, pan.meleeReachMm, false);
        std::fprintf(stderr,
                     "[behaviours] WallBrace reach: braced %.3f m, open %.3f m (x%.4f)\n",
                     braced, open, braced / open);

        // The authored pair, in metres (таблицы в СИ).
        CHECK(near_eq(braced, kWallBraceReachM));
        CHECK(braced > open);
        // 3.5 / 2.32 = 1.5086. Asserted as a ratio, not a difference, because the
        // ratio is the mechanic and it survives a CSV retune of the open half.
        CHECK(near_eq(braced / open, kWallBraceReachM /
                                         (static_cast<float>(pan.meleeReachMm) * 0.001f),
                      1e-3f));

        std::uint16_t widest = 0;
        std::size_t shorterThanPanelnik = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            if (kMobTable[k].meleeReachMm > widest) widest = kMobTable[k].meleeReachMm;
            if (kMobTable[k].meleeReachMm < pan.meleeReachMm) ++shorterThanPanelnik;
        }
        const float widestM = static_cast<float>(widest) * 0.001f;
        std::fprintf(stderr,
                     "[behaviours] ...widest authored reach %.3f m; %zu of %zu rows are "
                     "SHORTER than an unbraced Панельник\n",
                     widestM, shorterThanPanelnik, kMobKindCount);
        CHECK(braced > widestM);
        // And 3500 really is outside the column's documented 2100..3100, i.e. this could
        // never have been a CSV edit — the row correctly carries the unbraced value.
        CHECK(kWallBraceReachM * 1000.0f > static_cast<float>(widest));
        // Only Рой (2.1) is shorter, so "shorter than a Сборка" is not rhetoric.
        CHECK(shorterThanPanelnik == 1u);

        std::size_t flagOnly = 0, gated = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            const MobBehaviour b = static_cast<MobBehaviour>(kMobTable[k].behaviour);
            if (has_flag(kMobTable[k].aiFlags, AiFlag::WallBias)) ++flagOnly;
            if (wall_query_needed(kMobTable[k].aiFlags, b)) ++gated;
        }
        std::fprintf(stderr,
                     "[behaviours] ...combat wall query: %zu kinds today, %zu after the "
                     "gate widens\n",
                     flagOnly, gated);
        CHECK(flagOnly == 4u);
        CHECK(gated == 5u);
    }

    // ---- 12. WallBrace armour: the first INCOMING multiplier in the file -----
    {
        const MobBehaviour wb = MobBehaviour::WallBrace;
        CHECK(behaviour_incoming_mult(wb, true) == kWallBraceIncoming);
        CHECK(behaviour_incoming_mult(wb, false) == 1.0f);
        static_assert(kWallBraceIncoming < 1.0f, "braced must REDUCE incoming damage");
        static_assert(kWallBraceIncoming > 0.0f, "braced must not be immunity");
        // No other behaviour has incoming armour — all 47 checked, both wall states.
        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);
            if (b == wb) continue;
            CHECK(behaviour_incoming_mult(b, true) == 1.0f);
            CHECK(behaviour_incoming_mult(b, false) == 1.0f);
        }

        static_assert(static_cast<int>(1.0f * kWallBraceIncoming) == 0,
                      "a 1-point hit truncates to ZERO through this multiplier: the "
                      "caller must floor at 1 or a braced Панельник is chip-immune");
        static_assert(static_cast<int>(2.0f * kWallBraceIncoming) == 1,
                      "and a 2-point hit does not, so the floor binds only at the edge");

        CHECK(behaviour_move_mult(wb, true).mult > behaviour_move_mult(wb, false).mult);
        CHECK(behaviour_melee_reach(wb, 2320u, true) >
              behaviour_melee_reach(wb, 2320u, false));
        CHECK(behaviour_incoming_mult(wb, true) < behaviour_incoming_mult(wb, false));
        CHECK(behaviour_melee_reach(wb, 2320u, false) == 2320.0f * 0.001f);
        CHECK(behaviour_incoming_mult(wb, false) == 1.0f);
    }

    {
        const MobBehaviour cs = MobBehaviour::CrowdShove;
        const MobDef& dikiy = mob_def(MobKind::DikiyMertvyak);
        CHECK(dikiy.behaviour == static_cast<std::uint8_t>(cs));
        // Neither a wall flag nor a wall behaviour, which is what makes the precedence
        // question below structural rather than a tuning accident.
        CHECK(!has_flag(dikiy.aiFlags, AiFlag::WallBias));
        CHECK(!wall_query_needed(dikiy.aiFlags, cs));
        CHECK(dikiy.hp == 22);
        CHECK(dikiy.packMode == static_cast<std::uint8_t>(MobPackMode::Crowd));

        // Untouched is EXACTLY 1.0, so a fresh Дикий Мертвяк is bit-for-bit what it is
        // today. The reference computes `1 + min(1.2, charge) * 0.18` with charge 0.
        CHECK(behaviour_hurt_move_mult(cs, 22, 22) == 1.0f);
        // One point of damage is enough — the reference's predicate is `hp < startHp`,
        // not a fraction, so there is no threshold to tune and none is invented here.
        CHECK(behaviour_hurt_move_mult(cs, 21, 22) == kCrowdShoveHurtSpeed);
        CHECK(behaviour_hurt_move_mult(cs, 1, 22) == kCrowdShoveHurtSpeed);
        static_assert(kCrowdShoveHurtSpeed < 1.0f, "being hurt must cost pace");

        CHECK(behaviour_hurt_move_mult(cs, 0, 0) == 1.0f);
        CHECK(behaviour_hurt_move_mult(cs, 10, -5) == 1.0f);
        // Over-healed is not "hurt": hp > maxHp falls through to 1.0.
        CHECK(behaviour_hurt_move_mult(cs, 30, 22) == 1.0f);
        // Dead is still "hurt" — no special case, because a corpse is not this
        // function's problem and a branch for it would be untestable dead code.
        CHECK(behaviour_hurt_move_mult(cs, 0, 22) == kCrowdShoveHurtSpeed);

        // Every other behaviour is untouched at both health states, all 47 checked.
        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);
            if (b == cs) continue;
            CHECK(behaviour_hurt_move_mult(b, 1, 100) == 1.0f);
            CHECK(behaviour_hurt_move_mult(b, 100, 100) == 1.0f);
        }

        std::size_t bothPaces = 0;
        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);
            const bool wallPace = behaviour_move_mult(b, true).claimed ||
                                  behaviour_move_mult(b, false).claimed;
            const bool healthPace = behaviour_hurt_move_mult(b, 1, 100) != 1.0f ||
                                    behaviour_hurt_move_mult(b, 100, 100) != 1.0f;
            if (wallPace && healthPace) ++bothPaces;
        }
        std::fprintf(stderr,
                     "[behaviours] CrowdShove hurt pace x%.4f; %zu enumerators answer "
                     "BOTH a wall pace and a health pace\n",
                     kCrowdShoveHurtSpeed, bothPaces);
        CHECK(bothPaces == 0u);
        std::size_t burstAndHurt = 0;
        for (std::size_t i = 0; i < static_cast<std::size_t>(MobBehaviour::Count); ++i) {
            const MobBehaviour b = static_cast<MobBehaviour>(i);
            const bool healthPace = behaviour_hurt_move_mult(b, 1, 100) != 1.0f;
            if (!healthPace) continue;
            bool burstPace = false;
            for (std::uint64_t t = 0; t < kFractureCycleTicks; ++t)
                if (burst_speed_mult(burst_phase(b, 42u, t, 1.0f)) != 1.0f)
                    burstPace = true;
            if (burstPace) ++burstAndHurt;
        }
        CHECK(burstAndHurt == 0u);
        std::size_t gatedHealthKinds = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            const MobBehaviour b = static_cast<MobBehaviour>(kMobTable[k].behaviour);
            if (!wall_query_needed(kMobTable[k].aiFlags, b)) continue;
            if (behaviour_hurt_move_mult(b, 1, 100) != 1.0f) ++gatedHealthKinds;
        }
        CHECK(gatedHealthKinds == 0u);
    }

    {
        Registry reg14;
        NpcPool pool14;
        pool14.init();

        const vec3 bracedPos{111.0f, 101.0f, 3.0f};  // cell 55, 50, 1; wall is at 56, 50, 1
        const vec3 openPos{101.0f, 111.0f, 3.0f};    // cell 50, 55, 1; open air

        const Entity wallPan = spawn_at(reg14, layer, MobKind::Panelnik, bracedPos);
        const Entity openPan = spawn_at(reg14, layer, MobKind::Panelnik, openPos);

        // 10 raw Kinetic damage to braced vs open Panelnik
        DamageResult rBraced = apply_damage(reg14, pool14, wallPan, 10, DamageChannel::Kinetic, entt::null, &grid);
        DamageResult rOpen = apply_damage(reg14, pool14, openPan, 10, DamageChannel::Kinetic, entt::null, &grid);

        // Braced takes round(10 * 0.58) = 6 damage. Open takes 10 damage.
        CHECK(rBraced.applied == 6);
        CHECK(rOpen.applied == 10);
        CHECK(rBraced.applied < rOpen.applied);

        // Edge case: 1 raw damage to braced Panelnik must floor at 1 (not 0)
        const Entity wallPan2 = spawn_at(reg14, layer, MobKind::Panelnik, bracedPos);
        DamageResult rChip = apply_damage(reg14, pool14, wallPan2, 1, DamageChannel::Kinetic, entt::null, &grid);
        CHECK(rChip.applied == 1);
    }

    {
        const vec3 playerPos{100.0f, 100.0f, 3.0f};

        const MobDef& def = kMobTable[static_cast<std::size_t>(MobKind::Bezekhiy)];
        const float baseDmg = static_cast<float>(mob_hp_at_level(def.dmg, 1));
        const std::int16_t expectedBehind = static_cast<std::int16_t>(baseDmg * 1.55f);
        const std::int16_t expectedFacing = static_cast<std::int16_t>(baseDmg * 0.72f);

        // DeadEcho behind player at (98.5, 100, 3)
        {
            Registry regBehind;
            NpcPool poolBehind;
            poolBehind.init();
            EventBus busBehind;
            const Entity pEnt = spawn_viewer(regBehind, layer, playerPos);
            regBehind.get<CameraTag>(pEnt).yaw = 0.0f;
            regBehind.emplace<MobRef>(pEnt, MobRef{0, 1, 1000, 1000});

            const vec3 behindPos{98.5f, 100.0f, 3.0f};
            spawn_at(regBehind, layer, MobKind::Bezekhiy, behindPos);

            // Взгляд человека пишет проход, из камеры; (1,0,0) при yaw = 0 —
            // монстр за спиной, пеленг жертва→монстр равен (−1.5, 0, 0).
            (void)look_step(regBehind, layer, steer_frame_of(nullptr), 0);
            CHECK(regBehind.get<const Look>(pEnt).dir.x == 1.0f);
            std::uint32_t swings = mob_attack_step(regBehind, grid, poolBehind, busBehind, layer, 0.008f, 0);
            CHECK(swings == 1u);
            const MobRef& pMob = regBehind.get<MobRef>(pEnt);
            CHECK(1000 - pMob.hp == expectedBehind);
        }

        // DeadEcho in front of player at (101.5, 100, 3)
        {
            Registry regFacing;
            NpcPool poolFacing;
            poolFacing.init();
            EventBus busFacing;
            const Entity pEnt = spawn_viewer(regFacing, layer, playerPos);
            regFacing.get<CameraTag>(pEnt).yaw = 0.0f;
            regFacing.emplace<MobRef>(pEnt, MobRef{0, 1, 1000, 1000});

            const vec3 facingPos{101.5f, 100.0f, 3.0f};
            spawn_at(regFacing, layer, MobKind::Bezekhiy, facingPos);

            // Та же камера, тот же писатель — монстр теперь ПЕРЕД лицом.
            (void)look_step(regFacing, layer, steer_frame_of(nullptr), 0);
            CHECK(regFacing.get<const Look>(pEnt).dir.x == 1.0f);
            std::uint32_t swings = mob_attack_step(regFacing, grid, poolFacing, busFacing, layer, 0.008f, 0);
            CHECK(swings == 1u);
            const MobRef& pMob = regFacing.get<MobRef>(pEnt);
            CHECK(1000 - pMob.hp == expectedFacing);
        }

        CHECK(expectedBehind > expectedFacing);
    }

    {
        Registry r;
        NpcPool p;
        p.init();
        EventBus b;
        seed_floor_population(p, /*floor=*/0, /*n=*/1, /*seed=*/7u);
        const NpcId rid = 0;
        const Entity person = embody_as_player(r, p, rid, layer);
        CHECK(person != entt::null);
        if (person != entt::null) {
            const vec3 at{100.0f, 100.0f, 3.0f};
            r.get<Transform>(person).pos = at;
            r.get<CameraTag>(person).yaw = 0.0f;  // взгляд +x — на Скульптуру
            const Entity sc = spawn_at(r, layer, MobKind::Sculpture,
                                       vec3{at.x + 1.5f, at.y, at.z});
            const std::int16_t hp0 = p.hp(rid);
            std::uint32_t swings = 0;
            std::uint64_t t = 0;
            for (; t < 64; ++t) {
                (void)look_step(r, layer, steer_frame_of(nullptr), 0);
                (void)gaze_lock_step(r, p, layer, t);
                swings += mob_attack_step(r, grid, p, b, layer, kSimDt, t);
            }
            const bool movedLocked = locked_now<MoveLock>(r, sc, t - 1);
            const bool actLocked = locked_now<ActLock>(r, sc, t - 1);
            CHECK(movedLocked && actLocked);   // оба замка — по одному флагу каждый
            CHECK(swings == 0u);               // под взглядом не бьёт
            CHECK(p.hp(rid) == hp0);

            // Отвернулся — замков нет, удар проходит той же дверью.
            r.get<CameraTag>(person).yaw = 3.14159265f;
            std::uint32_t freeSwings = 0;
            for (std::uint64_t k = 0; k < 64 && freeSwings == 0; ++k, ++t) {
                (void)look_step(r, layer, steer_frame_of(nullptr), 0);
                (void)gaze_lock_step(r, p, layer, t);
                freeSwings += mob_attack_step(r, grid, p, b, layer, kSimDt, t);
            }
            CHECK(!locked_now<ActLock>(r, sc, t));
            CHECK(freeSwings >= 1u);
            CHECK(p.hp(rid) < hp0);
            std::printf("[behaviours] замки под взглядом: 64 тика под взглядом — "
                        "%u ударов, отвернулся — %u, здоровье %d -> %d\n",
                        swings, freeSwings, hp0, p.hp(rid));
        }
    }

    // ---- 16. Combat Integration: FractureSprint burst damage multiplier -----
    {
        const vec3 playerPos{100.0f, 100.0f, 3.0f};
        const vec3 mobPos{100.8f, 100.0f, 3.0f};

        const MobDef& def = kMobTable[static_cast<std::size_t>(MobKind::Treskotnik)];
        const float baseDmg = static_cast<float>(mob_hp_at_level(def.dmg, 1));
        const std::int16_t expectedSprint = static_cast<std::int16_t>(baseDmg * 1.45f);
        const std::int16_t expectedNormal = static_cast<std::int16_t>(baseDmg * 1.00f);

        // Sprint phase test
        {
            Registry regSprint;
            NpcPool poolSprint;
            poolSprint.init();
            EventBus busSprint;
            const Entity pEnt = spawn_viewer(regSprint, layer, playerPos);
            regSprint.emplace<MobRef>(pEnt, MobRef{0, 1, 1000, 1000});

            const Entity tresk = spawn_at(regSprint, layer, MobKind::Treskotnik, mobPos);
            const std::uint32_t mobId = static_cast<std::uint32_t>(entt::to_integral(tresk));

            std::uint64_t sprintTick = 0;
            for (std::uint64_t t = 0; t < kFractureCycleTicks; ++t) {
                if (burst_phase(MobBehaviour::FractureSprint, mobId, t, 1.5f) == BurstPhase::Sprint) {
                    sprintTick = t;
                    break;
                }
            }

            std::uint32_t swings = mob_attack_step(regSprint, grid, poolSprint, busSprint, layer, 0.008f, sprintTick);
            CHECK(swings == 1u);
            const MobRef& pMob = regSprint.get<MobRef>(pEnt);
            CHECK(1000 - pMob.hp == expectedSprint);
        }

        // Stagger phase test (normal 1.0x damage)
        {
            Registry regStagger;
            NpcPool poolStagger;
            poolStagger.init();
            EventBus busStagger;
            const Entity pEnt = spawn_viewer(regStagger, layer, playerPos);
            regStagger.emplace<MobRef>(pEnt, MobRef{0, 1, 1000, 1000});

            const Entity tresk = spawn_at(regStagger, layer, MobKind::Treskotnik, mobPos);
            const std::uint32_t mobId = static_cast<std::uint32_t>(entt::to_integral(tresk));

            std::uint64_t staggerTick = 0;
            for (std::uint64_t t = 0; t < kFractureCycleTicks; ++t) {
                if (burst_phase(MobBehaviour::FractureSprint, mobId, t, 1.5f) == BurstPhase::Stagger) {
                    staggerTick = t;
                    break;
                }
            }

            std::uint32_t swings = mob_attack_step(regStagger, grid, poolStagger, busStagger, layer, 0.008f, staggerTick);
            CHECK(swings == 1u);
            const MobRef& pMob = regStagger.get<MobRef>(pEnt);
            CHECK(1000 - pMob.hp == expectedNormal);
        }

        CHECK(expectedSprint > expectedNormal);
    }

    // ---- 17. Combat Integration: DebrisLurker precedence (no double mult) ---
    {
        const MobDef& def = kMobTable[static_cast<std::size_t>(MobKind::Rebar)];
        const float baseDmg = static_cast<float>(mob_hp_at_level(def.dmg, 1));
        const std::int16_t expectedCover = static_cast<std::int16_t>(baseDmg * 1.25f);
        const std::int16_t expectedOpen = static_cast<std::int16_t>(baseDmg * 0.75f);

        // DebrisLurker near wall (cover: 1.25x)
        {
            Registry regCover;
            NpcPool poolCover;
            poolCover.init();
            EventBus busCover;

            const vec3 playerPos{111.0f, 100.0f, 3.0f}; // distance 1.0m from mob
            const Entity pEnt = spawn_viewer(regCover, layer, playerPos);
            regCover.emplace<MobRef>(pEnt, MobRef{0, 1, 1000, 1000});

            const vec3 bracedPos{111.0f, 100.8f, 3.0f}; // cell (55, 50, 1), wall at (56, 50, 1)
            spawn_at(regCover, layer, MobKind::Rebar, bracedPos);

            std::uint32_t swings = mob_attack_step(regCover, grid, poolCover, busCover, layer, 0.008f, 0);
            CHECK(swings == 1u);
            const MobRef& pMob = regCover.get<MobRef>(pEnt);
            // 1.25x damage in cover (verifying it is NOT 1.25 * 1.20 = 1.50x!)
            CHECK(1000 - pMob.hp == expectedCover);
        }

        // DebrisLurker in open (open: 0.75x)
        {
            Registry regOpen;
            NpcPool poolOpen;
            poolOpen.init();
            EventBus busOpen;

            const vec3 playerPos{101.0f, 110.0f, 3.0f};
            const Entity pEnt = spawn_viewer(regOpen, layer, playerPos);
            regOpen.emplace<MobRef>(pEnt, MobRef{0, 1, 1000, 1000});

            const vec3 openPos{101.0f, 110.8f, 3.0f};
            spawn_at(regOpen, layer, MobKind::Rebar, openPos);

            std::uint32_t swings = mob_attack_step(regOpen, grid, poolOpen, busOpen, layer, 0.008f, 0);
            CHECK(swings == 1u);
            const MobRef& pMob = regOpen.get<MobRef>(pEnt);
            CHECK(1000 - pMob.hp == expectedOpen);
        }

        CHECK(expectedCover > expectedOpen);
    }

    {
        EventBus bus18;
        const MeleeDef& fist = unarmed_melee();
        CHECK(fist.dmg >= 1);

        // Braced: player at cell 54,50 looking +X; Panelnik at 55,50 (wall at 56,50).
        // Reach bare = 1.0 м (таблица в СИ) + slack ≈ 1.9 m; 0.8 m gap (2 m misses).
        {
            Registry regB;
            NpcPool poolB;
            poolB.init();
            const Entity self = spawn_viewer(regB, layer, vec3{109.2f, 100.0f, 3.0f});
            regB.get<CameraTag>(self).yaw = 0.0f;   // +X
            regB.get<CameraTag>(self).pitch = 0.0f;
            const Entity pan = spawn_at(regB, layer, MobKind::Panelnik,
                                        vec3{110.0f, 100.0f, 3.0f});
            // High HP so fist never kills; we only care about applied soak.
            regB.get<MobRef>(pan).hp = 500;
            regB.get<MobRef>(pan).maxHp = 500;
            const std::int16_t hp0 = regB.get<MobRef>(pan).hp;
            CHECK(player_melee_step(regB, poolB, bus18, layer, 0.016f,
                                    /*wantsAttack=*/true, /*tick=*/1u,
                                    &grid, /*carves=*/nullptr) == true);
            const std::int16_t applied =
                static_cast<std::int16_t>(hp0 - regB.get<MobRef>(pan).hp);
            const int expect = static_cast<int>(
                static_cast<float>(fist.dmg) * kWallBraceIncoming + 0.5f);
            const int floorExpect = (expect < 1 && fist.dmg > 0) ? 1 : expect;
            CHECK(applied == static_cast<std::int16_t>(floorExpect));
            CHECK(applied < static_cast<std::int16_t>(fist.dmg));
            std::printf("[behaviours] MELEEGRID braced: raw=%u applied=%d "
                        "(expect %d @ x%.2f)\n",
                        static_cast<unsigned>(fist.dmg),
                        static_cast<int>(applied), floorExpect,
                        kWallBraceIncoming);
        }

        {
            Registry regO;
            NpcPool poolO;
            poolO.init();
            // Player south of open pan, looking +Y.
            const Entity self = spawn_viewer(regO, layer, vec3{100.0f, 109.2f, 3.0f});
            regO.get<CameraTag>(self).yaw = 1.5707963f;  // +Y
            regO.get<CameraTag>(self).pitch = 0.0f;
            const Entity pan = spawn_at(regO, layer, MobKind::Panelnik,
                                        vec3{100.0f, 110.0f, 3.0f});
            regO.get<MobRef>(pan).hp = 500;
            regO.get<MobRef>(pan).maxHp = 500;
            const std::int16_t hp0 = regO.get<MobRef>(pan).hp;
            CHECK(player_melee_step(regO, poolO, bus18, layer, 0.016f,
                                    /*wantsAttack=*/true, /*tick=*/1u,
                                    &grid, /*carves=*/nullptr) == true);
            const std::int16_t applied =
                static_cast<std::int16_t>(hp0 - regO.get<MobRef>(pan).hp);
            CHECK(applied == static_cast<std::int16_t>(fist.dmg));
            std::printf("[behaviours] MELEEGRID open: raw=%u applied=%d\n",
                        static_cast<unsigned>(fist.dmg),
                        static_cast<int>(applied));
        }
    }
}
