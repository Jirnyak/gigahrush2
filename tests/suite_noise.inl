#include <ctime>

#include "core/tick.h"
#include "game/investigate.h"
#include "game/look.h"
#include "game/noise.h"
#include "game/perceive.h"

namespace sound_field_detail {

inline bool near_eq(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

struct TwoRoomScene {
    World w;
    FloorRooms fr;
    MaskGroup door;
    ClearanceField clear;
    SoundField sf;
    const SubField<CellType>* subMat = nullptr;
    vec3 srcPos{47.0f, 43.0f, 20.9f};
    vec3 dstPos{55.0f, 43.0f, 20.9f};
    vec3 doorCentre{51.0f, 47.0f, 21.0f};
};

inline void build_two_room_scene(TwoRoomScene& s) {
    rooms_reset(s.fr);
    for (int z = 9; z <= 12; ++z)
        for (int y = 19; y <= 25; ++y)
            for (int x = 21; x <= 29; ++x)
                s.w.grid().fill_cell(x, y, z, kMatConcrete);

    for (int z = 10; z <= 11; ++z)
        for (int y = 20; y <= 24; ++y) {
            for (int x = 22; x <= 24; ++x) s.w.grid().clear_cell(x, y, z);
            for (int x = 26; x <= 28; ++x) s.w.grid().clear_cell(x, y, z);
        }
    s.w.grid().clear_cell(25, 23, 10);

    const RoomBox r1{22, 20, 10, 3, 5, 2};
    const RoomBox r2{26, 20, 10, 3, 5, 2};
    CHECK(room_declare(s.fr, &r1, 1, 0u, 0u) == 1);
    CHECK(room_declare(s.fr, &r2, 1, 0u, 0u) == 2);

    SubMask leaf;
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy) {
            leaf.set(sub_bit(3, sy, sz));
            leaf.set(sub_bit(4, sy, sz));
        }
    s.door.props = kMaskDoor;
    s.door.mat = kMatDoorSteel;
    s.door.cells.push_back(
        MaskCell{static_cast<std::uint32_t>(macro_index(25, 23, 10)), leaf});
    s.door.centre = s.doorCentre;

    Registry doorReg;
    std::vector<std::uint32_t> dirty;
    CHECK(door_close(s.w, s.door, doorReg, 0, dirty));
    CHECK(door_closed(s.w, s.door));

    s.clear.build(s.w.grid());
    CHECK(s.clear.built());
    s.subMat = s.w.subfields().find<CellType>(kSubMaterialName);
    CHECK(s.subMat != nullptr);
    bake_sound_field(s.fr, s.clear, s.w.grid(), &s.door, 1, s.sf, s.subMat);
    CHECK(s.sf.built());
}

} // namespace sound_field_detail

static void test_sound_mass_law_and_materials() {
    using namespace sound_field_detail;

    World w;
    SoundField emptySf;
    const vec3 src{23.0f, 21.0f, 3.0f};
    const vec3 dst{27.0f, 21.0f, 3.0f};

    w.grid().fill_cell(12, 10, 1, kMatConcrete);
    const SoundMassRay rayConcrete =
        sound_trace_mass(w.grid(), nullptr, src, dst);
    CHECK(near_eq(rayConcrete.directDistM, 4.0f, 1e-2f));
    CHECK(near_eq(rayConcrete.solidMetres, 2.0f, 1e-2f));
    CHECK(rayConcrete.surfaceMassKgM2 > 4700.0f &&
          rayConcrete.surfaceMassKgM2 <= kAcousticMassCapKgM2);
    CHECK(rayConcrete.hitLiquidBoundary == 0u);

    const SoundEval evConcrete =
        sound_eval_point(&emptySf, w.grid(), nullptr, src, dst, 24.0f, 1.0f);
    CHECK(!evConcrete.audible);
    CHECK(!evConcrete.viaAir);
    CHECK(evConcrete.gain01 == 0.0f);
    CHECK(evConcrete.effectiveDistM > 24.0f);

    w.grid().clear_cell(12, 10, 1);
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy) {
            w.grid().mask(12, 10, 1).set(sub_bit(3, sy, sz));
            set_sub_material(w, 12, 10, 1, 3, sy, sz, kMatGlass);
        }
    const SubField<CellType>* subMat =
        w.subfields().find<CellType>(kSubMaterialName);
    CHECK(subMat != nullptr);
    CHECK(kMatLightPass[kMatGlass] != 0);

    const SoundMassRay rayGlass =
        sound_trace_mass(w.grid(), subMat, src, dst);
    CHECK(near_eq(rayGlass.solidMetres, 0.25f, 1e-2f));
    CHECK(rayGlass.surfaceMassKgM2 > 210.0f &&
          rayGlass.surfaceMassKgM2 < 230.0f);
    CHECK(rayGlass.surfaceMassKgM2 < rayConcrete.surfaceMassKgM2);

    const SoundEval evGlass =
        sound_eval_point(&emptySf, w.grid(), subMat, src, dst, 24.0f, 1.0f);
    CHECK(evGlass.audible);
    CHECK(evGlass.gain01 > 0.0f);
    CHECK(evGlass.cutoffHz < 20000.0f);
    CHECK(evGlass.cutoffHz > evConcrete.cutoffHz);

    w.grid().set_cell(20, 10, 1, kMatWater);
    const vec3 airA{39.0f, 21.0f, 3.0f};
    const vec3 watB{40.1f, 21.0f, 3.0f};
    const vec3 watC{41.9f, 21.0f, 3.0f};
    const vec3 airD{43.0f, 21.0f, 3.0f};

    const SoundMassRay airToWater =
        sound_trace_mass(w.grid(), subMat, airA, watB);
    CHECK(airToWater.hitLiquidBoundary == 1u);
    CHECK(airToWater.surfaceMassKgM2 >= kAcousticLiquidIfaceKgM2);
    CHECK(airToWater.surfaceMassKgM2 < kAcousticLiquidIfaceKgM2 + 150.0f);

    const SoundMassRay waterToAir =
        sound_trace_mass(w.grid(), subMat, watC, airD);
    CHECK(waterToAir.hitLiquidBoundary == 1u);
    CHECK(waterToAir.surfaceMassKgM2 >= kAcousticLiquidIfaceKgM2);
    CHECK(waterToAir.surfaceMassKgM2 < kAcousticLiquidIfaceKgM2 + 50.0f);

    const SoundMassRay inWater = sound_trace_mass(
        w.grid(), subMat, vec3{40.25f, 21.0f, 3.0f}, vec3{41.25f, 21.0f, 3.0f});
    CHECK(inWater.hitLiquidBoundary == 0u);
    CHECK(inWater.surfaceMassKgM2 > 45.0f && inWater.surfaceMassKgM2 < 55.0f);
}

