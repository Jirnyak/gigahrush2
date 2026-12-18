#include "app/app_render_frame.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

#include "app/app_floor_setup.h"
#include "app/app_light_bridge.h"
#include "app/app_particle_bridge.h"
#include "app/app_paths.h"
#include "app/app_prof_stats.h"
#include "app/crash_log.h"
#include "app/settings_ui.h"
#include "core/calendar.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/combat.h"
#include "game/door.h"
#include "game/fast_travel.h"
#include "game/floor_registry.h"
#include "game/floor_stream.h"
#include "game/rebake.h"
#include "game/rpg.h"
#include "render/body_instances.h"
#include "render/crt_style.h"
#include "render/gpu_cull_pass.h"
#include "render/gpu_light_grid.h"
#include "render/gpu_medium_pass.h"
#include "render/gpu_timer.h"
#include "render/imgui_layer.h"
#include "render/material_textures.h"
#include "render/prop_pass.h"
#include "render/raymarch_pass.h"
#include "render/verlet_pass.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h"
#include "render/vk_swapchain.h"
#include "render/voxel_mirror.h"
#include "sim/presence.h"
#include "world/destruct.h"
#include "world/world.h"

namespace giga::app {

namespace {

constexpr int kMaxCaptureRetries = 8;

void ensure_shot_parent_dir(const char* shotPath) {
    if (!shotPath || !*shotPath) return;
    const std::filesystem::path p = fs_path_from_utf8(shotPath);
    const std::filesystem::path parent = p.parent_path();
    if (parent.empty()) return;
    std::error_code ec;
    if (!std::filesystem::is_directory(parent, ec)) {
        ec.clear();
        std::filesystem::create_directories(parent, ec);
    }
}

void emit_geom_changed(RenderFrameCtx& ctx, game::GeomWriter who, LayerId layer,
                       const std::vector<std::uint32_t>& cells,
                       std::uint32_t seed) {
    if (ctx.onGeomChanged) ctx.onGeomChanged(ctx.cbUser, who, layer, cells, seed);
}

struct ShotEmitStamp {
    Entity shooter = entt::null;
    std::uint64_t startTick = UINT64_MAX;
};

struct CombatPulseState {
    std::uint64_t lastShootStart[2] = {UINT64_MAX, UINT64_MAX};
    std::uint64_t lastReloadDoneStart[2] = {UINT64_MAX, UINT64_MAX};
    std::uint64_t lastHurlStart[2] = {UINT64_MAX, UINT64_MAX};
    std::uint32_t lastDryFireTick[2] = {UINT32_MAX, UINT32_MAX};
    std::uint64_t lastSwingStart[2] = {UINT64_MAX, UINT64_MAX};
    std::uint64_t lastOffenceTick = UINT64_MAX;
    float muzzleFlashSec = 0.0f;
    float muzzleFlashDur = 0.060f;
    float muzzleRadiusM = 8.0f;
    float muzzlePower = 2.8f;
    vec3 muzzleColor{1.0f, 0.72f, 0.30f};
    float recoilKick = 0.0f;
    float recoilKickVel = 0.0f;
    float recoilRoll = 0.0f;
    float recoilRollVel = 0.0f;
    float impactPulse = 0.0f;
    std::uint32_t recoilSignFlip = 0u;
    ShotEmitStamp muzzleRing[16]{};
    std::uint32_t muzzleCursor = 0u;
};

CombatPulseState g_combatPulse{};

void step_critically_damped(float& pos, float& vel, float omega, float dt) noexcept {
    if (!std::isfinite(pos) || !std::isfinite(vel) || !(dt > 0.0f)) {
        pos = 0.0f;
        vel = 0.0f;
        return;
    }
    const float e = std::exp(-omega * dt);
    const float c = vel + omega * pos;
    pos = (pos + c * dt) * e;
    vel = (vel - omega * c * dt) * e;
    if (std::fabs(pos) < 1e-5f && std::fabs(vel) < 1e-4f) {
        pos = 0.0f;
        vel = 0.0f;
    }
}

float camera_recoil_impulse(game::ItemId item) noexcept {
    const game::RangedDef* def = game::ranged_for_item(item);
    if (def == nullptr) return 0.55f;
    const float pellets = static_cast<float>(def->pellets > 0u ? def->pellets : 1u);
    const float energy = static_cast<float>(def->dmg) * pellets;
    const float v = game::proj_speed_mps(def->projSpeedDmps);
    const float velScale = 0.35f + 0.65f * std::fmin(v, 1000.0f) * 0.002f;
    const float massKg =
        std::fmax(0.5f, static_cast<float>(game::item_def(item).massG) * 0.001f);
    const float raw =
        std::sqrt(std::fmax(energy, 0.0f)) * velScale / std::pow(massKg, 0.45f);
    return std::isfinite(raw) ? std::clamp(raw * 0.16f, 0.15f, 1.8f) : 0.55f;
}

bool muzzle_stamp_claim(CombatPulseState& st, Entity shooter, std::uint64_t startTick) noexcept {
    for (const ShotEmitStamp& s : st.muzzleRing)
        if (s.shooter == shooter && s.startTick == startTick) return false;
    st.muzzleRing[st.muzzleCursor & 15u] = ShotEmitStamp{shooter, startTick};
    ++st.muzzleCursor;
    return true;
}

// Пейсер кадра по ui_runtime_config().fpsCap: грубая часть — SDL_DelayNS,
// хвост — короткий спин (<0.5 мс); во время --shot кадр не придерживаем.
void pace_frame_to_cap() noexcept {
    const int cap = std::clamp(ui_runtime_config().fpsCap, 0, 1000);
    if (cap <= 0) return;
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    if (freq <= 0.0) return;
    static double nextDeadline = 0.0;
    const double now = static_cast<double>(SDL_GetPerformanceCounter()) / freq;
    const double interval = 1.0 / static_cast<double>(cap);
    if (nextDeadline == 0.0 || now - nextDeadline > 0.25) {
        nextDeadline = now + interval;
        return;
    }
    const double remain = nextDeadline - now;
    if (remain > 0.0) {
        if (remain > 0.0005) {
            const std::uint64_t sleepNs =
                static_cast<std::uint64_t>((remain - 0.0005) * 1e9);
            if (sleepNs > 0u) SDL_DelayNS(sleepNs);
        }
        while (static_cast<double>(SDL_GetPerformanceCounter()) / freq <
               nextDeadline) {
        }
    }
    nextDeadline += interval;
}

}

void render_frame_prep_physics(RenderFrameState& st, RenderFrameCtx& ctx) {
    if (!ctx.doorDirty.empty()) {
        emit_geom_changed(ctx, game::GeomWriter::Door, ctx.activeLayer,
                          ctx.doorDirty, 0xD00Du);
        if (ctx.activeLayer != kInvalidLayer)
            ctx.nav.sync_sound_doors(ctx.stack.layer(ctx.activeLayer), ctx.doors);
        ctx.doorDirty.clear();
    }
    if (!ctx.doorDirtyBuilt.empty()) {
        emit_geom_changed(ctx, game::GeomWriter::Door, ctx.doorDirtyBuiltLayer,
                          ctx.doorDirtyBuilt, 0xD00Du);
        if (ctx.doorDirtyBuiltLayer == ctx.activeLayer &&
            ctx.activeLayer != kInvalidLayer) {
            ctx.nav.sync_sound_doors(ctx.stack.layer(ctx.activeLayer), ctx.doors);
        }
        ctx.doorDirtyBuilt.clear();
    }

    if (ctx.prof.regrowWatch >= 2 && ctx.activeLayer != kInvalidLayer) {
        regrow_check(ctx.prof.regrowRing, ctx.prof.regrowVerifies,
                     ctx.stack.layer(ctx.activeLayer), ctx.voxelMirror, "двери",
                     ctx.simTick);
    }

    if (!ctx.antourageFalling.empty() && ctx.activeLayer != kInvalidLayer) {
        game::antourage_detach_step(ctx.stack.layer(ctx.activeLayer),
                                    ctx.antourageFalling, ctx.frameDt);
    }
    st.wireAliveFrame.clear();
    st.wirePinsFrame.clear();
    st.clothAliveFrame.clear();
    st.clothPinsFrame.clear();
    if (ctx.verletPass.ready() && ctx.activeLayer != kInvalidLayer &&
        (ctx.verletPass.chain_count() > 0 || ctx.verletPass.sheet_count() > 0)) {
        if (const game::AntourageBake* ab =
                ctx.streamer.antourage_at_layer(ctx.registry, ctx.activeLayer)) {
            if (ctx.verletPass.chain_count() > 0) {
                if (ctx.wireClockReset || st.wireFallFloor != ctx.currentFloor ||
                    st.wireFallLayer != ctx.activeLayer ||
                    st.wireFall.left.size() != ab->wires.size()) {
                    st.wireFall.clear();
                    st.wireFallFloor = ctx.currentFloor;
                    st.wireFallLayer = ctx.activeLayer;
                    ctx.wireClockReset = false;
                }
                st.wirePinsFrame.reserve(ab->wires.size());
                st.wireAliveFrame.reserve(ab->wires.size());
                for (std::size_t wi = 0; wi < ab->wires.size(); ++wi) {
                    const std::uint8_t m = game::wire_live_pins(ab->wires[wi]);
                    st.wirePinsFrame.push_back(m);
                    st.wireAliveFrame.push_back(
                        st.wireFall.step(wi, m != 0u, ctx.frameDt) ? 1u : 0u);
                }
            }
            if (ctx.verletPass.sheet_count() > 0) {
                if (ctx.clothClockReset || st.clothFallFloor != ctx.currentFloor ||
                    st.clothFallLayer != ctx.activeLayer ||
                    st.clothFall.left.size() != ab->cloths.size()) {
                    st.clothFall.clear();
                    st.clothFallFloor = ctx.currentFloor;
                    st.clothFallLayer = ctx.activeLayer;
                    ctx.clothClockReset = false;
                }
                st.clothPinsFrame.reserve(ab->cloths.size());
                st.clothAliveFrame.reserve(ab->cloths.size());
                for (std::size_t si = 0; si < ab->cloths.size(); ++si) {
                    const std::uint32_t m =
                        game::cloth_live_pins(ab->cloths[si]);
                    st.clothPinsFrame.push_back(m);
                    st.clothAliveFrame.push_back(
                        st.clothFall.step(si, m != 0u, ctx.frameDt) ? 1u : 0u);
                }
            }
        }
    }

    if (ctx.prof.regrowWatch >= 2 && ctx.activeLayer != kInvalidLayer) {
        regrow_check(ctx.prof.regrowRing, ctx.prof.regrowVerifies,
                     ctx.stack.layer(ctx.activeLayer), ctx.voxelMirror,
                     "перед-рендером", ctx.simTick);
    }
    ctx.prof.frameMark.simMs =
        std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - ctx.prof.frameT0)
            .count();
    ++ctx.prof.profSpans;
    if (ctx.renderer.deviceLost) {
        crash_log_write_fatal("VK_ERROR_DEVICE_LOST — устройство Vulkan потеряно");
        ctx.running = false;
    }
    if (!ctx.shotPath && !ctx.renderer.deviceLost) {
        if (ctx.materialTex.check_vram_governor(ctx.device, ctx.simFrozen))
            ctx.texMipSkipState = static_cast<int>(ctx.materialTex.mip_skip());
    }
}

