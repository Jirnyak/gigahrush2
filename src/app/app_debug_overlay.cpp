#include "app/app_debug_overlay.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "app/app_floor_setup.h"
#include "app/app_fmt.h"
#include "app/settings_ui.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/ai.h"
#include "game/antourage/antourage.h"
#include "game/chronicle.h"
#include "game/combat.h"
#include "game/container.h"
#include "game/craft.h"
#include "game/economy.h"
#include "game/effect.h"
#include "game/encumbrance.h"
#include "game/equip.h"
#include "game/faction.h"
#include "game/faction_relations.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/loot.h"
#include "game/macro_sim.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/place.h"
#include "game/prey.h"
#include "game/ranged_pick.h"
#include "game/ranged_table.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/rpg.h"
#include "game/samosbor.h"
#include "game/sound_field.h"
#include "game/speech.h"
#include "game/weapon_table.h"
#include "render/crt_style.h"
#include "render/gpu_cull_pass.h"
#include "render/gpu_light_grid.h"
#include "render/gpu_timer.h"
#include "render/mem_tally.h"
#include "render/prop_pass.h"
#include "render/verlet_pass.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h"
#include "render/voxel_mirror.h"
#include "sim/controller.h"
#include "world/level_stack.h"
#include "world/medium.h"
#include "world/world.h"

namespace giga::app {

namespace {

std::size_t utf8_trim_incomplete(char* s, std::size_t len) noexcept {
    if (!s || len == 0u) return 0u;
    const unsigned char last = static_cast<unsigned char>(s[len - 1u]);
    if (last < 0x80u) return len;
    std::size_t i = len - 1u;
    while (i > 0u && (static_cast<unsigned char>(s[i]) & 0xC0u) == 0x80u) --i;
    const unsigned char lead = static_cast<unsigned char>(s[i]);
    std::size_t need = 0u;
    if ((lead & 0xE0u) == 0xC0u) need = 2u;
    else if ((lead & 0xF0u) == 0xE0u) need = 3u;
    else if ((lead & 0xF8u) == 0xF0u) need = 4u;
    if (need > 0u && len - i == need) return len;
    s[i] = '\0';
    return i;
}

}

void draw_debug_overlay(const DebugOverlayCtx& ctx) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 workPos = vp ? vp->WorkPos : ImVec2(0.0f, 0.0f);
    const ImVec2 workSize = vp ? vp->WorkSize : ImGui::GetIO().DisplaySize;
    if (workSize.x <= 0.0f || workSize.y <= 0.0f) return;

    const float pad = 10.0f;
    const float maxW = std::max(240.0f, workSize.x - pad * 2.0f);
    const float maxH = std::max(160.0f, workSize.y - pad * 2.0f);
    const float minW = std::min(300.0f, maxW);
    const float minH = std::min(160.0f, maxH);
    const float defW = std::clamp(workSize.x * 0.56f, minW, std::min(720.0f, maxW));
    const float defH = std::clamp(workSize.y * 0.78f, minH, maxH);

