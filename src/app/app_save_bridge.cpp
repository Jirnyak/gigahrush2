#include "app/app_save_bridge.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <system_error>

#include "app/app_floor_io.h"
#include "app/app_floor_setup.h"
#include "app/app_light_bridge.h"
#include "app/app_particle_bridge.h"
#include "app/app_paths.h"
#include "app/app_prof_stats.h"
#include "app/crash_log.h"
#include "app/settings_ui.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/ai.h"
#include "game/barter.h"
#include "game/chronicle.h"
#include "game/combat.h"
#include "game/console.h"
#include "game/conversation.h"
#include "game/craft.h"
#include "game/desire.h"
#include "game/door.h"
#include "game/effect.h"
#include "game/elevator.h"
#include "game/embody.h"
#include "game/embody_player.h"
#include "game/equip.h"
#include "game/event_bus.h"
#include "game/faction_relations.h"
#include "game/fast_travel.h"
#include "game/floor_catalog.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/item_instance.h"
#include "game/look_step.h"
#include "game/macro_sim.h"
#include "game/network.h"
#include "game/noise.h"
#include "game/prop_system.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/room_supply.h"
#include "game/samosbor.h"
#include "game/session.h"
#include "game/settle.h"
#include "game/trigger.h"
#include "input/input.h"
#include "render/gpu_medium_pass.h"
#include "render/intro_ui.h"
#include "render/prop_pass.h"
#include "render/verlet_pass.h"
#include "render/voxel_mirror.h"
#include "sim/anchor.h"
#include "sim/controller.h"
#include "sim/diffusion.h"
#include "world/destruct.h"
#include "world/material_props.h"

namespace giga::app {

namespace {

float elapsed_ms(std::chrono::steady_clock::time_point a,
                 std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<float, std::milli>(b - a).count();
}

bool is_safe_hub_floor(const SaveBridgeCtx& ctx) {
    if (ctx.currentFloor == 6 || ctx.currentFloor == 14 ||
        ctx.currentFloor == -1) {
        return true;
    }
    const game::FloorSpec* sp = spec_for_floor(ctx.currentFloor);
    return sp != nullptr && sp->hostility <= 0.25f;
}

bool player_is_sheltered_now(const SaveBridgeCtx& ctx) {
    if (!ctx.reg.valid(ctx.player)) return false;
    const Transform* tr = ctx.reg.try_get<const Transform>(ctx.player);
    if (!tr || tr->layer == kInvalidLayer || !ctx.stack.valid(tr->layer))
        return false;
    return game::body_is_sheltered(ctx.stack.layer(tr->layer), ctx.floorRooms,
                                   ctx.doors.list, ctx.doors.lift,
                                   &game::door_closed, tr->pos);
}

SlotMetaInfo build_slot_meta(const SaveBridgeCtx& ctx,
                             const game::SaveState& snap,
                             const char* reasonTag) {
    SlotMetaInfo meta{};
    meta.floor = snap.player.floorNumber;
    meta.hp = static_cast<int>(snap.player.hp);
    meta.maxHp = static_cast<int>(snap.player.maxHp);
    meta.accountRub = camera_account(ctx.reg, ctx.pool, ctx.player);
    meta.samosborCycles = ctx.samosborCycles;
    meta.simTick = snap.passport.tick;
    meta.timestampSec = static_cast<std::int64_t>(std::time(nullptr));
    std::snprintf(meta.reason, sizeof meta.reason, "%s",
                  (reasonTag && reasonTag[0] != '\0') ? reasonTag : "run");
    meta.watchMode = watch_mode_enabled();
    meta.deathMode = static_cast<std::uint8_t>(game::death_mode(snap.ledger));
    meta.runDead = game::run_dead(snap.ledger);
    meta.deathCount = snap.ledger.deathCount;
    meta.valid = true;
    return meta;
}

void format_npc_full_name(const game::NpcPool& pool, game::NpcId id, char* out,
                          std::size_t cap) {
    if (!out || cap == 0u) return;
    out[0] = '\0';
    if (!pool.valid(id)) return;
    const auto& fn = pool.name(id);
    const auto& sn = pool.surname(id);
    char fbuf[game::kNameLen + 1] = {};
    char sbuf[game::kNameLen + 1] = {};
    std::memcpy(fbuf, fn.data(), game::kNameLen);
    std::memcpy(sbuf, sn.data(), game::kNameLen);
    if (fbuf[0] != '\0' && sbuf[0] != '\0') {
        std::snprintf(out, cap, "%s %s", fbuf, sbuf);
    } else if (fbuf[0] != '\0') {
        std::snprintf(out, cap, "%s", fbuf);
    } else if (sbuf[0] != '\0') {
        std::snprintf(out, cap, "%s", sbuf);
    }
}

void mark_run_dead_on_disk(SaveBridgeCtx& ctx, LiftRideState& lift) {
    game::set_run_dead(ctx.ledger, true);
    lift.rideAutosaveArmed = false;
    (void)ctx.floorIo.flush_floor_write();
    const int slot = ctx.floorIo.saveSlot;
    if (slot_occupied(slot)) {
        char runPath[1024];
        ctx.floorIo.run_save_path(runPath, sizeof runPath);
        game::SaveState deadSnap{};
        game::SaveError err = game::SaveError::None;
        if (FloorIoState::read_run(deadSnap, runPath, err)) {
            game::set_death_mode(deadSnap.ledger, game::death_mode(ctx.ledger));
            game::set_run_dead(deadSnap.ledger, true);
            deadSnap.ledger.deathCount = ctx.ledger.deathCount;
            (void)ctx.floorIo.commit_run(deadSnap);
            std::vector<std::uint8_t> deadBytes;
            game::save_write(deadSnap, deadBytes);
            (void)slot_backup_quicksave(slot, deadBytes);
            (void)slot_write_clean_exit(slot, deadBytes);
        }
    }
    SlotMetaInfo meta{};
    if (!slot_read_meta(slot, meta) || !meta.valid) {
        meta.floor = ctx.currentFloor;
        meta.hp = 0;
        meta.maxHp = 0;
        meta.accountRub = 0;
        meta.samosborCycles = ctx.samosborCycles;
        meta.simTick = ctx.simTick;
        meta.timestampSec = static_cast<std::int64_t>(std::time(nullptr));
        meta.watchMode = watch_mode_enabled();
        meta.valid = true;
    }
    meta.hp = 0;
    meta.simTick = ctx.simTick;
    std::snprintf(meta.reason, sizeof meta.reason, "%s", "ironman_dead");
    meta.deathMode = static_cast<std::uint8_t>(game::death_mode(ctx.ledger));
    meta.runDead = true;
    meta.deathCount = ctx.ledger.deathCount;
    (void)slot_write_meta(slot, meta);
    crash_log_breadcrumb("run", "ironman_slot_closed");
}

void menu_start_playing(SaveBridgeCtx& ctx) {
    ctx.shell.screen = AppScreen::Playing;
    ctx.shell.menuPage = 0;
    ctx.shell.settingsTab = nullptr;
    sync_mouse_capture(ctx.input, ctx.window, true);
    crash_log_set_context(ctx.currentFloor, ctx.simTick, ctx.floorIo.saveSlot,
                          "playing");
}

void stop_spatial_audio(SaveBridgeCtx& ctx) {
    if (ctx.stopSpatialAudio) ctx.stopSpatialAudio(ctx.cbUser);
}

void dress_lift_portals(SaveBridgeCtx& ctx, LayerId nl) {
    const game::FloorSpec* sp = spec_for_floor(ctx.currentFloor);
    if (sp == nullptr) return;
    ctx.doorDirtyBuiltLayer = nl;
    game::floor_dress_lift_portals(
        ctx.reg, ctx.stack.layer(nl), ctx.doors, ctx.currentFloor, *sp,
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor), nl,
        ctx.doorDirtyBuilt);
}

game::FloorModuleKey module_key_for(const SaveBridgeCtx& ctx, int floorNo) {
    const game::FloorKind k = kind_for_floor(floorNo);
    return game::FloorModuleKey{
        static_cast<std::uint8_t>(k),
        ctx.streamer.floor_seed_of(ctx.registry, floorNo),
        game::module_gen_version(k)};
}

bool floor_entity_half(SaveBridgeCtx& ctx, LayerId nl, int floorNo,
                       std::uint64_t tick) {
    game::FloorEntityState ents;
    const bool restored = ctx.floorIo.take_pending_restore(floorNo, ents);
    ctx.floorNetwork.clear();
    game::clear_layer_props(ctx.reg, nl);
    if (restored) {
        const std::size_t np = game::spawn_prop_records(
            ctx.reg, ctx.stack.layer(nl), nl, ents.props.data(),
            ents.props.size(), ctx.bus);
        game::spawn_corpse_records(
            ctx.reg, nl, floorNo, ents.corpses.data(), ents.corpses.size(),
            steer_frame_of(&ctx.stack.layer(nl).gravity()));
        game::spawn_pickup_records(ctx.reg, nl, ents.pickups.data(),
                                   ents.pickups.size());
        game::spawn_debris_records(ctx.reg, nl, floorNo, ents.debris.data(),
                                   ents.debris.size());
        game::restore_room_deltas(ctx.floorRooms, ents.roomDeltas);
        std::fprintf(stderr,
                     "[persist] floor %d entities RESTORED: %zu props, "
                     "%zu corpses, %zu pickups, %zu debris, "
                     "%zu room deltas\n",
                     floorNo, np, ents.corpses.size(), ents.pickups.size(),
                     ents.debris.size(), ents.roomDeltas.size());
    } else {
        place_floor_content(ctx.reg, ctx.stack.layer(nl), floorNo, nl,
                            ctx.streamer.floor_seed_of(ctx.registry, floorNo),
                            ctx.floorRooms, tick, &ctx.floorNetwork);
    }
    const game::PinTally pins = game::prop_pins_sync(ctx.reg, ctx.stack);
    const game::BodiesPlaced bodies =
        game::place_bodies_safely(ctx.reg, ctx.stack.layer(nl), nl);
    std::fprintf(
        stderr,
        "[твердь] этаж %d: пропы на якоре +%u, закреплено %u, атомов %llu | "
        "тел в тверди %u: вышло в габарите %u, переставлено в клетку %u\n",
        floorNo, pins.added, pins.props,
        static_cast<unsigned long long>(pins.atoms), bodies.inSolid,
        bodies.slid, bodies.placed);
    const auto tL0 = std::chrono::steady_clock::now();
    ctx.lightBridge.floor_light_rebuild(ctx.reg, ctx.stack.layer(nl), floorNo,
                                        nl);
    std::fprintf(stderr,
                 "[entry] light rebuild %.0f ms (emitter field + material "
                 "bake + static table)\n",
                 elapsed_ms(tL0, std::chrono::steady_clock::now()));
    return restored;
}

bool fill_run_state(SaveBridgeCtx& ctx) {
    const game::NpcRef* nr =
        ctx.reg.valid(ctx.player)
            ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
            : nullptr;
    if (!nr || !ctx.pool.valid(nr->id)) return false;
    const Transform* trS = ctx.reg.try_get<const Transform>(ctx.player);
    if (!trS) return false;
    const vec3& sp = trS->pos;
    ctx.runState.player.clock = ctx.pool.needs(nr->id);
    ctx.runState.player.inv = ctx.pool.inventory(nr->id);
    ctx.runState.player.hp = ctx.pool.hp(nr->id);
    ctx.runState.player.maxHp = ctx.pool.max_hp(nr->id);
    if (const auto* peqS = ctx.reg.try_get<const game::Equipped>(ctx.player))
        ctx.runState.player.eq = *peqS;
    else
        ctx.runState.player.eq = game::Equipped{};
    ctx.runState.player.floorNumber = ctx.currentFloor;
    ctx.runState.player.pos = sp;
    const Look* sl = ctx.reg.try_get<const Look>(ctx.player);
    ctx.runState.player.look = sl != nullptr ? sl->dir : vec3{};
    ctx.runState.craft = ctx.crafting;
    if (const game::PlayerRanged* pr =
            ctx.reg.try_get<const game::PlayerRanged>(ctx.player)) {
        ctx.runState.hasRanged = 1;
        ctx.runState.ranged = *pr;
    } else {
        ctx.runState.hasRanged = 0;
        ctx.runState.ranged = game::PlayerRanged{};
    }
    ctx.runState.kills = ctx.kills;
    ctx.runState.passport = ctx.passport;
    if (const auto* act = ctx.reg.try_get<const game::Acting>(ctx.player))
        ctx.runState.acting = *act;
    else
        ctx.runState.acting = game::Acting{};
    if (const auto* fx = ctx.reg.try_get<const game::EffectSlots>(ctx.player))
        ctx.runState.effects = *fx;
    else
        ctx.runState.effects = game::EffectSlots{};
    ctx.runState.samosbor = ctx.samosbor;
    ctx.runState.fastTravel = ctx.fastTravel;
    game::sheets_to_rows(ctx.reg, ctx.pool);
    ctx.pool.save_rows(ctx.runState.poolBlob);
    ctx.macroSim.save_state(ctx.runState.macroBlob);
    ctx.runState.factions = ctx.factionRel;
    ctx.chron.save_facts(ctx.runState.facts);
    // Журнал повторов триггеров — вторая правда сейва (В1)
    {
        std::size_t journalCount = 0;
        ctx.runState.triggerJournal.resize(game::kTriggerJournalMax);
        ctx.triggers.save_journal(ctx.runState.triggerJournal.data(),
                                  game::kTriggerJournalMax, journalCount);
        ctx.runState.triggerJournal.resize(journalCount);
    }
    ctx.runState.instances = ctx.itemInstances.rows;
    game::desire_sweep(ctx.desires, ctx.pool, ctx.simTick);
    ctx.runState.desires = ctx.desires.rows;
    return true;
}

void schedule_ride_autosave(SaveBridgeCtx& ctx, LiftRideState& lift) {
    if (!fill_run_state(ctx)) return;
    lift.rideAutosaveSnap = ctx.runState;
    lift.rideAutosaveArmed = true;
}

LayerId arrive_head(SaveBridgeCtx& ctx, game::RideResult ride, int landHub) {
    if (!ride.moved) return kInvalidLayer;
    ctx.doorDirty.clear();
    ctx.player = ride.player;
    ctx.currentFloor = ride.floor;
    if (landHub >= 0) ctx.fastTravel.unlock(ctx.currentFloor);
    game::record_floor(ctx.ledger, ctx.currentFloor);
    game::samosbor_sync_floor(
        ctx.samosbor,
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor),
        ctx.currentFloor, ctx.simTick);
    // Загрузка этажа рождает дефолтные самосборные строки от floorSeed (В4)
    ctx.triggers.set_floor(
        static_cast<std::int16_t>(ctx.currentFloor),
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor),
        ctx.simTick);
    const LayerId pl = ctx.reg.get<const Transform>(ctx.player).layer;
    diffusion_driver_on_floor_built(ctx.diffusionDriver, ctx.stack.layer(pl),
                                    pl);
    game::noise_clear(ctx.noiseField);
    stop_spatial_audio(ctx);
    ctx.currentSpec = spec_for_floor(ctx.currentFloor);
    ctx.activeLayer = pl;
    crash_log_set_floor_seed(
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
    return ctx.activeLayer;
}