static void test_sound_door_and_breach_portal() {
    using namespace sound_field_detail;

    TwoRoomScene s;
    build_two_room_scene(s);

    const SoundEval evClosed = sound_eval_point(
        &s.sf, s.w.grid(), s.subMat, s.srcPos, s.dstPos, 24.0f, 1.0f);
    CHECK(!evClosed.viaAir);
    CHECK(!evClosed.audible);

    std::vector<std::uint32_t> dirty;
    door_open(s.w, s.door, dirty);
    CHECK(!door_closed(s.w, s.door));
    CHECK(sound_field_sync_doors(s.sf, s.w.grid(), s.subMat, &s.door, 1) > 0u);

    const SoundEval evOpen = sound_eval_point(
        &s.sf, s.w.grid(), s.subMat, s.srcPos, s.dstPos, 24.0f, 1.0f);
    CHECK(evOpen.audible);
    CHECK(evOpen.viaAir);
    CHECK(near_eq(evOpen.apparentPos.x, s.doorCentre.x, 1e-3f));
    CHECK(near_eq(evOpen.apparentPos.y, s.doorCentre.y, 1e-3f));
    CHECK(near_eq(evOpen.apparentPos.z, s.doorCentre.z, 1e-3f));

    s.w.grid().clear_cell(25, 21, 10);
    s.clear.patch(s.w.grid(), 25, 21, 10);
    const std::uint32_t breachCi =
        static_cast<std::uint32_t>(macro_index(25, 21, 10));
    CHECK(sound_field_patch_cells(s.sf, s.w.grid(), s.clear, &breachCi, 1,
                                  &s.door, 1, s.subMat) > 0u);
    CHECK(s.sf.dynamicCount > 0u);

    const SoundEval evBreach = sound_eval_point(
        &s.sf, s.w.grid(), s.subMat, s.srcPos, s.dstPos, 24.0f, 1.0f);
    CHECK(evBreach.audible);
    CHECK(evBreach.viaAir);
    CHECK(evBreach.effectiveDistM < evOpen.effectiveDistM);
    CHECK(evBreach.effectiveDistM < 9.0f);
}

static void test_sound_perceive_steers_to_portal() {
    using namespace sound_field_detail;

    TwoRoomScene s;
    build_two_room_scene(s);

    Registry reg;
    NpcPool pool;
    pool.init();
    FactionRelations rel = kBaseFactionMatrix;
    NoiseField nf;
    ZoneNav zn;
    zone_fixture::arm_zones_one(zn);

    const NpcId pid = pool.spawn();
    pool.height_mm(pid) = 1750;
    const Entity shooter = embody_as_player(reg, pool, pid, 0);
    CHECK(shooter != entt::null);
    reg.get<Transform>(shooter).pos = s.srcPos;

    Inventory& inv = pool.inventory(pid);
    ItemId gun = kInvalidItem;
    const RangedDef* def = nullptr;
    for (const ItemId id : item_rows()) {
        if (def) break;
        const RangedDef* d = ranged_for_item(id);
        if (d && d->dmg >= 100) {
            gun = id;
            def = d;
        }
    }
    CHECK(def != nullptr);
    if (def == nullptr) return;
    inv.slots[0] = ItemSlot{gun, 1};
    inv.slots[1] = ItemSlot{def->ammo, 40};
    equip_item(inv, reg.get<Equipped>(shooter), 0);
    reg.emplace_or_replace<PlayerRanged>(
        shooter, PlayerRanged{{GunHand{def->magazine, gun}, GunHand{}}, 0, 0});

    const Entity mob = reg.create();
    reg.emplace<Transform>(mob, Transform{s.dstPos, 0});
    reg.emplace<Velocity>(mob, Velocity{});
    reg.emplace<MobRef>(
        mob, MobRef{static_cast<std::uint8_t>(MobKind::Zombie), 1, 40, 40});
    reg.emplace<Look>(mob, Look{vec3{1.0f, 0.0f, 0.0f}});
    reg.emplace<AABB>(mob, AABB{vec3{0.4f, 0.4f, 0.9f}});

    CHECK(fire_hands(reg, pool, 0, true, false, giga::kSimDt, 0, &nf) == 1u);
    CHECK(nf.live() == 1u);

    for (std::uint64_t t = 0; t < kPerceivePeriod; ++t) {
        const PerceiveTick pt =
            perceive_step(reg, s.w.grid(), nf, pool, foe_masks(rel), 0, t,
                          nullptr, &zn, &s.sf, s.subMat);
        CHECK(pt.sawFoe == 0u);
        CHECK(pt.heard == 0u);
        CHECK(pt.claimNoise == 0u);
        CHECK(reg.try_get<Steer>(mob) == nullptr);
    }

    std::vector<std::uint32_t> dirty;
    door_open(s.w, s.door, dirty);
    CHECK(sound_field_sync_doors(s.sf, s.w.grid(), s.subMat, &s.door, 1) > 0u);

    const vec3 toDoor = wrap_delta3(s.dstPos, s.doorCentre, kWorldExtent);
    const GravityFrame gf = steer_frame_of(nullptr);
    std::uint32_t steered = 0u;
    for (std::uint64_t t = kPerceivePeriod; t < 2u * kPerceivePeriod; ++t) {
        noise_step(nf, kSimStepMs);
        const PerceiveTick pt =
            perceive_step(reg, s.w.grid(), nf, pool, foe_masks(rel), 0, t,
                          nullptr, &zn, &s.sf, s.subMat);
        const GuideTick gt =
            guide_step(reg, zn, 0, t, nullptr, &s.w.grid());
        look_step(reg, 0, gf, t);
        CHECK(pt.sawFoe == 0u);
        CHECK(gt.bogus == 0u);
        CHECK(gt.unresolved == 0u);
        CHECK(gt.foreign == 0u);
        if (pt.claimNoise != 0u) {
            ++steered;
            const Senses* sen = reg.try_get<Senses>(mob);
            CHECK(sen != nullptr);
            if (sen != nullptr) {
                CHECK(sen->foe == entt::null);
                CHECK(sen->heardSev >= kInvestigateMinSeverity);
            }
            const Steer* st = reg.try_get<Steer>(mob);
            CHECK(st != nullptr);
            if (st != nullptr) {
                CHECK(st->rank == SteerRank::Noise);
                CHECK(st->target.kind == TargetKind::Dir);
                CHECK(near_eq(st->target.dir.x, toDoor.x, 1e-3f));
                CHECK(near_eq(st->target.dir.y, toDoor.y, 1e-3f));
            }
            const vec3 vel = reg.get<const Velocity>(mob).v;
            CHECK(vel.y > 0.0f);
            CHECK(vel.x < 0.0f);
            const vec3 lk = reg.get<const Look>(mob).dir;
            CHECK(lk.y > 0.0f);
        }
    }
    CHECK(steered == 1u);
}

