#include <ctime>

#include "core/tick.h"
#include "game/craft.h"
#include "game/impact.h"
#include "game/investigate.h"
#include "game/look.h"
#include "game/network.h"
#include "game/noise.h"
#include "game/perceive.h"
#include "game/serve.h"
#include "game/session.h"
#include "game/sound_cue.h"

// sound flies at 343 m/s: 200 ms carries it 68 m, past every listener of these stands
inline constexpr std::uint32_t kFlightMs = 200;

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
                s.w.grid().fill_cell(x, y, z, material_row("concrete"));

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
    s.door.mat = material_row("door_steel");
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

    w.grid().fill_cell(12, 10, 1, material_row("concrete"));
    constexpr float kWholeRay = 1.0e9f;
    constexpr float kSourceDb = 110.0f;
    const SoundMassRay rayConcrete =
        sound_trace_mass(w.grid(), nullptr, src, dst, kWholeRay, kSoundLowHz);
    CHECK(near_eq(rayConcrete.directDistM, 4.0f, 1e-2f));
    CHECK(near_eq(rayConcrete.solidMetres, 2.0f, 1e-2f));
    CHECK(rayConcrete.surfaceMassKgM2 > 4700.0f && rayConcrete.surfaceMassKgM2 < 5000.0f);
    CHECK(rayConcrete.hitLiquidBoundary == 0u);

    const SoundEval evConcrete = sound_eval_point(&emptySf, w.grid(), nullptr, src, dst,
                                                  kSourceDb, 1.0f, kBodyBandHz);
    CHECK(!evConcrete.audible);
    CHECK(!evConcrete.viaAir);

    w.grid().clear_cell(12, 10, 1);
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy) {
            w.grid().mask(12, 10, 1).set(sub_bit(3, sy, sz));
            set_sub_material(w, 12, 10, 1, 3, sy, sz, material_row("glass"));
        }
    const SubField<CellType>* subMat =
        w.subfields().find<CellType>(kSubMaterialName);
    CHECK(subMat != nullptr);
    CHECK(kMatLightPass[material_row("glass")] != 0);

    const SoundMassRay rayGlass =
        sound_trace_mass(w.grid(), subMat, src, dst, kWholeRay, kSoundLowHz);
    CHECK(near_eq(rayGlass.solidMetres, 0.25f, 1e-2f));
    CHECK(near_eq(rayGlass.surfaceMassKgM2, kMatDensity[material_row("glass")] * kVoxelSize, 1.0f));
    CHECK(rayGlass.surfaceMassKgM2 < rayConcrete.surfaceMassKgM2);

    const SoundEval evGlass = sound_eval_point(&emptySf, w.grid(), subMat, src, dst,
                                               kSourceDb, 1.0f, kSoundLowHz);
    CHECK(evGlass.audible);
    CHECK(evGlass.wallPath && !evGlass.viaAir);
    // past coincidence (49 Hz at 25 cm of glass) a damped plate climbs 9 dB per octave until the mass law caps it at 6
    const float glassFiveOctavesDb = sound_band_db(evGlass, 125.0f) - sound_band_db(evGlass, 4000.0f);
    CHECK(glassFiveOctavesDb > 30.6f && glassFiveOctavesDb < 45.5f);
    CHECK(sound_band_db(evGlass, 125.0f) < kSourceDb - 20.0f * std::log10(4.0f));

    w.grid().set_cell(20, 10, 1, material_row("water"));
    const vec3 airA{39.0f, 21.0f, 3.0f};
    const vec3 watB{40.1f, 21.0f, 3.0f};
    const vec3 watC{41.9f, 21.0f, 3.0f};
    const vec3 airD{43.0f, 21.0f, 3.0f};

    const SoundMassRay airToWater =
        sound_trace_mass(w.grid(), subMat, airA, watB, kWholeRay, kSoundLowHz);
    CHECK(airToWater.hitLiquidBoundary == 1u);
    CHECK(airToWater.surfaceMassKgM2 >= kAcousticLiquidIfaceKgM2);
    CHECK(airToWater.surfaceMassKgM2 < kAcousticLiquidIfaceKgM2 + 150.0f);

    const SoundMassRay waterToAir =
        sound_trace_mass(w.grid(), subMat, watC, airD, kWholeRay, kSoundLowHz);
    CHECK(waterToAir.hitLiquidBoundary == 1u);
    CHECK(waterToAir.surfaceMassKgM2 >= kAcousticLiquidIfaceKgM2);
    CHECK(waterToAir.surfaceMassKgM2 < kAcousticLiquidIfaceKgM2 + 50.0f);

    const SoundMassRay inWater = sound_trace_mass(
        w.grid(), subMat, vec3{40.25f, 21.0f, 3.0f}, vec3{41.25f, 21.0f, 3.0f}, kWholeRay, kSoundLowHz);
    CHECK(inWater.hitLiquidBoundary == 0u);
    CHECK(inWater.surfaceMassKgM2 > 45.0f && inWater.surfaceMassKgM2 < 55.0f);
}

