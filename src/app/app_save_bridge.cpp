#include "app/app_save_bridge.h"

#include "app/app_state.h"
#include "app/app_window.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "app/app_floor_io.h"
#include "app/app_light_bridge.h"
#include "app/app_particle_bridge.h"
#include "app/app_paths.h"
#include "app/crash_log.h"
#include "app/settings_ui.h"
#include "audio/audio_system.h"
#include "core/rng.h"
#include "ecs/components.h"
#include "game/core.h"
#include "game/damage.h"
#include "game/embody_player.h"
#include "game/event_bus.h"
#include "game/fast_travel.h"
#include "game/floor_registry.h"
#include "game/noise.h"
#include "game/rebake.h"
#include "game/trigger.h"
#include "input/input.h"
#include "render/gpu_medium_pass.h"
#include "render/prop_pass.h"
#include "render/voxel_mirror.h"
#include "sim/camera.h"

namespace giga::app {

namespace {

float elapsed_ms(std::chrono::steady_clock::time_point a,
                 std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<float, std::milli>(b - a).count();
}

SlotMetaInfo build_slot_meta(const game::SaveState& snap,
                             const char* reasonTag) {
    SlotMetaInfo meta{};
    meta.floor = snap.passport.floor;
    meta.simTick = snap.passport.tick;
    std::snprintf(meta.reason, sizeof meta.reason, "%s",
                  (reasonTag && reasonTag[0] != '\0') ? reasonTag : "run");
    meta.runDead = game::run_dead(snap.passport.ledger);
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

void mark_run_dead_on_disk(AppState& ctx, LiftRideState& lift) {
    game::set_run_dead(ctx.core.tower.passport.ledger, true);
    lift.rideAutosaveArmed = false;
    ctx.core.streamer.fold_wait();
    const int slot = ctx.floorIo.saveSlot;
    if (slot_occupied(slot)) {
        char runPath[1024];
        ctx.floorIo.run_save_path(runPath, sizeof runPath);
        game::SaveState deadSnap{};
        game::SaveError err = game::SaveError::None;
        if (FloorIoState::read_run(deadSnap, runPath, err)) {
            game::set_death_mode(deadSnap.passport.ledger, game::death_mode(ctx.core.tower.passport.ledger));
            game::set_run_dead(deadSnap.passport.ledger, true);
            deadSnap.passport.ledger.deathCount = ctx.core.tower.passport.ledger.deathCount;
            (void)ctx.floorIo.commit_run(deadSnap, ctx.core.tower.deltas);
            std::vector<std::uint8_t> deadBytes;
            game::save_write(deadSnap, deadBytes);
            (void)slot_backup_quicksave(slot, deadBytes);
            (void)slot_write_clean_exit(slot, deadBytes);
        }
    }
    SlotMetaInfo meta{};
    if (!slot_read_meta(slot, meta) || !meta.valid) {
        meta.floor = ctx.core.floor.number;
        meta.valid = true;
    }
    meta.simTick = ctx.core.tower.passport.tick;
    std::snprintf(meta.reason, sizeof meta.reason, "%s", "ironman_dead");
    meta.runDead = true;
    (void)slot_write_meta(slot, meta);
    crash_log_breadcrumb("run", "ironman_slot_closed");
}

void menu_start_playing(AppState& ctx) {
    ctx.shell.screen = AppScreen::Playing;
    ctx.shell.menuPage = 0;
    sync_mouse_capture(ctx.input, ctx.window, true);
    crash_log_set_context(ctx.core.floor.number, ctx.core.tower.passport.tick, ctx.floorIo.saveSlot,
                          "playing");
}

void stop_spatial_audio(AppState& ctx) {
    ctx.audio.stop_spatial();
}

void schedule_ride_autosave(AppState& ctx, LiftRideState& lift) {
    if (!game::core_world_fold(ctx.core, ctx.runState)) return;
    lift.rideAutosaveSnap = ctx.runState;
    lift.rideAutosaveAlive =
        ctx.core.tower.pool.hp(game::npc_handle_id(ctx.runState.passport.seat)) > 0;
    lift.rideAutosaveArmed = true;
}

void upload_props(AppState& ctx, LayerId layer) {
    if (!ctx.propPass.ready()) return;
    const game::AntourageBake* ab = ctx.core.streamer.antourage_at_layer(ctx.core.tower.registry, layer);
    ctx.particleBridge.merge_ecs_prop_meshes(ctx.core.floor.reg, layer, ctx.propPass);
    ctx.particleBridge.upload_wires(ctx.verletPass, ab);
}

void arrive_upload(AppState& ctx, LiftRideState& lift, LayerId nl,
                   bool chunked = false) {
    const auto tU0 = std::chrono::steady_clock::now();
    if (chunked)
        ctx.voxelMirror.upload_entry_begin(ctx.core.floor.stack.layer(nl));
    else
        ctx.voxelMirror.upload_all(ctx.core.floor.stack.layer(nl));
    if (ctx.mirrorVerify && !chunked) ctx.voxelMirror.verify(ctx.core.floor.stack.layer(nl));
    const auto tU1 = std::chrono::steady_clock::now();
    upload_props(ctx, nl);
    const auto tU2 = std::chrono::steady_clock::now();
    schedule_ride_autosave(ctx, lift);
    const auto tU3 = std::chrono::steady_clock::now();
    std::fprintf(stderr,
                 "[entry] upload: mirror %.0f | props+wires %.0f | save-snap %.0f ms\n",
                 elapsed_ms(tU0, tU1), elapsed_ms(tU1, tU2), elapsed_ms(tU2, tU3));
}

void clear_shell_state(AppState& ctx, LiftRideState& lift) {
    ctx.shell.close_window();
    ctx.showConsole = false;
    ctx.lootEntity = entt::null;
    ctx.consoleCtx.buttons = 0;
    ctx.consoleCtx.deeds.clear();
    ctx.saveWanted = false;
    lift.rideAutosaveArmed = false;
    ctx.deedNote[0] = '\0';
    ctx.deedNoteAt = 0;
    ctx.deedBody = entt::null;
}

// только когда этаж уходит: живой этаж без этих очередей будит всё вещество заново
void clear_floor_state(AppState& ctx) {
    ctx.core.floor.doorDirty.clear();
    ctx.core.floor.doorDirtyBuilt.clear();
    ctx.core.floor.doorDirtyBuiltLayer = kInvalidLayer;
    ctx.mediumLayer = kInvalidLayer;
    if (ctx.mediumPass.ready()) ctx.mediumPass.clear_live();
    ctx.wireClockReset = true;
}

GravityFrame player_frame(const AppState& ctx) {
    return steer_frame_of(
        &ctx.core.floor.stack.layer(ctx.core.floor.reg.get<const Transform>(ctx.core.floor.player).layer).gravity());
}

}

void birth_world(AppState& ctx, std::uint32_t worldSeed) {
    game::world_birth(ctx.core, worldSeed);
}

void load_floor_initial(AppState& ctx, int floorNo) {
    crash_log_set_floor_seed(ctx.core.tower.floors.seed_of(floorNo));
    (void)game::core_floor_up(ctx.core, floorNo, game::kInvalidNpc);
    if (ctx.core.floor.player == entt::null) return;
    const LayerId l0 = ctx.core.floor.reg.get<const Transform>(ctx.core.floor.player).layer;
    ctx.lightBridge.floor_entered();
    upload_props(ctx, l0);
}

// keep=false — этаж уходит: его клетки чужому этажу кадра не отдаём
void sync_seam(AppState& ctx, LayerId layer, bool keep) {
    if (!ctx.mediumPass.ready() || layer == kInvalidLayer) return;
    World& w = ctx.core.floor.stack.layer(layer);
    if (!ctx.voxelMirror.holds(w) || ctx.voxelMirror.entry_upload_pending())
        return;
    if (!ctx.mediumPass.sync_world(
            w, ctx.voxelMirror, &ctx.seamSyncMasks,
            game::kMatMobileEmitterAny ? &ctx.seamSyncPages : nullptr,
            ctx.lightBridge.lights.mobile.mat.size() == kMacroCells
                ? ctx.lightBridge.lights.mobile.mat.data()
                : nullptr)) {
        std::fprintf(stderr, "[medium] сбор шва НЕ закрыт — файл этажа "
                             "может отстать от автомата\n");
    }
    if (!keep) {
        ctx.seamSyncMasks.clear();
        ctx.seamSyncPages.clear();
    }
}

bool save_run_now(AppState& ctx, LiftRideState& lift,
                  AutosaveReason reason) {
    lift.rideAutosaveArmed = false;
    const auto tFill0 = std::chrono::steady_clock::now();
    if (!game::core_world_fold(ctx.core, ctx.runState)) return false;
    const LayerId pl = ctx.core.floor.reg.get<const Transform>(ctx.core.floor.player).layer;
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
        const game::NpcId seatId = game::npc_handle_id(ctx.runState.passport.seat);
        const int seatHp = ctx.core.tower.pool.hp(seatId);
        const int seatMaxHp = game::max_hp(ctx.core.tower.pool.rpg(seatId), ctx.core.tower.pool.body(seatId));
        const bool criticallyHurt = seatMaxHp > 0 && seatHp * 100 <= seatMaxHp * 35;
        if (hasRun && (manualProtected || criticallyHurt)) {
            std::fprintf(
                stderr,
                "[save] CleanExit записан в clean_exit.sav; основной run.sav "
                "слота %d защищён (manual=%d hurt=%d)\n",
                ctx.floorIo.saveSlot, manualProtected ? 1 : 0,
                criticallyHurt ? 1 : 0);
            crash_log_breadcrumb("save", "clean_exit_guarded");
            return true;
        }
    }