// Б14/З11 шаг 1: одна копия прибытия вместо четырёх. Заселение уже случилось
// при загрузке модуля — прибытие телам их записи оставляет, респавна нет.
void arrive_settle(SaveBridgeCtx& ctx, LiftRideState& lift, LayerId nl,
                   std::uint64_t tick) {
    game::rooms_declare(
        ctx.floorRooms, ctx.currentFloor, *spec_for_floor(ctx.currentFloor),
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
    game::rooms_bake_anchors(ctx.floorRooms, ctx.stack.layer(nl));
    lift.arrivedRestored = floor_entity_half(ctx, nl, ctx.currentFloor, tick);
}

void arrive_refresh(SaveBridgeCtx& ctx, LiftRideState& lift, LayerId nl) {
    const auto tR0 = std::chrono::steady_clock::now();
    arrive_settle(ctx, lift, nl, ctx.simTick);
    const auto tR1 = std::chrono::steady_clock::now();
    std::fprintf(stderr,
                 "[entry] refresh: rooms+entities %.0f ms\n",
                 elapsed_ms(tR0, tR1));
}

void arrive_doors_nav(SaveBridgeCtx& ctx, const LiftRideState& lift, LayerId nl,
                      bool machine = false) {
    const auto tD0 = std::chrono::steady_clock::now();
    game::rooms_supply_rebuild(ctx.floorRooms, ctx.reg, nl);
    report_floor_places(ctx.reg, ctx.floorRooms, nl, ctx.currentFloor);
    const auto tD1 = std::chrono::steady_clock::now();
    game::floor_declare_doors(
        ctx.doors, ctx.currentFloor, *spec_for_floor(ctx.currentFloor),
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
    const auto tD2 = std::chrono::steady_clock::now();
    if (!lift.arrivedRestored) dress_lift_portals(ctx, nl);
    const auto tD3 = std::chrono::steady_clock::now();
    begin_floor_nav(ctx.stack.layer(nl), ctx.currentFloor, ctx.nav,
                    ctx.lightBridge, ctx.prof.frameMark, &ctx.floorRooms,
                    &ctx.doors, machine,
                    ctx.floorNetwork.empty() ? nullptr : &ctx.floorNetwork);
    const auto tD4 = std::chrono::steady_clock::now();
    std::fprintf(stderr,
                 "[entry] doors+nav: supply %.0f | doors %.0f | "
                 "dress %.0f | nav-begin %.0f ms\n",
                 elapsed_ms(tD0, tD1), elapsed_ms(tD1, tD2),
                 elapsed_ms(tD2, tD3), elapsed_ms(tD3, tD4));
}

void arrive_upload(SaveBridgeCtx& ctx, LiftRideState& lift, LayerId nl,
                   bool chunked = false) {
    const auto tU0 = std::chrono::steady_clock::now();
    if (chunked)
        ctx.voxelMirror.upload_entry_begin(ctx.stack.layer(nl));
    else
        ctx.voxelMirror.upload_all(ctx.stack.layer(nl));
    if (ctx.mirrorVerify && !chunked) ctx.voxelMirror.verify(ctx.stack.layer(nl));
    const auto tU1 = std::chrono::steady_clock::now();
    if (ctx.propPass.ready()) {
        ctx.particleBridge.merge_ecs_prop_meshes(
            ctx.reg, nl, ctx.propPass,
            ctx.streamer.antourage_at_layer(ctx.registry, nl),
            &ctx.dripEmitters);
        ctx.particleBridge.upload_wires(
            ctx.verletPass, ctx.streamer.antourage_at_layer(ctx.registry, nl));
        ctx.particleBridge.upload_cloths(
            ctx.verletPass, ctx.streamer.antourage_at_layer(ctx.registry, nl));
    }
    const auto tU2 = std::chrono::steady_clock::now();
    game::place_body_safely(ctx.reg, ctx.stack.layer(nl), ctx.player);
    const auto tU3 = std::chrono::steady_clock::now();
    schedule_ride_autosave(ctx, lift);
    const auto tU4 = std::chrono::steady_clock::now();
    std::fprintf(stderr,
                 "[entry] upload: mirror %.0f | props+wires %.0f | "
                 "place %.0f | save-snap %.0f ms\n",
                 elapsed_ms(tU0, tU1), elapsed_ms(tU1, tU2),
                 elapsed_ms(tU2, tU3), elapsed_ms(tU3, tU4));
}

// порядок — ловушка: этаж отправления пишется после ухода груза кабины и до переобъявления комнат, назначение готовится до прибытия груза
game::RideResult lift_swap(SaveBridgeCtx& ctx, LiftRideState& lift, int dst,
                           int hub) {
    const int fromFloor = ctx.currentFloor;
    const LayerId fromLayer = ctx.activeLayer;
    const LayerId dstLayer = ctx.registry.layer_at(dst);
    game::RideResult ride;
    ride.player = ctx.player;
    ride.floor = fromFloor;
    ride.layer = fromLayer;
    if (hub >= 0 && fromLayer != kInvalidLayer && ctx.reg.valid(ctx.player)) {
        const game::CabinCell fromCabin = game::ride_from_cell(
            ctx.reg, ctx.player, hub,
            lift_cabin_coord(ctx.streamer, ctx.registry, fromFloor, hub),
            steer_frame_of(&ctx.stack.layer(fromLayer).gravity()));
        if (!game::elevator_cabin_powered(ctx.nav.network(), fromCabin,
                                          ctx.simTick)) {
            if (ctx.deedNote && ctx.deedNoteCap > 0)
                std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                              "Лифт обесточен — проверьте щиток");
            ctx.deedNoteAt = ctx.simTick;
            if (ctx.elevDiagLine && ctx.elevDiagLineCap > 0)
                std::snprintf(ctx.elevDiagLine, ctx.elevDiagLineCap,
                              "Лифт обесточен — проверьте щиток");
            ctx.elevDiagAt = ctx.simTick;
            std::fprintf(stderr,
                         "[lift] отказ %d -> %d (хаб %d): кабина обесточена\n",
                         fromFloor, dst, hub);
            return ride;
        }
    }
    if (dstLayer == kInvalidLayer || dstLayer == fromLayer ||
        !ctx.streamer.cabin_depart(
            ctx.stack, ctx.registry, ctx.reg, ctx.pool, ctx.player, fromFloor,
            hub, lift_cabin_coord(ctx.streamer, ctx.registry, fromFloor, hub),
            lift.cargo, &ctx.noiseField))
        return ride;
    leave_current_floor(ctx, lift, fromLayer);
    const game::FloorSpec* fromSpec = ctx.currentSpec;
    ctx.currentFloor = dst;
    ctx.currentSpec = spec_for_floor(dst);
    arrive_refresh(ctx, lift, dstLayer);
    ctx.currentFloor = fromFloor;
    ctx.currentSpec = fromSpec;
    ride = ctx.streamer.cabin_arrive(
        ctx.stack, ctx.registry, ctx.reg, ctx.pool, lift.cargo, dst, hub,
        lift_cabin_coord(ctx.streamer, ctx.registry, dst, hub), &ctx.noiseField);
    ctx.streamer.keep_only(ctx.stack, ctx.registry, ctx.reg, ctx.pool, dst);
    std::fprintf(
        stderr,
        "[lift] кабина %d -> %d (хаб %d): груз %zu (тел %u, прочего "
        "%u); этаж %d записан со своего слоя %u\n",
        fromFloor, dst, hub, lift.cargo.e.size(), ride.movedBodies,
        ride.movedOther, fromFloor, static_cast<unsigned>(fromLayer));
    return ride;
}

void clear_transient_ui_and_world(SaveBridgeCtx& ctx, LiftRideState& lift) {
    ctx.shell.close_window();
    ctx.showConsole = false;
    ctx.showBloknet = false;
    ctx.tellerEntity = entt::null;
    game::session_end(ctx.reg, ctx.convState.session);
    ctx.lootEntity = entt::null;
    ctx.lootIsCorpse = false;
    ctx.lootIsBarter = false;
    ctx.convNpc = game::kInvalidNpc;
    ctx.convState = game::ConvState{};
    ctx.convAnswerWanted = -1;
    ctx.convEntity = entt::null;
    ctx.barterOffer = game::BarterOffer{};
    ctx.attackHeld = false;
    ctx.rmbHeld = false;
    ctx.reliefWanted = false;
    ctx.useItemWanted = game::kInvalidItem;
    ctx.pendingCraftReq = CraftUiRequest{};
    ctx.pendingBarter = BarterUiPending{};
    ctx.pendingRepairSlot = -1;
    ctx.pendingTeller = TellerUiRequest{};
    ctx.throwWanted = false;
    ctx.saveWanted = false;
    lift.rideAutosaveArmed = false;
    ctx.pendingTeleport = game::ConsoleContext::kNoRequest;
    ctx.pendingLandHub = -1;
    ctx.speechLine = nullptr;
    ctx.speechAt = 0;
    if (ctx.deedNote && ctx.deedNoteCap > 0) ctx.deedNote[0] = '\0';
    ctx.deedNoteAt = 0;
    ctx.deedBody = entt::null;
    if (ctx.elevDiagLine && ctx.elevDiagLineCap > 0) ctx.elevDiagLine[0] = '\0';
    ctx.elevDiagAt = 0;
    ctx.doorDirty.clear();
    ctx.doorDirtyBuilt.clear();
    ctx.doorDirtyBuiltLayer = kInvalidLayer;
    ctx.aiMem = game::AiMemory{};
    ctx.antourageFalling.clear();
    ctx.dripEmitters.clear();
    ctx.mediumLayer = kInvalidLayer;
    if (ctx.mediumPass.ready()) ctx.mediumPass.clear_live();
    big_judge_reset();
    ctx.wireClockReset = true;
    ctx.clothClockReset = true;
}

}

