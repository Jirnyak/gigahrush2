#include "app/app_ui_dispatch.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "app/app_debug_overlay.h"
#include "app/app_floor_io.h"
#include "app/app_floor_setup.h"
#include "app/bloknet_ui.h"
#include "app/console_ui.h"
#include "app/hud_ui.h"
#include "app/save_slot.h"
#include "app/ui_shell.h"
#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/chronicle.h"
#include "game/console.h"
#include "game/container.h"
#include "game/conversation.h"
#include "game/craft.h"
#include "game/deed.h"
#include "game/desire.h"
#include "game/effect.h"
#include "game/elevator.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/faction.h"
#include "game/fast_travel.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/focus.h"
#include "game/growth.h"
#include "game/interactor.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/keybind.h"
#include "game/loot.h"
#include "game/network.h"
#include "game/npc_ref.h"
#include "game/prop_system.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/rpg.h"
#include "game/samosbor.h"
#include "input/input.h"
#include "render/crt_style.h"
#include "render/gpu_timer.h"
#include "render/imgui_layer.h"
#include "render/intro_ui.h"
#include "render/inventory_ui.h"
#include "render/journal_ui.h"
#include "render/vk_renderer.h"
#include "sim/controller.h"
#include "world/medium.h"
#include "world/world.h"

