#include "game/core.h"

#include <chrono>
#include <cstdio>
#include <cstring>

#include "core/calendar.h"
#include "core/table_guard.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/body_pose_step.h"
#include "game/container.h"
#include "game/door_crowd.h"
#include "game/elevator.h"
#include "game/equip_light.h"
#include "game/impact.h"
#include "game/input_steer.h"
#include "game/loot.h"
#include "game/needs_step.h"
#include "game/room_supply.h"
#include "game/serve_step.h"
#include "game/sound_cue.h"
#include "game/witness.h"
#include "game/xp.h"
#include "sim/anchor.h"
#include "sim/controller.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "world/gravity.h"
#include "world/surface.h"

namespace giga::game {
namespace {

World& world_of(Core& c) { return c.floor.stack.layer(c.floor.layer); }

std::uint64_t tick_of(const Core& c) { return c.tower.passport.tick; }

double seconds_of(const Core& c) {
    return static_cast<double>(tick_of(c)) * static_cast<double>(kSimDt);
}

void step_deed_xp(Core& c) {
    (void)deed_xp_step(c.floor.reg, c.tower.pool, c.floor.bus);
}

void step_witness(Core& c) {
    FloorTally& t = c.floor.tally;
    t.relations = {};
    if (c.floor.witnessHold) return;
    const World& w = world_of(c);
    const WitnessTick wt = witness_step(
        c.floor.reg, c.tower.pool, c.tower.factionRel, c.floor.bus, c.floor.rooms,
        c.tower.chron, w, c.floor.layer, static_cast<std::int16_t>(c.floor.number),
        tick_of(c), &c.floor.nav.sound_field(),
        w.subfields().find<CellType>(kSubMaterialName), &c.floor.nav.light_vis(),
        &c.floor.lights.table);
    t.relations.kills = wt.witnessed;
    t.relations.changes = wt.changes;
}

void step_supply(Core& c) {
    (void)supply_cells_follow(c.floor.reg, c.floor.layer, c.floor.bus);
    rooms_supply_step(c.floor.rooms, c.floor.bus);
}

// сирена звучит из кабины хаба, ближайшего к телу с вводом
vec3 siren_pos(Core& c) {
    vec3 pos{0.0f, 0.0f, 0.0f};
    if (!c.floor.reg.valid(c.floor.player)) return pos;
    const Transform* pt = c.floor.reg.try_get<const Transform>(c.floor.player);
    if (pt == nullptr) return pos;
    pos = pt->pos;
    const GravityFrame gf = steer_frame_of(&world_of(c).gravity());
    const auto axis = [&](int a) {
        return cell_of_metres(a == 0 ? pt->pos.x : (a == 1 ? pt->pos.y : pt->pos.z));
    };
    const int pa = axis(gf.tanA);
    const int pb = axis(gf.tanB);
    const int ph = axis(gf.axis);
    int nh = -1;
    int bestD2 = 1 << 30;
    for (int hi = 0; hi < kFastHubsPerFloor; ++hi) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hi, hx, hy);
        const int da = wrap_delta(pa, static_cast<int>(hx), kMacroDim);
        const int db = wrap_delta(pb, static_cast<int>(hy), kMacroDim);
        const int d2 = da * da + db * db;
        if (d2 < bestD2) {
            bestD2 = d2;
            nh = hi;
        }
    }
    if (nh < 0) return pos;
    const CabinCell hc =
        lift_cabin_cell(gf, nh, static_cast<std::uint8_t>(wrap_macro(ph)));
    return vec3{(static_cast<float>(hc.cx) + 0.5f) * kCellSize,
                (static_cast<float>(hc.cy) + 0.5f) * kCellSize,
                (static_cast<float>(hc.cz) + 0.5f) * kCellSize};
}

void step_triggers(Core& c) {
    const vec3 siren = siren_pos(c);
    TriggerCtx tctx;
    tctx.bus = &c.floor.bus;
    tctx.chron = &c.tower.chron;
    tctx.noise = &c.floor.noise;
    tctx.view = &c.condView;
    tctx.samosbor = &c.floor.samosbor;
    tctx.emitterPos = &siren;
    tctx.layer = c.floor.layer;
    tctx.floor = static_cast<std::int16_t>(c.floor.number);
    tctx.simTick = tick_of(c);
    TriggerDrainReport report{};
    c.floor.triggers.drain(tctx, report);
    c.floor.samosborDrain = report.samosbor;
}

