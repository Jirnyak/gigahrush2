#include "app/app_telemetry.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "app/app_prof_stats.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/condition.h"
#include "game/console.h"
#include "game/effect.h"
#include "game/encumbrance.h"
#include "game/faction.h"
#include "game/faction_relations.h"
#include "game/guide.h"
#include "game/item_table.h"
#include "game/loot.h"
#include "game/macro_sim.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "game/perk_table.h"
#include "game/place.h"
#include "game/prop_system.h"
#include "game/rpg.h"
#include "game/steer_probe.h"
#include "game/xp.h"
#include "input/input.h"
#include "render/gpu_medium_pass.h"
#include "render/gpu_timer.h"
#include "render/prop_pass.h"
#include "render/vk_renderer.h"
#include "render/vk_swapchain.h"
#include "render/voxel_mirror.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include "world/medium.h"
#include "world/stain.h"
#include "world/world.h"

namespace giga::app {

namespace {

void append_fmt(char* buf, std::size_t cap, std::size_t& at, const char* fmt, ...) {
    if (!buf || cap == 0 || at + 1 >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf + at, cap - at, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    const std::size_t rem = cap - 1 - at;
    at += static_cast<std::size_t>(n) < rem ? static_cast<std::size_t>(n) : rem;
}

}

void telemetry_frame_step(TelemetryState& st, const FrameTelemetryCtx& ctx) {
    AppProfState& prof = ctx.prof;
    const float wallMs = ctx.frameDt * 1000.0f;

    if (prof.wallFirstMs < 0.0f) {
        prof.wallFirstMs = wallMs;
    } else {
        st.wallRing[st.wallHead & 255u] = wallMs;
        ++st.wallHead;
    }
    prof.wallRing = st.wallRing;
    prof.wallSeen = st.wallHead;

    static const float hitchMs = [] {
        const char* e = std::getenv("GIGA_HITCH_MS");
        if (!e) return 50.0f;
        const float v = static_cast<float>(std::atof(e));
        return (std::isfinite(v) && v > 0.0f) ? v : 50.0f;
    }();

    if (wallMs > hitchMs && prof.wallSeen > 1u) {
        const gpu::GpuTimer& gt = ctx.gpuTimer;
        std::fprintf(
            stderr,
            "[hitch] frame %.0f ms | cpu sim %.1f render %.1f "
            "other %.1f | carve %.2f, light_swap %.2f, "
            "prop_skin %.2f, entry %d | gpu peak %.1f ms: lgrid %.1f, "
            "vflush %.1f, cull %.1f, simphys %.1f, world %.1f, "
            "bodies %.1f, props %.1f, drawphys %.1f, hud %.1f "
            "(dropped %u)\n",
            static_cast<double>(wallMs),
            static_cast<double>(prof.frameMark.simMs),
            static_cast<double>(prof.frameMark.renderMs),
            static_cast<double>(wallMs - prof.frameMark.simMs -
                                prof.frameMark.renderMs),
            static_cast<double>(prof.frameMark.carveMs),
            static_cast<double>(prof.frameMark.lightSwapMs),
            static_cast<double>(prof.frameMark.propSkinMs),
            prof.frameMark.floorEntry ? 1 : 0,
            static_cast<double>(gt.frame_ms_max()),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::LightGrid)),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::VoxelFlush)),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::Cull)),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::SimPhysics)),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::World)),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::Bodies)),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::Props)),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::DrawPhysics)),
            static_cast<double>(gt.pass_ms_max(gpu::GpuPass::Hud)),
            gt.dropped());

        if (!prof.profOn) {
            std::fprintf(stderr,
                         "[hitch-cpu] разбор недоступен — нужен "
                         "GIGA_PROF=1 (или --prof)\n");
        } else {
            char cpu[768] = {};
            std::size_t n = 0;
            const auto put = [&](const char* nm, float ms) {
                if (ms < 0.1f) return;
                if (sizeof(cpu) - n > 48u)
                    append_fmt(cpu, sizeof(cpu), n, " %s %.1f", nm,
                               static_cast<double>(ms));
            };
            float inTick =
                prof.profFrameMs[kProfBigJudge] + prof.profFrameMs[kProfBigDebt];
            for (std::uint32_t s = kProfNoise; s <= kProfNeeds; ++s)
                inTick += prof.profFrameMs[s];
            float perFrame = 0.0f;
            for (std::uint32_t s = kProfFocus; s <= kProfNav; ++s)
                perFrame += prof.profFrameMs[s];
            const float named = prof.profFrameMs[kProfTick] + perFrame +
                                prof.mediumApplyMs + prof.frameMark.carveMs +
                                prof.frameMark.lightSwapMs +
                                prof.frameMark.propSkinMs;
            put("tick", prof.profFrameMs[kProfTick]);
            for (std::uint32_t s = kProfFocus; s <= kProfNav; ++s)
                put(prof_name(s), prof.profFrameMs[s]);
            put("med_apply", prof.mediumApplyMs);
            put("carve", prof.frameMark.carveMs);
            put("light_swap", prof.frameMark.lightSwapMs);
            put("prop_skin", prof.frameMark.propSkinMs);
            std::fprintf(stderr,
                         "[hitch-cpu] окон %u | sim %.1f =%s | НЕ "
                         "НАЗВАНО %.1f\n",
                         prof.profSpans,
                         static_cast<double>(prof.frameMark.simMs),
                         n > 0u ? cpu : " —",
                         static_cast<double>(prof.frameMark.simMs - named));
            n = 0;
            cpu[0] = '\0';
            put("big_judge", prof.profFrameMs[kProfBigJudge]);
            put("big_debt", prof.profFrameMs[kProfBigDebt]);
            for (std::uint32_t s = kProfNoise; s <= kProfNeeds; ++s)
                put(prof_name(s), prof.profFrameMs[s]);
            std::fprintf(stderr,
                         "[hitch-cpu]   в тике %.1f =%s | прочее тика "
                         "%.1f\n",
                         static_cast<double>(prof.profFrameMs[kProfTick]),
                         n > 0u ? cpu : " —",
                         static_cast<double>(prof.profFrameMs[kProfTick] -
                                             inTick));
            const BigJudgeCounters bj = big_judge_counters();
            std::fprintf(
                stderr,
                "[hitch-cpu]   суд: тиков %llu, дел взято %llu "
                "(открыто %llu), узлов флуда %llu при бюджете "
                "%u/тик\n",
                static_cast<unsigned long long>(bj.steps - prof.bjBase.steps),
                static_cast<unsigned long long>(bj.cases - prof.bjBase.cases),
                static_cast<unsigned long long>(bj.opens - prof.bjBase.opens),
                static_cast<unsigned long long>(bj.floodNodes -
                                                prof.bjBase.floodNodes),
                big_judge_flood_budget());
        }
    }

    if (prof.profOn && prof.wallSeen > 1u) {
        st.profMedLoop.push(ctx.mediumPass.apply_loop_ms());
        st.profMedFrontier.push(ctx.mediumPass.apply_frontier_ms());
        if (ctx.mediumPass.apply_seq() != st.lastApplySeq) {
            st.lastApplySeq = ctx.mediumPass.apply_seq();
            st.profMedCarried.push(
                static_cast<float>(ctx.mediumPass.apply_carried()));
        }
        st.profWall.push(wallMs);
        st.profSim.push(prof.frameMark.simMs);
        st.profRender.push(prof.frameMark.renderMs);
        st.profCarve.push(prof.frameMark.carveMs);
        st.profLightSwap.push(prof.frameMark.lightSwapMs);
        st.profPropSkin.push(prof.frameMark.propSkinMs);
        st.profMedApply.push(prof.mediumApplyMs);
        st.profMedRec.push(prof.mediumRecMs);
        for (std::uint32_t s = 0; s < kProfCount; ++s) {
            prof.profRing[s].push(prof.profFrameMs[s]);
            prof.profFrameMs[s] = 0.0f;
        }
        prof.profSpans = 0;
        prof.bjBase = big_judge_counters();
        if ((++st.profFrames & 255u) == 0u) {
            const prof::Stats w = prof::ring_stats(st.profWall);
            std::fprintf(stderr,
                         "[prof] ===== %u кадров | wall med %.2f p90 "
                         "%.2f peak %.2f мс | medium live %u quanta %u "
                         "| bodies %u =====\n",
                         st.profFrames, static_cast<double>(w.median),
                         static_cast<double>(w.p90),
                         static_cast<double>(w.peak),
                         ctx.mediumPass.live_count(),
                         ctx.mediumPass.live_quanta(),
                         ctx.propPass.dynamic_count());
            const auto line = [](const char* name, const prof::Ring& r) {
                const prof::Stats ps = prof::ring_stats(r);
                std::fprintf(stderr,
                             "[prof] %-11s med %8.3f  p90 %8.3f  peak "
                             "%8.3f\n",
                             name, static_cast<double>(ps.median),
                             static_cast<double>(ps.p90),
                             static_cast<double>(ps.peak));
            };
            line("sim", st.profSim);
            line("render", st.profRender);
            for (std::uint32_t s = 0; s < kProfCount; ++s)
                line(prof_name(s), prof.profRing[s]);
            line("carve", st.profCarve);
            line("light_swap", st.profLightSwap);
            line("prop_skin", st.profPropSkin);
            line("med_apply", st.profMedApply);
            line("med_record", st.profMedRec);
            line("med_loop", st.profMedLoop);
            line("med_frontier", st.profMedFrontier);
            line("med_carried", st.profMedCarried);
            std::fprintf(stderr,
                         "[prof] med-apply-mix window %u carried %u "
                         "cmp-only %u copied %u lazy %u skip-fresh "
                         "%u\n",
                         ctx.mediumPass.apply_window(),
                         ctx.mediumPass.apply_carried(),
                         ctx.mediumPass.apply_cmp_only(),
                         ctx.mediumPass.apply_copied(),
                         ctx.mediumPass.apply_lazy(),
                         ctx.mediumPass.apply_skip_fresh());
            const BigCourtStatus bj = big_judge_status();
            std::fprintf(stderr,
                         "[prof] big-judge pending %u phase %u "
                         "case %u conv-left %u | loose %u "
                         "supported %u retries %u\n",
                         bj.pending, bj.phase, bj.caseNodes, bj.convertLeft,
                         bj.verdictsLoose, bj.verdictsSupported, bj.retries);
            if (const RigidStats* rs = ctx.reg.ctx().find<RigidStats>())
                std::fprintf(
                    stderr,
                    "[prof] rigid-stats bodies %u awake %u "
                    "agents %u links %u | noisy %u "
                    "(лин %u вращ %u maxV %.3f) "
                    "quiet-no-touch %u | будят: линк %u "
                    "пара %u агент %u извне %u | суставы выше "
                    "порога %u maxC %.4f м решений %u | "
                    "ПУЗЫРЬ: цепей %u в пузыре %u застыло %u "
                    "| не застыло: шумных %u одиночек %u в "
                    "руках %u | ожило: пузырь %u извне %u "
                    "агент %u пара %u сустав %u руки %u | "
                    "bins %.3f ms presence %.3f ms "
                    "solve %.3f ms (последний тик) | "
                    "medium-wakes %llu (всего)\n",
                    rs->bodies, rs->awake, rs->agents, rs->links,
                    rs->noisyBodies, rs->noisyLinear, rs->noisySpin,
                    static_cast<double>(rs->noisyMaxV), rs->quietNoTouch,
                    rs->wokeLink, rs->wokePair, rs->wokeAgent, rs->wokeExtern,
                    rs->linksBeyondSlop, static_cast<double>(rs->linkMaxAbsC),
                    rs->linksSolved, rs->chains, rs->chainsInBubble,
                    rs->suspended, rs->notSuspendedNoisy, rs->notSuspendedLoose,
                    rs->notSuspendedCarried, rs->unsuspBubble, rs->unsuspExtern,
                    rs->unsuspAgent, rs->unsuspPair, rs->unsuspLink,
                    rs->unsuspCarry, static_cast<double>(rs->binsMs),
                    static_cast<double>(rs->presenceMs),
                    static_cast<double>(rs->solveMs),
                    static_cast<unsigned long long>(prof.profMediumRigidWakes));
            if (ctx.gpuTimer.supported()) {
                const gpu::GpuTimer& gt = ctx.gpuTimer;
                std::fprintf(
                    stderr,
                    "[prof] gpu lgrid %.2f vflush %.2f cull %.2f "
                    "simphys %.2f world %.2f bodies %.2f props %.2f "
                    "drawphys %.2f hud %.2f light %.2f raster %.2f medium %.2f | "
                    "frame %.2f peak %.2f (dropped %u)\n",
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::LightGrid)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::VoxelFlush)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::Cull)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::SimPhysics)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::World)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::Bodies)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::Props)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::DrawPhysics)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::Hud)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::Light)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::Raster)),
                    static_cast<double>(gt.pass_ms(gpu::GpuPass::Medium)),
                    static_cast<double>(gt.frame_ms()),
                    static_cast<double>(gt.frame_ms_max()), gt.dropped());
            }
        }
    }

    if (!st.soakClockInit) {
        st.soakClockInit = true;
        st.soakT0 = std::chrono::steady_clock::now();
        st.soakLast = st.soakT0;
    }
    if (!st.soakHeader) {
        st.soakHeader = true;
        int sw = 0, sh = 0;
        if (ctx.window) SDL_GetWindowSizeInPixels(ctx.window, &sw, &sh);
        soak_log("\n[soak] ===== НОВЫЙ ПРОГОН | сборка %s %s (%s) "
                 "| окно %dx%d =====\n",
                 ctx.buildDate, ctx.buildTime, ctx.buildKind, sw, sh);
    }

    st.soakFrame.push(wallMs);
    ++st.soakFrames;
    if (wallMs > st.soakWorst) st.soakWorst = wallMs;

    const auto soakNow = std::chrono::steady_clock::now();
    const double nowSec =
        std::chrono::duration<double>(soakNow - st.soakT0).count();
    if (ctx.reg.valid(ctx.player)) {
        const vec3 p = ctx.reg.get<Transform>(ctx.player).pos;
        const Controller* ctl = ctx.reg.try_get<Controller>(ctx.player);
        const float wish =
            ctl != nullptr ? std::fabs(ctl->wishDir.x) +
                                 std::fabs(ctl->wishDir.y) +
                                 std::fabs(ctl->wishDir.z)
                           : 0.0f;
        const vec3 d = p - st.stuckLastPos;
        const float moved = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (wish > 0.1f && moved < 0.05f) {
            if (!st.stuckArmed) {
                st.stuckArmed = true;
                st.stuckSince = nowSec;
            }
        } else {
            st.stuckArmed = false;
        }
        if (st.stuckArmed && nowSec - st.stuckSince > 1.0 &&
            nowSec - st.stuckLastReport > 3.0 &&
            ctx.activeLayer != kInvalidLayer) {
            st.stuckLastReport = nowSec;
            const World& w = ctx.stack.layer(ctx.activeLayer);
            const int cx = static_cast<int>(p.x / kCellSize);
            const int cy = static_cast<int>(p.y / kCellSize);
            const int cz = static_cast<int>(p.z / kCellSize);
            const vec3 g = w.gravity().at(p);
            soak_log("[soak] EVENT stuck: %.1f с | поз %.2f %.2f %.2f "
                     "клетка %d %d %d | хочет %.2f сдвинулся %.3f м | "
                     "noclip=%d fly=%d | standable=%d | "
                     "грав %.2f %.2f %.2f | долг_шага %.1f мс | "
                     "этаж=%d слой=%u\n",
                     nowSec - st.stuckSince, static_cast<double>(p.x),
                     static_cast<double>(p.y), static_cast<double>(p.z), cx, cy,
                     cz, static_cast<double>(wish), static_cast<double>(moved),
                     ctx.reg.all_of<NoClip>(ctx.player) ? 1 : 0,
                     ctl != nullptr && ctl->fly ? 1 : 0,
                     floor_standable(w, cx, cy, cz) ? 1 : 0,
                     static_cast<double>(g.x), static_cast<double>(g.y),
                     static_cast<double>(g.z),
                     static_cast<double>(ctx.simAccum * 1000.0f),
                     ctx.currentFloor, static_cast<unsigned>(ctx.activeLayer));
        }
        st.stuckLastPos = p;
    }

    if (prof.frameMark.floorEntry) {
        soak_log("[soak] EVENT floor-entry: кадр %.0f мс "
                 "(sim %.1f render %.1f) слой %u\n",
                 static_cast<double>(wallMs),
                 static_cast<double>(prof.frameMark.simMs),
                 static_cast<double>(prof.frameMark.renderMs),
                 static_cast<unsigned>(ctx.activeLayer));
    } else if (wallMs > kSoakBigFrameMs && st.soakFrames > 1u) {
        ++st.soakHitches;
        soak_log("[soak] EVENT big-frame: %.0f мс (sim %.1f "
                 "render %.1f carve %.2f light_swap %.2f)\n",
                 static_cast<double>(wallMs),
                 static_cast<double>(prof.frameMark.simMs),
                 static_cast<double>(prof.frameMark.renderMs),
                 static_cast<double>(prof.frameMark.carveMs),
                 static_cast<double>(prof.frameMark.lightSwapMs));
    }

    const double sinceLast =
        std::chrono::duration<double>(soakNow - st.soakLast).count();
    if (sinceLast >= kSoakPeriodSec && st.soakFrames > 1u) {
        const prof::Stats fs = prof::ring_stats(st.soakFrame);
        const RigidStats* rs = ctx.reg.ctx().find<RigidStats>();
        const auto corpses = ctx.reg.view<const game::Corpse>().size();
        long stainPages = -1, stainUsed = -1;
        if (ctx.activeLayer != kInvalidLayer) {
            if (const SubField<StainRGB>* sf =
                    ctx.stack.layer(ctx.activeLayer)
                        .subfields()
                        .find<StainRGB>(kStainFieldName)) {
                stainPages = static_cast<long>(sf->page_count());
                stainUsed = static_cast<long>(sf->pages_in_use());
            }
        }
        float pFood = -1.0f, pWater = -1.0f, pSleep = -1.0f;
        int pHp = -1;
        if (ctx.reg.valid(ctx.player)) {
            if (const auto* nrs = ctx.reg.try_get<game::NpcRef>(ctx.player)) {
                if (ctx.pool.valid(nrs->id)) {
                    const game::Needs& nd = ctx.pool.needs(nrs->id);
                    pFood = nd.food;
                    pWater = nd.water;
                    pSleep = nd.sleep;
                    pHp = ctx.pool.hp(nrs->id);
                }
            }
        }
        soak_log("[soak] t=%.0fс этаж=%d слой=%u | fps=%.1f кадр "
                 "med=%.1f p90=%.1f peak=%.1f мс | gpu=%.1f/%.1f | "
                 "тела=%u rigid=%u/%u линки=%u трупы=%u | "
                 "стр_зеркала=%u стр_пятен=%ld/%ld | среда=%u/%u | "
                 "толпа_мертвых=%u макро_живых=%u | "
                 "игрок hp=%d еда=%.1f вода=%.1f сон=%.1f | "
                 "длинных_кадров=%u худший=%.0f мс\n",
                 nowSec, ctx.currentFloor,
                 static_cast<unsigned>(ctx.activeLayer),
                 static_cast<double>(st.soakFrames) / sinceLast,
                 static_cast<double>(fs.median), static_cast<double>(fs.p90),
                 static_cast<double>(fs.peak),
                 static_cast<double>(ctx.gpuTimer.frame_ms()),
                 static_cast<double>(ctx.gpuTimer.frame_ms_max()),
                 ctx.propPass.dynamic_count(),
                 rs != nullptr ? rs->bodies : 0u,
                 rs != nullptr ? rs->awake : 0u, rs != nullptr ? rs->links : 0u,
                 static_cast<unsigned>(corpses),
                 ctx.voxelMirror.pages_in_pool(), stainPages, stainUsed,
                 ctx.mediumPass.live_count(), ctx.mediumPass.live_quanta(),
                 ctx.crowdDead, ctx.macroStats.living, pHp,
                 static_cast<double>(pFood), static_cast<double>(pWater),
                 static_cast<double>(pSleep), st.soakHitches,
                 static_cast<double>(st.soakWorst));
        st.soakLast = soakNow;
        st.soakFrames = 0;
        st.soakHitches = 0;
        st.soakWorst = 0.0f;
    }

    prof.frameMark = FrameMark{};
    prof.frameT0 = std::chrono::steady_clock::now();
}