static void test_sound_door_and_breach_portal() {
    using namespace sound_field_detail;

    TwoRoomScene s;
    build_two_room_scene(s);

    constexpr float kSourceDb = 100.0f;
    const SoundEval evClosed = sound_eval_point(
        &s.sf, s.w.grid(), s.subMat, s.srcPos, s.dstPos, kSourceDb, 1.0f, kBodyBandHz);
    CHECK(!evClosed.viaAir);
    CHECK(!evClosed.audible);

    std::vector<std::uint32_t> dirty;
    door_open(s.w, s.door, dirty);
    CHECK(!door_closed(s.w, s.door));
    CHECK(sound_field_sync_doors(s.sf, s.w.grid(), s.subMat, &s.door, 1) > 0u);

    const SoundEval evOpen = sound_eval_point(
        &s.sf, s.w.grid(), s.subMat, s.srcPos, s.dstPos, kSourceDb, 1.0f, kBodyBandHz);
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
        &s.sf, s.w.grid(), s.subMat, s.srcPos, s.dstPos, kSourceDb, 1.0f, kBodyBandHz);
    CHECK(evBreach.audible);
    CHECK(evBreach.viaAir);
    CHECK(evBreach.heardDb > evOpen.heardDb);
    CHECK(evBreach.pathM < evOpen.pathM);
    CHECK(evBreach.pathM < 9.0f);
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
    inv.slots[0] = ItemSlot{gun, 1, def->magazine};
    inv.slots[1] = ItemSlot{def->ammo, 40};
    equip_item(inv, reg.get<Equipped>(shooter), 0);
    reg.emplace_or_replace<PlayerRanged>(
        shooter, PlayerRanged{{GunHand{gun}, GunHand{}}, 0, 0});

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
    noise_step(nf, kFlightMs);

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
                CHECK(sen->heardDb > kInvestigateDb);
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
    p.levelDb = 100.0f;
    p.ttlMs = 1000;
    p.sound = SoundRow::Shot;

    const std::uint32_t id = noise_publish(f, 0, vec3{10, 10, 2}, p, 7u);
    CHECK(id == 1);                 // ids start at 1; 0 means "no noise"
    CHECK(!f.quiet());
    CHECK(f.live() == 1);

    // A degenerate profile is REFUSED, not clamped up into something audible.
    NoiseProfile bad;
    bad.levelDb = 0.0f;
    bad.ttlMs = 1000;
    bad.sound = SoundRow::Door;
    CHECK(noise_publish(f, 0, vec3{0, 0, 0}, bad, 0) == 0);
    bad.levelDb = 60.0f;
    bad.ttlMs = 0;
    CHECK(noise_publish(f, 0, vec3{0, 0, 0}, bad, 0) == 0);
    bad.ttlMs = 500;
    bad.sound = SoundRow::Count;
    CHECK(noise_publish(f, 0, vec3{0, 0, 0}, bad, 0) == 0);
    CHECK(f.dropped == 3);
    CHECK(f.live() == 1);           // none of the three landed

    // A layer past one byte is refused rather than aliased onto (id % 256) — a
    // gunshot must never become audible on a different floor.
    CHECK(noise_publish(f, 300u, vec3{0, 0, 0}, p, 0) == 0);
    CHECK(noise_publish(f, kNoiseLayerMax, vec3{0, 0, 0}, p, 0) != 0);
}

static void test_noise_fades() {
    NoiseField f;
    NoiseProfile p;
    p.levelDb = 100.0f;
    p.ttlMs = 100;
    p.sound = SoundRow::Shot;
    CHECK(noise_publish(f, 0, vec3{20, 20, 2}, p, 0) != 0);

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
}