void register_and_seed_modules(SaveBridgeCtx& ctx) {
    std::fprintf(stderr, "[world] сид мира %u\n", ctx.passport.seed);
    ctx.streamer.init(ctx.stack, 0);
    for (int f = game::kMinFloor; f <= game::kMaxFloor; ++f) {
        const game::FloorDef* def = floor_catalog().claimed(f);
        if (!def) continue;
        ctx.streamer.add_module(ctx.registry, f, def->kind,
                                game::world_floor_seed(ctx.passport.seed, f));
    }
    ctx.macroParams.seed = game::world_macro_seed(ctx.passport.seed);
    ctx.macroSim.set_floors_from(ctx.registry);
    game::FloorStreamer* streamerPtr = &ctx.streamer;
    game::FloorRegistry* registryPtr = &ctx.registry;
    FloorIoState* floorIoPtr = &ctx.floorIo;
    ctx.streamer.set_floor_restore(
        [streamerPtr, registryPtr, floorIoPtr](World& w, int floorNumber) {
            const game::FloorKind k = kind_for_floor(floorNumber);
            const game::FloorModuleKey key{
                static_cast<std::uint8_t>(k),
                streamerPtr->floor_seed_of(*registryPtr, floorNumber),
                game::module_gen_version(k)};
            return floorIoPtr->apply_floor_file(w, floorNumber, key);
        });

    const std::uint32_t seeded = ctx.streamer.seed_all_modules(ctx.pool);
    std::fprintf(stderr,
                 "[pop] seeded %u cold records across %u registered floors\n",
                 seeded, ctx.macroSim.floor_count());
    log_population_armament(ctx.pool);
}