static void test_sound_witness_hearing() {
    using namespace sound_field_detail;

    TwoRoomScene s;
    build_two_room_scene(s);

    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    Chronicle chron;
    chron.init();
    FactionRelations rel = kBaseFactionMatrix;

    const std::uint8_t kOwn = kFactionOwn;
    const std::uint8_t kCit = static_cast<std::uint8_t>(Faction::Citizens);
    const std::int8_t startRel = rel.at(kOwn, kCit);

    const vec3 deedPos{49.0f, 45.0f, 20.9f};
    const vec3 deedCenter{49.0f, 45.0f, 21.0f};
    const vec3 witPos{53.0f, 45.0f, 20.9f};

    const NpcId actorId = pool.spawn();
    pool.faction(actorId) = static_cast<std::uint16_t>(Faction::Own);
    pool.height_mm(actorId) = 1750;
    const Entity actor = embody(reg, pool, actorId, 0);
    CHECK(actor != entt::null);
    reg.get<Transform>(actor).pos = deedPos;

    const NpcId witId = pool.spawn();
    pool.faction(witId) = static_cast<std::uint16_t>(Faction::Citizens);
    pool.height_mm(witId) = 1750;
    const Entity witness = embody(reg, pool, witId, 0);
    CHECK(witness != entt::null);
    reg.get<Transform>(witness).pos = witPos;

    const NpcId vicId = pool.spawn();
    pool.faction(vicId) = static_cast<std::uint16_t>(Faction::Citizens);
    const Entity victimEnt = embody(reg, pool, vicId, 0);
    CHECK(victimEnt != entt::null);
    const NpcHandle victimHandle = npc_handle(vicId, pool.generation(vicId));
    reg.destroy(victimEnt);
    pool.kill(vicId);

    const GravityFrame gf = steer_frame_of(nullptr);
    const AABB* witBox = reg.try_get<const AABB>(witness);
    CHECK(witBox != nullptr);
    if (witBox == nullptr) return;
    const vec3 eye = body_eye(witPos, witBox->half, gf);
    CHECK(sight_blocked(s.w.grid(), eye, deedCenter));

    deed_publish(bus, kVerbKill, actor, victimHandle, deedPos, 1u);
    const WitnessTick wtClosed =
        witness_step(reg, pool, rel, bus, s.fr, chron, s.w, 0, 0, 1u,
                     &s.sf, s.subMat);
    CHECK(wtClosed.deeds == 1u);
    CHECK(wtClosed.witnessed == 0u);
    CHECK(wtClosed.changes == 0u);
    CHECK(wtClosed.filed == 0u);
    CHECK(rel.at(kOwn, kCit) == startRel);
    CHECK(s.fr.room_rep(1) == 0);
    CHECK(chron.live() == 0u);
    bus.clear();

    std::vector<std::uint32_t> dirty;
    door_open(s.w, s.door, dirty);
    CHECK(!door_closed(s.w, s.door));
    CHECK(sound_field_sync_doors(s.sf, s.w.grid(), s.subMat, &s.door, 1) > 0u);
    CHECK(sight_blocked(s.w.grid(), eye, deedCenter));

    deed_publish(bus, kVerbKill, actor, victimHandle, deedPos, 2u);
    const WitnessTick wtOpen =
        witness_step(reg, pool, rel, bus, s.fr, chron, s.w, 0, 0, 2u,
                     &s.sf, s.subMat);
    const int killDelta =
        static_cast<int>(kVerbRelDelta[kVerbKill]) *
        static_cast<int>(kVerbVictimMultE3[kVerbKill]) / 1000;
    CHECK(wtOpen.deeds == 1u);
    CHECK(wtOpen.witnessed == 1u);
    CHECK(wtOpen.changes == 1u);
    CHECK(wtOpen.filed == 1u);
    CHECK(rel.at(kOwn, kCit) == static_cast<std::int8_t>(startRel + killDelta));
    CHECK(s.fr.room_rep(1) == kVerbRepDelta[kVerbKill]);
    CHECK(chron.live() == 1u);
    CHECK(chron.nth(0) != nullptr && chron.nth(0)->kind == kVerbKill);
    bus.clear();

    deed_publish(bus, kVerbToilet, actor, kInvalidHandle, deedPos, 3u);
    const WitnessTick wtSilent =
        witness_step(reg, pool, rel, bus, s.fr, chron, s.w, 0, 0, 3u,
                     &s.sf, s.subMat);
    CHECK(wtSilent.deeds == 1u);
    CHECK(wtSilent.witnessed == 0u);
    CHECK(wtSilent.changes == 0u);
    CHECK(chron.live() == 1u);
    bus.clear();

    Registry doorReg;
    CHECK(door_close(s.w, s.door, doorReg, 0, dirty));
    CHECK(door_closed(s.w, s.door));
    CHECK(sound_field_sync_doors(s.sf, s.w.grid(), s.subMat, &s.door, 1) > 0u);
    deed_publish(bus, kVerbKill, actor, victimHandle, deedPos, 4u);
    const WitnessTick wtReclosed =
        witness_step(reg, pool, rel, bus, s.fr, chron, s.w, 0, 0, 4u,
                     &s.sf, s.subMat);
    CHECK(wtReclosed.witnessed == 0u);
    CHECK(wtReclosed.changes == 0u);
    CHECK(chron.live() == 1u);
    bus.clear();

    s.w.grid().clear_cell(25, 21, 10);
    s.clear.patch(s.w.grid(), 25, 21, 10);
    const std::uint32_t breachCi =
        static_cast<std::uint32_t>(macro_index(25, 21, 10));
    CHECK(sound_field_patch_cells(s.sf, s.w.grid(), s.clear, &breachCi, 1,
                                  &s.door, 1, s.subMat) > 0u);
    CHECK(sight_blocked(s.w.grid(), eye, deedCenter));

    deed_publish(bus, kVerbKill, actor, victimHandle, deedPos, 5u);
    const WitnessTick wtBreach =
        witness_step(reg, pool, rel, bus, s.fr, chron, s.w, 0, 0, 5u,
                     &s.sf, s.subMat);
    CHECK(wtBreach.deeds == 1u);
    CHECK(wtBreach.witnessed == 1u);
    CHECK(wtBreach.changes == 1u);
    CHECK(wtBreach.filed == 1u);
    CHECK(rel.at(kOwn, kCit) ==
          static_cast<std::int8_t>(startRel + 2 * killDelta));
    CHECK(chron.live() == 2u);
    bus.clear();
}

static void test_sound_field_all() {
    test_sound_mass_law_and_materials();
    test_sound_door_and_breach_portal();
    test_sound_perceive_steers_to_portal();
    test_sound_witness_hearing();
}

static void test_noise_field_bounds() {
    NoiseField f;
    CHECK(f.quiet());
    CHECK(f.live() == 0);
    CHECK(f.dropped == 0);

    NoiseProfile p;
    p.radius = 10.0f;
    p.ttlMs = 1000;
    p.severity = 3;
    p.source = NoiseSource::WeaponFire;

    const std::uint32_t id = noise_publish(f, 0, vec3{10, 10, 2}, p, 7u);
    CHECK(id == 1);                 // ids start at 1; 0 means "no noise"
    CHECK(!f.quiet());
    CHECK(f.live() == 1);

    // A degenerate profile is REFUSED, not clamped up into something audible.
    NoiseProfile bad;
    bad.radius = 0.0f;
    bad.ttlMs = 1000;
    bad.source = NoiseSource::Door;
    CHECK(noise_publish(f, 0, vec3{0, 0, 0}, bad, 0) == 0);
    bad.radius = 5.0f;
    bad.ttlMs = 0;
    CHECK(noise_publish(f, 0, vec3{0, 0, 0}, bad, 0) == 0);
    bad.ttlMs = 500;
    bad.source = NoiseSource::None;
    CHECK(noise_publish(f, 0, vec3{0, 0, 0}, bad, 0) == 0);
    CHECK(f.dropped == 3);
    CHECK(f.live() == 1);           // none of the three landed

    // A layer past one byte is refused rather than aliased onto (id % 256) — a
    // gunshot must never become audible on a different floor.
    CHECK(noise_publish(f, 300u, vec3{0, 0, 0}, p, 0) == 0);
    CHECK(noise_publish(f, kNoiseLayerMax, vec3{0, 0, 0}, p, 0) != 0);

    // Radius is capped, so no data error can make one event audible across a torus
    // whose half-period is the maximum meaningful distance.
    NoiseProfile huge = p;
    huge.radius = 4000.0f;
    const std::uint32_t hid = noise_publish(f, 0, vec3{0, 0, 0}, huge, 0);
    CHECK(hid != 0);
    const Noise* found = nullptr;
    for (const Noise& s : f.slot)
        if (s.id == hid) found = &s;
    CHECK(found != nullptr);
    if (found) CHECK(found->radius == kNoiseRadiusCap);
}