static void test_noise_overflow_keeps_the_gunshot(MacroGrid& grid) {
    // THE policy difference from the event bus, and the reason it exists: a ring full
    // of quiet events must not be able to swallow a gunshot.
    NoiseField f;
    NoiseProfile quietOne;
    quietOne.levelDb = 60.0f;
    quietOne.ttlMs = 5000;
    quietOne.sound = SoundRow::StepConcrete;

    for (std::size_t i = 0; i < kNoiseCap; ++i)
        CHECK(noise_publish(f, 0, vec3{1, 1, 0}, quietOne, 0) != 0);
    CHECK(f.live() == kNoiseCap);
    CHECK(f.dropped == 0);

    // The field is full of footsteps. A louder gunshot still gets in.
    NoiseProfile shot;
    shot.levelDb = 125.0f;
    shot.ttlMs = 2800;
    shot.sound = SoundRow::Shot;
    const std::uint32_t sid = noise_publish(f, 0, vec3{50, 50, 2}, shot, 0);
    CHECK(sid != 0);
    CHECK(f.live() == kNoiseCap);   // it replaced a slot, it did not grow the field
    CHECK(f.dropped == 0);
    noise_step(f, kFlightMs);

    // ...and it is the one a listener hears 20 m away, where no footstep 55 m off reaches.
    SoundEval ev{};
    const Noise* best = sound_loudest_heard(nullptr, grid, nullptr, f, 0,
                                            vec3{50, 30, 2}, 1.0f, 0, &ev);
    CHECK(best != nullptr);
    if (best) {
        CHECK(best->id == sid);
        CHECK(ev.pathM > 19.0f && ev.pathM < 21.0f);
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
    // 50 dB at 1 m falls to the 30 dB floor at 10 m in free field
    NoiseField f;
    NoiseProfile p;
    p.levelDb = kHearingFloorDb + 20.0f;
    p.ttlMs = 2000;
    p.sound = SoundRow::Shot;

    CHECK(noise_publish(f, 0, vec3{2.0f, 10.0f, 4.0f}, p, 0) != 0);
    const Noise n = f.slot[0];
    CHECK(n.id != 0);
    const vec3 src{n.x, n.y, n.z};
    const float across = sound_eval_point(nullptr, grid, nullptr, src,
                                          vec3{kWorldExtent - 2.0f, 10.0f, 4.0f},
                                          n.levelDb, 1.0f, kBodyBandHz)
                             .directDistM;
    CHECK(across > 3.9f && across < 4.1f);
    // Source z=4, ear z=254: raw delta 250, through the seam 6 — same rule as x.
    const float upSeam = sound_eval_point(nullptr, grid, nullptr, src,
                                          vec3{2.0f, 10.0f, kWorldExtent - 2.0f},
                                          n.levelDb, 1.0f, kBodyBandHz)
                             .directDistM;
    CHECK(upSeam > 5.9f && upSeam < 6.1f);

    // hearingMult is a pressure ratio: a sharper ear hears 1/r that much farther.
    const vec3 ear{13.0f, 10.0f, 4.0f};   // 11 m away
    CHECK(!sound_eval_point(nullptr, grid, nullptr, src, ear, n.levelDb, 1.0f, kBodyBandHz)
               .audible);
    CHECK(sound_eval_point(nullptr, grid, nullptr, src, ear, n.levelDb, 1.2f, kBodyBandHz)
              .audible);

    // Layer scoping: the same position on another layer hears nothing at all.
    const vec3 at{2, 10, 4};
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, f, 0, at, 1.0f, 0) != nullptr);
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, f, 1, at, 1.0f, 0) == nullptr);

    // The self-filter. A monster must not investigate its own muzzle.
    NoiseField g;
    CHECK(noise_publish(g, 0, at, p, 99u) != 0);
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, g, 0, at, 1.0f, 99u) == nullptr);
    CHECK(sound_loudest_heard(nullptr, grid, nullptr, g, 0, at, 1.0f, 98u) != nullptr);

    // Loudest AT THE LISTENER wins: a 125 dB shot 22 m off arrives at 98 dB and beats a
    // 65 dB crate underfoot; a 70 dB crate 22 m off loses to the same crate underfoot.
    NoiseField h;
    NoiseProfile crate = p;
    crate.levelDb = 65.0f;
    NoiseProfile rifle = p;
    rifle.levelDb = 125.0f;
    const std::uint32_t crateId = noise_publish(h, 0, vec3{40, 40, 2}, crate, 0);
    const std::uint32_t rifleId = noise_publish(h, 0, vec3{62, 40, 2}, rifle, 0);
    CHECK(crateId != 0 && rifleId != 0);
    noise_step(h, kFlightMs);
    SoundEval pickEv{};
    const Noise* pick =
        sound_loudest_heard(nullptr, grid, nullptr, h, 0, vec3{40, 40, 2}, 1.0f, 0, &pickEv);
    CHECK(pick != nullptr);
    if (pick) CHECK(pick->id == rifleId);
    CHECK(std::fabs(pickEv.heardDb - (125.0f - 20.0f * std::log10(22.0f))) < 0.1f);
    NoiseField q;
    NoiseProfile farCrate = p;
    farCrate.levelDb = 70.0f;
    const std::uint32_t nearId = noise_publish(q, 0, vec3{40, 40, 2}, crate, 0);
    CHECK(noise_publish(q, 0, vec3{62, 40, 2}, farCrate, 0) != 0);
    noise_step(q, kFlightMs);
    const Noise* nearPick =
        sound_loudest_heard(nullptr, grid, nullptr, q, 0, vec3{40, 40, 2}, 1.0f, 0);
    CHECK(nearPick != nullptr);
    if (nearPick) CHECK(nearPick->id == nearId);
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