void step_bus_clear(Core& c) { c.floor.bus.clear(); }

void step_lamp_levels(Core& c) {
    lamp_levels_step(c.floor.reg, c.floor.layer, c.floor.lights.table,
                     c.floor.nav.network(), tick_of(c));
}

void step_noise(Core& c) {
    noise_step(c.floor.noise, static_cast<std::uint32_t>(kSimDt * 1000.0f + 0.5f));
}

void step_sound_cue(Core& c) {
    sound_cue_step(c.floor.reg, c.floor.layer, tick_of(c), c.floor.noise);
}

void step_equip_forget(Core& c) { equip_forget_step(c.floor.reg, c.tower.pool); }

void step_big_judge(Core& c) {
    c.floor.judgeDirty.clear();
    big_judge_step(world_of(c), c.floor.judgeDirty);
}

void step_big_judge_debt(Core& c) {
    if (!c.floor.judgeDirty.empty())
        (void)core_geometry_changed(c, GeomWriter::JudgeBig, c.floor.layer,
                                    c.floor.judgeDirty, 0x5EEDBEEFu);
}

void step_network_leak(Core& c) {
    if (NetworkField* nf = c.floor.nav.network_mut(); nf != nullptr)
        (void)network_leak_step(*nf, world_of(c), c.floor.excretedCells);
}

void step_panic(Core& c) {
    ai_panic_publish_step(c.floor.reg, c.tower.pool, c.floor.diffusion, world_of(c),
                          c.floor.layer, kSimDt);
}

void step_diffusion(Core& c) {
    diffusion_tick(c.floor.diffusion, world_of(c), c.floor.layer, tick_of(c));
}

void step_perceive(Core& c) {
    World& w = world_of(c);
    FloorTally& t = c.floor.tally;
    t.perceive = perceive_step(
        c.floor.reg, w.grid(), c.floor.noise, c.tower.pool,
        foe_masks(c.tower.factionRel), c.floor.layer, tick_of(c), &w.gravity(),
        &c.floor.nav.zones(), &c.floor.nav.sound_field(),
        w.subfields().find<CellType>(kSubMaterialName), &c.floor.nav.light_vis(),
        &c.floor.lights.table);
    t.heardMobs = t.perceive.heard;
    t.boi.turned += t.perceive.turned;
}

void step_ai(Core& c) {
    World& w = world_of(c);
    c.floor.tally.ai = ai_step(
        c.floor.reg, c.tower.pool, w.fields().find<float>("danger"), w.grid(),
        c.floor.layer, seconds_of(c), kSimDt, c.floor.aiCfg, &c.floor.aiMem, nullptr,
        &w, &c.floor.bus, tick_of(c), &c.floor.nav.zones());
}

void step_ai_equip(Core& c) {
    ai_equip_step(c.floor.reg, c.tower.pool, c.floor.layer, tick_of(c));
}

void step_controller(Core& c) {
    controller_step(c.floor.reg, kSimDt, &world_of(c).gravity());
}

void step_input_steer(Core& c) {
    (void)input_steer_step(c.floor.reg, c.floor.layer, &world_of(c).gravity(),
                           tick_of(c));
}

const FloorClaimRow* claim_of(int number) {
    for (const FloorClaimRow& r : kFloorClaims)
        if (r.number == number) return &r;
    return nullptr;
}

struct SealCtx {
    Core* core;
    const World* world;
    std::int16_t observed;
};

void seal_hit(Entity target, std::int16_t hpDmg, std::int16_t, void* user) {
    SealCtx* s = static_cast<SealCtx*>(user);
    ActiveFloor& f = s->core->floor;
    const DamageResult dr = apply_damage(
        f.reg, s->core->tower.pool, target, hpDmg, DamageChannel::Kinetic,
        kWorldActor, &s->world->grid(), nullptr, &s->world->gravity(), 0u, nullptr,
        tick_of(*s->core));
    if (target == f.player)
        s->observed = static_cast<std::int16_t>(s->observed + dr.applied);
}

