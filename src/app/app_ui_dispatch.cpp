#include "app/app_ui_dispatch.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdio>

#include "app/app_floor_io.h"
#include "app/app_floor_setup.h"
#include "app/bloknet_ui.h"
#include "app/console_ui.h"
#include "app/hud_ui.h"
#include "app/save_slot.h"
#include "app/ui_shell.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/ai.h"
#include "game/chronicle.h"
#include "game/combat.h"
#include "game/condition.h"
#include "game/console.h"
#include "game/container.h"
#include "game/conversation.h"
#include "game/craft.h"
#include "game/deed.h"
#include "game/desire.h"
#include "game/door.h"
#include "game/economy.h"
#include "game/effect.h"
#include "game/elevator.h"
#include "game/encumbrance.h"
#include "game/equip.h"
#include "game/event_bus.h"
#include "game/faction.h"
#include "game/faction_relations.h"
#include "game/fast_travel.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/focus.h"
#include "game/interactor.h"
#include "game/item_charge.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/keybind.h"
#include "game/loot.h"
#include "game/macro_sim.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/network.h"
#include "game/noise.h"
#include "game/place.h"
#include "game/prop_system.h"
#include "game/ranged_pick.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/rpg.h"
#include "game/samosbor.h"
#include "game/weapon_table.h"
#include "input/input.h"
#include "render/crt_style.h"
#include "render/gpu_cull_pass.h"
#include "render/gpu_timer.h"
#include "render/imgui_layer.h"
#include "render/intro_ui.h"
#include "render/inventory_ui.h"
#include "render/journal_ui.h"
#include "render/prop_pass.h"
#include "render/verlet_pass.h"
#include "render/vk_renderer.h"
#include "render/voxel_mirror.h"
#include "sim/controller.h"
#include "world/medium.h"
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

const char* bind_key_name(const game::KeybindTable& binds, const char* action) {
    const game::KeyBind* kb = binds.find(action);
    const char* name =
        kb ? SDL_GetScancodeName(static_cast<SDL_Scancode>(kb->scancode)) : "";
    return (name && *name) ? name : "?";
}

void sync_mouse_capture(GameUiDispatchCtx& ctx, bool on) {
    ctx.input.set_mouselook(on);
    if (ctx.window) SDL_SetWindowRelativeMouseMode(ctx.window, on);
}

std::int32_t camera_account(const Registry& reg, const game::NpcPool& pool,
                            Entity player) {
    const auto* nr =
        reg.valid(player) ? reg.try_get<const game::NpcRef>(player) : nullptr;
    return nr != nullptr && pool.valid(nr->id) ? pool.account(nr->id) : 0;
}

game::InteractId craft_station_under_aim(const Registry& reg,
                                         const game::Focus& focus) {
    if (focus.what == game::Focus::What::Entity && reg.valid(focus.entity)) {
        if (const auto* ia = reg.try_get<const game::Interactable>(focus.entity))
            return game::interact_craft_station(ia->row);
    }
    return game::kNoInteract;
}

std::uint8_t lift_cabin_coord(const game::FloorStreamer& streamer,
                              const game::FloorRegistry& registry, int floorNo,
                              int hub) {
    const game::FloorSpec* sp = spec_for_floor(floorNo);
    if (hub < 0 || sp == nullptr) return game::kArrivalCoord;
    return static_cast<std::uint8_t>(
        game::lift_entrance(sp->kind, floorNo, hub,
                            streamer.floor_seed_of(registry, floorNo))
            .h);
}

BloknetLiveSnap make_bloknet_snap(const GameUiDispatchCtx& ctx) {
    BloknetLiveSnap sn{};
    sn.floor = ctx.currentFloor;
    sn.simTick = ctx.simTick;
    const auto ph = static_cast<game::SamosborPhase>(ctx.samosbor.phase);
    sn.samosborWarning = (ph == game::SamosborPhase::Warning);
    sn.samosborActive = (ph == game::SamosborPhase::Active);
    sn.samosborAftermath = (ph == game::SamosborPhase::Aftermath);
    sn.samosborCount = ctx.samosbor.count;
    const game::SamosborAlarm al = game::samosbor_alarm(ctx.samosbor);
    if (al.on && al.text[0] != '\0') sn.samosborAlarmText = al.text;
    if (const game::NetworkField* nf = ctx.nav.network();
        nf != nullptr && nf->built()) {
        for (std::uint16_t i = 0; i < nf->outageCount; ++i) {
            if (nf->outages[i].domain ==
                static_cast<std::uint8_t>(game::NetworkDomain::Power))
                ++sn.powerOutages;
        }
        for (std::uint16_t i = 0; i < nf->breachCount; ++i) {
            if (nf->breaches[i].domain ==
                static_cast<std::uint8_t>(game::NetworkDomain::Water))
                ++sn.waterBreaches;
        }
    }
    const std::uint32_t live = ctx.chron.live();
    const std::uint32_t take =
        live < BloknetLiveSnap::kMaxChronicleLines
            ? live
            : static_cast<std::uint32_t>(BloknetLiveSnap::kMaxChronicleLines);
    for (std::uint32_t i = 0; i < take; ++i) {
        if (const game::Fact* f = ctx.chron.nth(live - 1u - i)) {
            char line[192] = {};
            if (game::fact_line(*f, ctx.pool, ctx.simTick, line, sizeof line) >
                0)
                sn.chronicleLines[sn.chronicleCount++] = line;
        }
    }
    return sn;
}

game::ConvContext build_conv_ctx(GameUiDispatchCtx& ctx) {
    game::ConvContext c;
    c.cond = &ctx.condView;
    c.reg = &ctx.reg;
    c.pool = &ctx.pool;
    c.player = ctx.player;
    c.npcBody = ctx.convEntity;
    c.npc = ctx.convNpc;
    c.speech = &ctx.speechMem;
    c.seed = giga::hash2(ctx.convNpc, static_cast<std::uint32_t>(ctx.simTick / kSimHz));
    c.desires = &ctx.desires;
    c.bus = &ctx.bus;
    c.tick = ctx.simTick;
    c.line = ctx.convLine;
    c.lineCap = ctx.convLineCap;
    return c;
}

void exec_console_cmd(GameUiDispatchCtx& ctx, const char* line) {
    char msg[256] = {};
    ctx.console.exec(ctx.consoleCtx, line, msg, sizeof msg);
    if (ctx.showConsole && msg[0]) ctx.consoleLog.push_back(msg);
}