static void test_noise_fades(MacroGrid& grid) {
    NoiseField f;
    NoiseProfile p;
    p.radius = 12.0f;
    p.ttlMs = 100;
    p.severity = 3;
    p.source = NoiseSource::WeaponFire;
    CHECK(noise_publish(f, 0, vec3{20, 20, 2}, p, 0) != 0);

    // The fade is what makes this a field of RECENT noises rather than a log.
    CHECK(noise_step(f, 40) == 0);
    CHECK(f.live() == 1);
    CHECK(noise_step(f, 40) == 0);
    CHECK(f.live() == 1);
    CHECK(noise_step(f, 40) == 1);   // 120 > 100: expired
    CHECK(f.live() == 0);
    CHECK(f.quiet());
    // Sweeping a quiet field is free and must not underflow the counter.
    CHECK(noise_step(f, 1000) == 0);
    CHECK(f.live() == 0);

    // Age enters the score, so a stale loud noise can lose to a fresh quiet one.
    // Two severity-3 records at the same distance, one 2 s older: the fresh one wins.
    NoiseField g;
    NoiseProfile old = p;
    old.ttlMs = 4000;
    const std::uint32_t oldId = noise_publish(g, 0, vec3{10, 10, 0}, old, 0);
    noise_step(g, 2000);
    const std::uint32_t newId = noise_publish(g, 0, vec3{10, 10, 0}, old, 0);
    CHECK(oldId != 0 && newId != 0);
    const Noise* best =
        sound_loudest_heard(nullptr, grid, nullptr, g, 0, vec3{10, 10, 0}, 1.0f, 0, 0);
    CHECK(best != nullptr);
    if (best) CHECK(best->id == newId);
}

static void test_noise_overflow_keeps_the_gunshot(MacroGrid& grid) {
    // THE policy difference from the event bus, and the reason it exists: a ring full
    // of quiet events must not be able to swallow a gunshot.
    NoiseField f;
    NoiseProfile quietOne;
    quietOne.radius = 3.0f;
    quietOne.ttlMs = 5000;
    quietOne.severity = 1;
    quietOne.source = NoiseSource::Footstep;

    for (std::size_t i = 0; i < kNoiseCap; ++i)
        CHECK(noise_publish(f, 0, vec3{1, 1, 0}, quietOne, 0) != 0);
    CHECK(f.live() == kNoiseCap);
    CHECK(f.dropped == 0);

    // The field is full of severity-1 footsteps. A rifle still gets in.
    NoiseProfile shot;
    shot.radius = 24.0f;
    shot.ttlMs = 2800;
    shot.severity = 4;
    shot.source = NoiseSource::WeaponFire;
    const std::uint32_t sid = noise_publish(f, 0, vec3{50, 50, 2}, shot, 0);
    CHECK(sid != 0);
    CHECK(f.live() == kNoiseCap);   // it replaced a slot, it did not grow the field
    CHECK(f.dropped == 0);

    // ...and it is the one a listener now hears from 30 m, where no footstep reaches.
    SoundEval ev{};
    const Noise* best = sound_loudest_heard(nullptr, grid, nullptr, f, 0,
                                            vec3{50, 30, 2}, 1.0f, 2, 0, &ev);
    CHECK(best != nullptr);
    if (best) {
        CHECK(best->id == sid);
        CHECK(best->severity == 4);
        CHECK(ev.effectiveDistM > 19.0f && ev.effectiveDistM < 21.0f);
    }

    // Now fill the rest with rifles and try to squeeze a footstep in: THAT is refused,
    // and counted, rather than displacing something that matters more.
    for (std::size_t i = 0; i < kNoiseCap; ++i) noise_publish(f, 0, vec3{1, 1, 0}, shot, 0);
    CHECK(f.live() == kNoiseCap);
    const std::uint32_t before = f.dropped;
    CHECK(noise_publish(f, 0, vec3{1, 1, 0}, quietOne, 0) == 0);
    CHECK(f.dropped == before + 1);
}

static void test_noise_hearing_geometry(MacroGrid& grid) {
    NoiseField f;
    NoiseProfile p;
    p.radius = 10.0f;
    p.ttlMs = 2000;
    p.severity = 3;
    p.source = NoiseSource::WeaponFire;

    CHECK(noise_publish(f, 0, vec3{2.0f, 10.0f, 4.0f}, p, 0) != 0);
    const Noise n = f.slot[0];
    CHECK(n.id != 0);
    const vec3 src{n.x, n.y, n.z};
    const float across = sound_eval_point(nullptr, grid, nullptr, src,
                                          vec3{kWorldExtent - 2.0f, 10.0f, 4.0f},
                                          n.radius, 1.0f)
                             .directDistM;
    CHECK(across > 3.9f && across < 4.1f);
    // Source z=4, ear z=254: raw delta 250, through the seam 6 — same rule as x.
    const float upSeam = sound_eval_point(nullptr, grid, nullptr, src,
                                          vec3{2.0f, 10.0f, kWorldExtent - 2.0f},
                                          n.radius, 1.0f)
                             .directDistM;
    CHECK(upSeam > 5.9f && upSeam < 6.1f);

    // hearingMult scales the radius — the reference's whole model of a sharp-eared
    // kind. At 11 m a radius-10 noise is inaudible flat and audible at 1.12x.
    const vec3 ear{13.0f, 10.0f, 4.0f};   // 11 m away
    CHECK(!sound_eval_point(nullptr, grid, nullptr, src, ear, n.radius, 1.0f).audible);
    CHECK(sound_eval_point(nullptr, grid, nullptr, src, ear, n.radius,
                           kInvestigateHearing)
              .audible);

    // Layer scoping: the same position on another layer hears nothing at all.
    const vec3 at{2, 10, 4};
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, f, 0, at, 1.0f, 0, 0) != nullptr);
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, f, 1, at, 1.0f, 0, 0) == nullptr);

    // Severity gate, and the self-filter. A monster must not investigate its own
    // muzzle: 13 of the 69 kinds shoot.
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, f, 0, at, 1.0f, 4, 0) == nullptr);
    NoiseField g;
    CHECK(noise_publish(g, 0, at, p, 99u) != 0);
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, g, 0, at, 1.0f, 0, 99u) == nullptr);
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, g, 0, at, 1.0f, 0, 98u) != nullptr);

    // Louder wins over nearer. A severity-4 rifle at the edge of its radius beats a
    // severity-2 crate underfoot: severity*10 dominates nearness*8 by construction.
    NoiseField h;
    NoiseProfile crate = container_open_noise();
    NoiseProfile rifle;
    rifle.radius = 24.0f;
    rifle.ttlMs = 2800;
    rifle.severity = 4;
    rifle.source = NoiseSource::WeaponFire;
    const std::uint32_t crateId = noise_publish(h, 0, vec3{40, 40, 2}, crate, 0);
    const std::uint32_t rifleId = noise_publish(h, 0, vec3{62, 40, 2}, rifle, 0);
    CHECK(crateId != 0 && rifleId != 0);
    const Noise* pick =
        sound_loudest_heard(nullptr, grid, nullptr, h, 0, vec3{40, 40, 2}, 1.0f, 2, 0);
    CHECK(pick != nullptr);
    if (pick) CHECK(pick->id == rifleId);
}