bool render_frame_record(RenderFrameState& st, RenderFrameCtx& ctx) {
    if (!ctx.renderer.begin_frame_cmd(ctx.window)) return false;

    VkCommandBuffer cmd = ctx.renderer.current_cmd();
    // по модулю цикла: часы едут в сейв, а float за часы игры теряет миллисекунды и мерцание грубеет
    const float currentTimeSec =
        static_cast<float>(ctx.simTick & (kCycleTicks - 1)) * kSimDt;

    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::LightGrid);
    if (ctx.lightGrid.ready() && !skip_pass("lightgrid")) {
        if (ctx.nav.take_light_swap() && ctx.nav.light_vis().valid()) {
            const auto ctSw = std::chrono::steady_clock::now();
            ctx.lightGrid.upload_baked_grid(
                ctx.nav.light_vis().cells.data(),
                ctx.nav.light_vis().cells.size(),
                static_cast<std::uint32_t>(ctx.nav.light_gen()));
            ctx.lightBridge.lightVisTableGen = ctx.nav.light_table_baked_tag();
            light_log("[slots] full light bake landed at gen %u — dead "
                      "slots below it are now recyclable\n",
                      ctx.lightBridge.lightVisTableGen);
            ctx.prof.frameMark.lightSwapMs = carve_ms_since(ctSw);
            std::fprintf(stderr,
                         "[carve] light_swap upload %.2f ms (gen %llu)\n",
                         static_cast<double>(ctx.prof.frameMark.lightSwapMs),
                         static_cast<unsigned long long>(ctx.nav.light_gen()));
        }
        {
            const std::vector<std::uint32_t>* patchCells = nullptr;
            if (ctx.nav.take_light_patch(&patchCells) &&
                ctx.nav.light_vis().valid()) {
                const auto ctPt = std::chrono::steady_clock::now();
                ctx.lightGrid.upload_baked_cells(
                    ctx.nav.light_vis().cells.data(),
                    ctx.nav.light_vis().cells.size(), patchCells->data(),
                    patchCells->size(),
                    static_cast<std::uint32_t>(ctx.nav.light_gen()));
                std::fprintf(stderr,
                             "[carve] light_patch upload %zu cells %.2f ms "
                             "(gen %llu)\n",
                             patchCells->size(), carve_ms_since(ctPt),
                             static_cast<unsigned long long>(ctx.nav.light_gen()));
            }
        }
        const auto ctLg = std::chrono::steady_clock::now();
        ctx.lightBridge.collect_scene_lights(ctx.lightGrid, ctx.camMat.eye,
                                             currentTimeSec, ctx.reg,
                                             ctx.activeLayer, ctx.simTick);
        if (!ctx.shotPath && !ctx.simFrozen && ctx.player != entt::null &&
            ctx.reg.valid(ctx.player)) {
            const float dt = std::clamp(ctx.frameDt, 0.0f, 0.05f);
            const bool safeMode = ctx.style.safeNoFlicker || ui_runtime_config().safeNoFlicker;
            const float safeScale = safeMode ? 0.55f : 1.0f;
            g_combatPulse.muzzleFlashSec =
                std::max(0.0f, g_combatPulse.muzzleFlashSec - dt);
            step_critically_damped(g_combatPulse.recoilKick, g_combatPulse.recoilKickVel,
                                   26.0f, dt);
            step_critically_damped(g_combatPulse.recoilRoll, g_combatPulse.recoilRollVel,
                                   22.0f, dt);
            g_combatPulse.impactPulse *= std::exp(-dt * 14.0f);
            if (g_combatPulse.impactPulse < 1e-4f) g_combatPulse.impactPulse = 0.0f;
            if (const auto* act = ctx.reg.try_get<const game::Acting>(ctx.player)) {
                for (int h = 0; h < 2; ++h) {
                    const game::ActSlot hs =
                        h == 0 ? game::ActSlot::HandL : game::ActSlot::HandR;
                    const game::ActWindow& w = game::act_slot(*act, hs);
                    if (game::act_busy(w, ctx.simTick) &&
                        w.action == game::kActShoot &&
                        w.startTick != g_combatPulse.lastShootStart[h] &&
                        game::act_elapsed(w, ctx.simTick) <= 6u) {
                        g_combatPulse.lastShootStart[h] = w.startTick;
                        const float rawImp = camera_recoil_impulse(w.item);
                        const float imp = rawImp * safeScale;
                        g_combatPulse.recoilKickVel =
                            std::min(g_combatPulse.recoilKickVel + 0.95f * imp, 1.65f);
                        const float side = h == 0 ? -1.0f : 1.0f;
                        const float jitter =
                            ((++g_combatPulse.recoilSignFlip & 1u) != 0u) ? 1.0f : 0.72f;
                        g_combatPulse.recoilRollVel =
                            std::clamp(g_combatPulse.recoilRollVel + side * 0.28f * imp * jitter,
                                       -0.55f, 0.55f);
                        g_combatPulse.impactPulse =
                            std::min(1.0f, g_combatPulse.impactPulse + 0.52f * safeScale);
                        const float flashDur = safeMode ? 0.045f : 0.060f;
                        if (g_combatPulse.muzzleFlashSec < flashDur) {
                            g_combatPulse.muzzleFlashSec = flashDur;
                            g_combatPulse.muzzleFlashDur = flashDur;
                            g_combatPulse.muzzleRadiusM = 6.5f + 2.2f * rawImp;
                            g_combatPulse.muzzlePower =
                                std::clamp(1.35f + 0.95f * rawImp, 1.2f, 2.8f) * safeScale;
                            g_combatPulse.muzzleColor = vec3{1.0f, 0.72f, 0.30f};
                        }
                    } else if (game::act_busy(w, ctx.simTick) &&
                               w.action == game::kActSwing &&
                               w.startTick != g_combatPulse.lastSwingStart[h] &&
                               game::act_elapsed(w, ctx.simTick) >= w.applyTicks) {
                        g_combatPulse.lastSwingStart[h] = w.startTick;
                        const float side = h == 0 ? -1.0f : 1.0f;
                        const game::MeleeDef* md = game::melee_for_item(w.item);
                        const float dmg = static_cast<float>(
                            md != nullptr ? md->dmg : game::unarmed_melee().dmg);
                        const float heft =
                            std::clamp(std::sqrt(std::max(dmg, 1.0f)) * 0.24f, 0.45f, 1.45f) *
                            safeScale;
                        g_combatPulse.recoilKickVel =
                            std::min(g_combatPulse.recoilKickVel + 0.36f * heft, 1.15f);
                        g_combatPulse.recoilRollVel =
                            std::clamp(g_combatPulse.recoilRollVel + side * 0.26f * heft,
                                       -0.48f, 0.48f);
                        g_combatPulse.impactPulse =
                            std::min(1.0f, g_combatPulse.impactPulse + 0.34f * heft);
                    } else if (game::act_busy(w, ctx.simTick) &&
                               w.action == game::kActHurl &&
                               w.startTick != g_combatPulse.lastHurlStart[h] &&
                               game::act_elapsed(w, ctx.simTick) <= 6u) {
                        g_combatPulse.lastHurlStart[h] = w.startTick;
                        const float side = h == 0 ? -1.0f : 1.0f;
                        g_combatPulse.recoilKickVel =
                            std::clamp(g_combatPulse.recoilKickVel + 0.65f * safeScale,
                                       -0.5f, 1.4f);
                        g_combatPulse.recoilRollVel =
                            std::clamp(g_combatPulse.recoilRollVel + side * 0.40f * safeScale,
                                       -0.55f, 0.55f);
                        g_combatPulse.impactPulse =
                            std::min(1.0f, g_combatPulse.impactPulse + 0.24f * safeScale);
                    } else if (w.action == game::kActReload && w.applied != 0u &&
                               w.startTick != g_combatPulse.lastReloadDoneStart[h]) {
                        g_combatPulse.lastReloadDoneStart[h] = w.startTick;
                        const float side = h == 0 ? -1.0f : 1.0f;
                        g_combatPulse.recoilKickVel =
                            std::clamp(g_combatPulse.recoilKickVel + 0.16f * safeScale,
                                       -0.5f, 1.2f);
                        g_combatPulse.recoilRollVel =
                            std::clamp(g_combatPulse.recoilRollVel - side * 0.14f * safeScale,
                                       -0.45f, 0.45f);
                    }
                }
                if (const auto* ht = ctx.reg.try_get<const game::HandTrigger>(ctx.player)) {
                    const auto* pr = ctx.reg.try_get<const game::PlayerRanged>(ctx.player);
                    const std::uint8_t edge = static_cast<std::uint8_t>(ht->sockets & ~ht->held);
                    if (pr != nullptr && edge != 0u) {
                        for (int h = 0; h < 2; ++h) {
                            if ((edge & (1u << h)) == 0u) continue;
                            if (pr->hand[h].weapon == game::kInvalidItem) continue;
                            if (ht->tick == g_combatPulse.lastDryFireTick[h]) continue;
                            const game::ActSlot hs =
                                h == 0 ? game::ActSlot::HandL : game::ActSlot::HandR;
                            if (game::act_busy(game::act_slot(*act, hs), ctx.simTick)) continue;
                            g_combatPulse.lastDryFireTick[h] = ht->tick;
                            const float side = h == 0 ? -1.0f : 1.0f;
                            g_combatPulse.recoilKickVel =
                                std::clamp(g_combatPulse.recoilKickVel - 0.14f * safeScale,
                                           -0.45f, 1.2f);
                            g_combatPulse.recoilRollVel =
                                std::clamp(g_combatPulse.recoilRollVel + side * 0.08f * safeScale,
                                           -0.45f, 0.45f);
                        }
                    }
                }
            }
            if (ctx.prof.carveT.carved && ctx.prof.carveT.cells > 0u) {
                const float breach =
                    std::clamp(static_cast<float>(ctx.prof.carveT.cells) / 28.0f, 0.22f, 1.0f);
                const float brSign =
                    ((++g_combatPulse.recoilSignFlip & 1u) != 0u) ? 1.0f : -1.0f;
                g_combatPulse.recoilKickVel =
                    std::min(g_combatPulse.recoilKickVel + 1.55f * breach * safeScale, 2.10f);
                g_combatPulse.recoilRollVel =
                    std::clamp(g_combatPulse.recoilRollVel + brSign * 0.85f * breach * safeScale,
                               -0.65f, 0.65f);
                g_combatPulse.impactPulse =
                    std::min(1.0f, g_combatPulse.impactPulse + 0.72f * breach * safeScale);
                if (breach >= 0.45f) {
                    g_combatPulse.muzzleFlashSec =
                        std::max(g_combatPulse.muzzleFlashSec, 0.085f);
                    g_combatPulse.muzzleFlashDur = 0.085f;
                    g_combatPulse.muzzleRadiusM = 12.0f;
                    g_combatPulse.muzzlePower = 3.4f * breach * safeScale;
                    g_combatPulse.muzzleColor = vec3{1.0f, 0.56f, 0.18f};
                }
            }
            if (const auto* off = ctx.reg.try_get<const game::Offence>(ctx.player);
                off != nullptr && off->tick != g_combatPulse.lastOffenceTick &&
                ctx.simTick >= off->tick && ctx.simTick - off->tick <= 12u) {
                g_combatPulse.lastOffenceTick = off->tick;
                const vec3 right = normalize(cross(ctx.camMat.forward, ctx.worldUp));
                const vec3 toSrc = wrap_delta3(ctx.camMat.eye, off->from, kWorldExtent);
                const float side = dot(toSrc, right) >= 0.0f ? -1.0f : 1.0f;
                g_combatPulse.recoilKickVel =
                    std::clamp(g_combatPulse.recoilKickVel + 0.42f * safeScale, -0.8f, 1.2f);
                g_combatPulse.recoilRollVel =
                    std::clamp(g_combatPulse.recoilRollVel + side * 0.48f * safeScale,
                               -0.65f, 0.65f);
                g_combatPulse.impactPulse =
                    std::min(1.0f, g_combatPulse.impactPulse + 0.45f * safeScale);
            }
            g_combatPulse.recoilKick = std::clamp(g_combatPulse.recoilKick, -0.04f, 0.075f);
            g_combatPulse.recoilRoll = std::clamp(g_combatPulse.recoilRoll, -0.045f, 0.045f);
            static vec3 sLastPlayerMuzzlePos{0.0f, 0.0f, 0.0f};
            static bool sHasPlayerMuzzlePos = false;
            if (ctx.verletPass.ready() && ctx.activeLayer != kInvalidLayer) {
                gpu::GpuParticle muzzleFx[64];
                std::uint32_t muzzleCount = 0u;
                auto push_fx = [&](const gpu::GpuParticle& p) {
                    if (muzzleCount < 64u) muzzleFx[muzzleCount++] = p;
                };
                auto shootView = ctx.reg.view<const game::Acting, const Transform>(
                    entt::exclude<game::Dead, game::Corpse>);
                for (auto se : shootView) {
                    const Transform& tr = shootView.get<const Transform>(se);
                    if (tr.layer != ctx.activeLayer) continue;
                    const game::Acting& act = shootView.get<const game::Acting>(se);
                    for (int h = 0; h < 2; ++h) {
                        const game::ActWindow& w = game::act_slot(
                            act, h == 0 ? game::ActSlot::HandL : game::ActSlot::HandR);
                        if (!game::act_busy(w, ctx.simTick) || w.action != game::kActShoot)
                            continue;
                        if (game::act_elapsed(w, ctx.simTick) > 2u) continue;
                        if (!muzzle_stamp_claim(g_combatPulse, se, w.startTick)) continue;
                        const Look* lk = ctx.reg.try_get<const Look>(se);
                        const vec3 fwd = (lk != nullptr && dot(lk->dir, lk->dir) > 1e-6f)
                                             ? normalize(lk->dir)
                                             : vec3{1.0f, 0.0f, 0.0f};
                        const vec3 upRef = std::fabs(dot(fwd, ctx.worldUp)) > 0.96f
                                               ? vec3{1.0f, 0.0f, 0.0f}
                                               : ctx.worldUp;
                        const vec3 right = normalize(cross(fwd, upRef));
                        const vec3 up = normalize(cross(right, fwd));
                        vec3 mPos = wrap_pos(tr.pos + fwd * 0.72f, kWorldExtent);
                        if (const BodyParts* bp = ctx.reg.try_get<const BodyParts>(se);
                            bp != nullptr && bp->count > 0u) {
                            for (std::uint8_t i = bp->count; i > 0u; --i) {
                                const BodyPart& part = bp->part[i - 1u];
                                if (part.matId == 0u) continue;
                                mPos = wrap_pos(
                                    part.pos +
                                        quat_rotate(part.q, vec3{part.half.x + 0.05f, 0.0f, 0.01f}),
                                    kWorldExtent);
                                break;
                            }
                        }
                        if (se == ctx.player) {
                            sLastPlayerMuzzlePos = mPos;
                            sHasPlayerMuzzlePos = true;
                        }
                        std::uint32_t rng =
                            (static_cast<std::uint32_t>(w.startTick) ^
                             static_cast<std::uint32_t>(entt::to_integral(se))) *
                                0x9E3779B9u +
                            1u;
                        auto next_signed = [&rng]() -> float {
                            rng ^= rng << 13;
                            rng ^= rng >> 17;
                            rng ^= rng << 5;
                            return static_cast<float>(static_cast<std::int32_t>(rng) >> 8) *
                                   (1.0f / 8388608.0f);
                        };
                        for (int k = 0; k < 2; ++k) {
                            gpu::GpuParticle wisp{};
                            const float life = 0.20f + 0.06f * (next_signed() * 0.5f + 0.5f);
                            const vec3 wp =
                                wrap_pos(mPos + fwd * (0.045f + 0.035f * static_cast<float>(k)) +
                                             right * (next_signed() * 0.014f) +
                                             up * (next_signed() * 0.010f),
                                         kWorldExtent);
                            const vec3 wv = fwd * (2.8f + 0.9f * static_cast<float>(k)) +
                                            up * (0.42f + 0.18f * (next_signed() * 0.5f + 0.5f)) +
                                            right * (next_signed() * 0.32f);
                            wisp.posLife = vec4{wp.x, wp.y, wp.z, life};
                            wisp.velTotal = vec4{wv.x, wv.y, wv.z, 1.55f};
                            wisp.colorSize =
                                vec4{0.58f, 0.56f, 0.52f, 0.026f + 0.006f * static_cast<float>(k)};
                            wisp.phys = vec4{-0.12f, 0.86f, 0.0f, 0.0f};
                            push_fx(wisp);
                        }
                        if (!safeMode) {
                            gpu::GpuParticle core{};
                            const vec3 cp = wrap_pos(mPos + fwd * 0.03f, kWorldExtent);
                            const vec3 cv = fwd * 1.15f;
                            core.posLife = vec4{cp.x, cp.y, cp.z, 0.030f};
                            core.velTotal = vec4{cv.x, cv.y, cv.z, 0.046f};
                            core.colorSize = vec4{1.0f, 0.78f, 0.36f, 0.048f};
                            core.phys = vec4{0.0f, 0.90f, 0.0f, 225.0f};
                            push_fx(core);
                            for (int k = 0; k < 2; ++k) {
                                gpu::GpuParticle jet{};
                                const vec3 jp = wrap_pos(mPos + fwd * 0.055f, kWorldExtent);
                                const vec3 jv = fwd * (4.4f + 1.1f * static_cast<float>(k)) +
                                                right * (next_signed() * 0.55f) +
                                                up * (next_signed() * 0.45f);
                                jet.posLife =
                                    vec4{jp.x, jp.y, jp.z, 0.038f + 0.008f * static_cast<float>(k)};
                                jet.velTotal = vec4{jv.x, jv.y, jv.z, 0.068f};
                                jet.colorSize = vec4{1.0f, 0.68f, 0.24f, 0.015f};
                                jet.phys = vec4{0.15f, 0.92f, 0.0f, 235.0f};
                                push_fx(jet);
                            }
                        }
                    }
                }
                if (muzzleCount > 0u) ctx.verletPass.spawn_particles(muzzleFx, muzzleCount);
            }
            if (g_combatPulse.muzzleFlashSec > 0.0f &&
                g_combatPulse.muzzleFlashDur > 0.0f) {
                const float f = std::clamp(
                    g_combatPulse.muzzleFlashSec / g_combatPulse.muzzleFlashDur,
                    0.0f, 1.0f);
                const vec3 muzzlePos =
                    sHasPlayerMuzzlePos
                        ? sLastPlayerMuzzlePos
                        : wrap_pos(ctx.camMat.eye + ctx.camMat.forward * 0.75f, kWorldExtent);
                ctx.lightGrid.add_light(muzzlePos, g_combatPulse.muzzleRadiusM,
                                        g_combatPulse.muzzleColor,
                                        g_combatPulse.muzzlePower * f * f);
            } else {
                sHasPlayerMuzzlePos = false;
            }
        } else {
            g_combatPulse.recoilKick = 0.0f;
            g_combatPulse.recoilKickVel = 0.0f;
            g_combatPulse.recoilRoll = 0.0f;
            g_combatPulse.recoilRollVel = 0.0f;
            g_combatPulse.impactPulse = 0.0f;
        }
        {
            static const bool kPresenceDbg =
                std::getenv("GIGA_PRESENCE_DBG") != nullptr;
            if (kPresenceDbg && (st.presenceDbgFrame++ % 120u) == 0u)
                giga::presence_report();
        }
        if (!ctx.shotPath)
            ctx.lightGrid.set_adaptive_shadow_budget(ctx.renderer.gpu_frame_ms());
        ctx.lightGrid.update_and_dispatch(cmd);
        if (ctx.prof.carveT.carved) ctx.prof.carveT.lgridMs = carve_ms_since(ctLg);
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::LightGrid);

    {
        const bool fallingActive = !ctx.antourageFalling.empty();
        if (ctx.propPassNeedsRebuild && ctx.activeLayer != kInvalidLayer) {
            const auto ctPs = std::chrono::steady_clock::now();
            ctx.particleBridge.merge_ecs_prop_meshes(
                ctx.reg, ctx.activeLayer, ctx.propPass,
                ctx.streamer.antourage_at_layer(ctx.registry, ctx.activeLayer),
                &ctx.dripEmitters, &ctx.antourageFalling);
            const float psMs = carve_ms_since(ctPs);
            ctx.prof.carveT.propSkinMs += psMs;
            ctx.prof.frameMark.propSkinMs += psMs;
        } else if (fallingActive || st.fallingWasActive) {
            ctx.particleBridge.emit_prop_instances(ctx.propPass,
                                                   &ctx.antourageFalling);
        }
        st.fallingWasActive = fallingActive;
    }

    const float cullFogEnd = kWorldExtent * kFogEndFrac;
    ctx.bodiesCollected = 0;
    if (!skip_pass("bodies"))
        ctx.bodiesCollected = gpu::collect_body_instances(
            ctx.reg, ctx.activeLayer, ctx.camMat.eye, cullFogEnd, ctx.propPass);
    else
        ctx.propPass.clear_dynamic();

    static const bool noGpuCull = std::getenv("GIGA_NO_GPU_CULL") != nullptr;
    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::Cull);
    if (!noGpuCull && ctx.cullPass.ready() && ctx.propPass.ready()) {
        ctx.propPass.set_use_gpu_culling(true);
        mat4 cullView = ctx.camMat.view;
        if (ctx.stereoFrame) {
            const float back = gpu::stereo_cull_pullback(
                ctx.vrIpd, ctx.stereoCam.left.proj.m[0]);
            cullView = mat4_lookAt(ctx.camMat.eye - ctx.camMat.forward * back,
                                   ctx.camMat.eye - ctx.camMat.forward * back +
                                       ctx.camMat.forward,
                                   ctx.worldUp);
        }
        const mat4 vp = mat4_mul(ctx.camMat.proj, cullView);
        const std::uint32_t fIdx = ctx.renderer.currentFrame;
        const float torusPeriod = kWorldExtent;
        ctx.propPass.upload_instances(fIdx);
        for (int r = 0; r < gpu::kMeshRangeCount; ++r) {
            const std::uint32_t count = ctx.propPass.range_count(r);
            if (count == 0) continue;
            ctx.cullPass.record_cull(
                cmd, vp, ctx.camMat.eye, cullFogEnd, torusPeriod,
                ctx.propPass.instance_buffer(fIdx),
                ctx.propPass.range_offset_bytes(r), count,
                ctx.propPass.mesh(gpu::range_mesh(r)).lo,
                ctx.propPass.mesh(gpu::range_mesh(r)).hi,
                ctx.propPass.mesh(gpu::range_mesh(r)).indexCount, 0, 0, 0,
                ctx.propPass.culled_instance_buffer(fIdx),
                ctx.propPass.range_offset_bytes(r),
                ctx.propPass.indirect_cmd_buffer(r, fIdx));
        }
    } else if (ctx.propPass.ready()) {
        ctx.propPass.set_use_gpu_culling(false);
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::Cull);

    {
        st.pushBodies.clear();
        if (st.pushBodies.capacity() < gpu::kMaxPushBodies)
            st.pushBodies.reserve(gpu::kMaxPushBodies);
        for (auto e :
             ctx.reg.view<const Transform, const AABB, const Renderable>()) {
            if (ctx.reg.all_of<StaticPropTag>(e)) continue;
            const Transform& tr = ctx.reg.get<const Transform>(e);
            if (tr.layer != ctx.activeLayer) continue;
            st.pushBodies.push_back(vec4{tr.pos.x, tr.pos.y, tr.pos.z, 0.9f});
            if (st.pushBodies.size() >= gpu::kMaxPushBodies) break;
        }
        ctx.verletPass.upload_bodies(
            st.pushBodies.data(),
            static_cast<std::uint32_t>(st.pushBodies.size()));
    }

    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::SimPhysics);
    const float gpuSimDt = std::min(ctx.frameDt, 2.0f / 60.0f);
    if (ctx.verletPass.ready() && ctx.activeLayer != kInvalidLayer &&
        (ctx.verletPass.chain_count() > 0 || ctx.verletPass.sheet_count() > 0)) {
        if (ctx.verletPass.chain_count() > 0 && !st.wirePinsFrame.empty()) {
            const auto wireN =
                static_cast<std::uint32_t>(st.wirePinsFrame.size());
            ctx.verletPass.write_wire_alive(st.wireAliveFrame.data(), wireN);
            ctx.verletPass.write_wire_pins(st.wirePinsFrame.data(), wireN);
        }
        if (ctx.verletPass.sheet_count() > 0 && !st.clothPinsFrame.empty()) {
            const auto clothN =
                static_cast<std::uint32_t>(st.clothPinsFrame.size());
            ctx.verletPass.write_cloth_alive(st.clothAliveFrame.data(), clothN);
            ctx.verletPass.write_cloth_pins(st.clothPinsFrame.data(), clothN);
        }
    }

    if (!ctx.stainDirty.empty()) {
        emit_geom_changed(ctx, game::GeomWriter::Stain, ctx.activeLayer,
                          ctx.stainDirty, 0u);
        ctx.stainDirty.clear();
    }
    if (!ctx.excretedCells.empty()) {
        std::sort(ctx.excretedCells.begin(), ctx.excretedCells.end());
        ctx.excretedCells.erase(
            std::unique(ctx.excretedCells.begin(), ctx.excretedCells.end()),
            ctx.excretedCells.end());
        emit_geom_changed(ctx, game::GeomWriter::Excretion, ctx.activeLayer,
                          ctx.excretedCells, 0u);
        ctx.excretedCells.clear();
    }

    const bool mirrorCurrent =
        ctx.activeLayer != kInvalidLayer &&
        ctx.voxelMirror.holds(ctx.stack.layer(ctx.activeLayer));
    if (mirrorCurrent)
        ctx.mediumPass.drain_wakes(ctx.stack.layer(ctx.activeLayer),
                                   ctx.voxelMirror);
    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::VoxelFlush);
    const auto ctVf = std::chrono::steady_clock::now();
    if (mirrorCurrent)
        ctx.voxelMirror.flush(cmd, ctx.renderer.currentFrame,
                              ctx.stack.layer(ctx.activeLayer));
    ctx.prof.carveT.flushMs = carve_ms_since(ctVf);
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::VoxelFlush);

    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::Medium);
    if (ctx.mediumPass.ready() && !mirrorCurrent) {
        ctx.mediumSubstepsDone = ctx.simTick / 4;
    } else if (ctx.mediumPass.ready()) {
        const std::uint64_t mediumTarget = ctx.simTick / 4;
        std::uint64_t owed = mediumTarget > ctx.mediumSubstepsDone
                                 ? mediumTarget - ctx.mediumSubstepsDone
                                 : 0;
        constexpr std::uint64_t kMediumMaxPerFrame = 8;
        if (owed > kMediumMaxPerFrame) {
            std::fprintf(stderr,
                         "[medium] dropping %llu substeps after a "
                         "stall (cap %llu/frame)\n",
                         static_cast<unsigned long long>(owed - kMediumMaxPerFrame),
                         static_cast<unsigned long long>(kMediumMaxPerFrame));
            ctx.mediumSubstepsDone = mediumTarget - kMediumMaxPerFrame;
            owed = kMediumMaxPerFrame;
        }
        const CellStep md =
            regime_down(ctx.stack.layer(ctx.activeLayer).gravity().regime);
        const auto ctMedR = std::chrono::steady_clock::now();
        ctx.mediumPass.record_substeps(
            cmd, static_cast<std::uint32_t>(owed), md, ctx.mediumSubstepsDone,
            ctx.stack.layer(ctx.activeLayer), ctx.renderer.currentFrame,
            ctx.voxelMirror.flush_gen());
        ctx.prof.mediumRecMs = carve_ms_since(ctMedR);
        ctx.mediumSubstepsDone += owed;
        static const bool kMediumDbg = std::getenv("GIGA_MEDIUM_DBG") != nullptr;
        if (kMediumDbg &&
            (ctx.mediumPass.live_count() > 0 || ctx.mediumPass.overflowed()) &&
            ctx.simTick - st.mediumLastLog >= 125) {
            st.mediumLastLog = ctx.simTick;
            std::fprintf(
                stderr,
                "[medium] live %u cells (active %u), %u quanta (%.0f l), woken %u, "
                "slept %u, lazy %u, listTot %u, fade %u, skip %u, substeps %llu | шов: "
                "ждал %u кадров, снимок до %u, стояло %llu | cpu ms: apply "
                "%.2f rec %.2f%s\n",
                ctx.mediumPass.live_count(), ctx.mediumPass.active_count(),
                ctx.mediumPass.live_quanta(),
                static_cast<double>(ctx.mediumPass.live_quanta()) * 15.6,
                ctx.mediumPass.woken_total(), ctx.mediumPass.slept_total(),
                ctx.mediumPass.lazy_total(), ctx.mediumPass.list_total(),
                ctx.mediumPass.fade_total(), ctx.mediumPass.stale_skips(),
                static_cast<unsigned long long>(ctx.mediumSubstepsDone),
                ctx.mediumPass.seam_wait_frames(),
                ctx.mediumPass.seam_snapshot_max(),
                static_cast<unsigned long long>(
                    ctx.mediumPass.frozen_substeps_total()),
                static_cast<double>(ctx.prof.mediumApplyMs),
                static_cast<double>(ctx.prof.mediumRecMs),
                ctx.mediumPass.overflowed() ? " [WAKE CARRY]" : "");
        }
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::Medium);

    if (ctx.prof.carveT.carved) {
        const CarveTiming& ct = ctx.prof.carveT;
        const float compSum = ct.sphereMs + ct.lightMatMs + ct.mirrorMarkMs +
                              ct.diffMs + ct.patchMs + ct.partMs + ct.anchorMs;
        ctx.prof.frameMark.carveMs =
            ct.siteMs + ct.propSkinMs + ct.lgridMs + ct.flushMs;
        std::fprintf(
            stderr,
            "[carve] total %.2f ms (%zu cells): light_mat %.2f, "
            "prop_skin %.2f, mirror_mark %.2f, "
            "mirror_flush %.2f, lgrid %.2f, sphere %.2f, diff %.2f, "
            "patch %.2f, anchor %.2f, part %.2f, "
            "unmeasured %.2f\n",
            static_cast<double>(ct.siteMs + ct.propSkinMs + ct.lgridMs +
                                ct.flushMs),
            ct.cells, static_cast<double>(ct.lightMatMs),
            static_cast<double>(ct.propSkinMs),
            static_cast<double>(ct.mirrorMarkMs),
            static_cast<double>(ct.flushMs), static_cast<double>(ct.lgridMs),
            static_cast<double>(ct.sphereMs), static_cast<double>(ct.diffMs),
            static_cast<double>(ct.patchMs), static_cast<double>(ct.anchorMs),
            static_cast<double>(ct.partMs),
            static_cast<double>(ct.siteMs - compSum));
    }
    ctx.prof.carveT = CarveTiming{};

    if (ctx.activeLayer != kInvalidLayer) {
        ctx.verletPass.record_sim(
            cmd, gpuSimDt, ctx.stack.layer(ctx.activeLayer).gravity().global);
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::SimPhysics);

    gpu::CubePush push{};
    mat4 frameView = ctx.camMat.view;
    if (!ctx.stereoFrame &&
        (g_combatPulse.recoilKick > 0.0f ||
         std::fabs(g_combatPulse.recoilRoll) > 0.0f)) {
        const vec3 right = normalize(cross(ctx.camMat.forward, ctx.worldUp));
        const vec3 upBase = cross(right, ctx.camMat.forward);
        const vec3 kickedFwd =
            normalize(ctx.camMat.forward + upBase * g_combatPulse.recoilKick);
        const vec3 kickedUp =
            normalize(upBase + right * g_combatPulse.recoilRoll);
        frameView =
            mat4_lookAt(ctx.camMat.eye, ctx.camMat.eye + kickedFwd, kickedUp);
    }
    push.viewProj = mat4_mul(ctx.camMat.proj, frameView);
    push.camPos = vec4{ctx.camMat.eye.x, ctx.camMat.eye.y, ctx.camMat.eye.z, 0.0f};
    float psi01 = 1.0f;
    if (ctx.player != entt::null && ctx.reg.valid(ctx.player)) {
        if (const auto* rs = ctx.reg.try_get<const game::RpgStats>(ctx.player)) {
            const float cap = static_cast<float>(
                std::max<std::uint16_t>(game::max_psi(*rs), 1u));
            psi01 = std::clamp(static_cast<float>(rs->psi) / cap, 0.0f, 1.0f);
        }
    }
    const bool isShot = (ctx.shotPath != nullptr && *ctx.shotPath != '\0');
    const giga::UiConfig& uic = giga::ui_runtime_config();
    const float uiScanline = uic.crtScanlines ? 1.0f : 0.0f;
    const float uiGrain = std::clamp(uic.crtGrain / 0.014f, 0.0f, 3.0f);
    const float uiAberration = std::clamp(
        uic.crtAberration / giga::crt::CrtConfigLimits::kChromaticAberrationDef,
        0.0f, 4.0f);
    const float uiVignette = uic.crtVignetteEnabled ? 1.0f : 0.0f;
    const float uiGamma = std::clamp(1.0f + uic.gammaLift, 0.70f, 1.45f);
    const bool noFlicker = ctx.style.safeNoFlicker || uic.safeNoFlicker;
    ctx.renderer.shotCleanMode = isShot;
    ctx.renderer.psi01 = psi01;
    ctx.renderer.impactPulse =
        (isShot || noFlicker) ? 0.0f : g_combatPulse.impactPulse;
    ctx.renderer.scanlineAmp = isShot ? 0.0f : (ctx.style.scanlineAmp * uiScanline);
    ctx.renderer.grainAmp = ctx.style.grainAmp * uiGrain;
    ctx.renderer.aberrationAmp = ctx.style.aberrationAmp * uiAberration;
    ctx.renderer.vignetteAmp = ctx.style.vignetteAmp * uiVignette;
    ctx.renderer.gammaLift = std::clamp(ctx.style.gammaLift * uiGamma, 0.70f, 1.45f);
    ctx.renderer.safeNoFlicker = noFlicker;
    const std::uint32_t fogFlags = noFlicker ? 1u : 0u;
    push.fog = vec4{kWorldExtent * kFogStartFrac * march_fog_mul(),
                    kWorldExtent * kFogEndFrac * march_fog_mul(),
                    march_measure_mode(), static_cast<float>(fogFlags)};
    push.torus = vec4{kWorldExtent, ctx.aoDirect, 0.0f, currentTimeSec};

    const std::uint32_t eyeCount =
        ctx.stereoFrame ? static_cast<std::uint32_t>(gpu::kStereoEyes) : 1u;
    const VkExtent2D frameExtent = ctx.renderer.swap().extent;
    gpu::ScreenRect eyeRect[gpu::kStereoEyes];
    gpu::CubePush eyePush[gpu::kStereoEyes];
    for (std::uint32_t e = 0; e < eyeCount; ++e) {
        eyeRect[e] = gpu::stereo_eye_rect(static_cast<int>(frameExtent.width),
                                          static_cast<int>(frameExtent.height),
                                          static_cast<int>(e),
                                          static_cast<int>(eyeCount));
        eyePush[e] = push;
        if (eyeCount > 1) {
            const CameraMatrices& ec =
                e == 0 ? ctx.stereoCam.left : ctx.stereoCam.right;
            eyePush[e].viewProj = mat4_mul(ec.proj, ec.view);
            eyePush[e].camPos = vec4{ec.eye.x, ec.eye.y, ec.eye.z, 0.0f};
        }
    }
    auto set_eye_viewport = [&](std::uint32_t e) {
        if (eyeCount == 1) return;
        const gpu::ScreenRect& r = eyeRect[e];
        VkViewport vp{};
        vp.x = static_cast<float>(r.x);
        vp.y = static_cast<float>(r.y);
        vp.width = static_cast<float>(r.w);
        vp.height = static_cast<float>(r.h);
        vp.minDepth = 0.0f;
        vp.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{};
        sc.offset = {r.x, r.y};
        sc.extent = {static_cast<std::uint32_t>(r.w),
                     static_cast<std::uint32_t>(r.h)};
        vkCmdSetScissor(cmd, 0, 1, &sc);
    };

    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::Light);
    if (!skip_pass("world")) {
        ctx.raymarchPass.record_light(cmd, ctx.renderer.currentFrame, eyePush,
                                      eyeRect, eyeCount,
                                      ctx.lightGrid.descriptor_set(),
                                      frameExtent);
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::Light);

    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::Raster);
    ctx.renderer.begin_pass(0.0f, 0.0f, 0.0f);
    const std::uint64_t t0 = SDL_GetPerformanceCounter();
    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::World);
    if (!skip_pass("world")) {
        for (std::uint32_t e = 0; e < eyeCount; ++e) {
            set_eye_viewport(e);
            ctx.raymarchPass.record(cmd, ctx.renderer.currentFrame, eyePush[e],
                                    ctx.lightGrid.descriptor_set(), e);
        }
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::World);
    const std::uint64_t t1 = SDL_GetPerformanceCounter();

    const VkDescriptorSet matTexSet =
        ctx.materialTex.textured() ? ctx.materialTex.texture_descriptor_set()
                                   : VK_NULL_HANDLE;
    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::Bodies);
    if (!skip_pass("bodies")) {
        for (std::uint32_t e = 0; e < eyeCount; ++e) {
            set_eye_viewport(e);
            ctx.propPass.record(cmd, ctx.renderer.currentFrame, eyePush[e],
                                gpu::MeshSet::Dynamic,
                                ctx.lightGrid.descriptor_set(),
                                ctx.voxelMirror.shadow_set(),
                                ctx.materialTex.body_atlas_set(), matTexSet);
        }
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::Bodies);

    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::Props);
    if (ctx.propPass.ready() && !skip_pass("props")) {
        for (std::uint32_t e = 0; e < eyeCount; ++e) {
            set_eye_viewport(e);
            ctx.propPass.record(cmd, ctx.renderer.currentFrame, eyePush[e],
                                gpu::MeshSet::Static,
                                ctx.lightGrid.descriptor_set(),
                                ctx.voxelMirror.shadow_set(),
                                ctx.materialTex.body_atlas_set(), matTexSet);
        }
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::Props);

    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::DrawPhysics);
    if (!skip_pass("physdraw")) {
        for (std::uint32_t e = 0; e < eyeCount; ++e) {
            set_eye_viewport(e);
            ctx.verletPass.record_draw_wires(cmd, eyePush[e],
                                             ctx.lightGrid.descriptor_set());
            ctx.verletPass.record_draw_cloths(cmd, eyePush[e],
                                              ctx.lightGrid.descriptor_set());
            ctx.verletPass.record_draw_shards(cmd, eyePush[e],
                                              ctx.lightGrid.descriptor_set());
            ctx.verletPass.record_draw_particles(cmd, eyePush[e],
                                                 ctx.lightGrid.descriptor_set());
        }
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::DrawPhysics);

    const std::uint64_t t2 = SDL_GetPerformanceCounter();
    ctx.cubeMs = static_cast<float>(static_cast<double>(t1 - t0) / ctx.perfFreq * 1000.0);
    ctx.bodyMs = static_cast<float>(static_cast<double>(t2 - t1) / ctx.perfFreq * 1000.0);

    ctx.renderer.begin_post_pass();
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::Raster);
    ctx.renderer.timer.pass_begin(cmd, gpu::GpuPass::Hud);
    ctx.hud.render(cmd);
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::Hud);
    return true;
}