void draw_playing_hud(const GameUiDispatchCtx& ctx) {
    char interactBuf[96] = {};
    HudContext hctx;
    hctx.reg = &ctx.reg;
    hctx.pool = &ctx.pool;
    hctx.player = ctx.player;
    hctx.samosbor = &ctx.samosbor;
    hctx.needsTick = &ctx.needs;
    hctx.stereo3d = ctx.stereoFrame;
    hctx.hideCrosshair = ctx.showBloknet || ctx.showConsole ||
                         ctx.shell.window != UiWindow::None ||
                         !ctx.shell.playing();
    hctx.tick = ctx.simTick;

    if (ctx.shell.playing() && ctx.reg.valid(ctx.player) &&
        ctx.activeLayer != kInvalidLayer) {
        if (const char* what = game::focus_prompt(
                ctx.focus, ctx.stack.layer(ctx.activeLayer), ctx.doors,
                &ctx.reg)) {
            const game::ItemId need =
                ctx.focus.what == game::Focus::What::Entity
                    ? game::need_item_of(ctx.reg, ctx.focus.entity)
                    : game::kInvalidItem;
            if (need != game::kInvalidItem)
                std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s № %u",
                              bind_key_name(ctx.binds, "interact"), what,
                              static_cast<unsigned>(game::item_inst(need)));
            else
                std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s",
                              bind_key_name(ctx.binds, "interact"), what);
            hctx.interactPrompt = interactBuf;
        } else if (const game::NetworkField* nf = ctx.nav.network();
                   nf != nullptr && nf->built()) {
            const std::uint16_t swId = game::network_find_switch_near(
                *nf, ctx.reg.get<const Transform>(ctx.player).pos, 2.5f,
                game::NetworkDomain::Power);
            if (swId != game::kNoNetworkNode && swId < nf->nodes.size()) {
                std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s",
                              bind_key_name(ctx.binds, "interact"),
                              nf->nodes[swId].enabled != 0u
                                  ? "Щиток: обесточить линию"
                                  : "Щиток: подать питание");
                hctx.interactPrompt = interactBuf;
            }
        }
    }
    if (ctx.deedNote && ctx.deedNote[0] != '\0' &&
        ctx.simTick - ctx.deedNoteAt < static_cast<std::uint64_t>(2 * kSimHz))
        hctx.deedNote = ctx.deedNote;
    if (ctx.rumourLine && ctx.rumourLine[0] != '\0')
        hctx.rumourLine = ctx.rumourLine;
    if (ctx.speechLine != nullptr && ctx.speechLine[0] != '\0') {
        hctx.speechLine = ctx.speechLine;
        hctx.speechSit = game::speech_situation_name(ctx.speechSit);
    }
    if (ctx.reg.valid(ctx.player) && ctx.activeLayer != kInvalidLayer) {
        const vec3& gp = ctx.reg.get<const Transform>(ctx.player).pos;
        const std::uint32_t lvl = medium_level_at(
            ctx.stack.layer(ctx.activeLayer),
            macro_index(
                wrap_macro(static_cast<int>(std::floor(gp.x / kCellSize))),
                wrap_macro(static_cast<int>(std::floor(gp.y / kCellSize))),
                wrap_macro(static_cast<int>(std::floor(gp.z / kCellSize)))));
        hctx.gas.water = static_cast<std::uint16_t>(lvl & 0xFFFFu);
        hctx.gas.gas = static_cast<std::uint16_t>(lvl >> 16);
        hctx.gas.valid = true;
    }
    if (!ctx.showBloknet) hud_ui_draw(hctx);
}

void draw_debug_overlay(const GameUiDispatchCtx& ctx) {
    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
    ImGui::Begin("gigahrush2");
    ImGui::Text("%.1f FPS (%.2f ms) @ %dx%d (%.1f Mpx)",
                ctx.frameDt > 0.0f ? 1.0f / ctx.frameDt : 0.0f,
                ctx.frameDt * 1000.0f, ctx.fbw, ctx.fbh,
                static_cast<float>(ctx.fbw) * static_cast<float>(ctx.fbh) * 1e-6f);
#ifndef NDEBUG
    ImGui::TextColored(crt::kAmber, "%s", ctx.buildKind);
#endif
    ImGui::Text("cpu record: cube %.2f ms | body %.2f ms", ctx.cubeMs,
                ctx.bodyMs);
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
        ImGui::ProgressBar(frac, ImVec2(220.0f, 14.0f), "");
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
            char sheetRow[96] = {};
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
        ImGui::Text("ACCOUNT %d rub | deepest %d (E%u)",
                    camera_account(ctx.reg, ctx.pool, ctx.player),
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
            char line[160] = {};
            if (newest != nullptr)
                game::fact_line(*newest, ctx.pool, ctx.simTick, line,
                                sizeof(line));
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
                char myLine[160] = "мир не помнит о тебе ничего";
                if (mine != nullptr)
                    game::fact_line(*mine, ctx.pool, ctx.simTick, myLine,
                                    sizeof(myLine));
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
        const float toDmg = ctx.needs.secondsToDamage;
        const bool warn = ctx.needs.warned != 0 || ctx.needs.failed != 0;
        if (warn)
            ImGui::TextColored(crt::kDanger,
                               "NEEDS food %.0f water %.0f sleep %.0f"
                               "  | %.1f min to damage%s",
                               nd.food, nd.water, nd.sleep, toDmg / 60.0f,
                               ctx.needs.failed ? "  BLEEDING" : "");
        else
            ImGui::Text("needs food %.0f water %.0f sleep %.0f"
                        "  | %.1f min to damage",
                        nd.food, nd.water, nd.sleep, toDmg / 60.0f);
        ImGui::Text("pressure pee %.0f poo %.0f | speed x%.2f | starved %d hp",
                    nd.pee, nd.poo, ctx.needs.speedScale, ctx.needsHpLost);
    }

    if (ctx.rumourLine && ctx.rumourLine[0])
        ImGui::TextColored(crt::kPhosphor, "\"%s\"", ctx.rumourLine);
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
    ImGui::Text("floor %d: %s (target pop %u)", ctx.currentFloor,
                ctx.currentSpec ? ctx.currentSpec->name : "?",
                ctx.currentSpec ? ctx.currentSpec->population : 64u);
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
    ImGui::TextUnformatted(
        "WASD ход | мышь обзор | Tab курсор | Space прыжок | F дело/взять/дверь | P нужда | I сумка | L лифт | ЛКМ/ПКМ руки | ~ консоль (fly/heal/grenade/ft) | F5/F9 | Esc");
    ImGui::End();
}

