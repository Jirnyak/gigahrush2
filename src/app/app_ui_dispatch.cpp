#include "app/app_camera.h"
#include "app/app_ui_dispatch.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <system_error>

#include "app/app_floor_io.h"
#include "app/app_floor_setup.h"
#include "app/app_paths.h"
#include "app/console_ui.h"
#include "app/hud_ui.h"
#include "app/save_slot.h"
#include "app/settings_ui.h"
#include "app/ui_shell.h"
#include "core/text.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/chronicle.h"
#include "game/container.h"
#include "game/container_kind.h"
#include "game/craft.h"
#include "game/damage.h"
#include "game/deal.h"
#include "game/effect.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/faction.h"
#include "game/fast_travel.h"
#include "game/floor_column.h"
#include "game/floor_registry.h"
#include "game/focus.h"
#include "game/condition.h"
#include "game/item_charge.h"
#include "game/item_need.h"
#include "game/prey.h"
#include "game/perceive.h"
#include "game/prop_system.h"
#include "game/rpg.h"
#include "input/input.h"
#include "input/keybind.h"
#include "render/crt_style.h"
#include "render/gpu_timer.h"
#include "render/imgui_layer.h"
#include "render/intro_ui.h"
#include "render/inventory_ui.h"
#include "render/journal_ui.h"
#include "render/vk_renderer.h"
#include "world/world.h"

