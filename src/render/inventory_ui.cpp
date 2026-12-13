#include "render/inventory_ui.h"
#include "render/crt_style.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <imgui.h>

#include "core/rng.h"
#include "game/craft.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/equip.h"
#include "game/ranged_table.h"
#include "game/serve.h"
#include "game/weapon_table.h"

namespace giga {

namespace {

using game::EquipSlot;
using game::ItemId;
using game::ItemSlot;
using game::kInvalidItem;
using game::kInvCols;
using game::kInvSlots;

void draw_item_glyph(ImDrawList* dl, ImVec2 a, ImVec2 b, ItemId id,
                     std::uint8_t category, ImU32 col) {
    const float w = b.x - a.x, h = b.y - a.y;
    auto px = [&](float fx, float fy) { return ImVec2(a.x + fx * w, a.y + fy * h); };
    const std::uint32_t hsh = hash_u32(static_cast<std::uint32_t>(item_row(id)) * 2654435761u);
    const float t = 1.0f + w * 0.02f;  // толщина штриха растёт с клеткой

    switch (static_cast<game::ItemCategory>(category)) {
        case game::ItemCategory::Weapon:
            // Диагональ со «стволом» и гардой.
            dl->AddLine(px(0.2f, 0.8f), px(0.8f, 0.2f), col, t * 2.0f);
            dl->AddLine(px(0.35f, 0.5f), px(0.5f, 0.65f), col, t);
            break;
        case game::ItemCategory::Food:
            dl->AddCircle(px(0.5f, 0.5f), w * 0.24f, col, 8, t);
            dl->AddLine(px(0.5f, 0.26f), px(0.62f, 0.14f), col, t);
            break;
        case game::ItemCategory::Drink:
            dl->AddRect(px(0.38f, 0.3f), px(0.62f, 0.85f), col, 0.0f, 0, t);
            dl->AddRect(px(0.44f, 0.15f), px(0.56f, 0.3f), col, 0.0f, 0, t);
            break;
        case game::ItemCategory::Medicine:
            dl->AddLine(px(0.5f, 0.25f), px(0.5f, 0.75f), col, t * 2.0f);
            dl->AddLine(px(0.25f, 0.5f), px(0.75f, 0.5f), col, t * 2.0f);
            break;
        case game::ItemCategory::Ammo:
            for (int i = 0; i < 3; ++i) {
                const float fi = static_cast<float>(i);
                dl->AddRectFilled(px(0.3f + 0.15f * fi, 0.35f),
                                  px(0.38f + 0.15f * fi, 0.75f), col);
            }
            break;
        case game::ItemCategory::Tool:
            dl->AddLine(px(0.3f, 0.7f), px(0.7f, 0.3f), col, t * 2.0f);
            dl->AddCircle(px(0.72f, 0.28f), w * 0.12f, col, 6, t);
            break;
        case game::ItemCategory::Key:
            dl->AddCircle(px(0.38f, 0.38f), w * 0.13f, col, 8, t);
            dl->AddLine(px(0.47f, 0.47f), px(0.72f, 0.72f), col, t);
            dl->AddLine(px(0.64f, 0.64f), px(0.72f, 0.56f), col, t);
            break;
        case game::ItemCategory::Note:
            dl->AddRect(px(0.3f, 0.2f), px(0.7f, 0.8f), col, 0.0f, 0, t);
            for (int i = 0; i < 3; ++i) {
                const float fi = static_cast<float>(i);
                dl->AddLine(px(0.36f, 0.35f + 0.14f * fi),
                            px(0.64f, 0.35f + 0.14f * fi), col, t * 0.7f);
            }
            break;
        default: {  // Misc — коробка с hash-акцентом, чтобы хлам различался
            dl->AddRect(px(0.28f, 0.32f), px(0.72f, 0.76f), col, 0.0f, 0, t);
            const float ax = 0.34f + 0.06f * static_cast<float>(hsh % 5u);
            dl->AddLine(px(ax, 0.32f), px(ax, 0.76f), col, t * 0.7f);
            break;
        }
    }
    // Два детерминированных акцента — «серийные риски» на корпусе.
    const float m1 = 0.2f + 0.6f * static_cast<float>((hsh >> 8) & 0xFF) / 255.0f;
    dl->AddLine(px(m1, 0.88f), px(m1 + 0.08f, 0.88f), col, t * 0.7f);
}

void card_combat_line(ItemId id, char* out, std::size_t cap) {
    if (!out || cap == 0) return;
    if (!game::item_valid(id)) {
        out[0] = '\0';
        return;
    }
    if (const game::MeleeDef* m = game::melee_for_item(id)) {
        std::snprintf(out, cap, "урон %u | замах %u мс | достаёт %.1f м",
                      m->dmg, m->cooldownMs,
                      static_cast<double>(m->reachMm) / 1000.0);
        return;
    }
    if (const game::RangedDef* r = game::ranged_for_item(id)) {
        std::snprintf(out, cap, "урон %u x%u | темп %u мс | магазин %u",
                      r->dmg, r->pellets, r->cooldownMs, r->magazine);
        return;
    }
    const game::ItemDef& d = game::item_def(id);
    int rsum = 0;
    for (std::size_t c = 0; c < game::kItemResistChannels; ++c)
        rsum += d.resist[c];
    if (rsum > 0) {
        const int head = std::snprintf(out, cap, "резисты");
        if (head <= 0) {
            out[0] = '\0';
            return;
        }
        std::size_t pos = static_cast<std::size_t>(head);
        for (std::size_t c = 0; c < game::kItemResistChannels && pos + 1 < cap; ++c) {
            const int w = std::snprintf(out + pos, cap - pos,
                                        c == 0 ? " %d" : "/%d", d.resist[c]);
            if (w <= 0) break;
            const std::size_t step = static_cast<std::size_t>(w);
            if (step >= cap - pos) break;
            pos += step;
        }
        return;
    }
    out[0] = '\0';
}

} // namespace

namespace {

void draw_cells(ImDrawList* dl, ImVec2 g0, float cell, const ItemSlot* slots,
                int count, int* sel, bool focused, bool* clickedFocus,
                const game::Equipped* eq, const char* idPrefix,
                const std::uint16_t* qty = nullptr, int* rmbCell = nullptr) {
    for (int i = 0; i < count; ++i) {
        const int col = i % kInvCols, row = i / kInvCols;
        const ImVec2 a(g0.x + col * cell, g0.y + row * cell);
        const ImVec2 b(a.x + cell - 3.0f, a.y + cell - 3.0f);
        const ItemSlot& s = slots[i];
        const bool filled =
            s.item != kInvalidItem && s.count > 0 && game::item_valid(s.item);
        const bool selected = focused && (i == *sel);

        dl->AddRectFilled(a, b, crt::kCellBgU32);
        // VHS-сканлайны клетки, как в референсе.
        for (float y = a.y + 3.0f; y < b.y; y += 4.0f)
            dl->AddRectFilled(ImVec2(a.x, y), ImVec2(b.x, y + 1.0f), crt::kScanlineU32);
        dl->AddRect(a, b, selected ? crt::kPhosphorU32 : crt::kCellEdgeU32, 0.0f, 0,
                    selected ? 2.0f : 1.0f);
        const std::uint16_t onScales = qty != nullptr ? qty[i] : 0;
        if (onScales > 0)
            dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1),
                        crt::kAmberU32, 0.0f, 0, 2.0f);