    game::core_floor_fold(ctx.core, false);
    std::fprintf(stderr, "[save] run: fill %.0f | свёртка этажа %.0f ms\n",
                 elapsed_ms(tFill0, tFill1),
                 elapsed_ms(tFill1, std::chrono::steady_clock::now()));
    const bool ok = ctx.floorIo.commit_run(ctx.runState, ctx.core.tower.deltas);
    if (ok) {
        const char* metaTag = reason == AutosaveReason::Manual
                                  ? "manual"
                                  : autosave_reason_tag(reason);
        if (reason == AutosaveReason::Manual && !runBytes.empty()) {
            (void)slot_backup_quicksave(ctx.floorIo.saveSlot, runBytes);
        }
        (void)slot_write_meta(ctx.floorIo.saveSlot,
                              build_slot_meta(ctx.runState, metaTag));
        crash_log_breadcrumb("save", autosave_reason_tag(reason));
    }
    return ok;
}

void land_armed_autosave(AppState& ctx, LiftRideState& lift) {
    // Недолетевший автосейв прошлой поездки ложится до записи этажа: иначе снимок встретит этаж новее себя
    if (!lift.rideAutosaveArmed) return;
    lift.rideAutosaveArmed = false;
    if (!lift.rideAutosaveAlive) return;
    ctx.core.streamer.fold_wait();
    if (ctx.floorIo.commit_run(lift.rideAutosaveSnap, ctx.core.tower.deltas)) {
        (void)slot_write_meta(
            ctx.floorIo.saveSlot,
            build_slot_meta(lift.rideAutosaveSnap, "lift_arrival"));
        crash_log_breadcrumb("save", "lift_arrival_leave");
    } else {
        std::fprintf(stderr, "[save] ride autosave at leave FAILED\n");
    }
}

void leave_current_floor(AppState& ctx, LiftRideState& lift,
                         LayerId leaveLayer) {
    land_armed_autosave(ctx, lift);
    sync_seam(ctx, leaveLayer, false);
    game::core_floor_fold(ctx.core, true);
    ctx.core.floor.nav.forget_live_graph();
}

bool lift_idle(const AppState& ctx) {
    const game::LiftState& l = ctx.core.floor.lift;
    return l.phase == game::LiftPhase::Idle &&
           l.wantFloor == game::FloorRegistry::kNoFloor;
}

void lift_abort(AppState& ctx) {
    game::LiftState& l = ctx.core.floor.lift;
    if (l.phase != game::LiftPhase::Idle) {
        (void)ctx.core.floor.nav.take_prebuilt();
        ctx.core.streamer.prebuild_cancel();
    }
    const bool handoff = l.handoff;
    l = game::LiftState{};
    l.handoff = handoff;
}

bool start_lift_ride(AppState& ctx, int dst, int hub) {
    if (!lift_idle(ctx)) return false;
    game::LiftState& l = ctx.core.floor.lift;
    l.wantFloor = dst;
    l.wantHub = hub;
    crash_log_set_context(ctx.core.floor.number, ctx.core.tower.passport.tick, ctx.floorIo.saveSlot,
                          "lift");
    crash_log_breadcrumb("lift", "start_lift_ride");
    return true;
}

namespace {

std::uint32_t roll_world_seed(const AppState& ctx) {
    if (ctx.cli.hasWorldSeed) return ctx.cli.worldSeed;
    const std::uint64_t t = static_cast<std::uint64_t>(
        std::chrono::system_clock::now().time_since_epoch().count());
    return hash_u32(static_cast<std::uint32_t>(t) ^
                    hash_u32(static_cast<std::uint32_t>(t >> 32)));
}

}

void reset_to_new_run(AppState& ctx, LiftRideState& lift, bool wipeSlot,
                      bool enterPlaying) {
    draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand);
    ctx.core.floor.nav.cancel();
    ctx.core.floor.nav.settle(ctx.core.tower.passport.tick);
    lift_abort(ctx);
    lift.rideAutosaveArmed = false;
    ctx.core.streamer.fold_wait();
    ctx.floorIo.flush_light_vis_store();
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
    ctx.core.streamer.unload(ctx.core.floor.stack, ctx.core.tower.registry, ctx.core.floor.reg, ctx.core.tower.pool,
                        ctx.core.floor.number);
    ctx.core.floor.reg.clear();
    ctx.core.floor.bus.init();
    game::noise_clear(ctx.core.floor.noise);
    stop_spatial_audio(ctx);
    birth_world(ctx, wipeSlot ? roll_world_seed(ctx) : ctx.core.tower.passport.seed);