namespace giga::app {

void sync_mouse_capture(InputState& input, SDL_Window* window, bool on) {
    input.set_mouselook(on);
    if (window) SDL_SetWindowRelativeMouseMode(window, on);
}

void deed_on(std::vector<game::Deed>& queue, Entity at, game::VerbId verb,
             std::uint32_t amount, std::uint8_t slot) {
    game::Deed d;
    if (at != entt::null)
        d.object = game::ObjectRef{game::ObjectKind::Interactor, {}, 0,
                                   static_cast<std::uint32_t>(entt::to_integral(at))};
    d.amount = amount;
    d.verb = verb;
    d.slot = slot;
    queue.push_back(d);
}

game::InteractId craft_station_under_aim(const Registry& reg,
                                         const game::Focus& focus) {
    if (focus.valid() && reg.valid(focus.entity)) {
        if (const auto* ia = reg.try_get<const game::Interactable>(focus.entity))
            return game::interact_craft_station(ia->row);
    }
    return game::kNoInteract;
}

namespace {

bool cell_before(const game::Inventory& bag, const game::Equipped& worn, int ia, int ib,
                 std::uint8_t sortMode) {
    const game::ItemSlot& sa = bag.slots[ia];
    const game::ItemSlot& sb = bag.slots[ib];
    const bool fa = game::item_valid(sa.item) && sa.count > 0u;
    const bool fb = game::item_valid(sb.item) && sb.count > 0u;
    if (!fa || !fb) return fa && !fb;

    const bool wornA = game::equip_holds(worn, static_cast<std::size_t>(ia));
    const bool wornB = game::equip_holds(worn, static_cast<std::size_t>(ib));
    if (wornA != wornB) return wornA;

    const game::ItemDef& da = game::item_def(sa.item);
    const game::ItemDef& db = game::item_def(sb.item);
    if (sortMode == 1u) {
        const std::uint64_t wa = static_cast<std::uint64_t>(da.massG) * sa.count;
        const std::uint64_t wb = static_cast<std::uint64_t>(db.massG) * sb.count;
        if (wa != wb) return wa > wb;
    } else if (sortMode == 2u) {
        const std::int64_t va = static_cast<std::int64_t>(da.value) * sa.count;
        const std::int64_t vb = static_cast<std::int64_t>(db.value) * sb.count;
        if (va != vb) return va > vb;
    } else {
        if (da.category != db.category) return da.category < db.category;
        if (da.value != db.value) return da.value > db.value;
    }
    const int name = std::strcmp(game::item_name(sa.item), game::item_name(sb.item));
    return name != 0 ? name < 0 : sa.count > sb.count;
}

bool own_bag_move(const game::Deed& d) {
    return d.verb == game::kVerbGive && d.object.kind == game::ObjectKind::Bag;
}

void move_in_bag(std::vector<game::Deed>& queue, int from, int to) {
    game::Deed d;
    d.object = game::bag_ref(static_cast<std::uint32_t>(to));
    d.verb = game::kVerbGive;
    d.slot = static_cast<std::uint8_t>(from + 1);
    queue.push_back(d);
}

void sort_bag(std::vector<game::Deed>& queue, game::Inventory bag, game::Equipped worn, int& sel,
              std::uint8_t sortMode) {
    int left = game::kInvSlots;
    const auto shift = [&](int from, int to) {
        if (left == 0) return;
        --left;
        move_in_bag(queue, from, to);
        const bool swapped = game::cell_shift(bag, &worn, static_cast<std::uint8_t>(from),
                                              static_cast<std::uint8_t>(to));
        if (sel == from && (swapped || bag.slots[from].count == 0u))
            sel = to;
        else if (sel == to && swapped)
            sel = from;
    };
    const auto held = [&](int i) { return game::equip_holds(worn, static_cast<std::size_t>(i)); };
    // Надетая стопка только принимает, и первой: влитая в чужую ячейку, она освободила бы руку
    for (const bool intoWorn : {true, false}) {
        for (int i = 0; i < game::kInvSlots; ++i) {
            if (held(i) != intoWorn) continue;
            for (int j = intoWorn ? 0 : i + 1; j < game::kInvSlots; ++j) {
                game::ItemSlot from = bag.slots[j];
                game::ItemSlot to = bag.slots[i];
                if (j != i && !held(j) && to.count > 0u && game::stack_pour(from, to) > 0u)
                    shift(j, i);
            }
        }
    }
    for (int i = 0; i < game::kInvSlots; ++i) {
        int best = i;
        for (int j = i + 1; j < game::kInvSlots; ++j)
            if (cell_before(bag, worn, j, best, sortMode)) best = j;
        if (best != i) shift(best, i);
    }
}

void format_slot_meta(int slot, char* out, std::size_t cap) {
    if (!out || cap == 0u) return;
    out[0] = '\0';
    SlotMetaInfo meta{};
    if (!slot_read_meta(slot, meta) || !meta.valid) return;
    const std::uint64_t totalMin =
        (meta.simTick * static_cast<std::uint64_t>(kSimStepMs)) / 60000ull;
    std::snprintf(out, cap, " · этаж %d · %llu ч %02llu м%s", meta.floor,
                  static_cast<unsigned long long>(totalMin / 60ull),
                  static_cast<unsigned long long>(totalMin % 60ull),
                  meta.runDead ? " · погиб" : "");
}

const char* floor_title_ru(game::FloorKind kind) {
    const auto i = static_cast<std::size_t>(kind);
    return i < game::kFloorKindCount ? game::kFloorTitleRu[i] : "";
}

const char* floor_title_for_no(int floorNo) {
    const game::FloorClaimRow* claim = game::floor_claim(floorNo);
    return claim ? floor_title_ru(claim->kind) : "";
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

void draw_playing_hud(const GameUiDispatchCtx& ctx) {
    char interactBuf[256] = {};
    HudContext hctx;
    hctx.reg = &ctx.reg;
    hctx.pool = &ctx.pool;
    hctx.player = ctx.player;
    hctx.stereo3d = ctx.stereoFrame;
    hctx.hideCrosshair = ctx.showConsole ||
                         ctx.shell.window != UiWindow::None ||
                         !ctx.shell.playing() ||
                         !camera_on_sight(ctx.camera, ctx.reg, ctx.player);
    hctx.tick = ctx.simTick;
    if (ctx.shell.playing() && ctx.reg.valid(ctx.player) &&
        ctx.activeLayer != kInvalidLayer) {
        if (const char* what = game::focus_prompt(ctx.focus, &ctx.reg)) {
            const game::ItemId need =
                ctx.focus.valid()
                    ? game::need_item_of(ctx.reg, ctx.focus.entity)
                    : game::kInvalidItem;
            if (need != game::kInvalidItem && game::item_valid(need))
                std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s (нужен: %s)",
                              bind_key_name(ctx.binds, "interact"), what,
                              game::item_name(need));
            else
                std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s",
                              bind_key_name(ctx.binds, "interact"), what);
            interactBuf[utf8_fit(interactBuf)] = '\0';
            hctx.interactPrompt = interactBuf;
        }
    }
    if (ctx.deedNote && ctx.deedNote[0] != '\0' &&
        ctx.simTick - ctx.deedNoteAt < static_cast<std::uint64_t>(2 * kSimHz))
        hctx.deedNote = ctx.deedNote;
    hud_ui_draw(hctx);
}

void draw_inventory_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Inventory ||
        !ctx.reg.valid(ctx.lootEntity)) {
        ctx.lootEntity = entt::null;
    }
    if (ctx.shell.window != UiWindow::Inventory || !ctx.reg.valid(ctx.player))
        return;

    const auto* nrInv = ctx.reg.try_get<const game::NpcRef>(ctx.player);
    if (!nrInv || !ctx.pool.valid(nrInv->id)) return;

    const game::Inventory& pinv = ctx.pool.inventory(nrInv->id);
    const game::Equipped& peq = ctx.reg.get<const game::Equipped>(ctx.player);
    InvUiPolicy policy{};
    policy.rpg = &ctx.pool.rpg(nrInv->id);
    policy.body = &ctx.pool.body(nrInv->id);
    const game::PerkMask allowedPerks =
        game::perks_allowed({.view = &ctx.condView, .self = {ctx.player}});
    policy.perksAllowed = &allowedPerks;
    policy.maxHp = game::body_ceiling(ctx.reg, ctx.player, game::Quantity::Hpmax, ctx.simTick);
    policy.maxPsi = game::body_ceiling(ctx.reg, ctx.player, game::Quantity::Psimax, ctx.simTick);
    float quantity[game::kQuantityCount];
    for (std::size_t q = 0; q < game::kQuantityCount; ++q)
        quantity[q] = game::body_quantity(ctx.reg, ctx.player,
                                          static_cast<game::Quantity>(q), ctx.simTick);
    policy.quantity = quantity;
    policy.keyInventory = bind_key_name(ctx.binds, "inventory");
    policy.keyMenu = bind_key_name(ctx.binds, "menu");

    const game::Container* boxC = nullptr;
    InvUiSide side{};
    if (ctx.lootEntity != entt::null) {
        boxC = ctx.reg.try_get<const game::Container>(ctx.lootEntity);
        if (boxC) {
            side.title = ctx.lootIsCorpse
                             ? "ТРУП"
                             : game::container_def(
                                   static_cast<game::ContainerKind>(boxC->kind))
                                   .title;
            side.slots = boxC->inv.slots;
            side.count = game::kInvSlots;
        }
    }
    const bool twoSided = side.slots != nullptr;
    if (twoSided) policy.title = "ОБЫСК";

    InvUiRequest r = inventory_ui_draw(
        ctx.invUi, policy, pinv, &peq, game::inventory_mass_g(pinv),
        game::body_carry_g(ctx.reg, ctx.player, ctx.simTick),
        twoSided ? &side : nullptr);
    const std::uint32_t lot =
        r.n < kWholeStack ? static_cast<std::uint32_t>(std::max(r.n, 1)) : 0u;

    // Номер ячейки взят с экрана: хвост прежней сортировки увёл бы из неё вещь до деяния
    if (r.kind != InvUiRequest::Kind::None) std::erase_if(ctx.deeds, own_bag_move);

    switch (r.kind) {
    case InvUiRequest::Kind::Take:
        if (boxC && r.slot < game::kInvSlots)
            deed_on(ctx.deeds, ctx.lootEntity, game::kVerbTake, lot,
                    static_cast<std::uint8_t>(r.slot + 1));
        break;
    case InvUiRequest::Kind::TakeAll:
        if (boxC) deed_on(ctx.deeds, ctx.lootEntity, game::kVerbTake);
        break;
    case InvUiRequest::Kind::Give:
        if (boxC && r.slot < game::kInvSlots)
            deed_on(ctx.deeds, ctx.lootEntity, game::kVerbGive, lot,
                    static_cast<std::uint8_t>(r.slot + 1));
        break;
    case InvUiRequest::Kind::Equip: {
        if (r.slot >= game::kInvSlots) break;
        const game::ItemId worn = pinv.slots[r.slot].item;
        game::Deed wear;
        wear.object = game::bag_ref(r.slot);
        wear.verb = game::kVerbWear;
        wear.slot = static_cast<std::uint8_t>(
            r.eqSlot != game::EquipSlot::None || !game::item_valid(worn)
                ? r.eqSlot
                : game::role_slot(game::item_def(worn).equipRole));
        ctx.deeds.push_back(wear);
        break;
    }
    case InvUiRequest::Kind::Unequip: {
        game::Deed bare;
        bare.verb = game::kVerbWear;
        bare.slot = static_cast<std::uint8_t>(r.eqSlot);
        ctx.deeds.push_back(bare);
        break;
    }
    case InvUiRequest::Kind::Drop:
    case InvUiRequest::Kind::DropStack:
        if (r.slot < game::kInvSlots)
            deed_on(ctx.deeds, entt::null, game::kVerbGive,
                    r.kind == InvUiRequest::Kind::Drop ? 1u : 0u,
                    static_cast<std::uint8_t>(r.slot + 1));
        break;
    case InvUiRequest::Kind::MoveSlot:
        if (r.slot < game::kInvSlots && r.dstSlot < game::kInvSlots)
            move_in_bag(ctx.deeds, r.slot, r.dstSlot);
        break;
    case InvUiRequest::Kind::Sort:
        sort_bag(ctx.deeds, pinv, peq, ctx.invUi.sel, r.sortMode);
        break;
    case InvUiRequest::Kind::Use:
        if (r.slot < game::kInvSlots) {
            char msg[256];
            (void)game::use_cell(ctx.consoleCtx, r.slot, msg, sizeof msg);
            std::fprintf(stderr, "[сумка] %s\n", msg);
        }
        break;
    case InvUiRequest::Kind::AddAttr:
        if (r.slot < game::kAttrCount) {
            char cmd[32];
            std::snprintf(cmd, sizeof cmd, "attr %s", game::kAttrTag[r.slot]);
            exec_shell_command(ctx, cmd);
        }
        break;
    case InvUiRequest::Kind::TakePerk:
        if (r.slot < game::kPerkCount) {
            char cmd[96];
            std::snprintf(cmd, sizeof cmd, "perk %s", game::kPerkIds[r.slot]);
            exec_shell_command(ctx, cmd);
        }
        break;
    default:
        break;
    }
}