bool render_frame_present_and_shot(RenderFrameState& st, ShotCaptureState& shot,
                                   RenderFrameCtx& ctx) {
    const bool presented = ctx.renderer.end_frame(ctx.window);
    ctx.prof.frameMark.renderMs =
        std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - ctx.prof.frameT0)
            .count() -
        ctx.prof.frameMark.simMs;

    if (ctx.mirrorVerify && (++st.mirrorFrame % 300u) == 0u &&
        ctx.activeLayer != kInvalidLayer &&
        !ctx.voxelMirror.entry_upload_pending()) {
        if (ctx.syncSeam) ctx.syncSeam(ctx.cbUser, ctx.activeLayer, true);
        ctx.voxelMirror.verify(ctx.stack.layer(ctx.activeLayer));
        const MaskAuditStats ma =
            audit_mask_law(ctx.stack.layer(ctx.activeLayer));
        std::fprintf(stderr,
                     "[canon] этаж %d: рыхлых атомов %zu, из них без "
                     "бита %zu (ОПЁРТЫХ %zu) | БИТОВ НАД НЕ-ТВЁРДЫМ "
                     "%zu в %zu клетках | неподвижной материи без "
                     "бита %zu\n",
                     ctx.currentFloor, ma.loose, ma.loose_unlaid,
                     ma.loose_unlaid_supported, ma.ghost_bits, ma.ghost_cells,
                     ma.static_unmasked);
    }

    if (!ctx.shotPath) {
        pace_frame_to_cap();
        return false;
    }
    if (!presented && !ctx.renderer.capture_done()) {
        if (ctx.renderer.deviceLost) {
            ctx.exitCode = 1;
            ctx.running = false;
        }
        return false;
    }

    ++shot.framesSeen;
    if (ctx.shotLiftWanted && shot.liftLeg < 2 && ctx.liftIdle &&
        ctx.nav.ready() && shot.framesSeen % 420 == 0 &&
        ctx.reg.valid(ctx.player)) {
        if (shot.liftLeg == 0) shot.liftHome = ctx.currentFloor;
        const int src = ctx.currentFloor;
        const int dst = (shot.liftLeg == 0) ? ctx.shotLift : shot.liftHome;
        if (dst == src) {
            ++shot.liftLeg;
        } else {
            auto& htr = ctx.reg.get<Transform>(ctx.player);
            const int hcx = wrap_macro(static_cast<int>(htr.pos.x / kCellSize));
            const int hcy = wrap_macro(static_cast<int>(htr.pos.y / kCellSize));
            int hub = game::fast_hub_near(hcx, hcy);
            if (hub < 0) hub = 0;
            std::uint8_t ccx = 0, ccy = 0;
            game::fast_hub_cell(hub, ccx, ccy);
            htr.pos.x = (static_cast<float>(ccx) + 0.5f) * kCellSize;
            htr.pos.y = (static_cast<float>(ccy) + 0.5f) * kCellSize;
            const bool prebuilt =
                ctx.startLiftRide ? ctx.startLiftRide(ctx.cbUser, dst, hub)
                                  : false;
            if (prebuilt) {
                std::fprintf(stderr,
                             "[lift-harness] нога %d: машина "
                             "%d -> %d (hub %d, кадр %d)\n",
                             shot.liftLeg, src, dst, hub, shot.framesSeen);
            } else {
                std::fprintf(stderr,
                             "[lift-harness] нога %d: %d -> %d "
                             "МАШИНА НЕ ПОЕХАЛА (prebuild отказал, "
                             "синхронный фолбэк) — прогон браком\n",
                             shot.liftLeg, src, dst);
            }
            ++shot.liftLeg;
        }
    }
    if (shot.rideDone < ctx.shotRide && shot.framesSeen % 420 == 0) {
        if (ctx.doShotRide) ctx.doShotRide(ctx.cbUser);
        ++shot.rideDone;
    }

    if (shot.framesSeen < ctx.shotFrames || shot.saved) return false;

    if (!shot.requested) {
        if (gpu::capture_request(ctx.device, ctx.renderer, shot.cap)) {
            shot.requested = true;
            return false;
        }
        if (++shot.retries >= kMaxCaptureRetries) {
            std::fprintf(stderr,
                         "[shot] ERROR: capture_request failed after %d attempts -> %s\n",
                         shot.retries, ctx.shotPath);
            ctx.exitCode = 1;
            ctx.running = false;
        }
        return false;
    }

    if (!ctx.renderer.capture_done()) {
        shot.requested = false;
        if (++shot.retries < kMaxCaptureRetries) {
            std::fprintf(stderr,
                         "[shot] capture dropped by swapchain resize — retrying (%d/%d)\n",
                         shot.retries, kMaxCaptureRetries);
            if (gpu::capture_request(ctx.device, ctx.renderer, shot.cap))
                shot.requested = true;
            return false;
        }
        std::fprintf(stderr,
                     "[shot] ERROR: capture dropped after %d retries -> %s\n",
                     shot.retries, ctx.shotPath);
        ctx.exitCode = 1;
        ctx.running = false;
        return false;
    }

    ensure_shot_parent_dir(ctx.shotPath);
    const bool ok =
        gpu::capture_save(ctx.device, ctx.renderer, shot.cap, ctx.shotPath);
    shot.requested = false;
    std::fprintf(stderr, "shot: %s -> %s (floor %d, %d frames)\n",
                 ok ? "saved" : "FAILED", ctx.shotPath, ctx.currentFloor,
                 shot.framesSeen);
    if (ok) {
        shot.saved = true;
    } else {
        std::fprintf(stderr,
                     "[shot] ERROR: capture_save failed for '%s' (I/O or unwritable path)\n",
                     ctx.shotPath);
        ctx.exitCode = 1;
    }
    return true;
}