    ctx.core.floor.number = ctx.startFloor;
    ctx.runState = game::SaveState{};
    game::set_death_mode(ctx.core.tower.passport.ledger,
                         game::death_mode_from_int(ui_runtime_config().deathMode));
    game::set_run_dead(ctx.core.tower.passport.ledger, false);
    ctx.core.tower.passport.ledger.deathCount = 0u;
    game::record_floor(ctx.core.tower.passport.ledger, ctx.core.floor.number);
    ctx.simAccum = 0.0f;
    ctx.core.floor.triggers.init();
    ctx.core.tower.fastTravel.unlock(ctx.startFloor);
    ctx.reincarnateWanted = false;
    ctx.runStartAutosaveWanted = false;
    ctx.pauseMenuReturnWanted = false;
    ctx.core.floor.layer = kInvalidLayer;
    ctx.saveLine[0] = '\0';
    clear_shell_state(ctx, lift);
    clear_floor_state(ctx);
    ctx.loadWanted = false;

    load_floor_initial(ctx, ctx.startFloor);
    if (ctx.core.floor.reg.valid(ctx.core.floor.player)) {
        ctx.core.floor.layer = ctx.core.floor.reg.get<const Transform>(ctx.core.floor.player).layer;
        draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand);
        ctx.voxelMirror.upload_all(ctx.core.floor.stack.layer(ctx.core.floor.layer));
        if (ctx.mirrorVerify)
            ctx.voxelMirror.verify(ctx.core.floor.stack.layer(ctx.core.floor.layer));
    }
    ctx.camera = CameraSeat{};
    ctx.lastCamMat = CameraMatrices{};
    if (enterPlaying) {
        menu_start_playing(ctx);
        if (!ctx.autoStand && !ctx.shotPath) ctx.runStartAutosaveWanted = true;
    } else {
        ctx.shell.screen = AppScreen::Menu;
        ctx.shell.menuPage = 0;
        sync_mouse_capture(ctx.input, ctx.window, false);
        crash_log_set_context(ctx.core.floor.number, ctx.core.tower.passport.tick,
                              ctx.floorIo.saveSlot, "menu");
    }
}