void draw_craft_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Craft || !ctx.reg.valid(ctx.player))
        return;
    const game::InteractId bench = craft_station_under_aim(ctx.reg, ctx.focus);
    if (const auto* nrk = ctx.reg.try_get<const game::NpcRef>(ctx.player)) {
        if (ctx.pool.valid(nrk->id)) {
            bool craftOpen = true;
            const game::Equipped* ceq =
                ctx.reg.try_get<const game::Equipped>(ctx.player);
            const CraftUiRequest crq = draw_crafting_window_ui(
                &craftOpen, ctx.crafting, ctx.pool.inventory(nrk->id), ceq,
                bench);
            if (crq.kind != CraftUiRequest::Kind::None &&
                ctx.pendingCraftReq.kind == CraftUiRequest::Kind::None)
                ctx.pendingCraftReq = crq;
            if (!craftOpen) {
                ctx.shell.close_window();
                if (ctx.shell.playing() && !ctx.showConsole)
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
        const auto row_of = [&](game::NpcId who) {
            JournalRow r{};
            npc_title(ctx.pool, who, r.who, sizeof r.who);
            r.floor = ctx.pool.floor(who);
            r.floorTitle = floor_title_for_no(r.floor);
            return r;
        };
        game::pair_debtors(ctx.reg, ctx.pool, game::PairEnd{ctx.player, nrj->id},
                           [&](game::NpcId who, std::uint32_t debt) {
                               if (!ctx.pool.alive(who)) return;
                               JournalRow r = row_of(who);
                               r.debt = debt;
                               ctx.journalRows.push_back(r);
                           });
    }

    constexpr std::size_t kMaxChron = 12;
    char chronBufs[kMaxChron][192] = {};
    const char* chronPtrs[kMaxChron] = {};
    std::size_t chronN = 0;
    const std::uint32_t liveChron = ctx.chron.live();
    const std::uint32_t takeChron =
        liveChron < kMaxChron ? liveChron : static_cast<std::uint32_t>(kMaxChron);
    for (std::uint32_t i = 0; i < takeChron; ++i) {
        if (const game::Fact* f = ctx.chron.nth(liveChron - 1u - i)) {
            if (game::fact_line(*f, ctx.pool, ctx.simTick, chronBufs[chronN],
                                sizeof chronBufs[chronN]) > 0) {
                chronPtrs[chronN] = chronBufs[chronN];
                ++chronN;
            }
        }
    }

    std::array<int, game::kFloorClaimCount> sortedFloors{};
    for (std::size_t i = 0; i < game::kFloorClaimCount; ++i)
        sortedFloors[i] = game::kFloorClaims[i].number;
    std::sort(sortedFloors.begin(), sortedFloors.end(), std::greater<int>());

    std::array<JournalFloorEntry, game::kFloorClaimCount> floorEntries{};
    std::size_t floorEntryN = 0;
    for (int f : sortedFloors) {
        const game::FloorRow* row = ctx.floors.at(f);
        if (row == nullptr) continue;
        JournalFloorEntry& fe = floorEntries[floorEntryN++];
        fe.number = f;
        fe.title = floor_title_ru(row->kind);
        fe.current = (f == ctx.currentFloor);
        fe.visited = fe.current || ctx.fastTravel.unlocked(f);
    }

    JournalContext jctx{};
    jctx.currentFloor = ctx.currentFloor;
    jctx.currentFloorTitle = floor_title_for_no(ctx.currentFloor);
    jctx.chronicleLines = chronPtrs;
    jctx.chronicleCount = chronN;
    jctx.floors = floorEntries.data();
    jctx.floorCount = floorEntryN;

    if (!journal_ui_draw(ctx.journalRows.data(), ctx.journalRows.size(), &jctx)) {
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
    const ImGuiStyle& elevSt = ImGui::GetStyle();
    const float maxElevW = std::max(300.0f, vp->WorkSize.x - 16.0f);
    const float maxElevH = std::max(260.0f, vp->WorkSize.y - 16.0f);
    const float minRouteColW =
        ImGui::CalcTextSize("[ВЫЗОВ] Эт. 16 · Закрытый корпус").x +
        elevSt.FramePadding.x * 2.0f + elevSt.WindowPadding.x * 2.0f +
        elevSt.ScrollbarSize + 18.0f;
    const float winW = std::min(std::max(820.0f, minRouteColW * 2.15f), maxElevW);
    const float winH = std::min(580.0f, maxElevH);
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
               vp->WorkPos.y + vp->WorkSize.y * 0.5f),
        ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(std::min(320.0f, maxElevW), std::min(260.0f, maxElevH)),
        ImVec2(maxElevW, maxElevH));

    static int s_previewFloor = game::kStartFloorNumber;
    static int s_lastOpenedFloor = -9999;
    if (s_lastOpenedFloor != ctx.currentFloor) {
        s_lastOpenedFloor = ctx.currentFloor;
        s_previewFloor = ctx.currentFloor;
    }

    bool elevOpen = true;
    if (ImGui::Begin("ЭВМ-86 · ЛИФТ И ВЫБОР ЭТАЖА###elev_win", &elevOpen,
                     ImGuiWindowFlags_NoCollapse)) {
        if (shaft < 0) {
            ImGui::TextColored(crt::kDanger, "[ВНЕ КАБИНЫ ЛИФТА]");
            ImGui::TextWrapped(
                "Встаньте внутрь кабины лифта — на каждом этаже работают "
                "четыре шахты вертикальной связи.");
        } else {
            if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
            ImGui::TextColored(crt::kPhosphor, "ЛИФТ %d  |  ЭТАЖ %d: %s",
                               shaft, ctx.currentFloor,
                               floor_title_for_no(ctx.currentFloor));
            if (gpu::imgui_font_heading()) ImGui::PopFont();

            const int cabin = game::fast_hub_at(ecx, ecy);
            if (cabin < 0)
                ImGui::TextColored(
                    crt::kAmber,
                    "[ПРОЁМ ЗАНЯТ] войдите в кабину — двери не закроются");
            if (cabin >= 0) ctx.fastTravel.unlock(ctx.currentFloor);
            ImGui::Separator();

            std::array<int, game::kFloorClaimCount> sortedFloors{};
            std::size_t listedCount = 0u;
            for (std::size_t i = 0; i < game::kFloorClaimCount; ++i) {
                const int fno = game::kFloorClaims[i].number;
                if (ctx.registry.module_at(fno) != game::kInvalidModule)
                    sortedFloors[listedCount++] = fno;
            }
            std::sort(sortedFloors.begin(),
                      sortedFloors.begin() + static_cast<std::ptrdiff_t>(listedCount),
                      std::greater<int>());

            const int dstDown =
                game::next_labelled_floor(ctx.registry, ctx.currentFloor, -1);
            const int dstUp =
                game::next_labelled_floor(ctx.registry, ctx.currentFloor, +1);

            const auto ride = [&](int floor) {
                if (cabin < 0 || floor == ctx.currentFloor) return;
                if (floor != dstDown && floor != dstUp &&
                    game::fast_travel_gate(ctx.fastTravel, ctx.registry, ctx.currentFloor,
                                           floor, ecx, ecy, nullptr) !=
                        game::FastTravelGate::Ok)
                    return;
                if (!ctx.startLiftRide || !ctx.startLiftRide(ctx.cbUser, floor, cabin)) return;
                ctx.shell.close_window();
                if (ctx.shell.playing() && !ctx.showConsole) sync_mouse_capture(ctx, true);
            };

            bool keyNavMoved = false;
            if (!ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
                listedCount > 0u) {
                std::size_t curIdx = 0u;
                bool foundIdx = false;
                for (std::size_t i = 0; i < listedCount; ++i) {
                    if (sortedFloors[i] == s_previewFloor) {
                        curIdx = i;
                        foundIdx = true;
                        break;
                    }
                }
                if (!foundIdx) s_previewFloor = sortedFloors[0];
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) ||
                    ImGui::IsKeyPressed(ImGuiKey_W, true) ||
                    ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, true)) {
                    curIdx = (curIdx == 0u) ? (listedCount - 1u) : (curIdx - 1u);
                    s_previewFloor = sortedFloors[curIdx];
                    keyNavMoved = true;
                } else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) ||
                           ImGui::IsKeyPressed(ImGuiKey_S, true) ||
                           ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, true)) {
                    curIdx = (curIdx + 1u) % listedCount;
                    s_previewFloor = sortedFloors[curIdx];
                    keyNavMoved = true;
                } else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                           ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                           ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) {
                    ride(s_previewFloor);
                }
            }

            if (ImGui::BeginChild("##elev_routes", ImVec2(0.0f, 0.0f), true)) {
                char downLabel[192];
                if (dstDown != ctx.currentFloor)
                    std::snprintf(downLabel, sizeof downLabel,
                                  "▼ ВНИЗ · этаж %d (%s)##dn", dstDown,
                                  floor_title_for_no(dstDown));
                else
                    std::snprintf(downLabel, sizeof downLabel,
                                  "▼ ВНИЗ (конечная)##dn");
                downLabel[utf8_fit(downLabel)] = '\0';
                char upLabel[192];
                if (dstUp != ctx.currentFloor)
                    std::snprintf(upLabel, sizeof upLabel,
                                  "▲ ВВЕРХ · этаж %d (%s)##up", dstUp,
                                  floor_title_for_no(dstUp));
                else
                    std::snprintf(upLabel, sizeof upLabel,
                                  "▲ ВВЕРХ (конечная)##up");
                upLabel[utf8_fit(upLabel)] = '\0';

                ImGui::BeginDisabled(cabin < 0 || dstDown == ctx.currentFloor);
                if (ImGui::Button(downLabel, ImVec2(-FLT_MIN, 0))) ride(dstDown);
                if (dstDown != ctx.currentFloor && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    s_previewFloor = dstDown;
                ImGui::EndDisabled();

                ImGui::BeginDisabled(cabin < 0 || dstUp == ctx.currentFloor);
                if (ImGui::Button(upLabel, ImVec2(-FLT_MIN, 0))) ride(dstUp);
                if (dstUp != ctx.currentFloor && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    s_previewFloor = dstUp;
                ImGui::EndDisabled();

                ImGui::Separator();
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(crt::kAmber, "ЭТАЖИ СТОЯКА (W/S — выбор, Enter — ехать)");
                ImGui::PopTextWrapPos();

                for (std::size_t i = 0; i < listedCount; ++i) {
                    const int f = sortedFloors[i];
                    const bool isHere = (f == ctx.currentFloor);
                    const bool isAdj = (f == dstDown || f == dstUp);
                    const bool unlocked = isHere || ctx.fastTravel.unlocked(f);
                    const bool isSelected = (f == s_previewFloor);
                    const char* badge = isHere     ? "[ЗДЕСЬ]"
                                      : unlocked   ? "[ВЫЗОВ]"
                                      : isAdj      ? "[СОСЕД]"
                                                   : "[ЗАКРЫТ]";
                    char row[224];
                    std::snprintf(row, sizeof row, "%s%s%s Эт. %d · %s##ft%d",
                                  isSelected ? "> " : "  ",
                                  f == game::kStartFloorNumber ? "[СТАРТ] " : "",
                                  badge,
                                  f, floor_title_for_no(f), f);
                    row[utf8_fit(row)] = '\0';
                    const bool canJump = !isHere && (unlocked || isAdj) && cabin >= 0;
                    ImGui::PushStyleColor(
                        ImGuiCol_Text,
                        isHere     ? crt::kAmber
                        : unlocked ? crt::kPhosphor
                        : isAdj    ? crt::kAmber
                                   : crt::kMuted);
                    if (isSelected)
                        ImGui::PushStyleColor(ImGuiCol_Button, crt::kFrameActive);
                    ImGui::BeginDisabled(!canJump);
                    if (ImGui::Button(row, ImVec2(-FLT_MIN, 0))) ride(f);
                    if (isSelected && keyNavMoved)
                        ImGui::SetScrollHereY(0.5f);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        s_previewFloor = f;
                    ImGui::EndDisabled();
                    if (isSelected) ImGui::PopStyleColor();
                    ImGui::PopStyleColor();
                }
            }
            ImGui::EndChild();
        }
    }
    ImGui::End();
    if (!elevOpen) {
        ctx.shell.close_window();
        if (ctx.shell.playing() && !ctx.showConsole)
            sync_mouse_capture(ctx, true);
    }
}