void shot_handle_early_player_death(ShotCaptureState& shot,
                                    const char* shotPath, int& shotFrames,
                                    std::uint64_t simTick, int currentFloor,
                                    Registry& reg,
                                    const LevelStack&,
                                    LayerId, SDL_Window* window,
                                    CameraMatrices& lastCamMat) {
    if (!shotPath) return;
    if (!lastCamMat.valid && window != nullptr) {
        int rw = 0, rh = 0;
        SDL_GetWindowSizeInPixels(window, &rw, &rh);
        const float aspect = rh > 0 ? static_cast<float>(rw) / rh : 1.0f;
        const CameraMatrices snap = compute_camera(reg, aspect);
        if (snap.valid) lastCamMat = snap;
    }
    if (!shot.playerDiedEarly) {
        shot.playerDiedEarly = true;
        const int targetFrame = shot.framesSeen + 1;
        if (shotFrames > targetFrame) shotFrames = targetFrame;
        if (shotFrames < 1) shotFrames = 1;
        std::fprintf(
            stderr,
            "[shot] player died at tick %llu (frame %d, floor %d) — "
            "capturing final frame to '%s' before exit\n",
            static_cast<unsigned long long>(simTick), shot.framesSeen,
            currentFloor, shotPath);
    }
}

void shot_verify_on_exit(ShotCaptureState& shot, const char* shotPath,
                         int shotFrames, gpu::VulkanDevice& device,
                         gpu::VulkanRenderer& renderer, int& exitCode) {
    if (!shotPath) return;
    if (shot.cap.buffer != VK_NULL_HANDLE || shot.cap.memory != VK_NULL_HANDLE)
        (void)gpu::capture_save(device, renderer, shot.cap, nullptr);
    if (!shot.saved) {
        std::fprintf(stderr,
                     "[shot] ERROR: exited without saving screenshot '%s' "
                     "(frames=%d/%d, deviceLost=%d, playerDied=%d)\n",
                     shotPath, shot.framesSeen, shotFrames,
                     renderer.deviceLost ? 1 : 0,
                     shot.playerDiedEarly ? 1 : 0);
        if (exitCode == 0) exitCode = 1;
    }
}

}