void load_floor_initial(SaveBridgeCtx& ctx, LiftRideState& lift, int floorNo,
                        bool applyCliPose) {
    game::NpcId playerId = game::kInvalidNpc;
    game::LoadResult start = ctx.streamer.ensure_loaded(
        ctx.stack, ctx.registry, ctx.reg, ctx.pool, floorNo, playerId);
    ctx.player = start.player;
    ctx.currentFloor = floorNo;
    ctx.currentSpec = spec_for_floor(floorNo);
    crash_log_set_floor_seed(
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
    if (ctx.player != entt::null) {
        game::pult_from_look(
            ctx.reg, ctx.player,
            steer_frame_of(
                &ctx.stack.layer(ctx.reg.get<const Transform>(ctx.player).layer)
                     .gravity()));
        if (applyCliPose && ctx.hasCustomPos)
            ctx.reg.get<Transform>(ctx.player).pos = ctx.customPos;
        if (applyCliPose && ctx.hasCustomAng) {
            auto& cam = ctx.reg.get<Controller>(ctx.player);
            cam.yaw = ctx.customYaw;
            cam.pitch = ctx.customPitch;
        }
        const LayerId l0 = ctx.reg.get<const Transform>(ctx.player).layer;
        arrive_settle(ctx, lift, l0, 0);
        game::rooms_supply_rebuild(ctx.floorRooms, ctx.reg, l0);
        report_floor_places(ctx.reg, ctx.floorRooms, l0, ctx.currentFloor);
        game::floor_declare_doors(
            ctx.doors, ctx.currentFloor, *spec_for_floor(ctx.currentFloor),
            ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
        if (!lift.arrivedRestored) dress_lift_portals(ctx, l0);
        begin_floor_nav(ctx.stack.layer(l0), ctx.currentFloor, ctx.nav,
                        ctx.lightBridge, ctx.prof.frameMark, &ctx.floorRooms,
                        &ctx.doors, false,
                        ctx.floorNetwork.empty() ? nullptr : &ctx.floorNetwork);
        game::ai_init(ctx.reg, l0);
        if (ctx.propPass.ready()) {
            ctx.particleBridge.merge_ecs_prop_meshes(
                ctx.reg, l0, ctx.propPass,
                ctx.streamer.antourage_at_layer(ctx.registry, l0),
                &ctx.dripEmitters);
            ctx.particleBridge.upload_wires(
                ctx.verletPass,
                ctx.streamer.antourage_at_layer(ctx.registry, l0));
            ctx.particleBridge.upload_cloths(
                ctx.verletPass,
                ctx.streamer.antourage_at_layer(ctx.registry, l0));
        }
    }
}

// keep=false — этаж уходит: его клетки чужому этажу кадра не отдаём
void sync_seam(SaveBridgeCtx& ctx, LayerId layer, bool keep) {
    if (!ctx.mediumPass.ready() || layer == kInvalidLayer) return;
    World& w = ctx.stack.layer(layer);
    if (!ctx.voxelMirror.holds(w) || ctx.voxelMirror.entry_upload_pending())
        return;
    if (!ctx.mediumPass.sync_world(
            w, ctx.voxelMirror, &ctx.seamSyncMasks,
            game::kMatMobileEmitterAny ? &ctx.seamSyncPages : nullptr,
            ctx.lightBridge.mobileEmitterField.mat.size() == kMacroCells
                ? ctx.lightBridge.mobileEmitterField.mat.data()
                : nullptr)) {
        std::fprintf(stderr, "[medium] сбор шва НЕ закрыт — файл этажа "
                             "может отстать от автомата\n");
    }
    if (!keep) {
        ctx.seamSyncMasks.clear();
        ctx.seamSyncPages.clear();
    }
}

bool watch_mode_enabled() {
    // ENV сильнее настроек; без ENV режим живёт в UiConfig и меняется на ходу.
    static const bool envSet = [] {
        return std::getenv("GIGA_FREE_SAVE") != nullptr ||
               std::getenv("GIGA_WATCH_MODE") != nullptr;
    }();
    if (envSet) {
        static const bool enabled = [] {
            if (const char* freeSave = std::getenv("GIGA_FREE_SAVE")) {
                if (std::atol(freeSave) != 0) return false;
            }
            if (const char* wm = std::getenv("GIGA_WATCH_MODE")) {
                return std::atol(wm) != 0;
            }
            return true;
        }();
        return enabled;
    }
    return ui_runtime_config().watchMode;
}

bool save_run_now(SaveBridgeCtx& ctx, LiftRideState& lift,
                  AutosaveReason reason) {
    lift.rideAutosaveArmed = false;
    const auto tFill0 = std::chrono::steady_clock::now();
    if (!fill_run_state(ctx)) return false;
    const LayerId pl = ctx.reg.get<const Transform>(ctx.player).layer;
    sync_seam(ctx, pl, true);
    const auto tFill1 = std::chrono::steady_clock::now();

    std::vector<std::uint8_t> runBytes;
    if (reason == AutosaveReason::CleanExit ||
        reason == AutosaveReason::Manual) {
        game::save_write(ctx.runState, runBytes);
    }

    if (reason == AutosaveReason::CleanExit) {
        (void)slot_write_clean_exit(ctx.floorIo.saveSlot, runBytes);
        const bool hasRun = slot_occupied(ctx.floorIo.saveSlot);
        SlotMetaInfo prevMeta{};
        const bool hasMeta = slot_read_meta(ctx.floorIo.saveSlot, prevMeta);
        const bool manualProtected =
            hasMeta && std::strcmp(prevMeta.reason, "manual") == 0;
        const bool criticallyHurt =
            ctx.runState.player.maxHp > 0 &&
            static_cast<int>(ctx.runState.player.hp) * 100 <=
                static_cast<int>(ctx.runState.player.maxHp) * 35;
        const bool sheltered = player_is_sheltered_now(ctx);
        const bool underSamosbor =
            static_cast<game::SamosborPhase>(ctx.samosbor.phase) ==
                game::SamosborPhase::Active &&
            !sheltered;
        const bool unsafeCorridor = !is_safe_hub_floor(ctx) && !sheltered;
        if (hasRun && (manualProtected || criticallyHurt || underSamosbor ||
                       unsafeCorridor)) {
            std::fprintf(
                stderr,
                "[save] CleanExit записан в clean_exit.sav; основной run.sav "
                "слота %d защищён (manual=%d hurt=%d samosbor=%d unsafe=%d)\n",
                ctx.floorIo.saveSlot, manualProtected ? 1 : 0,
                criticallyHurt ? 1 : 0, underSamosbor ? 1 : 0,
                unsafeCorridor ? 1 : 0);
            crash_log_breadcrumb("save", "clean_exit_guarded");
            return true;
        }
    }

    {
        game::FloorEntityState ents;
        game::gather_floor_entities(ctx.reg, pl, ctx.currentFloor, ents,
                                    &ctx.floorRooms);
        const auto tGather = std::chrono::steady_clock::now();
        std::fprintf(stderr, "[save] run: fill %.0f | gather %.0f ms\n",
                     elapsed_ms(tFill0, tFill1), elapsed_ms(tFill1, tGather));
        if (!ctx.floorIo.write_floor_file(ctx.stack.layer(pl), ctx.currentFloor,
                                          ents,
                                          module_key_for(ctx, ctx.currentFloor)))
            return false;
    }
    const bool ok = ctx.floorIo.commit_run(ctx.runState);
    if (ok) {
        const char* metaTag = reason == AutosaveReason::Manual
                                  ? "manual"
                                  : autosave_reason_tag(reason);
        if (reason == AutosaveReason::Manual && !runBytes.empty()) {
            (void)slot_backup_quicksave(ctx.floorIo.saveSlot, runBytes);
        }
        (void)slot_write_meta(ctx.floorIo.saveSlot,
                              build_slot_meta(ctx, ctx.runState, metaTag));
        crash_log_breadcrumb("save", autosave_reason_tag(reason));
    }
    return ok;
}

void land_armed_autosave(SaveBridgeCtx& ctx, LiftRideState& lift) {
    // Недолетевший автосейв прошлой поездки ложится до записи этажа: иначе снимок встретит этаж новее себя
    if (!lift.rideAutosaveArmed) return;
    lift.rideAutosaveArmed = false;
    if (lift.rideAutosaveSnap.player.hp <= 0) return;
    (void)ctx.floorIo.flush_floor_write();
    if (ctx.floorIo.commit_run(lift.rideAutosaveSnap)) {
        (void)slot_write_meta(
            ctx.floorIo.saveSlot,
            build_slot_meta(ctx, lift.rideAutosaveSnap, "lift_arrival"));
        crash_log_breadcrumb("save", "lift_arrival_leave");
    } else {
        std::fprintf(stderr, "[save] ride autosave at leave FAILED\n");
    }
}

void leave_current_floor(SaveBridgeCtx& ctx, LiftRideState& lift,
                         LayerId leaveLayer) {
    land_armed_autosave(ctx, lift);
    sync_seam(ctx, leaveLayer, false);
    {
        game::FloorEntityState ents;
        game::gather_floor_entities(ctx.reg, leaveLayer, ctx.currentFloor, ents,
                                    &ctx.floorRooms);
        (void)ctx.floorIo.write_floor_file_async(
            ctx.stack.layer(leaveLayer), ctx.currentFloor, std::move(ents),
            module_key_for(ctx, ctx.currentFloor));
    }
    ctx.nav.forget_live_graph();
}

bool arrive_after_ride(SaveBridgeCtx& ctx, LiftRideState& lift,
                       game::RideResult ride, int landHub, bool refreshed) {
    const auto t0 = std::chrono::steady_clock::now();
    const LayerId nl = arrive_head(ctx, ride, landHub);
    if (nl == kInvalidLayer) return false;
    const auto t1 = std::chrono::steady_clock::now();
    if (!refreshed) arrive_refresh(ctx, lift, nl);
    const auto t2 = std::chrono::steady_clock::now();
    arrive_doors_nav(ctx, lift, nl);
    const auto t3 = std::chrono::steady_clock::now();
    arrive_upload(ctx, lift, nl);
    if (ctx.reg.valid(ctx.player) && lift.phase == LiftRide::Idle) {
        const Transform& at = ctx.reg.get<const Transform>(ctx.player);
        const int hub = game::fast_hub_at(
            wrap_macro(static_cast<int>(at.pos.x / kCellSize)),
            wrap_macro(static_cast<int>(at.pos.y / kCellSize)));
        if (hub >= 0) {
            lift.phase = LiftRide::WaitFresh;
            lift.fromFloor = ctx.currentFloor;
            lift.dstFloor = ctx.currentFloor;
            lift.hub = hub;
            lift.t0 = ctx.simTick;
        }
    }
    const auto t4 = std::chrono::steady_clock::now();
    std::fprintf(stderr,
                 "[lift] arrive %d: %.0f ms (sync, one frame) = head %.0f "
                 "+ refresh %.0f + doors+nav %.0f + upload %.0f\n",
                 ctx.currentFloor, elapsed_ms(t0, t4), elapsed_ms(t0, t1),
                 elapsed_ms(t1, t2), elapsed_ms(t2, t3), elapsed_ms(t3, t4));
    crash_log_breadcrumb("lift", "arrive_after_ride");
    return true;
}

bool do_ride(SaveBridgeCtx& ctx, LiftRideState& lift, int target, int landHub) {
    if (target == ctx.currentFloor ||
        ctx.registry.module_at(target) == game::kInvalidModule) {
        return false;
    }
    char loadMsg[96];
    std::snprintf(loadMsg, sizeof loadMsg, "ПЕРЕХОД НА ЭТАЖ %d...", target);
    draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand,
                       loadMsg, 0.45f);
    const game::NpcRef* doNr =
        ctx.reg.valid(ctx.player)
            ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
            : nullptr;
    game::NpcId pid = doNr ? doNr->id : game::kInvalidNpc;
    ctx.streamer.ensure_loaded(ctx.stack, ctx.registry, ctx.reg, ctx.pool,
                               target, pid);
    const game::RideResult ride = lift_swap(ctx, lift, target, landHub);
    if (!ride.moved) {
        ctx.streamer.keep_only(ctx.stack, ctx.registry, ctx.reg, ctx.pool,
                               ctx.currentFloor);
        return false;
    }
    return arrive_after_ride(ctx, lift, ride, landHub, true);
}

bool start_lift_ride(SaveBridgeCtx& ctx, LiftRideState& lift, int dst, int hub,
                     bool deferFallback) {
    if (lift.phase != LiftRide::Idle) return false;
    if (hub >= 0 && ctx.activeLayer != kInvalidLayer &&
        ctx.reg.valid(ctx.player)) {
        const game::CabinCell fromCabin = game::ride_from_cell(
            ctx.reg, ctx.player, hub,
            lift_cabin_coord(ctx.streamer, ctx.registry, ctx.currentFloor, hub),
            steer_frame_of(&ctx.stack.layer(ctx.activeLayer).gravity()));
        if (!game::elevator_cabin_powered(ctx.nav.network(), fromCabin,
                                          ctx.simTick)) {
            if (ctx.deedNote && ctx.deedNoteCap > 0)
                std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                              "Лифт обесточен — проверьте щиток");
            ctx.deedNoteAt = ctx.simTick;
            if (ctx.elevDiagLine && ctx.elevDiagLineCap > 0)
                std::snprintf(ctx.elevDiagLine, ctx.elevDiagLineCap,
                              "Лифт обесточен — проверьте щиток");
            ctx.elevDiagAt = ctx.simTick;
            std::fprintf(stderr,
                         "[lift] отказ %d -> %d (хаб %d): кабина обесточена\n",
                         ctx.currentFloor, dst, hub);
            return false;
        }
    }
    std::function<void()> job;
    if (!ctx.streamer.prebuild_begin(ctx.stack, ctx.registry, dst, job)) {
        if (deferFallback) {
            ctx.pendingTeleport = dst;
            ctx.pendingLandHub = hub;
            return true;
        }
        return do_ride(ctx, lift, dst, hub);
    }
    (void)ctx.floorIo.flush_floor_write();
    if (hub >= 0 && hub < 4 && ctx.doors.lift[hub] != game::kNoPortal) {
        game::door_close(ctx.stack.layer(ctx.activeLayer),
                         ctx.doors.list[ctx.doors.lift[hub]], ctx.reg,
                         ctx.activeLayer, ctx.doorDirty);
    }
    ctx.nav.start_prebuild(std::move(job));
    lift.phase = LiftRide::Prebuilding;
    lift.fromFloor = ctx.currentFloor;
    lift.dstFloor = dst;
    lift.hub = hub;
    lift.t0 = ctx.simTick;
    crash_log_set_context(ctx.currentFloor, ctx.simTick, ctx.floorIo.saveSlot,
                          "lift");
    crash_log_breadcrumb("lift", "start_lift_ride");
    return true;
}

namespace {

std::uint32_t roll_world_seed(const SaveBridgeCtx& ctx) {
    if (ctx.hasCliSeed) return ctx.cliSeed;
    const std::uint64_t t = static_cast<std::uint64_t>(
        std::chrono::system_clock::now().time_since_epoch().count());
    return hash_u32(static_cast<std::uint32_t>(t) ^
                    hash_u32(static_cast<std::uint32_t>(t >> 32)));
}

} // namespace