constexpr float kMenuBtnW = 260.0f;

bool menu_back_pressed(const GameUiDispatchCtx& ctx) {
    return ctx.rebindCapture < 0 && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
           (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
}

void menu_goto(GameUiDispatchCtx& ctx, int page) {
    ctx.shell.menuPage = page;
    ctx.shell.menuConfirm = 0;
    ctx.rebindCapture = -1;
}

void begin_menu_window(const char* id) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(0.0f, 0.0f),
        ImVec2(std::max(kMenuBtnW, ds.x - 16.0f), std::max(kMenuBtnW, ds.y - 16.0f)));
    ImGui::Begin(id, nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground);
}

bool slot_playable(int slot) {
    if (!slot_occupied(slot)) return false;
    SlotMetaInfo sm{};
    return !(slot_read_meta(slot, sm) && sm.valid && sm.runDead);
}

bool slot_button(int slot, const char* tag, ImVec2 size) {
    char meta[96] = {};
    format_slot_meta(slot, meta, sizeof meta);
    char label[160];
    std::snprintf(label, sizeof label, "Слот %d%s##%s_%d", slot, meta, tag, slot);
    return ImGui::Button(label, size);
}

void start_new_run(GameUiDispatchCtx& ctx, int slot) {
    ctx.saveSlot = slot;
    ctx.newRunWanted = true;
    ctx.newRunWipeSlot = true;
    ctx.newRunEnterPlaying = true;
    ctx.shell.menuConfirm = 0;
}