void draw_inventory_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Inventory ||
        !ctx.reg.valid(ctx.lootEntity)) {
        ctx.lootEntity = entt::null;
        ctx.lootIsBarter = false;
    }
    if (ctx.lootIsBarter &&
        (!ctx.pool.valid(ctx.convNpc) || !ctx.pool.alive(ctx.convNpc))) {
        ctx.lootEntity = entt::null;
        ctx.lootIsBarter = false;
    }
    if (ctx.shell.window != UiWindow::Inventory || !ctx.reg.valid(ctx.player))
        return;

    const auto* nrInv = ctx.reg.try_get<const game::NpcRef>(ctx.player);
    if (!nrInv || !ctx.pool.valid(nrInv->id)) return;

    game::Inventory& pinv = ctx.pool.inventory(nrInv->id);
    game::Equipped& peq = ctx.reg.get_or_emplace<game::Equipped>(ctx.player);
    InvUiPolicy policy{};
    policy.instances = &ctx.itemInstances;
    policy.allowUse = true;

    game::Container* boxC = nullptr;
    game::Corpse* corpseC = nullptr;
    game::Inventory* npcInv = nullptr;
    InvUiSide side{};
    game::BarterPreview bpv{};
    std::uint16_t ownQty[game::kInvSlots]{};
    std::uint16_t otherQty[game::kInvSlots]{};
    std::uint16_t ownCap[game::kInvSlots]{};
    std::uint16_t otherCap[game::kInvSlots]{};
    game::BarterTerms bterms{};
    std::int64_t barterCredit = 0;
    game::NpcHandle barterMe = game::kInvalidHandle;
    const game::Equipped* npcEq = nullptr;

    if (ctx.lootEntity != entt::null && ctx.lootIsBarter) {
        npcInv = &ctx.pool.inventory(ctx.convNpc);
        npcEq = ctx.reg.try_get<const game::Equipped>(ctx.lootEntity);
        side.title = "БАРТЕР";
        side.slots = npcInv->slots;
        side.count = game::kInvSlots;
        bterms = game::barter_terms_for(
            static_cast<game::Faction>(ctx.pool.faction(ctx.convNpc)));
        if (game::npc_ref_current(ctx.pool, *nrInv))
            barterMe = game::npc_handle(nrInv->id, nrInv->gen);
        barterCredit = game::desire_debt(
            ctx.desires, ctx.pool.handle(ctx.convNpc), barterMe);
        bpv = game::barter_preview(pinv, &peq, *npcInv, npcEq, ctx.barterOffer,
                                   bterms, barterCredit);
        for (int i = 0; i < game::kInvSlots; ++i) {
            ownQty[i] = game::barter_offered(
                ctx.barterOffer, game::BarterSide::Own, pinv, &peq, i);
            otherQty[i] = game::barter_offered(
                ctx.barterOffer, game::BarterSide::Their, *npcInv, npcEq, i);
            ownCap[i] = game::barter_cap(pinv, &peq, i);
            otherCap[i] = game::barter_cap(*npcInv, npcEq, i);
        }
        if (!bpv.anyMarked && barterCredit > 0) {
            std::snprintf(ctx.dealLine, ctx.dealLineCap,
                          "должен тебе %lld руб — отметь, что берёшь в счёт долга",
                          static_cast<long long>(barterCredit));
        } else if (!bpv.anyMarked) {
            std::snprintf(ctx.dealLine, ctx.dealLineCap,
                          "отметь, что берёшь и что даёшь");
        } else if (!bpv.covered) {
            std::snprintf(
                ctx.dealLine, ctx.dealLineCap,
                "ВЗЯТЬ %lld | ДАТЬ %lld | не хватает %lld руб — добавь на весы",
                static_cast<long long>(bpv.takeCost),
                static_cast<long long>(bpv.givePay),
                static_cast<long long>(bpv.cash));
        } else if (bpv.creditUsed > 0) {
            std::snprintf(
                ctx.dealLine, ctx.dealLineCap,
                "ВЗЯТЬ %lld | ДАТЬ %lld | в счёт долга %lld из %lld — T подписать",
                static_cast<long long>(bpv.takeCost),
                static_cast<long long>(bpv.givePay),
                static_cast<long long>(bpv.creditUsed),
                static_cast<long long>(barterCredit));
        } else if (bpv.cash < 0) {
            std::snprintf(
                ctx.dealLine, ctx.dealLineCap,
                "ВЗЯТЬ %lld | ДАТЬ %lld | переплата %lld руб, сдачи нет — T подписать",
                static_cast<long long>(bpv.takeCost),
                static_cast<long long>(bpv.givePay),
                static_cast<long long>(-bpv.cash));
        } else {
            std::snprintf(ctx.dealLine, ctx.dealLineCap,
                          "ВЗЯТЬ %lld | ДАТЬ %lld — T подписать",
                          static_cast<long long>(bpv.takeCost),
                          static_cast<long long>(bpv.givePay));
        }
        policy.deal = true;
        policy.ownQty = ownQty;
        policy.otherQty = otherQty;
        policy.ownCap = ownCap;
        policy.otherCap = otherCap;
        policy.dealLine = ctx.dealLine;
        policy.dealOk = bpv.ok;
    } else if (ctx.lootEntity != entt::null) {
        if (ctx.lootIsCorpse) {
            corpseC = ctx.reg.try_get<game::Corpse>(ctx.lootEntity);
            boxC = ctx.reg.try_get<game::Container>(ctx.lootEntity);
            if (boxC) {
                side.title = "ТРУП";
                side.slots = boxC->inv.slots;
                side.count = game::kInvSlots;
            }
        } else {
            boxC = ctx.reg.try_get<game::Container>(ctx.lootEntity);
            if (boxC) {
                side.title = game::container_def(
                                 static_cast<game::ContainerKind>(boxC->kind))
                                 .title;
                side.slots = boxC->inv.slots;
                side.count = game::kInvSlots;
            }
        }
    }
    const bool twoSided = side.slots != nullptr;
    if (twoSided) policy.title = ctx.lootIsBarter ? "СДЕЛКА" : "ОБЫСК";

    auto take_box_slot = [&](int i, std::int32_t want) {
        if (!boxC || want <= 0 || i < 0 || i >= game::kInvSlots) return;
        const game::ItemId it = boxC->inv.slots[i].item;
        if (!game::item_valid(it)) return;
        const std::uint16_t moved = game::container_take_slot(
            ctx.reg, ctx.lootEntity, pinv, i,
            static_cast<std::uint16_t>(want < kWholeStack ? want : kWholeStack),
            &ctx.bus);
        ctx.containerTake += game::item_def(it).value * moved;
    };
    auto publish_rob_if_owned = [&](std::int32_t takenBefore) {
        if (ctx.containerTake == takenBefore || !ctx.reg.valid(ctx.player))
            return;
        const vec3 pp = ctx.reg.get<const Transform>(ctx.player).pos;
        const game::RoomId rid = game::room_at(
            ctx.floorRooms, static_cast<int>(pp.x / kCellSize),
            static_cast<int>(pp.y / kCellSize),
            static_cast<int>(pp.z / kCellSize));
        const std::uint16_t roomOwner = ctx.floorRooms.room_owner(rid);
        if (roomOwner == 0u) return;
        if (const auto* pref = ctx.reg.try_get<const game::NpcRef>(ctx.player);
            pref != nullptr && ctx.pool.valid(pref->id) &&
            roomOwner <= game::kSocietyCount &&
            ctx.pool.faction(pref->id) + 1u == roomOwner)
            return;
        game::deed_publish(ctx.bus, game::kVerbRob, ctx.player,
                           game::kInvalidHandle, pp, ctx.simTick);
    };
    auto mark_if_empty = [&]() {
        if (boxC && boxC->inv.empty()) {
            if (corpseC)
                corpseC->searched = true;
            else
                boxC->opened = true;
        }
    };

    InvUiRequest r = inventory_ui_draw(
        ctx.invUi, policy, pinv, &peq, game::inventory_mass_g(pinv),
        game::carry_capacity_g(game::body_quantity(
            ctx.reg, ctx.player, game::Quantity::Carry, ctx.simTick)),
        twoSided ? &side : nullptr);

    if (ctx.lootIsBarter && npcInv &&
        ctx.consoleCtx.dealVerb != game::DealVerb::None) {
        const game::DealVerb dv = ctx.consoleCtx.dealVerb;
        ctx.consoleCtx.dealVerb = game::DealVerb::None;
        if (dv == game::DealVerb::Sign) {
            r = {InvUiRequest::Kind::Commit};
        } else {
            const bool their = dv == game::DealVerb::Take;
            const game::BarterSide sd =
                their ? game::BarterSide::Their : game::BarterSide::Own;
            const game::Inventory& from = their ? *npcInv : pinv;
            const game::Equipped* fromEq = their ? npcEq : &peq;
            std::int32_t left = ctx.consoleCtx.dealN;
            for (int k = 0; k < game::kInvSlots && left != 0; ++k) {
                const int i = left > 0 ? k : game::kInvSlots - 1 - k;
                if (!game::item_valid(from.slots[i].item) ||
                    game::item_row(from.slots[i].item) !=
                        game::item_row(ctx.consoleCtx.dealItem))
                    continue;
                const std::int32_t was =
                    game::barter_offered(ctx.barterOffer, sd, from, fromEq, i);
                left -= game::barter_offer_step(ctx.barterOffer, sd, from,
                                                fromEq, i, left) -
                        was;
            }
            std::fprintf(stderr,
                         "[торг] t=%llu весы консолью: %s %s %+d, сдвинуто %+d\n",
                         static_cast<unsigned long long>(ctx.simTick),
                         their ? "его" : "своё",
                         game::item_name(ctx.consoleCtx.dealItem),
                         ctx.consoleCtx.dealN, ctx.consoleCtx.dealN - left);
        }
    }

    switch (r.kind) {
    case InvUiRequest::Kind::Offer: {
        if (!ctx.lootIsBarter || !npcInv || r.slot >= game::kInvSlots) break;
        const game::BarterSide sd =
            r.other ? game::BarterSide::Their : game::BarterSide::Own;
        const game::Inventory& from = r.other ? *npcInv : pinv;
        const game::Equipped* fromEq = r.other ? npcEq : &peq;
        const std::uint16_t n =
            game::barter_offer_step(ctx.barterOffer, sd, from, fromEq, r.slot, r.n);
        const std::uint16_t cap = game::barter_cap(from, fromEq, r.slot);
        std::fprintf(stderr, "[торг] t=%llu весы: %s %s %u/%u%s\n",
                     static_cast<unsigned long long>(ctx.simTick),
                     r.other ? "его" : "своё",
                     game::item_valid(from.slots[r.slot].item)
                         ? game::item_name(from.slots[r.slot].item)
                         : "пусто",
                     n, cap,
                     cap < from.slots[r.slot].count ? ", надетое не идёт" : "");
        break;
    }
    case InvUiRequest::Kind::Commit: {
        if (!ctx.lootIsBarter || !npcInv) break;
        ctx.pendingBarter.offer = ctx.barterOffer;
        ctx.pendingBarter.terms = bterms;
        ctx.pendingBarter.credit = barterCredit;
        ctx.pendingBarter.partner = ctx.lootEntity;
        ctx.pendingBarter.theirId = ctx.convNpc;
        ctx.pendingBarter.armed = true;
        break;
    }
    case InvUiRequest::Kind::Take: {
        const std::int32_t before = ctx.containerTake;
        if (boxC && r.slot < game::kInvSlots) take_box_slot(r.slot, r.n);
        publish_rob_if_owned(before);
        mark_if_empty();
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::TakeAll: {
        const std::int32_t before = ctx.containerTake;
        for (int i = 0; i < game::kInvSlots; ++i) take_box_slot(i, kWholeStack);
        publish_rob_if_owned(before);
        mark_if_empty();
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::Give: {
        if (r.slot >= game::kInvSlots) break;
        game::ItemSlot& s = pinv.slots[r.slot];
        if (!game::item_valid(s.item) || s.count == 0u) break;
        if (boxC && r.n > 0 &&
            game::container_put(
                ctx.reg, ctx.lootEntity, s,
                static_cast<std::uint16_t>(r.n < kWholeStack ? r.n : kWholeStack),
                &ctx.bus) > 0u)
            game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::Equip: {
        bool handBusy = false;
        if (game::hand_accepts(r.eqSlot)) {
            const std::uint8_t h = r.eqSlot == game::hand_slot(true) ? 1u : 0u;
            for (auto ce : ctx.reg.view<const CarriedBy>()) {
                const auto& cb = ctx.reg.get<const CarriedBy>(ce);
                if (cb.carrier == ctx.player && cb.hand == h) handBusy = true;
            }
        }
        if (!handBusy &&
            (game::hand_accepts(r.eqSlot)
                 ? game::equip_hand(pinv, peq, r.slot,
                                    r.eqSlot == game::hand_slot(true))
                 : game::equip_item(pinv, peq, r.slot)))
            game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::Unequip:
        game::unequip_slot(peq, r.eqSlot);
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    case InvUiRequest::Kind::Drop: {
        if (r.slot >= game::kInvSlots) break;
        game::ItemSlot& s = pinv.slots[r.slot];
        if (s.item != game::kInvalidItem && s.count > 0u) {
            const vec3 at = ctx.reg.get<const Transform>(ctx.player).pos;
            game::spawn_pickup(ctx.reg, ctx.activeLayer, at, s.item, 1,
                               s.charge);
            if (--s.count == 0u) s = game::ItemSlot{};
            game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        }
        break;
    }
    case InvUiRequest::Kind::Repair:
        ctx.pendingRepairSlot = r.slot;
        ctx.pendingRepairStation = craft_station_under_aim(ctx.reg, ctx.focus);
        break;
    case InvUiRequest::Kind::Use:
        if (r.slot < game::kInvSlots &&
            pinv.slots[r.slot].item != game::kInvalidItem)
            ctx.useItemWanted = pinv.slots[r.slot].item;
        break;
    default:
        break;
    }
}

void draw_craft_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Craft || !ctx.reg.valid(ctx.player))
        return;
    const game::InteractId bench = craft_station_under_aim(ctx.reg, ctx.focus);
    if (bench == game::interact_row("terminal")) {
        ImGui::SetNextWindowPos(ImVec2(14.0f, 14.0f), ImGuiCond_Always);
        ImGui::Begin("##term_mode", nullptr,
                     ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings);
        if (ImGui::Button(ctx.terminalTab == 0 ? "[ СБОРКА ]" : "  СБОРКА  "))
            ctx.terminalTab = 0;
        ImGui::SameLine();
        if (ImGui::Button(ctx.terminalTab == 1 ? "[ ХРУЩНЕТ ]" : "  ХРУЩНЕТ  "))
            ctx.terminalTab = 1;
        ImGui::End();
    } else {
        ctx.terminalTab = 0;
    }

    if (const auto* nrk = ctx.reg.try_get<const game::NpcRef>(ctx.player)) {
        if (ctx.pool.valid(nrk->id)) {
            bool craftOpen = true;
            if (bench == game::interact_row("terminal") && ctx.terminalTab == 1) {
                const BloknetLiveSnap bsnap = make_bloknet_snap(ctx);
                draw_bloknet_ui(&craftOpen, ctx.bloknetUi, bsnap);
            } else {
                const game::Equipped* ceq =
                    ctx.reg.try_get<const game::Equipped>(ctx.player);
                const CraftUiRequest crq = draw_crafting_window_ui(
                    &craftOpen, ctx.crafting, ctx.pool.inventory(nrk->id), ceq,
                    bench);
                if (crq.kind != CraftUiRequest::Kind::None &&
                    ctx.pendingCraftReq.kind == CraftUiRequest::Kind::None)
                    ctx.pendingCraftReq = crq;
            }
            if (!craftOpen) {
                ctx.shell.close_window();
                if (ctx.shell.playing() && !ctx.showConsole && !ctx.showBloknet)
                    sync_mouse_capture(ctx, true);
            }
        }
    }
}

void draw_journal_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Journal || !ctx.reg.valid(ctx.player))
        return;
    ctx.journalRows.clear();
    const auto* nrj = ctx.reg.try_get<const game::NpcRef>(ctx.player);
    if (nrj != nullptr && game::npc_ref_current(ctx.pool, *nrj)) {
        const game::NpcHandle me = game::npc_handle(nrj->id, nrj->gen);
        for (const game::Desire& d : ctx.desires.rows) {
            if (d.executor != me || (d.amount == 0 && d.debt == 0) ||
                !ctx.pool.handle_valid(d.customer))
                continue;
            const game::NpcId cid = game::npc_handle_id(d.customer);
            const game::ItemId want = game::item_of_row(d.target.id);
            JournalRow r{};
            npc_title(ctx.pool, cid, r.who, sizeof r.who);
            r.want = game::item_name(want);
            r.floor = ctx.pool.floor(cid);
            r.ageMin = static_cast<std::uint32_t>(
                (ctx.simTick - d.since) /
                (static_cast<std::uint64_t>(kSimHz) * 60u));
            r.have = game::inventory_count(ctx.pool.inventory(nrj->id), want);
            r.amount = d.amount;
            r.debt = d.debt;
            ctx.journalRows.push_back(r);
        }
    }
    if (!journal_ui_draw(ctx.journalRows.data(), ctx.journalRows.size())) {
        ctx.shell.close_window();
        if (ctx.shell.playing() && !ctx.showConsole)
            sync_mouse_capture(ctx, true);
    }
}

