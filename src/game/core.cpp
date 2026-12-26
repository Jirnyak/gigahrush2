#include "game/core.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "core/calendar.h"
#include "core/rng.h"
#include "core/row_pass.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/anomaly_modules.h"
#include "game/body_kind.h"
#include "game/design_plan_table.h"
#include "game/body_pose.h"
#include "game/body_pose_step.h"
#include "game/body_sheet.h"
#include "game/hit_layer.h"
#include "game/brain.h"
#include "game/brain_modules.h"
#include "game/condition.h"
#include "game/container.h"
#include "game/deal.h"
#include "game/debt.h"
#include "game/deed.h"
#include "game/effect.h"
#include "game/elevator.h"
#include "game/embody.h"
#include "game/embody_player.h"
#include "game/encumbrance.h"
#include "game/equip.h"
#include "game/equip_light.h"
#include "game/floor_gen.h"
#include "game/focus.h"
#include "game/impact.h"
#include "game/interact_table.h"
#include "game/item_need.h"
#include "game/look_step.h"
#include "game/loot.h"
#include "game/needs_step.h"
#include "game/noise.h"
#include "game/perceive.h"
#include "game/persona_table.h"
#include "game/population.h"
#include "game/prop_system.h"
#include "game/room_supply.h"
#include "game/save.h"
#include "game/serve_step.h"
#include "game/sound_cue.h"
#include "game/wear.h"
#include "game/witness.h"
#include "game/xp.h"
#include "sim/anchor.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "world/gravity.h"
#include "world/surface.h"