        ImGui::SetCursorScreenPos(a);
        char bid[24];
        std::snprintf(bid, sizeof bid, "##%s%d", idPrefix, i);
        const float btnSide = std::max(1.0f, cell - 3.0f);
        if (ImGui::InvisibleButton(bid, ImVec2(btnSide, btnSide))) {
            *sel = i;
            *clickedFocus = true;
        }
        if (rmbCell && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            *sel = i;
            *clickedFocus = true;
            *rmbCell = i;
        }

        if (!filled) continue;
        const game::ItemDef& d = game::item_def(s.item);
        draw_item_glyph(dl, ImVec2(a.x + 4, a.y + 4), ImVec2(b.x - 4, b.y - 8),
                        s.item, d.category, selected ? crt::kPhosphorU32 : crt::kPhosphorDimU32);
        if (s.count > 1 || onScales > 0) {
            char cnt[16];
            if (onScales > 0)
                std::snprintf(cnt, sizeof cnt, "%u/%u", onScales, s.count);
            else
                std::snprintf(cnt, sizeof cnt, "x%u", s.count);
            const ImVec2 sz = ImGui::CalcTextSize(cnt);
            const float tx = std::max(a.x + 2.0f, b.x - sz.x - 2.0f);
            const float ty = b.y - sz.y - 3.0f;
            dl->AddText(ImVec2(tx, ty), onScales > 0 ? crt::kAmberU32 : crt::kPhosphorU32, cnt);
        }
        if (const std::uint8_t w = game::wear255(s.item, s.charge);
            game::item_durability(s.item) > 0 && w < 255) {
            const float fx = static_cast<float>(w) / 255.0f;
            const ImU32 wc = w < 64 ? crt::kDangerU32 : crt::kPhosphorDimU32;
            dl->AddRectFilled(ImVec2(a.x + 2, b.y - 4.0f),
                              ImVec2(a.x + 2 + (cell - 8.0f) * fx, b.y - 2.0f), wc);
        }
        // Метка РЕШЕНИЯ ([equip.h]): скобки-уголки на экипированной клетке.
        const bool decided = eq && game::equip_holds(*eq, i);
        if (decided) {
            dl->AddLine(ImVec2(a.x + 1, a.y + 7), ImVec2(a.x + 1, a.y + 1), crt::kPhosphorU32, 2.0f);
            dl->AddLine(ImVec2(a.x + 1, a.y + 1), ImVec2(a.x + 7, a.y + 1), crt::kPhosphorU32, 2.0f);
            dl->AddLine(ImVec2(b.x - 7, b.y - 1), ImVec2(b.x - 1, b.y - 1), crt::kPhosphorU32, 2.0f);
            dl->AddLine(ImVec2(b.x - 1, b.y - 1), ImVec2(b.x - 1, b.y - 7), crt::kPhosphorU32, 2.0f);
        }
    }
}