static void test_noise_weapon_profiles() {
    int loudEnoughToBeatSight = 0, badNoise = 0;
    float minR = 1e9f, maxR = -1e9f;
    for (std::size_t i = 0; i < kRangedCount; ++i) {
        const NoiseProfile p = weapon_fire_noise(kRangedTable[i]);
        CHECK_LOOP(badNoise, p.source == NoiseSource::WeaponFire);
        CHECK_LOOP(badNoise, p.ttlMs == 2800);
        CHECK_LOOP(badNoise, p.radius >= 9.0f && p.radius <= 24.0f);
        CHECK_LOOP(badNoise, p.severity >= 2 && p.severity <= 4);
        // The banding must agree with the radius it was derived from.
        if (p.radius >= 21.0f) CHECK_LOOP(badNoise, p.severity == 4);
        else if (p.radius >= 13.0f) CHECK_LOOP(badNoise, p.severity == 3);
        else CHECK_LOOP(badNoise, p.severity == 2);
        if (p.radius < minR) minR = p.radius;
        if (p.radius > maxR) maxR = p.radius;
        // Audible beyond the 20 m sight radius once the investigation bonus applies:
        // that band is the ONLY place "heard but not seen" can happen.
        if (p.radius * kInvestigateHearing > kAggroRadius) ++loudEnoughToBeatSight;
    }
    CHECK(badNoise == 0);
    std::printf("noise: %zu guns, radius %.1f..%.1f m, %d of %zu audible past the "
                "%.0f m sight radius\n", kRangedCount, minR, maxR,
                loudEnoughToBeatSight, kRangedCount, kAggroRadius);
    // At least the heavy rifles must clear it, or the primitive cannot be shown to do
    // anything sight does not already do.
    CHECK(loudEnoughToBeatSight > 0);

    // Nothing else publishes above the investigation threshold by accident.
    CHECK(body_fall_noise().severity == 2);
    CHECK(container_open_noise().severity == 2);
    CHECK(container_open_noise().radius == 7.0f);
}

namespace noise_detail {

inline bool near_eq(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

inline float table_speed(MobKind k) {
    return static_cast<float>(kMobTable[static_cast<std::size_t>(k)].speedMmps) *
           0.001f;
}

inline float flat_speed(const Velocity& v) {
    return std::sqrt(v.v.x * v.v.x + v.v.y * v.v.y);
}

struct PerceiveSum {
    std::uint32_t bodies = 0, blind = 0, pairsNear = 0, pairsCone = 0, rays = 0,
                  occluded = 0, sawFoe = 0, heard = 0, claimSight = 0,
                  claimNoise = 0;
    void add(const PerceiveTick& t) {
        bodies += t.bodies;       blind += t.blind;
        pairsNear += t.pairsNear; pairsCone += t.pairsCone;
        rays += t.rays;           occluded += t.occluded;
        sawFoe += t.sawFoe;       heard += t.heard;
        claimSight += t.claimSight; claimNoise += t.claimNoise;
    }
};

inline void check_cutoff_order(const PerceiveTick& pt) {
    CHECK(pt.pairsCone <= pt.pairsNear);
    CHECK(pt.rays == pt.pairsCone);
    CHECK(pt.occluded <= pt.rays);
    CHECK(pt.sawFoe <= pt.bodies);
    CHECK(pt.blind <= pt.bodies);
    CHECK(pt.heard <= pt.bodies);
    CHECK(pt.claimSight <= pt.sawFoe);
    CHECK(pt.claimNoise <= pt.heard);
}

inline PerceiveTick sense_tick(Registry& reg, const MacroGrid& grid,
                               const NoiseField& noise, NpcPool& pool,
                               const FactionRelations& rel, const ZoneNav& zn,
                               LayerId layer, std::uint64_t t,
                               const SoundField* sound = nullptr) {
    const PerceiveTick pt = perceive_step(reg, grid, noise, pool, foe_masks(rel),
                                          layer, t, nullptr, nullptr, sound);
    check_cutoff_order(pt);
    const GuideTick gt = guide_step(reg, zn, layer, t, nullptr, nullptr);
    CHECK(gt.bogus == 0u);
    CHECK(gt.unresolved == 0u);
    CHECK(gt.foreign == 0u);
    return pt;
}

inline Entity spawn_mob(Registry& reg, LayerId layer, MobKind k, const vec3& pos,
                        const vec3& gaze) {
    const Entity e = reg.create();
    reg.emplace<Transform>(e, Transform{pos, layer});
    reg.emplace<Velocity>(e, Velocity{});
    reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(k), 1, 40, 40});
    reg.emplace<Look>(e, Look{gaze});
    // Габарит тела: глаз — доля роста по оси гравитации (`body_eye`, Ш2б).
    reg.emplace<AABB>(e, AABB{vec3{0.4f, 0.4f, 0.9f}});
    return e;
}

inline Entity spawn_person(Registry& reg, NpcPool& pool, LayerId layer,
                           const vec3& pos) {
    const NpcId id = pool.spawn();
    pool.height_mm(id) = 1750;
    const Entity e = embody(reg, pool, id, layer);
    CHECK(e != entt::null);
    if (e == entt::null) return e;
    reg.get<Transform>(e).pos = pos;
    CHECK(mob_hostile_to(pool, id));
    return e;
}

inline NoiseProfile loud_profile(float radius) {
    NoiseProfile p;
    p.radius = radius;
    p.ttlMs = 60000;
    p.severity = 4;
    p.source = NoiseSource::WeaponFire;
    return p;
}

} // namespace noise_detail

static void test_noise_stagger_matches_wander(MacroGrid& grid) {
    using namespace noise_detail;

    static_assert(kPerceivePeriod == static_cast<std::uint64_t>(kWanderPeriod),
                  "восприятие и прогулка обязаны ходить одним расписанием");

    constexpr int kHerd = 24;
    static_assert(kHerd >= 16, "не меньше 16 тел");
    static_assert(kHerd >= 3 * static_cast<int>(kWanderPeriod),
                  "втрое больше, чем слотов — чтобы пустой слот был "
                  "неожиданностью, а не нормой");

    Registry reg;
    NoiseField silentField;    // ТИХОЕ, см. шапку блока
    NpcPool pool;
    pool.init();
    FactionRelations rel = kBaseFactionMatrix;

    ZoneNav zn;
    zone_fixture::arm_zones_one(zn);
    CHECK(zn.built());

    std::vector<Entity> bodies;
    for (int i = 0; i < kHerd; ++i) {
        bodies.push_back(spawn_mob(
            reg, 0, MobKind::Zombie,
            vec3{40.0f + 0.5f * static_cast<float>(i), 40.0f, 2.0f},
            vec3{1.0f, 0.0f, 0.0f}));
    }
    CHECK(wander_init(reg, 0) == static_cast<std::uint32_t>(kHerd));

    std::vector<int> seenVisits(kHerd, 0), walkVisits(kHerd, 0);
    std::size_t occupiedSlots = 0;
    for (std::uint64_t t = 0; t < kPerceivePeriod; ++t) {
        const PerceiveTick pt =
            perceive_step(reg, grid, silentField, pool, foe_masks(rel), 0, t, nullptr);
        check_cutoff_order(pt);
        CHECK(pt.blind == 0u);
        CHECK(pt.pairsNear == 0u);
        CHECK(pt.sawFoe == 0u);
        CHECK(pt.heard == 0u);
        CHECK(pt.claimSight == 0u);
        CHECK(pt.claimNoise == 0u);

        std::vector<std::uint8_t> perceived(kHerd, 0u);
        std::size_t nSeen = 0;
        for (int i = 0; i < kHerd; ++i) {
            const Senses* s =
                reg.try_get<Senses>(bodies[static_cast<std::size_t>(i)]);
            // ШТАМП ЭТОГО ТИКА — и есть «восприятие меня посетило».
            if (s != nullptr && s->tick == static_cast<std::uint32_t>(t)) {
                perceived[static_cast<std::size_t>(i)] = 1u;
                ++nSeen;
                ++seenVisits[static_cast<std::size_t>(i)];
            }
        }
        CHECK(nSeen == static_cast<std::size_t>(pt.bodies));

        wander_step(reg, grid, pool, zn, 0, t);
        std::vector<std::uint8_t> walked(kHerd, 0u);
        std::size_t nWalk = 0;
        for (int i = 0; i < kHerd; ++i) {
            const Steer* s =
                reg.try_get<Steer>(bodies[static_cast<std::size_t>(i)]);
            if (s != nullptr && steer_claim_live(*s, t) &&
                s->rank == SteerRank::Walk) {
                walked[static_cast<std::size_t>(i)] = 1u;
                ++nWalk;
                ++walkVisits[static_cast<std::size_t>(i)];
            }
        }
        // ТО САМОЕ УТВЕРЖДЕНИЕ. Сменишь соль любого из двух — множества
        // разойдутся в ПЕРВОМ ЖЕ непустом слоте.
        CHECK(perceived == walked);
        if (nWalk != 0) ++occupiedSlots;
    }
    for (int i = 0; i < kHerd; ++i) {
        CHECK(seenVisits[static_cast<std::size_t>(i)] == 1);
        CHECK(walkVisits[static_cast<std::size_t>(i)] == 1);
    }
    std::printf("noise: стаггер — %d тел, занятых слотов %zu из %u, "
                "множества восприятия и прогулки совпали во всех\n",
                kHerd, occupiedSlots, static_cast<unsigned>(kPerceivePeriod));
    CHECK(occupiedSlots > 1u);
}