void draw_elevator_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Elevator || !ctx.reg.valid(ctx.player))
        return;
    const Transform& et = ctx.reg.get<const Transform>(ctx.player);
    const int ecx = wrap_macro(static_cast<int>(et.pos.x / kCellSize));
    const int ecy = wrap_macro(static_cast<int>(et.pos.y / kCellSize));
    const int shaft = game::fast_hub_near(ecx, ecy);
    ImGui::SetNextWindowSize(ImVec2(360, 0), ImGuiCond_FirstUseEver);
    bool elevOpen = true;
    if (ImGui::Begin("ЛИФТ", &elevOpen)) {
        if (shaft < 0) {
            ImGui::TextColored(crt::kDanger, "[ВНЕ КАБИНЫ ЛИФТА]");
            ImGui::TextWrapped(
                "Встаньте в кабину лифта — 4 лифта на узлах 2x2 "
                "(каждый второй узел решётки), одинаково на каждом этаже.");
        } else {
            ImGui::Text("ЛИФТ %d  |  ЭТАЖ %d", shaft, ctx.currentFloor);
            const int cabin = game::fast_hub_at(ecx, ecy);
            if (cabin < 0)
                ImGui::TextColored(
                    crt::kAmber,
                    "[ПРОЁМ ЗАНЯТ] войдите в кабину — двери не закроются");
            if (cabin >= 0) ctx.fastTravel.unlock(ctx.currentFloor);
            bool cabinPower = true;
            if (cabin >= 0 && ctx.activeLayer != kInvalidLayer) {
                const game::CabinCell curCabin = game::ride_from_cell(
                    ctx.reg, ctx.player, cabin,
                    lift_cabin_coord(ctx.streamer, ctx.registry,
                                     ctx.currentFloor, cabin),
                    steer_frame_of(
                        &ctx.stack.layer(ctx.activeLayer).gravity()));
                cabinPower = game::elevator_cabin_powered(
                    ctx.nav.network(), curCabin, ctx.simTick);
                if (!cabinPower)
                    ImGui::TextColored(crt::kDanger,
                                       "Лифт обесточен — проверьте щиток");
            }
            ImGui::Separator();
            if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
            ImGui::BeginDisabled(cabin < 0 || !cabinPower);
            if (ImGui::Button("ВНИЗ", ImVec2(-FLT_MIN, 0))) {
                const int dst =
                    game::next_labelled_floor(ctx.registry, ctx.currentFloor, -1);
                if (cabin >= 0 && dst != ctx.currentFloor && ctx.startLiftRide &&
                    ctx.startLiftRide(ctx.cbUser, dst, cabin, true)) {
                    ctx.shell.close_window();
                    if (ctx.shell.playing() && !ctx.showConsole)
                        sync_mouse_capture(ctx, true);
                }
            }
            if (ImGui::Button("ВВЕРХ", ImVec2(-FLT_MIN, 0))) {
                const int dst =
                    game::next_labelled_floor(ctx.registry, ctx.currentFloor, +1);
                if (cabin >= 0 && dst != ctx.currentFloor && ctx.startLiftRide &&
                    ctx.startLiftRide(ctx.cbUser, dst, cabin, true)) {
                    ctx.shell.close_window();
                    if (ctx.shell.playing() && !ctx.showConsole)
                        sync_mouse_capture(ctx, true);
                }
            }
            ImGui::EndDisabled();
            ImGui::Separator();
            ImGui::TextUnformatted("БЫСТРЫЙ ПЕРЕХОД");
            int offered = 0;
            for (int f = game::kMinFloor; f <= game::kMaxFloor; ++f) {
                if (f == ctx.currentFloor) continue;
                if (!ctx.fastTravel.unlocked(f)) continue;
                if (ctx.registry.module_at(f) == game::kInvalidModule) continue;
                char row[64];
                std::snprintf(row, sizeof row, "ЭТАЖ %d##ft%d", f, f);
                if (ImGui::Button(row, ImVec2(-FLT_MIN, 0))) {
                    int hub = -1;
                    if (game::fast_travel_gate(ctx.fastTravel, ctx.registry,
                                               ctx.currentFloor, f, ecx, ecy,
                                               &hub) ==
                        game::FastTravelGate::Ok) {
                        ctx.fastTravel.unlock(ctx.currentFloor);
                        if (ctx.startLiftRide &&
                            ctx.startLiftRide(ctx.cbUser, f, hub, true)) {
                            ctx.shell.close_window();
                            if (ctx.shell.playing() && !ctx.showConsole)
                                sync_mouse_capture(ctx, true);
                        }
                    }
                }
                ++offered;
            }
            if (offered == 0)
                ImGui::TextDisabled("нет открытых этажей — доберитесь пешком");
        }
    }
    ImGui::End();
    if (!elevOpen) {
        ctx.shell.close_window();
        if (ctx.shell.playing() && !ctx.showConsole)
            sync_mouse_capture(ctx, true);
    }
}

