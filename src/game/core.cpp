#include "game/core.h"

#include <chrono>

#include "core/calendar.h"
#include "core/table_guard.h"
#include "core/tick.h"
#include "game/body_pose.h"
#include "game/body_pose_step.h"
#include "game/door_crowd.h"
#include "game/equip_light.h"
#include "game/impact.h"
#include "game/input_steer.h"
#include "game/loot.h"
#include "game/needs_step.h"
#include "game/serve_step.h"
#include "game/sound_cue.h"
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

void step_equip_lamps(Core& c) {
    equip_lamps_step(c.floor.reg, c.tower.pool, c.floor.layer,
                     steer_frame_of(&world_of(c).gravity()), c.floor.lights.table.hands);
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
    {FloorStep::Noise, "noise", step_noise},
    {FloorStep::SoundCue, "sound_cue", step_sound_cue},
    {FloorStep::EquipForget, "equip_forget", step_equip_forget},
    {FloorStep::BigJudge, "big_judge", step_big_judge},
    {FloorStep::BigJudgeDebt, "big_judge_debt", step_big_judge_debt},
    {FloorStep::NetworkLeak, "network_leak", step_network_leak},
    {FloorStep::Panic, "panic", step_panic},
    {FloorStep::Diffusion, "diffusion", step_diffusion},
    {FloorStep::EquipLamps, "equip_lamps", step_equip_lamps},
    {FloorStep::Perceive, "perceive", step_perceive},
    {FloorStep::Ai, "ai", step_ai},
    {FloorStep::AiEquip, "ai_equip", step_ai_equip},
    {FloorStep::Controller, "controller", step_controller},
    {FloorStep::InputSteer, "input_steer", step_input_steer},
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
    {FloorStep::Encumbrance, "encumbrance", step_encumbrance},
    {FloorStep::Needs, "needs", step_needs},
    {FloorStep::LootDeadMobs, "loot_dead_mobs", step_loot_dead_mobs},
    {FloorStep::DropDeadHands, "drop_dead_hands", step_drop_dead_hands},
    {FloorStep::WorldClock, "world_clock", step_world_clock},
};
GIGA_TABLE_BY_ENUM(kFloorSteps, &FloorStepRow::step, FloorStep::Count);

float ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() -
                                                    t0)
        .count();
}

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