void telemetry_sim_1250_census(AppProfState& prof, const Registry& reg,
                               game::NpcPool& pool,
                               const game::CondView& condView, Entity player,
                               LayerId activeLayer, int currentFloor,
                               std::uint64_t simTick,
                               std::uint64_t& runPaidVisits) {
    const game::SteerCensus cen = game::steer_census(reg, activeLayer, simTick);
    char row[768] = {};
    std::size_t at = 0;
    for (std::size_t r = 1; r < game::kSteerRankCount; ++r) {
        if (cen.led[r] == 0u && prof.pelengClaims[r] == 0u) continue;
        append_fmt(row, sizeof(row), at,
                   " | %s %u/%u (пеленг %u/%u) заявок %llu/%llu (пеленг %llu)",
                   game::kSteerRankRows[r].name, cen.stalled[r], cen.led[r],
                   cen.stalledPeleng[r], cen.peleng[r],
                   static_cast<unsigned long long>(prof.pelengStalled[r]),
                   static_cast<unsigned long long>(prof.pelengClaims[r]),
                   static_cast<unsigned long long>(prof.pelengDir[r]));
    }
    for (std::size_t r = 0; r < game::kSteerRankCount; ++r)
        prof.pelengClaims[r] = prof.pelengDir[r] = prof.pelengStalled[r] = 0;
    std::fprintf(stderr, "[peleng] tick=%llu этаж=%d стоит/ведёт%s\n",
                 static_cast<unsigned long long>(simTick), currentFloor,
                 at > 0u ? row : " нет");

    const game::SheetCensus sc = game::sheet_census(reg, pool, activeLayer);
    std::fprintf(stderr,
                 "[rpg] tick=%llu этаж=%d листов %u | нажили "
                 "опыт %u, уровней +%u, высший ур. %u\n",
                 static_cast<unsigned long long>(simTick), currentFloor,
                 sc.bodies, sc.grown, sc.levels, static_cast<unsigned>(sc.top));

    const game::PaceCensus pc = game::pace_census(reg, activeLayer);
    std::fprintf(stderr,
                 "[темп] tick=%llu этаж=%d тел %u | медленнее "
                 "нормы %u (мин. %.2f), быстрее %u, средний %.3f | "
                 "доля бега (вода) средняя %.2f, ниже половины у %u, "
                 "визитов бега за окно %llu\n",
                 static_cast<unsigned long long>(simTick), currentFloor,
                 pc.bodies, pc.slower, static_cast<double>(pc.slowest),
                 pc.faster, static_cast<double>(pc.mean),
                 static_cast<double>(pc.runMean), pc.halfRun,
                 static_cast<unsigned long long>(runPaidVisits));
    runPaidVisits = 0;

    {
        std::uint32_t bodies = 0, withPerks = 0, taken = 0, owed = 0,
                      attrOwed = 0, gated = 0, gatedHolds = 0;
        double speedSum = 0.0;
        for (auto pe : reg.view<const game::NpcRef, const game::RpgStats,
                                const Transform>()) {
            if (reg.get<const Transform>(pe).layer != activeLayer) continue;
            if (reg.any_of<game::Dead, game::Corpse>(pe)) continue;
            const game::RpgStats& rs = reg.get<const game::RpgStats>(pe);
            ++bodies;
            const std::uint32_t n = game::perks_taken(rs);
            if (n != 0u) ++withPerks;
            taken += n;
            owed += game::perk_points(rs);
            attrOwed += rs.attrPoints;
            for (game::PerkId p = 0; p < game::kPerkCount; ++p) {
                const game::CondId need = game::kPerkTable[p].need;
                if (!game::has_perk(rs, p) || need == game::kNoCond) continue;
                ++gated;
                gatedHolds +=
                    game::cond_eval({.view = &condView, .self = pe}, need) ? 1u
                                                                           : 0u;
            }
            speedSum +=
                game::body_quantity(reg, pe, game::Quantity::Speed, simTick);
        }
        std::fprintf(stderr,
                     "[перки] tick=%llu этаж=%d тел %u, с перками %u, "
                     "взято %u, очков не потрачено %u (атрибутов %u), "
                     "перков с условием %u, условие истинно у %u | "
                     "средний множитель скорости %.3f\n",
                     static_cast<unsigned long long>(simTick), currentFloor,
                     bodies, withPerks, taken, owed, attrOwed, gated,
                     gatedHolds, bodies ? speedSum / bodies : 1.0);
    }

    {
        std::uint32_t bodies = 0;
        double attrSum[game::kAttrCount] = {};
        double hpSum = 0.0, psiSum = 0.0, carrySum = 0.0, forceSum = 0.0;
        for (auto pe : reg.view<const game::NpcRef, const game::RpgStats,
                                const Transform>()) {
            if (reg.get<const Transform>(pe).layer != activeLayer) continue;
            if (reg.any_of<game::Dead, game::Corpse>(pe)) continue;
            const game::RpgStats& rs = reg.get<const game::RpgStats>(pe);
            ++bodies;
            for (std::size_t a = 0; a < game::kAttrCount; ++a)
                attrSum[a] += rs.attr[a];
            hpSum += game::body_max_hp(reg, pe, simTick);
            psiSum += game::body_max_psi(reg, pe, simTick);
            carrySum += game::carry_capacity_g(game::body_quantity(
                            reg, pe, game::Quantity::Carry, simTick)) /
                        1000.0;
            forceSum +=
                game::body_quantity(reg, pe, game::Quantity::Force, simTick);
        }
        const double n = bodies ? static_cast<double>(bodies) : 1.0;
        char attrRow[160] = {};
        std::size_t attrAt = 0;
        for (std::size_t a = 0; a < game::kAttrCount; ++a)
            append_fmt(attrRow, sizeof(attrRow), attrAt, " %s %.2f",
                       game::kAttrTag[a], attrSum[a] / n);
        std::fprintf(stderr,
                     "[лист] tick=%llu этаж=%d тел %u |%s | HP %.1f пси %.1f "
                     "ноша %.1f кг сила тела %.3f\n",
                     static_cast<unsigned long long>(simTick), currentFloor,
                     bodies, attrRow, hpSum / n, psiSum / n, carrySum / n,
                     forceSum / n);
        game::sheet_laws_print(attrSum, n, simTick, currentFloor);
    }

    const game::ThingCensus tc = game::thing_census(reg, pool, activeLayer);
    std::fprintf(stderr,
                 "[вещь] tick=%llu этаж=%d лежит тел %u (предметов "
                 "%u) | тел %u, с вещью в руке %u (рук %u) | "
                 "пропов в руках %u\n",
                 static_cast<unsigned long long>(simTick), currentFloor,
                 tc.lying, tc.lyingItems, tc.bodies, tc.armed, tc.hands,
                 tc.carried);

    const game::NpcRef* pref =
        reg.valid(player) ? reg.try_get<const game::NpcRef>(player) : nullptr;
    const game::RankCensus rc = game::rank_census(
        reg, pool, pref != nullptr ? pref->id : game::kInvalidNpc);
    char rankRow[640] = {};
    std::size_t rat = 0;
    for (std::size_t i = 0; i < game::kRankTop; ++i) {
        const game::RankEntry& r = rc.top[i];
        if (r.id == game::kInvalidNpc) break;
        append_fmt(
            rankRow, sizeof(rankRow), rat, " %zu.#%u %s ур.%u опыт %llu ₽%lld",
            i + 1, static_cast<unsigned>(r.id),
            game::faction_name(static_cast<game::Faction>(pool.faction(r.id))),
            static_cast<unsigned>(r.level),
            static_cast<unsigned long long>(r.xp),
            static_cast<long long>(r.value));
    }
    std::fprintf(stderr,
                 "[rank] tick=%llu записей %u |%s | игрок %u-й "
                 "(ур.%u опыт %llu ₽%lld)\n",
                 static_cast<unsigned long long>(simTick), rc.records,
                 rat > 0u ? rankRow : " нет", rc.place,
                 static_cast<unsigned>(rc.who.level),
                 static_cast<unsigned long long>(rc.who.xp),
                 static_cast<long long>(rc.who.value));
}

