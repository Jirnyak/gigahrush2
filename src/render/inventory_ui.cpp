#include "render/inventory_ui.h"

#include <algorithm>
#include <iterator>
#include <limits>

#include <imgui.h>

#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/serve.h"
#include "render/crt_style.h"
#include "render/page_ui.h"

namespace giga {

namespace {

bool filled(const game::ItemSlot& s) { return game::item_valid(s.item) && s.count > 0u; }

bool own(const BagSide& side) { return side.ref.kind == game::ObjectKind::None; }

GridCell bag_cell(const void* array, int i) {
    const BagSide& side = *static_cast<const BagSide*>(array);
    const game::ItemSlot& s = side.inv->slots[i];
    if (!filled(s)) return {};
    const bool worn =
        side.worn != nullptr && game::equip_holds(*side.worn, static_cast<std::size_t>(i));
    return {game::item_name(s.item), s.count, worn ? GridTone::Mark : GridTone::Plain};
}

constexpr const char* kOrders[] = {"по весу", "по цене", "по роду"};

std::int64_t bag_weight(const void* array, int order, int i) {
    const game::ItemSlot& s = static_cast<const BagSide*>(array)->inv->slots[i];
    if (!filled(s)) return std::numeric_limits<std::int64_t>::min();
    const game::ItemDef& d = game::item_def(s.item);
    if (order == 0) return static_cast<std::int64_t>(d.massG) * s.count;
    if (order == 1) return static_cast<std::int64_t>(d.value) * s.count;
    return -static_cast<std::int64_t>(d.category);
}

// Ячейка источника едет в slot со сдвигом на единицу, amount 0 — вся стопка
game::Deed carry(const BagSide& from, int cell, const game::ObjectRef& to, std::uint32_t amount) {
    game::Deed d;
    d.object = own(from) ? to : from.ref;
    d.verb = own(from) ? game::kVerbGive : game::kVerbTake;
    d.amount = amount;
    d.slot = static_cast<std::uint8_t>(cell + 1);
    return d;
}

void dropped(const GridHit& hit, const BagSide& from, const BagSide& onto,
             std::vector<game::Deed>& out) {
    const bool same = &from == &onto;
    if (same && (!own(onto) || hit.cell == hit.to)) return;
    out.push_back(carry(from, hit.cell,
                        same ? game::bag_ref(static_cast<std::uint32_t>(hit.to)) : onto.ref, 0u));
}

void wear_act(const BagSide& bag, int cell, game::EquipSlot slot, const char* on, const char* off,
              ImGuiKey key, std::vector<PageAct>& acts) {
    const bool worn = bag.worn != nullptr && game::equip_cell(*bag.worn, slot) == cell;
    game::Deed d;
    if (!worn) d.object = game::bag_ref(static_cast<std::uint32_t>(cell));
    d.verb = game::kVerbWear;
    d.slot = static_cast<std::uint8_t>(slot);
    acts.push_back({worn ? off : on, key, d});
}

void own_acts(const BagSide& bag, int cell, std::vector<PageAct>& acts) {
    const game::ItemId item = bag.inv->slots[cell].item;
    const game::FormRole role = game::item_def(item).equipRole;
    if (role == game::FormRole::Grasp) {
        wear_act(bag, cell, game::hand_slot(false), "В левую", "Из левой", ImGuiKey_E, acts);
        wear_act(bag, cell, game::hand_slot(true), "В правую", "Из правой", ImGuiKey_Q, acts);
    } else if (role != game::kNoEquipRole) {
        wear_act(bag, cell, game::role_slot(role), "Надеть", "Снять", ImGuiKey_E, acts);
    }
    if (const game::VerbId verb = game::serve_item_verb(item); verb < game::kVerbCount) {
        game::Deed d;
        d.object = game::bag_ref(static_cast<std::uint32_t>(cell));
        d.verb = verb;
        acts.push_back({"Применить", ImGuiKey_U, d});
    }
}

void draw_item(const game::ItemSlot& s) {
    const game::ItemDef& d = game::item_def(s.item);
    ImGui::TextColored(crt::kPhosphor, "%s", game::item_name(s.item));
    ImGui::TextColored(crt::kPhosphorDim, "%.2f кг · %d ₽ · %u шт.",
                       static_cast<double>(d.massG) / 1000.0, d.value,
                       static_cast<unsigned>(s.count));
    if (const std::uint16_t cap = game::item_charge_max(s.item); cap > 0u)
        ImGui::TextColored(crt::kPhosphorDim, "Заряд: %u/%u",
                           static_cast<unsigned>(game::charge_of(s)), static_cast<unsigned>(cap));
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(game::item_desc(s.item));
    ImGui::PopTextWrapPos();
}

void draw_side(const BagSide& side, float cellPx, bool focused, GridState& st, GridHit& hit) {
    const double mass = static_cast<double>(game::inventory_mass_g(*side.inv)) / 1000.0;
    ImGui::BeginGroup();
    if (side.capacityG > 0u)
        ImGui::TextColored(crt::kPhosphor, "%s  %.1f / %.1f кг", side.title, mass,
                           static_cast<double>(side.capacityG) / 1000.0);
    else
        ImGui::TextColored(crt::kPhosphor, "%s  %.1f кг", side.title, mass);
    hit = grid_draw({game::kInvSlots, game::kInvCols, &side, bag_cell, kOrders,
                     static_cast<int>(std::size(kOrders)), bag_weight},
                    cellPx, focused, st);
    ImGui::EndGroup();
}

}

void inventory_ui_draw(InvUiState& st, const BagSide* sides, int count,
                       std::vector<game::Deed>& out) {
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) ++st.focus;
    st.focus %= count;

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float cellPx = std::clamp((vp->WorkSize.x - 64.0f) /
                                        static_cast<float>(count * game::kInvCols), 32.0f, 72.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::Begin("##bag", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNavInputs);
    int clicked = st.focus;
    for (int i = 0; i < count; ++i) {
        if (i > 0) ImGui::SameLine();
        GridHit hit;
        draw_side(sides[i], cellPx, i == st.focus, st.grid[i], hit);
        for (int k = 0; k < count; ++k)
            if (hit.from == &st.grid[k]) dropped(hit, sides[k], sides[i], out);
        if (hit.clicked) clicked = i;
    }
    st.focus = clicked;

    ImGui::Separator();
    const BagSide& side = sides[st.focus];
    const int cell = st.grid[st.focus].sel;
    const std::uint32_t lot = io.KeyShift ? 0u : 1u;
    std::vector<PageAct> acts;
    if (filled(side.inv->slots[cell])) {
        draw_item(side.inv->slots[cell]);
        if (own(side)) {
            own_acts(side, cell, acts);
            acts.push_back({"Выбросить", ImGuiKey_G, carry(side, cell, {}, lot)});
        }
        for (int i = 0; i < count; ++i)
            if (i != st.focus)
                acts.push_back({own(side) ? "Отдать" : "Взять", ImGuiKey_Enter,
                                carry(side, cell, sides[i].ref, lot)});
    }
    for (int i = 0; i < count; ++i)
        if (!own(sides[i])) {
            game::Deed all;
            all.object = sides[i].ref;
            all.verb = game::kVerbTake;
            acts.push_back({"Взять всё", ImGuiKey_T, all});
        }
    page_acts(acts.data(), acts.size(), out);
    ImGui::TextColored(crt::kPhosphorDim, "Стрелки или мышь · Tab — сторона · Shift — вся стопка");
    ImGui::End();
}

}