static void test_noise_reaches_velocity_through_the_writer(MacroGrid& grid) {
    using namespace noise_detail;

    Registry reg;
    NoiseField f;
    NpcPool pool;
    pool.init();
    FactionRelations rel = kBaseFactionMatrix;
    ZoneNav zn;
    zone_fixture::arm_zones_one(zn);

    const vec3 at{41.0f, 161.0f, 3.0f};                 // клетка (20,80,1)
    const Entity m = spawn_mob(reg, 0, MobKind::Zombie, at, vec3{1.0f, 0.0f, 0.0f});
    // Сентинель во ВСЕХ ТРЁХ осях: x/y — плоскость ходьбы (их пишет ведение),
    // z — ось гравитации, которой ведение не касается НИКОГДА.
    const vec3 sentinel{1.0f, 2.0f, 3.0f};
    reg.get<Velocity>(m).v = sentinel;

    for (std::uint64_t t = 0; t < 4u * kPerceivePeriod; ++t) {
        const PerceiveTick pt = sense_tick(reg, grid, f, pool, rel, zn, 0, t);
        CHECK(pt.heard == 0u);
        CHECK(pt.claimNoise == 0u);
        CHECK(pt.claimSight == 0u);
        CHECK(reg.try_get<Steer>(m) == nullptr);
        const vec3 v = reg.get<const Velocity>(m).v;
        CHECK(v.x == sentinel.x);
        CHECK(v.y == sentinel.y);
        CHECK(v.z == sentinel.z);
    }

    const NoiseProfile loud = loud_profile(30.0f);
    CHECK(noise_publish(f, 0, vec3{at.x - 10.0f, at.y, at.z}, loud, 0) != 0);
    PerceiveSum sum;
    const std::uint64_t t0 = 4u * kPerceivePeriod;
    for (std::uint64_t t = t0; t < t0 + 4u * kPerceivePeriod; ++t) {
        const PerceiveTick pt =
            perceive_step(reg, grid, f, pool, foe_masks(rel), 0, t, nullptr);
        check_cutoff_order(pt);
        sum.add(pt);
        const vec3 v = reg.get<const Velocity>(m).v;
        CHECK(v.x == sentinel.x);
        CHECK(v.y == sentinel.y);
        CHECK(v.z == sentinel.z);
    }
    CHECK(sum.bodies == 4u);
    CHECK(sum.heard == 4u);
    CHECK(sum.claimNoise == 4u);
    CHECK(sum.claimSight == 0u);
    const Senses* sen = reg.try_get<Senses>(m);
    CHECK(sen != nullptr);
    if (sen != nullptr) CHECK(sen->heardSev == 4u);

    const std::uint64_t t1 = t0 + 4u * kPerceivePeriod;
    bool wrote = false;
    for (std::uint64_t t = t1; t < t1 + kPerceivePeriod; ++t) {
        const PerceiveTick pt = sense_tick(reg, grid, f, pool, rel, zn, 0, t);
        if (pt.claimNoise != 0) {
            wrote = true;
            const vec3 v = reg.get<const Velocity>(m).v;
            CHECK(v.x < 0.0f);                       // на шум (−x)
            CHECK(v.x != sentinel.x);
            CHECK(near_eq(flat_speed(reg.get<const Velocity>(m)),
                          table_speed(MobKind::Zombie)));
            // ОСЬ ГРАВИТАЦИИ НЕ ТРОНУТА: это локомоция, а не полёт. Тот же
            // закон, что судит блок 8в в `suite_behaviours.inl`.
            CHECK(v.z == sentinel.z);
        }
    }
    CHECK(wrote);
    std::printf("noise: писатель один — 4 заявки слуха без `guide_step` не "
                "сдвинули скорость ни на тик, с ним сдвинули на первом же\n");
}

static void test_noise_passes_the_wall_that_stops_sight(MacroGrid& grid) {
    using namespace noise_detail;

    Registry reg;
    NoiseField f;
    NpcPool pool;
    pool.init();
    FactionRelations rel = kBaseFactionMatrix;
    ZoneNav zn;
    zone_fixture::arm_zones_one(zn);

    const vec3 eyeAt{141.0f, 141.0f, 3.0f};
    const vec3 preyAt{153.0f, 141.0f, 3.0f};
    const int wallX = 73, wallY = 70, wallZ = 1;
    CHECK(grid.cell(wallX, wallY, wallZ) == kCellAir);   // арена чиста до нас

    const Entity m =
        spawn_mob(reg, 0, MobKind::Zombie, eyeAt, vec3{1.0f, 0.0f, 0.0f});
    const Entity prey = spawn_person(reg, pool, 0, preyAt);
    CHECK(prey != entt::null);

    CHECK(noise_publish(f, 0, preyAt, loud_profile(30.0f), 0) != 0);

    const GravityFrame gf0 = steer_frame_of(nullptr);
    const AABB* mBox = reg.valid(m) ? reg.try_get<AABB>(m) : nullptr;
    const AABB* pBox = reg.valid(prey) ? reg.try_get<AABB>(prey) : nullptr;
    CHECK(mBox != nullptr && pBox != nullptr);
    if (mBox == nullptr || pBox == nullptr) return;
    const vec3 eye = body_eye(eyeAt, mBox->half, gf0);
    const vec3 target = body_eye(preyAt, pBox->half, gf0);
    CHECK(cell_of_metres(eye.z) == 1 && cell_of_metres(target.z) == 1);
    // ДВЕРЬ ПИНИТСЯ ДО ПРОХОДА: если фикстура промахнулась мимо луча, падёт
    // ЭТА строка, а не пять ниже — отказ назван там, где он произошёл.
    CHECK(!sight_blocked(grid, eye, target));
    grid.fill_cell(wallX, wallY, wallZ, kMatConcrete);
    CHECK(grid.cell(wallX, wallY, wallZ) != kCellAir);
    CHECK(sight_blocked(grid, eye, target));

    {
        FloorRooms noRooms;
        ClearanceField clear;
        clear.build(grid);
        SoundField sf;
        bake_sound_field(noRooms, clear, grid, nullptr, 0, sf);
        CHECK(sf.built());
        PerceiveSum sum;
        for (std::uint64_t t = 0; t < kPerceivePeriod; ++t)
            sum.add(sense_tick(reg, grid, f, pool, rel, zn, 0, t, &sf));
        CHECK(sum.pairsNear >= 1u);   // слой и дистанция пару ПРОПУСТИЛИ
        CHECK(sum.pairsCone >= 1u);   // конус тоже: жертва прямо впереди
        CHECK(sum.rays == sum.pairsCone);
        CHECK(sum.occluded == sum.rays);   // ...и КАЖДЫЙ марш уткнулся в стену
        CHECK(sum.sawFoe == 0u);
        CHECK(sum.claimSight == 0u);
        const Senses* sen = reg.try_get<Senses>(m);
        CHECK(sen != nullptr);
        if (sen != nullptr) {
            CHECK(sen->foe == entt::null);
            CHECK(sen->foeDist < 0.0f);
            CHECK(sen->visible == 0u);
            CHECK(sen->heardSev == 4u);
        }
        CHECK(sum.heard >= 1u);
        CHECK(sum.claimNoise >= 1u);
        CHECK(reg.get<const Velocity>(m).v.x > 0.0f);   // пошёл на звук
        std::printf("noise: стена — маршей %u, заслонено %u, увидено %u, "
                    "услышано %u (слух диффузен по решению владельца)\n",
                    sum.rays, sum.occluded, sum.sawFoe, sum.heard);
    }

    grid.clear_cell(wallX, wallY, wallZ);
    CHECK(grid.cell(wallX, wallY, wallZ) == kCellAir);
    CHECK(!sight_blocked(grid, eye, target));
    {
        PerceiveSum sum;
        for (std::uint64_t t = kPerceivePeriod; t < 2u * kPerceivePeriod; ++t)
            sum.add(sense_tick(reg, grid, f, pool, rel, zn, 0, t));
        CHECK(sum.occluded == 0u);
        CHECK(sum.sawFoe == 1u);
        CHECK(sum.claimSight == 1u);
        const Senses* sen = reg.try_get<Senses>(m);
        CHECK(sen != nullptr);
        if (sen != nullptr) {
            CHECK(sen->foe == prey);
            CHECK(sen->foeDist > 11.9f && sen->foeDist < 12.1f);
            CHECK(sen->visible == 1u);
            CHECK(sen->heardSev == 0u);
        }
        CHECK(reg.get<const Velocity>(m).v.x > 0.0f);
    }
}