void telemetry_steer_probe_report(Registry& reg,
                                  game::SteerProbe& steerProbe,
                                  std::uint64_t& lastPrint, int currentFloor) {
    game::steer_probe_end(reg, steerProbe);
    if (steerProbe.ticks - lastPrint < 250u) return;
    lastPrint = steerProbe.ticks;
    const double t = static_cast<double>(steerProbe.ticks);
    char links[512] = {};
    std::size_t at = 0;
    for (std::size_t i = 0; i < game::kSteerLinkCount; ++i) {
        append_fmt(links, sizeof(links), at, " %s=%.1f",
                   game::kSteerLinkRows[i].name,
                   static_cast<double>(steerProbe.wrote[i]) / t);
    }
    std::fprintf(stderr,
                 "[vedenie] floor=%d окно=%llu тиков тел/тик=%.1f "
                 "(из них с тождеством=%.1f) записей/тик:%s\n",
                 currentFloor,
                 static_cast<unsigned long long>(steerProbe.ticks),
                 static_cast<double>(steerProbe.bodies) / t,
                 static_cast<double>(steerProbe.agents) / t, links);
    char stolen[512] = {};
    at = 0;
    for (std::size_t i = 0; i < game::kSteerLinkCount; ++i) {
        if (steerProbe.stole[i] == 0u) continue;
        append_fmt(stolen, sizeof(stolen), at, " %s=%llu",
                   game::kSteerLinkRows[i].name,
                   static_cast<unsigned long long>(steerProbe.stole[i]));
    }
    if (at == 0u) std::snprintf(stolen, sizeof(stolen), " нет");
    std::fprintf(
        stderr,
        "[vedenie] ДВОЙНЫХ ЗАПИСЕЙ тел=%llu (%.2f/тик, %.3f%% тел) "
        "| перебил чужую запись:%s | рулевой написал проп=%llu\n",
        static_cast<unsigned long long>(steerProbe.twice),
        static_cast<double>(steerProbe.twice) / t,
        steerProbe.agents != 0u ? 100.0 * static_cast<double>(steerProbe.twice) /
                                      static_cast<double>(steerProbe.agents)
                                : 0.0,
        stolen, static_cast<unsigned long long>(steerProbe.otherWritten));
    std::fprintf(
        stderr,
        "[vedenie] БЕЗ ПИСАТЕЛЯ тел=%llu (%.1f%% тождеств) по "
        "решателю: человек=%llu житель=%llu монстр=%llu труп=%llu\n",
        static_cast<unsigned long long>(steerProbe.never),
        steerProbe.agents != 0u ? 100.0 * static_cast<double>(steerProbe.never) /
                                      static_cast<double>(steerProbe.agents)
                                : 0.0,
        static_cast<unsigned long long>(steerProbe.neverByDec[0]),
        static_cast<unsigned long long>(steerProbe.neverByDec[1]),
        static_cast<unsigned long long>(steerProbe.neverByDec[2]),
        static_cast<unsigned long long>(steerProbe.neverByDec[3]));
    char hist[256] = {};
    at = 0;
    for (std::size_t i = 0; i <= game::kSteerLinkCount; ++i) {
        if (steerProbe.writersHist[i] == 0u) continue;
        append_fmt(hist, sizeof(hist), at, " %zu=%llu", i,
                   static_cast<unsigned long long>(steerProbe.writersHist[i]));
    }
    std::fprintf(stderr, "[vedenie] писателей на тело:%s\n", hist);
}