namespace giga::app {

void sync_mouse_capture(InputState& input, SDL_Window* window, bool on) {
    input.set_mouselook(on);
    if (window) SDL_SetWindowRelativeMouseMode(window, on);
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

namespace {

bool g_seenInventory = false;
bool g_seenJournal = false;

const char* floor_title_ru(game::FloorKind kind) {
    switch (kind) {
        case game::FloorKind::Padic:          return "Общага (Падик)";
        case game::FloorKind::Blame:          return "Блейм";
        case game::FloorKind::Khrushi:        return "Хрущи";
        case game::FloorKind::Boiler:         return "Котельная";
        case game::FloorKind::Collector:      return "Коллектор";
        case game::FloorKind::Archive:        return "Спецархив ЭВМ";
        case game::FloorKind::Depot:          return "Подземное депо";
        case game::FloorKind::Hydroponics:    return "Гидропоника";
        case game::FloorKind::Conduit:        return "Глубинный ствол";
        case game::FloorKind::Infirmary:      return "Санчасть";
        case game::FloorKind::Substation:     return "Подстанция";
        case game::FloorKind::Bazaar:         return "Рынок секторов";
        case game::FloorKind::Slaughterhouse: return "Скотобойня";
        case game::FloorKind::Metro:          return "Станция метро";
        case game::FloorKind::Reactor:        return "Реакторный блок";
        case game::FloorKind::Count:          break;
    }
    return "Сектор";
}

const char* floor_title_for_no(int floorNo) {
    const game::FloorSpec* sp = spec_for_floor(floorNo);
    return sp ? floor_title_ru(sp->kind) : "Сектор";
}

const char* floor_danger_suffix(int floorNo) {
    const game::FloorSpec* sp = spec_for_floor(floorNo);
    if (!sp) return "";
    if (sp->kind == game::FloorKind::Blame) return " (ОПАСНО: обрывы и пустота!)";
    if (sp->hostility >= 0.65f) return " (ОПАСНО)";
    if (sp->hostility >= 0.40f) return " (повышенная угроза)";
    return "";
}

const char* bind_key_name(const game::KeybindTable& binds, const char* action) {
    const game::KeyBind* kb = binds.find(action);
    const char* name =
        kb ? SDL_GetScancodeName(static_cast<SDL_Scancode>(kb->scancode)) : "";
    return (name && *name) ? name : "?";
}

void sync_mouse_capture(GameUiDispatchCtx& ctx, bool on) {
    giga::app::sync_mouse_capture(ctx.input, ctx.window, on);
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
    if (ctx.simTick < 5u) {
        g_seenInventory = false;
        g_seenJournal = false;
    }
    char interactBuf[96] = {};
    char objBuf[160] = {};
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
    hctx.keyInteract = bind_key_name(ctx.binds, "interact");
    hctx.keyInventory = bind_key_name(ctx.binds, "inventory");
    hctx.keyJournal = bind_key_name(ctx.binds, "journal");
    hctx.keyRelief = bind_key_name(ctx.binds, "relief");
    hctx.keyMenu = bind_key_name(ctx.binds, "menu");
    hctx.floorNumber = ctx.currentFloor;
    hctx.floorName = floor_title_for_no(ctx.currentFloor);
    hctx.hasSeenInventory = g_seenInventory;
    hctx.hasSeenJournal = g_seenJournal;

    if (const auto* nro = ctx.reg.valid(ctx.player)
                              ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
                              : nullptr;
        nro != nullptr && game::npc_ref_current(ctx.pool, *nro)) {
        const game::NpcHandle me = game::npc_handle(nro->id, nro->gen);
        for (const game::Desire& d : ctx.desires.rows) {
            if (d.executor != me || (d.amount == 0 && d.debt == 0) ||
                !ctx.pool.handle_valid(d.customer))
                continue;
            if (d.amount > 0) {
                const game::ItemId want = game::item_of_row(d.target.id);
                const std::int64_t have =
                    game::inventory_count(ctx.pool.inventory(nro->id), want);
                std::snprintf(objBuf, sizeof objBuf, "Цель: %s (%lld/%u)",
                              game::item_name(want), static_cast<long long>(have),
                              static_cast<unsigned>(d.amount));
            } else {
                std::snprintf(objBuf, sizeof objBuf,
                              "Сдать задание: заберите %u ₽ у заказчика",
                              static_cast<unsigned>(d.debt));
            }
            break;
        }
    }
    if (!objBuf[0]) {
        std::snprintf(objBuf, sizeof objBuf,
                      "Осмотрите этаж · Ищите ящики, терминал и жильцов [%s]",
                      hctx.keyInteract);
    }
    hctx.activeObjective = objBuf;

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
    }
    if (ctx.reg.valid(ctx.player) && ctx.activeLayer != kInvalidLayer) {
        const vec3& gp = ctx.reg.get<const Transform>(ctx.player).pos;
        hctx.shelterValid = true;
        hctx.sheltered = game::body_is_sheltered(
            ctx.stack.layer(ctx.activeLayer), ctx.floorRooms, ctx.doors.list,
            ctx.doors.lift, game::door_closed, gp);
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
    g_seenInventory = true;

    const auto* nrInv = ctx.reg.try_get<const game::NpcRef>(ctx.player);
    if (!nrInv || !ctx.pool.valid(nrInv->id)) return;

    game::Inventory& pinv = ctx.pool.inventory(nrInv->id);
    game::Equipped& peq = ctx.reg.get_or_emplace<game::Equipped>(ctx.player);
    InvUiPolicy policy{};
    policy.instances = &ctx.itemInstances;
    policy.allowUse = true;
    policy.rpg = ctx.reg.try_get<const game::RpgStats>(ctx.player);
    const game::PerkMask allowedPerks =
        game::perks_allowed({.view = &ctx.condView, .self = ctx.player});
    policy.perksAllowed = &allowedPerks;
    policy.maxHp = static_cast<std::uint16_t>(
        std::max<int>(0, ctx.pool.max_hp(nrInv->id)));
    policy.maxPsi = game::body_max_psi(ctx.reg, ctx.player, ctx.simTick);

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

    char barterTitleBuf[48] = {};
    char dealRateBuf[96] = {};
    if (ctx.lootEntity != entt::null && ctx.lootIsBarter) {
        npcInv = &ctx.pool.inventory(ctx.convNpc);
        npcEq = ctx.reg.try_get<const game::Equipped>(ctx.lootEntity);
        bterms = game::barter_terms_for(
            static_cast<game::Faction>(ctx.pool.faction(ctx.convNpc)));
        std::snprintf(barterTitleBuf, sizeof barterTitleBuf, "БАРТЕР (%u%%)",
                      static_cast<unsigned>(bterms.payMultE3 / 10u));
        side.title = barterTitleBuf;
        side.slots = npcInv->slots;
        side.count = game::kInvSlots;
        std::snprintf(dealRateBuf, sizeof dealRateBuf,
                      "Курс скупщика: приём %u%%  |  продажа %u%%",
                      static_cast<unsigned>(bterms.payMultE3 / 10u),
                      static_cast<unsigned>(bterms.chargeMultE3 / 10u));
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
        policy.dealRateLine = dealRateBuf;
        bool hasRublesToAdd = false;
        bool hasRublesOnScales = false;
        for (int i = 0; i < game::kInvSlots; ++i) {
            const game::ItemSlot& s = pinv.slots[i];
            if (!game::item_valid(s.item) || s.count == 0u) continue;
            const game::ItemDef& d = game::item_def(s.item);
            if (d.parPct != 100u || d.value <= 0) continue;
            if (ownQty[i] < ownCap[i]) hasRublesToAdd = true;
            if (ownQty[i] > 0u) hasRublesOnScales = true;
        }
        policy.dealCanBalance = bpv.anyMarked &&
                                ((bpv.cash > 0 && hasRublesToAdd) ||
                                 (bpv.cash < 0 && hasRublesOnScales));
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
            handBusy = anchor_loaded(
                ctx.reg, ctx.player,
                game::body_hand_node(ctx.reg, ctx.player,
                                     r.eqSlot == game::hand_slot(true) ? 1 : 0));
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
    case InvUiRequest::Kind::AddAttr:
        if (r.slot < game::kAttrCount) {
            if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
            char cmd[32];
            std::snprintf(cmd, sizeof cmd, "attr %s", game::kAttrTag[r.slot]);
            exec_console_cmd(ctx, cmd);
        }
        break;
    case InvUiRequest::Kind::TakePerk:
        if (r.slot < game::kPerkCount) {
            if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
            char cmd[96];
            std::snprintf(cmd, sizeof cmd, "perk %s", game::kPerkIds[r.slot]);
            exec_console_cmd(ctx, cmd);
        }
        break;
    case InvUiRequest::Kind::BalanceRubles: {
        if (!ctx.lootIsBarter || !npcInv) break;
        const game::BarterPreview cur = game::barter_preview(
            pinv, &peq, *npcInv, npcEq, ctx.barterOffer, bterms, barterCredit);
        if (cur.cash > 0) {
            std::int64_t need = cur.cash;
            for (int i = 0; i < game::kInvSlots && need > 0; ++i) {
                const game::ItemSlot& s = pinv.slots[i];
                if (!game::item_valid(s.item) || s.count == 0u) continue;
                const game::ItemDef& d = game::item_def(s.item);
                if (d.parPct != 100u || d.value <= 0) continue;
                const std::uint16_t curOff = game::barter_offered(
                    ctx.barterOffer, game::BarterSide::Own, pinv, &peq, i);
                const std::uint16_t cap = game::barter_cap(pinv, &peq, i);
                if (curOff >= cap) continue;
                const std::int64_t unit = d.value;
                const std::int64_t wantUnits = (need + unit - 1) / unit;
                const std::int64_t room = static_cast<std::int64_t>(cap - curOff);
                const std::int32_t add =
                    static_cast<std::int32_t>(std::min(wantUnits, room));
                if (add > 0) {
                    game::barter_offer_step(ctx.barterOffer,
                                            game::BarterSide::Own, pinv, &peq,
                                            i, add);
                    need -= static_cast<std::int64_t>(add) * unit;
                }
            }
        } else if (cur.cash < 0) {
            std::int64_t excess = -cur.cash;
            for (int i = game::kInvSlots - 1; i >= 0 && excess > 0; --i) {
                const game::ItemSlot& s = pinv.slots[i];
                if (!game::item_valid(s.item) || s.count == 0u) continue;
                const game::ItemDef& d = game::item_def(s.item);
                if (d.parPct != 100u || d.value <= 0) continue;
                const std::uint16_t curOff = game::barter_offered(
                    ctx.barterOffer, game::BarterSide::Own, pinv, &peq, i);
                if (curOff == 0u) continue;
                const std::int64_t unit = d.value;
                const std::int64_t dropUnits = excess / unit;
                if (dropUnits <= 0) continue;
                const std::int32_t sub = static_cast<std::int32_t>(
                    std::min<std::int64_t>(dropUnits, curOff));
                if (sub > 0) {
                    game::barter_offer_step(ctx.barterOffer,
                                            game::BarterSide::Own, pinv, &peq,
                                            i, -sub);
                    excess -= static_cast<std::int64_t>(sub) * unit;
                }
            }
        }
        break;
    }
    default:
        break;
    }
}

void draw_craft_modal(GameUiDispatchCtx& ctx) {
    static bool wasCraftOpen = false;
    if (ctx.shell.window != UiWindow::Craft || !ctx.reg.valid(ctx.player)) {
        wasCraftOpen = false;
        return;
    }
    const game::InteractId bench = craft_station_under_aim(ctx.reg, ctx.focus);
    const bool isTerminal = (bench == game::interact_row("terminal"));
    if (!wasCraftOpen) {
        wasCraftOpen = true;
        ctx.terminalTab = isTerminal ? 1 : 0;
    }
    if (!isTerminal) ctx.terminalTab = 0;

    if (const auto* nrk = ctx.reg.try_get<const game::NpcRef>(ctx.player)) {
        if (ctx.pool.valid(nrk->id)) {
            bool craftOpen = true;
            if (isTerminal) {
                const ImGuiViewport* vp = ImGui::GetMainViewport();
                const float maxW = std::max(280.0f, vp->WorkSize.x - 16.0f);
                const float maxH = std::max(240.0f, vp->WorkSize.y - 16.0f);
                const float winW = std::clamp(
                    vp->WorkSize.x * 0.88f, std::min(560.0f, maxW),
                    std::min(1240.0f, maxW));
                const float winH = std::clamp(
                    vp->WorkSize.y * 0.88f, std::min(400.0f, maxH),
                    std::min(840.0f, maxH));
                ImGui::SetNextWindowPos(
                    ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                           vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                    ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Appearing);
                ImGui::SetNextWindowSizeConstraints(
                    ImVec2(std::min(280.0f, maxW), std::min(240.0f, maxH)),
                    ImVec2(maxW, maxH));
                const ImGuiWindowFlags tflags =
                    ImGuiWindowFlags_NoCollapse |
                    (ctx.terminalTab == 1
                         ? (ImGuiWindowFlags_NoScrollbar |
                            ImGuiWindowFlags_NoScrollWithMouse)
                         : ImGuiWindowFlags_None);
                if (ImGui::Begin("ТЕРМИНАЛ // ХРУЩНЕТ И СБОРКА", &craftOpen,
                                 tflags)) {
                    if (ImGui::Button(ctx.terminalTab == 1 ? "[ ХРУЩНЕТ ]"
                                                           : "  ХРУЩНЕТ  "))
                        ctx.terminalTab = 1;
                    ImGui::SameLine();
                    if (ImGui::Button(ctx.terminalTab == 0 ? "[ СБОРКА ]"
                                                           : "  СБОРКА  "))
                        ctx.terminalTab = 0;
                    ImGui::Separator();
                    if (ctx.terminalTab == 1) {
                        const BloknetLiveSnap bsnap = make_bloknet_snap(ctx);
                        draw_bloknet_panel(ctx.bloknetUi, bsnap);
                        if (!ImGui::IsAnyItemActive() &&
                            ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                            craftOpen = false;
                        }
                    }
                }
                ImGui::End();
                if (craftOpen && ctx.terminalTab == 0) {
                    const game::Equipped* ceq =
                        ctx.reg.try_get<const game::Equipped>(ctx.player);
                    const CraftUiRequest crq = draw_crafting_window_ui(
                        &craftOpen, ctx.crafting, ctx.pool.inventory(nrk->id),
                        ceq, bench);
                    if (crq.kind != CraftUiRequest::Kind::None &&
                        ctx.pendingCraftReq.kind == CraftUiRequest::Kind::None)
                        ctx.pendingCraftReq = crq;
                }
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
                wasCraftOpen = false;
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
    g_seenJournal = true;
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
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float maxElevW = std::max(280.0f, vp->WorkSize.x - 16.0f);
    ImGui::SetNextWindowSize(ImVec2(std::min(440.0f, maxElevW), 0.0f),
                             ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(std::min(280.0f, maxElevW), 0.0f),
        ImVec2(maxElevW, std::max(220.0f, vp->WorkSize.y - 16.0f)));
    bool elevOpen = true;
    if (ImGui::Begin("ЛИФТ", &elevOpen)) {
        if (shaft < 0) {
            ImGui::TextColored(crt::kDanger, "[ВНЕ КАБИНЫ ЛИФТА]");
            ImGui::TextWrapped(
                "Встаньте в кабину лифта — 4 лифта на узлах 2x2 "
                "(каждый второй узел решётки), одинаково на каждом этаже.");
        } else {
            ImGui::Text("ЛИФТ %d  |  ЭТАЖ %d: %s", shaft, ctx.currentFloor,
                        floor_title_for_no(ctx.currentFloor));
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
            const int dstDown =
                game::next_labelled_floor(ctx.registry, ctx.currentFloor, -1);
            const int dstUp =
                game::next_labelled_floor(ctx.registry, ctx.currentFloor, +1);
            char downLabel[128];
            if (dstDown != ctx.currentFloor)
                std::snprintf(downLabel, sizeof downLabel,
                              "▼ ВНИЗ → Этаж %d: %s%s##dn", dstDown,
                              floor_title_for_no(dstDown),
                              floor_danger_suffix(dstDown));
            else
                std::snprintf(downLabel, sizeof downLabel,
                              "▼ ВНИЗ (ниже этажей нет)##dn");
            char upLabel[128];
            if (dstUp != ctx.currentFloor)
                std::snprintf(upLabel, sizeof upLabel,
                              "▲ ВВЕРХ → Этаж %d: %s%s##up", dstUp,
                              floor_title_for_no(dstUp),
                              floor_danger_suffix(dstUp));
            else
                std::snprintf(upLabel, sizeof upLabel,
                              "▲ ВВЕРХ (выше этажей нет)##up");

            ImGui::BeginDisabled(cabin < 0 || !cabinPower ||
                                 dstDown == ctx.currentFloor);
            if (ImGui::Button(downLabel, ImVec2(-FLT_MIN, 0))) {
                if (cabin >= 0 && dstDown != ctx.currentFloor &&
                    ctx.startLiftRide &&
                    ctx.startLiftRide(ctx.cbUser, dstDown, cabin, true)) {
                    ctx.shell.close_window();
                    if (ctx.shell.playing() && !ctx.showConsole)
                        sync_mouse_capture(ctx, true);
                }
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(cabin < 0 || !cabinPower ||
                                 dstUp == ctx.currentFloor);
            if (ImGui::Button(upLabel, ImVec2(-FLT_MIN, 0))) {
                if (cabin >= 0 && dstUp != ctx.currentFloor &&
                    ctx.startLiftRide &&
                    ctx.startLiftRide(ctx.cbUser, dstUp, cabin, true)) {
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
                char row[128];
                std::snprintf(row, sizeof row, "Этаж %d: %s%s##ft%d", f,
                              floor_title_for_no(f), floor_danger_suffix(f), f);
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
                ImGui::TextWrapped(
                    "Быстрый вызов откроется после посещения других лифтовых узлов");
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

    static int pendingOverwriteSlot = 0;
    if (ctx.shell.screen != AppScreen::Menu || ctx.shell.menuPage != 2)
        pendingOverwriteSlot = 0;

    if (ctx.shell.screen == AppScreen::Menu) {
        ImGuiIO& io = ImGui::GetIO();
        ImDrawList* mdl = ImGui::GetBackgroundDrawList();
        mdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        ctx.introFx.step_draw(mdl, io.DisplaySize.x, io.DisplaySize.y,
                              io.DeltaTime);
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(0.0f, 0.0f),
            ImVec2(std::max(260.0f, io.DisplaySize.x - 16.0f),
                   std::max(220.0f, io.DisplaySize.y - 16.0f)));
        ImGui::Begin("##mainmenu", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings);
        const ImVec2 btn(std::min(240.0f, std::max(180.0f, io.DisplaySize.x - 48.0f)), 0.0f);
        if (ctx.shell.menuPage == 0) {
            ImGui::Separator();
            int continueSlot = slot_occupied(ctx.saveSlot) ? ctx.saveSlot : 0;
            if (continueSlot == 0) {
                for (int s = 1; s <= kMaxSaveSlots; ++s) {
                    if (slot_occupied(s)) {
                        continueSlot = s;
                        break;
                    }
                }
            }
            if (continueSlot > 0) {
                char contLabel[48];
                std::snprintf(contLabel, sizeof contLabel,
                              "Продолжить (Слот %d)", continueSlot);
                if (ImGui::Button(contLabel, btn)) {
                    ctx.saveSlot = continueSlot;
                    ctx.loadWanted = true;
                }
            }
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
            if (pendingOverwriteSlot > 0) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 280.0f);
                ImGui::TextColored(
                    crt::kAmber,
                    "Слот %d уже занят. Перезаписать сохранение и начать заново?",
                    pendingOverwriteSlot);
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                if (ImGui::Button("Отмена", btn)) {
                    pendingOverwriteSlot = 0;
                }
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kDanger);
                if (ImGui::Button("Да, перезаписать", btn)) {
                    ctx.saveSlot = pendingOverwriteSlot;
                    ctx.newRunWanted = true;
                    ctx.newRunWipeSlot = true;
                    ctx.newRunEnterPlaying = true;
                    ctx.newRunRetargetIntro = false;
                    pendingOverwriteSlot = 0;
                }
                ImGui::PopStyleColor();
            } else {
                for (int s = 1; s <= kMaxSaveSlots; ++s) {
                    char label[64];
                    std::snprintf(label, sizeof label, "Слот %d%s", s,
                                  slot_occupied(s) ? "  (занят)" : "");
                    if (ImGui::Button(label, btn)) {
                        if (slot_occupied(s)) {
                            pendingOverwriteSlot = s;
                        } else {
                            ctx.saveSlot = s;
                            ctx.newRunWanted = true;
                            ctx.newRunWipeSlot = true;
                            ctx.newRunEnterPlaying = true;
                            ctx.newRunRetargetIntro = false;
                        }
                    }
                }
                ImGui::Spacing();
                if (ImGui::Button("Назад", btn)) ctx.shell.menuPage = 0;
            }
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

        if (ctx.shell.menuPage == 0 && io.DisplaySize.y >= 640.0f &&
            io.DisplaySize.x >= 500.0f) {
            const float hintMaxW = std::min(680.0f, io.DisplaySize.x - 24.0f);
            ImGui::SetNextWindowPos(
                ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - 16.0f),
                ImGuiCond_Always, ImVec2(0.5f, 1.0f));
            ImGui::SetNextWindowSizeConstraints(
                ImVec2(0.0f, 0.0f), ImVec2(hintMaxW, io.DisplaySize.y * 0.34f));
            ImGui::Begin("##menu_hints", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoInputs);
            ImGui::TextColored(crt::kPhosphor,
                               "ПАМЯТКА ЖИЛЬЦА // ПЕРВЫЕ ШАГИ");
            ImGui::Separator();
            if (ImGui::BeginTable("##hint_rows", 2,
                                  ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("##k", ImGuiTableColumnFlags_WidthFixed, 170.0f);
                ImGui::TableSetupColumn("##d", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                auto hint_row = [](const char* keys, const char* desc) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(crt::kAmber, "%s", keys);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextWrapped("%s", desc);
                };
                char moveBuf[64], lookBuf[48], actBuf[48], invBuf[48],
                    saveBuf[48];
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
                std::snprintf(invBuf, sizeof invBuf, "[%s] / [%s] / [%s]",
                              bind_key_name(ctx.binds, "inventory"),
                              bind_key_name(ctx.binds, "journal"),
                              bind_key_name(ctx.binds, "relief"));
                std::snprintf(saveBuf, sizeof saveBuf, "[%s] / [%s] / [%s]",
                              bind_key_name(ctx.binds, "save"),
                              bind_key_name(ctx.binds, "load"),
                              bind_key_name(ctx.binds, "menu"));
                hint_row(moveBuf, "Движение и прыжок");
                hint_row(lookBuf, "Обзор / освободить курсор");
                hint_row(actBuf,
                         "Взаимодействие (двери, ящики, жильцы, верстак, терминал, лифт)");
                hint_row(invBuf, "Рюкзак и навыки / журнал / облегчение");
                hint_row("Самосбор",
                         "При сирене укройтесь в кабине лифта (закройте створку) или в гермоотсеке");
                hint_row(saveBuf, "Быстрое сохранение / загрузка / пауза");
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
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(0.0f, 0.0f),
            ImVec2(std::max(260.0f, io.DisplaySize.x - 16.0f),
                   std::max(220.0f, io.DisplaySize.y - 16.0f)));
        ImGui::Begin("Menu", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings);
        const ImVec2 btn(std::min(220.0f, std::max(180.0f, io.DisplaySize.x - 48.0f)), 0.0f);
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
        const float maxLoadW = std::max(260.0f, io.DisplaySize.x - 32.0f);
        const float barW = std::min(380.0f, maxLoadW - 24.0f);
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f),
                                            ImVec2(maxLoadW, std::max(180.0f, io.DisplaySize.y - 32.0f)));
        ImGui::Begin("##loading", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoInputs);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + barW);
        ImGui::TextColored(crt::kPhosphor,
                           "ГИГАХРУЩ 2 // ПОГРУЖЕНИЕ В СЕКТОР");
        ImGui::Separator();
        const char* shownStatus =
            (statusText && std::strstr(statusText, "СБРОС СЕКТОРА") != nullptr)
                ? "ПОГРУЖЕНИЕ В СЕКТОР // ЭТАЖ 6: ХРУЩИ"
                : (statusText ? statusText : "ЗАГРУЗКА...");
        ImGui::TextColored(crt::kAmber, "%s", shownStatus);
        ImGui::Spacing();
        const float p =
            progress < 0.0f ? 0.0f : (progress > 1.0f ? 1.0f : progress);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kPhosphor);
        ImGui::ProgressBar(p, ImVec2(barW, 14.0f), "");
        ImGui::PopStyleColor();
        ImGui::Spacing();
        ImGui::TextColored(
            crt::kPhosphorDim,
            "Совет: услышав сирену Самосбора, закройтесь в кабине лифта или гермоотсеке.");
        ImGui::PopTextWrapPos();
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
                        ctx.shell.screen == AppScreen::Pause)) {
        const DebugOverlayCtx dbg{
            .reg = ctx.reg,
            .pool = ctx.pool,
            .stack = ctx.stack,
            .player = ctx.player,
            .activeLayer = ctx.activeLayer,
            .currentFloor = ctx.currentFloor,
            .currentSpec = ctx.currentSpec,
            .simTick = ctx.simTick,
            .frameDt = ctx.frameDt,
            .fbw = ctx.fbw,
            .fbh = ctx.fbh,
            .cubeMs = ctx.cubeMs,
            .bodyMs = ctx.bodyMs,
            .buildKind = ctx.buildKind,
            .account = camera_account(ctx.reg, ctx.pool, ctx.player),
            .renderer = ctx.renderer,
            .voxelMirror = ctx.voxelMirror,
            .propPass = ctx.propPass,
            .cullPass = ctx.cullPass,
            .verletPass = ctx.verletPass,
            .dripEmitters = ctx.dripEmitters,
            .streamer = ctx.streamer,
            .registry = ctx.registry,
            .nav = ctx.nav,
            .floorRooms = ctx.floorRooms,
            .samosbor = ctx.samosbor,
            .samosborCycles = ctx.samosborCycles,
            .samosborDamage = ctx.samosborDamage,
            .needs = ctx.needs,
            .needsHpLost = ctx.needsHpLost,
            .meleeHits = ctx.meleeHits,
            .deaths = ctx.deaths,
            .kills = ctx.kills,
            .heardMobs = ctx.heardMobs,
            .ledger = ctx.ledger,
            .containerTake = ctx.containerTake,
            .crafting = ctx.crafting,
            .crafted = ctx.crafted,
            .scrapped = ctx.scrapped,
            .recipesLearned = ctx.recipesLearned,
            .macroSim = ctx.macroSim,
            .macroStats = ctx.macroStats,
            .relTick = ctx.relTick,
            .chron = ctx.chron,
            .aiTick = ctx.aiTick,
            .placeTick = ctx.placeTick,
            .noiseField = ctx.noiseField,
            .rumourLine = ctx.rumourLine,
            .speechLine = ctx.speechLine,
            .speechSit = ctx.speechSit,
            .saveLine = ctx.saveLine,
            .saveLineAt = ctx.saveLineAt,
            .elevDiagLine = ctx.elevDiagLine,
            .elevDiagAt = ctx.elevDiagAt,
        };
        draw_debug_overlay(dbg);
    }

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