void draw_teller_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Teller) return;
    const auto* nrb = ctx.reg.valid(ctx.player)
                          ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
                          : nullptr;
    bool tellerValid = ctx.reg.valid(ctx.tellerEntity) && nrb != nullptr &&
                       ctx.pool.valid(nrb->id) &&
                       ctx.reg.all_of<Transform>(ctx.tellerEntity);
    if (tellerValid) {
        const vec3 pp = ctx.reg.get<const Transform>(ctx.player).pos;
        const vec3 tp = ctx.reg.get<const Transform>(ctx.tellerEntity).pos;
        const float dx = wrap_delta_f(pp.x, tp.x, kWorldExtent);
        const float dy = wrap_delta_f(pp.y, tp.y, kWorldExtent);
        const float dz = wrap_delta_f(pp.z, tp.z, kWorldExtent);
        const float reach = game::body_reach(ctx.pool.height_mm(nrb->id)) + 1.0f;
        tellerValid = dx * dx + dy * dy + dz * dz <= reach * reach;
    }
    if (!tellerValid) {
        ctx.tellerEntity = entt::null;
        ctx.shell.close_window();
        sync_mouse_capture(ctx, ctx.shell.playing() && !ctx.showConsole);
        return;
    }
    game::Inventory& binv = ctx.pool.inventory(nrb->id);
    std::int32_t& account = ctx.pool.account(nrb->id);
    const std::int64_t cash = game::inventory_money(binv);
    const auto* ia = ctx.reg.try_get<const game::Interactable>(ctx.tellerEntity);
    const TellerUiRequest br = teller_ui_draw(
        account, cash,
        ia != nullptr ? game::interact_def(ia->row).prompt : "");
    if (br.depositAll || br.withdraw) ctx.pendingTeller = br;
    if (br.close) {
        ctx.tellerEntity = entt::null;
        ctx.shell.close_window();
        sync_mouse_capture(ctx, ctx.shell.playing() && !ctx.showConsole);
    }
}