void telemetry_shag_step(ShagWindow& shag, const Registry& reg,
                         const game::NpcPool& pool, const World& activeWorld,
                         Entity player, std::uint64_t simTick) {
    if (reg.valid(player)) {
        const Controller* sc = reg.try_get<const Controller>(player);
        const Velocity* sv = reg.try_get<const Velocity>(player);
        if (sc != nullptr && sv != nullptr && !sc->fly &&
            (sc->wishDir.x != 0.0f || sc->wishDir.y != 0.0f)) {
            const vec3 g =
                activeWorld.gravity().at(reg.get<const Transform>(player).pos);
            const float gl2 = dot(g, g);
            const vec3 vt =
                gl2 > 0.0f ? sv->v - g * (dot(sv->v, g) / gl2) : sv->v;
            const float v = length(vt);
            ++shag.wish;
            shag.vSum += static_cast<double>(v);
            shag.wantSum += static_cast<double>(sc->moveSpeed);
            if (v < shag.vMin) shag.vMin = v;
            if (const Climb* scl = reg.try_get<const Climb>(player)) {
                shag.rising += scl->rising ? 1u : 0u;
                shag.hit += scl->hit ? 1u : 0u;
            }
        }
    }
    if (simTick % static_cast<std::uint64_t>(kSimHz) != 0u || shag.wish == 0u)
        return;

    const game::NpcRef* snr =
        reg.valid(player) ? reg.try_get<const game::NpcRef>(player) : nullptr;
    const Climb* scl =
        reg.valid(player) ? reg.try_get<const Climb>(player) : nullptr;
    const Controller* sc =
        reg.valid(player) ? reg.try_get<const Controller>(player) : nullptr;
    float sleep = -1.0f, water = -1.0f, food = -1.0f;
    float needsX = 1.0f, loadX = 1.0f, carriedKg = 0.0f, capKg = 0.0f;
    if (snr != nullptr && pool.valid(snr->id)) {
        const game::Needs& nd = pool.needs(snr->id);
        if (nd.seeded != 0u) needsX = game::needs_speed_scale(nd);
        sleep = nd.sleep;
        water = nd.water;
        food = nd.food;
        const std::uint32_t carriedG =
            game::inventory_mass_g(pool.inventory(snr->id));
        const std::uint32_t capG = game::carry_capacity_g(
            game::body_quantity(reg, player, game::Quantity::Carry, simTick));
        loadX = game::encumbrance_of(carriedG, capG).speedScale;
        carriedKg = static_cast<float>(carriedG) * 0.001f;
        capKg = static_cast<float>(capG) * 0.001f;
    }
    const float pace = scl != nullptr ? scl->pace : 1.0f;
    const float rest =
        needsX * loadX > 0.0f ? pace / (needsX * loadX) : 0.0f;
    const double n = static_cast<double>(shag.wish);
    std::fprintf(
        stderr,
        "[shag] t=%llu хотел %u/%d тиков %s | v факт %.2f (мин %.2f) / "
        "замысел %.2f м/с | подъём %u, удар %u тиков | темп %.2f = "
        "нужды×%.2f · ноша×%.2f · рост×%.2f | лист·эфф×%.2f, доля "
        "бега %.2f | сон %.0f вода %.0f еда %.0f | груз %.1f/%.1f кг\n",
        static_cast<unsigned long long>(simTick), shag.wish, kSimHz,
        sc != nullptr && sc->run ? "бег" : "шаг", shag.vSum / n,
        static_cast<double>(shag.vMin), shag.wantSum / n, shag.rising, shag.hit,
        static_cast<double>(pace), static_cast<double>(needsX),
        static_cast<double>(loadX), static_cast<double>(rest),
        static_cast<double>(
            game::body_quantity(reg, player, game::Quantity::Speed, simTick)),
        static_cast<double>(scl != nullptr ? scl->run : 1.0f),
        static_cast<double>(sleep), static_cast<double>(water),
        static_cast<double>(food), static_cast<double>(carriedKg),
        static_cast<double>(capKg));
    shag = ShagWindow{};
}