void menu_status_line(const GameUiDispatchCtx& ctx) {
    if (!ctx.saveLine || !ctx.saveLine[0]) return;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kMenuBtnW);
    ImGui::TextColored(crt::kAmber, "%s", ctx.saveLine);
    ImGui::PopTextWrapPos();
}

void menu_settings_page(GameUiDispatchCtx& ctx, ImVec2 btn) {
    if (ctx.drawSettingsPage) ctx.drawSettingsPage(ctx.cbUser);
    if (ImGui::Button("Назад", btn) || menu_back_pressed(ctx))
        menu_goto(ctx, kMenuRoot);
}

void menu_load_page(GameUiDispatchCtx& ctx, ImVec2 btn) {
    int& confirm = ctx.shell.menuConfirm;
    if (confirm > 0) {
        if (ImGui::Button("Отмена", btn) || menu_back_pressed(ctx)) {
            confirm = 0;
            return;
        }
        char label[64];
        std::snprintf(label, sizeof label, "Удалить слот %d", confirm);
        ImGui::PushStyleColor(ImGuiCol_Text, crt::kDanger);
        if (ImGui::Button(label, btn)) {
            std::error_code ec;
            std::filesystem::remove_all(
                fs_path_from_utf8(app_paths().slot_dir(confirm)), ec);
            confirm = 0;
        }
        ImGui::PopStyleColor();
        return;
    }
    const float delW = ImGui::GetFrameHeight();
    for (int s = 1; s <= kMaxSaveSlots; ++s) {
        if (!slot_occupied(s)) continue;
        ImGui::BeginDisabled(!slot_playable(s));
        if (slot_button(s, "load", btn)) {
            ctx.saveSlot = s;
            ctx.loadWanted = true;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        char del[24];
        std::snprintf(del, sizeof del, "×##del_%d", s);
        if (ImGui::Button(del, ImVec2(delW, 0.0f))) confirm = s;
    }
    menu_status_line(ctx);
    if (ImGui::Button("Назад", btn) || menu_back_pressed(ctx))
        menu_goto(ctx, kMenuRoot);
}

void menu_new_run_page(GameUiDispatchCtx& ctx, ImVec2 btn) {
    int& confirm = ctx.shell.menuConfirm;
    if (confirm > 0) {
        if (ImGui::Button("Отмена", btn) || menu_back_pressed(ctx)) {
            confirm = 0;
            return;
        }
        char label[64];
        std::snprintf(label, sizeof label, "Перезаписать слот %d", confirm);
        ImGui::PushStyleColor(ImGuiCol_Text, crt::kDanger);
        if (ImGui::Button(label, btn)) start_new_run(ctx, confirm);
        ImGui::PopStyleColor();
        return;
    }
    int mode = std::clamp(ui_runtime_config().deathMode, 0,
                          static_cast<int>(game::kDeathModeCount) - 1);
    const char* modes[game::kDeathModeCount];
    for (std::uint8_t i = 0; i < game::kDeathModeCount; ++i)
        modes[i] = death_mode_label_ru(static_cast<game::DeathMode>(i));
    ImGui::SetNextItemWidth(btn.x);
    if (ImGui::Combo("После смерти", &mode, modes,
                     static_cast<int>(game::kDeathModeCount))) {
        ui_runtime_config_mut().deathMode = mode;
        (void)ui_cfg_save(app_paths().ui_config_file().c_str(), ui_runtime_config());
    }
    for (int s = 1; s <= kMaxSaveSlots; ++s) {
        if (!slot_button(s, "new", btn)) continue;
        if (slot_occupied(s)) confirm = s;
        else start_new_run(ctx, s);
    }
    if (ImGui::Button("Назад", btn) || menu_back_pressed(ctx))
        menu_goto(ctx, kMenuRoot);
}

void menu_root_page(GameUiDispatchCtx& ctx, ImVec2 btn) {
    int continueSlot = slot_playable(ctx.saveSlot) ? ctx.saveSlot : 0;
    bool anySave = false;
    for (int s = 1; s <= kMaxSaveSlots; ++s) {
        if (!slot_occupied(s)) continue;
        anySave = true;
        if (continueSlot == 0 && slot_playable(s)) continueSlot = s;
    }
    if (continueSlot > 0 && ImGui::Button("Продолжить", btn)) {
        ctx.saveSlot = continueSlot;
        ctx.loadWanted = true;
    }
    if (ImGui::Button("Новая игра", btn)) menu_goto(ctx, kMenuNewRun);
    ImGui::BeginDisabled(!anySave);
    if (ImGui::Button("Загрузить", btn)) menu_goto(ctx, kMenuLoad);
    ImGui::EndDisabled();
    if (ImGui::Button("Настройки", btn)) menu_goto(ctx, kMenuSettings);
    if (ImGui::Button("Выход", btn)) ctx.running = false;
}

void draw_main_menu(GameUiDispatchCtx& ctx) {
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize,
                                                  crt::kBackdropU32);
    const ImVec2 btn(kMenuBtnW, 0.0f);
    begin_menu_window("##mainmenu");
    if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
    const char* title = "ГИГАХРУЩ 2";
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         std::max(0.0f, (kMenuBtnW - ImGui::CalcTextSize(title).x) * 0.5f));
    ImGui::TextUnformatted(title);
    if (gpu::imgui_font_heading()) ImGui::PopFont();
    switch (ctx.shell.menuPage) {
    case kMenuRoot:   menu_root_page(ctx, btn); break;
    case kMenuLoad:   menu_load_page(ctx, btn); break;
    case kMenuNewRun: menu_new_run_page(ctx, btn); break;
    default:          menu_settings_page(ctx, btn); break;
    }
    ImGui::End();
}