void perform_load_run(AppState& ctx, LiftRideState& lift) {
    ctx.core.streamer.fold_wait();
    ctx.floorIo.flush_light_vis_store();
    ctx.loadWanted = false;
    if ((ctx.shell.screen == AppScreen::Playing ||
         ctx.shell.screen == AppScreen::Pause ||
         ctx.shell.screen == AppScreen::RunOver) &&
        game::death_mode(ctx.core.tower.passport.ledger) == game::DeathMode::IronMan) {
        std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                      "откат запрещён в режиме «Одна жизнь»");
        std::snprintf(ctx.deedNote, sizeof ctx.deedNote,
                      "Откат запрещён в режиме «Одна жизнь»");
        ctx.deedNoteAt = ctx.core.tower.passport.tick;
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine);
        return;
    }
    if (!slot_recover(ctx.floorIo.saveSlot)) {
        std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                      "загрузка отклонена: снимок слота не дописан (диск)");
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine);
        return;
    }

    {
        SlotMetaInfo preMeta{};
        if (slot_read_meta(ctx.floorIo.saveSlot, preMeta) && preMeta.valid &&
            preMeta.runDead) {
            std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                          "загрузка отклонена: забег закрыт (режим «Одна жизнь»)");
            std::fprintf(stderr, "[load] %s\n", ctx.saveLine);
            return;
        }
    }

    char runPath[1024];
    ctx.floorIo.run_save_path(runPath, sizeof runPath);
    game::SaveState in;
    game::SaveError err = game::SaveError::None;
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
        if (err == game::SaveError::None)
            std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                          "нет файла сохранения (%s)", runPath);
        else
            std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                          "загрузка отклонена: %s",
                          game::save_error_text(err));
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine);
        return;
    }
    if (game::run_dead(in.passport.ledger)) {
        std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                      "загрузка отклонена: забег закрыт (режим «Одна жизнь»)");
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine);
        return;
    }
    if (!game::floor_claim(in.passport.floor)) {
        std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                      "загрузка отклонена: этаж %d не зарегистрирован",
                      in.passport.floor);
        std::fprintf(stderr, "[load] %s\n", ctx.saveLine);
        return;
    }
    ctx.core.floor.nav.cancel();
    ctx.core.floor.nav.settle(ctx.core.tower.passport.tick);
    lift_abort(ctx);
    (void)slot_continue(ctx.floorIo.saveSlot);
    clear_shell_state(ctx, lift);
    clear_floor_state(ctx);

    ctx.core.floor.bus.clear();

    ctx.core.streamer.keep_only(ctx.core.floor.stack, ctx.core.tower.registry, ctx.core.floor.reg, ctx.core.tower.pool,
                           ctx.core.floor.number);
    ctx.core.streamer.unload(ctx.core.floor.stack, ctx.core.tower.registry, ctx.core.floor.reg, ctx.core.tower.pool,
                        ctx.core.floor.number);
    ctx.floorIo.read_deltas(ctx.core.tower.floors, ctx.core.tower.deltas);
    draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand);
    const game::FloorUp up = game::core_world_up(ctx.core, in);
    if (up.player == entt::null) {
        std::fprintf(stderr, "[load] этаж %d не поднят: тела ввода нет\n",
                     in.passport.floor);
        return;
    }
    const LayerId nl = ctx.core.floor.layer;
    ctx.lightBridge.floor_entered();
    crash_log_set_floor_seed(
        ctx.core.tower.floors.seed_of(ctx.core.floor.number));
    game::noise_clear(ctx.core.floor.noise);
    stop_spatial_audio(ctx);
    draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand);
    upload_props(ctx, nl);
    ctx.voxelMirror.upload_all(ctx.core.floor.stack.layer(nl));
    if (ctx.mirrorVerify) ctx.voxelMirror.verify(ctx.core.floor.stack.layer(nl));

    if (ctx.core.floor.reg.valid(ctx.core.floor.player) && ctx.core.floor.reg.all_of<Look>(ctx.core.floor.player)) {
        const vec3& lp = ctx.core.floor.reg.get<const Transform>(ctx.core.floor.player).pos;
        const LookAngles la =
            camera_angles(ctx.core.floor.reg.get<const Look>(ctx.core.floor.player).dir, player_frame(ctx));
        std::fprintf(
            stderr, "[load] тело @%.2f,%.2f,%.2f, взгляд yaw %.3f pitch %.3f\n",
            static_cast<double>(lp.x), static_cast<double>(lp.y),
            static_cast<double>(lp.z), static_cast<double>(la.yaw),
            static_cast<double>(la.pitch));
    }
    std::snprintf(ctx.saveLine, sizeof ctx.saveLine, "Загружено");
    std::fprintf(stderr, "[load] %s\n", ctx.saveLine);
    crash_log_breadcrumb("save", "load_run");
    if (ctx.shell.screen != AppScreen::Playing) menu_start_playing(ctx);
}