void telemetry_pour_probe(const Registry& reg, LevelStack& stack,
                          const gpu::GpuMediumPass& mediumPass,
                          game::ConsoleContext& consoleCtx, Entity player,
                          LayerId activeLayer, std::uint64_t simTick) {
    static const char* kPourEnv = std::getenv("GIGA_POUR");
    if (!kPourEnv || !reg.valid(player) || activeLayer == kInvalidLayer) return;

    if (simTick == 200u) {
        const float pr = static_cast<float>(std::atof(kPourEnv));
        consoleCtx.paintRadius = (std::isfinite(pr) && pr > 0.0f) ? pr : 1.0f;
        consoleCtx.paintMat = material_row("water");
        static const char* kPourMatEnv = std::getenv("GIGA_POUR_MAT");
        if (kPourMatEnv) {
            const CellType pm = material_id_by_name(kPourMatEnv);
            if (pm < kMatCount)
                consoleCtx.paintMat = pm;
            else
                std::fprintf(stderr,
                             "[pour-probe] unknown material '%s', water used\n",
                             kPourMatEnv);
        }
        std::fprintf(stderr, "[pour-probe] pouring at tick 200\n");
    }

    if (simTick != 600u && simTick != 1200u && simTick != 1800u) return;

    const CellType pourMat = consoleCtx.paintMat;
    constexpr float kSubSize = kCellSize / 8.0f;
    constexpr int kSubSpan = kMacroDim * 8;
    const vec3 pp = reg.get<const Transform>(player).pos;
    const int psx = static_cast<int>(std::floor(pp.x / kSubSize));
    const int psy = static_cast<int>(std::floor(pp.y / kSubSize));
    const int pcx = wrap_macro(static_cast<int>(std::floor(pp.x / kCellSize)));
    const int pcy = wrap_macro(static_cast<int>(std::floor(pp.y / kCellSize)));
    const int pcz = wrap_macro(static_cast<int>(std::floor(pp.z / kCellSize)));
    World& pw = stack.layer(activeLayer);
    const SubField<CellType>* pf =
        pw.subfields().find<CellType>(kSubMaterialName);
    auto sdiff = [](int a, int b) {
        int d = (a - b) % kSubSpan;
        if (d > kSubSpan / 2) d -= kSubSpan;
        if (d < -kSubSpan / 2) d += kSubSpan;
        return d;
    };

    long qXp = 0, qXn = 0, qYp = 0, qYn = 0;
    int rXp = 0, rXn = 0, rYp = 0, rYn = 0;
    for (int dz = -3; dz <= 3; ++dz) {
        for (int dy = -8; dy <= 8; ++dy) {
            for (int dx = -8; dx <= 8; ++dx) {
                const int cx = wrap_macro(pcx + dx);
                const int cy = wrap_macro(pcy + dy);
                const std::size_t ci =
                    macro_index(cx, cy, wrap_macro(pcz + dz));
                const CellType* pg = pf ? pf->page(ci) : nullptr;
                if (!pg) continue;
                for (int b = 0; b < kSubVoxels; ++b) {
                    if (pg[b] != pourMat) continue;
                    const int sx = sdiff(cx * 8 + (b & 7), psx);
                    const int sy = sdiff(cy * 8 + ((b >> 3) & 7), psy);
                    if (sx > 0) {
                        ++qXp;
                        rXp = std::max(rXp, sx);
                    }
                    if (sx < 0) {
                        ++qXn;
                        rXn = std::max(rXn, -sx);
                    }
                    if (sy > 0) {
                        ++qYp;
                        rYp = std::max(rYp, sy);
                    }
                    if (sy < 0) {
                        ++qYn;
                        rYn = std::max(rYn, -sy);
                    }
                }
            }
        }
    }
    std::fprintf(stderr,
                 "[pour-probe] tick %llu: quanta +x %ld -x %ld "
                 "+y %ld -y %ld | reach +x %d -x %d +y %d -y %d\n",
                 static_cast<unsigned long long>(simTick), qXp, qXn, qYp, qYn,
                 rXp, rXn, rYp, rYn);

    int zHist[9] = {};
    for (int dz = -5; dz <= 3; ++dz) {
        for (int dy = -8; dy <= 8; ++dy) {
            for (int dx = -8; dx <= 8; ++dx) {
                const std::size_t ci =
                    macro_index(wrap_macro(pcx + dx), wrap_macro(pcy + dy),
                                wrap_macro(pcz + dz));
                const CellType* pg = pf ? pf->page(ci) : nullptr;
                if (!pg) continue;
                for (int b = 0; b < kSubVoxels; ++b)
                    if (pg[b] == pourMat) ++zHist[dz + 5];
            }
        }
    }
    int poolDz = 0;
    for (int z = 0; z < 9; ++z)
        if (zHist[z] > zHist[poolDz + 5]) poolDz = z - 5;
    const int poolCz = wrap_macro(pcz + poolDz);
    std::fprintf(stderr, "[pour-map] pool plane dz %+d (%d quanta)\n", poolDz,
                 zHist[poolDz + 5]);

    int wq[17][17] = {};
    for (int dy = -8; dy <= 8; ++dy) {
        for (int dx = -8; dx <= 8; ++dx) {
            const std::size_t ci =
                macro_index(wrap_macro(pcx + dx), wrap_macro(pcy + dy), poolCz);
            const CellType* pg = pf ? pf->page(ci) : nullptr;
            if (!pg) continue;
            for (int b = 0; b < kSubVoxels; ++b)
                if (pg[b] == pourMat) ++wq[dy + 8][dx + 8];
        }
    }
    for (int dy = 8; dy >= -8; --dy) {
        char row[18];
        for (int dx = -8; dx <= 8; ++dx) {
            const int q = wq[dy + 8][dx + 8];
            row[dx + 8] = q == 0 ? '.'
                        : q < 10 ? static_cast<char>('0' + q)
                        : q < 100 ? 'x'
                                  : 'X';
        }
        row[17] = '\0';
        std::fprintf(stderr, "[pour-map] %s\n", row);
    }

    int printed = 0;
    for (int dy = -8; dy <= 8 && printed < 10; ++dy) {
        for (int dx = -8; dx <= 8 && printed < 10; ++dx) {
            if (wq[dy + 8][dx + 8] != 0) continue;
            bool frontier = false;
            for (int k = 0; k < 4; ++k) {
                const int nx = dx + (k == 0) - (k == 1);
                const int ny = dy + (k == 2) - (k == 3);
                if (nx < -8 || nx > 8 || ny < -8 || ny > 8) continue;
                if (wq[ny + 8][nx + 8] >= 8) frontier = true;
            }
            if (!frontier) continue;
            const int cx = wrap_macro(pcx + dx);
            const int cy = wrap_macro(pcy + dy);
            const std::size_t ci = macro_index(cx, cy, poolCz);
            const CellType base = pw.grid().cell(cx, cy, poolCz);
            const SubMask& mk = pw.grid().masks()[ci];
            int mbits = 0;
            for (int wI = 0; wI < static_cast<int>(kSubMaskWords); ++wI)
                mbits += std::popcount(mk.words[wI]);
            const CellType* pg = pf ? pf->page(ci) : nullptr;
            int hist[4] = {};
            CellType top[4] = {};
            int nAtoms = 0;
            if (pg) {
                for (int b = 0; b < kSubVoxels; ++b) {
                    if (pg[b] == kCellAir) continue;
                    ++nAtoms;
                    for (int h = 0; h < 4; ++h) {
                        if (top[h] == pg[b]) {
                            ++hist[h];
                            break;
                        }
                        if (hist[h] == 0) {
                            top[h] = pg[b];
                            hist[h] = 1;
                            break;
                        }
                    }
                }
            }
            int fw = 0, fs = 0;
            {
                int bdx = 0, bdy = 0;
                for (int k = 0; k < 4; ++k) {
                    const int nx = dx + (k == 0) - (k == 1);
                    const int ny = dy + (k == 2) - (k == 3);
                    if (nx < -8 || nx > 8 || ny < -8 || ny > 8) continue;
                    if (wq[ny + 8][nx + 8] >= 8) {
                        bdx = nx;
                        bdy = ny;
                        break;
                    }
                }
                const int wcx = wrap_macro(pcx + bdx);
                const int wcy = wrap_macro(pcy + bdy);
                const std::size_t wci = macro_index(wcx, wcy, poolCz);
                const CellType* wpg = pf ? pf->page(wci) : nullptr;
                const SubMask& wm = pw.grid().masks()[wci];
                const int ax = bdx != dx ? 0 : 1;
                const int plane = (ax == 0 ? bdx < dx : bdy < dy) ? 7 : 0;
                for (int u = 0; u < 8; ++u) {
                    for (int v = 0; v < 8; ++v) {
                        const int b2 =
                            ax == 0 ? sub_bit(plane, u, v) : sub_bit(u, plane, v);
                        if (wpg && wpg[b2] == material_row("water")) ++fw;
                        if (wm.test(b2)) ++fs;
                    }
                }
            }
            std::fprintf(stderr,
                         "[pour-dry] d(%+d,%+d) base %s mask %d "
                         "page %s atoms %d top %s:%d %s:%d | "
                         "liq %.2f gas %.2f | seam seen %d lazy "
                         "%d | wet-face water %d solid %d\n",
                         dx, dy, kMatNames[static_cast<int>(base)], mbits,
                         pg ? "yes" : "NO", nAtoms,
                         hist[0] ? kMatNames[static_cast<int>(top[0])] : "-",
                         hist[0],
                         hist[1] ? kMatNames[static_cast<int>(top[1])] : "-",
                         hist[1], static_cast<double>(liquid_frac_at(pw, ci)),
                         static_cast<double>(gas_frac_at(pw, ci)),
                         static_cast<int>(mediumPass.seam_seen(
                             static_cast<std::uint32_t>(ci))),
                         static_cast<int>(mediumPass.seam_lazy(
                             static_cast<std::uint32_t>(ci))),
                         fw, fs);
            ++printed;
        }
    }
}