namespace giga::game {
namespace {

World& world_of(Core& c) { return c.floor.stack.layer(c.floor.layer); }

static_assert(EventBus::kDeedWindowCap == kNpcPoolSize && EventBus::kDeedWindowCap == kMaxSolidRows,
              "записи жителей, объекты этажа и факты окна — один предел");

std::uint64_t tick_of(const Core& c) { return c.tower.passport.tick; }

double seconds_of(const Core& c) {
    return static_cast<double>(tick_of(c)) * static_cast<double>(kSimDt);
}

void step_nav(Core& c) {
    ActiveFloor& f = c.floor;
    const std::uint64_t now = tick_of(c);
    bool fresh = f.nav.step(now);
    const bool waitFresh = f.navWaitFresh && !f.nav.ready() &&
                           c.streamer.prebuild_floor() == FloorRegistry::kNoFloor;
    f.navWaitFresh = false;
    if (!fresh && (waitFresh || c.navLockstep)) fresh = f.nav.settle(now);
    if (!fresh) return;
    std::fprintf(stderr,
                 "[nav] bake zones %.0f ms | resident %.1f MiB (async, off the main thread)\n",
                 static_cast<double>(f.nav.last_zones_ms()),
                 static_cast<double>(f.nav.resident_bytes()) / (1024.0 * 1024.0));
}

float ms_since(std::chrono::steady_clock::time_point t0);
bool floor_up_entities(Core& c, LayerId layer, int floor);
void floor_up_doors_nav(Core& c, LayerId layer, int floor, bool restored, bool lightAsync);

NpcId input_record(const ActiveFloor& f) {
    const NpcRef* ref = f.reg.valid(f.player) ? f.reg.try_get<const NpcRef>(f.player) : nullptr;
    return ref != nullptr ? ref->id : kInvalidNpc;
}

std::uint32_t lift_group(const ActiveFloor& f, int hub) {
    return hub < 0 || hub >= kFastHubsPerFloor ? kNoPortal : f.doors.lift[hub];
}

// Створка рождается стоящей: включённая — убрана. Держит лифт только тело в проёме: выбитая
// створка не встанет никогда, и лифт ждал бы её вечно
bool lift_shut(Core& c, int hub, std::vector<std::uint32_t>& dirty) {
    ActiveFloor& f = c.floor;
    return group_switch(world_of(c), f.doors, lift_group(f, hub), false, f.reg, f.layer, dirty) !=
           DeedRefusal::Body;
}

void lift_open(Core& c, int hub) {
    ActiveFloor& f = c.floor;
    (void)group_switch(world_of(c), f.doors, lift_group(f, hub), true, f.reg, f.layer, f.doorDirty);
}

// пока лифт ждёт, ездок может выйти: без этой пробы заявка увезла бы его с любого места этажа
bool lift_rider_in(const ActiveFloor& f, int hub) {
    const Transform* tr = f.reg.valid(f.player) ? f.reg.try_get<const Transform>(f.player) : nullptr;
    return tr != nullptr &&
           fast_hub_at(cell_of_metres(tr->pos.x), cell_of_metres(tr->pos.y)) == hub;
}

// порядок — ловушка: этаж отправления сворачивается после ухода груза кабины и до подъёма вещей назначения,
// назначение готовится до прибытия груза
void lift_swap(Core& c) {
    ActiveFloor& f = c.floor;
    Tower& t = c.tower;
    LiftState& l = f.lift;
    const auto t0 = std::chrono::steady_clock::now();
    const int fromFloor = f.number;
    const LayerId fromLayer = f.layer;
    const int dst = l.dstFloor;
    const int hub = l.hub;
    const LayerId dstLayer = l.swapLayer;
    if (dstLayer == fromLayer ||
        !c.streamer.cabin_depart(f.stack, t.registry, f.reg, t.pool, f.player, fromFloor, dst,
                                 hub, tick_of(c), l.cargo, &f.noise)) {
        c.streamer.keep_only(f.stack, t.registry, f.reg, t.pool, fromFloor);
        lift_open(c, hub);
        std::fprintf(stderr,
                     "[lift] отказ поездки %d -> %d: ездок не уехал, этаж назначения "
                     "выгружен\n",
                     fromFloor, dst);
        l.phase = LiftPhase::Idle;
        return;
    }
    core_floor_fold(c, true);
    f.nav.forget_live_graph();
    l.restored = floor_up_entities(c, dstLayer, dst);
    const RideResult ride =
        c.streamer.cabin_arrive(f.stack, t.registry, f.reg, t.pool, l.cargo, dst, hub, &f.noise);
    c.streamer.keep_only(f.stack, t.registry, f.reg, t.pool, dst);
    std::fprintf(stderr,
                 "[lift] кабина %d -> %d (хаб %d): груз %zu (тел %u, прочего %u); "
                 "этаж %d записан со своего слоя %u\n",
                 fromFloor, dst, hub, l.cargo.e.size(), ride.movedBodies, ride.movedOther,
                 fromFloor, static_cast<unsigned>(fromLayer));
    f.doorDirty.clear();
    f.player = ride.player;
    f.number = ride.floor;
    t.fastTravel.unlock(f.number);
    noise_clear(f.noise);
    f.layer = f.reg.get<const Transform>(f.player).layer;
    l.swapLayer = f.layer;
    std::fprintf(stderr, "[lift] swap: refresh+cabin %.0f ms (moved %u)\n",
                 static_cast<double>(ms_since(t0)), ride.movedTotal);
    l.phase = LiftPhase::DoorsNav;
}

void step_lift(Core& c) {
    ActiveFloor& f = c.floor;
    Tower& t = c.tower;
    LiftState& l = f.lift;
    const std::uint64_t now = tick_of(c);
    if (!l.shut) l.shut = lift_shut(c, l.hub, f.doorDirty);
    if (l.phase == LiftPhase::Idle && l.wantFloor != FloorRegistry::kNoFloor) {
        const int dst = l.wantFloor;
        const int hub = l.wantHub;
        const bool leaves = dst != f.number && lift_rider_in(f, hub);
        if (leaves && !lift_shut(c, hub, f.doorDirty)) {
            // надпись отказа живёт на экране 2 с: факт раз в секунду держит её, пока лифт ждёт
            if (now - l.saidAt >= static_cast<std::uint64_t>(kSimHz)) {
                l.saidAt = now;
                c.streamer.body_arrives(f.reg, f.player, dst, now, DeedRefusal::Body);
            }
            return;
        }
        l.wantFloor = FloorRegistry::kNoFloor;
        l.wantHub = -1;
        std::function<void()> job;
        if (!leaves || !c.streamer.prebuild_begin(f.stack, t.registry, dst, job)) {
            if (leaves) lift_open(c, hub);
            std::fprintf(stderr, "[lift] отказ поездки %d -> %d: %s\n", f.number, dst,
                         leaves ? "этаж назначения не строится" : "ездок не в кабине или уже там");
        } else {
            f.nav.start_prebuild(std::move(job));
            l.phase = LiftPhase::Prebuilding;
            l.fromFloor = f.number;
            l.dstFloor = dst;
            l.hub = hub;
            l.t0 = now;
        }
    } else if (l.phase == LiftPhase::Prebuilding && f.nav.take_prebuilt()) {
        NpcId rider = input_record(f);
        c.streamer.prebuild_finish(f.stack, t.registry, f.reg, t.pool, rider, now);
        l.swapLayer = t.registry.layer_at(l.dstFloor);
        if (l.swapLayer == kInvalidLayer) {
            c.streamer.prebuild_cancel();
            l.phase = LiftPhase::Idle;
        } else {
            l.phase = LiftPhase::Seam;
            l.seamSynced = !l.handoff;
        }
    } else if (l.phase == LiftPhase::Seam && l.seamSynced) {
        lift_swap(c);
    } else if (l.phase == LiftPhase::DoorsNav) {
        const auto t0 = std::chrono::steady_clock::now();
        World& w = world_of(c);
        floor_up_doors_nav(c, f.layer, f.number, l.restored, true);
        l.arrivalDirt.clear();
        l.shut = lift_shut(c, l.hub, l.arrivalDirt);
        core_geometry_changed(c, GeomWriter::Door, f.layer, l.arrivalDirt, 0xD00Du);
        (void)place_bodies_safely(f.reg, w, f.layer);
        std::fprintf(stderr, "[lift] swap: doors+nav %.0f ms\n",
                     static_cast<double>(ms_since(t0)));
        l.phase = LiftPhase::Upload;
        l.uploaded = !l.handoff;
    } else if (l.phase == LiftPhase::Upload && l.uploaded) {
        l.phase = LiftPhase::WaitFresh;
    } else if (l.phase == LiftPhase::WaitFresh && f.nav.ready() && !l.shellHold &&
               now - l.t0 >= elevator_ride_ticks(l.fromFloor, l.dstFloor)) {
        l.phase = LiftPhase::Idle;
        l.shut = true;
        lift_open(c, l.hub);
        std::fprintf(stderr, "[lift] ride to %d: %llu ticks cabin-to-doors (baked+woken)\n",
                     f.number, static_cast<unsigned long long>(now - l.t0));
    }
}

void step_deed_xp(Core& c) {
    deed_xp_step(c.floor.reg, c.tower.pool, c.floor.bus, c.floor.player);
}

PerceiveWorld perceive_world(Core& c) {
    World& w = world_of(c);
    return PerceiveWorld{&w.grid(), &c.floor.nav.sound_field(),
                         w.subfields().find<CellType>(kSubMaterialName), &c.floor.nav.light_vis(),
                         &c.floor.lights.table};
}

void step_debts(Core& c) {
    debt_step(c.floor.reg, c.tower.pool, c.floor.bus, c.floor.pairs, perceive_world(c), tick_of(c));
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
           is_row(r.what.object, RowTable::Anomalies) && r.what.object.id < kAnomalyCount &&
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
}

void sort_unique(std::vector<std::uint32_t>& cells) {
    std::sort(cells.begin(), cells.end());
    cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
}

void anomaly_pay_debt(Core& c, std::uint32_t seed) {
    ActiveFloor& f = c.floor;
    if (!f.anomalyGeometry.empty()) {
        // твёрдое без опоры судит тот же суд, что после карва: иначе нарост висел бы в воздухе
        (void)detach_judge_cells(world_of(c), f.anomalyGeometry.data(),
                                 f.anomalyGeometry.size(), f.carveScratch, f.carveResult);
        f.anomalyGeometry.insert(f.anomalyGeometry.end(), f.carveResult.dirtyCells.begin(),
                                 f.carveResult.dirtyCells.end());
        sort_unique(f.anomalyGeometry);
        (void)core_geometry_changed(c, GeomWriter::Anomaly, f.layer, f.anomalyGeometry, seed);
    }
    if (!f.anomalyMatter.empty()) {
        sort_unique(f.anomalyMatter);
        (void)core_geometry_changed(c, GeomWriter::AnomalyMatter, f.layer, f.anomalyMatter,
                                    seed);
    }
}

void step_anomalies(Core& c) {
    ActiveFloor& f = c.floor;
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
    std::uint32_t running = 0;
    for (std::uint32_t i = 0; i < ch.plan_live(); ++i) {
        const Fact& r = *ch.plan_nth(i);
        if (!anomaly_runs_here(r, f.number, now)) continue;
        if (running == 0) {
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
        ++running;
    }
    if (sp.count != 0)
        (void)c.streamer.embody_live(c.tower.registry, f.reg, w, f.number,
                                     sp.at, sp.count, now);
    for (std::uint32_t i = 0; i < lk.count; ++i)
        loot_lock(f.reg, c.tower.itemInstances, w, f.layer, f.number,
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

void step_perceive(Core& c) {
    World& w = world_of(c);
    perceive_step(
        c.floor.reg, w.grid(), c.floor.noise, c.floor.bus, c.floor.pairs, c.tower.pool,
        foe_masks(c.tower.factionRel), c.floor.place, c.floor.perceiveScratch,
        c.floor.witnessed.data(), c.floor.layer,
        tick_of(c),
        &c.floor.nav.sound_field(),
        w.subfields().find<CellType>(kSubMaterialName), &c.floor.nav.light_vis(),
        &c.floor.lights.table);
}

// раз в 128 тиков, около секунды: навес, сорванный между пересборками, читатель сверяет сам
void step_objects(Core& c) {
    ActiveFloor& f = c.floor;
    if (f.objectsLayer == f.layer && (tick_of(c) & 127u) != 0u) return;
    f.objectsLayer = f.layer;
    place_clear(f.objects);
    for (auto [e, ia, tr] :
         f.reg.view<const Interactable, const Transform, const StaticPropTag>().each())
        if (tr.layer == f.layer && interact_valid(ia.row))
            place_put(f.objects, static_cast<std::size_t>(ia.row), PlaceSpot{e, tr.pos});
}

void claim_said(ActiveFloor& f, Entity e, Claim& claim, std::uint64_t tick) {
    if (claim.say.verb >= kVerbCount) return;
    const Deed said = say_deed(claim.say);
    claim.say = Deed{};
    if (f.reg.any_of<Dead, Corpse>(e)) return;
    const vec3 at = body_sight(f.reg, e).pos;
    deed_publish(f.bus, said, e, at, tick);
    NoiseProfile voice = sound_noise(kVerbSound[kVerbSay]);
    voice.levelDb = deed_level_db(f.reg, e, kVerbSay, tick);
    if (voice.levelDb > 0.0f)
        (void)noise_publish(f.noise, f.layer, at, voice,
                            noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(e))));
}

DeedRefusal go_run(Core& c, Entity e, const vec3& pos, const Deed& act) {
    ActiveFloor& f = c.floor;
    Registry& reg = f.reg;
    World& w = world_of(c);
    const std::uint64_t now = tick_of(c);
    const MobDef* row = kind_row(reg, e);
    if (row == nullptr) return DeedRefusal::NoRow;
    const float speed = static_cast<float>(row->speedMmps) * 0.001f;
    const ZoneNav& zones = f.nav.zones();
    const GravityFrame gf = steer_frame_of(&w.gravity());
    const SteerGround ground = steer_ground_of(&w.grid(), &w.gravity());
    // замысел-вектор, который мозг заявил в этот же тик, сильнее сказанной фразы: свой ход рвёт её
    if (const Steer* own = reg.try_get<const Steer>(e);
        own != nullptr && steer_claim_live(*own, now) && own->target.kind == TargetKind::Thrust)
        return DeedRefusal::Busy;
    if (act.object.kind == ObjectKind::None) {
        steer_claim(reg, e, now, SteerRank::Walk, target_hold());
        return DeedRefusal::None;
    }
    if (act.object.kind == ObjectKind::Zone) {
        const RoomId zone = static_cast<RoomId>(act.object.id);
        const RoomId here = steer_zone_at(zones, pos);
        if (!zones.built() || zone == kNoRoom || zone > zones.dist.zones || here == kNoRoom)
            return DeedRefusal::Dead;
        if (here == zone) {
            steer_claim(reg, e, now, SteerRank::Walk, target_hold());
            deed_publish(f.bus, act, e, pos, now);
            return DeedRefusal::None;
        }
        const SteerFail fail =
            steer_to_zone(zones, gf, ground, pos, steer_body_half(reg, e), cell_of_metres(pos.x),
                          cell_of_metres(pos.y), cell_of_metres(pos.z), here, zone,
                          steer_climbs(reg, e), reg.try_get<const Motor>(e))
                .fail;
        if (fail == SteerFail::NoRoute) return DeedRefusal::Far;
        steer_claim(reg, e, now, SteerRank::Walk, target_zone(zone, speed));
        return DeedRefusal::None;
    }
    if (act.object.kind != ObjectKind::Body && act.object.kind != ObjectKind::Interactor)
        return DeedRefusal::NoRow;
    const Entity at = static_cast<Entity>(act.object.id);
    const Transform* tr = reg.valid(at) ? reg.try_get<const Transform>(at) : nullptr;
    if (tr == nullptr || tr->layer != f.layer) return DeedRefusal::Dead;
    const vec3 to = wrap_delta3(pos, tr->pos, kWorldExtent);
    if (act.amount == 0) {
        const vec3 flat = steer_tangent(gf, -to.x, -to.y, -to.z);
        const float len = length(flat);
        if (!(len > 1e-4f)) return DeedRefusal::Far;
        steer_claim(reg, e, now, SteerRank::Walk, target_dir(flat * (1.0f / len), speed));
        return DeedRefusal::None;
    }
    Target t = target_hold();
    if (!steer_pursue(reg, e, &zones, gf, ground, pos, to, to, speed, SteerRank::Walk, t))
        return DeedRefusal::Far;
    steer_claim(reg, e, now, SteerRank::Walk, t);
    return DeedRefusal::None;
}

// pos — копия, а не ссылка: сделка рождает и сносит вещи, пул Transform под ссылкой переезжает
DeedRefusal deed_run(Core& c, Entity e, NpcId id, const vec3 pos, const Deed& act) {
    // до суда досягаемости: к вещи идут как раз потому, что до неё не достать
    if (kVerbDoor[act.verb] == VerbDoor::Motor) return go_run(c, e, pos, act);
    ActiveFloor& f = c.floor;
    NpcPool& pool = c.tower.pool;
    World& w = world_of(c);
    const std::uint64_t now = tick_of(c);
    const std::uint32_t token =
        noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(e)));
    Entity at = entt::null;
    if (act.object.kind == ObjectKind::Interactor) {
        at = static_cast<Entity>(act.object.id);
        if (!interactor_in_reach(f.reg, w, f.layer, at, body_sight(f.reg, e).pos,
                                 body_reach(f.reg, e)))
            return DeedRefusal::Far;
        if (!cond_eval({.view = &c.condView, .self = {e}, .item = need_item_of(f.reg, at)},
                       container_lock(f.reg, at)))
            return DeedRefusal::Locked;
    }
    switch (kVerbDoor[act.verb]) {
        case VerbDoor::Serve:
            // суд нужды читает запись жителя: телу без записи её глаголы не даны
            if (id == kInvalidNpc) return DeedRefusal::NoRow;
            return serve_start(ServeCtx{f.reg, pool, &f.bus, now}, e, id, act);
        case VerbDoor::Fill: return fill(f.reg, pool, e, id, act, now);
        case VerbDoor::Deal:
            return deal(DealCtx{f.reg, pool, f.bus, &f.noise, f.layer, now}, e, act);
        case VerbDoor::Wear: {
            Deed done = act;
            if (act.object.kind == ObjectKind::Bag && act.object.id < kInvSlots && pool.valid(id))
                done.object = item_ref(pool.inventory(id).slots[act.object.id].item);
            const DeedRefusal no = wear(f.reg, pool, e, id, act);
            if (no == DeedRefusal::None) deed_publish(f.bus, done, e, pos, now);
            return no;
        }
        case VerbDoor::Switch: {
            const DeedRefusal no = switch_use(w, f.reg, f.doors, f.layer, at, act.amount != 0,
                                              f.doorDirty, &f.noise, token);
            if (no == DeedRefusal::None)
                deed_publish(f.bus, act, e, f.reg.get<const Transform>(at).pos, now);
            return no;
        }
        case VerbDoor::None:
        case VerbDoor::Anomaly:
        case VerbDoor::Session:
        case VerbDoor::Motor:
        case VerbDoor::Perk: return DeedRefusal::NoRow;
    }
    return DeedRefusal::NoRow;
}

void claim_acted(Core& c, Entity e, NpcId id, Claim& claim) {
    if (claim.act.verb >= kVerbCount) return;
    const Deed act = claim.act;
    claim.act = Deed{};
    ActiveFloor& f = c.floor;
    const vec3 pos = f.reg.get<const Transform>(e).pos;
    const DeedRefusal no = deed_run(c, e, id, pos, act);
    if (no != DeedRefusal::None) deed_publish(f.bus, act, e, pos, tick_of(c), 0u, 0u, no);
}

void step_brains(Core& c) {
    ActiveFloor& f = c.floor;
    Registry& reg = f.reg;
    NpcPool& pool = c.tower.pool;
    World& w = world_of(c);
    // рождение пула внутри обхода вида дангл'ит живой вид: пулы, что пишут модули, греются до него
    (void)reg.storage<Acting>();
    (void)reg.storage<Dead>();
    (void)reg.storage<EffectSlots>();
    (void)reg.storage<HandTrigger>();
    (void)reg.storage<Equipped>();
    (void)reg.storage<Armour>();
    (void)reg.storage<Aim>();
    (void)reg.storage<DynamicBodyTag>();
    (void)reg.storage<Velocity>();
    (void)reg.storage<RigidBody>();
    (void)reg.storage<ContactForm>();
    (void)reg.storage<AABB>();
    (void)reg.storage<Renderable>();
    (void)reg.storage<PropMesh>();
    (void)reg.storage<PropOf>();
    (void)reg.storage<Pickup>();
    (void)reg.storage<Owner>();
    (void)reg.storage<SupplyCell>();
    (void)reg.storage<Mass>();
    (void)reg.storage<Interactable>();
    steer_pool_warm(reg);
    BrainCtx ctx{reg,
                 pool,
                 f.rooms,
                 f.nav.zones(),
                 f.place,
                 f.objects,
                 foe_masks(c.tower.factionRel),
                 w.grid(),
                 &w.gravity(),
                 steer_frame_of(&w.gravity()),
                 steer_ground_of(&w.grid(), &w.gravity()),
                 tick_of(c),
                 seconds_of(c)};
    auto view = reg.view<const Claim, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != f.layer) continue;
        if (reg.all_of<Dead>(e)) continue;
        const PlayerCommand* seat = e == f.player ? &f.seat.cmd : nullptr;
        const BodyKind* kind = reg.try_get<const BodyKind>(e);
        if (kind == nullptr) continue;
        const NpcRef* nr = reg.try_get<const NpcRef>(e);
        if (nr != nullptr && !pool.valid(nr->id)) continue;
        const NpcId id = nr != nullptr ? nr->id : kInvalidNpc;
        BrainSelf self{e, id, nr != nullptr ? pool.brain(id) : mob_brain(kind->row),
                       claim_of(reg, e), nr != nullptr ? pool.words(id) : body_words(reg, e), seat};
        brain_face(ctx, self);
        (seat != nullptr ? kBrainModules[kInputModule] : brain_think(self.brain))(ctx, self);
        // Деяние раньше фразы: факт сделки ложится в окно шины первым
        claim_acted(c, e, id, self.claim);
        claim_said(f, e, self.claim, ctx.tick);
    }
}