    ImGui::SetNextWindowPos(ImVec2(workPos.x + pad, workPos.y + pad),
                            ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(defW, defH), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(minW, minH), ImVec2(maxW, maxH));
    if (!ImGui::Begin("gigahrush2", nullptr,
                      ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGui::End();
        return;
    }
    // Зажимаем окно внутри MainViewport, если экран сузился до 720p/Deck/сплита
    {
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 sz = ImGui::GetWindowSize();
        const float maxX = std::max(workPos.x, workPos.x + workSize.x - sz.x);
        const float maxY = std::max(workPos.y, workPos.y + workSize.y - sz.y);
        const float cx = std::clamp(pos.x, workPos.x, maxX);
        const float cy = std::clamp(pos.y, workPos.y, maxY);
        if (std::fabs(cx - pos.x) > 0.5f || std::fabs(cy - pos.y) > 0.5f) {
            ImGui::SetWindowPos(ImVec2(cx, cy));
        }
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::Text("%.1f FPS (%.2f ms) @ %dx%d (%.1f Mpx)",
                ctx.frameDt > 0.0f ? 1.0f / ctx.frameDt : 0.0f,
                ctx.frameDt * 1000.0f, ctx.fbw, ctx.fbh,
                static_cast<float>(ctx.fbw) * static_cast<float>(ctx.fbh) * 1e-6f);
#ifndef NDEBUG
    ImGui::TextColored(crt::kAmber, "%s", ctx.buildKind);
#endif
    ImGui::Text("cpu record: cube %.2f ms | body %.2f ms", ctx.cubeMs,
                ctx.bodyMs);
    {
        const UiConfig& ui = ui_runtime_config();
        ImGui::Text("fps cap: %d%s | tex quality: %s | mipSkip cfg %d%s",
                    ui.fpsCap, ui.fpsCap > 0 ? "" : " (off)",
                    ui.texQuality == kTexQualityAuto
                        ? "auto"
                        : (ui.texQuality == kTexQualityHigh
                               ? "high"
                               : (ui.texQuality == kTexQualityMedium ? "medium"
                                                                     : "low")),
                    ui.texMipSkip, ui.hasTexMipSkip ? "" : " (cfg default)");
        if (ctx.renderer.dev) {
            const gpu::VramBudgetInfo vb = ctx.renderer.dev->query_vram_budget();
            gpu::MemTallyEntry none[1];
            VkDeviceSize ownBytes = 0;
            gpu::mem_tally_snapshot(none, 0, &ownBytes);
            const double usedMiB = static_cast<double>(vb.usageBytes) / (1024.0 * 1024.0);
            const double budgMiB = static_cast<double>(vb.budgetBytes) / (1024.0 * 1024.0);
            const double ownMiB = static_cast<double>(ownBytes) / (1024.0 * 1024.0);
            const double pct = vb.budgetBytes > 0 ? (usedMiB * 100.0 / budgMiB) : 0.0;
            if (pct >= 95.0)
                ImGui::TextColored(crt::kDanger,
                                   "vram: %.1f / %.1f MiB (%.0f%% | own %.1f MiB)%s",
                                   usedMiB, budgMiB, pct, ownMiB,
                                   vb.hasExtBudget ? "" : " (no ext)");
            else if (pct >= 85.0)
                ImGui::TextColored(crt::kAmber,
                                   "vram: %.1f / %.1f MiB (%.0f%% | own %.1f MiB)%s",
                                   usedMiB, budgMiB, pct, ownMiB,
                                   vb.hasExtBudget ? "" : " (no ext)");
            else
                ImGui::Text("vram: %.1f / %.1f MiB (%.0f%% | own %.1f MiB)%s",
                            usedMiB, budgMiB, pct, ownMiB,
                            vb.hasExtBudget ? "" : " (no ext)");
        }
    }
    if (ctx.lightGrid) {
        const std::uint32_t totalL = ctx.lightGrid->active_light_count();
        const std::uint32_t statL = ctx.lightGrid->static_count();
        const std::uint32_t dynL = totalL >= statL ? (totalL - statL) : 0u;
        const std::uint32_t ov = ctx.lightGrid->cell_overflow();
        const std::uint32_t ovPeak = ctx.lightGrid->cell_overflow_peak();
        const std::uint32_t drop = ctx.lightGrid->overflow_dropped();
        const std::uint32_t bPeak = ctx.lightGrid->dyn_bucket_peak_occupancy();
        const std::uint32_t shBud = ctx.lightGrid->adaptive_shadow_budget();
        const bool warn = ov > 0u || drop > 0u || bPeak >= gpu::kDynBucketSlots;
        if (warn)
            ImGui::TextColored(
                drop > 0u ? crt::kDanger : crt::kAmber,
                "light-grid: %u (%u+%u dyn) | ov %u (peak %u, %u f) | drop %u | bkt %u/%u | sh %u | skip %u",
                totalL, statL, dynL, ov, ovPeak, ctx.lightGrid->overflow_frames(),
                drop, bPeak, gpu::kDynBucketSlots, shBud,
                ctx.lightGrid->dispatches_skipped());
        else
            ImGui::Text(
                "light-grid: %u (%u+%u dyn) | ov %u (peak %u, %u f) | drop %u | bkt %u/%u | sh %u | skip %u",
                totalL, statL, dynL, ov, ovPeak, ctx.lightGrid->overflow_frames(),
                drop, bPeak, gpu::kDynBucketSlots, shBud,
                ctx.lightGrid->dispatches_skipped());
    } else {
        ImGui::TextUnformatted("light-grid: - (not wired)");
    }
    ImGui::Text("mirror: dirty %u | up %u cells %.1f KiB | pages %u%s",
                ctx.voxelMirror.dirty_backlog(),
                ctx.voxelMirror.last_flush_cells(),
                static_cast<double>(ctx.voxelMirror.last_flush_bytes()) / 1024.0,
                ctx.voxelMirror.pages_in_pool(),
                ctx.voxelMirror.page_overflowed() ? " OVERFLOW" : "");
    if (ctx.renderer.timer.supported()) {
        ImGui::Text("gpu: world %.3f | bodies %.3f | props %.3f | "
                    "sim %.3f | hud %.3f | frame %.3f ms",
                    ctx.renderer.timer.pass_ms(gpu::GpuPass::World),
                    ctx.renderer.timer.pass_ms(gpu::GpuPass::Bodies),
                    ctx.renderer.timer.pass_ms(gpu::GpuPass::Props),
                    ctx.renderer.timer.pass_ms(gpu::GpuPass::SimPhysics),
                    ctx.renderer.timer.pass_ms(gpu::GpuPass::Hud),
                    ctx.renderer.timer.frame_ms());
        ImGui::Text("gpu peak: world %.3f | bodies %.3f | props %.3f | "
                    "sim %.3f | hud %.3f | frame %.3f ms | drop %u",
                    ctx.renderer.timer.pass_ms_max(gpu::GpuPass::World),
                    ctx.renderer.timer.pass_ms_max(gpu::GpuPass::Bodies),
                    ctx.renderer.timer.pass_ms_max(gpu::GpuPass::Props),
                    ctx.renderer.timer.pass_ms_max(gpu::GpuPass::SimPhysics),
                    ctx.renderer.timer.pass_ms_max(gpu::GpuPass::Hud),
                    ctx.renderer.timer.frame_ms_max(),
                    ctx.renderer.timer.dropped());
    } else {
        ImGui::TextUnformatted("gpu: n/a (no timestamps, or GIGA_GPU_TIMER=0)");
    }
    if (ctx.reg.valid(ctx.player)) {
        const auto& tr = ctx.reg.get<const Transform>(ctx.player);
        const auto& ctl = ctx.reg.get<const Controller>(ctx.player);
        const auto& ga = ctx.reg.get<const GravityAffected>(ctx.player);
        ImGui::Text("pos  %.1f %.1f %.1f (layer %u)", tr.pos.x, tr.pos.y,
                    tr.pos.z, tr.layer);
        ImGui::Text("mode %s%s", ctl.fly ? "fly" : "walk",
                    ga.grounded ? " (grounded)" : "");
    } else {
        ImGui::TextUnformatted("pos  -- (no body: run over)");
        ImGui::TextUnformatted("mode --");
    }
    ImGui::Text("props %u | cull %s", ctx.propPass.last_draw_count(),
                ctx.cullPass.ready() ? "GPU-ready" : "off");
    {
        const game::AntourageBake* hudAb =
            ctx.streamer.antourage_at_layer(ctx.registry, ctx.activeLayer);
        ImGui::Text("antourage: %zu instances | %zu wires (gpu %u) | "
                    "%zu cloths (gpu %u)",
                    hudAb ? hudAb->instances.size() : std::size_t{0},
                    hudAb ? hudAb->wires.size() : std::size_t{0},
                    ctx.verletPass.chain_count(),
                    hudAb ? hudAb->cloths.size() : std::size_t{0},
                    ctx.verletPass.sheet_count());
        ImGui::Text("particles: %u alive / %u spawned | %zu drip emitters",
                    ctx.verletPass.particle_alive_count(),
                    ctx.verletPass.particle_spawned_total(),
                    ctx.dripEmitters.size());
    }
    std::int16_t php = 0, pmax = 0;
    if (game::entity_health(ctx.reg, ctx.pool, ctx.player, php, pmax) &&
        pmax > 0) {
        const float frac = static_cast<float>(php) / static_cast<float>(pmax);
        if (php <= 0)
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kDanger);
        else if (frac <= 0.25f)
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kAmber);
        else
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kPhosphor);
        const float barW =
            std::clamp(ImGui::GetContentRegionAvail().x * 0.52f, 80.0f, 220.0f);
        ImGui::ProgressBar(frac, ImVec2(barW, 14.0f), "");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::Text("HP %d / %d%s", php, pmax, php <= 0 ? "  DEAD" : "");
    }
    if (ctx.reg.valid(ctx.player)) {
        const float mv = game::body_quantity(ctx.reg, ctx.player,
                                             game::Quantity::Speed, ctx.simTick);
        const float sp = game::body_quantity(
            ctx.reg, ctx.player, game::Quantity::Spread, ctx.simTick);
        const bool rooted = locked_now<MoveLock>(ctx.reg, ctx.player, ctx.simTick);
        if (mv != 1.0f || sp != 1.0f || rooted)
            ImGui::Text("эффекты: скорость x%.2f разброс x%.2f корень=%d",
                        static_cast<double>(mv), static_cast<double>(sp),
                        rooted ? 1 : 0);
    }
    std::uint32_t shownKills = ctx.kills;
    if (ctx.reg.valid(ctx.player)) {
        if (const auto* pm = ctx.reg.try_get<const game::PlayerMelee>(ctx.player))
            shownKills = pm->kills;
    }
    ImGui::Text("hits taken: %u | deaths: %u | kills: %u", ctx.meleeHits,
                ctx.deaths, shownKills);

    if (ctx.reg.valid(ctx.player)) {
        if (const auto* rs = ctx.reg.try_get<const game::RpgStats>(ctx.player)) {
            const std::uint32_t need =
                rs->level < game::kRpgLevelCap
                    ? game::xp_for_level(static_cast<std::uint8_t>(rs->level + 1))
                    : 0u;
            if (need > 0u)
                ImGui::Text("LVL %u  XP %u / %u", rs->level, rs->xp, need);
            else
                ImGui::Text("LVL %u  (MAX)", rs->level);
            char sheetRow[128] = {};
            std::size_t at = 0;
            for (std::size_t a = 0; a < game::kAttrCount; ++a)
                append_fmt(sheetRow, sizeof(sheetRow), at, "%s%s %u",
                           a ? "  " : "", game::kAttrTag[a], rs->attr[a]);
            ImGui::Text("%s%s", sheetRow,
                        rs->attrPoints > 0 ? "   [+pts: console attr]" : "");
            ImGui::Text("PSI %u / %u", rs->psi,
                        game::body_max_psi(ctx.reg, ctx.player, ctx.simTick));
            ImGui::Text("PERKS %u%s", game::perks_taken(*rs),
                        game::perk_points(*rs) > 0
                            ? "   [+perk: console perk]"
                            : "");
        }
    }

    {
        std::int32_t carried = 0;
        int slots = 0;
        const game::NpcRef* nr =
            ctx.reg.valid(ctx.player)
                ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
                : nullptr;
        if (nr && ctx.pool.valid(nr->id)) {
            const game::Inventory& inv = ctx.pool.inventory(nr->id);
            carried = game::inventory_value(inv);
            for (const auto& sl : inv.slots)
                if (sl.item != game::kInvalidItem) ++slots;

            const game::Equipped* peq =
                ctx.reg.try_get<const game::Equipped>(ctx.player);
            const game::ItemId wpn = game::equipped_melee(inv, peq);
            const game::ItemId arm = game::equipped_armour(inv, peq);
            const game::MeleeDef* md = game::melee_for_item(wpn);
            if (!md) md = &game::unarmed_melee();
            if (const game::ItemId g_ = game::equipped_ranged(inv, peq);
                g_ != game::kInvalidItem) {
                const game::RangedDef* rd = game::ranged_for_item(g_);
                const auto* prs =
                    ctx.reg.try_get<const game::PlayerRanged>(ctx.player);
                if (rd) {
                    std::uint16_t magCharge = 0;
                    for (const game::ItemSlot& sl : inv.slots) {
                        if (sl.item == g_) {
                            magCharge = game::charge_of(sl);
                            break;
                        }
                    }
                    ImGui::Text(
                        "gun: %s  %u x%u dmg  %u/%u mag  %u shots %u hits",
                        game::item_name(g_), rd->dmg, rd->pellets, magCharge,
                        rd->magazine, prs ? prs->shots : 0u,
                        prs ? prs->hits : 0u);
                }
            }
            std::uint16_t shownDmg = md->dmg;
            if (const auto* rsHud =
                    ctx.reg.try_get<const game::RpgStats>(ctx.player)) {
                const std::int16_t scaled = game::melee_damage(
                    *rsHud, wpn, static_cast<std::int16_t>(md->dmg),
                    game::body_e3(ctx.reg, ctx.player, game::Quantity::Melee,
                                  ctx.simTick));
                shownDmg = static_cast<std::uint16_t>(
                    scaled > 1 ? scaled : std::int16_t{1});
            }
            ImGui::Text("weapon: %s (%u dmg) | armour: %s",
                        wpn == game::kInvalidItem ? "fists"
                                                  : game::item_name(wpn),
                        shownDmg,
                        arm == game::kInvalidItem ? "none"
                                                  : game::item_name(arm));
        }
        ImGui::Text("ACCOUNT %d rub | deepest %d (E%u)", ctx.account,
                    ctx.ledger.deepestFloor, ctx.ledger.deepestBand);
        if (nr && ctx.pool.valid(nr->id)) {
            const auto f = static_cast<game::Faction>(ctx.pool.faction(nr->id) %
                                                      game::kFactionCount);
            if (game::mob_hostile_to(ctx.pool, nr->id))
                ImGui::Text("body: %s  (hunted)", game::faction_name(f));
            else
                ImGui::TextColored(crt::kPhosphor,
                                   "body: %s  (monsters ignore you)",
                                   game::faction_name(f));
        }
        {
            int shut = 0, open = 0;
            for (auto ce :
                 ctx.reg.view<const game::Container, const Transform>()) {
                if (ctx.reg.get<const Transform>(ce).layer != ctx.activeLayer)
                    continue;
                if (ctx.reg.get<const game::Container>(ce).opened)
                    ++open;
                else
                    ++shut;
            }
            ImGui::Text("crates %d unopened / %d emptied | took %d rub", shut,
                        open, ctx.containerTake);
        }
        if (ctx.saveLine && ctx.saveLine[0] &&
            ctx.simTick >= ctx.saveLineAt &&
            ctx.simTick - ctx.saveLineAt < 6u * kSimHz)
            ImGui::TextUnformatted(ctx.saveLine);
        ImGui::Text("loot %d rub (%d/%d slots) | band E%u", carried, slots,
                    game::kInvSlots, game::economy_band(ctx.currentFloor));
        if (ctx.reg.valid(ctx.player)) {
            if (const auto* nrW =
                    ctx.reg.try_get<const game::NpcRef>(ctx.player)) {
                if (ctx.pool.valid(nrW->id)) {
                    const std::uint32_t heldG =
                        game::inventory_mass_g(ctx.pool.inventory(nrW->id));
                    const game::RpgStats rs =
                        ctx.reg.all_of<game::RpgStats>(ctx.player)
                            ? ctx.reg.get<const game::RpgStats>(ctx.player)
                            : game::RpgStats{};
                    const std::uint32_t capG = game::carry_capacity_g(
                        game::body_quantity(ctx.reg, ctx.player,
                                            game::Quantity::Carry, ctx.simTick));
                    const game::EncumbranceEffect ee =
                        game::encumbrance_of(heldG, capG);
                    ImGui::Text(
                        "weight %.1f / %.0f kg (64 + 4 x STR %u) | "
                        "pace x%.2f | noise x%.2f%s",
                        static_cast<double>(heldG) / 1000.0,
                        static_cast<double>(capG) / 1000.0,
                        static_cast<unsigned>(
                            rs.attr[static_cast<std::size_t>(game::Attr::Str)]),
                        static_cast<double>(ee.speedScale),
                        static_cast<double>(ee.noiseMult),
                        ee.overloaded ? "  OVERLOADED" : "");
                }
            }
        }
        std::uint32_t bankTotal = 0;
        for (std::size_t mi = 0; mi < game::kCraftMaterials; ++mi)
            bankTotal += ctx.crafting.mat[mi];
        ImGui::Text("craft %u made / %u stripped / %u learned | %u units banked",
                    ctx.crafted, ctx.scrapped, ctx.recipesLearned, bankTotal);
        ImGui::Text("society %u alive | +%u births / -%u deaths | %u in transit%s",
                    ctx.macroStats.living, ctx.macroStats.births,
                    ctx.macroStats.deaths, ctx.macroStats.inTransit,
                    ctx.macroStats.birthsBlocked != 0
                        ? "  (RESERVE FLOOR: births refused)"
                        : "");
        ImGui::Text("day %.1f | macro tick %llu | relations %u kills / %u shifts",
                    ctx.macroSim.day(),
                    static_cast<unsigned long long>(ctx.macroStats.tick),
                    ctx.relTick.kills, ctx.relTick.changes);
        {
            game::RoomId prid = game::kNoRoom;
            if (ctx.reg.valid(ctx.player)) {
                const vec3 pp = ctx.reg.get<const Transform>(ctx.player).pos;
                prid = game::room_at(ctx.floorRooms,
                                     static_cast<int>(pp.x / kCellSize),
                                     static_cast<int>(pp.y / kCellSize),
                                     static_cast<int>(pp.z / kCellSize));
            }
            const game::Fact* newest = nullptr;
            const std::uint32_t near_ = game::chronicle_near(
                ctx.chron, static_cast<std::int16_t>(ctx.currentFloor), prid,
                ctx.simTick, &newest);
            const std::uint32_t nearKill = game::chronicle_near_kind(
                ctx.chron, static_cast<std::int16_t>(ctx.currentFloor), prid,
                game::kVerbKill, ctx.simTick);
            const std::uint32_t worldKill =
                game::chronicle_recent(ctx.chron, game::kVerbKill, ctx.simTick);
            char line[256] = {};
            if (newest != nullptr) {
                game::fact_line(*newest, ctx.pool, ctx.simTick, line,
                                sizeof(line));
                utf8_trim_incomplete(line, std::strlen(line));
            }
            ImGui::Text("летопись | %u фактов / %u забыто | здесь %u "
                        "(убийств %u) | в мире %u | %s",
                        ctx.chron.live(), ctx.chron.forgotten(), near_, nearKill,
                        worldKill,
                        newest != nullptr ? line : "мир пока ничего не помнит");
            if (const auto* mref =
                    ctx.reg.valid(ctx.player)
                        ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
                        : nullptr) {
                const game::Fact* mine = nullptr;
                const std::uint32_t myN = game::chronicle_recent(
                    ctx.chron, game::kVerbCount, ctx.simTick, &mine,
                    game::npc_handle(mref->id, mref->gen));
                char myLine[256] = "мир не помнит о тебе ничего";
                if (mine != nullptr) {
                    game::fact_line(*mine, ctx.pool, ctx.simTick, myLine,
                                    sizeof(myLine));
                    utf8_trim_incomplete(myLine, std::strlen(myLine));
                }
                ImGui::Text("летопись о тебе | %u | %s", myN, myLine);
            }
        }
        ImGui::Text("ai ON | %u seen / %u replan / %u switch | own ai %u / wander %u"
                    " | mem %u recall / %u filed / %u fled",
                    ctx.aiTick.considered, ctx.aiTick.replanned,
                    ctx.aiTick.switches, ctx.aiTick.aiOwned,
                    ctx.aiTick.wanderOwned, ctx.aiTick.recalled,
                    ctx.aiTick.remembered, ctx.aiTick.memoryFled);
        ImGui::Text("дело | %u seen / %u pick / %u walk / %u arrive"
                    " | %u unreach / %u offnav / %u idle | %u judged",
                    ctx.placeTick.considered, ctx.placeTick.picked,
                    ctx.placeTick.walking, ctx.placeTick.arrived,
                    ctx.placeTick.unreachable, ctx.placeTick.offnav,
                    ctx.placeTick.idle, ctx.placeTick.judged);
        {
            std::uint8_t top[3] = {0, 0, 0};
            std::uint32_t cnt[3] = {0, 0, 0};
            for (std::uint8_t v = 0; v < game::kVerbCount; ++v) {
                const std::uint32_t n = ctx.placeTick.byVerb[v];
                if (n == 0u) continue;
                for (int s_ = 0; s_ < 3; ++s_) {
                    if (n > cnt[s_]) {
                        for (int t = 2; t > s_; --t) {
                            cnt[t] = cnt[t - 1];
                            top[t] = top[t - 1];
                        }
                        cnt[s_] = n;
                        top[s_] = v;
                        break;
                    }
                }
            }
            ImGui::Text("зачем | %s %u / %s %u / %s %u",
                        game::kVerbNames[top[0]], cnt[0],
                        game::kVerbNames[top[1]], cnt[1],
                        game::kVerbNames[top[2]], cnt[2]);
        }
    }

    {
        const char* threat = nullptr;
        float bestD2 = 1e30f;
        std::int16_t thp = 0, tmax = 0;
        if (ctx.reg.valid(ctx.player)) {
            const vec3 me = ctx.reg.get<const Transform>(ctx.player).pos;
            for (auto me_ : ctx.reg.view<const game::MobRef, const Transform>()) {
                const Transform& t = ctx.reg.get<const Transform>(me_);
                if (t.layer != ctx.activeLayer) continue;
                const float dx = wrap_delta_f(me.x, t.pos.x, kWorldExtent);
                const float dy = wrap_delta_f(me.y, t.pos.y, kWorldExtent);
                const float dz = wrap_delta_f(me.z, t.pos.z, kWorldExtent);
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= bestD2) continue;
                bestD2 = d2;
                const game::MobRef& m = ctx.reg.get<const game::MobRef>(me_);
                threat = game::mob_name(static_cast<game::MobKind>(m.kind));
                thp = m.hp;
                tmax = m.maxHp;
            }
        }
        if (threat)
            ImGui::Text("nearest: %s  %d/%d hp  %.1f m", threat, thp, tmax,
                        std::sqrt(bestD2));
        else
            ImGui::TextUnformatted("nearest: -");
    }

    {
        game::SoundEval hudEar{};
        const game::Noise* ln =
            ctx.reg.valid(ctx.player) && ctx.stack.valid(ctx.activeLayer)
                ? game::sound_loudest_heard(
                      &ctx.nav.sound_field(),
                      ctx.stack.layer(ctx.activeLayer).grid(),
                      ctx.stack.layer(ctx.activeLayer)
                          .subfields()
                          .find<CellType>(kSubMaterialName),
                      ctx.noiseField, ctx.activeLayer,
                      ctx.reg.get<const Transform>(ctx.player).pos, 1.0f,
                      game::kNoiseAnonActor, &hudEar)
                : nullptr;
        if (ln)
            ImGui::TextColored(
                crt::kAmber,
                "NOISE %s %.0f dB  %.1f m, here %.0f dB  %.2f s left"
                "  | %u live, %u investigating",
                game::noise_source_name(
                    static_cast<game::NoiseSource>(ln->source)),
                ln->levelDb, hudEar.pathM, hudEar.heardDb, ln->ttlMs * 0.001f,
                static_cast<unsigned>(ctx.noiseField.live()), ctx.heardMobs);
        else
            ImGui::Text("noise: - (%u live, %u dropped)",
                        static_cast<unsigned>(ctx.noiseField.live()),
                        ctx.noiseField.dropped);
    }

    {
        const auto ph = static_cast<game::SamosborPhase>(ctx.samosbor.phase);
        const float fogScale = samosbor_fog_scale(ctx.samosbor);
        const bool danger = ph == game::SamosborPhase::Warning ||
                            ph == game::SamosborPhase::Active;
        if (danger)
            ImGui::TextColored(
                crt::kDanger, "SAMOSBOR %s  %s  %.0f%%  (%.1f s left)",
                game::samosbor_phase_name(ph),
                game::samosbor_variant_name(
                    static_cast<game::SamosborVariant>(ctx.samosbor.variant)),
                game::samosbor_phase01(ctx.samosbor) * 100.0f,
                ctx.samosbor.phaseMs * 0.001f);
        else
            ImGui::Text("samosbor %s  (%.0f s %s)",
                        game::samosbor_phase_name(ph),
                        ctx.samosbor.phaseMs * 0.001f,
                        ph == game::SamosborPhase::Idle ? "to warning" : "left");
        ImGui::Text("duty here %.1f%% | cycles %u | fog x%.2f | took %d hp",
                    game::samosbor_duty01(ctx.currentFloor) * 100.0f,
                    ctx.samosborCycles, fogScale, ctx.samosborDamage);
        if (ctx.elevDiagLine && ctx.elevDiagLine[0] &&
            ctx.simTick >= ctx.elevDiagAt &&
            ctx.simTick - ctx.elevDiagAt < 8u * kSimHz)
            ImGui::TextColored(crt::kPhosphor, "%s", ctx.elevDiagLine);
        if (ctx.reg.valid(ctx.player) && ctx.activeLayer != kInvalidLayer) {
            const vec3& gp = ctx.reg.get<const Transform>(ctx.player).pos;
            const std::uint32_t lvl = medium_level_at(
                ctx.stack.layer(ctx.activeLayer),
                macro_index(
                    wrap_macro(static_cast<int>(std::floor(gp.x / kCellSize))),
                    wrap_macro(static_cast<int>(std::floor(gp.y / kCellSize))),
                    wrap_macro(static_cast<int>(std::floor(gp.z / kCellSize)))));
            ImGui::Text("medium: water %u gas %u (кванты клетки)",
                        lvl & 0xFFFFu, lvl >> 16);
        }
    }

    {
        const game::Needs blank{};
        const game::Needs* ndPtr = &blank;
        if (ctx.reg.valid(ctx.player)) {
            if (const auto* nr_ =
                    ctx.reg.try_get<const game::NpcRef>(ctx.player)) {
                if (ctx.pool.valid(nr_->id)) ndPtr = &ctx.pool.needs(nr_->id);
            }
        }
        const game::Needs& nd = *ndPtr;
        const game::NeedsFloat ndf = game::needs_unpack(nd);
        const float toDmg = ctx.needs.secondsToDamage;
        const bool warn = ctx.needs.warned != 0 || ctx.needs.failed != 0;
        if (warn)
            ImGui::TextColored(crt::kDanger,
                               "NEEDS food %.0f water %.0f sleep %.0f"
                               "  | %.1f min to damage%s",
                               ndf.food, ndf.water, ndf.sleep, toDmg / 60.0f,
                               ctx.needs.failed ? "  BLEEDING" : "");
        else
            ImGui::Text("needs food %.0f water %.0f sleep %.0f"
                        "  | %.1f min to damage",
                        ndf.food, ndf.water, ndf.sleep, toDmg / 60.0f);
        ImGui::Text("pressure pee %.0f poo %.0f | speed x%.2f | starved %d hp",
                    ndf.pee, ndf.poo, ctx.needs.speedScale, ctx.needsHpLost);
    }

    if (ctx.speechLine != nullptr)
        ImGui::TextColored(crt::kAmber, "[%s] %s",
                           game::speech_situation_name(ctx.speechSit),
                           ctx.speechLine);
    ImGui::Text("nav: %s  (last zone bake %.0f ms, async)",
                ctx.nav.baking() ? "BAKING - crowd idle"
                                 : (ctx.nav.ready() ? "ready" : "none"),
                ctx.nav.last_zones_ms());
    ImGui::Text("mobs: %u live on this floor",
                game::count_layer_mobs(ctx.reg, ctx.activeLayer));
    ImGui::Text("body parts: %u, %u past the cull  (pop %u alive / %u ever / %u slots)",
                ctx.propPass.dynamic_count(),
                ctx.propPass.culled_count(gpu::MeshSet::Dynamic),
                ctx.pool.alive(), ctx.pool.count(), ctx.pool.capacity());
    ImGui::Text("floor %d: %s (target pop %u, seed %u)", ctx.currentFloor,
                ctx.currentSpec ? ctx.currentSpec->name : "?",
                ctx.currentSpec ? ctx.currentSpec->population : 64u,
                ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor));
    if (ctx.macroSim.tick() == 0u) {
        ImGui::Text("society: warming up (first macro tick at %.1f s)",
                    static_cast<float>(game::kMacroPeriodTicks) * kSimDt);
    } else {
        ImGui::Text("society: %u living  +%u/-%u  %u in transit  "
                    "| reserve %u  (t%llu, day %.1f)",
                    ctx.macroStats.living, ctx.macroStats.births,
                    ctx.macroStats.deaths, ctx.macroStats.inTransit,
                    ctx.macroStats.reserveRemaining,
                    static_cast<unsigned long long>(ctx.macroStats.tick),
                    ctx.macroSim.day());
    }
    ImGui::TextWrapped(
        "WASD ход | мышь обзор | Tab курсор | Space прыжок | F дело/взять/дверь | P нужда | I сумка | L лифт | ЛКМ/ПКМ руки | ~ консоль (fly/heal/grenade/ft) | F5/F9 | Esc");
    ImGui::PopTextWrapPos();
    ImGui::End();
}

}