static void test_noise_moves_a_monster_that_cannot_see_you() {
    using namespace noise_detail;

    // Physics needs a real floor; wander needs a baked nav or it no-ops. Both are the
    // live systems, not stubs — the point is to measure the game, not a harness.
    World w;
    generate_floor(w, /*number=*/0, floor_spec(FloorKind::Padic), 4242u);
    ZoneNav zn;
    zone_fixture::arm_zones_one(zn);
    CHECK(zn.built());
    FactionRelations rel = kBaseFactionMatrix;

    // Two identical worlds-in-miniature: same seeds, same positions, same ticks. The
    // ONLY difference is whether the gunshot is published.
    struct Run {
        Registry reg;
        NoiseField noise;
        NpcPool pool;
        Entity mob = entt::null;
        Entity player = entt::null;
        float startD = 0.0f;
        std::uint32_t claimNoise = 0;
        std::uint32_t claimSight = 0;
        std::uint32_t heard = 0;
    };

    const int gz = floor_ground_z(); // the module's ground storey, not literal 1
    auto standable = [&](int x, int y) {
        return w.grid().cell(wrap_macro(x), y, gz) == kCellAir &&
               w.grid().cell(wrap_macro(x), y, gz - 1) != kCellAir;
    };
    const int kGapCells = 13;
    int px = 0, py = 0;
    for (int ny = 0; ny < kLatticeDim && !px; ++ny)
        for (int dy = 0; dy < 2 && !px; ++dy) {
            const int y = lattice_coord(ny) + dy;
            for (int x = 30; x < 100; ++x)
                if (standable(x, y) && standable(x + kGapCells, y)) {
                    px = x;
                    py = y;
                    break;
                }
        }
    CHECK(px != 0);

    const vec3 playerPos{(static_cast<float>(px) + 0.5f) * kCellSize,
                         (static_cast<float>(py) + 0.5f) * kCellSize,
                         static_cast<float>(gz) * kCellSize + 0.9f};
    const float gap = static_cast<float>(kGapCells) * kCellSize;
    const vec3 mobPos{playerPos.x + gap, playerPos.y, playerPos.z};

    auto setup = [&](Run& r) {
        r.pool.init();
        NpcId pid = r.pool.spawn();
        r.pool.height_mm(pid) = 1750;
        r.player = embody_as_player(r.reg, r.pool, pid, /*layer=*/0);
        CHECK(r.player != entt::null);
        r.reg.get<Transform>(r.player).pos = playerPos;
        // A gun and a magazine's worth of ammo, so the shot is a real shot through
        // player_ranged_step and not a hand-made noise.
        Inventory& inv = r.pool.inventory(pid);
        ItemId gun = kInvalidItem;
        const RangedDef* def = nullptr;
        for (const ItemId id : item_rows()) {
            if (def) break;
            const RangedDef* d = ranged_for_item(id);
            // The loudest class in the table: a heavy round, single pellet.
            if (d && d->dmg >= 100) { gun = id; def = d; }
        }
        CHECK(def != nullptr);
        inv.slots[0] = ItemSlot{gun, 1};
        if (def) inv.slots[1] = ItemSlot{def->ammo, 40};
        equip_item(inv, r.reg.get<Equipped>(r.player), 0);
        if (def)
            r.reg.emplace_or_replace<PlayerRanged>(
                r.player, PlayerRanged{{GunHand{def->magazine, gun}, GunHand{}}, 0, 0});

        r.mob = r.reg.create();
        r.reg.emplace<Transform>(r.mob, Transform{mobPos, 0});
        r.reg.emplace<Velocity>(r.mob, Velocity{});
        r.reg.emplace<AABB>(r.mob, AABB{vec3{0.4f, 0.4f, 0.9f}});
        r.reg.emplace<GravityAffected>(r.mob, GravityAffected{});
        r.reg.emplace<MobRef>(
            r.mob, MobRef{static_cast<std::uint8_t>(MobKind::Zombie), 1, 40, 40});
        r.reg.emplace<Acting>(r.mob, Acting{});
        CHECK(wander_init(r.reg, 0) > 0);
        r.startD = std::sqrt(
            wrap_delta_f(mobPos.x, playerPos.x, kWorldExtent) *
                wrap_delta_f(mobPos.x, playerPos.x, kWorldExtent) +
            wrap_delta_f(mobPos.y, playerPos.y, kWorldExtent) *
                wrap_delta_f(mobPos.y, playerPos.y, kWorldExtent));
    };

    Run loud, silent;
    setup(loud);
    setup(silent);
    CHECK(loud.startD > kAggroRadius);
    CHECK(std::fabs(loud.startD - silent.startD) < 1e-4f);

    const float dt = giga::kSimDt;
    const std::uint32_t dtMs = static_cast<std::uint32_t>(dt * 1000.0f + 0.5f);
    LevelStack stack;
    // The stack has to own the floor for physics; one layer, index 0.
    stack.push_layer();
    stack.layer(0).grid() = w.grid();
    const GravityFrame gf = steer_frame_of(nullptr);

    std::uint32_t shotsFired = 0;
    const int kWindowTicks = 350;
    for (std::uint64_t t = 0; t < static_cast<std::uint64_t>(kWindowTicks); ++t) {
        for (Run* r : {&loud, &silent}) {
            const bool audible = (r == &loud);
            noise_step(r->noise, dtMs);
            const PerceiveTick pt = perceive_step(
                r->reg, stack.layer(0).grid(), r->noise, r->pool, foe_masks(rel), 0, t,
                nullptr);
            check_cutoff_order(pt);
            r->claimNoise += pt.claimNoise;
            r->claimSight += pt.claimSight;
            r->heard += pt.heard;
            wander_step(r->reg, stack.layer(0).grid(), r->pool, zn, 0, t);
            const GuideTick gt = guide_step(r->reg, zn, 0, t, nullptr, nullptr);
            CHECK(gt.bogus == 0u);
            CHECK(gt.unresolved == 0u);
            CHECK(gt.foreign == 0u);
            look_step(r->reg, 0, gf, 0);
            physics_step(r->reg, stack, dt);
            if (t == 0) {
                const std::uint32_t s = fire_hands(
                    r->reg, r->pool, 0, /*wantFireL=*/true,
                    /*wantFireR=*/false, dt, t,
                    audible ? &r->noise : nullptr);
                if (audible) shotsFired += s;
            }
        }
    }

    auto dist_to_player = [&](Run& r) {
        const vec3 mp = r.reg.get<Transform>(r.mob).pos;
        const float dx = wrap_delta_f(mp.x, playerPos.x, kWorldExtent);
        const float dy = wrap_delta_f(mp.y, playerPos.y, kWorldExtent);
        return std::sqrt(dx * dx + dy * dy);
    };
    const float loudEnd = dist_to_player(loud);
    const float silentEnd = dist_to_player(silent);

    std::printf("noise: gunshot demo — %s at %.1f m, %d ticks (%.2f s)\n"
                "  start    : %.2f m  (sight radius %.0f m, so it cannot see him)\n"
                "  heard    : %.2f m  (closed %+.2f m)\n"
                "  silenced : %.2f m  (closed %+.2f m)\n"
                "  delta    : %.2f m | %u noise-claims while blind, %u sight-claims "
                "after | %u shot | %u live noise\n",
                mob_name(MobKind::Zombie), gap, kWindowTicks,
                static_cast<double>(kWindowTicks) * dt,
                loud.startD, kAggroRadius,
                loudEnd, loud.startD - loudEnd,
                silentEnd, loud.startD - silentEnd,
                silentEnd - loudEnd, loud.claimNoise, loud.claimSight, shotsFired,
                static_cast<unsigned>(loud.noise.live()));

    CHECK(shotsFired == 1);
    CHECK(loud.claimNoise > 0);
    CHECK(loud.noise.live() == 1);
    CHECK(silent.heard == 0u);
    CHECK(silent.claimNoise == 0u);
    // The audible run closed real ground toward the player.
    CHECK(loud.startD - loudEnd > 4.0f);   // measured 7.82 m before the переезд

    CHECK(silentEnd - loudEnd >= 0.0f);    // measured 0.00 m (corridor-funneled)

    noise_clear(loud.noise);
    CHECK(loud.noise.quiet());
    PerceiveSum after;
    for (std::uint64_t t = 400; t < 400 + kPerceivePeriod; ++t)
        after.add(perceive_step(loud.reg, stack.layer(0).grid(), loud.noise,
                                loud.pool, foe_masks(rel), 0, t, nullptr));
    CHECK(after.bodies > 0u);        // проход тела посещал — отказ не в стаггере
    CHECK(after.heard == 0u);
    CHECK(after.claimNoise == 0u);
}