void seal_bodies(Core& c) {
    ActiveFloor& f = c.floor;
    const World& w = world_of(c);
    SealCtx ctx{&c, &w, 0};
    SamosborSealReport rep;
    const SamosborVariant var = static_cast<SamosborVariant>(f.samosbor.variant);
    const auto seal = [&](Entity e, const Transform& tr) {
        if (tr.layer != f.layer) return;
        samosbor_seal_body(w, f.rooms, f.doors.list, f.doors.lift, door_closed,
                           tr.pos, var, rep, seal_hit, e, &ctx);
    };
    for (auto e : f.reg.view<const NpcRef, const Transform>()) {
        if (f.reg.any_of<Dead, Corpse, MobRef>(e)) continue;
        seal(e, f.reg.get<const Transform>(e));
    }
    for (auto e : f.reg.view<const MobRef, const Transform>()) {
        if (f.reg.any_of<Dead, Corpse>(e)) continue;
        seal(e, f.reg.get<const Transform>(e));
    }
    f.tally.samosborDamage =
        static_cast<std::int16_t>(f.tally.samosborDamage + ctx.observed);
}

void step_anomaly(Core& c) {
    ActiveFloor& f = c.floor;
    FloorTally& t = f.tally;
    const std::uint64_t tick = tick_of(c);
    t.samosborTr = samosbor_step_floor(
        f.samosbor, c.streamer.floor_seed_of(c.tower.registry, f.number), f.number,
        tick, tick + 1ull, &f.samosborDrain, &f.bus);
    f.samosborDrain = SamosborTransition{};
    if (t.samosborTr.cycleEnded) ++t.samosborCycles;
    const FloorClaimRow* claim = claim_of(f.number);
    t.fog = samosbor_fog_tick(
        f.reg, c.tower.pool, world_of(c), f.rooms, f.samosbor, t.samosborTr,
        f.layer, f.player, f.number,
        danger_for_hostility(claim != nullptr ? claim->danger : 0.0f), tick);
    if (t.samosborTr.sealed) seal_bodies(c);
}

void step_ai_fight(Core& c) {
    World& w = world_of(c);
    ai_fight_step(c.floor.reg, c.tower.pool, c.floor.layer, tick_of(c),
                  &c.floor.nav.zones(), &w.gravity(), &w.grid());
}

void step_patrol(Core& c) {
    World& w = world_of(c);
    c.floor.tally.patrol = ai_patrol_step(c.floor.reg, c.floor.nav.zones(),
                                          c.floor.layer, &w.gravity(), tick_of(c),
                                          &w.grid());
}

void step_serve(Core& c) {
    c.floor.tally.serve = ServeTick{};
    serve_step(ServeCtx{c.floor.reg, c.tower.pool, c.floor.rooms, &c.floor.bus,
                        tick_of(c), &world_of(c), &c.floor.excretedCells},
               c.floor.layer, c.floor.tally.serve);
}

void step_place(Core& c) {
    World& w = world_of(c);
    FloorTally& t = c.floor.tally;
    t.place = place_errand_step(c.floor.reg, c.tower.pool, c.floor.rooms,
                                c.floor.layer, seconds_of(c), tick_of(c),
                                &w.gravity(), &c.floor.nav.zones(), &t.serve,
                                &c.floor.bus, &w.grid());
    place_window_add(t.hod, t.place);
}

void step_wander(Core& c) {
    World& w = world_of(c);
    c.floor.tally.wander = wander_step(c.floor.reg, w.grid(), c.tower.pool,
                                       c.floor.nav.zones(), c.floor.layer,
                                       tick_of(c), &w.gravity());
}

void step_guide(Core& c) {
    World& w = world_of(c);
    c.floor.tally.guide = guide_step(c.floor.reg, c.floor.nav.zones(), c.floor.layer,
                                     tick_of(c), &w.gravity(), &w.grid());
}

void step_look(Core& c) {
    c.floor.tally.look = look_step(c.floor.reg, c.floor.layer,
                                   steer_frame_of(&world_of(c).gravity()),
                                   tick_of(c));
}

void step_door_crowd(Core& c) {
    c.floor.tally.doorsOpened =
        door_crowd_step(world_of(c), c.floor.doors, c.floor.reg, c.floor.layer,
                        tick_of(c), c.floor.doorDirty, &c.floor.noise);
}