void reset_to_new_run(SaveBridgeCtx& ctx, LiftRideState& lift, bool wipeSlot,
                      bool enterPlaying) {
    draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand,
                       "СБРОС СЕКТОРА И ЗАГРУЗКА НОВОГО ЗАБЕГА...", 0.30f);
    ctx.nav.cancel();
    while (ctx.nav.baking()) {
        ctx.nav.step(ctx.simTick);
        SDL_Delay(2);
    }
    if (lift.phase != LiftRide::Idle) {
        (void)ctx.nav.take_prebuilt();
        ctx.streamer.prebuild_cancel();
        lift.phase = LiftRide::Idle;
        lift.swapLayer = kInvalidLayer;
    }
    lift.rideAutosaveArmed = false;
    (void)ctx.floorIo.flush_floor_write();
    ctx.floorIo.flush_light_vis_store();
    ctx.floorIo.clear_pending_restore();
    if (wipeSlot) {
        char dir[1024];
        ctx.floorIo.slot_dir_path(dir, sizeof dir, ctx.floorIo.saveSlot);
        std::error_code ec;
        std::filesystem::remove_all(fs_path_from_utf8(dir), ec);
    }
    if (slot_recover(ctx.floorIo.saveSlot)) {
        if (wipeSlot || enterPlaying || !slot_occupied(ctx.floorIo.saveSlot))
            (void)slot_new_run(ctx.floorIo.saveSlot);
    }
    ctx.itemInstances.rows.clear();
    ctx.desires.rows.clear();
    ctx.streamer.unload(ctx.stack, ctx.registry, ctx.reg, ctx.pool,
                        ctx.currentFloor);
    ctx.reg.clear();
    ctx.pool.init();
    ctx.pool.set_recycling(true);
    ctx.macroSim.init();
    ctx.macroStats = game::MacroStats{};
    ctx.factionRel = game::kBaseFactionMatrix;
    ctx.relTick = game::RelationTick{};
    ctx.boiWindow = game::BoiTally{};
    ctx.bus.init();
    ctx.chron.init();
    game::noise_clear(ctx.noiseField);
    stop_spatial_audio(ctx);
    ctx.stack = LevelStack{};
    ctx.registry = game::FloorRegistry{};
    ctx.streamer = game::FloorStreamer{};
    if (wipeSlot) ctx.passport.seed = roll_world_seed(ctx);
    register_and_seed_modules(ctx);

    ctx.currentFloor = ctx.startFloor;
    ctx.runState = game::SaveState{};
    game::set_death_mode(ctx.ledger,
                         game::death_mode_from_int(ui_runtime_config().deathMode));
    game::set_run_dead(ctx.ledger, false);
    ctx.ledger.deathCount = 0u;
    game::record_floor(ctx.ledger, ctx.currentFloor);
    ctx.simTick = 0;
    ctx.simAccum = 0.0f;
    ctx.samosbor = game::SamosborState{};
    game::samosbor_sync_floor(
        ctx.samosbor,
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor),
        ctx.currentFloor, ctx.simTick);
    ctx.triggers.init();
    ctx.triggers.set_floor(
        static_cast<std::int16_t>(ctx.currentFloor),
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor),
        ctx.simTick);
    ctx.samosborCycles = 0;
    ctx.samosborDamage = 0;
    ctx.fastTravel = game::FastTravelState{};
    ctx.fastTravel.unlock(ctx.startFloor);
    game::craft_init(ctx.crafting);
    ctx.kills = 0;
    ctx.deaths = 0;
    ctx.playerDeaths = 0;
    ctx.lastPlayerDeathCause = DeathScreenCause::Unknown;
    ctx.reincarnateWanted = false;
    ctx.runStartAutosaveWanted = false;
    ctx.samosborAutosaveWanted = false;
    ctx.pauseMenuReturnWanted = false;
    ctx.activeLayer = kInvalidLayer;
    ctx.floorNetwork.clear();
    ctx.containerTake = 0;
    ctx.meleeHits = 0;
    ctx.crowdDead = 0;
    ctx.crafted = 0;
    ctx.scrapped = 0;
    ctx.recipesLearned = 0;
    ctx.needsHpLost = 0;
    if (ctx.saveLine && ctx.saveLineCap > 0) ctx.saveLine[0] = '\0';
    ctx.saveLineAt = 0;
    clear_transient_ui_and_world(ctx, lift);
    ctx.loadWanted = false;

    load_floor_initial(ctx, lift, ctx.startFloor, false);
    if (ctx.reg.valid(ctx.player)) {
        ctx.activeLayer = ctx.reg.get<const Transform>(ctx.player).layer;
        diffusion_driver_on_floor_built(
            ctx.diffusionDriver, ctx.stack.layer(ctx.activeLayer),
            ctx.activeLayer);
        draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand,
                           "СИНХРОНИЗАЦИЯ ВОКСЕЛЬНОЙ МАТРИЦЫ...", 0.85f);
        ctx.voxelMirror.upload_all(ctx.stack.layer(ctx.activeLayer));
        if (ctx.mirrorVerify)
            ctx.voxelMirror.verify(ctx.stack.layer(ctx.activeLayer));
    }
    ctx.lastCamMat = CameraMatrices{};
    if (enterPlaying) {
        menu_start_playing(ctx);
        if (!ctx.autoStand && !ctx.shotPath) ctx.runStartAutosaveWanted = true;
    } else {
        ctx.shell.screen = AppScreen::Menu;
        ctx.shell.menuPage = 0;
        ctx.shell.settingsTab = nullptr;
        sync_mouse_capture(ctx.input, ctx.window, false);
        crash_log_set_context(ctx.currentFloor, ctx.simTick,
                              ctx.floorIo.saveSlot, "menu");
    }
}