// Крестовина по сетке `count` клеток шириной kInvCols. Край — край: у сетки
// нет топологии мира, торусом не заворачиваем.
void move_cursor(int* sel, int count) {
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && *sel % kInvCols > 0) --*sel;
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) &&
        *sel % kInvCols < kInvCols - 1 && *sel + 1 < count)
        ++*sel;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && *sel >= kInvCols)
        *sel -= kInvCols;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && *sel + kInvCols < count)
        *sel += kInvCols;
}

} // namespace

InvUiRequest inventory_ui_draw(InvUiState& st, const InvUiPolicy& policy,
                               const game::Inventory& inv,
                               const game::Equipped* eq,
                               std::uint32_t carriedG,
                               std::uint32_t capacityG,
                               const InvUiSide* other) {
    InvUiRequest req;

    const bool twoSided = other && other->slots && other->count > 0;
    const int otherCount = twoSided ? std::min(other->count, kInvSlots) : 0;
    if (!twoSided) st.focusOther = false;
    if (twoSided && ImGui::IsKeyPressed(ImGuiKey_Tab, false))
        st.focusOther = !st.focusOther;
    st.sel = std::clamp(st.sel, 0, kInvSlots - 1);
    if (twoSided) st.selOther = std::clamp(st.selOther, 0, otherCount - 1);
    if (st.focusOther) {
        move_cursor(&st.selOther, otherCount);
        st.selOther = std::clamp(st.selOther, 0, otherCount - 1);
    } else {
        move_cursor(&st.sel, kInvSlots);
        st.sel = std::clamp(st.sel, 0, kInvSlots - 1);
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float pad = 14.0f;
    const float availW = std::max(540.0f, vp->WorkSize.x - 16.0f);
    float cell = 44.0f;
    float cardW = 396.0f;
    const float grids = static_cast<float>((twoSided ? 2 : 1) * kInvCols);
    const float fixedPad = pad * (twoSided ? 4.0f : 3.0f);
    if (grids * cell + cardW + fixedPad > availW) {
        cardW = std::max(260.0f, availW - grids * cell - fixedPad);
        if (grids * cell + cardW + fixedPad > availW)
            cell = std::max(28.0f, (availW - cardW - fixedPad) / grids);
    }
    const float gridW = cell * kInvCols;
    const float otherW = twoSided ? gridW + pad : 0.0f;
    const float winW = otherW + gridW + cardW + pad * 3;
    const float minWinH = cell * kInvCols + (twoSided ? 134.0f : 116.0f);
    const char* title =
        (policy.title && policy.title[0]) ? policy.title : "ИНВЕНТАРЬ";
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
               vp->WorkPos.y + vp->WorkSize.y * 0.5f),
        ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(winW, minWinH),
        ImVec2(winW, std::max(minWinH, vp->WorkSize.y - 16.0f)));
    ImGui::Begin(title, nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoTitleBar);

    ImGui::TextColored(crt::kPhosphor, "%s", title);
    const float titleEndX =
        ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 12.0f;
    // Вес-бар с бюджетом тела (идея из окна форка, наши пороги тревоги):
    // перегруз — красный, подступ к нему — янтарь, иначе тихий фосфор.
    if (capacityG > 0) {
        const float frac =
            static_cast<float>(carriedG) / static_cast<float>(capacityG);
        const float barX = std::max(titleEndX, winW * 0.5f - 100.0f);
        const float barW = std::min(200.0f, std::max(90.0f, winW - barX - pad));
        ImGui::SameLine(barX);
        char wbuf[48];
        std::snprintf(wbuf, sizeof wbuf, "%.1f / %.1f кг",
                      static_cast<double>(carriedG) / 1000.0,
                      static_cast<double>(capacityG) / 1000.0);
        ImGui::PushStyleColor(
            ImGuiCol_PlotHistogram,
            frac > 1.0f   ? crt::kDanger
            : frac > 0.8f ? crt::kAmber
                          : crt::kPhosphorDim);
        ImGui::ProgressBar(frac > 1.0f ? 1.0f : frac, ImVec2(barW, 14.0f),
                           wbuf);
        ImGui::PopStyleColor();
    } else {
        ImGui::SameLine(std::max(titleEndX, winW - 180.0f));
        ImGui::TextColored(crt::kPhosphorDim, "%.1f кг", static_cast<double>(carriedG) / 1000.0);
    }
    ImGui::Separator();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 top = ImGui::GetCursorScreenPos();
    bool clickOther = false, clickOwn = false;
    if (twoSided) {
        dl->AddText(ImVec2(top.x, top.y), st.focusOther ? crt::kPhosphorU32 : crt::kPhosphorDimU32,
                    other->title ? other->title : "");
        draw_cells(dl, ImVec2(top.x, top.y + 18.0f), cell, other->slots,
                   otherCount, &st.selOther, st.focusOther, &clickOther,
                   nullptr, "oc", policy.otherQty);
    }
    const ImVec2 g0(top.x + otherW, top.y + (twoSided ? 18.0f : 0.0f));
    if (twoSided)
        dl->AddText(ImVec2(g0.x, top.y), st.focusOther ? crt::kPhosphorDimU32 : crt::kPhosphorU32,
                    "СВОЁ");
    // ПКМ-клик по своей клетке = решение ПКМ-руки (зеркало рук, ниже).
    int rmbCell = -1;
    draw_cells(dl, g0, cell, inv.slots, kInvSlots, &st.sel, !st.focusOther,
               &clickOwn, eq, "cell", policy.ownQty,
               policy.allowEquip ? &rmbCell : nullptr);
    if (clickOther) st.focusOther = true;
    if (clickOwn) st.focusOther = false;
    st.sel = std::clamp(st.sel, 0, kInvSlots - 1);
    if (twoSided) st.selOther = std::clamp(st.selOther, 0, otherCount - 1);
    if (rmbCell >= 0) {
        const ItemSlot& rs = inv.slots[rmbCell];
        if (rs.item != kInvalidItem && rs.count > 0 &&
            game::item_valid(rs.item) &&
            game::item_def(rs.item).equipRole == game::FormRole::Arm) {
            const bool inR =
                eq && game::equip_cell(*eq, game::hand_slot(true)) == rmbCell;
            req = {inR ? InvUiRequest::Kind::Unequip
                       : InvUiRequest::Kind::Equip,
                   static_cast<std::uint8_t>(rmbCell), game::hand_slot(true)};
        }
    }

    if (twoSided) {
        const std::uint8_t at8 =
            static_cast<std::uint8_t>(st.focusOther ? st.selOther : st.sel);
        const std::int32_t lot = ImGui::GetIO().KeyShift ? kWholeStack : 1;
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, true) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, true)) {
            const InvUiRequest::Kind k = policy.deal      ? InvUiRequest::Kind::Offer
                                         : st.focusOther ? InvUiRequest::Kind::Take
                                                         : InvUiRequest::Kind::Give;
            req = {k, at8, EquipSlot::None, st.focusOther, lot};
        }
        if (policy.deal && ImGui::IsKeyPressed(ImGuiKey_Backspace, true))
            req = {InvUiRequest::Kind::Offer, at8, EquipSlot::None, st.focusOther, -lot};
        if (ImGui::IsKeyPressed(ImGuiKey_T, false))
            req = {policy.deal ? InvUiRequest::Kind::Commit
                               : InvUiRequest::Kind::TakeAll,
                   0, EquipSlot::None};
    }

    const float cardInnerW = cardW - pad;
    ImGui::SetCursorScreenPos(ImVec2(g0.x + gridW + pad, top.y));
    ImGui::BeginGroup();
    const ItemSlot& sel = st.focusOther ? other->slots[st.selOther]
                                        : inv.slots[st.sel];
    if (sel.item != kInvalidItem && sel.count > 0 && game::item_valid(sel.item)) {
        const game::ItemDef& d = game::item_def(sel.item);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + cardInnerW);
        ImGui::TextColored(crt::kPhosphor, "%s", game::item_name(sel.item));
        if (game::item_inst(sel.item) != 0) {
            const game::ItemInstance* in =
                policy.instances != nullptr
                    ? game::item_instance_of(*policy.instances, sel.item)
                    : nullptr;
            if (in != nullptr && in->bound.kind == game::ObjectKind::Room)
                ImGui::TextColored(crt::kAmber, "№ %u · этаж %d",
                                   static_cast<std::uint32_t>(game::item_inst(sel.item)),
                                   static_cast<int>(in->bound.floor));
            else
                ImGui::TextColored(crt::kAmber, "№ %u",
                                   static_cast<std::uint32_t>(game::item_inst(sel.item)));
        }
        ImGui::TextColored(crt::kPhosphorDim, "%u г | %d руб.%s", d.massG, d.value,
                           d.stackMax > 1 ? " | стек" : "");
        char combat[96];
        card_combat_line(sel.item, combat, sizeof combat);
        if (combat[0]) ImGui::TextUnformatted(combat);
        if (game::item_durability(sel.item) > 0)
            ImGui::TextColored(game::wear255(sel.item, sel.charge) < 64 ? crt::kDanger : crt::kPhosphorDim,
                               "состояние %u/%u", game::charge_of(sel),
                               game::item_charge_max(sel.item));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        const char* desc = game::item_desc(sel.item);
        const bool isNote =
            d.category == static_cast<std::uint8_t>(game::ItemCategory::Note);
        const bool isDoc = isNote || game::item_is_document(sel.item);
        if (isDoc) {
            ImGui::TextColored(crt::kAmber, "%s",
                               isNote ? "[АРХИВ // ЗАПИСКА]"
                                      : "[АРХИВ // ПРОТОКОЛ]");
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, isDoc ? crt::kWindowBorder : crt::kChildBorder);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
        if (isDoc) {
            ImGui::PushStyleColor(ImGuiCol_Border, crt::kAmber);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, crt::kDocBg);
        }
        ImGui::BeginChild("##itemdoc",
                          ImVec2(cardInnerW, isDoc ? 168.0f : 178.0f), true);
        // 0.0f оборачивает ровно по внутреннему краю окна-ребёнка (с учётом
        // отступов и полосы прокрутки, не сдвигаясь на WindowPadding.x).
        ImGui::PushTextWrapPos(0.0f);
        if (desc && desc[0]) {
            const char* nl = isDoc ? std::strchr(desc, '\n') : nullptr;
            if (nl) {
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphor);
                ImGui::TextUnformatted(desc, nl);
                ImGui::PopStyleColor();
                ImGui::Separator();
                const char* body = nl + 1;
                while (*body == '\n' || *body == '\r') ++body;
                if (*body) ImGui::TextUnformatted(body);
            } else {
                if (isDoc) ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphor);
                ImGui::TextUnformatted(desc);
                if (isDoc) ImGui::PopStyleColor();
            }
        }
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        if (isDoc) ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);
        ImGui::Spacing();

        const float rowLeftX = ImGui::GetCursorScreenPos().x;
        const float rowRightX = rowLeftX + cardInnerW;
        bool rowHasBtn = false;
        auto place_btn = [&](const char* label) -> bool {
            const float btnW = ImGui::CalcTextSize(label, nullptr, true).x +
                               ImGui::GetStyle().FramePadding.x * 2.0f;
            if (rowHasBtn) {
                const float nextX =
                    ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
                if (nextX + btnW <= rowRightX) ImGui::SameLine();
            }
            rowHasBtn = true;
            return ImGui::Button(label);
        };

        const std::uint8_t at8 =
            static_cast<std::uint8_t>(st.focusOther ? st.selOther : st.sel);
        const bool stack = sel.count > 1;
        if (policy.deal) {
            const std::uint16_t* q = st.focusOther ? policy.otherQty : policy.ownQty;
            const std::uint16_t* c = st.focusOther ? policy.otherCap : policy.ownCap;
            const std::uint16_t onScales = q != nullptr ? q[at8] : 0;
            const std::uint16_t cap = c != nullptr ? c[at8] : sel.count;
            ImGui::TextColored(onScales > 0 ? crt::kAmber : crt::kPhosphorDim, "на весах %u из %u",
                               onScales, cap);
            if (cap < sel.count) ImGui::TextColored(crt::kPhosphorDim, "надетое в сделку не идёт");
            auto offer = [&](std::int32_t n) {
                req = {InvUiRequest::Kind::Offer, at8, EquipSlot::None, st.focusOther, n};
            };
            if (onScales < cap) {
                if (place_btn(stack ? "+1 [Enter]" : "В сделку [Enter]")) offer(1);
                if (stack && place_btn("Весь стек [Shift+Enter]")) offer(kWholeStack);
            }
            if (onScales > 0) {
                if (place_btn(stack ? "-1 [Backspace]" : "Снять [Backspace]")) offer(-1);
                if (onScales > 1 && place_btn("Снять всё [Shift+Backspace]"))
                    offer(-kWholeStack);
            }
        } else if (st.focusOther) {
            if (place_btn(stack ? "Взять 1 [Enter]" : "Взять [Enter]"))
                req = {InvUiRequest::Kind::Take, at8, EquipSlot::None, true, 1};
            if (stack && place_btn("Взять стек [Shift+Enter]"))
                req = {InvUiRequest::Kind::Take, at8, EquipSlot::None, true, kWholeStack};
        } else {
            const std::uint8_t slot8 = static_cast<std::uint8_t>(st.sel);
            const bool wearable = d.equipRole != game::kNoEquipRole;
            const EquipSlot es = game::role_slot(d.equipRole);
            if (policy.allowEquip && wearable) {
                if (d.equipRole == game::FormRole::Arm) {
                    const bool inL = eq && game::equip_cell(*eq, game::hand_slot(false)) == st.sel;
                    const bool inR = eq && game::equip_cell(*eq, game::hand_slot(true)) == st.sel;
                    if (inL) {
                        if (place_btn("Снять ЛКМ [E]") ||
                            ImGui::IsKeyPressed(ImGuiKey_E, false))
                            req = {InvUiRequest::Kind::Unequip, slot8,
                                   game::hand_slot(false)};
                    } else {
                        if (place_btn("В ЛКМ-руку [E]") ||
                            ImGui::IsKeyPressed(ImGuiKey_E, false))
                            req = {InvUiRequest::Kind::Equip, slot8,
                                   game::hand_slot(false)};
                    }
                    if (inR) {
                        if (place_btn("Снять ПКМ [Q]") ||
                            ImGui::IsKeyPressed(ImGuiKey_Q, false))
                            req = {InvUiRequest::Kind::Unequip, slot8,
                                   game::hand_slot(true)};
                    } else {
                        if (place_btn("В ПКМ-руку [Q]") ||
                            ImGui::IsKeyPressed(ImGuiKey_Q, false))
                            req = {InvUiRequest::Kind::Equip, slot8,
                                   game::hand_slot(true)};
                    }
                } else {
                    const bool decidedHere = eq && game::equip_cell(*eq, es) == st.sel;
                    if (decidedHere) {
                        if (place_btn("Снять [E]") ||
                            ImGui::IsKeyPressed(ImGuiKey_E, false))
                            req = {InvUiRequest::Kind::Unequip, slot8, es};
                    } else {
                        if (place_btn("Экипировать [E]") ||
                            ImGui::IsKeyPressed(ImGuiKey_E, false))
                            req = {InvUiRequest::Kind::Equip, slot8, es};
                    }
                }
            }
            const bool canUseItem =
                game::serve_item_verb(sel.item) < game::kVerbCount ||
                game::craft_source_for_item(sel.item) != game::kCraftSourceCount;
            if (policy.allowUse && canUseItem) {
                if (place_btn("Использовать [U]") ||
                    ImGui::IsKeyPressed(ImGuiKey_U, false))
                    req = {InvUiRequest::Kind::Use, slot8, EquipSlot::None};
            }
            if (policy.allowDrop) {
                if (place_btn("Бросить [G]") ||
                    ImGui::IsKeyPressed(ImGuiKey_G, false))
                    req = {InvUiRequest::Kind::Drop, slot8, EquipSlot::None};
            }
            if (policy.allowRepair && game::item_durability(sel.item) > 0 &&
                game::charge_of(sel) < game::item_charge_max(sel.item)) {
                // Цену и станцию судит примитив ([craft.h] craft_repair_item) —
                // кнопка лишь заявка, отказ придёт словами craft_fail_text.
                if (place_btn("Починить [R]") ||
                    ImGui::IsKeyPressed(ImGuiKey_R, false))
                    req = {InvUiRequest::Kind::Repair, slot8, EquipSlot::None};
            }
            // Двухсторонний экран: своё можно ПОЛОЖИТЬ на ту сторону.
            if (twoSided) {
                if (place_btn(stack ? "Положить 1 [Enter]" : "Положить [Enter]"))
                    req = {InvUiRequest::Kind::Give, slot8, EquipSlot::None, false, 1};
                if (stack && place_btn("Положить стек [Shift+Enter]"))
                    req = {InvUiRequest::Kind::Give, slot8, EquipSlot::None, false,
                           kWholeStack};
            }
        }
    } else {
        ImGui::TextColored(crt::kPhosphorDim, "пустая ячейка");
    }
    ImGui::EndGroup();
    const float cardBottom = ImGui::GetItemRectMax().y;
    const float gridBottom = g0.y + cell * kInvCols;
    ImGui::SetCursorScreenPos(
        ImVec2(top.x, std::max(gridBottom, cardBottom) + 6.0f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + winW - pad * 2.0f);
    if (policy.deal) {
        // Баланс сделки — строку даёт app (цены считает game-слой, [barter.h]);
        // амбер = подписуемо, тускло = чего-то не хватает (строка говорит чего).
        if (policy.dealLine) {
            ImGui::TextColored(policy.dealOk ? crt::kAmber : crt::kPhosphorDim, "%s",
                               policy.dealLine);
        }
        ImGui::TextColored(crt::kPhosphorDim, "Enter +1 | Backspace -1 | Shift — весь стек | Tab "
                                 "сторона | T СДЕЛКА | Esc закрыть");
    } else if (twoSided)
        ImGui::TextColored(crt::kPhosphorDim, "Enter 1 | Shift+Enter стек | Tab сторона | T всё | "
                                 "I/Esc закрыть");
    else
        ImGui::TextColored(crt::kPhosphorDim, "I/Esc закрыть");
    ImGui::PopTextWrapPos();

    ImGui::End();
    return req;
}

} // namespace giga