void step_prop_pins(Core& c) {
    c.floor.pinCells.clear();
    c.floor.tally.pins = prop_pins_sync(c.floor.reg, c.floor.stack, c.floor.layer,
                                        &c.floor.pinCells);
    if (!c.floor.pinCells.empty())
        (void)core_geometry_changed(c, GeomWriter::Pin, c.floor.layer,
                                    c.floor.pinCells, 0x9123A000u);
}

void step_physics(Core& c) {
    c.floor.tally.physicsBad = physics_step(c.floor.reg, c.floor.stack, kSimDt);
}

void step_gait(Core& c) {
    gait_step(c.floor.reg, c.floor.stack, c.floor.layer, kSimDt);
}

void step_pose_drive(Core& c) {
    pose_drive_step(c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer,
                    tick_of(c), kSimDt);
}

void step_body_carriers(Core& c) {
    body_carriers_step(c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer,
                       tick_of(c));
}

void step_rigid(Core& c) { rigid_body_step(c.floor.reg, c.floor.stack, kSimDt); }

void step_attachment_reaper(Core& c) { attachment_reaper_step(c.floor.reg); }

void step_impact_damage(Core& c) {
    impact_damage_step(c.floor.reg, c.tower.pool, &c.floor.particleBursts, nullptr,
                       &c.floor.noise);
}

void step_material_damage(Core& c) {
    material_damage_step(c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer,
                         kSimDt, &c.floor.particleBursts, &c.floor.noise);
}

void step_ranged(Core& c) {
    ranged_step(c.floor.reg, c.tower.pool, c.floor.layer, kSimDt, tick_of(c),
                &world_of(c).gravity(), &c.floor.tally.boi, &c.floor.noise);
}

void step_hand_switch(Core& c) {
    hand_switch_step(c.floor.reg, c.tower.pool, tick_of(c));
}

void step_swing(Core& c) {
    World& w = world_of(c);
    const StainSink stain{&w, &c.floor.stainDirty};
    c.floor.tally.swings = SwingLog{};
    swing_step(c.floor.reg, c.tower.pool, &c.floor.bus, c.floor.layer, tick_of(c),
               &w.grid(), &c.floor.combatCarves, &c.floor.particleBursts,
               &w.gravity(), &c.floor.tally.boi, &stain, &c.floor.tally.swings,
               &c.floor.noise, w.subfields().find<CellType>(kSubMaterialName));
}

void step_mob_attack(Core& c) {
    World& w = world_of(c);
    const StainSink stain{&w, &c.floor.stainDirty};
    c.floor.tally.meleeHits +=
        mob_attack_step(c.floor.reg, w.grid(), c.tower.pool, c.floor.bus,
                        c.floor.layer, tick_of(c), &c.floor.particleBursts,
                        &w.gravity(), &stain, &c.floor.tally.boi, &c.floor.noise);
}

void step_projectile(Core& c) {
    c.floor.tally.meleeHits += projectile_step(
        c.floor.reg, c.tower.pool, c.floor.bus, c.floor.stack, c.floor.layer, kSimDt,
        tick_of(c), &c.floor.combatCarves, &c.floor.stainDirty,
        &c.floor.particleBursts, &c.floor.noise, &c.floor.excretedCells,
        &c.floor.tally.boi);
}

void step_charge(Core& c) {
    c.floor.tally.meleeHits += charge_step(
        c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer, tick_of(c),
        &c.floor.combatCarves, &c.floor.particleBursts, &c.floor.noise, &c.floor.bus,
        &c.floor.excretedCells);
}

float ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() -
                                                    t0)
        .count();
}