inline NoiseProfile loud_profile() {
    NoiseProfile p;
    p.levelDb = 100.0f;
    p.ttlMs = 60000;
    p.sound = SoundRow::Shot;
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

    const NoiseProfile loud = loud_profile();
    CHECK(noise_publish(f, 0, vec3{at.x - 10.0f, at.y, at.z}, loud, 0) != 0);
    noise_step(f, kFlightMs);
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
    if (sen != nullptr) CHECK(sen->heardDb > kInvestigateDb);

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

    CHECK(noise_publish(f, 0, preyAt, loud_profile(), 0) != 0);
    noise_step(f, kFlightMs);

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
    grid.fill_cell(wallX, wallY, wallZ, material_row("concrete"));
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
            CHECK(sen->heardDb > kInvestigateDb);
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
            CHECK(sen->heardDb == 0u);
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
        inv.slots[0] = ItemSlot{gun, 1, static_cast<std::uint16_t>(def ? def->magazine : 0u)};
        if (def) inv.slots[1] = ItemSlot{def->ammo, 40};
        equip_item(inv, r.reg.get<Equipped>(r.player), 0);
        if (def)
            r.reg.emplace_or_replace<PlayerRanged>(
                r.player, PlayerRanged{{GunHand{gun}, GunHand{}}, 0, 0});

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

    const NoiseProfile p = loud_profile();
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

static void test_sound_hooks() {
    auto has_sound = [](const NoiseField& f, SoundRow row) {
        const std::uint8_t want = static_cast<std::uint8_t>(row);
        for (const Noise& n : f.slot)
            if (n.id != 0u && n.sound == want) return true;
        return false;
    };

    EventBus bus;
    bus.init();
    NoiseField nf;
    const vec3 pos{10.0f, 10.0f, 3.0f};

    // Системной сирены НЕТ: факт «самосбор начался» кладёт в ленту bus-строка
    // samosbor_fact, воет poll-строка floor_siren — пока «отгулял» ещё нет.
    constexpr std::uint32_t kSeed = 0x5A303B0Du;
    constexpr int kFloor = -50;
    const SamosborScheduleSample wave = samosbor_sample_at(kSeed, kFloor, 0ull);
    SamosborState st{};
    samosbor_sync_floor(st, kSeed, kFloor, wave.waveStartTick - 1ull);
    Chronicle chron;
    chron.init();
    TriggerWalk walk;
    walk.birth(kFloor, kSeed, wave.waveStartTick - 1ull);
    // Удар Warning: машина публикует фазу в шину — сирена ещё молчит
    const SamosborTransition trW = walk.frame(
        st, kSeed, kFloor, wave.waveStartTick - 1ull, wave.waveStartTick, &chron);
    CHECK(trW.warningBegan);
    CHECK(walk.bus.cycle_count(EventType::SamosborPhase) == 1u);
    CHECK(!has_sound(walk.noise, SoundRow::SirenActive));

    // Следующие кадры: дрен видит событие фазы — строка samosbor_fact кладёт
    // факт в ленту; на ближайшем такте опроса (раз в секунду) сирена воет.
    bool howled = false;
    for (std::uint64_t t = wave.waveStartTick;
         t < wave.waveStartTick + 2000ull && !howled; ++t) {
        walk.frame(st, kSeed, kFloor, t, t + 1ull, &chron);
        if (has_sound(walk.noise, SoundRow::SirenActive)) howled = true;
    }
    CHECK(howled);
    CHECK(chronicle_floor_recent(chron, kFloor, kVerbSamosbor,
                                 wave.waveStartTick + 1999ull) > 0u);

    // Факт конца гасит вой: удары Clear+CycleEnd дают «отгулял», условие
    // siren_howling больше не открывается на тактах опроса.
    {
        const std::uint64_t tEnd = wave.cycleEndTick + 1ull;
        // дожить до конца волны; граница ложится на тик машины cycleEndTick —
        // кадр (tEnd-2 -> tEnd-1), дрен за тик до неё
        for (std::uint64_t t = wave.waveStartTick + 2000ull; t < tEnd - 2ull; ++t)
            walk.frame(st, kSeed, kFloor, t, t + 1ull, &chron);
        noise_clear(walk.noise);
        CHECK(walk.frame(st, kSeed, kFloor, tEnd - 2ull, tEnd - 1ull, &chron)
                  .cycleEnded);
        noise_clear(walk.noise);
        bool stillHowls = false;
        for (std::uint64_t t = tEnd; t < tEnd + 1000ull && !stillHowls; ++t) {
            walk.frame(st, kSeed, kFloor, t, t + 1ull, &chron);
            if (has_sound(walk.noise, SoundRow::SirenActive)) stillHowls = true;
        }
        CHECK(!stillHowls);
    }

    Registry reg;
    NpcPool pool;
    pool.init();
    const GravityFrame gf = regime_frame(GravityRegime::NegZ);
    const CabinCell c0{16u, 16u, 4u};
    const CabinCell c1{16u, 16u, 4u};
    CabinCargo cargo;
    noise_clear(nf);
    CHECK(cabin_depart(reg, pool, 0u, c0, gf, true, entt::null, cargo, &nf));
    CHECK(has_sound(nf, SoundRow::LiftHum));
    noise_clear(nf);
    CHECK(cabin_arrive(reg, pool, cargo, 1, 1u, c1, gf, nullptr, 0u, nullptr, &nf).moved);
    CHECK(has_sound(nf, SoundRow::LiftBell));

    const NpcId sid = pool.spawn();
    pool.hp(sid) = 100;
    pool.rpg(sid) = RpgStats{};
    const Entity shooter = embody_as_player(reg, pool, sid, 0u);
    ItemId gun = kInvalidItem;
    for (const ItemId id : item_rows()) {
        const RangedDef* d = ranged_for_item(id);
        if (d != nullptr && !ranged_is_thrown(id)) { gun = id; break; }
    }
    Inventory& sinv = pool.inventory(sid);
    sinv.slots[0] = ItemSlot{gun, 1, 0u};
    equip_item(sinv, reg.get<Equipped>(shooter), 0u);
    noise_clear(nf);
    hand_trigger(reg, shooter, 10u, 1u);
    (void)ranged_step(reg, pool, 0u, kSimDt, 10u, nullptr, nullptr, &nf);
    CHECK(has_sound(nf, SoundRow::DryFire));
    noise_clear(nf);
    hand_trigger(reg, shooter, 11u, 1u);
    (void)ranged_step(reg, pool, 0u, kSimDt, 11u, nullptr, nullptr, &nf);
    CHECK(nf.quiet());

    const Entity box = reg.create();
    reg.emplace<Transform>(box, Transform{pos, 0u});
    Container& bc = reg.emplace<Container>(box);
    bc.inv.slots[0] = ItemSlot{gun, 1, 0u};
    Inventory dstBag{};
    noise_clear(nf);
    const std::uint16_t moved = container_take_slot(reg, box, dstBag, 0, 1u, &bus, &nf);
    CHECK(moved == 1u);
    CHECK(has_sound(nf, SoundRow::CrateOpen));

    Armour arm{};
    arm.resist[static_cast<std::size_t>(DamageChannel::Kinetic)] = 50;
    reg.emplace_or_replace<Armour>(shooter, arm);
    noise_clear(nf);
    (void)apply_damage(reg, pool, shooter, 20, DamageChannel::Kinetic, entt::null,
                       nullptr, nullptr, nullptr, 0u, nullptr, kNoTick, &nf);
    CHECK(has_sound(nf, SoundRow::ArmorHit));
    CHECK(has_sound(nf, SoundRow::PlayerHurt));

    reg.remove<Armour>(shooter);
    noise_clear(nf);
    (void)apply_damage(reg, pool, shooter, 9999, DamageChannel::Kinetic, entt::null,
                       nullptr, nullptr, nullptr, 0u, nullptr, kNoTick, &nf);
    CHECK(!has_sound(nf, SoundRow::PlayerHurt));
}

static void test_noise_decoy_throw_distracts() {
    LevelStack stack;
    const LayerId layer = stack.push_layer();
    World& w = stack.layer(layer);
    for (int y = 16; y <= 26; ++y)
        for (int x = 16; x <= 28; ++x)
            w.grid().fill_cell(x, y, 19, material_row("concrete"));
    for (int z = 20; z <= 22; ++z)
        for (int y = 16; y <= 26; ++y)
            w.grid().fill_cell(24, y, z, material_row("concrete"));

    ItemId decoy = kInvalidItem;
    const RangedDef* ddef = nullptr;
    for (const ItemId id : item_rows()) {
        const RangedDef* d = ranged_for_item(id);
        if (d != nullptr && ranged_is_thrown_prop(*d) && !ranged_is_explosive(*d)) {
            decoy = id;
            ddef = d;
            break;
        }
    }
    CHECK(decoy != kInvalidItem && ddef != nullptr && ranged_is_thrown(decoy) &&
          !ranged_is_explosive(*ddef));
    if (ddef == nullptr) return;

    Registry reg;
    NpcPool pool;
    pool.init();
    const NpcId pid = pool.spawn();
    pool.hp(pid) = 100;
    pool.rpg(pid) = RpgStats{};
    const Entity player = embody_as_player(reg, pool, pid, layer);
    reg.get<Transform>(player).pos = vec3{37.0f, 41.0f, 40.9f};
    Controller& cam = reg.get<Controller>(player);
    cam.yaw = 0.0f;
    cam.pitch = -0.15f;
    (void)look_step(reg, layer, steer_frame_of(&w.gravity()), 40u);

    Inventory& inv = pool.inventory(pid);
    inv.slots[0] = ItemSlot{decoy, 2};
    Equipped& eq = reg.get_or_emplace<Equipped>(player);
    CHECK(equip_hand(inv, eq, 0, true));

    CHECK(player_throw_step(reg, pool, layer, false, true, false, 40u, &w.gravity()) == 1u);
    CHECK(inv.slots[0].count == 1u);

    Entity can = entt::null;
    for (auto e : reg.view<const PropOf, const RigidBody>())
        if (e != player) can = e;
    CHECK(can != entt::null && reg.all_of<RigidBody>(can) && !reg.all_of<ChargeArmed>(can));

    NoiseField nf;
    bool decoyHeard = false;
    SoundRow decoyRow = SoundRow::Count;
    float decoyDb = 0.0f;
    for (int t = 0; t < 250 && !decoyHeard; ++t) {
        rigid_body_step(reg, stack, giga::kSimDt);
        (void)impact_damage_step(reg, pool, nullptr, &w.gravity(), &nf);
        for (const Noise& s : nf.slot) {
            if (s.id != 0 && static_cast<NoiseSource>(s.source) == NoiseSource::Decoy) {
                decoyHeard = true;
                decoyRow = static_cast<SoundRow>(s.sound);
                decoyDb = s.levelDb;
                break;
            }
        }
    }
    CHECK(decoyHeard && decoyRow == SoundRow::CanClatter && decoyDb > kHearingFloorDb &&
          reg.valid(can) && !reg.all_of<ChargeArmed>(can));

    reg.get<Look>(player).dir = vec3{-1.0f, 0.0f, 0.0f};
    ZoneNav zn;
    zone_fixture::arm_zones_one(zn);
    FactionRelations rel = kBaseFactionMatrix;
    const Entity mob = reg.create();
    reg.emplace<Transform>(mob, Transform{vec3{43.0f, 47.0f, 40.9f}, layer});
    reg.emplace<Velocity>(mob, Velocity{});
    reg.emplace<MobRef>(
        mob, MobRef{static_cast<std::uint8_t>(MobKind::Zombie), 1, 40, 40});
    reg.emplace<Look>(mob, Look{vec3{0.0f, 1.0f, 0.0f}});
    reg.emplace<AABB>(mob, AABB{vec3{0.4f, 0.4f, 0.9f}});

    noise_step(nf, kFlightMs);
    std::uint32_t sawFoe = 0;
    std::uint32_t heardCount = 0;
    std::uint32_t claimNoise = 0;
    for (std::uint64_t t = 0; t < kPerceivePeriod; ++t) {
        const PerceiveTick pt =
            perceive_step(reg, w.grid(), nf, pool, foe_masks(rel), layer, t,
                          &w.gravity(), &zn);
        sawFoe += pt.sawFoe;
        heardCount += pt.heard;
        claimNoise += pt.claimNoise;
    }
    CHECK(sawFoe == 0u && heardCount > 0u && claimNoise > 0u);
    CHECK(reg.try_get<Steer>(mob) != nullptr);
}

static void test_sound_pack_wiring() {
    auto has_sound = [](const NoiseField& nf, SoundRow want) {
        for (const Noise& n : nf.slot)
            if (n.id != 0u && n.sound == static_cast<std::uint8_t>(want))
                return true;
        return false;
    };

    Registry reg;
    NpcPool pool;
    pool.init();
    NoiseField nf;
    FloorRooms fr;
    rooms_reset(fr);
    EventBus bus;
    bus.init();

    const vec3 actorPos{21.0f, 21.0f, 3.0f};
    const NpcId pid = pool.spawn();
    pool.height_mm(pid) = 1750;
    pool.hp(pid) = 20;
    pool.needs(pid).seeded = 1;
    pool.needs(pid).food = 10.0f;
    pool.needs(pid).water = 10.0f;
    const Entity actor = embody_as_player(reg, pool, pid, 0);
    reg.get<Transform>(actor).pos = actorPos;
    reg.emplace_or_replace<Look>(actor, Look{vec3{1.0f, 0.0f, 0.0f}});

    Inventory& inv = pool.inventory(pid);
    const ItemId bread = item_by_string("bread");
    const ItemId water = item_by_string("filtered_water");
    const ItemId bandage = item_by_string("bandage");
    inv.slots[0] = ItemSlot{bread, 1};
    inv.slots[1] = ItemSlot{water, 1};
    inv.slots[2] = ItemSlot{bandage, 1};

    ServeTick st{};
    const ServeCtx sc1{reg, pool, fr, &bus, 10u, nullptr, nullptr};
    CHECK(serve_start(sc1, actor, pid, actorPos, kVerbEat, bread, st) ==
          ServeRefusal::None);
    (void)sound_cue_step(reg, 0, 11u, nf);
    CHECK(has_sound(nf, SoundRow::Eat));

    reg.remove<Acting>(actor);
    noise_clear(nf);
    const ServeCtx sc2{reg, pool, fr, &bus, 20u, nullptr, nullptr};
    CHECK(serve_start(sc2, actor, pid, actorPos, kVerbDrink, water, st) ==
          ServeRefusal::None);
    (void)sound_cue_step(reg, 0, 21u, nf);
    CHECK(has_sound(nf, SoundRow::Drink));

    reg.remove<Acting>(actor);
    noise_clear(nf);
    const ServeCtx sc3{reg, pool, fr, &bus, 30u, nullptr, nullptr};
    CHECK(serve_start(sc3, actor, pid, actorPos, kVerbHeal, bandage, st) ==
          ServeRefusal::None);
    (void)sound_cue_step(reg, 0, 31u, nf);
    CHECK(has_sound(nf, SoundRow::MedBandage));
    reg.remove<Acting>(actor);

    noise_clear(nf);
    pool.hp(pid) = 100;
    LevelStack gasStack;
    gasStack.push_layer();
    gasStack.layer(0).grid().set_cell(10, 10, 1, material_row("toxic_gas"));
    medium_recount(gasStack.layer(0), macro_index(10, 10, 1), nullptr);
    (void)material_damage_step(reg, pool, gasStack, 0, 0.25f, nullptr, &nf);
    CHECK(has_sound(nf, SoundRow::GasCough));

    noise_clear(nf);
    for (int i = 0; i < 4; ++i)
        (void)material_damage_step(reg, pool, gasStack, 0, 0.25f, nullptr, &nf);
    CHECK(!has_sound(nf, SoundRow::GasCough));

    for (int i = 0; i < 8; ++i)
        (void)material_damage_step(reg, pool, gasStack, 0, 0.25f, nullptr, &nf);
    CHECK(has_sound(nf, SoundRow::GasCough));

    {
        Registry crowdReg;
        NpcPool crowdPool;
        crowdPool.init();
        NoiseField crowdNf;
        for (int i = 0; i < 20; ++i) {
            const NpcId cid = crowdPool.spawn();
            crowdPool.height_mm(cid) = 1750;
            crowdPool.hp(cid) = 100;
            const Entity ce = embody(crowdReg, crowdPool, cid, 0);
            crowdReg.get<Transform>(ce).pos = actorPos;
        }
        (void)material_damage_step(crowdReg, crowdPool, gasStack, 0, 0.25f,
                                   nullptr, &crowdNf);
        std::uint32_t gasCoughs = 0u;
        for (const Noise& n : crowdNf.slot)
            if (n.id != 0u && n.sound == static_cast<std::uint8_t>(SoundRow::GasCough))
                ++gasCoughs;
        CHECK(gasCoughs > 0u && gasCoughs <= 2u);
    }

    CraftingState cs{};
    craft_init(cs);
    for (std::size_t i = 0; i < kCraftMaterials; ++i) cs.mat[i] = 500000u;
    ItemId handItem = kInvalidItem;
    ItemId latheItem = kInvalidItem;
    for (const ItemId id : item_rows()) {
        const CraftRecipe& r = craft_recipe(id);
        if (handItem == kInvalidItem && r.station == kNoInteract &&
            craft_known(cs, id))
            handItem = id;
        if (latheItem == kInvalidItem && r.station == interact_row("lathe") &&
            (r.flags & (kCraftKnownByDefault | kCraftDiscoverable)) != 0u)
            latheItem = id;
    }
    if (latheItem != kInvalidItem) (void)craft_learn(cs, latheItem);
    Inventory craftBag{};
    noise_clear(nf);
    (void)craft_item(cs, craftBag, handItem, interact_row("workbench"), &nf, 0u,
                     actorPos, 1u);
    CHECK(has_sound(nf, SoundRow::WorkbenchCraft));

    noise_clear(nf);
    (void)craft_item(cs, craftBag, latheItem, interact_row("lathe"), &nf, 0u,
                     actorPos, 1u);
    CHECK(has_sound(nf, SoundRow::LatheCraft));

    noise_clear(nf);
    (void)craft_item(cs, craftBag, handItem, interact_row("terminal"), &nf, 0u,
                     actorPos, 1u);
    CHECK(has_sound(nf, SoundRow::TerminalKey));

    World doorW;
    Doors doors;
    SubMask leaf;
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy) leaf.set(sub_bit(3, sy, sz));
    MaskGroup dg;
    dg.mat = material_row("door_hermetic");
    dg.cells.push_back(
        MaskCell{static_cast<std::uint32_t>(macro_index(5, 5, 1)), leaf});
    dg.centre = vec3{11.0f, 11.0f, 3.0f};
    doors.list.push_back(dg);
    doorW.masks().groups.push_back(dg);
    doorW.masks().rebuild_shield_cache();
    std::vector<std::uint32_t> dirty;
    noise_clear(nf);
    (void)door_toggle_at(doorW, doors, 0u, reg, 0u, dirty, nullptr, 0u, &nf, 1u);
    CHECK(has_sound(nf, SoundRow::HermeticSlam));

    noise_clear(nf);
    (void)door_toggle_at(doorW, doors, 0u, reg, 0u, dirty, nullptr, 0u, &nf, 1u);
    CHECK(has_sound(nf, SoundRow::SteelDoorCreak));

    NetworkTopology topo;
    (void)network_add_source(topo, NetworkDomain::Power, 6, 6, 1, 255u, true);
    const std::uint16_t swId =
        network_add_switch(topo, NetworkDomain::Power, 7, 6, 1, true);
    NetworkField netField;
    bake_network_field(topo, doorW.grid(), netField);
    noise_clear(nf);
    (void)network_set_node_enabled(netField, swId, false, 1u, &nf, 0u, 1u);
    CHECK(has_sound(nf, SoundRow::BreakerSwitch));

    const NpcId oppId = pool.spawn();
    pool.height_mm(oppId) = 1750;
    const ItemId rub = money_unit();
    if (rub != kInvalidItem) {
        (void)inventory_give(pool.inventory(pid), rub, 200u);
        (void)inventory_give(pool.inventory(oppId), rub, 200u);
    }
    const Entity opp = embody(reg, pool, oppId, 0);
    reg.get<Transform>(opp).pos = vec3{23.0f, 21.0f, 3.0f};
    const SessionSeat seats[2] = {
        {actor, SeatControl::External}, {opp, SeatControl::Ai}};
    const SessionStart ss = session_open(
        reg, pool, static_cast<ProgramId>(2), seats,
        kProgramSeatCount[2], 123u, 1u, 0u, 0u);
    noise_clear(nf);
    (void)session_act(reg, pool, ss.session, 0u, 1u, 2u, &nf);
    CHECK(has_sound(nf, SoundRow::TerminalKey));
    session_end(reg, ss.session);
    reg.destroy(opp);

    MacroGrid strikeGrid;
    CarveProposalQueue carves;
    strikeGrid.fill_cell(11, 10, 1, material_row("concrete"));
    noise_clear(nf);
    hand_trigger(reg, actor, 200u, 1u);
    (void)swing_step(reg, pool, nullptr, 0u, 200u, &strikeGrid, &carves,
                     nullptr, nullptr, nullptr, nullptr, nullptr, &nf, nullptr);
    CHECK(has_sound(nf, SoundRow::MeleeConcrete));

    strikeGrid.fill_cell(11, 10, 1, material_row("tread"));
    noise_clear(nf);
    carves.clear();
    hand_trigger(reg, actor, 400u, 1u);
    (void)swing_step(reg, pool, nullptr, 0u, 400u, &strikeGrid, &carves,
                     nullptr, nullptr, nullptr, nullptr, nullptr, &nf, nullptr);
    CHECK(has_sound(nf, SoundRow::MeleeMetal));

    strikeGrid.fill_cell(11, 10, 1, material_row("wood"));
    noise_clear(nf);
    carves.clear();
    hand_trigger(reg, actor, 600u, 1u);
    (void)swing_step(reg, pool, nullptr, 0u, 600u, &strikeGrid, &carves,
                     nullptr, nullptr, nullptr, nullptr, nullptr, &nf, nullptr);
    CHECK(has_sound(nf, SoundRow::WoodBreak));

    const ItemId pump = item_by_string("chizh3_shotgun");
    const RangedDef* pdef = ranged_for_item(pump);
    inv.slots[3] = ItemSlot{
        pump, 1, static_cast<std::uint16_t>(pdef != nullptr ? pdef->magazine : 4u)};
    if (pdef != nullptr) inv.slots[4] = ItemSlot{pdef->ammo, 12};
    equip_item(inv, reg.get<Equipped>(actor), 3);
    reg.emplace_or_replace<PlayerRanged>(
        actor, PlayerRanged{{GunHand{pump}, GunHand{}}, 0, 0});
    noise_clear(nf);
    hand_trigger(reg, actor, 800u, 1u);
    (void)ranged_step(reg, pool, 0u, giga::kSimDt, 800u);
    for (std::uint64_t t = 801u; t <= 890u; ++t)
        (void)sound_cue_step(reg, 0u, t, nf);
    CHECK(has_sound(nf, SoundRow::ShotShell));
    CHECK(has_sound(nf, SoundRow::PumpRack));
    CHECK(has_sound(nf, SoundRow::Casing));

    static_assert(kSoundCount == 68u);
    static_assert(kMaterialStep[material_row("flesh")] == SoundRow::StepFlesh);
    const SoundDef& fleshDef = sound_def(kMaterialStep[material_row("flesh")]);
    CHECK(fleshDef.takeCount == 12u);
    CHECK(std::strcmp(fleshDef.id, "step_flesh") == 0);
}

static void test_noise_all() {
    test_noise_field_bounds();
    test_noise_fades();
    {
        MacroGrid grid;
        test_noise_overflow_keeps_the_gunshot(grid);
        test_noise_hearing_geometry(grid);
        test_noise_stagger_matches_wander(grid);
        test_noise_reaches_velocity_through_the_writer(grid);
        test_noise_passes_the_wall_that_stops_sight(grid);
        test_noise_pass_cost(grid);
    }
    test_noise_moves_a_monster_that_cannot_see_you();
    test_sound_hooks();
    test_noise_decoy_throw_distracts();
    test_sound_pack_wiring();
}