void perform_load_run(SaveBridgeCtx& ctx, LiftRideState& lift) {
    (void)ctx.floorIo.flush_floor_write();
    ctx.floorIo.flush_light_vis_store();
    ctx.loadWanted = false;
    if ((ctx.shell.screen == AppScreen::Playing ||
         ctx.shell.screen == AppScreen::Pause ||
         ctx.shell.screen == AppScreen::RunOver) &&
        game::death_mode(ctx.ledger) == game::DeathMode::IronMan) {
        if (ctx.saveLine && ctx.saveLineCap > 0)
            std::snprintf(ctx.saveLine, ctx.saveLineCap,
                          "откат запрещён в режиме «Одна жизнь»");
        if (ctx.deedNote && ctx.deedNoteCap > 0)
            std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                          "Откат запрещён в режиме «Одна жизнь»");
        ctx.saveLineAt = ctx.simTick;
        ctx.deedNoteAt = ctx.simTick;
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine ? ctx.saveLine : "");
        return;
    }
    if (!slot_recover(ctx.floorIo.saveSlot)) {
        if (ctx.saveLine && ctx.saveLineCap > 0)
            std::snprintf(ctx.saveLine, ctx.saveLineCap,
                          "загрузка отклонена: снимок слота не дописан (диск)");
        ctx.saveLineAt = ctx.simTick;
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine ? ctx.saveLine : "");
        return;
    }

    {
        SlotMetaInfo preMeta{};
        if (slot_read_meta(ctx.floorIo.saveSlot, preMeta) && preMeta.valid &&
            preMeta.runDead) {
            if (ctx.saveLine && ctx.saveLineCap > 0)
                std::snprintf(ctx.saveLine, ctx.saveLineCap,
                              "загрузка отклонена: забег закрыт (режим «Одна жизнь»)");
            ctx.saveLineAt = ctx.simTick;
            std::fprintf(stderr, "[load] %s\n", ctx.saveLine ? ctx.saveLine : "");
            return;
        }
    }

    char runPath[1024];
    ctx.floorIo.run_save_path(runPath, sizeof runPath);
    game::SaveState in;
    game::SaveError err = game::SaveError::None;
    const char* loadedFallbackTag = nullptr;
    bool readOk = FloorIoState::read_run(in, runPath, err);
    if (!readOk) {
        const std::string qsBak = slot_quicksave_backup_path(ctx.floorIo.saveSlot);
        const std::string prevBak = slot_prev_run_path(ctx.floorIo.saveSlot);
        const std::string exitBak = slot_clean_exit_path(ctx.floorIo.saveSlot);
        struct FallbackCand {
            const char* path;
            const char* tag;
        };
        const FallbackCand cands[] = {
            {qsBak.c_str(), "quicksave.sav.bak"},
            {prevBak.c_str(), "run.sav.prev"},
            {exitBak.c_str(), "clean_exit.sav"},
        };
        for (const FallbackCand& c : cands) {
            game::SaveError bakErr = game::SaveError::None;
            game::SaveState bakIn;
            if (FloorIoState::read_run(bakIn, c.path, bakErr)) {
                in = std::move(bakIn);
                readOk = true;
                loadedFallbackTag = c.tag;
                std::fprintf(
                    stderr,
                    "[load] ВНИМАНИЕ: основной %s недоступен (%s), слот %d "
                    "восстановлен из резервной копии %s\n",
                    runPath, game::save_error_text(err), ctx.floorIo.saveSlot,
                    c.tag);
                break;
            }
        }
    }
    if (!readOk) {
        if (ctx.saveLine && ctx.saveLineCap > 0) {
            if (err == game::SaveError::None)
                std::snprintf(ctx.saveLine, ctx.saveLineCap,
                              "нет файла сохранения (%s)", runPath);
            else
                std::snprintf(ctx.saveLine, ctx.saveLineCap,
                              "загрузка отклонена: %s",
                              game::save_error_text(err));
        }
        ctx.saveLineAt = ctx.simTick;
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine ? ctx.saveLine : "");
        return;
    }
    if (game::run_dead(in.ledger)) {
        if (ctx.saveLine && ctx.saveLineCap > 0)
            std::snprintf(ctx.saveLine, ctx.saveLineCap,
                          "загрузка отклонена: забег закрыт (режим «Одна жизнь»)");
        ctx.saveLineAt = ctx.simTick;
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine ? ctx.saveLine : "");
        return;
    }
    if (!spec_for_floor(in.player.floorNumber)) {
        if (ctx.saveLine && ctx.saveLineCap > 0)
            std::snprintf(ctx.saveLine, ctx.saveLineCap,
                          "загрузка отклонена: этаж %d не зарегистрирован",
                          in.player.floorNumber);
        ctx.saveLineAt = ctx.simTick;
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine ? ctx.saveLine : "");
        return;
    }
    ctx.nav.cancel();
    while (ctx.nav.baking()) {
        ctx.nav.step(ctx.simTick);
        SDL_Delay(2);
    }
    if (lift.phase != LiftRide::Idle) {
        (void)ctx.nav.take_prebuilt();
        ctx.streamer.prebuild_cancel();
        lift.phase = LiftRide::Idle;
        lift.swapLayer = kInvalidLayer;
        ctx.floorIo.clear_pending_restore();
    }
    (void)slot_continue(ctx.floorIo.saveSlot);
    ctx.itemInstances.rows = in.instances;
    ctx.desires.rows = in.desires;
    clear_transient_ui_and_world(ctx, lift);

    ctx.runState = in;
    mask_churn_report(ctx.prof.maskChurn, ctx.prof.maskChurnFloor);
    ctx.bus.clear();
    ctx.simTick = ctx.runState.passport.tick;
    const int savedFloor = ctx.runState.player.floorNumber;
    const vec3 savedPos = ctx.runState.player.pos;
    const vec3 savedLook = ctx.runState.player.look;
    std::uint8_t scx = 0, scy = 0, scz = 0;
    game::macro_cell_of(savedPos, scx, scy, scz);

    ctx.streamer.keep_only(ctx.stack, ctx.registry, ctx.reg, ctx.pool,
                           ctx.currentFloor);
    ctx.streamer.unload(ctx.stack, ctx.registry, ctx.reg, ctx.pool,
                        ctx.currentFloor);
    if (ctx.runState.passport.seed != ctx.passport.seed) {
        ctx.passport.seed = ctx.runState.passport.seed;
        ctx.stack = LevelStack{};
        ctx.registry = game::FloorRegistry{};
        ctx.streamer = game::FloorStreamer{};
        register_and_seed_modules(ctx);
    }
    ctx.pool.init();
    if (!ctx.runState.poolBlob.empty() &&
        ctx.pool.load_rows(ctx.runState.poolBlob.data(),
                           ctx.runState.poolBlob.size())) {
        if (!ctx.runState.macroBlob.empty() &&
            !ctx.macroSim.load_state(ctx.runState.macroBlob.data(),
                                     ctx.runState.macroBlob.size())) {
            std::fprintf(stderr, "[load] macro blob refused; clock restarts\n");
        }
        ctx.macroSim.set_floors_from(ctx.registry);
        ctx.factionRel = ctx.runState.factions;
    } else {
        std::fprintf(stderr, "[load] pool blob refused; reseeding society\n");
        ctx.streamer.seed_all_modules(ctx.pool);
        ctx.itemInstances.rows.clear();
        ctx.desires.rows.clear();
    }
    game::NpcId pid = game::kInvalidNpc;
    for (game::NpcId i = 0; i < ctx.pool.count(); ++i) {
        if (ctx.pool.is_player(i) && ctx.pool.alive(i)) {
            pid = i;
            break;
        }
    }
    draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand,
                       "ЗАГРУЗКА СОХРАНЕНИЯ: ГЕНЕРАЦИЯ ЭТАЖА...", 0.25f);
    const game::LoadResult lr = ctx.streamer.ensure_loaded(
        ctx.stack, ctx.registry, ctx.reg, ctx.pool, savedFloor, pid);
    ctx.currentFloor = savedFloor;
    ctx.currentSpec = spec_for_floor(ctx.currentFloor);
    const LayerId nl = lr.layer;
    ctx.activeLayer = nl;
    ctx.player = pid != game::kInvalidNpc
                     ? game::embody_as_player(ctx.reg, ctx.pool, pid, nl)
                     : lr.player;
    if (pid != game::kInvalidNpc) {
        ctx.streamer.add_body(ctx.registry, savedFloor, ctx.player);
        game::apply_player_snapshot(ctx.pool, pid, ctx.runState.player);
        ctx.reg.emplace_or_replace<game::Equipped>(ctx.player,
                                                   ctx.runState.player.eq);
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
    }
    ctx.crafting = ctx.runState.craft;
    ctx.kills = ctx.runState.kills;
    ctx.samosborCycles = 0;
    ctx.samosborDamage = 0;
    ctx.deaths = 0;
    ctx.playerDeaths = ctx.ledger.deathCount;
    ctx.lastPlayerDeathCause = DeathScreenCause::Unknown;
    ctx.containerTake = 0;
    ctx.meleeHits = 0;
    ctx.crowdDead = 0;
    ctx.crafted = 0;
    ctx.scrapped = 0;
    ctx.recipesLearned = 0;
    ctx.needsHpLost = 0;
    {
        SlotMetaInfo loadedMeta{};
        if (slot_read_meta(ctx.floorIo.saveSlot, loadedMeta) &&
            loadedMeta.simTick == ctx.runState.passport.tick) {
            ctx.samosborCycles = loadedMeta.samosborCycles;
        }
    }
    game::record_floor(ctx.ledger, ctx.currentFloor);
    crash_log_set_floor_seed(
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
    if (ctx.reg.valid(ctx.player)) {
        if (ctx.runState.hasRanged)
            ctx.reg.emplace_or_replace<game::PlayerRanged>(ctx.player,
                                                           ctx.runState.ranged);
        else if (ctx.reg.all_of<game::PlayerRanged>(ctx.player))
            ctx.reg.remove<game::PlayerRanged>(ctx.player);
        if (ctx.runState.kills != 0u)
            ctx.reg.emplace_or_replace<game::PlayerMelee>(
                ctx.player, game::PlayerMelee{ctx.runState.kills});
        else if (ctx.reg.all_of<game::PlayerMelee>(ctx.player))
            ctx.reg.remove<game::PlayerMelee>(ctx.player);
        if (game::acting_open(ctx.runState.acting, ctx.simTick))
            ctx.reg.emplace_or_replace<game::Acting>(ctx.player,
                                                     ctx.runState.acting);
        else if (ctx.reg.all_of<game::Acting>(ctx.player))
            ctx.reg.remove<game::Acting>(ctx.player);
    }
    if (ctx.reg.valid(ctx.player) &&
        game::effects_any(ctx.runState.effects, ctx.simTick)) {
        game::effect_restore(ctx.reg, ctx.player, ctx.runState.effects,
                             ctx.simTick);
    }
    ctx.samosbor = ctx.runState.samosbor;
    ctx.fastTravel = ctx.runState.fastTravel;
    // Журнал повторов — вторая правда сейва (В1): восстановить до рождения
    // строк этажа, чтобы прожитые once-строки не выстрелили заново
    if (!ctx.triggers.load_journal(ctx.runState.triggerJournal.data(),
                                   ctx.runState.triggerJournal.size())) {
        std::fprintf(stderr,
                     "[load] журнал триггеров отвергнут (%zu строк) — строки "
                     "помнят заново\n",
                     ctx.runState.triggerJournal.size());
    }
    if (!ctx.chron.load_facts(ctx.runState.facts.data(),
                              ctx.runState.facts.size())) {
        std::fprintf(stderr,
                     "[load] летопись отвергнута (%zu фактов, порядок seq "
                     "не возрастает) — мир начинает помнить заново\n",
                     ctx.runState.facts.size());
        ctx.chron.init();
    }
    game::noise_clear(ctx.noiseField);
    stop_spatial_audio(ctx);
    // Строки этажа рождаются и здесь: сейв вернул журнал повторов, дефолтные
    // самосборные строки от floorSeed отмечают прожитые границы в журнале
    ctx.triggers.set_floor(
        static_cast<std::int16_t>(ctx.currentFloor),
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor),
        ctx.simTick);
    game::rooms_declare(
        ctx.floorRooms, ctx.currentFloor, *spec_for_floor(ctx.currentFloor),
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
    game::rooms_bake_anchors(ctx.floorRooms, ctx.stack.layer(nl));
    arrive_settle(ctx, lift, nl, ctx.simTick);
    diffusion_driver_on_floor_built(ctx.diffusionDriver, ctx.stack.layer(nl),
                                    nl);
    game::rooms_supply_rebuild(ctx.floorRooms, ctx.reg, nl);
    report_floor_places(ctx.reg, ctx.floorRooms, nl, ctx.currentFloor);
    game::floor_declare_doors(
        ctx.doors, ctx.currentFloor, *spec_for_floor(ctx.currentFloor),
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
    if (!lift.arrivedRestored) dress_lift_portals(ctx, nl);
    draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand,
                       "ЗАГРУЗКА СОХРАНЕНИЯ: НАВИГАЦИЯ И СВЕТ...", 0.60f);
    begin_floor_nav(ctx.stack.layer(nl), ctx.currentFloor, ctx.nav,
                    ctx.lightBridge, ctx.prof.frameMark, &ctx.floorRooms,
                    &ctx.doors, false,
                    ctx.floorNetwork.empty() ? nullptr : &ctx.floorNetwork);
    draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand,
                       "ЗАГРУЗКА СОХРАНЕНИЯ: ЗЕРКАЛО ВОКСЕЛЕЙ...", 0.85f);
    if (ctx.propPass.ready()) {
        ctx.particleBridge.merge_ecs_prop_meshes(
            ctx.reg, nl, ctx.propPass,
            ctx.streamer.antourage_at_layer(ctx.registry, nl),
            &ctx.dripEmitters);
        ctx.particleBridge.upload_wires(
            ctx.verletPass, ctx.streamer.antourage_at_layer(ctx.registry, nl));
        ctx.particleBridge.upload_cloths(
            ctx.verletPass, ctx.streamer.antourage_at_layer(ctx.registry, nl));
    }
    ctx.voxelMirror.upload_all(ctx.stack.layer(nl));
    if (ctx.mirrorVerify) ctx.voxelMirror.verify(ctx.stack.layer(nl));

    game::PlacedCell placed{};
    if (ctx.reg.valid(ctx.player)) {
        placed = game::place_body_at(ctx.reg, ctx.stack.layer(nl), ctx.player,
                                     savedPos);
        ctx.reg.emplace_or_replace<Look>(ctx.player, Look{savedLook});
        game::pult_from_look(ctx.reg, ctx.player,
                             steer_frame_of(&ctx.stack.layer(nl).gravity()));
        const vec3& lp = ctx.reg.get<const Transform>(ctx.player).pos;
        const Controller& lc = ctx.reg.get<const Controller>(ctx.player);
        std::fprintf(
            stderr, "[load] тело @%.2f,%.2f,%.2f, взгляд yaw %.3f pitch %.3f\n",
            static_cast<double>(lp.x), static_cast<double>(lp.y),
            static_cast<double>(lp.z), static_cast<double>(lc.yaw),
            static_cast<double>(lc.pitch));
    }
    if (ctx.saveLine && ctx.saveLineCap > 0) {
        if (!placed.ok) {
            std::snprintf(ctx.saveLine, ctx.saveLineCap,
                          "загружено, этаж %d; размещение не удалось%s",
                          ctx.currentFloor,
                          lift.arrivedRestored ? " (этаж восстановлен)" : "");
        } else {
            std::snprintf(
                ctx.saveLine, ctx.saveLineCap,
                "загружено%s: этаж %d @%u,%u,%u, %d руб. на счёте, %u живых",
                loadedFallbackTag ? " (из резерва)" : "",
                ctx.currentFloor, static_cast<unsigned>(scx),
                static_cast<unsigned>(scy), static_cast<unsigned>(scz),
                camera_account(ctx.reg, ctx.pool, ctx.player),
                static_cast<unsigned>(ctx.pool.alive()));
        }
    }
    ctx.saveLineAt = ctx.simTick;
    std::fprintf(
        stderr,
        "[load] %s; тик %llu, фаза света %d; "
        "экземпляров предметов %zu из %u; желаний %zu (заказчик жив у %zu)\n",
        ctx.saveLine ? ctx.saveLine : "",
        static_cast<unsigned long long>(ctx.simTick),
        game::light_phase(ctx.simTick), ctx.itemInstances.rows.size(),
        game::kItemInstanceCap, ctx.desires.rows.size(),
        static_cast<std::size_t>(std::count_if(
            ctx.desires.rows.begin(), ctx.desires.rows.end(),
            [&](const game::Desire& d) {
                return ctx.pool.handle_valid(d.customer);
            })));
    crash_log_breadcrumb("save", "load_run");
    if (ctx.shell.screen != AppScreen::Playing) menu_start_playing(ctx);
}

void handle_player_death(SaveBridgeCtx& ctx, LiftRideState& lift,
                         const PlayerDeathInfo& info) {
    (void)game::chronicle_record_host_death(
        ctx.chron, ctx.simTick, info.prevNpcHandle, info.killerHandle,
        static_cast<std::int16_t>(ctx.currentFloor), info.deathRoom);
    game::record_host_death(ctx.ledger);
    ctx.playerDeaths = ctx.ledger.deathCount;
    ctx.reincarnateWanted = false;

    ctx.nav.cancel();
    if (lift.phase != LiftRide::Idle) {
        while (ctx.nav.baking()) {
            ctx.nav.step(ctx.simTick);
            SDL_Delay(2);
        }
        (void)ctx.nav.take_prebuilt();
        ctx.streamer.prebuild_cancel();
        lift.phase = LiftRide::Idle;
        lift.swapLayer = kInvalidLayer;
        ctx.floorIo.clear_pending_restore();
    }
    ctx.samosborAutosaveWanted = false;
    ctx.runStartAutosaveWanted = false;
    clear_transient_ui_and_world(ctx, lift);

    const game::DeathMode mode = game::death_mode(ctx.ledger);
    DeathSummary ds{};
    ds.mode = mode;
    ds.cause = ctx.lastPlayerDeathCause;
    ds.floor = ctx.currentFloor;
    ds.deepestFloor = ctx.ledger.deepestFloor;
    ds.deepestBand = ctx.ledger.deepestBand;
    ds.accountRub = info.accountRub;
    ds.kills = ctx.kills;
    ds.playerDeaths = ctx.ledger.deathCount;
    ds.containerTake = ctx.containerTake;
    ds.survivedTicks = ctx.simTick;
    ds.prevNpcId = info.prevNpcId;
    std::snprintf(ds.prevName, sizeof ds.prevName, "%s", info.prevName);

    if (mode == game::DeathMode::Reincarnate) {
        const std::uint32_t runSeed =
            ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor) ^
            static_cast<std::uint32_t>(ctx.simTick);
        const World* activeW =
            (ctx.activeLayer != kInvalidLayer && ctx.stack.valid(ctx.activeLayer))
                ? &ctx.stack.layer(ctx.activeLayer)
                : nullptr;
        const game::ReincarnatePick pick = game::reincarnate_pick_host(
            ctx.pool, ctx.currentFloor, info.prevNpcId, runSeed,
            ctx.ledger.deathCount, &ctx.registry, &ctx.reg, activeW);
        if (!pick.houseExtinct && pick.hostId != game::kInvalidNpc) {
            ds.canReincarnate = true;
            ds.nextHostId = pick.hostId;
            ds.nextHostFloor = pick.targetFloor;
            ds.nextHostNeedsFloorSwitch = pick.needFloorSwitch;
            ds.nextHostFaction = ctx.pool.faction(pick.hostId);
            format_npc_full_name(ctx.pool, pick.hostId, ds.nextHostName,
                                 sizeof ds.nextHostName);
            std::fprintf(stderr,
                         "[jg1] reincarnate candidate: npc=%u floor=%d "
                         "switch=%d faction=%u\n",
                         static_cast<unsigned>(pick.hostId),
                         static_cast<int>(pick.targetFloor),
                         pick.needFloorSwitch ? 1 : 0,
                         static_cast<unsigned>(ds.nextHostFaction));
        } else {
            ds.houseExtinct = true;
            ds.runDead = true;
            ds.canReincarnate = false;
            mark_run_dead_on_disk(ctx, lift);
            std::fprintf(stderr,
                         "[jg1] house extinct: 0 living adult hosts in NpcPool "
                         "-> fallback IronMan GameOver\n");
        }
    } else if (mode == game::DeathMode::IronMan) {
        ds.runDead = true;
        ds.canReincarnate = false;
        ds.hasSavedRun = false;
        mark_run_dead_on_disk(ctx, lift);
        std::fprintf(stderr, "[jg1] IronMan death: slot %d closed\n",
                     ctx.floorIo.saveSlot);
    } else {
        ds.hasSavedRun = slot_occupied(ctx.floorIo.saveSlot);
    }

    ctx.shell.enter_death_screen(ds);
    ctx.input.set_mouselook(false);
    if (ctx.window) SDL_SetWindowRelativeMouseMode(ctx.window, false);
    crash_log_set_context(ctx.currentFloor, ctx.simTick, ctx.floorIo.saveSlot,
                          "run_over");
}