void step_serve(Core& c) {
    serve_step(ServeCtx{c.floor.reg, c.tower.pool, &c.floor.bus, tick_of(c), &world_of(c),
                        &c.floor.excretedCells},
               c.floor.layer);
}

void step_guide(Core& c) {
    World& w = world_of(c);
    guide_step(c.floor.reg, c.floor.nav.zones(), c.floor.layer, tick_of(c), &w.gravity(),
               &w.grid());
}

void step_look(Core& c) {
    look_step(c.floor.reg, c.floor.layer, steer_frame_of(&world_of(c).gravity()), tick_of(c));
}

void step_door_debt(Core& c) {
    ActiveFloor& f = c.floor;
    if (!f.doorDirty.empty()) {
        (void)core_geometry_changed(c, GeomWriter::Door, f.layer, f.doorDirty, 0xD00Du);
        f.doorDirty.clear();
    }
    if (f.doorDirtyBuilt.empty()) return;
    (void)core_geometry_changed(c, GeomWriter::Door, f.doorDirtyBuiltLayer,
                                f.doorDirtyBuilt, 0xD00Du);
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


void step_impact_damage(Core& c) {
    impact_damage_step(c.floor.reg, c.tower.pool, &c.floor.particleBursts, &c.floor.noise);
}

void step_material_damage(Core& c) {
    material_damage_step(c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer,
                         kSimDt, &c.floor.particleBursts, &c.floor.noise);
}

void step_ranged(Core& c) {
    ranged_step(c.floor.reg, c.tower.pool, world_of(c).grid(), c.floor.layer, tick_of(c),
                &c.floor.noise);
}

void step_hand_switch(Core& c) {
    hand_switch_step(c.floor.reg, c.tower.pool, tick_of(c));
}

void step_hurl(Core& c) {
    throw_step(c.floor.reg, c.tower.pool, c.floor.layer, tick_of(c), &world_of(c).gravity());
}

void step_swing(Core& c) {
    World& w = world_of(c);
    c.floor.tally.swings = SwingLog{};
    swing_step(c.floor.reg, c.tower.pool, &c.floor.bus, c.floor.layer, tick_of(c),
               &w.grid(), &c.floor.combatCarves, &c.floor.particleBursts,
               &w.gravity(), &w, &c.floor.tally.swings,
               &c.floor.noise, &c.floor.excretedCells);
}

void step_drop_carried(Core& c) {
    Registry& reg = c.floor.reg;
    const auto now = static_cast<std::uint32_t>(tick_of(c));
    struct Drop {
        Entity body;
        vec3 dir;
        int hand;
    };
    static thread_local std::vector<Drop> drops;
    drops.clear();
    for (auto [e, ht, tr] : reg.view<const HandTrigger, const Transform>().each()) {
        if (ht.tick != now || tr.layer != c.floor.layer || reg.any_of<Dead, Corpse>(e)) continue;
        const std::uint8_t pressed = static_cast<std::uint8_t>(ht.sockets & ~ht.held);
        for (int h = 0; h < 2; ++h)
            if ((pressed & (1u << h)) != 0u && anchor_loaded(reg, e, body_hand_node(reg, e, h)))
                drops.push_back(Drop{e, frame_fwd(body_sight(reg, e)), h});
    }
    for (const Drop& d : drops) drop_carried(reg, d.body, d.dir, kMotorSpeedMps, d.hand);
}

void step_mob_attack(Core& c) {
    World& w = world_of(c);
    mob_attack_step(c.floor.reg, w.grid(), c.floor.layer, tick_of(c), &w.gravity());
}

void step_projectile(Core& c) {
    projectile_step(
        c.floor.reg, c.tower.pool, c.floor.bus, c.floor.stack, c.floor.layer, kSimDt,
        tick_of(c), &c.floor.combatCarves, &c.floor.particleBursts, &c.floor.noise, &c.floor.excretedCells);
}

void step_charge(Core& c) {
    charge_step(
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
    World& w = world_of(c);
    for (std::uint8_t i = 0; i < q.count; ++i) {
        const CarveProposal& pr = q.items[i];
        const auto t0 = std::chrono::steady_clock::now();
        const CarveApplied ap =
            apply_carve_proposal(w, pr, f.carveScratch, f.carveResult, f.excretedCells,
                                 &f.particleBursts);
        t.sphereMs += ms_since(t0);
        if (f.geomEcho) {
            CarveEcho e;
            e.proposal = pr;
            e.applied = ap;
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
    encumbrance_step(c.floor.reg, c.tower.pool, c.floor.layer, kSimDt, tick_of(c),
                     &c.floor.noise, &world_of(c));
}

void step_needs(Core& c) {
    needs_step(c.floor.reg, c.tower.pool, c.floor.layer, kSimDt, &c.floor.bus, tick_of(c),
               &world_of(c), &c.floor.excretedCells);
}

void step_loot_direct(Core& c) {
    if (const FloorRow* row = c.tower.floors.at(c.floor.number))
        loot_direct(c.floor.reg, c.tower.pool, c.floor.layer, *row);
}

void step_drop_dead_hands(Core& c) {
    drop_dead_hands(c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer);
}

static void body_name(const Registry& reg, const NpcPool& pool, Entity e, char* out,
                      std::size_t cap) {
    const NpcId id = body_sheet(reg, pool, e).side.id;
    if (id == kInvalidNpc) {
        if (const BodyKind* k = reg.try_get<const BodyKind>(e))
            std::snprintf(out, cap, "%s", mob_name(static_cast<MobKind>(k->row)));
        return;
    }
    char first[kNameLen + 1] = {};
    char last[kNameLen + 1] = {};
    std::memcpy(first, pool.name(id).data(), kNameLen);
    std::memcpy(last, pool.surname(id).data(), kNameLen);
    std::snprintf(out, cap, "%s%s%s", first, first[0] != '\0' && last[0] != '\0' ? " " : "", last);
}

InputDeath input_death(Core& c) {
    ActiveFloor& f = c.floor;
    InputDeath out;
    if (!f.reg.valid(f.player)) return out;
    const Dead* dead = f.reg.try_get<const Dead>(f.player);
    if (dead == nullptr) return out;
    out.cause = death_cause(f.reg, f.player, *dead);
    const NpcPool& pool = c.tower.pool;
    if (const NpcRef* nr = f.reg.try_get<const NpcRef>(f.player);
        nr != nullptr && pool.valid(nr->id)) {
        out.id = nr->id;
        out.account = pool.account(nr->id);
    }
    body_name(f.reg, pool, f.player, out.name, sizeof out.name);
    if (out.cause == DeathCause::Body)
        body_name(f.reg, pool, dead->killer, out.killer, sizeof out.killer);
    return out;
}

void step_deaths(Core& c) {
    ActiveFloor& f = c.floor;
    f.tally.inputDeath = input_death(c);
    finalize_deaths(f.reg, f.stack, c.tower.pool, f.bus, tick_of(c));
}

void step_body_parts(Core& c) {
    body_parts_step(c.floor.reg, c.tower.pool, c.floor.stack, c.floor.layer, tick_of(c));
}

void step_hit_layer(Core& c) {
    hit_layer_step(c.floor.reg, c.floor.stack, c.floor.layer, tick_of(c));
}

void step_equip_lamps(Core& c) {
    equip_lamps_step(c.floor.reg, c.tower.pool, c.floor.layer,
                     steer_frame_of(&world_of(c).gravity()), tick_of(c),
                     c.floor.lights.table.hands);
}

// соль потока населения: другое значение перебрасывает номера записей, облик и лист всех жителей
constexpr std::uint32_t kPopSeedSalt = 0x51ed270bu;

void design_plan_cast(Tower& t, const CondView& view, std::uint64_t shift) {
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
            t.chron.plan(r);
        }
    }
}

void collect_facts(Core& c, bool leaving) {
    facts_collect(c.floor.reg, c.tower.pool, c.floor.bus, c.floor.witnessed.data(), c.tower.chron,
                  c.tower.floors, static_cast<std::int16_t>(c.floor.number), tick_of(c), leaving);
}

void step_world_clock(Core& c) {
    Tower& t = c.tower;
    const std::uint64_t prev = t.passport.tick++;
    const std::uint64_t now = t.passport.tick;
    if (prev == 0) {
        design_plan_cast(t, c.condView, 0);
        design_plan_cast(t, c.condView, 1);
    } else if (calendar_shift_border(prev, now)) {
        design_plan_cast(t, c.condView, calendar_shift(now) + 1);
    }
    const bool towerStep = calendar_macro_border(prev, now);
    // сбор раньше plan_step: тот отбирает летопись до предела, и к концу тика лишнего в ней нет
    if (towerStep) collect_facts(c, false);
    t.chron.plan_step(now);
    if (!towerStep) return;
    t.sim.step_world(t.pool, t.passport.tick, t.params, input_record(c.floor));
    c.streamer.embody_arrivals(c.floor.stack, t.registry, c.floor.reg, t.pool,
                               c.floor.rooms, c.floor.number, now);
}

void step_surface_debt(Core& c) {
    ActiveFloor& f = c.floor;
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
    {"debts", step_debts},
    {"supply", step_supply},
    {"triggers", step_triggers},
    {"bus_clear", step_bus_clear},
    {"lift", step_lift},
    {"lamp_levels", step_lamp_levels},
    {"anomalies", step_anomalies},
    {"noise", step_noise},
    {"sound_cue", step_sound_cue},
    {"equip_forget", step_equip_forget},
    {"big_judge", step_big_judge},
    {"big_judge_debt", step_big_judge_debt},
    {"objects", step_objects},
    {"perceive", step_perceive},
    {"brains", step_brains},
    {"serve", step_serve},
    {"guide", step_guide},
    {"look", step_look},
    {"door_debt", step_door_debt},
    {"prop_pins", step_prop_pins},
    {"physics", step_physics},
    {"gait", step_gait},
    {"pose_drive", step_pose_drive},
    {"body_carriers", step_body_carriers},
    {"rigid", step_rigid},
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
    {"hit_layer", step_hit_layer},
    {"equip_lamps", step_equip_lamps},
    {"surface_debt", step_surface_debt},
    {"world_clock", step_world_clock},
};

bool floor_up_entities(Core& c, LayerId layer, int floor) {
    ActiveFloor& f = c.floor;
    World& w = f.stack.layer(layer);
    FloorRaised raised;
    const bool took = c.streamer.take_raised(c.tower.registry, floor, raised);
    if (took) f.rooms = std::move(raised.zones);
    const bool restored = raised.restored;
    const FloorRow* row = c.tower.floors.at(floor);
    // Двери объявляют до подъёма вещей: запись несёт остаток пробитых групп, а объявление группы стирает
    if (row != nullptr) floor_declare_doors(f.doors, floor, row->kind, row->seed);
    if (raised.things != nullptr)
        floor_things_raise(f.reg, w, layer, floor, *raised.things, f.rooms, f.bus,
                           tick_of(c), row != nullptr ? &f.doors : nullptr);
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
    if (took) {
        lt.emitterField = std::move(raised.fields.emitters);
        lt.mobile = std::move(raised.fields.mobile);
    }
    lt.emitterClusters = {};
    lt.baked = bake_material_lights(w, lt.emitterField, lt.emitterClusters);
    if (!lt.baked.empty())
        std::fprintf(stderr, "[light-bake] floor %d: %zu emitter clusters\n", floor,
                     lt.baked.size());
    lamp_table_rebuild(lt, f.reg, layer, true, 0u);
    std::fprintf(stderr,
                 "[entry] light rebuild %.0f ms (emitter field + material "
                 "bake + static table)\n",
                 static_cast<double>(ms_since(t0)));
    return restored;
}

void floor_up_doors_nav(Core& c, LayerId layer, int floor, bool restored, bool lightAsync) {
    ActiveFloor& f = c.floor;
    World& w = f.stack.layer(layer);
    rooms_supply_rebuild(f.rooms, f.reg, layer);
    f.objectsLayer = kInvalidLayer;
    if (!restored) f.doorDirtyBuiltLayer = layer;
    dress_lift_portals(f.reg, w, f.doors, layer, f.doorDirtyBuilt, !restored);
    f.nav.set_light_table(f.lights.table.lamps.data(), lamp_levels_of(f.lights.table),
                          f.lights.table.lamps.size(), f.lights.tableGen);
    f.nav.start_fresh(w, floor, &f.rooms, w.gravity().regime, &f.doors);
    f.navWaitFresh = !lightAsync;
    f.nav.sync_sound_doors(w, f.doors);
    std::fprintf(stderr, "[nav] bake begins: nav holds %.1f MiB\n",
                 static_cast<double>(f.nav.resident_bytes()) / (1024.0 * 1024.0));
}

}

std::uint32_t core_geometry_changed(Core& c, GeomWriter who, LayerId layer,
                                    const std::vector<std::uint32_t>& cells,
                                    std::uint32_t seed, GeomDebtMs* ms) {
    ActiveFloor& f = c.floor;
    if (cells.empty() || layer == kInvalidLayer) return 0;
    const bool live = layer == f.layer;
    const std::uint16_t debt = geom_debt(who);
    World& w = f.stack.layer(layer);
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
        f.nav.set_light_table(f.lights.table.lamps.data(), lamp_levels_of(f.lights.table),
                              f.lights.table.lamps.size(), f.lights.tableGen);
    }
    lap(&GeomDebtMs::light);
    if ((debt & kDebtRebake) != 0)
        f.nav.patch_carved_cells(w.grid(), cells.data(), cells.size());
    lap(&GeomDebtMs::rebake);
    std::uint32_t woken = 0;
    if (live && (debt & kDebtAnchors) != 0 &&
        anchor_validate_step(f.reg, w, layer, f.bus, cells, &f.particleBursts, seed,
                             c.streamer.antourage_at_layer(c.tower.registry, layer)) > 0)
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
    c.streamer.init(c.floor.stack, t.floors, t.deltas, c.floor.bus);
    t.passport = WorldPassport{};
    t.passport.seed = worldSeed;
    t.chron.init();
    t.factionRel = kBaseFactionMatrix;
    t.itemInstances.rows.clear();
    t.desires.rows.clear();
    craft_init(t.crafting);
    t.fastTravel = FastTravelState{};
    t.pool.init();
    pairs_init(c.floor.pairs, kFloorPairBits);
    t.sim.init();
    t.params.seed = world_macro_seed(worldSeed);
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
        b.body = static_cast<MobKind>(p.personaBody);
        b.heightMm = height_for_age(mob_def(b.body), p.personaAge, hash_u32(id));
        b.faction = p.personaFaction;
        b.hair = p.personaHair;
        b.brain = p.personaBrain;
        b.name = p.personaName;
        b.surname = p.personaSurname;
        b.sheet.level = p.personaLevel;
        for (std::size_t a = 0; a < kAttrCount; ++a) b.sheet.attr[a] = p.personaAttr[a];
        for (std::size_t w = 0; w < kPerkWords; ++w) b.gifts.bits[w] = p.personaPerks[w];
        for (PerkId q = 0; q < kPerkCount; ++q)
            if (perk_buyable(q) && perk_in(b.gifts, q)) take_perk(b.sheet, q, b.gifts, mob_def(b.body));
        b.sheet.psi = max_psi(b.sheet, mob_def(b.body));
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
    f.bus.deeds_forget();
    Tower& t = c.tower;
    NpcId playerId = seat;
    const LoadResult start = c.streamer.ensure_loaded(f.stack, t.registry, f.reg, t.pool,
                                                      floor, playerId, tick_of(c));
    std::fill(f.witnessed.begin(), f.witnessed.end(), std::uint16_t{0});
    f.player = start.player;
    if (seat != kInvalidNpc && start.layer != kInvalidLayer) {
        if (f.player == entt::null) {
            f.player = embody_as_player(f.reg, t.pool, seat, start.layer);
            c.streamer.add_body(t.registry, floor, f.player);
        }
        if (!t.pool.bag_filled(seat)) loot_request(f.reg, f.player, seat);
    }
    f.number = floor;
    FloorUp up;
    up.player = f.player;
    if (f.player == entt::null || t.floors.at(floor) == nullptr) return up;
    const LayerId layer = f.reg.get<const Transform>(f.player).layer;
    World& w = f.stack.layer(layer);
    (void)look_born(f.reg, f.player, steer_frame_of(&w.gravity()));
    up.restored = floor_up_entities(c, layer, floor);
    floor_up_doors_nav(c, layer, floor, up.restored, false);
    f.layer = layer;
    return up;
}