void telemetry_sim_250_census(AppProfState& prof, const Registry& reg,
                              const game::NpcPool& pool,
                              const game::FactionRelations& factionRel,
                              game::BoiTally& boiWindow,
                              game::PlaceWindow& hodWindow,
                              LayerId activeLayer, int currentFloor,
                              std::uint64_t simTick) {
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < game::kDeathCauseCount; ++i)
        total += prof.deathCauses.resident[i] + prof.deathCauses.mob[i];
    if (total != prof.deathCausesPrinted) {
        prof.deathCausesPrinted = total;
        std::fprintf(stderr, "[smert] tick=%llu этаж=%d |",
                     static_cast<unsigned long long>(simTick), currentFloor);
        std::fprintf(stderr, " ЖИТЕЛИ:");
        for (std::size_t i = 0; i < game::kDeathCauseCount; ++i)
            std::fprintf(stderr, " %s=%u", game::kDeathCauseRows[i].name,
                         prof.deathCauses.resident[i]);
        std::fprintf(stderr, " | МОНСТРЫ:");
        for (std::size_t i = 0; i < game::kDeathCauseCount; ++i)
            std::fprintf(stderr, " %s=%u", game::kDeathCauseRows[i].name,
                         prof.deathCauses.mob[i]);
        std::fprintf(stderr, "\n");
    }
    const game::BoiCensus bc = game::boi_census(reg, pool, activeLayer);
    std::uint32_t feudPairs = 0, feudPairsBase = 0;
    for (std::uint8_t a = 0; a < game::kRelFactionCount; ++a) {
        for (std::uint8_t b = static_cast<std::uint8_t>(a + 1u);
             b < game::kRelFactionCount; ++b) {
            feudPairs += factionRel.hostile(a, b) ? 1u : 0u;
            feudPairsBase +=
                game::kBaseFactionMatrix.hostile(a, b) ? 1u : 0u;
        }
    }
    std::fprintf(stderr,
                 "[boi] tick=%llu этаж=%d жителей %u | видят врага "
                 "%u, решили бой %u | ствол с патронами %u, пустой "
                 "%u, клинок %u | за окно: выстрелов %u, попаданий "
                 "%u (по монстрам %u), пуль в пропы %u, ударов %u | враждуют пар "
                 "фракций %u (исходно %u) | с обидчиком %u, враг — "
                 "обидчик %u, повернулись к обидчику %u\n",
                 static_cast<unsigned long long>(simTick), currentFloor,
                 bc.bodies, bc.seeFoe, bc.fight, bc.gunLoaded, bc.gunEmpty,
                 bc.blade, boiWindow.shots, boiWindow.hits, boiWindow.hitsMob,
                 boiWindow.hitsProp, boiWindow.swings, feudPairs, feudPairsBase,
                 bc.offended, bc.foeIsOffender, boiWindow.turned);
    game::boi_channel_print(boiWindow, simTick, currentFloor);
    boiWindow = game::BoiTally{};
    game::place_window_print(hodWindow, simTick, currentFloor);
    hodWindow = game::PlaceWindow{};
}