void draw_conversation_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Conversation) return;
    bool convValid = ctx.reg.valid(ctx.convEntity) &&
                     ctx.pool.valid(ctx.convNpc) &&
                     ctx.pool.alive(ctx.convNpc) && ctx.reg.valid(ctx.player);
    if (convValid) {
        const vec3 pp = ctx.reg.get<const Transform>(ctx.player).pos;
        const vec3 np = ctx.reg.get<const Transform>(ctx.convEntity).pos;
        const float dx = wrap_delta_f(pp.x, np.x, kWorldExtent);
        const float dy = wrap_delta_f(pp.y, np.y, kWorldExtent);
        const float dz = wrap_delta_f(pp.z, np.z, kWorldExtent);
        const auto* convNr = ctx.reg.try_get<const game::NpcRef>(ctx.player);
        const float reach =
            game::body_reach(convNr ? ctx.pool.height_mm(convNr->id) : 0) + 1.0f;
        convValid = dx * dx + dy * dy + dz * dz <= reach * reach;
    }
    if (!convValid) {
        ctx.shell.close_window();
        sync_mouse_capture(ctx, ctx.shell.playing() && !ctx.showConsole);
        return;
    }
    const game::ConvContext cctx = build_conv_ctx(ctx);
    game::ConvOption opts[game::kConvMaxOptions];
    const std::size_t nOpts =
        game::conv_options(cctx, ctx.convState, opts, game::kConvMaxOptions);
    char header[128] = {};
    npc_title(ctx.pool, ctx.convNpc, header, sizeof header);
    const ConvUiRequest cr = conversation_ui_draw(
        ctx.convUi, header,
        (ctx.convLine && ctx.convLine[0]) ? ctx.convLine : nullptr, opts, nOpts);
    if (cr.option >= 0) ctx.convAnswerWanted = cr.option;
    if (cr.wantClose) {
        ctx.shell.close_window();
        sync_mouse_capture(ctx, ctx.shell.playing() && !ctx.showConsole);
    }
}