void handle_player_death(AppState& ctx, LiftRideState& lift,
                         const game::InputDeath& info) {
    game::record_host_death(ctx.core.tower.passport.ledger);
    ctx.reincarnateWanted = false;

    ctx.core.floor.nav.cancel();
    if (!lift_idle(ctx)) {
        ctx.core.floor.nav.settle(ctx.core.tower.passport.tick);
        lift_abort(ctx);
    }
    ctx.runStartAutosaveWanted = false;
    clear_shell_state(ctx, lift);

    const game::DeathMode mode = game::death_mode(ctx.core.tower.passport.ledger);
    DeathSummary ds{};
    ds.mode = mode;
    ds.cause = info.cause;
    std::snprintf(ds.killer, sizeof ds.killer, "%s", info.killer);
    ds.floor = ctx.core.floor.number;
    ds.deepestFloor = ctx.core.tower.passport.ledger.deepestFloor;
    ds.playerDeaths = ctx.core.tower.passport.ledger.deathCount;
    ds.survivedTicks = ctx.core.tower.passport.tick;
    ds.prevNpcId = info.id;
    std::snprintf(ds.prevName, sizeof ds.prevName, "%s", info.name);

    if (mode == game::DeathMode::Reincarnate) {
        const std::uint32_t runSeed =
            ctx.core.tower.floors.seed_of(ctx.core.floor.number) ^
            static_cast<std::uint32_t>(ctx.core.tower.passport.tick);
        const World* activeW =
            (ctx.core.floor.layer != kInvalidLayer && ctx.core.floor.stack.valid(ctx.core.floor.layer))
                ? &ctx.core.floor.stack.layer(ctx.core.floor.layer)
                : nullptr;
        const game::ReincarnatePick pick = game::reincarnate_pick_host(
            ctx.core.tower.pool, game::foe_masks(ctx.core.tower.factionRel), ctx.core.floor.number,
            info.id, runSeed, ctx.core.tower.passport.ledger.deathCount, &ctx.core.tower.registry, &ctx.core.floor.reg, activeW);
        if (!pick.houseExtinct && pick.hostId != game::kInvalidNpc) {
            ds.canReincarnate = true;
            ds.nextHostId = pick.hostId;
            ds.nextHostFloor = pick.targetFloor;
            ds.nextHostFaction = ctx.core.tower.pool.faction(pick.hostId);
            format_npc_full_name(ctx.core.tower.pool, pick.hostId, ds.nextHostName,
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
    crash_log_set_context(ctx.core.floor.number, ctx.core.tower.passport.tick, ctx.floorIo.saveSlot,
                          "run_over");
}

bool perform_reincarnate(AppState& ctx, LiftRideState& lift) {
    if (ctx.shell.screen != AppScreen::RunOver || game::run_dead(ctx.core.tower.passport.ledger))
        return false;
    if (ctx.core.floor.layer == kInvalidLayer || !ctx.core.floor.stack.valid(ctx.core.floor.layer))
        return false;

    const game::NpcId prevNpc = ctx.shell.death.prevNpcId;
    const game::NpcId forcedHost = ctx.shell.death.nextHostId;
    const std::uint32_t runSeed =
        ctx.core.tower.floors.seed_of(ctx.core.floor.number) ^
        static_cast<std::uint32_t>(ctx.core.tower.passport.tick);

    clear_shell_state(ctx, lift);

    const game::ReincarnateResult res = game::reincarnate_transfer(
        ctx.core.floor.reg, ctx.core.tower.pool, game::foe_masks(ctx.core.tower.factionRel),
        ctx.core.floor.stack.layer(ctx.core.floor.layer), ctx.core.floor.layer, ctx.core.floor.number,
        prevNpc, runSeed, ctx.core.tower.passport.ledger.deathCount, &ctx.core.tower.registry, forcedHost);

    if (res.houseExtinct || !res.ok || res.hostId == game::kInvalidNpc) {
        ctx.shell.death.houseExtinct = true;
        ctx.shell.death.runDead = true;
        ctx.shell.death.canReincarnate = false;
        mark_run_dead_on_disk(ctx, lift);
        std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                      "В Доме больше некому проснуться.");
        return false;
    }

    if (res.needFloorSwitch) {
        const int dstFloor = static_cast<int>(res.targetFloor);
        draw_loading_frame(ctx.renderer, ctx.hud, ctx.window, ctx.autoStand);
        leave_current_floor(ctx, lift, ctx.core.floor.layer);
        ctx.core.streamer.unload(ctx.core.floor.stack, ctx.core.tower.registry, ctx.core.floor.reg, ctx.core.tower.pool,
                            ctx.core.floor.number);
        clear_floor_state(ctx);

        const game::FloorUp up = game::core_floor_up(ctx.core, dstFloor, res.hostId);
        if (up.player == entt::null) {
            ctx.shell.death.canReincarnate = false;
            return false;
        }
        const LayerId nl = ctx.core.floor.layer;
        ctx.core.tower.fastTravel.unlock(dstFloor);
        game::record_floor(ctx.core.tower.passport.ledger, dstFloor);
        game::noise_clear(ctx.core.floor.noise);
        stop_spatial_audio(ctx);
        ctx.lightBridge.floor_entered();
        arrive_upload(ctx, lift, nl, false);
    } else {
        ctx.core.floor.player = res.newPlayer;
        if (res.freshlyEmbodied) {
            ctx.core.streamer.add_body(ctx.core.tower.registry, ctx.core.floor.number, ctx.core.floor.player);
            game::place_body_safely(ctx.core.floor.reg, ctx.core.floor.stack.layer(ctx.core.floor.layer),
                                    ctx.core.floor.player);
        }
    }

    char hostName[64] = {};
    format_npc_full_name(ctx.core.tower.pool, res.hostId, hostName, sizeof hostName);
    const std::uint16_t fac = ctx.core.tower.pool.faction(res.hostId);
    const char* facName = game::faction_name(fac);
    std::snprintf(ctx.deedNote, sizeof ctx.deedNote,
                  "Пробуждение: %s (%s, этаж %d)",
                  hostName[0] != '\0' ? hostName : "Жилец Дома",
                  facName, ctx.core.floor.number);
    ctx.deedNoteAt = ctx.core.tower.passport.tick;
    std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                  "Переселение #%u: %s (этаж %d)",
                  static_cast<unsigned>(ctx.core.tower.passport.ledger.deathCount),
                  hostName[0] != '\0' ? hostName : "Жилец Дома",
                  ctx.core.floor.number);
    std::fprintf(stderr,
                 "[jg1] reincarnated into npc=%u (%s, faction=%u, floor=%d, "
                 "deaths=%u)\n",
                 static_cast<unsigned>(res.hostId), hostName,
                 static_cast<unsigned>(fac), ctx.core.floor.number,
                 static_cast<unsigned>(ctx.core.tower.passport.ledger.deathCount));

    menu_start_playing(ctx);
    if (!ctx.autoStand && !ctx.shotPath)
        (void)save_run_now(ctx, lift, AutosaveReason::RunStart);
    return true;
}

void process_save_and_run_requests(AppState& ctx, LiftRideState& lift) {
    if (ctx.reincarnateWanted) {
        ctx.reincarnateWanted = false;
        (void)perform_reincarnate(ctx, lift);
    }
    if (ctx.newRunWanted) {
        const bool wipe = ctx.newRunWipeSlot;
        const bool enter = ctx.newRunEnterPlaying;
        ctx.newRunWanted = false;
        ctx.newRunWipeSlot = false;
        ctx.newRunEnterPlaying = false;
        reset_to_new_run(ctx, lift, wipe, enter);
    }
    if (ctx.saveWanted && lift_idle(ctx)) {
        ctx.saveWanted = false;
        if (save_run_now(ctx, lift, AutosaveReason::Manual)) {
            std::snprintf(ctx.saveLine, sizeof ctx.saveLine, "Сохранено");
        } else {
            char runPath[1024];
            ctx.floorIo.run_save_path(runPath, sizeof runPath);
            std::snprintf(ctx.saveLine, sizeof ctx.saveLine,
                          "ОШИБКА СОХРАНЕНИЯ: не удалось записать %s",
                          runPath);
        }
        std::fprintf(stderr, "[save] %s\n", ctx.saveLine);
        if (ctx.core.floor.reg.valid(ctx.core.floor.player) && ctx.core.floor.reg.all_of<Look>(ctx.core.floor.player)) {
            const vec3& sp = ctx.core.floor.reg.get<const Transform>(ctx.core.floor.player).pos;
            const LookAngles sa =
                camera_angles(ctx.core.floor.reg.get<const Look>(ctx.core.floor.player).dir, player_frame(ctx));
            std::fprintf(
                stderr,
                "[save] тело @%.2f,%.2f,%.2f, взгляд yaw %.3f pitch %.3f\n",
                static_cast<double>(sp.x), static_cast<double>(sp.y),
                static_cast<double>(sp.z), static_cast<double>(sa.yaw),
                static_cast<double>(sa.pitch));
        }
    } else if (ctx.saveWanted && !lift_idle(ctx)) {
        ctx.saveWanted = false;
        std::snprintf(ctx.deedNote, sizeof ctx.deedNote,
                      "Подождите окончания поездки на лифте");
        ctx.deedNoteAt = ctx.core.tower.passport.tick;
    }
    if (ctx.loadWanted) {
        perform_load_run(ctx, lift);
    }
    if (ctx.pauseMenuReturnWanted && lift_idle(ctx)) {
        ctx.pauseMenuReturnWanted = false;
        if (!ctx.autoStand && !ctx.shotPath && ctx.core.floor.reg.valid(ctx.core.floor.player) &&
            !ctx.core.floor.reg.any_of<game::Dead, game::Corpse>(ctx.core.floor.player)) {
            (void)save_run_now(ctx, lift, AutosaveReason::CleanExit);
        }
        ctx.newRunWanted = true;
        ctx.newRunWipeSlot = false;
        ctx.newRunEnterPlaying = false;
    }
    if (ctx.runStartAutosaveWanted && lift_idle(ctx) &&
        ctx.shell.playing() && ctx.core.floor.reg.valid(ctx.core.floor.player) &&
        !ctx.core.floor.reg.any_of<game::Dead, game::Corpse>(ctx.core.floor.player)) {
        ctx.runStartAutosaveWanted = false;
        (void)save_run_now(ctx, lift, AutosaveReason::RunStart);
    }
}

void step_lift_ride_machine(AppState& ctx, LiftRideState& lift) {
    game::LiftState& l = ctx.core.floor.lift;
    if (l.phase == game::LiftPhase::Seam && !l.seamSynced) {
        land_armed_autosave(ctx, lift);
        sync_seam(ctx, ctx.core.floor.layer, false);
        l.seamSynced = true;
    }
    if (l.phase == game::LiftPhase::Upload && !l.uploaded) {
        const auto tS = std::chrono::steady_clock::now();
        game::record_floor(ctx.core.tower.passport.ledger, ctx.core.floor.number);
        stop_spatial_audio(ctx);
        crash_log_set_floor_seed(ctx.core.tower.floors.seed_of(ctx.core.floor.number));
        arrive_upload(ctx, lift, ctx.core.floor.layer, true);
        std::fprintf(stderr, "[lift] swap: upload %.0f ms\n",
                     elapsed_ms(tS, std::chrono::steady_clock::now()));
        l.uploaded = true;
    }
    l.shellHold = ctx.mediumPass.wakes_pending() ||
                  ctx.voxelMirror.entry_upload_pending();
    if (ctx.voxelMirror.entry_upload_pending())
        ctx.voxelMirror.upload_entry_step(ctx.core.floor.stack.layer(ctx.core.floor.layer));
    if (lift.rideAutosaveArmed && ctx.core.streamer.fold_ready()) {
        lift.rideAutosaveArmed = false;
        bool ok = false;
        if (lift.rideAutosaveAlive) {
            ok = ctx.floorIo.commit_run(lift.rideAutosaveSnap, ctx.core.tower.deltas);
            if (ok) {
                (void)slot_write_meta(
                    ctx.floorIo.saveSlot,
                    build_slot_meta(lift.rideAutosaveSnap, "lift_arrival"));
                crash_log_breadcrumb("save", "lift_arrival");
            }
        }
        std::fprintf(stderr,
                     "[save] ride autosave: run.sav %s (deferred, "
                     "departed floor's tail landed)\n",
                     ok ? "written" : "FAILED/SKIPPED");
    }
}

}
