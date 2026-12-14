#include "app/app_render_frame.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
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
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/door.h"
#include "game/fast_travel.h"
#include "game/floor_registry.h"
#include "game/floor_stream.h"
#include "game/rebake.h"
#include "render/body_instances.h"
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
            const World& wg = ctx.stack.layer(ctx.activeLayer);
            if (ctx.verletPass.chain_count() > 0) {
                if (ctx.wireClockReset || st.wireFallFloor != ctx.currentFloor ||
                    st.wireFallLayer != ctx.activeLayer ||
                    st.wireFall.left.size() != ab->wires.size()) {
                    st.wireFall.clear();
                    st.wireFallFloor = ctx.currentFloor;
                    st.wireFallLayer = ctx.activeLayer;
                    ctx.wireClockReset = false;
                }
                for (std::size_t wi = 0; wi < ab->wires.size(); ++wi) {
                    const std::uint8_t m = game::wire_live_pins(wg, ab->wires[wi]);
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
                for (std::size_t si = 0; si < ab->cloths.size(); ++si) {
                    const std::uint32_t m =
                        game::cloth_live_pins(wg, ab->cloths[si]);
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
                                             ctx.activeLayer);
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
                ctx.stack.layer(ctx.activeLayer), &ctx.dripEmitters,
                &ctx.antourageFalling);
            const float psMs = carve_ms_since(ctPs);
            ctx.prof.carveT.propSkinMs += psMs;
            ctx.prof.frameMark.propSkinMs += psMs;
        } else if (fallingActive || st.fallingWasActive) {
            ctx.particleBridge.emit_prop_instances(ctx.propPass,
                                                   &ctx.antourageFalling);
        }
        st.fallingWasActive = fallingActive;
    }

    const float cullFogEnd =
        kWorldExtent * kFogEndFrac * samosbor_fog_scale(ctx.samosbor);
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
                              ct.diffMs + ct.patchMs + ct.partMs + ct.anchorMs +
                              ct.antrMs;
        ctx.prof.frameMark.carveMs =
            ct.siteMs + ct.propSkinMs + ct.lgridMs + ct.flushMs;
        std::fprintf(
            stderr,
            "[carve] total %.2f ms (%zu cells): light_mat %.2f, "
            "prop_skin %.2f, mirror_mark %.2f, "
            "mirror_flush %.2f, lgrid %.2f, sphere %.2f, diff %.2f, "
            "patch %.2f, anchor %.2f, antr %.2f, part %.2f, "
            "unmeasured %.2f\n",
            static_cast<double>(ct.siteMs + ct.propSkinMs + ct.lgridMs +
                                ct.flushMs),
            ct.cells, static_cast<double>(ct.lightMatMs),
            static_cast<double>(ct.propSkinMs),
            static_cast<double>(ct.mirrorMarkMs),
            static_cast<double>(ct.flushMs), static_cast<double>(ct.lgridMs),
            static_cast<double>(ct.sphereMs), static_cast<double>(ct.diffMs),
            static_cast<double>(ct.patchMs), static_cast<double>(ct.anchorMs),
            static_cast<double>(ct.antrMs), static_cast<double>(ct.partMs),
            static_cast<double>(ct.siteMs - compSum));
    }
    ctx.prof.carveT = CarveTiming{};

    if (ctx.activeLayer != kInvalidLayer) {
        ctx.verletPass.record_sim(
            cmd, gpuSimDt, ctx.stack.layer(ctx.activeLayer).gravity().global);
    }
    ctx.renderer.timer.pass_end(cmd, gpu::GpuPass::SimPhysics);

    gpu::CubePush push{};
    push.viewProj = mat4_mul(ctx.camMat.proj, ctx.camMat.view);
    push.camPos = vec4{ctx.camMat.eye.x, ctx.camMat.eye.y, ctx.camMat.eye.z, 0.0f};
    const float fogScale = samosbor_fog_scale(ctx.samosbor);
    const float samosborPulse = std::clamp(
        (1.0f - fogScale) / (1.0f - kSamosborFogSqueeze), 0.0f, 1.0f);
    push.fog = vec4{kWorldExtent * kFogStartFrac * fogScale * march_fog_mul(),
                    kWorldExtent * kFogEndFrac * fogScale * march_fog_mul(),
                    march_measure_mode(), 0.0f};
    push.torus = vec4{kWorldExtent, ctx.aoDirect, samosborPulse, currentTimeSec};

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
    ctx.cubeMs = static_cast<float>((t1 - t0) / ctx.perfFreq * 1000.0);
    ctx.bodyMs = static_cast<float>((t2 - t1) / ctx.perfFreq * 1000.0);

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

    if (!ctx.shotPath) return false;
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
                                    const LevelStack& stack,
                                    LayerId activeLayer, SDL_Window* window,
                                    CameraMatrices& lastCamMat) {
    if (!shotPath) return;
    if (!lastCamMat.valid && window != nullptr) {
        int rw = 0, rh = 0;
        SDL_GetWindowSizeInPixels(window, &rw, &rh);
        const float aspect = rh > 0 ? static_cast<float>(rw) / rh : 1.0f;
        const vec3 up = activeLayer != kInvalidLayer
                            ? stack.layer(activeLayer).gravity().up_vector()
                            : vec3{0.0f, 0.0f, 1.0f};
        const CameraMatrices snap = compute_camera(reg, aspect, up);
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