void draw_screens(GameUiDispatchCtx& ctx) {
    if (ctx.shell.screen == AppScreen::Intro) {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
        ImGui::Begin("##intro", nullptr,
                     ImGuiWindowFlags_NoDecoration |
                         ImGuiWindowFlags_NoBackground |
                         ImGuiWindowFlags_NoInputs);
        ImDrawList* idl = ImGui::GetWindowDrawList();
        idl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        const bool assembled = ctx.introFx.step_draw(
            idl, io.DisplaySize.x, io.DisplaySize.y, io.DeltaTime);
        const float cx = io.DisplaySize.x * 0.5f;
        if (assembled) {
            const char* sub = "экспериментальные независимые игры";
            const ImVec2 ss = ImGui::CalcTextSize(sub);
            idl->AddText(ImVec2(cx - ss.x * 0.5f, io.DisplaySize.y * 0.68f),
                         crt::kPhosphorDimU32, sub);
            if (((ctx.introBlink++) / 45u) % 2u == 0u) {
                const char* hint = "[ нажмите любую клавишу ]";
                const ImVec2 hs = ImGui::CalcTextSize(hint);
                idl->AddText(
                    ImVec2(cx - hs.x * 0.5f, io.DisplaySize.y * 0.74f),
                    crt::kPhosphorHintU32, hint);
            }
        }
        ImGui::End();
    }

    if (ctx.shell.screen == AppScreen::Menu) {
        ImGuiIO& io = ImGui::GetIO();
        ImDrawList* mdl = ImGui::GetBackgroundDrawList();
        mdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        ctx.introFx.step_draw(mdl, io.DisplaySize.x, io.DisplaySize.y,
                              io.DeltaTime);
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("##mainmenu", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings);
        const ImVec2 btn(240.0f, 0.0f);
        if (ctx.shell.menuPage == 0) {
            ImGui::Separator();
            if (ImGui::Button("Новая игра", btn)) ctx.shell.menuPage = 2;
            if (ImGui::Button("Загрузить", btn)) ctx.shell.menuPage = 1;
            if (ImGui::Button("Управление", btn)) {
                ctx.shell.menuPage = 3;
                ctx.shell.settingsTab = "controls";
            }
            if (ImGui::Button("Настройки", btn)) {
                ctx.shell.menuPage = 3;
                ctx.shell.settingsTab = nullptr;
            }
            ImGui::Spacing();
            if (ImGui::Button("Выход", btn)) ctx.running = false;
        } else if (ctx.shell.menuPage == 1) {
            ImGui::TextUnformatted("Загрузить");
            ImGui::Separator();
            bool any = false;
            for (int s = 1; s <= kMaxSaveSlots; ++s) {
                if (!slot_occupied(s)) continue;
                any = true;
                char label[32];
                std::snprintf(label, sizeof label, "Слот %d", s);
                if (ImGui::Button(label, btn)) {
                    ctx.saveSlot = s;
                    ctx.loadWanted = true;
                }
            }
            if (!any) ImGui::TextUnformatted("(сейвов пока нет)");
            if (ctx.saveLine && ctx.saveLine[0])
                ImGui::TextColored(crt::kDanger, "%s", ctx.saveLine);
            ImGui::Spacing();
            if (ImGui::Button("Назад", btn)) ctx.shell.menuPage = 0;
        } else if (ctx.shell.menuPage == 2) {
            ImGui::TextUnformatted("Новая игра — выбери слот");
            ImGui::Separator();
            for (int s = 1; s <= kMaxSaveSlots; ++s) {
                char label[64];
                std::snprintf(label, sizeof label, "Слот %d%s", s,
                              slot_occupied(s) ? "  (перезапись)" : "");
                if (ImGui::Button(label, btn)) {
                    ctx.saveSlot = s;
                    ctx.newRunWanted = true;
                    ctx.newRunWipeSlot = true;
                    ctx.newRunEnterPlaying = true;
                    ctx.newRunRetargetIntro = false;
                }
            }
            ImGui::Spacing();
            if (ImGui::Button("Назад", btn)) ctx.shell.menuPage = 0;
        } else {
            ImGui::TextUnformatted("НАСТРОЙКИ");
            ImGui::Separator();
            if (ctx.drawSettingsPage) ctx.drawSettingsPage(ctx.cbUser);
            ImGui::Spacing();
            if (ImGui::Button("Назад", btn)) {
                ctx.shell.menuPage = 0;
                ctx.shell.settingsTab = nullptr;
                ctx.rebindCapture = -1;
            }
        }
        ImGui::End();

        if (ctx.shell.menuPage == 0 && io.DisplaySize.y >= 580.0f) {
            ImGui::SetNextWindowPos(
                ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - 20.0f),
                ImGuiCond_Always, ImVec2(0.5f, 1.0f));
            ImGui::Begin("##menu_hints", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoInputs);
            ImGui::TextColored(crt::kPhosphor,
                               "ПАМЯТКА ОПЕРАТОРА // ПЕРВЫЕ ДЕЙСТВИЯ");
            ImGui::Separator();
            if (ImGui::BeginTable("##hint_rows", 2,
                                  ImGuiTableFlags_SizingFixedFit)) {
                auto hint_row = [](const char* keys, const char* desc) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(crt::kAmber, "%s", keys);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(desc);
                };
                char moveBuf[64], lookBuf[48], actBuf[48], invBuf[48],
                    conBuf[48], saveBuf[48];
                std::snprintf(moveBuf, sizeof moveBuf, "[%s/%s/%s/%s] + [%s]",
                              bind_key_name(ctx.binds, "move_fwd"),
                              bind_key_name(ctx.binds, "move_left"),
                              bind_key_name(ctx.binds, "move_back"),
                              bind_key_name(ctx.binds, "move_right"),
                              bind_key_name(ctx.binds, "jump"));
                std::snprintf(lookBuf, sizeof lookBuf, "Мышь / [%s]",
                              bind_key_name(ctx.binds, "mouselook"));
                std::snprintf(actBuf, sizeof actBuf, "[%s]",
                              bind_key_name(ctx.binds, "interact"));
                std::snprintf(invBuf, sizeof invBuf, "[%s] / [%s]",
                              bind_key_name(ctx.binds, "inventory"),
                              bind_key_name(ctx.binds, "relief"));
                std::snprintf(conBuf, sizeof conBuf, "[%s]",
                              bind_key_name(ctx.binds, "console"));
                std::snprintf(saveBuf, sizeof saveBuf, "[%s] / [%s] / [%s]",
                              bind_key_name(ctx.binds, "save"),
                              bind_key_name(ctx.binds, "load"),
                              bind_key_name(ctx.binds, "menu"));
                hint_row(moveBuf, "Движение и прыжок");
                hint_row(lookBuf, "Обзор / переключение курсора");
                hint_row(actBuf,
                         "Взаимодействие (двери, ящики, NPC, мебель, лифт)");
                hint_row(invBuf, "Инвентарь / облегчение");
                hint_row("Лифт 2x2",
                         "Зайдите в кабину и нажмите действие на панели "
                         "(или ft в консоли)");
                hint_row(conBuf, "Служебная консоль (команды help, fly, ft)");
                hint_row(saveBuf, "Сохранение / загрузка / пауза");
                ImGui::EndTable();
            }
            ImGui::End();
        }
    }

    if (ctx.shell.screen == AppScreen::Pause) {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("Menu", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings);
        const ImVec2 btn(220.0f, 0.0f);
        if (ctx.shell.menuPage == 0) {
            ImGui::TextUnformatted("ПАУЗА");
            ImGui::Separator();
            struct MenuItem {
                const char* label;
                const char* command;
            };
            static constexpr MenuItem kItems[] = {
                {"Продолжить", "menu"},
                {"Сохранить", "save"},
                {"Загрузить", "load"},
            };
            if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
            for (const MenuItem& item : kItems)
                if (ImGui::Button(item.label, btn))
                    exec_console_cmd(ctx, item.command);
            if (ImGui::Button("Управление", btn)) {
                ctx.shell.menuPage = 3;
                ctx.shell.settingsTab = "controls";
            }
            if (ImGui::Button("Настройки", btn)) {
                ctx.shell.menuPage = 3;
                ctx.shell.settingsTab = nullptr;
            }
            ImGui::Spacing();
            if (ImGui::Button("В главное меню", btn))
                ctx.pauseMenuReturnWanted = true;
            if (ImGui::Button("Выйти", btn)) exec_console_cmd(ctx, "quit");
        } else {
            ImGui::TextUnformatted("НАСТРОЙКИ");
            ImGui::Separator();
            if (ctx.drawSettingsPage) ctx.drawSettingsPage(ctx.cbUser);
            ImGui::Spacing();
            if (ImGui::Button("Назад", btn)) {
                ctx.shell.menuPage = 0;
                ctx.shell.settingsTab = nullptr;
                ctx.rebindCapture = -1;
            }
        }
        ImGui::End();
    }

    if (ctx.shell.screen == AppScreen::RunOver) {
        ctx.shell.death.hasSavedRun = slot_occupied(ctx.saveSlot);
        const DeathScreenAction da =
            draw_death_screen_ui(ctx.shell, ctx.saveLine);
        if (da == DeathScreenAction::ContinueFromSave) {
            ctx.loadWanted = true;
        } else if (da == DeathScreenAction::NewRun) {
            ctx.newRunWanted = true;
            ctx.newRunWipeSlot = true;
            ctx.newRunEnterPlaying = true;
            ctx.newRunRetargetIntro = false;
        } else if (da == DeathScreenAction::MainMenu) {
            ctx.newRunWanted = true;
            ctx.newRunWipeSlot = false;
            ctx.newRunEnterPlaying = false;
            ctx.newRunRetargetIntro = true;
        }
    }
}

}

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand,
                        const char* statusText, float progress) {
    if (autoStand) return;
    SDL_PumpEvents();
    if (!renderer.begin_frame(window, 0.0f, 0.0f, 0.0f)) return;
    VkCommandBuffer lcmd = renderer.current_cmd();
    for (std::uint32_t p = 0; p < gpu::kGpuPassCount; ++p) {
        const auto gp = static_cast<gpu::GpuPass>(p);
        if (gp == gpu::GpuPass::Hud) continue;
        renderer.timer.pass_begin(lcmd, gp);
        renderer.timer.pass_end(lcmd, gp);
    }
    renderer.begin_post_pass();
    hud.begin_frame();
    {
        const ImGuiIO& io = ImGui::GetIO();
        ImDrawList* bdl = ImGui::GetBackgroundDrawList();
        bdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("##loading", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoInputs);
        ImGui::TextColored(crt::kPhosphor,
                           "ГИГАХРУЩ 2 // ИНИЦИАЛИЗАЦИЯ СЕКТОРА");
        ImGui::Separator();
        ImGui::TextColored(crt::kAmber, "%s",
                           statusText ? statusText : "ЗАГРУЗКА...");
        ImGui::Spacing();
        const float p =
            progress < 0.0f ? 0.0f : (progress > 1.0f ? 1.0f : progress);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kPhosphor);
        ImGui::ProgressBar(p, ImVec2(380.0f, 14.0f), "");
        ImGui::PopStyleColor();
        ImGui::End();
    }
    renderer.timer.pass_begin(lcmd, gpu::GpuPass::Hud);
    hud.render(lcmd);
    renderer.timer.pass_end(lcmd, gpu::GpuPass::Hud);
    renderer.end_frame(window);
}