bool perform_reincarnate(SaveBridgeCtx& ctx, LiftRideState& lift) {
    if (ctx.shell.screen != AppScreen::RunOver || game::run_dead(ctx.ledger))
        return false;
    if (ctx.activeLayer == kInvalidLayer || !ctx.stack.valid(ctx.activeLayer))
        return false;

    const game::NpcId prevNpc = ctx.shell.death.prevNpcId;
    const game::NpcId forcedHost = ctx.shell.death.nextHostId;
    const std::uint32_t runSeed =
        ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor) ^
        static_cast<std::uint32_t>(ctx.simTick);

    clear_transient_ui_and_world(ctx, lift);

    const game::ReincarnateResult res = game::reincarnate_transfer(
        ctx.reg, ctx.pool, ctx.stack.layer(ctx.activeLayer), ctx.activeLayer,
        ctx.currentFloor, prevNpc, runSeed, ctx.ledger.deathCount,
        &ctx.registry, forcedHost);

    if (res.houseExtinct || !res.ok || res.hostId == game::kInvalidNpc) {
        ctx.shell.death.houseExtinct = true;
        ctx.shell.death.runDead = true;
        ctx.shell.death.canReincarnate = false;
        mark_run_dead_on_disk(ctx, lift);
        if (ctx.saveLine && ctx.saveLineCap > 0)
            std::snprintf(ctx.saveLine, ctx.saveLineCap,
                          "В Доме больше некому проснуться.");
        ctx.saveLineAt = ctx.simTick;
        return false;
    }

    if (res.needFloorSwitch) {
        const int dstFloor = static_cast<int>(res.targetFloor);
        draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand,
                           "ПЕРЕСЕЛЕНИЕ НА ДРУГОЙ ЭТАЖ...", 0.35f);
        leave_current_floor(ctx, lift, ctx.activeLayer);
        (void)ctx.floorIo.flush_floor_write();
        ctx.streamer.unload(ctx.stack, ctx.registry, ctx.reg, ctx.pool,
                            ctx.currentFloor);

        game::NpcId hostId = res.hostId;
        const game::LoadResult lr = ctx.streamer.ensure_loaded(
            ctx.stack, ctx.registry, ctx.reg, ctx.pool, dstFloor, hostId);
        if (lr.layer == kInvalidLayer) {
            ctx.shell.death.canReincarnate = false;
            return false;
        }
        const LayerId nl = lr.layer;
        ctx.currentFloor = dstFloor;
        ctx.currentSpec = spec_for_floor(dstFloor);
        ctx.activeLayer = nl;
        ctx.fastTravel.unlock(dstFloor);
        game::record_floor(ctx.ledger, dstFloor);
        game::samosbor_sync_floor(
            ctx.samosbor,
            ctx.streamer.floor_seed_of(ctx.registry, dstFloor),
            dstFloor, ctx.simTick);
        ctx.triggers.set_floor(
            static_cast<std::int16_t>(dstFloor),
            ctx.streamer.floor_seed_of(ctx.registry, dstFloor),
            ctx.simTick);
        game::noise_clear(ctx.noiseField);
        stop_spatial_audio(ctx);

        const game::ReincarnateResult landed = game::reincarnate_transfer(
            ctx.reg, ctx.pool, ctx.stack.layer(nl), nl, dstFloor, prevNpc,
            runSeed, ctx.ledger.deathCount, &ctx.registry, res.hostId);
        if (!landed.ok || landed.newPlayer == entt::null) {
            ctx.shell.death.canReincarnate = false;
            return false;
        }
        ctx.player = landed.newPlayer;
        if (landed.freshlyEmbodied)
            ctx.streamer.add_body(ctx.registry, dstFloor, ctx.player);

        arrive_settle(ctx, lift, nl, ctx.simTick);
        diffusion_driver_on_floor_built(ctx.diffusionDriver,
                                        ctx.stack.layer(nl), nl);
        arrive_doors_nav(ctx, lift, nl, false);
        game::ai_init(ctx.reg, nl);
        arrive_upload(ctx, lift, nl, false);
        game::place_body_safely(ctx.reg, ctx.stack.layer(nl), ctx.player);
        camera_seat(ctx.reg, ctx.player, game::body_sense_node(ctx.reg, ctx.player));
        anchor_step(ctx.reg);
    } else {
        ctx.player = res.newPlayer;
        if (res.freshlyEmbodied) {
            ctx.streamer.add_body(ctx.registry, ctx.currentFloor, ctx.player);
            game::place_body_safely(ctx.reg, ctx.stack.layer(ctx.activeLayer),
                                    ctx.player);
        }
        anchor_step(ctx.reg);
    }

    char hostName[64] = {};
    format_npc_full_name(ctx.pool, res.hostId, hostName, sizeof hostName);
    const std::uint16_t fac = ctx.pool.faction(res.hostId);
    const char* facName =
        fac < game::kFactionCount
            ? game::faction_name(static_cast<game::Faction>(fac))
            : "?";
    if (ctx.deedNote && ctx.deedNoteCap > 0) {
        std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                      "Пробуждение: %s (%s, этаж %d)",
                      hostName[0] != '\0' ? hostName : "Жилец Дома",
                      facName, ctx.currentFloor);
        ctx.deedNoteAt = ctx.simTick;
    }
    if (ctx.saveLine && ctx.saveLineCap > 0) {
        std::snprintf(ctx.saveLine, ctx.saveLineCap,
                      "Переселение #%u: %s (этаж %d)",
                      static_cast<unsigned>(ctx.ledger.deathCount),
                      hostName[0] != '\0' ? hostName : "Жилец Дома",
                      ctx.currentFloor);
        ctx.saveLineAt = ctx.simTick;
    }
    std::fprintf(stderr,
                 "[jg1] reincarnated into npc=%u (%s, faction=%u, floor=%d, "
                 "deaths=%u)\n",
                 static_cast<unsigned>(res.hostId), hostName,
                 static_cast<unsigned>(fac), ctx.currentFloor,
                 static_cast<unsigned>(ctx.ledger.deathCount));

    ctx.lastPlayerDeathCause = DeathScreenCause::Unknown;
    menu_start_playing(ctx);
    if (!ctx.autoStand && !ctx.shotPath)
        (void)save_run_now(ctx, lift, AutosaveReason::RunStart);
    return true;
}