void step_combat_carve(Core& c) {
    ActiveFloor& f = c.floor;
    CarveProposalQueue& q = f.combatCarves;
    CarveTally& t = f.tally.carve;
    t = CarveTally{};
    t.proposals = q.count;
    t.droppedFull = q.droppedFull;
    t.droppedDegenerate = q.droppedDegenerate;
    t.clampedRadius = q.clampedRadius;
    World& w = world_of(c);
    for (std::uint8_t i = 0; i < q.count; ++i) {
        const CarveProposal& pr = q.items[i];
        const auto t0 = std::chrono::steady_clock::now();
        const CarveApplied ap =
            apply_carve_proposal(w, pr, f.carveScratch, f.carveResult, f.excretedCells);
        t.sphereMs += ms_since(t0);
        if (f.geomEcho) {
            CarveEcho e;
            e.proposal = pr;
            e.applied = ap;
            if (ap.removed > 0) {
                const CarveResult& r = f.carveResult;
                e.destroyedFirst = static_cast<std::uint32_t>(f.carveEchoVoxels.size());
                e.destroyedCount = static_cast<std::uint32_t>(r.destroyed.size());
                f.carveEchoVoxels.insert(f.carveEchoVoxels.end(), r.destroyed.begin(),
                                         r.destroyed.end());
                e.detachedFirst = static_cast<std::uint32_t>(f.carveEchoVoxels.size());
                e.detachedCount = static_cast<std::uint32_t>(r.detached.size());
                f.carveEchoVoxels.insert(f.carveEchoVoxels.end(), r.detached.begin(),
                                         r.detached.end());
            }
            f.carveEchoes.push_back(e);
        }
        if (ap.removed <= 0) continue;
        ++t.sites;
        t.cells += f.carveResult.dirtyCells.size();
        (void)core_geometry_changed(c, GeomWriter::Carve, f.layer,
                                    f.carveResult.dirtyCells, pr.seed, &t.debt);
    }
    q.clear();
}

void step_encumbrance(Core& c) {
    c.floor.tally.encumbrance =
        encumbrance_step(c.floor.reg, c.tower.pool, c.floor.layer, kSimDt, tick_of(c),
                         &c.floor.noise, &world_of(c));
}

void step_needs(Core& c) {
    FloorTally& t = c.floor.tally;
    t.needs = needs_step(c.floor.reg, c.tower.pool, c.floor.layer, kSimDt,
                         &c.floor.bus, tick_of(c), &world_of(c),
                         &c.floor.excretedCells);
    t.needsHpLost += t.needs.hpLost;
    t.crowdDead += t.needs.crowdKilled;
}

void step_loot_dead_mobs(Core& c) {
    loot_dead_mobs(c.floor.reg, c.floor.layer, c.floor.number,
                   static_cast<std::uint32_t>(tick_of(c)));
}

void step_drop_dead_hands(Core& c) {
    c.floor.tally.handDrops =
        drop_dead_hands(c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer);
}

InputDeath input_death(Core& c) {
    ActiveFloor& f = c.floor;
    InputDeath out;
    if (!f.reg.valid(f.player)) return out;
    const Dead* dead = f.reg.try_get<const Dead>(f.player);
    if (dead == nullptr) return out;
    out.died = true;
    out.cause = death_cause(f.reg, f.player, *dead);
    const NpcPool& pool = c.tower.pool;
    if (const NpcRef* nr = f.reg.try_get<const NpcRef>(f.player);
        nr != nullptr && pool.valid(nr->id)) {
        out.id = nr->id;
        out.handle = npc_handle(nr->id, nr->gen);
        out.account = pool.account(nr->id);
        char first[kNameLen + 1] = {};
        char last[kNameLen + 1] = {};
        std::memcpy(first, pool.name(nr->id).data(), kNameLen);
        std::memcpy(last, pool.surname(nr->id).data(), kNameLen);
        if (first[0] != '\0' && last[0] != '\0')
            std::snprintf(out.name, sizeof out.name, "%s %s", first, last);
        else if (first[0] != '\0')
            std::snprintf(out.name, sizeof out.name, "%s", first);
    }
    if (f.reg.valid(dead->killer))
        if (const NpcRef* kr = f.reg.try_get<const NpcRef>(dead->killer);
            kr != nullptr && pool.valid(kr->id))
            out.killer = npc_handle(kr->id, kr->gen);
    if (const Transform* tr = f.reg.try_get<const Transform>(f.player))
        out.room = room_at(f.rooms, cell_of_metres(tr->pos.x), cell_of_metres(tr->pos.y),
                           cell_of_metres(tr->pos.z));
    return out;
}