void core_floor_fold(Core& c, bool leaving) {
    ActiveFloor& f = c.floor;
    if (leaving) collect_facts(c, true);
    c.streamer.fold(f.stack, c.tower.registry, f.reg, f.rooms, f.bus, f.witnessed.data(),
                    f.number, leaving, tick_of(c), &f.doors);
    if (leaving) f.bus.deeds_forget();
}

bool core_world_fold(Core& c, SaveState& out) {
    ActiveFloor& f = c.floor;
    Tower& t = c.tower;
    const NpcRef* seat = f.reg.valid(f.player) ? f.reg.try_get<const NpcRef>(f.player) : nullptr;
    if (seat == nullptr || !t.pool.valid(seat->id)) return false;
    out.craft = t.crafting;
    const PlayerMelee* melee = f.reg.try_get<const PlayerMelee>(f.player);
    out.kills = melee != nullptr ? melee->kills : 0u;
    out.passport = t.passport;
    out.passport.floor = f.number;
    out.passport.seat = t.pool.handle(seat->id);
    out.fastTravel = t.fastTravel;
    sheets_to_rows(f.reg, t.pool);
    // запись мира несёт и пары тех, кто сейчас на этаже: мир пишется и без слепка этажа
    pairs_lend(f.reg, t.pool, true);
    t.sim.dump(t.pool, t.floors, out.macroBlob);
    pairs_lend(f.reg, t.pool, false);
    t.chron.save_facts(out.facts);
    std::size_t journal = 0;
    out.triggerJournal.resize(kTriggerJournalMax);
    f.triggers.save_journal(out.triggerJournal.data(), kTriggerJournalMax, journal);
    out.triggerJournal.resize(journal);
    out.instances = t.itemInstances.rows;
    desire_sweep(t.desires, t.pool, t.passport.tick);
    out.desires = t.desires.rows;
    return true;
}