void telemetry_shot_pre_action_report(const AppProfState& prof,
                                      const gpu::VulkanRenderer& renderer,
                                      const Registry& reg, Entity player,
                                      const InputState& input, int currentFloor,
                                      bool vrMode, bool audioOpen) {
    if (renderer.timer.supported()) {
        constexpr bool kTiler =
#ifdef __APPLE__
            true;
#else
            false;
#endif
        for (std::uint32_t p = 0; p < gpu::kGpuPassCount; ++p) {
            char mark[96] = "";
            if constexpr (kTiler) {
                if (gpu::kGpuPassRows[p].insideRenderPass)
                    std::snprintf(mark, sizeof(mark),
                                  "  [in-pass: цена = дельта raster при "
                                  "GIGA_SKIP=%s]",
                                  gpu::kGpuPassRows[p].skipName);
            }
            std::fprintf(
                stderr, "[gpu-shot] %-10s %8.3f ms  peak %8.3f%s\n",
                gpu::kGpuPassRows[p].name,
                static_cast<double>(
                    renderer.timer.pass_ms(static_cast<gpu::GpuPass>(p))),
                static_cast<double>(
                    renderer.timer.pass_ms_max(static_cast<gpu::GpuPass>(p))),
                mark);
        }
        std::fprintf(stderr,
                     "[gpu-shot] frame      %8.3f ms  peak %8.3f  drop %u\n",
                     static_cast<double>(renderer.timer.frame_ms()),
                     static_cast<double>(renderer.timer.frame_ms_max()),
                     renderer.timer.dropped());
    }
    if (reg.valid(player)) {
        const Transform& tr = reg.get<const Transform>(player);
        const Controller& pc = reg.get<const Controller>(player);
        std::fprintf(stderr,
                     "[shot-scene] floor %d  pos %.2f %.2f %.2f"
                     "  yaw %.3f  pitch %.3f  ввод=%s"
                     "  пиксели %ux%u  vr=%d crt=%d звук=%d\n",
                     currentFloor, static_cast<double>(tr.pos.x),
                     static_cast<double>(tr.pos.y),
                     static_cast<double>(tr.pos.z),
                     static_cast<double>(pc.yaw), static_cast<double>(pc.pitch),
                     input.pinned() ? "заколочен" : "ЖИВОЙ",
                     renderer.swap().extent.width,
                     renderer.swap().extent.height, vrMode ? 1 : 0,
                     renderer.crtEnabled ? 1 : 0, audioOpen ? 1 : 0);
    }
    if (prof.wallRing && prof.wallSeen >= 64u) {
        float tmp[256];
        const std::uint32_t n = prof.wallSeen < 256u ? prof.wallSeen : 256u;
        for (std::uint32_t i = 0; i < n; ++i) tmp[i] = prof.wallRing[i];
        std::sort(tmp, tmp + n);
        std::fprintf(stderr,
                     "[cpu-shot] wall frame median %.3f ms  p90 "
                     "%.3f  peak %.3f (over %u frames, "
                     "first frame %.1f ms excluded)\n",
                     static_cast<double>(tmp[n / 2u]),
                     static_cast<double>(tmp[(n * 9u) / 10u]),
                     static_cast<double>(tmp[n - 1u]), n,
                     static_cast<double>(prof.wallFirstMs));
    }
}