void step_deaths(Core& c) {
    ActiveFloor& f = c.floor;
    FloorTally& t = f.tally;
    t.inputDeath = input_death(c);
    if (t.inputDeath.died)
        (void)chronicle_record_host_death(
            c.tower.chron, tick_of(c), t.inputDeath.handle, t.inputDeath.killer,
            static_cast<std::int16_t>(f.number), t.inputDeath.room);
    t.deaths += finalize_deaths(f.reg, f.stack, c.tower.pool, f.bus, tick_of(c),
                                &t.deathCauses);
}

void step_body_parts(Core& c) {
    (void)body_parts_step(c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer,
                          tick_of(c));
}

void step_anchors(Core& c) { (void)anchor_step(c.floor.reg); }

void step_equip_lamps(Core& c) {
    equip_lamps_step(c.floor.reg, c.tower.pool, c.floor.layer,
                     steer_frame_of(&world_of(c).gravity()), c.floor.lights.table.hands);
}

void step_world_clock(Core& c) {
    Tower& t = c.tower;
    const std::uint64_t prev = t.passport.tick++;
    if (!calendar_macro_border(prev, t.passport.tick)) return;
    t.stats = t.sim.step_world(t.pool, t.passport.tick, t.params);
    (void)chronicle_macro_ingest(t.chron, t.sim);
    macro_probe_print(t.pool, t.sim);
}

struct FloorStepRow {
    FloorStep step;
    const char* name;
    void (*run)(Core&);
};

constexpr FloorStepRow kFloorSteps[] = {
    {FloorStep::DeedXp, "deed_xp", step_deed_xp},
    {FloorStep::Witness, "witness", step_witness},
    {FloorStep::Supply, "supply", step_supply},
    {FloorStep::Triggers, "triggers", step_triggers},
    {FloorStep::BusClear, "bus_clear", step_bus_clear},
    {FloorStep::LampLevels, "lamp_levels", step_lamp_levels},
    {FloorStep::Noise, "noise", step_noise},
    {FloorStep::SoundCue, "sound_cue", step_sound_cue},
    {FloorStep::EquipForget, "equip_forget", step_equip_forget},
    {FloorStep::BigJudge, "big_judge", step_big_judge},
    {FloorStep::BigJudgeDebt, "big_judge_debt", step_big_judge_debt},
    {FloorStep::NetworkLeak, "network_leak", step_network_leak},
    {FloorStep::Panic, "panic", step_panic},
    {FloorStep::Diffusion, "diffusion", step_diffusion},
    {FloorStep::Perceive, "perceive", step_perceive},
    {FloorStep::Ai, "ai", step_ai},
    {FloorStep::AiEquip, "ai_equip", step_ai_equip},
    {FloorStep::Controller, "controller", step_controller},
    {FloorStep::InputSteer, "input_steer", step_input_steer},
    {FloorStep::Anomaly, "anomaly", step_anomaly},
    {FloorStep::AiFight, "ai_fight", step_ai_fight},
    {FloorStep::Patrol, "patrol", step_patrol},
    {FloorStep::Serve, "serve", step_serve},
    {FloorStep::Place, "place", step_place},
    {FloorStep::Wander, "wander", step_wander},
    {FloorStep::Guide, "guide", step_guide},
    {FloorStep::Look, "look", step_look},
    {FloorStep::DoorCrowd, "door_crowd", step_door_crowd},
    {FloorStep::PropPins, "prop_pins", step_prop_pins},
    {FloorStep::Physics, "physics", step_physics},
    {FloorStep::Gait, "gait", step_gait},
    {FloorStep::PoseDrive, "pose_drive", step_pose_drive},
    {FloorStep::BodyCarriers, "body_carriers", step_body_carriers},
    {FloorStep::Rigid, "rigid", step_rigid},
    {FloorStep::AttachmentReaper, "attachment_reaper", step_attachment_reaper},
    {FloorStep::ImpactDamage, "impact_damage", step_impact_damage},
    {FloorStep::MaterialDamage, "material_damage", step_material_damage},
    {FloorStep::Ranged, "ranged", step_ranged},
    {FloorStep::HandSwitch, "hand_switch", step_hand_switch},
    {FloorStep::Swing, "swing", step_swing},
    {FloorStep::MobAttack, "mob_attack", step_mob_attack},
    {FloorStep::Projectile, "projectile", step_projectile},
    {FloorStep::Charge, "charge", step_charge},
    {FloorStep::CombatCarve, "combat_carve", step_combat_carve},
    {FloorStep::Encumbrance, "encumbrance", step_encumbrance},
    {FloorStep::Needs, "needs", step_needs},
    {FloorStep::LootDeadMobs, "loot_dead_mobs", step_loot_dead_mobs},
    {FloorStep::DropDeadHands, "drop_dead_hands", step_drop_dead_hands},
    {FloorStep::Deaths, "deaths", step_deaths},
    {FloorStep::BodyParts, "body_parts", step_body_parts},
    {FloorStep::Anchors, "anchors", step_anchors},
    {FloorStep::EquipLamps, "equip_lamps", step_equip_lamps},
    {FloorStep::WorldClock, "world_clock", step_world_clock},
};
GIGA_TABLE_BY_ENUM(kFloorSteps, &FloorStepRow::step, FloorStep::Count);

} // namespace