void pause_root_page(GameUiDispatchCtx& ctx, ImVec2 btn) {
    int& confirm = ctx.shell.menuConfirm;
    if (confirm != 0) {
        if (ImGui::Button("Отмена", btn) || menu_back_pressed(ctx)) {
            confirm = 0;
            return;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, crt::kAmber);
        if (ImGui::Button("Загрузить без сохранения", btn)) {
            confirm = 0;
            exec_shell_command(ctx, "load");
        }
        ImGui::PopStyleColor();
        return;
    }
    if (ImGui::Button("Продолжить", btn)) exec_shell_command(ctx, "menu");
    if (ImGui::Button("Сохранить", btn)) exec_shell_command(ctx, "save");
    ImGui::BeginDisabled(game::death_mode(ctx.ledger) == game::DeathMode::IronMan ||
                         !slot_occupied(ctx.saveSlot));
    if (ImGui::Button("Загрузить", btn)) confirm = 1;
    ImGui::EndDisabled();
    if (ImGui::Button("Настройки", btn)) menu_goto(ctx, kMenuSettings);
    if (ImGui::Button("В главное меню", btn)) ctx.pauseMenuReturnWanted = true;
    if (ImGui::Button("Выход", btn)) exec_shell_command(ctx, "quit");
    menu_status_line(ctx);
}

