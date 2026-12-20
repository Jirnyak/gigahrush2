#include "game/core.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "core/calendar.h"
#include "core/rng.h"
#include "core/text.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/anomaly_modules.h"
#include "game/design_plan_table.h"
#include "game/body_pose.h"
#include "game/body_pose_step.h"
#include "game/container.h"
#include "game/door_crowd.h"
#include "game/effect.h"
#include "game/elevator.h"
#include "game/embody_player.h"
#include "game/equip.h"
#include "game/equip_light.h"
#include "game/floor_gen.h"
#include "game/impact.h"
#include "game/input_steer.h"
#include "game/interact_table.h"
#include "game/interactor.h"
#include "game/loot.h"
#include "game/needs_step.h"
#include "game/persona_table.h"
#include "game/population.h"
#include "game/room_supply.h"
#include "game/save.h"
#include "game/serve_step.h"
#include "game/settle.h"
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

void step_nav(Core& c) {
    ActiveFloor& f = c.floor;
    const std::uint64_t now = tick_of(c);
    bool fresh = f.nav.step(now);
    if (f.navWaitFresh) {
        f.navWaitFresh = false;
        if (c.streamer.prebuild_floor() == FloorRegistry::kNoFloor)
            while (!fresh && !f.nav.ready() && f.nav.baking()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                fresh = f.nav.step(now);
            }
    }
    if (!fresh) return;
    const LayerId l =
        f.reg.valid(f.player) ? f.reg.get<const Transform>(f.player).layer : f.layer;
    const std::uint32_t legs = wander_init(f.reg, l);
    const std::uint32_t brains = ai_init(f.reg, l);
    std::fprintf(stderr,
                 "[nav] bake zones %.0f ms | resident %.1f MiB | "
                 "%u residents given legs | %u AI brains attached "
                 "(async, off the main thread)\n",
                 static_cast<double>(f.nav.last_zones_ms()),
                 static_cast<double>(f.nav.resident_bytes()) / (1024.0 * 1024.0), legs,
                 brains);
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

void step_triggers(Core& c) {
    TriggerCtx tctx;
    tctx.bus = &c.floor.bus;
    tctx.chron = &c.tower.chron;
    tctx.view = &c.condView;
    tctx.floor = static_cast<std::int16_t>(c.floor.number);
    tctx.simTick = tick_of(c);
    c.floor.triggers.drain(tctx);
}

void step_bus_clear(Core& c) { c.floor.bus.clear(); }

void step_lamp_levels(Core& c) {
    lamp_levels_step(c.floor.reg, c.floor.layer, c.floor.lights.table);
}

bool anomaly_runs_here(const Fact& r, int floor, std::uint64_t now) {
    return r.what.verb < kVerbCount && kVerbDoor[r.what.verb] == VerbDoor::Anomaly &&
           r.floor == floor &&
           r.what.object.kind == ObjectKind::Anomaly && r.what.object.id < kAnomalyCount &&
           r.cell < kMacroCells && fact_running(r, now);
}

// поле слота мира переживает смену этажа в нём: чужие клетки стираются целиком
void anomaly_field_wipe(ActiveFloor& f, World& w) {
    AnomalyClaims& cl = f.anomalyClaims;
    Field<std::uint8_t>* field = w.cached_anomaly();
    if (f.anomalyLayer != f.layer || f.anomalyFloor != f.number) {
        if (field != nullptr) field->fill(0);
        f.anomalyLayer = f.layer;
        f.anomalyFloor = f.number;
    } else if (field != nullptr) {
        std::uint8_t* cells = field->data().data();
        for (std::uint32_t i = 0; i < cl.count; ++i) cells[cl.cells[i]] = 0;
    }
    cl.count = 0;
    cl.refused = 0;
}

void sort_unique(std::vector<std::uint32_t>& cells) {
    std::sort(cells.begin(), cells.end());
    cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
}

void anomaly_pay_debt(Core& c, std::uint32_t seed) {
    ActiveFloor& f = c.floor;
    AnomalyTally& t = f.tally.anomaly;
    if (!f.anomalyGeometry.empty()) {
        // твёрдое без опоры судит тот же суд, что после карва: иначе нарост висел бы в воздухе
        (void)detach_judge_cells(world_of(c), f.anomalyGeometry.data(),
                                 f.anomalyGeometry.size(), f.carveScratch, f.carveResult);
        f.anomalyGeometry.insert(f.anomalyGeometry.end(), f.carveResult.dirtyCells.begin(),
                                 f.carveResult.dirtyCells.end());
        sort_unique(f.anomalyGeometry);
        t.geometryCells = static_cast<std::uint32_t>(f.anomalyGeometry.size());
        (void)core_geometry_changed(c, GeomWriter::Anomaly, f.layer, f.anomalyGeometry, seed);
    }
    if (!f.anomalyMatter.empty()) {
        sort_unique(f.anomalyMatter);
        t.matterCells = static_cast<std::uint32_t>(f.anomalyMatter.size());
        (void)core_geometry_changed(c, GeomWriter::AnomalyMatter, f.layer, f.anomalyMatter,
                                    seed);
    }
}

void step_anomalies(Core& c) {
    ActiveFloor& f = c.floor;
    AnomalyTally& t = f.tally.anomaly;
    t = AnomalyTally{};
    World& w = world_of(c);
    anomaly_field_wipe(f, w);
    const Chronicle& ch = c.tower.chron;
    const std::uint64_t now = tick_of(c);
    AnomalyClaims& cl = f.anomalyClaims;
    AnomalyWrites wr;
    wr.world = &w;
    wr.geometry = &f.anomalyGeometry;
    wr.matter = &f.anomalyMatter;
    wr.atomsLeft = kAnomalyAtomBudget;
    AnomalySpawns sp;
    AnomalyLocks lk;
    f.anomalyGeometry.clear();
    f.anomalyMatter.clear();
    std::uint32_t seed = 0;
    for (std::uint32_t i = 0; i < ch.plan_live(); ++i) {
        const Fact& r = *ch.plan_nth(i);
        if (!anomaly_runs_here(r, f.number, now)) continue;
        if (t.running == 0) {
            cl.field = w.get_or_create_anomaly().data().data();
            cl.cells = f.anomalyCells.data();
        }
        AnomalyCall a;
        a.tick = now;
        a.elapsed = now - r.tick;
        a.left = r.duration == kFactForever ? ~std::uint64_t{0}
                                            : r.tick + r.duration - now;
        a.cell = r.cell;
        a.amount = r.what.amount;
        a.seed = hash3(hash_u32(static_cast<std::uint32_t>(r.tick ^ (r.tick >> 32))),
                       static_cast<std::uint32_t>(r.floor), r.cell);
        a.floor = f.number;
        a.row = static_cast<std::uint8_t>(r.what.object.id);
        a.world = &w;
        a.claims = &cl;
        a.writes = &wr;
        a.spawns = &sp;
        a.locks = &lk;
        anomaly_module(r.what.object.id)(a);
        seed = a.seed ^ static_cast<std::uint32_t>(now);
        t.rows |= std::uint32_t{1} << r.what.object.id;
        ++t.running;
    }
    t.claimed = cl.count;
    t.refused = cl.refused;
    t.atoms = wr.written;
    t.atomsRefused = wr.refused;
    if (sp.count != 0)
        t.spawned = c.streamer.embody_live(c.tower.registry, f.reg, w, f.number,
                                           sp.at, sp.count, now);
    t.spawnRefused = sp.refused;
    for (std::uint32_t i = 0; i < lk.count; ++i)
        (void)loot_lock(f.reg, c.tower.itemInstances, w, f.layer, f.number,
                        static_cast<InteractId>(kAnomalies[lk.row[i]].interact), lk.row[i],
                        lk.near[i], lk.reach[i], lk.seed[i]);
    anomaly_pay_debt(c, seed);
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

void step_input(Core& c) {
    Registry& reg = c.floor.reg;
    const Entity body = c.floor.player;
    const PlayerCommand& cmd = c.floor.seat.cmd;
    const std::uint64_t now = tick_of(c);
    apply_player_command(reg, body, cmd, kSimDt);
    const std::uint8_t hands = static_cast<std::uint8_t>(
        (has_button(cmd.buttons, Button::HandL) ? 1u : 0u) |
        (has_button(cmd.buttons, Button::HandR) ? 2u : 0u));
    if (hands != 0) hand_trigger(reg, body, now, hands);
    auto pults = reg.view<Controller>();
    for (auto e : pults) {
        Controller& ctl = pults.get<Controller>(e);
        const float sm = locked_now<MoveLock>(reg, e, now)
                             ? 0.0f
                             : body_quantity(reg, e, Quantity::Speed, now);
        const Climb* pace = reg.try_get<const Climb>(e);
        ctl.moveSpeed =
            gait_speed(ctl.run ? kRunSpeedMps : kWalkSpeedMps,
                       pace != nullptr ? pace->run : 1.0f) *
            sm * (pace != nullptr ? pace->pace : 1.0f);
    }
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
        c.floor.reg, c.tower.pool, w.grid(),
        c.floor.layer, seconds_of(c), kSimDt, c.floor.aiCfg, nullptr,
        &w, tick_of(c), &c.floor.nav.zones());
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
    ActiveFloor& f = c.floor;
    f.tally.doorsOpened = door_crowd_step(world_of(c), f.doors, f.reg, f.layer, tick_of(c),
                                          f.doorDirty, &f.noise);
    if (!f.doorDirty.empty()) {
        (void)core_geometry_changed(c, GeomWriter::Door, f.layer, f.doorDirty, 0xD00Du);
        f.nav.sync_sound_doors(world_of(c), f.doors);
        f.doorDirty.clear();
    }
    if (f.doorDirtyBuilt.empty()) return;
    (void)core_geometry_changed(c, GeomWriter::Door, f.doorDirtyBuiltLayer,
                                f.doorDirtyBuilt, 0xD00Du);
    if (f.doorDirtyBuiltLayer == f.layer && f.layer != kInvalidLayer)
        f.nav.sync_sound_doors(world_of(c), f.doors);
    f.doorDirtyBuilt.clear();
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

void step_hurl(Core& c) {
    Registry& reg = c.floor.reg;
    const Entity body = c.floor.player;
    const std::uint32_t buttons = c.floor.seat.cmd.buttons;
    bool wantL = false;
    bool wantR = false;
    if (reg.valid(body))
        if (const NpcRef* n = reg.try_get<const NpcRef>(body);
            n != nullptr && c.tower.pool.valid(n->id))
            if (const Equipped* eq = reg.try_get<const Equipped>(body)) {
                const Inventory& inv = c.tower.pool.inventory(n->id);
                wantL = has_button(buttons, Button::HandL) &&
                        hand_verb(equipped_hand(inv, *eq, false)) == HandVerb::Throw;
                wantR = has_button(buttons, Button::HandR) &&
                        hand_verb(equipped_hand(inv, *eq, true)) == HandVerb::Throw;
            }
    player_throw_step(reg, c.tower.pool, c.floor.layer, wantL, wantR,
                      has_button(buttons, Button::ThrowBag), tick_of(c),
                      &world_of(c).gravity());
}

void step_swing(Core& c) {
    World& w = world_of(c);
    const StainSink stain{&w, &c.floor.stainDirty};
    c.floor.tally.swings = SwingLog{};
    swing_step(c.floor.reg, c.tower.pool, &c.floor.bus, c.floor.layer, tick_of(c),
               &w.grid(), &c.floor.combatCarves, &c.floor.particleBursts,
               &w.gravity(), &c.floor.tally.boi, &stain, &c.floor.tally.swings,
               &c.floor.noise, &c.floor.excretedCells);
}

void step_drop_carried(Core& c) {
    Registry& reg = c.floor.reg;
    InputSeat& seat = c.floor.seat;
    const std::uint32_t pressed = seat.cmd.buttons & ~seat.prevButtons;
    seat.prevButtons = seat.cmd.buttons;
    const Entity body = c.floor.player;
    if (!reg.valid(body)) return;
    const Look* look = reg.try_get<const Look>(body);
    if (look == nullptr) return;
    for (int h = 0; h < 2; ++h) {
        if (!has_button(pressed, h == 0 ? Button::HandL : Button::HandR)) continue;
        if (!anchor_loaded(reg, body, body_hand_node(reg, body, h))) continue;
        drop_carried(reg, body, look->dir, kMotorSpeedMps, h);
    }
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

void step_loot_direct(Core& c) {
    if (const FloorRow* row = c.tower.floors.at(c.floor.number))
        loot_direct(c.floor.reg, c.tower.pool, c.floor.layer, *row);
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
    return out;
}

void step_deaths(Core& c) {
    ActiveFloor& f = c.floor;
    FloorTally& t = f.tally;
    t.inputDeath = input_death(c);
    {
        const NpcPool& pool = c.tower.pool;
        auto dying = f.reg.view<const Dead, const NpcRef, const Transform>();
        for (auto e : dying) {
            const NpcRef& nr = dying.get<const NpcRef>(e);
            if (!npc_ref_current(pool, nr) || !pool.alive(nr.id)) continue;
            const vec3 at = dying.get<const Transform>(e).pos;
            (void)c.tower.chron.file(
                tick_of(c), Deed{record_ref(npc_handle(nr.id, nr.gen)), 0, kVerbKill},
                kInvalidHandle, static_cast<std::int16_t>(f.number),
                room_at(f.rooms, cell_of_metres(at.x), cell_of_metres(at.y),
                        cell_of_metres(at.z)));
        }
    }
    {
        FloorColumn& col = c.tower.floors;
        auto dead = f.reg.view<const Dead, const MobRef, const Transform>();
        for (auto e : dead) {
            const ModuleId m =
                c.tower.registry.module_on_layer(dead.get<const Transform>(e).layer);
            if (m == kInvalidModule || m >= col.count) continue;
            FloorRow& row = col.rows[col.numbers[m] - kMinFloor];
            if (row.mobs != 0) --row.mobs;
        }
    }
    t.deaths += finalize_deaths(f.reg, f.stack, c.tower.pool, f.bus, tick_of(c));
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

// строки плана мира: раз в период мир бросает жребий строки на каждый её этаж
// соль потока населения: другое значение перебрасывает номера записей, облик и лист всех жителей
constexpr std::uint32_t kPopSeedSalt = 0x51ed270bu;

std::uint32_t design_plan_cast(Tower& t, const CondView& view, std::uint64_t shift) {
    std::uint32_t cast = 0;
    for (const DesignPlanRow& row : kDesignPlan) {
        if (row.planWhen == DesignWhen::At && calendar_shift(row.planTick) != shift) continue;
        for (const FloorClaimRow& fl : kFloorClaims) {
            if (row.planFloor != kDesignAllFloors && row.planFloor != fl.number) continue;
            const std::uint32_t h =
                hash3(hash2(t.passport.seed, row.planSeed),
                      static_cast<std::uint32_t>(fl.number),
                      static_cast<std::uint32_t>(shift));
            if (h % 1000u >= row.chanceE3) continue;
            CondCtx world;
            world.view = &view;
            world.floor = static_cast<std::int16_t>(fl.number);
            if (!cond_eval(world, row.planCond)) continue;
            Fact r;
            r.tick = row.planWhen == DesignWhen::At
                         ? row.planTick
                         : (shift << kShiftShift) + (hash_u32(h) & (kShiftTicks - 1));
            r.duration = row.durationTicks;
            r.floor = world.floor;
            r.what = row.planWhat;
            r.what.object.floor = r.floor;
            r.cell = hash2(h, 0x43454C4Cu) % static_cast<std::uint32_t>(kMacroCells);
            if (t.chron.plan(r)) ++cast;
        }
    }
    return cast;
}

void step_world_clock(Core& c) {
    Tower& t = c.tower;
    FloorTally& ft = c.floor.tally;
    const std::uint64_t prev = t.passport.tick++;
    const std::uint64_t now = t.passport.tick;
    ft.lotsCast = 0;
    if (prev == 0)
        ft.lotsCast = design_plan_cast(t, c.condView, 0) + design_plan_cast(t, c.condView, 1);
    else if (calendar_shift_border(prev, now))
        ft.lotsCast = design_plan_cast(t, c.condView, calendar_shift(now) + 1);
    ft.planBegun = t.chron.plan_step(now);
    if (!calendar_macro_border(prev, t.passport.tick)) return;
    t.stats = t.sim.step_world(t.pool, t.passport.tick, t.params, t.floors);
    macro_probe_print(t.pool, t.sim);
    (void)c.streamer.embody_arrivals(c.floor.stack, t.registry, c.floor.reg, t.pool,
                                     c.floor.rooms, c.floor.number, now);
}

void step_antourage_fall(Core& c) {
    if (!c.floor.antourageFalling.empty())
        antourage_detach_step(world_of(c), c.floor.antourageFalling, kSimDt);
}

void step_surface_debt(Core& c) {
    ActiveFloor& f = c.floor;
    if (!f.stainDirty.empty()) {
        (void)core_geometry_changed(c, GeomWriter::Stain, f.layer, f.stainDirty, 0u);
        f.stainDirty.clear();
    }
    if (!f.excretedCells.empty()) {
        std::sort(f.excretedCells.begin(), f.excretedCells.end());
        f.excretedCells.erase(
            std::unique(f.excretedCells.begin(), f.excretedCells.end()),
            f.excretedCells.end());
        (void)core_geometry_changed(c, GeomWriter::Excretion, f.layer, f.excretedCells, 0u);
        f.excretedCells.clear();
    }
}

struct FloorStepRow {
    const char* name;
    void (*run)(Core&);
};

constexpr FloorStepRow kFloorSteps[] = {
    {"nav", step_nav},
    {"deed_xp", step_deed_xp},
    {"witness", step_witness},
    {"supply", step_supply},
    {"triggers", step_triggers},
    {"bus_clear", step_bus_clear},
    {"lamp_levels", step_lamp_levels},
    {"anomalies", step_anomalies},
    {"noise", step_noise},
    {"sound_cue", step_sound_cue},
    {"equip_forget", step_equip_forget},
    {"big_judge", step_big_judge},
    {"big_judge_debt", step_big_judge_debt},
    {"input", step_input},
    {"perceive", step_perceive},
    {"ai", step_ai},
    {"ai_equip", step_ai_equip},
    {"controller", step_controller},
    {"input_steer", step_input_steer},
    {"ai_fight", step_ai_fight},
    {"patrol", step_patrol},
    {"serve", step_serve},
    {"place", step_place},
    {"wander", step_wander},
    {"guide", step_guide},
    {"look", step_look},
    {"door_crowd", step_door_crowd},
    {"prop_pins", step_prop_pins},
    {"physics", step_physics},
    {"gait", step_gait},
    {"pose_drive", step_pose_drive},
    {"body_carriers", step_body_carriers},
    {"rigid", step_rigid},
    {"attachment_reaper", step_attachment_reaper},
    {"impact_damage", step_impact_damage},
    {"material_damage", step_material_damage},
    {"ranged", step_ranged},
    {"hand_switch", step_hand_switch},
    {"hurl", step_hurl},
    {"swing", step_swing},
    {"drop_carried", step_drop_carried},
    {"mob_attack", step_mob_attack},
    {"projectile", step_projectile},
    {"charge", step_charge},
    {"combat_carve", step_combat_carve},
    {"encumbrance", step_encumbrance},
    {"needs", step_needs},
    {"loot_direct", step_loot_direct},
    {"drop_dead_hands", step_drop_dead_hands},
    {"deaths", step_deaths},
    {"body_parts", step_body_parts},
    {"anchors", step_anchors},
    {"equip_lamps", step_equip_lamps},
    {"antourage_fall", step_antourage_fall},
    {"surface_debt", step_surface_debt},
    {"world_clock", step_world_clock},
};

void floor_places_print(const Registry& reg, const FloorRooms& rooms, LayerId layer,
                        int floorNumber) {
    const InteractorCensus ic = interactor_census(reg, layer);
    std::uint32_t supplied = 0;
    const std::uint64_t sp = rooms_supply_print(rooms, supplied);
    std::fprintf(stderr,
                 "[место] этаж %d: интеракторов на пропах %u (деяние %u), "
                 "отпечаток %016llx; [запас] комнат с предложением %u, "
                 "отпечаток %016llx\n",
                 floorNumber, ic.hangs, ic.serve,
                 static_cast<unsigned long long>(ic.print), supplied,
                 static_cast<unsigned long long>(sp));

    std::uint32_t byRow[kInteractCount] = {};
    auto ia = reg.view<const Transform, const Interactable, const PropOf>();
    for (auto e : ia) {
        if (ia.get<const Transform>(e).layer != layer) continue;
        const InteractId row = ia.get<const Interactable>(e).row;
        if (interact_valid(row)) ++byRow[static_cast<std::size_t>(row)];
    }
    std::uint32_t crates = 0;
    for (auto e : reg.view<const Transform, const Container>())
        if (reg.get<const Transform>(e).layer == layer) ++crates;
    char line[1024];
    int at = std::snprintf(line, sizeof line, "[место] этаж %d по строкам:", floorNumber);
    for (std::size_t r = 0; r < kInteractCount; ++r) {
        if (byRow[r] > 0u && at > 0 && static_cast<std::size_t>(at) < sizeof line) {
            const int w = std::snprintf(
                line + at, sizeof line - static_cast<std::size_t>(at),
                " %s %u", kInteractIds[r], byRow[r]);
            if (w <= 0) break;
            if (static_cast<std::size_t>(w) >= sizeof line - static_cast<std::size_t>(at)) {
                at = static_cast<int>(sizeof line - 1u);
                break;
            }
            at += w;
        }
    }
    line[utf8_fit(line)] = '\0';
    std::fprintf(stderr, "%s; ящиков %u\n", line, crates);
}

bool floor_up_entities(Core& c, LayerId layer, int floor, const FloorRow& row) {
    ActiveFloor& f = c.floor;
    World& w = f.stack.layer(layer);
    FloorEntityState ents;
    const bool restored = c.streamer.take_things(c.tower.registry, floor, ents);
    clear_layer_props(f.reg, layer);
    if (restored) {
        floor_things_raise(f.reg, w, layer, floor, ents, f.rooms, f.bus);
        if (const NpcRef* seat = f.reg.try_get<const NpcRef>(f.player))
            for (const ResidentBodyRecord& rec : ents.residents)
                if (rec.who == npc_handle(seat->id, seat->gen))
                    (void)place_body_at(f.reg, w, f.player, rec.pos);
    } else {
        (void)floor_place_content(FloorPlaceCtx{f.reg, w, f.rooms, row.kind, layer, floor,
                                                row.seed, tick_of(c)});
    }
    const PinTally pins = prop_pins_sync(f.reg, f.stack);
    const BodiesPlaced bodies = place_bodies_safely(f.reg, w, layer);
    std::fprintf(
        stderr,
        "[твердь] этаж %d: пропы на якоре +%u, закреплено %u, атомов %llu | "
        "тел в тверди %u: вышло в габарите %u, переставлено в клетку %u\n",
        floor, pins.added, pins.props, static_cast<unsigned long long>(pins.atoms),
        bodies.inSolid, bodies.slid, bodies.placed);
    const auto t0 = std::chrono::steady_clock::now();
    FloorLights& lt = f.lights;
    rebuild_emitter_field(w, lt.emitterField);
    lt.emitterClusters = {};
    lt.baked = bake_material_lights(w, lt.emitterField, lt.emitterClusters);
    if (!lt.baked.empty())
        std::fprintf(stderr, "[light-bake] floor %d: %zu emitter clusters\n", floor,
                     lt.baked.size());
    lamp_table_rebuild(lt, f.reg, layer, true, 0u);
    const LightCensus lc = light_census(f.reg, layer);
    std::fprintf(stderr,
                 "[свет] этаж %d: навесов света %u (с мерцанием сети %u), светятся слотом %u (до %u), отпечаток %016llx\n",
                 floor, lc.lights, lc.mains, lc.glowing, lc.maxSlot,
                 static_cast<unsigned long long>(lc.print));
    std::fprintf(stderr,
                 "[entry] light rebuild %.0f ms (emitter field + material "
                 "bake + static table)\n",
                 static_cast<double>(ms_since(t0)));
    return restored;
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
                           f.nav.light_table_baked_tag());
        f.nav.set_light_table(f.lights.table.lamps.data(), f.lights.table.lamps.size(),
                              kLightVisCellSlots, f.lights.tableGen);
    }
    lap(&GeomDebtMs::light);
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

static_assert(sizeof(PersonaRow::personaAttr) == kAttrCount &&
              sizeof(PersonaRow::personaPerks) == sizeof(PerkMask::bits));

std::uint32_t world_birth(Core& c, std::uint32_t worldSeed) {
    Tower& t = c.tower;
    c.floor.stack = LevelStack{};
    c.streamer = FloorStreamer{};
    t.deltas.clear();
    c.streamer.init(c.floor.stack, t.floors, t.deltas, 0);
    t.passport = WorldPassport{};
    t.passport.seed = worldSeed;
    t.chron.init();
    t.factionRel = kBaseFactionMatrix;
    t.itemInstances.rows.clear();
    t.desires.rows.clear();
    craft_init(t.crafting);
    t.fastTravel = FastTravelState{};
    t.pool.init();
    t.pool.set_recycling(true);
    t.sim.init();
    t.params.seed = world_macro_seed(worldSeed);
    t.stats = MacroStats{};
    t.registry = FloorRegistry{};
    t.floors = FloorColumn{};
    std::fprintf(stderr, "[world] сид мира %u\n", worldSeed);

    FloorColumn& col = t.floors;
    for (int n = kMinFloor; n <= kMaxFloor; ++n) {
        const FloorClaimRow* claim = floor_claim(n);
        if (claim == nullptr) continue;
        FloorRow& row = col.rows[n - kMinFloor];
        row.kind = claim->kind;
        row.seed = world_floor_seed(worldSeed, n);
        row.mobs = claim->mobs;
        row.tier = claim->tier;
        row.value = claim->value;
        t.registry.assign(n, static_cast<ModuleId>(col.count));
        col.numbers[col.count++] = static_cast<std::int16_t>(n);
    }

    const NpcId before = t.pool.count();
    for (std::uint32_t k = 0; k < kPersonaCount; ++k) {
        const PersonaRow& p = kPersonaTable[k];
        const NpcId id = t.pool.spawn();
        if (id != k) std::abort();
        RecordBirth b;
        b.floor = p.personaFloor;
        b.age = p.personaAge;
        b.sex = p.personaSex;
        b.heightMm = height_for_age(p.personaAge, hash_u32(id));
        b.look = id;
        b.faction = p.personaFaction;
        b.brain = p.personaBrain;
        b.name = p.personaName;
        b.surname = p.personaSurname;
        b.sheet.level = p.personaLevel;
        for (std::size_t a = 0; a < kAttrCount; ++a) b.sheet.attr[a] = p.personaAttr[a];
        for (std::size_t w = 0; w < kPerkWords; ++w) b.gifts.bits[w] = p.personaPerks[w];
        for (PerkId q = 0; q < kPerkCount; ++q)
            if (perk_buyable(q) && perk_in(b.gifts, q)) take_perk(b.sheet, q, b.gifts);
        b.sheet.psi = max_psi(b.sheet);
        for (std::size_t s = 0; s < p.personaBagCount; ++s)
            inventory_give(b.bag, item_of_row(p.personaBag[s].row), p.personaBag[s].count);
        b.account = p.personaAccount;
        birth_record(t.pool, id, b);
        const RpgStats& sheet = t.pool.rpg(id);
        std::uint32_t perks = 0;
        for (const std::uint32_t w : sheet.perks)
            perks += static_cast<std::uint32_t>(std::popcount(w));
        std::uint32_t cells = 0;
        for (const ItemSlot& s : t.pool.inventory(id).slots) cells += s.item != kInvalidItem;
        std::fprintf(stderr,
                     "[pop] анкета %s → запись %u, этаж %d, уровень %u, перков %u, ячеек сумки %u, "
                     "счёт %d\n",
                     kPersonaIds[k], id, static_cast<int>(p.personaFloor),
                     static_cast<unsigned>(sheet.level), perks, cells, t.pool.account(id));
    }
    // по возрастанию номера этажа: от порядка посева зависят номера записей
    for (std::uint32_t i = 0; i < col.count; ++i) {
        const int n = col.numbers[i];
        FloorRow& row = col.rows[n - kMinFloor];
        const NpcId mid = seed_floor(t.pool, *floor_claim(n), row.seed ^ kPopSeedSalt);
        row.candidate = mid == kInvalidNpc ? kInvalidHandle : t.pool.handle(mid);
    }
    const std::uint32_t seeded = static_cast<std::uint32_t>(t.pool.count() - before);
    std::fprintf(stderr,
                 "[pop] seeded %u cold records across %u registered floors\n",
                 seeded, col.count);
    return seeded;
}

FloorUp core_floor_up(Core& c, int floor, NpcId seat) {
    ActiveFloor& f = c.floor;
    Tower& t = c.tower;
    NpcId playerId = seat;
    const LoadResult start = c.streamer.ensure_loaded(f.stack, t.registry, f.reg, t.pool,
                                                      floor, playerId, tick_of(c));
    f.player = start.player;
    if (seat != kInvalidNpc && start.layer != kInvalidLayer) {
        f.player = embody_as_player(f.reg, t.pool, seat, start.layer);
        if (!t.pool.bag_filled(seat)) loot_request(f.reg, f.player, seat);
        c.streamer.add_body(t.registry, floor, f.player);
    }
    f.number = floor;
    FloorUp up;
    up.player = f.player;
    const FloorRow* row = t.floors.at(floor);
    if (f.player == entt::null || row == nullptr) return up;
    const LayerId layer = f.reg.get<const Transform>(f.player).layer;
    World& w = f.stack.layer(layer);
    pult_from_look(f.reg, f.player, steer_frame_of(&w.gravity()));
    (void)c.streamer.take_zones(t.registry, floor, f.rooms);
    rooms_bake_anchors(f.rooms, w);
    up.restored = floor_up_entities(c, layer, floor, *row);
    rooms_supply_rebuild(f.rooms, f.reg, layer);
    floor_places_print(f.reg, f.rooms, layer, floor);
    floor_declare_doors(f.doors, floor, row->kind, row->seed);
    if (!up.restored) {
        f.doorDirtyBuiltLayer = layer;
        floor_dress_lift_portals(f.reg, w, f.doors, floor, row->kind, row->seed, layer,
                                 f.doorDirtyBuilt);
    }
    f.nav.set_light_table(f.lights.table.lamps.data(), f.lights.table.lamps.size(),
                          kLightVisCellSlots, f.lights.tableGen);
    f.nav.start_fresh(w.grid(), row->kind, floor, &f.rooms, w.gravity().regime, false,
                      &f.doors);
    f.navWaitFresh = true;
    f.nav.sync_sound_doors(w, f.doors);
    std::fprintf(stderr, "[nav] bake begins: nav holds %.1f MiB\n",
                 static_cast<double>(f.nav.resident_bytes()) / (1024.0 * 1024.0));
    (void)ai_init(f.reg, layer);
    f.layer = layer;
    return up;
}

void core_floor_fold(Core& c, bool leaving) {
    ActiveFloor& f = c.floor;
    c.streamer.fold(f.stack, c.tower.registry, f.reg, f.rooms, f.number, leaving);
}

void core_tick(Core& core) {
    for (const FloorStepRow& row : kFloorSteps) row.run(core);
}

} // namespace giga::game