FloorUp core_world_up(Core& c, const SaveState& in) {
    ActiveFloor& f = c.floor;
    Tower& t = c.tower;
    const auto born = [&c, &t](std::uint32_t seed) {
        FloorDeltas record = std::move(t.deltas);
        world_birth(c, seed);
        t.deltas = std::move(record);
    };
    if (in.passport.seed != t.passport.seed) born(in.passport.seed);
    if (t.sim.raise(t.pool, t.floors, in.macroBlob.data(), in.macroBlob.size())) {
        t.factionRel = kBaseFactionMatrix;
        t.itemInstances.rows = in.instances;
        t.desires.rows = in.desires;
    } else {
        std::fprintf(stderr, "[load] pool blob refused; reseeding society\n");
        born(in.passport.seed);
    }
    t.passport.tick = in.passport.tick;
    t.passport.ledger = in.passport.ledger;
    const NpcId seat = t.pool.handle_valid(in.passport.seat) ? npc_handle_id(in.passport.seat)
                                                              : kInvalidNpc;
    const FloorUp up = core_floor_up(c, in.passport.floor, seat);
    if (up.player == entt::null) return up;
    t.crafting = in.craft;
    f.reg.emplace_or_replace<PlayerMelee>(f.player, PlayerMelee{in.kills});
    t.fastTravel = in.fastTravel;
    if (!f.triggers.load_journal(in.triggerJournal.data(), in.triggerJournal.size()))
        std::fprintf(stderr,
                     "[load] журнал триггеров отвергнут (%zu строк) — строки помнят заново\n",
                     in.triggerJournal.size());
    if (!t.chron.load_facts(in.facts.data(), in.facts.size())) {
        std::fprintf(stderr,
                     "[load] летопись отвергнута (%zu фактов, порядок seq не возрастает) — мир "
                     "начинает помнить заново\n",
                     in.facts.size());
        t.chron.init();
    }
    return up;
}

void core_tick(Core& core) {
    row_pass("tick", kFloorSteps, core);
}

}