void draw_pause_menu(GameUiDispatchCtx& ctx) {
    const ImVec2 btn(kMenuBtnW, 0.0f);
    begin_menu_window("##pausemenu");
    if (ctx.shell.menuPage == kMenuRoot) pause_root_page(ctx, btn);
    else menu_settings_page(ctx, btn);
    ImGui::End();
}

void draw_screens(GameUiDispatchCtx& ctx) {
    if (ctx.shell.screen == AppScreen::Intro) {
        const ImGuiIO& io = ImGui::GetIO();
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        bg->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        if (ctx.introFx.step_draw(bg, io.DisplaySize.x, io.DisplaySize.y, io.DeltaTime))
            ctx.shell.enter_main_menu();
    }

    if (ctx.shell.screen == AppScreen::Menu) draw_main_menu(ctx);
    else if (ctx.shell.screen == AppScreen::Pause) draw_pause_menu(ctx);
    else ctx.shell.menuConfirm = 0;

    if (ctx.shell.screen == AppScreen::RunOver) {
        const bool reloadMode =
            ctx.shell.death.mode == game::DeathMode::Reload &&
            !ctx.shell.death.runDead;
        ctx.shell.death.hasSavedRun = reloadMode && slot_occupied(ctx.saveSlot);
        if (ctx.shell.death.hasSavedRun) {
            SlotMetaInfo sm{};
            if (slot_read_meta(ctx.saveSlot, sm) && sm.valid && sm.runDead)
                ctx.shell.death.hasSavedRun = false;
        }
        const DeathScreenAction da =
            draw_death_screen_ui(ctx.shell, ctx.saveLine);
        if (da == DeathScreenAction::Reincarnate) {
            ctx.reincarnateWanted = true;
        } else if (da == DeathScreenAction::ContinueFromSave) {
            ctx.loadWanted = true;
        } else if (da == DeathScreenAction::NewRun) {
            ctx.newRunWanted = true;
            ctx.newRunWipeSlot = true;
            ctx.newRunEnterPlaying = true;
        } else if (da == DeathScreenAction::MainMenu) {
            ctx.newRunWanted = true;
            ctx.newRunWipeSlot = false;
            ctx.newRunEnterPlaying = false;
        }
    }
}