void draw_game_ui_dispatch(GameUiDispatchCtx& ctx) {
    if (ctx.shell.screen == AppScreen::Playing) draw_playing_hud(ctx);
    if (ctx.showHud && (ctx.shell.screen == AppScreen::Playing ||
                        ctx.shell.screen == AppScreen::Pause))
        draw_debug_overlay(ctx);

    if (ctx.showConsole) {
        const bool wasOpen = ctx.showConsole;
        if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
        draw_console_ui(&ctx.showConsole, &ctx.consoleFocus, ctx.consoleInput,
                        ctx.consoleInputCap, ctx.console, ctx.consoleCtx,
                        ctx.consoleLog, ctx.consoleHistory, ctx.consoleHistPos);
        if (wasOpen && !ctx.showConsole && ctx.shell.playing() &&
            ctx.shell.window == UiWindow::None && !ctx.showBloknet)
            sync_mouse_capture(ctx, true);
    }

    if (ctx.bloknetToggle) {
        ctx.bloknetToggle = false;
        ctx.showBloknet = !ctx.showBloknet;
        if (ctx.showBloknet) {
            ctx.showConsole = false;
            sync_mouse_capture(ctx, false);
        } else if (ctx.shell.playing() && ctx.shell.window == UiWindow::None) {
            sync_mouse_capture(ctx, true);
        }
    }
    if (ctx.showBloknet) {
        const bool wasOpen = ctx.showBloknet;
        const BloknetLiveSnap bsnap = make_bloknet_snap(ctx);
        draw_bloknet_ui(&ctx.showBloknet, ctx.bloknetUi, bsnap);
        if (wasOpen && !ctx.showBloknet && ctx.shell.playing() &&
            ctx.shell.window == UiWindow::None && !ctx.showConsole)
            sync_mouse_capture(ctx, true);
    }

    draw_inventory_modal(ctx);

    if (ctx.consoleCtx.dealVerb != game::DealVerb::None) {
        ctx.consoleCtx.dealVerb = game::DealVerb::None;
        std::fprintf(stderr,
                     "[торг] t=%llu deal: окно сделки не открыто — заявка снята\n",
                     static_cast<unsigned long long>(ctx.simTick));
    }
    if (ctx.consoleCtx.requestFloor != game::ConsoleContext::kNoRequest) {
        ctx.pendingTeleport = ctx.consoleCtx.requestFloor;
        ctx.pendingLandHub = ctx.consoleCtx.requestLandHub;
        ctx.consoleCtx.requestFloor = game::ConsoleContext::kNoRequest;
        ctx.consoleCtx.requestLandHub = -1;
    }

    draw_craft_modal(ctx);
    draw_journal_modal(ctx);
    draw_elevator_modal(ctx);
    draw_teller_modal(ctx);
    draw_conversation_modal(ctx);
    draw_screens(ctx);
}

}