void telemetry_shot_post_action_report(const gpu::VulkanRenderer& renderer,
                                       const gpu::PropPass& propPass,
                                       std::uint32_t bodiesCollected) {
    std::fprintf(stderr,
                 "[mesh] тела: %u тел -> %u экземпляров, после "
                 "отсечения %u | пропы: %u, после отсечения %u\n",
                 bodiesCollected, propPass.dynamic_count(),
                 propPass.culled_count(gpu::MeshSet::Dynamic),
                 propPass.total_instance_count(),
                 propPass.culled_count(gpu::MeshSet::Static));
    if (renderer.timer.supported()) {
        std::fprintf(stderr,
                     "gpu-ms: world %.3f bodies %.3f props %.3f "
                     "sim %.3f hud %.3f frame %.3f  (bodies %u)\n",
                     static_cast<double>(renderer.timer.pass_ms(gpu::GpuPass::World)),
                     static_cast<double>(renderer.timer.pass_ms(gpu::GpuPass::Bodies)),
                     static_cast<double>(renderer.timer.pass_ms(gpu::GpuPass::Props)),
                     static_cast<double>(
                         renderer.timer.pass_ms(gpu::GpuPass::SimPhysics)),
                     static_cast<double>(renderer.timer.pass_ms(gpu::GpuPass::Hud)),
                     static_cast<double>(renderer.timer.frame_ms()),
                     propPass.dynamic_count());
        std::fprintf(
            stderr,
            "gpu-ms-peak: world %.3f bodies %.3f props %.3f "
            "sim %.3f hud %.3f frame %.3f  (dropped %u)\n",
            static_cast<double>(renderer.timer.pass_ms_max(gpu::GpuPass::World)),
            static_cast<double>(renderer.timer.pass_ms_max(gpu::GpuPass::Bodies)),
            static_cast<double>(renderer.timer.pass_ms_max(gpu::GpuPass::Props)),
            static_cast<double>(
                renderer.timer.pass_ms_max(gpu::GpuPass::SimPhysics)),
            static_cast<double>(renderer.timer.pass_ms_max(gpu::GpuPass::Hud)),
            static_cast<double>(renderer.timer.frame_ms_max()),
            renderer.timer.dropped());
    } else {
        std::fprintf(stderr,
                     "gpu-ms: n/a (no timestamps, or GIGA_GPU_TIMER=0)\n");
    }
}

void telemetry_report_geom_exit(const AppProfState& prof) {
    for (std::size_t i = 0; i < game::kGeomWriterCount; ++i) {
        if (prof.geomStats.calls[i] != 0u)
            std::fprintf(stderr,
                         "[geom] %s: записей %llu, клеток %llu, в неактивный "
                         "слой %llu\n",
                         game::kGeomWriterRows[i].name,
                         static_cast<unsigned long long>(
                             prof.geomStats.calls[i]),
                         static_cast<unsigned long long>(
                             prof.geomStats.cells[i]),
                         static_cast<unsigned long long>(
                             prof.geomStats.foreign[i]));
    }
}

}