std::uint32_t core_geometry_changed(Core& c, GeomWriter who, LayerId layer,
                                    const std::vector<std::uint32_t>& cells,
                                    std::uint32_t seed, GeomDebtMs* ms) {
    ActiveFloor& f = c.floor;
    const std::size_t wi = static_cast<std::size_t>(who);
    ++f.geomStats.calls[wi];
    f.geomStats.cells[wi] += cells.size();
    if (cells.empty() || layer == kInvalidLayer) return 0;
    const bool live = layer == f.layer;
    if (!live) ++f.geomStats.foreign[wi];
    const std::uint16_t debt = geom_debt(who);
    World& w = f.stack.layer(layer);
    const std::uint64_t tick = tick_of(c);
    auto t0 = ms != nullptr ? std::chrono::steady_clock::now()
                            : std::chrono::steady_clock::time_point{};
    const auto lap = [&](float GeomDebtMs::*slot) {
        if (ms == nullptr) return;
        ms->*slot += ms_since(t0);
        t0 = std::chrono::steady_clock::now();
    };
    if (live && (debt & kDebtEmitters) != 0 &&
        patch_emitter_field(w, f.lights.emitterField, cells.data(), cells.size())) {
        f.lights.baked =
            bake_material_lights(w, f.lights.emitterField, f.lights.emitterClusters);
        lamp_table_rebuild(f.lights, f.reg, layer, false,
                           f.nav.light_table_baked_tag(), f.nav.network(), tick);
        f.nav.set_light_table(f.lights.table.lamps.data(), f.lights.table.lamps.size(),
                              kLightVisCellSlots, f.lights.tableGen);
    }
    lap(&GeomDebtMs::light);
    if ((debt & kDebtDiffusion) != 0 && f.diffusion.layer == layer) {
        for (const std::uint32_t idx : cells) {
            const int x = static_cast<int>(idx % kMacroDim);
            const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
            const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
            diffusion_mark_cell(w.grid(), f.diffusion.scratch, x, y, z);
        }
    }
    lap(&GeomDebtMs::diffusion);
    if ((debt & kDebtRebake) != 0)
        f.nav.patch_carved_cells(w.grid(), cells.data(), cells.size(), tick);
    lap(&GeomDebtMs::rebake);
    std::uint32_t woken = 0;
    if (live && (debt & kDebtAnchors) != 0 &&
        anchor_validate_step(f.reg, w, layer, f.bus, cells, &f.particleBursts, seed,
                             &f.excretedCells,
                             c.streamer.antourage_at_layer(c.tower.registry, layer),
                             &f.antourageFalling) > 0)
        ++f.anchorsLost;
    if (live && (debt & kDebtBodies) != 0)
        woken = rigid_wake_dirty_cells(f.reg, layer, cells.data(), cells.size());
    lap(&GeomDebtMs::anchors);
    if (f.geomEcho) {
        f.geomEchoes.push_back(GeomEcho{
            who, live, layer, static_cast<std::uint32_t>(f.geomEchoCells.size()),
            static_cast<std::uint32_t>(cells.size())});
        f.geomEchoCells.insert(f.geomEchoCells.end(), cells.begin(), cells.end());
    }
    return woken;
}

void core_tick_rows(Core& core, FloorStep first, FloorStep last) {
    for (std::size_t i = static_cast<std::size_t>(first);
         i <= static_cast<std::size_t>(last); ++i)
        kFloorSteps[i].run(core);
}

} // namespace giga::game