void process_save_and_run_requests(SaveBridgeCtx& ctx, LiftRideState& lift) {
    if (ctx.reincarnateWanted) {
        ctx.reincarnateWanted = false;
        (void)perform_reincarnate(ctx, lift);
    }
    if (ctx.newRunWanted) {
        const bool wipe = ctx.newRunWipeSlot;
        const bool enter = ctx.newRunEnterPlaying;
        const bool retarget = ctx.newRunRetargetIntro;
        ctx.newRunWanted = false;
        ctx.newRunWipeSlot = false;
        ctx.newRunEnterPlaying = false;
        ctx.newRunRetargetIntro = false;
        reset_to_new_run(ctx, lift, wipe, enter);
        if (retarget && ctx.window) {
            int rw = 0, rh = 0;
            SDL_GetWindowSizeInPixels(ctx.window, &rw, &rh);
            if (rw > 0 && rh > 0)
                ctx.introFx.retarget_title(static_cast<float>(rw),
                                           static_cast<float>(rh));
        }
    }
    if (ctx.saveWanted && lift.phase == LiftRide::Idle) {
        ctx.saveWanted = false;
        bool watchBlocked = false;
        if (!ctx.autoStand && !ctx.shotPath && watch_mode_enabled()) {
            const bool sheltered = player_is_sheltered_now(ctx);
            const bool safeHub = is_safe_hub_floor(ctx);
            const auto sbPhase =
                static_cast<game::SamosborPhase>(ctx.samosbor.phase);
            if (sbPhase == game::SamosborPhase::Active && !sheltered) {
                watchBlocked = true;
                const char* msg =
                    "ВАХТА: запись под Самосбором запрещена — укройтесь за "
                    "гермодверью или в лифте. Снять Вахту: Настройки → Игра";
                if (ctx.saveLine && ctx.saveLineCap > 0)
                    std::snprintf(ctx.saveLine, ctx.saveLineCap, "%s", msg);
                if (ctx.deedNote && ctx.deedNoteCap > 0)
                    std::snprintf(ctx.deedNote, ctx.deedNoteCap, "%s", msg);
                ctx.saveLineAt = ctx.simTick;
                ctx.deedNoteAt = ctx.simTick;
                std::fprintf(
                    stderr,
                    "[save] ВАХТА: F5 отклонён (этаж %d, Самосбор Active, "
                    "вне укрытия)\n",
                    ctx.currentFloor);
            } else if (!safeHub && !sheltered) {
                watchBlocked = true;
                const char* msg =
                    "ВАХТА: запись только за гермодверью, в лифте или в "
                    "опорном блоке (Хрущи, Рынок, Метро). Снять Вахту: Настройки → Игра";
                if (ctx.saveLine && ctx.saveLineCap > 0)
                    std::snprintf(ctx.saveLine, ctx.saveLineCap, "%s", msg);
                if (ctx.deedNote && ctx.deedNoteCap > 0)
                    std::snprintf(ctx.deedNote, ctx.deedNoteCap, "%s", msg);
                ctx.saveLineAt = ctx.simTick;
                ctx.deedNoteAt = ctx.simTick;
                std::fprintf(
                    stderr,
                    "[save] ВАХТА: F5 отклонён (опасный этаж %d, вне укрытия)\n",
                    ctx.currentFloor);
            }
        }
        if (!watchBlocked) {
            if (save_run_now(ctx, lift, AutosaveReason::Manual)) {
                if (ctx.saveLine && ctx.saveLineCap > 0)
                    std::snprintf(ctx.saveLine, ctx.saveLineCap,
                                  "сохранено: этаж %d, %d руб. на счёте",
                                  ctx.currentFloor,
                                  camera_account(ctx.reg, ctx.pool, ctx.player));
            } else {
                char runPath[1024];
                ctx.floorIo.run_save_path(runPath, sizeof runPath);
                if (ctx.saveLine && ctx.saveLineCap > 0)
                    std::snprintf(ctx.saveLine, ctx.saveLineCap,
                                  "ОШИБКА СОХРАНЕНИЯ: не удалось записать %s",
                                  runPath);
            }
            ctx.saveLineAt = ctx.simTick;
            std::fprintf(stderr,
                         "[save] %s; тик %llu, фаза света %d; "
                         "экземпляров предметов %zu из %u; желаний %zu\n",
                         ctx.saveLine ? ctx.saveLine : "",
                         static_cast<unsigned long long>(ctx.simTick),
                         game::light_phase(ctx.simTick),
                         ctx.itemInstances.rows.size(), game::kItemInstanceCap,
                         ctx.desires.rows.size());
            if (const Controller* pc =
                    ctx.reg.valid(ctx.player)
                        ? ctx.reg.try_get<const Controller>(ctx.player)
                        : nullptr) {
                std::fprintf(
                    stderr,
                    "[save] тело @%.2f,%.2f,%.2f, взгляд yaw %.3f pitch %.3f\n",
                    static_cast<double>(ctx.runState.player.pos.x),
                    static_cast<double>(ctx.runState.player.pos.y),
                    static_cast<double>(ctx.runState.player.pos.z),
                    static_cast<double>(std::remainder(pc->yaw, 6.2831853f)),
                    static_cast<double>(pc->pitch));
            }
        }
    } else if (ctx.saveWanted && lift.phase != LiftRide::Idle) {
        ctx.saveWanted = false;
        if (ctx.deedNote && ctx.deedNoteCap > 0)
            std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                          "Подождите окончания поездки на лифте");
        ctx.deedNoteAt = ctx.simTick;
    }
    if (ctx.loadWanted) {
        perform_load_run(ctx, lift);
    }
    if (ctx.pauseMenuReturnWanted && lift.phase == LiftRide::Idle) {
        ctx.pauseMenuReturnWanted = false;
        if (!ctx.autoStand && !ctx.shotPath && ctx.reg.valid(ctx.player) &&
            ctx.reg.all_of<Controller>(ctx.player)) {
            (void)save_run_now(ctx, lift, AutosaveReason::CleanExit);
        }
        ctx.newRunWanted = true;
        ctx.newRunWipeSlot = false;
        ctx.newRunEnterPlaying = false;
        ctx.newRunRetargetIntro = true;
    }
    if (ctx.runStartAutosaveWanted && lift.phase == LiftRide::Idle &&
        ctx.shell.playing() && ctx.reg.valid(ctx.player) &&
        ctx.reg.all_of<Controller>(ctx.player)) {
        ctx.runStartAutosaveWanted = false;
        (void)save_run_now(ctx, lift, AutosaveReason::RunStart);
    }
    if (ctx.samosborAutosaveWanted && lift.phase == LiftRide::Idle &&
        ctx.shell.playing() && ctx.reg.valid(ctx.player) &&
        ctx.reg.all_of<Controller>(ctx.player)) {
        ctx.samosborAutosaveWanted = false;
        (void)save_run_now(ctx, lift, AutosaveReason::SamosborEnd);
    }
    if (ctx.pendingTeleport != game::ConsoleContext::kNoRequest) {
        const int dst = ctx.pendingTeleport;
        const int hub = ctx.pendingLandHub;
        ctx.pendingTeleport = game::ConsoleContext::kNoRequest;
        ctx.pendingLandHub = -1;
        if (lift.phase == LiftRide::Idle) do_ride(ctx, lift, dst, hub);
        if (ctx.shotPath && ctx.reg.valid(ctx.player)) {
            if (ctx.hasCustomPos)
                ctx.reg.get<Transform>(ctx.player).pos = ctx.customPos;
            if (ctx.hasCustomAng) {
                auto& cam = ctx.reg.get<Controller>(ctx.player);
                cam.yaw = ctx.customYaw;
                cam.pitch = ctx.customPitch;
            }
        }
    }
}

void step_lift_ride_machine(SaveBridgeCtx& ctx, LiftRideState& lift) {
    if (lift.phase == LiftRide::Prebuilding && ctx.nav.take_prebuilt()) {
        const auto tP0 = std::chrono::steady_clock::now();
        const game::NpcRef* pnr =
            ctx.reg.valid(ctx.player)
                ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
                : nullptr;
        game::NpcId pid = pnr ? pnr->id : game::kInvalidNpc;
        ctx.streamer.prebuild_finish(ctx.stack, ctx.registry, ctx.reg, ctx.pool,
                                     pid);
        lift.swapLayer = ctx.registry.layer_at(lift.dstFloor);
        std::fprintf(stderr, "[lift] take_prebuilt: finish %.0f ms\n",
                     elapsed_ms(tP0, std::chrono::steady_clock::now()));
        if (lift.swapLayer != kInvalidLayer) {
            lift.phase = LiftRide::SwapRefresh;
        } else {
            ctx.streamer.prebuild_cancel();
            lift.phase = LiftRide::Idle;
        }
    } else if (lift.phase == LiftRide::SwapRefresh) {
        const auto tS = std::chrono::steady_clock::now();
        const game::RideResult ride = lift_swap(ctx, lift, lift.dstFloor, lift.hub);
        if (!ride.moved) {
            ctx.streamer.keep_only(ctx.stack, ctx.registry, ctx.reg, ctx.pool,
                                   ctx.currentFloor);
            if (lift.hub >= 0 && lift.hub < 4 &&
                ctx.doors.lift[lift.hub] != game::kNoPortal) {
                game::door_open(ctx.stack.layer(ctx.activeLayer),
                                ctx.doors.list[ctx.doors.lift[lift.hub]],
                                ctx.doorDirty);
            }
            std::fprintf(stderr,
                         "[lift] отказ поездки %d -> %d: ездок не уехал, "
                         "этаж назначения выгружен\n",
                         ctx.currentFloor, lift.dstFloor);
        }
        lift.swapLayer = arrive_head(ctx, ride, lift.hub);
        std::fprintf(stderr, "[lift] swap: refresh+cabin %.0f ms (moved %u)\n",
                     elapsed_ms(tS, std::chrono::steady_clock::now()),
                     ride.movedTotal);
        lift.phase = lift.swapLayer != kInvalidLayer ? LiftRide::SwapDoorsNav
                                                     : LiftRide::Idle;
    } else if (lift.phase == LiftRide::SwapDoorsNav) {
        const auto tS = std::chrono::steady_clock::now();
        arrive_doors_nav(ctx, lift, lift.swapLayer, true);
        if (lift.hub >= 0 && lift.hub < 4 &&
            ctx.doors.lift[lift.hub] != game::kNoPortal) {
            lift.arrivalDirt.clear();
            game::door_close(ctx.stack.layer(lift.swapLayer),
                             ctx.doors.list[ctx.doors.lift[lift.hub]], ctx.reg,
                             lift.swapLayer, lift.arrivalDirt);
            if (ctx.onGeomChanged) {
                ctx.onGeomChanged(ctx.cbUser, game::GeomWriter::Door,
                                  lift.swapLayer, lift.arrivalDirt, 0xD00Du);
            }
        }
        std::fprintf(stderr, "[lift] swap: doors+nav %.0f ms\n",
                     elapsed_ms(tS, std::chrono::steady_clock::now()));
        lift.phase = LiftRide::SwapUpload;
    } else if (lift.phase == LiftRide::SwapUpload) {
        const auto tS = std::chrono::steady_clock::now();
        arrive_upload(ctx, lift, lift.swapLayer, true);
        std::fprintf(stderr, "[lift] swap: upload %.0f ms\n",
                     elapsed_ms(tS, std::chrono::steady_clock::now()));
        lift.phase = LiftRide::WaitFresh;
    }
    // Уровень ready(), не край nav.step(): Fresh может лечь ещё в SwapUpload, и край бы потерялся
    const std::uint64_t minRideTicks = static_cast<std::uint64_t>(
        game::elevator_ride_ticks(lift.fromFloor, lift.dstFloor));
    if (lift.phase == LiftRide::WaitFresh && ctx.nav.ready() &&
        !ctx.mediumPass.wakes_pending() &&
        !ctx.voxelMirror.entry_upload_pending() &&
        ctx.simTick - lift.t0 >= minRideTicks) {
        lift.phase = LiftRide::Idle;
        if (lift.hub >= 0 && lift.hub < 4 &&
            ctx.doors.lift[lift.hub] != game::kNoPortal) {
            game::door_open(ctx.stack.layer(ctx.activeLayer),
                            ctx.doors.list[ctx.doors.lift[lift.hub]],
                            ctx.doorDirty);
        }
        std::fprintf(stderr,
                     "[lift] ride to %d: %llu ticks cabin-to-doors "
                     "(baked+woken)\n",
                     ctx.currentFloor,
                     static_cast<unsigned long long>(ctx.simTick - lift.t0));
    }
    if (ctx.voxelMirror.entry_upload_pending())
        ctx.voxelMirror.upload_entry_step(ctx.stack.layer(ctx.activeLayer));
    if (lift.rideAutosaveArmed && lift.phase != LiftRide::Prebuilding &&
        ctx.floorIo.floor_write_ready()) {
        lift.rideAutosaveArmed = false;
        (void)ctx.floorIo.flush_floor_write();
        bool ok = false;
        if (lift.rideAutosaveSnap.player.hp > 0) {
            ok = ctx.floorIo.commit_run(lift.rideAutosaveSnap);
            if (ok) {
                (void)slot_write_meta(
                    ctx.floorIo.saveSlot,
                    build_slot_meta(ctx, lift.rideAutosaveSnap, "lift_arrival"));
                crash_log_breadcrumb("save", "lift_arrival");
            }
        }
        std::fprintf(stderr,
                     "[save] ride autosave: run.sav %s (deferred, "
                     "departed floor's tail landed)\n",
                     ok ? "written" : "FAILED/SKIPPED");
    }
    if (lift.phase != LiftRide::Idle && ctx.reg.valid(ctx.player) &&
        lift.hub >= 0) {
        std::uint8_t ccx = 0, ccy = 0;
        game::fast_hub_cell(lift.hub, ccx, ccy);
        auto& ltr = ctx.reg.get<Transform>(ctx.player);
        ltr.pos.x = (static_cast<float>(ccx) + 0.5f) * kCellSize;
        ltr.pos.y = (static_cast<float>(ccy) + 0.5f) * kCellSize;
    }
}

}