void draw_fps_line(const GameUiDispatchCtx& ctx) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 workPos = vp ? vp->WorkPos : ImVec2(0.0f, 0.0f);
    ImGui::SetNextWindowPos(ImVec2(workPos.x + 10.0f, workPos.y + 10.0f),
                            ImGuiCond_FirstUseEver);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool open = ImGui::Begin(
        "##fps", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar();
    if (!open) {
        ImGui::End();
        return;
    }
    ImGui::Text("%.1f FPS (%.2f ms) @ %dx%d (%.1f Mpx)",
                ctx.frameDt > 0.0f ? 1.0f / ctx.frameDt : 0.0f,
                ctx.frameDt * 1000.0f, ctx.fbw, ctx.fbh,
                static_cast<float>(ctx.fbw) * static_cast<float>(ctx.fbh) * 1e-6f);
#ifndef NDEBUG
    ImGui::TextColored(crt::kAmber, "%s", ctx.buildKind);
#endif
    ImGui::End();
}

}

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand) {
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
        const char* word = "Загрузка";
        const ImVec2 ts = ImGui::CalcTextSize(word);
        bdl->AddText(ImVec2((io.DisplaySize.x - ts.x) * 0.5f,
                            (io.DisplaySize.y - ts.y) * 0.5f),
                     ImGui::GetColorU32(ImGuiCol_Text), word);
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
        draw_fps_line(ctx);
    }

    if (ctx.showConsole) {
        const bool wasOpen = ctx.showConsole;
            draw_console_ui(&ctx.showConsole, &ctx.consoleFocus, ctx.consoleInput,
                        ctx.consoleInputCap, ctx.console, ctx.consoleCtx,
                        ctx.consoleLog, ctx.consoleHistory, ctx.consoleHistPos);
        if (wasOpen && !ctx.showConsole && ctx.shell.playing() &&
            ctx.shell.window == UiWindow::None)
            sync_mouse_capture(ctx, true);
    }

    draw_inventory_modal(ctx);

    draw_craft_modal(ctx);
    draw_journal_modal(ctx);
    draw_elevator_modal(ctx);
    draw_screens(ctx);
}

}