static void test_noise_pass_cost(MacroGrid& grid) {
    using namespace noise_detail;

    Registry reg;
    NoiseField f;
    NpcPool pool;
    pool.init();
    FactionRelations rel = kBaseFactionMatrix;
    ZoneNav zn;
    zone_fixture::arm_zones_one(zn);

    const int kMobs = 300;
    const int kFolk = 20;
    for (int i = 0; i < kMobs; ++i) {
        const float x = static_cast<float>((i * 37) % 120) * kCellSize;
        const float y = static_cast<float>((i * 53) % 120) * kCellSize;
        spawn_mob(reg, 0, MobKind::Zombie, vec3{x, y, 3.0f},
                  vec3{1.0f, 0.0f, 0.0f});
    }
    for (int i = 0; i < kFolk; ++i) {
        const float x = static_cast<float>((i * 11) % 120) * kCellSize + 1.0f;
        const float y = static_cast<float>((i * 29) % 120) * kCellSize + 1.0f;
        CHECK(spawn_person(reg, pool, 0, vec3{x, y, 3.0f}) != entt::null);
    }
    const std::uint32_t kBodies = static_cast<std::uint32_t>(kMobs + kFolk);

    const int kPeriods = 2 * kSimHz / static_cast<int>(kPerceivePeriod);
    const int kTicks = kPeriods * static_cast<int>(kPerceivePeriod);

    PerceiveSum quietSum;
    const std::clock_t q0 = std::clock();
    for (int t = 0; t < kTicks; ++t) {
        noise_step(f, kSimStepMs);
        quietSum.add(perceive_step(reg, grid, f, pool, foe_masks(rel), 0,
                                   static_cast<std::uint64_t>(t), nullptr));
    }
    const std::clock_t q1 = std::clock();
    CHECK(quietSum.bodies == kBodies * static_cast<std::uint32_t>(kPeriods));
    CHECK(quietSum.heard == 0u);
    CHECK(quietSum.claimNoise == 0u);
    CHECK(quietSum.blind < quietSum.bodies);
    CHECK(quietSum.rays > 0u);        // ...и марши заплачены, иначе замер пуст
    std::printf("[noise] цена: визитов %u, из них слепых %u, маршей %u\n",
                quietSum.bodies, quietSum.blind, quietSum.rays);

    const NoiseProfile p = loud_profile(48.0f);
    for (std::size_t i = 0; i < kNoiseCap; ++i)
        noise_publish(f, 0, vec3{static_cast<float>(i * 3), 60.0f, 3.0f}, p, 0);
    CHECK(f.live() == kNoiseCap);

    PerceiveSum loudSum;
    const std::clock_t l0 = std::clock();
    for (int t = 0; t < kTicks; ++t) {
        noise_step(f, 0);   // 0 ms so nothing expires and the load stays constant
        loudSum.add(perceive_step(reg, grid, f, pool, foe_masks(rel), 0,
                                  static_cast<std::uint64_t>(t), nullptr));
    }
    const std::clock_t l1 = std::clock();
    CHECK(loudSum.bodies == quietSum.bodies);   // расписание от шума не зависит
    CHECK(loudSum.heard > 0u);
    CHECK(loudSum.claimNoise > 0u);

    const double quietUs =
        1e6 * static_cast<double>(q1 - q0) / CLOCKS_PER_SEC / kTicks;
    const double loudUs =
        1e6 * static_cast<double>(l1 - l0) / CLOCKS_PER_SEC / kTicks;
    const double perTick = static_cast<double>(kTicks);
    std::printf("noise: цена восприятия при %d монстрах + %d жителях — тихо "
                "%.1f мкс/тик, поле полно (%zu записей) %.1f мкс/тик\n"
                "  на тик: тел %.1f, пар %.1f, конус %.1f, маршей %.1f, "
                "заслонено %.1f, увидели %.1f, услышали %.1f\n",
                kMobs, kFolk, quietUs, kNoiseCap, loudUs,
                loudSum.bodies / perTick, loudSum.pairsNear / perTick,
                loudSum.pairsCone / perTick, loudSum.rays / perTick,
                loudSum.occluded / perTick, loudSum.sawFoe / perTick,
                loudSum.heard / perTick);
    const double tickUs = 1e6 * static_cast<double>(giga::kSimDt);
    CHECK(quietUs < tickUs);
    CHECK(loudUs < tickUs);
}

static void test_noise_all() {
    test_noise_field_bounds();
    test_noise_weapon_profiles();
    {
        MacroGrid grid;
        test_noise_fades(grid);
        test_noise_overflow_keeps_the_gunshot(grid);
        test_noise_hearing_geometry(grid);
        test_noise_stagger_matches_wander(grid);
        test_noise_reaches_velocity_through_the_writer(grid);
        test_noise_passes_the_wall_that_stops_sight(grid);
        test_noise_pass_cost(grid);
    }
    test_noise_moves_a_monster_that_cannot_see_you();
}
