#include "render/inventory_ui.h"
#include "render/crt_style.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <imgui.h>

#include "core/rng.h"
#include "core/text.h"
#include "core/tick.h"
#include "game/condition_table.h"
#include "game/craft.h"
#include "game/damage_channel.h"
#include "game/effect_table.h"
#include "game/equip.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/light_table.h"
#include "game/perk_table.h"
#include "game/quantity.h"
#include "game/ranged_table.h"
#include "game/rpg.h"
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

void format_mass(std::uint32_t massG, char* out, std::size_t cap) {
    if (!out || cap == 0) return;
    if (massG >= 1000u) {
        const char* fmt = (massG % 100u == 0u) ? "%.1f кг" : "%.2f кг";
        std::snprintf(out, cap, fmt, static_cast<double>(massG) / 1000.0);
    } else {
        std::snprintf(out, cap, "%u г", static_cast<unsigned>(massG));
    }
}

bool is_discharged_gun(ItemId id, std::uint16_t rawCharge) {
    return game::item_charge_capacity(id) && game::charge_of(id, rawCharge) == 0u;
}

bool is_broken_gear(const ItemSlot& s) {
    return game::item_durability(s.item) > 0u &&
           !game::item_charge_capacity(s.item) && game::charge_of(s) == 0u;
}

const char* equip_slot_label(const game::Equipped* eq, int invSlot,
                             bool shortBadge) {
    if (!eq || invSlot < 0 || invSlot >= kInvSlots) return nullptr;
    if (game::equip_cell(*eq, game::hand_slot(false)) == invSlot)
        return shortBadge ? "Л" : "ЛКМ";
    if (game::equip_cell(*eq, game::hand_slot(true)) == invSlot)
        return shortBadge ? "П" : "ПКМ";
    if (game::equip_holds(*eq, static_cast<std::size_t>(invSlot)))
        return shortBadge ? "Т" : "ТЕЛО";
    return nullptr;
}

const char* equip_slot_card_name(const game::Equipped* eq, int invSlot) {
    if (!eq || invSlot < 0 || invSlot >= kInvSlots) return nullptr;
    if (game::equip_cell(*eq, game::hand_slot(false)) == invSlot)
        return "левая рука (ЛКМ)";
    if (game::equip_cell(*eq, game::hand_slot(true)) == invSlot)
        return "правая рука (ПКМ)";
    for (std::size_t r = 0; r < game::kPersonSlots; ++r) {
        const EquipSlot slot = game::slot_of_row(r);
        if (game::equip_cell(*eq, slot) == invSlot) {
            return game::slot_role(slot) == game::FormRole::Sense ? "голова"
                                                                  : "тело";
        }
    }
    return nullptr;
}

const char* equip_role_label(game::FormRole role) {
    switch (role) {
        case game::FormRole::Grasp: return "рука (ЛКМ / ПКМ)";
        case game::FormRole::Rigid: return "тело";
        case game::FormRole::Sense: return "голова";
        default: return nullptr;
    }
}

const char* bar_quantity_name(game::Quantity q) {
    switch (q) {
        case game::Quantity::Hp: return "Здоровье";
        case game::Quantity::Food: return "Сытость";
        case game::Quantity::Water: return "Жажда";
        case game::Quantity::Sleep: return "Бодрость";
        case game::Quantity::Psi: return "ПСИ";
        default: return nullptr;
    }
}

const char* use_button_label(ItemId id) {
    const game::VerbId verb = game::serve_item_verb(id);
    if (verb == game::kVerbEat) return "Съесть [U]";
    if (verb == game::kVerbDrink) return "Выпить [U]";
    if (verb == game::kVerbHeal) return "Применить [U]";
    if (game::craft_source_for_item(id) != game::kCraftSourceCount)
        return "Изучить [U]";
    return "Использовать [U]";
}

void draw_item_glyph(ImDrawList* dl, ImVec2 a, ImVec2 b, ItemId id,
                     std::uint8_t category, ImU32 col) {
    const float w = b.x - a.x, h = b.y - a.y;
    auto px = [&](float fx, float fy) { return ImVec2(a.x + fx * w, a.y + fy * h); };
    const std::uint32_t hsh =
        hash_u32(static_cast<std::uint32_t>(item_row(id)) * 2654435761u);
    const float t = 1.0f + w * 0.02f;

    switch (static_cast<game::ItemCategory>(category)) {
        case game::ItemCategory::Weapon:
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
        default: {
            dl->AddRect(px(0.28f, 0.32f), px(0.72f, 0.76f), col, 0.0f, 0, t);
            const float ax = 0.34f + 0.06f * static_cast<float>(hsh % 5u);
            dl->AddLine(px(ax, 0.32f), px(ax, 0.76f), col, t * 0.7f);
            break;
        }
    }
    const float m1 = 0.2f + 0.6f * static_cast<float>((hsh >> 8) & 0xFF) / 255.0f;
    dl->AddLine(px(m1, 0.88f), px(m1 + 0.08f, 0.88f), col, t * 0.7f);
}

void draw_item_ttx(const ItemSlot& s, const game::Inventory& ownInv,
                   bool compact) {
    const ItemId id = s.item;
    if (!game::item_valid(id)) return;
    const game::ItemDef& d = game::item_def(id);

    if (const game::RangedDef* r = game::ranged_for_item(id)) {
        if (!game::ranged_is_thrown(id)) {
            const double cdSec = static_cast<double>(r->cooldownMs) * 0.001;
            const double spd = static_cast<double>(game::proj_speed_mps(r->projSpeedDmps));
            if (r->pellets > 1u) {
                if (compact)
                    ImGui::TextColored(crt::kText, "Урон: %u×%u | Темп: %.2f с",
                                       static_cast<unsigned>(r->dmg),
                                       static_cast<unsigned>(r->pellets), cdSec);
                else
                    ImGui::TextColored(
                        crt::kText,
                        "Урон: %u×%u | Темп: %.2f с | Пуля: %.0f м/с",
                        static_cast<unsigned>(r->dmg),
                        static_cast<unsigned>(r->pellets), cdSec, spd);
            } else {
                if (compact)
                    ImGui::TextColored(crt::kText, "Урон: %u | Темп: %.2f с",
                                       static_cast<unsigned>(r->dmg), cdSec);
                else
                    ImGui::TextColored(
                        crt::kText, "Урон: %u | Темп: %.2f с | Пуля: %.0f м/с",
                        static_cast<unsigned>(r->dmg), cdSec, spd);
            }
            const std::uint16_t mag = game::charge_of(s);
            const double reloadSec = static_cast<double>(r->reloadMs) * 0.001;
            ImGui::TextColored(mag == 0u ? crt::kAmber : crt::kPhosphor,
                               "Магазин: %u/%u%s | Перезарядка: %.1f с",
                               static_cast<unsigned>(mag),
                               static_cast<unsigned>(r->magazine),
                               mag == 0u ? " [РАЗРЯЖЕНО]" : "", reloadSec);
            if (game::item_valid(r->ammo)) {
                const std::int64_t inBag =
                    game::inventory_count_of_row(ownInv, r->ammo);
                if (compact) {
                    ImGui::TextColored(
                        inBag == 0 ? crt::kAmber : crt::kPhosphorDim,
                        "Патроны: %s (%lld)", game::item_name(r->ammo),
                        static_cast<long long>(inBag));
                } else {
                    ImGui::TextColored(
                        inBag == 0 ? crt::kAmber : crt::kPhosphorDim,
                        "Боеприпас: %s (в сумке %lld)",
                        game::item_name(r->ammo), static_cast<long long>(inBag));
                }
            }
        } else {
            const double spd = static_cast<double>(game::proj_speed_mps(r->projSpeedDmps));
            const double fuse = static_cast<double>(r->fuseDs) * 0.1;
            ImGui::TextColored(crt::kText,
                               "Метательное | Бросок: %.0f м/с | Задержка: %.1f с",
                               spd, fuse);
        }
    } else if (const game::MeleeDef* m = game::melee_for_item(id)) {
        const double reach = static_cast<double>(m->reachMm) * 0.001;
        const double knock = static_cast<double>(m->knockbackMm) * 0.001;
        const double cdSec = static_cast<double>(m->cooldownMs) * 0.001;
        if (compact)
            ImGui::TextColored(
                crt::kText, "Урон: %u | Дальн.: %.1f м | Отброс: %.2f м",
                static_cast<unsigned>(m->dmg), reach, knock);
        else
            ImGui::TextColored(
                crt::kText,
                "Урон: %u | Дальн.: %.1f м | Отброс: %.2f м | Замах: %.2f с",
                static_cast<unsigned>(m->dmg), reach, knock, cdSec);
    }

    const game::VerbId verb = game::serve_item_verb(id);
    if (verb < game::kVerbCount) {
        const std::int16_t amt = game::item_verbs(id)[verb];
        if (amt > 0) {
            const char* label = nullptr;
            switch (verb) {
                case game::kVerbEat: label = "Сытость"; break;
                case game::kVerbDrink: label = "Жажда"; break;
                case game::kVerbHeal: label = "Лечение"; break;
                case game::kVerbSleep: label = "Бодрость"; break;
                case game::kVerbToilet: label = "Облегчение"; break;
                default: break;
            }
            if (label) {
                std::uint32_t durMs = game::item_use_ms(id);
                if (durMs == 0u) {
                    const game::ActionId aid = game::item_action(id);
                    if (aid < game::kActionCount) durMs = game::kActionDurMs[aid];
                }
                if (!compact && durMs > 0u) {
                    ImGui::TextColored(crt::kPhosphor, "%s: +%d (%.1f с)",
                                       label, static_cast<int>(amt),
                                       static_cast<double>(durMs) * 0.001);
                } else {
                    ImGui::TextColored(crt::kPhosphor, "%s: +%d", label,
                                       static_cast<int>(amt));
                }
            }
        }
    }

    for (const game::EffectId fx : game::item_effects(id)) {
        if (fx >= game::kEffectCount) continue;
        const game::EffectDef& ef = game::kEffectTable[fx];
        if (ef.op == game::EffectOp::Bar) {
            const char* qn = bar_quantity_name(ef.quantity);
            if (!qn) continue;
            ImGui::TextColored(ef.value < 0.0f ? crt::kDanger : crt::kPhosphor,
                               "%s: %+.0f", qn, static_cast<double>(ef.value));
        } else if (ef.durTicks > 0u) {
            const double sec = static_cast<double>(ef.durTicks) *
                               static_cast<double>(kSimStepMs) * 0.001;
            ImGui::TextColored(crt::kPhosphor, "Эффект: %s (%.0f с)",
                               game::kEffectNames[fx], sec);
        } else if (!compact) {
            ImGui::TextColored(crt::kPhosphor, "Свойство: %s",
                               game::kEffectNames[fx]);
        }
    }

    int rsum = 0;
    for (std::size_t c = 0; c < game::kItemResistChannels; ++c)
        rsum += d.resist[c];
    if (rsum > 0) {
        const std::uint8_t cond = game::wear255(id, s.charge);
        char rbuf[192] = {};
        int written = std::snprintf(rbuf, sizeof rbuf, "Защита:");
        std::size_t pos = written > 0 ? static_cast<std::size_t>(written) : 0u;
        bool first = true;
        for (std::size_t c = 0;
             c < game::kItemResistChannels && pos + 1u < sizeof rbuf; ++c) {
            if (d.resist[c] == 0) continue;
            const int eff = game::wear_resist_scale(d.resist[c], cond);
            const char* chName = c < game::kDamageChannels
                                     ? game::kDamageChannelNames[c]
                                     : "?";
            const int w = std::snprintf(rbuf + pos, sizeof rbuf - pos,
                                        first ? " %s %d%%" : ", %s %d%%",
                                        chName, eff);
            first = false;
            if (w <= 0) break;
            const std::size_t step = static_cast<std::size_t>(w);
            if (step >= sizeof rbuf - pos) break;
            pos += step;
        }
        if (pos > 0u) ImGui::TextColored(crt::kText, "%s", rbuf);
    }

    if (!compact) {
        if (d.equipRole != game::kNoEquipRole &&
            !game::ranged_for_item(id) && !game::melee_for_item(id)) {
            if (const char* rl = equip_role_label(d.equipRole))
                ImGui::TextColored(crt::kPhosphorDim, "Слот: %s", rl);
        }
        if (game::item_lights(id)) {
            const game::LightDef& ld =
                game::kLightTable[static_cast<std::size_t>(d.light)];
            ImGui::TextColored(crt::kPhosphor, "Свет: %.0f м (%s)",
                               static_cast<double>(ld.radiusMm) * 0.001,
                               ld.coneDeg > 0u ? "луч" : "круговой");
        }
        if (const std::size_t srcIdx = game::craft_source_for_item(id);
            srcIdx != game::kCraftSourceCount) {
            const char* srcTxt = game::kCraftSourceText[srcIdx];
            if (srcTxt && srcTxt[0])
                ImGui::TextColored(crt::kAmber, "Чертежи: %s", srcTxt);
            else
                ImGui::TextColored(
                    crt::kAmber, "Чертежи: %u шт.",
                    static_cast<unsigned>(game::kCraftSources[srcIdx].count));
        }
    }

    if (game::item_durability(id) > 0u && !game::item_charge_capacity(id)) {
        const std::uint8_t w = game::wear255(id, s.charge);
        const std::uint16_t cur = game::charge_of(s);
        const std::uint16_t mx = game::item_charge_max(id);
        const unsigned pct = (static_cast<unsigned>(w) * 100u + 127u) / 255u;
        const ImVec4 col = (cur == 0u || w < 64u) ? crt::kDanger
                           : (w < 128u)           ? crt::kAmber
                                                  : crt::kPhosphorDim;
        if (cur == 0u)
            ImGui::TextColored(col, "Состояние: СЛОМАНО (0/%u)",
                               static_cast<unsigned>(mx));
        else
            ImGui::TextColored(col, "Прочность: %u/%u (%u%%)",
                               static_cast<unsigned>(cur),
                               static_cast<unsigned>(mx), pct);
    }
}

void draw_cell_tooltip(const ItemSlot& s, const game::Inventory& ownInv,
                       const game::Equipped* eq, int slotIdx, bool isOwn) {
    if (!game::item_valid(s.item)) return;
    const game::ItemDef& d = game::item_def(s.item);
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(340.0f);
    ImGui::TextColored(crt::kPhosphor, "%s", game::item_name(s.item));
    if (isOwn && eq) {
        if (const char* eqName = equip_slot_card_name(eq, slotIdx))
            ImGui::TextColored(crt::kPhosphor, "Экипировано: %s", eqName);
    }
    draw_item_ttx(s, ownInv, true);
    char mbuf[32];
    format_mass(d.massG, mbuf, sizeof mbuf);
    if (s.count > 1u) {
        char tbuf[32];
        format_mass(d.massG * static_cast<std::uint32_t>(s.count), tbuf,
                    sizeof tbuf);
        ImGui::TextColored(crt::kPhosphorDim, "%s ×%u (%s) | %d ₽", mbuf,
                           static_cast<unsigned>(s.count), tbuf, d.value);
    } else {
        ImGui::TextColored(crt::kPhosphorDim, "%s | %d ₽", mbuf, d.value);
    }
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void draw_cells(ImDrawList* dl, ImVec2 g0, float cell, const ItemSlot* slots,
                int count, int* sel, bool focused, bool* clickedFocus,
                const game::Equipped* eq, const char* idPrefix,
                const game::Inventory& ownInv, bool isOwn,
                const std::uint16_t* qty = nullptr, int* rmbCell = nullptr) {
    for (int i = 0; i < count; ++i) {
        const int col = i % kInvCols, row = i / kInvCols;
        const ImVec2 a(g0.x + col * cell, g0.y + row * cell);
        const ImVec2 b(a.x + cell - 3.0f, a.y + cell - 3.0f);
        const ItemSlot& s = slots[i];
        const bool filled =
            s.item != kInvalidItem && s.count > 0 && game::item_valid(s.item);
        const bool selected = focused && (i == *sel);
        const bool equipped = isOwn && eq && game::equip_holds(*eq, i);
        const bool broken = filled && is_broken_gear(s);
        const bool emptyGun = filled && is_discharged_gun(s.item, s.charge);

        dl->AddRectFilled(a, b, crt::kCellBgU32);
        for (float y = a.y + 3.0f; y < b.y; y += 4.0f)
            dl->AddRectFilled(ImVec2(a.x, y), ImVec2(b.x, y + 1.0f),
                              crt::kScanlineU32);

        ImU32 edgeCol = crt::kCellEdgeU32;
        float edgeW = 1.0f;
        if (selected) {
            edgeCol = crt::kPhosphorU32;
            edgeW = 2.0f;
        } else if (broken) {
            edgeCol = crt::kDangerU32;
            edgeW = 1.5f;
        } else if (emptyGun) {
            edgeCol = crt::kAmberU32;
            edgeW = 1.5f;
        } else if (equipped) {
            edgeCol = crt::kPhosphorDimU32;
            edgeW = 1.5f;
        }
        dl->AddRect(a, b, edgeCol, 0.0f, 0, edgeW);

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
        const bool hovered = filled && ImGui::IsItemHovered();

        if (!filled) continue;

        const game::ItemDef& d = game::item_def(s.item);
        ImU32 glyphCol = crt::kPhosphorDimU32;
        if (broken) glyphCol = crt::kDangerU32;
        else if (emptyGun) glyphCol = crt::kAmberU32;
        else if (selected || equipped) glyphCol = crt::kPhosphorU32;

        draw_item_glyph(dl, ImVec2(a.x + 4, a.y + 4), ImVec2(b.x - 4, b.y - 8),
                        s.item, d.category, glyphCol);

        if (s.count > 1 || onScales > 0) {
            char cnt[16];
            if (onScales > 0)
                std::snprintf(cnt, sizeof cnt, "%u/%u",
                              static_cast<unsigned>(onScales),
                              static_cast<unsigned>(s.count));
            else
                std::snprintf(cnt, sizeof cnt, "x%u",
                              static_cast<unsigned>(s.count));
            const ImVec2 sz = ImGui::CalcTextSize(cnt);
            const float tx = std::max(a.x + 2.0f, b.x - sz.x - 2.0f);
            const float ty = b.y - sz.y - 3.0f;
            dl->AddText(ImVec2(tx, ty),
                        onScales > 0 ? crt::kAmberU32 : crt::kPhosphorU32, cnt);
        } else if (game::item_charge_capacity(s.item)) {
            char magBuf[12];
            const std::uint16_t mag = game::charge_of(s);
            std::snprintf(magBuf, sizeof magBuf, "%u",
                          static_cast<unsigned>(mag));
            const ImVec2 sz = ImGui::CalcTextSize(magBuf);
            const float tx = std::max(a.x + 2.0f, b.x - sz.x - 2.0f);
            const float ty = b.y - sz.y - 3.0f;
            dl->AddText(ImVec2(tx, ty),
                        mag == 0u ? crt::kAmberU32 : crt::kPhosphorDimU32,
                        magBuf);
        } else if (broken) {
            const char* btxt = "0%";
            const ImVec2 sz = ImGui::CalcTextSize(btxt);
            const float tx = std::max(a.x + 2.0f, b.x - sz.x - 2.0f);
            const float ty = b.y - sz.y - 3.0f;
            dl->AddText(ImVec2(tx, ty), crt::kDangerU32, btxt);
        }

        if (const std::uint8_t w = game::wear255(s.item, s.charge);
            game::item_durability(s.item) > 0 &&
            !game::item_charge_capacity(s.item) && w < 255) {
            const float barW =
                broken ? (cell - 8.0f) : (cell - 8.0f) * (static_cast<float>(w) / 255.0f);
            const ImU32 wc = w < 64 ? crt::kDangerU32
                             : (w < 128 ? crt::kAmberU32 : crt::kPhosphorDimU32);
            dl->AddRectFilled(ImVec2(a.x + 2, b.y - 4.0f),
                              ImVec2(a.x + 2 + barW, b.y - 2.0f), wc);
        }

        if (equipped) {
            dl->AddLine(ImVec2(a.x + 1, a.y + 7), ImVec2(a.x + 1, a.y + 1),
                        crt::kPhosphorU32, 2.0f);
            dl->AddLine(ImVec2(a.x + 1, a.y + 1), ImVec2(a.x + 7, a.y + 1),
                        crt::kPhosphorU32, 2.0f);
            dl->AddLine(ImVec2(b.x - 7, b.y - 1), ImVec2(b.x - 1, b.y - 1),
                        crt::kPhosphorU32, 2.0f);
            dl->AddLine(ImVec2(b.x - 1, b.y - 1), ImVec2(b.x - 1, b.y - 7),
                        crt::kPhosphorU32, 2.0f);
            if (const char* badge = equip_slot_label(eq, i, cell < 38.0f)) {
                dl->AddText(ImVec2(a.x + 3.0f, a.y + 1.0f), crt::kPhosphorU32,
                            badge);
            }
        }

        if (hovered) draw_cell_tooltip(s, ownInv, eq, i, isOwn);
    }
}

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

const char* attr_name_ru(game::Attr a) {
    switch (a) {
        case game::Attr::Str: return "Сила";
        case game::Attr::Agi: return "Ловкость";
        case game::Attr::Int: return "Интеллект";
        case game::Attr::Cha: return "Харизма";
        case game::Attr::Wil: return "Воля";
        case game::Attr::End: return "Выносливость";
        case game::Attr::Vit: return "Живучесть";
        case game::Attr::Spd: return "Скорость";
        case game::Attr::Count: break;
    }
    return "?";
}

void format_attr_law_ru(const game::RpgStats& r, game::Attr a, char* out, std::size_t cap) {
    if (!out || cap == 0) return;
    switch (a) {
        case game::Attr::Str: {
            const float carryQ = game::sheet_laws(r, game::Quantity::Carry);
            const float meleeQ = game::sheet_laws(r, game::Quantity::Melee);
            const float forceQ = game::sheet_laws(r, game::Quantity::Force);
            const float heavyQ = game::sheet_laws(r, game::Quantity::Heavycooldown);
            const double kg = static_cast<double>(game::carry_capacity_g(carryQ)) / 1000.0;
            std::snprintf(out, cap, "груз %.1f кг | урон ×%.2f | толчок ×%.2f | откат тяж. ×%.2f",
                          kg, static_cast<double>(meleeQ),
                          static_cast<double>(forceQ), static_cast<double>(heavyQ));
            break;
        }
        case game::Attr::Agi:
            std::snprintf(out, cap, "разброс ×%.2f | откат атак ×%.2f",
                          static_cast<double>(game::sheet_laws(r, game::Quantity::Spread)),
                          static_cast<double>(game::sheet_laws(r, game::Quantity::Cooldown)));
            break;
        case game::Attr::Int:
            std::snprintf(out, cap, "опыт ×%.2f",
                          static_cast<double>(game::sheet_laws(r, game::Quantity::Xp)));
            break;
        case game::Attr::Cha:
            std::snprintf(out, cap, "торг и общение (баз. ×1.00)");
            break;
        case game::Attr::Wil:
            std::snprintf(out, cap, "запас ПСИ ×%.2f",
                          static_cast<double>(game::sheet_laws(r, game::Quantity::Psimax)));
            break;
        case game::Attr::End:
            std::snprintf(out, cap, "расход нужд ×%.2f",
                          static_cast<double>(game::sheet_laws(r, game::Quantity::Upkeep)));
            break;
        case game::Attr::Vit:
            std::snprintf(out, cap, "запас ОЗ ×%.2f",
                          static_cast<double>(game::sheet_laws(r, game::Quantity::Hpmax)));
            break;
        case game::Attr::Spd:
            std::snprintf(out, cap, "скорость шага ×%.2f",
                          static_cast<double>(game::sheet_laws(r, game::Quantity::Speed)));
            break;
        case game::Attr::Count:
            out[0] = '\0';
            break;
    }
}

const char* quantity_label_ru(game::Quantity q) {
    switch (q) {
        case game::Quantity::Speed:         return "Скорость";
        case game::Quantity::Spread:        return "Разброс";
        case game::Quantity::Hpmax:         return "Макс. ОЗ";
        case game::Quantity::Psimax:        return "Макс. ПСИ";
        case game::Quantity::Melee:         return "Ближний урон";
        case game::Quantity::Cooldown:      return "Откат атак";
        case game::Quantity::Heavycooldown: return "Откат тяж. удара";
        case game::Quantity::Force:         return "Сила хвата";
        case game::Quantity::Carry:         return "Ноша";
        case game::Quantity::Xp:            return "Опыт";
        case game::Quantity::Upkeep:        return "Расход нужд";
        default:                            return "Параметр";
    }
}

void append_str(char* out, std::size_t cap, std::size_t& pos, const char* s) {
    if (!out || !s || pos + 1u >= cap) return;
    const int n = std::snprintf(out + pos, cap - pos, "%s", s);
    if (n > 0) pos += std::min(static_cast<std::size_t>(n), cap - pos - 1u);
}

void format_cond_atom_ru(const game::CondAtom& a, char* out, std::size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    switch (a.kind) {
        case game::CondAtomKind::Attr:
            if (a.arg < game::kAttrCount)
                std::snprintf(out, cap, "%s >= %d",
                              attr_name_ru(static_cast<game::Attr>(a.arg)), a.n);
            break;
        case game::CondAtomKind::Level:
            std::snprintf(out, cap, "Уровень >= %d", a.n);
            break;
        case game::CondAtomKind::Medium:
            if (a.arg == 3) std::snprintf(out, cap, "в воде");
            else if (a.arg == 18) std::snprintf(out, cap, "в газе");
            else if (a.arg == 23) std::snprintf(out, cap, "в кислоте");
            else if (a.arg == 24) std::snprintf(out, cap, "в дыму");
            else if (a.arg == 26) std::snprintf(out, cap, "у огня");
            else if (a.arg == 34) std::snprintf(out, cap, "в метане");
            else std::snprintf(out, cap, "в среде");
            break;
        case game::CondAtomKind::Room:
            std::snprintf(out, cap, "%s",
                          a.arg == 0 ? "в гермозоне" : "в особой зоне");
            break;
        case game::CondAtomKind::Samosbor:
            if (a.arg == 1) std::snprintf(out, cap, "при сирене");
            else if (a.arg == 2) std::snprintf(out, cap, "при Самосборе");
            else if (a.arg == 3) std::snprintf(out, cap, "при отбое");
            break;
        case game::CondAtomKind::Worn: {
            const game::ItemId it = game::item_of_row(a.obj.id);
            const char* name = game::item_valid(it) ? game::item_name(it) : "предмет";
            std::snprintf(out, cap, "%s %s", a.negate ? "без" : "с", name);
            break;
        }
        case game::CondAtomKind::Offers:
            if (a.arg == 19) std::snprintf(out, cap, "в мастерской");
            else if (a.arg == 5) std::snprintf(out, cap, "в медпункте");
            else if (a.arg == 4) std::snprintf(out, cap, "у терминала");
            else if (a.arg == 7) std::snprintf(out, cap, "в кладовой");
            else std::snprintf(out, cap, "на станции");
            break;
        case game::CondAtomKind::Perk:
            if (a.arg < game::kPerkCount)
                std::snprintf(out, cap, "перк %s", game::kPerkNames[a.arg]);
            break;
        default:
            break;
    }
}

void format_cond_ru(game::CondId cid, char* out, std::size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (cid >= game::kCondCount) return;
    const game::CondDef& cd = game::kCondTable[cid];
    std::size_t pos = 0;
    for (const game::CondAtom& a : cd.atoms) {
        if (a.kind == game::CondAtomKind::None) continue;
        char piece[96] = {};
        format_cond_atom_ru(a, piece, sizeof piece);
        if (!piece[0]) continue;
        if (pos > 0) append_str(out, cap, pos, ", ");
        append_str(out, cap, pos, piece);
    }
}

int classify_perk_category(game::PerkId p) {
    const game::PerkDef& pd = game::kPerkTable[p];
    bool combat = false;
    bool survival = false;
    bool env = false;
    bool craftCarry = false;
    for (const game::EffectId eid : pd.effects) {
        if (eid >= game::kEffectCount) continue;
        const game::EffectDef& ef = game::kEffectTable[eid];
        if (ef.when < game::kCondCount) {
            for (const game::CondAtom& a : game::kCondTable[ef.when].atoms) {
                if (a.kind == game::CondAtomKind::Medium ||
                    a.kind == game::CondAtomKind::Room ||
                    a.kind == game::CondAtomKind::Samosbor ||
                    a.kind == game::CondAtomKind::Worn) {
                    if (a.kind == game::CondAtomKind::Worn &&
                        (a.obj.id == 453u || a.obj.id == 451u))
                        craftCarry = true;
                    else
                        env = true;
                } else if (a.kind == game::CondAtomKind::Offers &&
                           (a.arg == 19 || a.arg == 4 || a.arg == 7)) {
                    craftCarry = true;
                }
            }
        }
        switch (ef.quantity) {
            case game::Quantity::Carry:
            case game::Quantity::Xp:
                craftCarry = true;
                break;
            case game::Quantity::Melee:
            case game::Quantity::Spread:
            case game::Quantity::Cooldown:
            case game::Quantity::Heavycooldown:
            case game::Quantity::Force:
                combat = true;
                break;
            default:
                survival = true;
                break;
        }
    }
    if (env) return 3;
    if (craftCarry) return 4;
    if (combat) return 1;
    if (survival) return 2;
    return 2;
}

void format_perk_effects_ru(const game::PerkDef& pd, char* out, std::size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    std::size_t pos = 0;
    for (const game::EffectId eid : pd.effects) {
        if (eid >= game::kEffectCount) continue;
        const game::EffectDef& ef = game::kEffectTable[eid];
        const double pct = static_cast<double>(
            ef.op == game::EffectOp::Inv
                ? (1.0f / (1.0f + ef.value) - 1.0f) * 100.0f
                : ef.value * 100.0f);
        char piece[128] = {};
        char condTxt[64] = {};
        if (ef.when < game::kCondCount) format_cond_ru(ef.when, condTxt, sizeof condTxt);
        if (condTxt[0]) {
            std::snprintf(piece, sizeof piece, "%s %+.0f%% (%s)",
                          quantity_label_ru(ef.quantity), pct, condTxt);
        } else {
            std::snprintf(piece, sizeof piece, "%s %+.0f%%",
                          quantity_label_ru(ef.quantity), pct);
        }
        if (pos > 0) append_str(out, cap, pos, "; ");
        append_str(out, cap, pos, piece);
    }
}

void draw_character_sheet(InvUiState& st, const InvUiPolicy& policy, InvUiRequest& req,
                          float availH) {
    const game::RpgStats& rs = *policy.rpg;
    const std::uint32_t perkPts = game::perk_points(rs);
    const std::uint32_t needXp =
        rs.level < game::kRpgLevelCap
            ? game::xp_for_level(static_cast<std::uint8_t>(rs.level + 1u))
            : 0u;
    const std::uint32_t capG = game::carry_capacity_g(rs);
    const std::uint16_t maxPsi = policy.maxPsi > 0u ? policy.maxPsi : game::max_psi(rs);
    const std::uint16_t maxHp = policy.maxHp > 0u ? policy.maxHp : game::max_hp(rs);

    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(crt::kPhosphor, "УРОВЕНЬ %u", static_cast<unsigned>(rs.level));
    ImGui::SameLine();
    if (needXp > 0u) {
        const float xpFrac = std::clamp(
            static_cast<float>(rs.xp) / static_cast<float>(needXp), 0.0f, 1.0f);
        char xpBuf[48];
        std::snprintf(xpBuf, sizeof xpBuf, "XP %u / %u", rs.xp, needXp);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kPhosphorDim);
        ImGui::ProgressBar(xpFrac, ImVec2(std::min(200.0f, std::max(100.0f, ImGui::GetContentRegionAvail().x * 0.4f)), 14.0f), xpBuf);
        ImGui::PopStyleColor();
    } else {
        ImGui::TextColored(crt::kAmber, "(МАКС. УРОВЕНЬ)");
    }
    ImGui::TextColored(crt::kText,
                       "Макс. ОЗ: %u  |  ПСИ: %u/%u  |  Груз: %.1f кг",
                       static_cast<unsigned>(maxHp),
                       static_cast<unsigned>(rs.psi),
                       static_cast<unsigned>(maxPsi),
                       static_cast<double>(capG) / 1000.0);
    if (rs.attrPoints > 0 || perkPts > 0u) {
        ImGui::TextColored(crt::kAmber,
                           "Свободные очки: атрибуты +%u  |  перки +%u",
                           static_cast<unsigned>(rs.attrPoints),
                           static_cast<unsigned>(perkPts));
    }
    ImGui::PopTextWrapPos();
    ImGui::Separator();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const bool stacked = avail.x < 600.0f;
    const float bodyH = std::max(180.0f, availH);
    const float leftW = stacked
                            ? 0.0f
                            : std::clamp(avail.x * 0.42f, 240.0f, 380.0f);
    const float leftH = stacked ? std::min(220.0f, bodyH * 0.42f) : bodyH;
    const float rightH = stacked ? std::max(160.0f, bodyH - leftH - 8.0f) : bodyH;

    if (ImGui::BeginChild("##sheet_attrs", ImVec2(leftW, leftH), true)) {
        ImGui::TextColored(crt::kAmber, "АТРИБУТЫ (ОЧКОВ: %u)",
                           static_cast<unsigned>(rs.attrPoints));
        ImGui::Separator();
        for (std::size_t a = 0; a < game::kAttrCount; ++a) {
            const auto attr = static_cast<game::Attr>(a);
            ImGui::PushID(static_cast<int>(a));
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(crt::kPhosphor, "%s: %u", attr_name_ru(attr),
                               static_cast<unsigned>(rs.attr[a]));
            if (rs.attrPoints > 0 && rs.attr[a] < game::kRpgAttributeCap) {
                ImGui::SameLine();
                if (ImGui::SmallButton("+") && req.kind == InvUiRequest::Kind::None) {
                    req.kind = InvUiRequest::Kind::AddAttr;
                    req.slot = static_cast<std::uint8_t>(a);
                }
            }
            char lawBuf[160] = {};
            format_attr_law_ru(rs, attr, lawBuf, sizeof lawBuf);
            if (lawBuf[0]) {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(crt::kPhosphorDim, "  %s", lawBuf);
                ImGui::PopTextWrapPos();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    if (!stacked) ImGui::SameLine();

    if (ImGui::BeginChild("##sheet_perks", ImVec2(0.0f, rightH), true)) {
        ImGui::TextColored(crt::kAmber, "ПЕРКИ (%u ВЗЯТО | ДОСТУПНО ОЧКОВ: %u)",
                           static_cast<unsigned>(game::perks_taken(rs)),
                           static_cast<unsigned>(perkPts));
        static constexpr const char* kCats[] = {
            "Все", "Бой", "Выживание", "Среда и Самосбор", "Груз и Ремесло"};
        const float innerW = std::max(180.0f, ImGui::GetContentRegionAvail().x);
        ImGui::SetNextItemWidth(std::min(200.0f, innerW * 0.48f));
        ImGui::Combo("##perk_cat", &st.perkCategory, kCats, 5);
        ImGui::SameLine();
        ImGui::Checkbox("Доступные сейчас", &st.perksOnlyAvailable);
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##perk_search", "Поиск перка...", st.perkFilter,
                                 sizeof st.perkFilter);
        ImGui::Separator();

        if (ImGui::BeginChild("##perk_list", ImVec2(0.0f, 0.0f), false)) {
            int shown = 0;
            for (game::PerkId p = 0; p < game::kPerkCount; ++p) {
                const bool taken = game::has_perk(rs, p);
                const game::PerkDef& pd = game::kPerkTable[p];
                const bool prevOk = (pd.prev == game::kNoPerk) || game::has_perk(rs, pd.prev);
                const bool condOk = !policy.perksAllowed || game::perk_in(*policy.perksAllowed, p);
                const bool availableNow = !taken && prevOk && condOk;

                if (st.perksOnlyAvailable && !availableNow && !taken) continue;
                if (st.perkCategory != 0 && classify_perk_category(p) != st.perkCategory)
                    continue;

                const char* pName = game::kPerkNames[p];
                char effBuf[256] = {};
                format_perk_effects_ru(pd, effBuf, sizeof effBuf);
                if (st.perkFilter[0] != '\0' &&
                    !text_contains(pName, st.perkFilter) &&
                    !text_contains(effBuf, st.perkFilter)) {
                    continue;
                }

                ++shown;
                ImGui::PushID(static_cast<int>(p));
                const ImVec4 titleCol = taken        ? crt::kAmber
                                      : availableNow ? crt::kPhosphor
                                                     : crt::kMuted;
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(titleCol, "%s%s", pName, taken ? " [ВЗЯТ]" : "");
                if (!taken && availableNow && perkPts > 0u) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Взять") &&
                        req.kind == InvUiRequest::Kind::None) {
                        req.kind = InvUiRequest::Kind::TakePerk;
                        req.slot = static_cast<std::uint8_t>(p);
                    }
                }
                if (effBuf[0]) {
                    ImGui::TextColored(taken ? crt::kText : crt::kPhosphorDim,
                                       "  %s", effBuf);
                }
                if (!taken && (!prevOk || !condOk)) {
                    char reqBuf[160] = {};
                    std::size_t rpos = 0;
                    if (!prevOk && pd.prev < game::kPerkCount) {
                        append_str(reqBuf, sizeof reqBuf, rpos, "ранг: ");
                        append_str(reqBuf, sizeof reqBuf, rpos, game::kPerkNames[pd.prev]);
                    }
                    if (!condOk && pd.need < game::kCondCount) {
                        char cBuf[96] = {};
                        format_cond_ru(pd.need, cBuf, sizeof cBuf);
                        if (cBuf[0]) {
                            if (rpos > 0) append_str(reqBuf, sizeof reqBuf, rpos, "; ");
                            append_str(reqBuf, sizeof reqBuf, rpos, cBuf);
                        }
                    }
                    if (reqBuf[0]) {
                        ImGui::TextColored(crt::kDanger, "  Требует: %s", reqBuf);
                    }
                }
                ImGui::PopTextWrapPos();
                ImGui::Separator();
                ImGui::PopID();
            }
            if (shown == 0) {
                ImGui::TextDisabled("Подходящих перков не найдено.");
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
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
    const bool hasSheet = !twoSided && policy.rpg != nullptr;
    if (!hasSheet) st.activeTab = 0;
    const int otherCount = twoSided ? std::min(other->count, kInvSlots) : 0;
    if (!twoSided) st.focusOther = false;
    if (st.activeTab == 0) {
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
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float pad = 14.0f;
    const float availW = std::max(260.0f, vp->WorkSize.x - 16.0f);
    const float availH = std::max(240.0f, vp->WorkSize.y - 16.0f);

    float cell = 44.0f;
    float cardW = 412.0f;
    bool stacked = false;
    float winW = availW;
    if (st.activeTab == 1 && hasSheet) {
        winW = std::clamp(vp->WorkSize.x * 0.78f, std::min(560.0f, availW),
                          std::min(960.0f, availW));
    } else {
        const float grids = static_cast<float>((twoSided ? 2 : 1) * kInvCols);
        const float fixedPad = pad * (twoSided ? 4.0f : 3.0f);
        if (grids * 28.0f + 220.0f + fixedPad > availW) {
            stacked = true;
            const float maxGridW = std::max(180.0f, availW - pad * 2.0f);
            cell = std::clamp(maxGridW / static_cast<float>(kInvCols), 24.0f, 40.0f);
            cardW = std::max(220.0f, availW - pad * 2.0f);
            winW = availW;
        } else {
            if (grids * cell + cardW + fixedPad > availW) {
                cardW = std::max(220.0f, availW - grids * cell - fixedPad);
                if (grids * cell + cardW + fixedPad > availW)
                    cell = std::max(28.0f, (availW - cardW - fixedPad) / grids);
            }
            const float gridW = cell * kInvCols;
            const float otherW = twoSided ? gridW + pad : 0.0f;
            winW = otherW + gridW + cardW + pad * 3.0f;
        }
    }

    const float gridW = cell * kInvCols;
    const float otherW = (!stacked && twoSided) ? gridW + pad : 0.0f;
    const float minWinH = (st.activeTab == 1 && hasSheet)
                              ? std::min(460.0f, availH)
                              : std::min(availH, cell * kInvCols + (twoSided ? 148.0f : 126.0f));
    const char* title =
        (policy.title && policy.title[0]) ? policy.title : "ИНВЕНТАРЬ";
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
               vp->WorkPos.y + vp->WorkSize.y * 0.5f),
        ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(
        ImVec2(winW, (st.activeTab == 1 && hasSheet) ? std::min(availH, 620.0f) : 0.0f),
        ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(winW, std::min(minWinH, availH)),
        ImVec2(winW, availH));
    ImGui::Begin(title, nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse |
                     ((st.activeTab == 1 && hasSheet) ? ImGuiWindowFlags_None
                                                      : ImGuiWindowFlags_AlwaysAutoResize) |
                     ImGuiWindowFlags_NoTitleBar);

    ImGui::TextColored(crt::kPhosphor, "%s", title);
    const float titleEndX =
        ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 12.0f;
    if (capacityG > 0) {
        const float frac =
            static_cast<float>(carriedG) / static_cast<float>(capacityG);
        const float barX = std::max(titleEndX, winW * 0.5f - 100.0f);
        const float barW = std::min(200.0f, std::max(80.0f, winW - barX - pad));
        if (barX + 70.0f <= winW) ImGui::SameLine(barX);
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
        if (winW > titleEndX + 90.0f)
            ImGui::SameLine(std::max(titleEndX, winW - 140.0f));
        ImGui::TextColored(crt::kPhosphorDim, "%.1f кг",
                           static_cast<double>(carriedG) / 1000.0);
    }

    if (hasSheet) {
        const std::uint32_t pts =
            static_cast<std::uint32_t>(policy.rpg->attrPoints) +
            game::perk_points(*policy.rpg);
        ImGui::Spacing();
        if (ImGui::Button(st.activeTab == 0 ? "[ РЮКЗАК ]" : "  РЮКЗАК  "))
            st.activeTab = 0;
        ImGui::SameLine();
        char sheetTab[48];
        if (pts > 0u)
            std::snprintf(sheetTab, sizeof sheetTab,
                          st.activeTab == 1 ? "[ ЛИСТ И НАВЫКИ (+%u) ]"
                                            : "  ЛИСТ И НАВЫКИ (+%u)  ",
                          static_cast<unsigned>(pts));
        else
            std::snprintf(sheetTab, sizeof sheetTab,
                          st.activeTab == 1 ? "[ ЛИСТ И НАВЫКИ ]"
                                            : "  ЛИСТ И НАВЫКИ  ");
        if (pts > 0u) ImGui::PushStyleColor(ImGuiCol_Text, crt::kAmber);
        if (ImGui::Button(sheetTab)) st.activeTab = 1;
        if (pts > 0u) ImGui::PopStyleColor();
    }
    ImGui::Separator();

    if (st.activeTab == 1 && hasSheet) {
        const float footerH = ImGui::GetTextLineHeightWithSpacing() + 12.0f;
        const float bodyAvailH = std::max(180.0f, ImGui::GetContentRegionAvail().y - footerH - 54.0f);
        draw_character_sheet(st, policy, req, bodyAvailH);
        ImGui::Separator();
        ImGui::TextColored(crt::kPhosphorDim, "[I / Esc] Закрыть");
        ImGui::End();
        return req;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 top = ImGui::GetCursorScreenPos();
    bool clickOther = false, clickOwn = false;
    bool otherHasAny = false;
    ImVec2 g0(top.x + otherW, top.y + (twoSided ? 18.0f : 0.0f));
    float gridsBottomY = top.y + (twoSided ? 18.0f : 0.0f) + cell * kInvCols;
    if (twoSided) {
        for (int i = 0; i < otherCount; ++i) {
            if (other->slots[i].item != kInvalidItem &&
                other->slots[i].count > 0u) {
                otherHasAny = true;
                break;
            }
        }
        dl->AddText(ImVec2(top.x, top.y),
                    st.focusOther ? crt::kPhosphorU32 : crt::kPhosphorDimU32,
                    other->title ? other->title : "");
        draw_cells(dl, ImVec2(top.x, top.y + 18.0f), cell, other->slots,
                   otherCount, &st.selOther, st.focusOther, &clickOther,
                   nullptr, "oc", inv, false, policy.otherQty);
        if (stacked) {
            const float ownLabelY = top.y + 18.0f + cell * kInvCols + 8.0f;
            g0 = ImVec2(top.x, ownLabelY + 18.0f);
            dl->AddText(ImVec2(top.x, ownLabelY),
                        st.focusOther ? crt::kPhosphorDimU32 : crt::kPhosphorU32,
                        "СВОЁ");
            gridsBottomY = g0.y + cell * kInvCols;
        }
    }
    if (twoSided && !stacked)
        dl->AddText(ImVec2(g0.x, top.y),
                    st.focusOther ? crt::kPhosphorDimU32 : crt::kPhosphorU32,
                    "СВОЁ");
    int rmbCell = -1;
    draw_cells(dl, g0, cell, inv.slots, kInvSlots, &st.sel, !st.focusOther,
               &clickOwn, eq, "cell", inv, true, policy.ownQty,
               policy.allowEquip ? &rmbCell : nullptr);
    if (clickOther) st.focusOther = true;
    if (clickOwn) st.focusOther = false;
    st.sel = std::clamp(st.sel, 0, kInvSlots - 1);
    if (twoSided) st.selOther = std::clamp(st.selOther, 0, otherCount - 1);
    if (rmbCell >= 0) {
        const ItemSlot& rs = inv.slots[rmbCell];
        if (rs.item != kInvalidItem && rs.count > 0 &&
            game::item_valid(rs.item) &&
            game::item_def(rs.item).equipRole == game::FormRole::Grasp) {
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
            req = {InvUiRequest::Kind::Offer, at8, EquipSlot::None,
                   st.focusOther, -lot};
        if (ImGui::IsKeyPressed(ImGuiKey_T, false))
            req = {policy.deal ? InvUiRequest::Kind::Commit
                               : InvUiRequest::Kind::TakeAll,
                   0, EquipSlot::None};
    }

    const float footerReserve = twoSided ? 78.0f : 56.0f;
    const float winTopY = ImGui::GetWindowPos().y;
    const float maxCardBottomY = winTopY + availH - footerReserve;
    const float cardStartY = stacked ? (gridsBottomY + 8.0f) : top.y;
    const float cardStartX = stacked ? top.x : (g0.x + gridW + pad);
    const float cardMaxH = stacked
                               ? std::clamp(maxCardBottomY - cardStartY, 160.0f, 340.0f)
                               : std::max(240.0f, std::min(gridsBottomY - top.y + 12.0f, maxCardBottomY - cardStartY));
    const float cardInnerW = std::max(180.0f, cardW - pad - 14.0f);
    ImGui::SetCursorScreenPos(ImVec2(cardStartX, cardStartY));
    ImGui::BeginChild("##inv_card_scroll", ImVec2(cardW, cardMaxH), false);
    const ItemSlot& sel =
        st.focusOther ? other->slots[st.selOther] : inv.slots[st.sel];
    if (sel.item != kInvalidItem && sel.count > 0 && game::item_valid(sel.item)) {
        const game::ItemDef& d = game::item_def(sel.item);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + cardInnerW);
        ImGui::TextColored(crt::kPhosphor, "%s", game::item_name(sel.item));
        if (!st.focusOther && eq) {
            if (const char* eqWhere = equip_slot_card_name(eq, st.sel))
                ImGui::TextColored(crt::kPhosphor, "Экипировано: %s", eqWhere);
        }
        if (game::item_inst(sel.item) != 0) {
            const game::ItemInstance* in =
                policy.instances != nullptr
                    ? game::item_instance_of(*policy.instances, sel.item)
                    : nullptr;
            if (in != nullptr && in->bound.kind == game::ObjectKind::Room)
                ImGui::TextColored(
                    crt::kAmber, "№ %u · этаж %d",
                    static_cast<unsigned>(game::item_inst(sel.item)),
                    static_cast<int>(in->bound.floor));
            else
                ImGui::TextColored(
                    crt::kAmber, "№ %u",
                    static_cast<unsigned>(game::item_inst(sel.item)));
        }
        char unitMass[32];
        format_mass(d.massG, unitMass, sizeof unitMass);
        if (sel.count > 1u) {
            char stackMass[32];
            format_mass(d.massG * static_cast<std::uint32_t>(sel.count),
                        stackMass, sizeof stackMass);
            ImGui::TextColored(crt::kPhosphorDim,
                               "%s | %d ₽ | ×%u (%s)", unitMass, d.value,
                               static_cast<unsigned>(sel.count), stackMass);
        } else {
            ImGui::TextColored(crt::kPhosphorDim, "%s | %d ₽", unitMass,
                               d.value);
        }
        draw_item_ttx(sel, inv, false);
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
        if (desc && desc[0]) {
            ImGui::PushStyleVar(
                ImGuiStyleVar_ChildBorderSize,
                isDoc ? crt::kWindowBorder : crt::kChildBorder);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                                ImVec2(10.0f, 8.0f));
            if (isDoc) {
                ImGui::PushStyleColor(ImGuiCol_Border, crt::kAmber);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, crt::kDocBg);
            }
            ImGui::BeginChild("##itemdoc",
                              ImVec2(cardInnerW, isDoc ? 140.0f : 124.0f),
                              true);
            ImGui::PushTextWrapPos(0.0f);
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
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
            if (isDoc) ImGui::PopStyleColor(2);
            ImGui::PopStyleVar(2);
            ImGui::Spacing();
        }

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
            const std::uint16_t* q =
                st.focusOther ? policy.otherQty : policy.ownQty;
            const std::uint16_t* c =
                st.focusOther ? policy.otherCap : policy.ownCap;
            const std::uint16_t onScales = q != nullptr ? q[at8] : 0;
            const std::uint16_t cap = c != nullptr ? c[at8] : sel.count;
            ImGui::TextColored(onScales > 0 ? crt::kAmber : crt::kPhosphorDim,
                               "на весах %u из %u",
                               static_cast<unsigned>(onScales),
                               static_cast<unsigned>(cap));
            if (cap < sel.count)
                ImGui::TextColored(crt::kPhosphorDim,
                                   "надетое в сделку не идёт");
            auto offer = [&](std::int32_t n) {
                req = {InvUiRequest::Kind::Offer, at8, EquipSlot::None,
                       st.focusOther, n};
            };
            if (onScales < cap) {
                if (place_btn(stack ? "+1 [Enter]" : "В сделку [Enter]"))
                    offer(1);
                if (stack && place_btn("Весь стек [Shift+Enter]"))
                    offer(kWholeStack);
            }
            if (onScales > 0) {
                if (place_btn(stack ? "-1 [Backspace]" : "Снять [Backspace]"))
                    offer(-1);
                if (onScales > 1 && place_btn("Снять всё [Shift+Backspace]"))
                    offer(-kWholeStack);
            }
        } else if (st.focusOther) {
            if (place_btn(stack ? "Взять 1 [Enter]" : "Взять [Enter]"))
                req = {InvUiRequest::Kind::Take, at8, EquipSlot::None, true, 1};
            if (stack && place_btn("Взять стек [Shift+Enter]"))
                req = {InvUiRequest::Kind::Take, at8, EquipSlot::None, true,
                       kWholeStack};
        } else {
            const std::uint8_t slot8 = static_cast<std::uint8_t>(st.sel);
            const bool wearable = d.equipRole != game::kNoEquipRole;
            const EquipSlot es = game::role_slot(d.equipRole);
            if (policy.allowEquip && wearable) {
                if (d.equipRole == game::FormRole::Grasp) {
                    const bool inL =
                        eq &&
                        game::equip_cell(*eq, game::hand_slot(false)) == st.sel;
                    const bool inR =
                        eq &&
                        game::equip_cell(*eq, game::hand_slot(true)) == st.sel;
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
                    const bool decidedHere =
                        eq && game::equip_cell(*eq, es) == st.sel;
                    if (decidedHere) {
                        if (place_btn("Снять [E]") ||
                            ImGui::IsKeyPressed(ImGuiKey_E, false))
                            req = {InvUiRequest::Kind::Unequip, slot8, es};
                    } else {
                        if (place_btn("Надеть [E]") ||
                            ImGui::IsKeyPressed(ImGuiKey_E, false))
                            req = {InvUiRequest::Kind::Equip, slot8, es};
                    }
                }
            }
            const bool canUseItem =
                game::serve_item_verb(sel.item) < game::kVerbCount ||
                game::craft_source_for_item(sel.item) != game::kCraftSourceCount;
            if (policy.allowUse && canUseItem) {
                if (place_btn(use_button_label(sel.item)) ||
                    ImGui::IsKeyPressed(ImGuiKey_U, false))
                    req = {InvUiRequest::Kind::Use, slot8, EquipSlot::None};
            }
            if (policy.allowDrop) {
                if (place_btn("Выбросить [G]") ||
                    ImGui::IsKeyPressed(ImGuiKey_G, false))
                    req = {InvUiRequest::Kind::Drop, slot8, EquipSlot::None};
            }
            if (policy.allowRepair && game::item_durability(sel.item) > 0 &&
                game::charge_of(sel) < game::item_charge_max(sel.item)) {
                if (place_btn("Починить [R]") ||
                    ImGui::IsKeyPressed(ImGuiKey_R, false))
                    req = {InvUiRequest::Kind::Repair, slot8, EquipSlot::None};
            }
            if (twoSided) {
                if (place_btn(stack ? "Положить 1 [Enter]" : "Положить [Enter]"))
                    req = {InvUiRequest::Kind::Give, slot8, EquipSlot::None,
                           false, 1};
                if (stack && place_btn("Положить стек [Shift+Enter]"))
                    req = {InvUiRequest::Kind::Give, slot8, EquipSlot::None,
                           false, kWholeStack};
            }
        }
    } else {
        ImGui::TextColored(crt::kPhosphorDim, "Пустая ячейка");
        ImGui::TextColored(crt::kPhosphorDim,
                           "Наведите или выберите предмет в сетке");
    }
    ImGui::EndChild();
    const float cardBottom = cardStartY + cardMaxH;
    const float gridBottom = gridsBottomY;
    ImGui::SetCursorScreenPos(
        ImVec2(top.x, std::max(gridBottom, cardBottom) + 6.0f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + winW - pad * 2.0f);
    if (policy.deal) {
        if (policy.dealRateLine && policy.dealRateLine[0]) {
            ImGui::TextColored(crt::kPhosphor, "%s", policy.dealRateLine);
        }
        if (policy.dealLine) {
            ImGui::TextColored(policy.dealOk ? crt::kAmber : crt::kPhosphorDim,
                               "%s", policy.dealLine);
        }
        ImGui::BeginDisabled(!policy.dealOk);
        if (ImGui::Button("Подтвердить сделку [T]"))
            req = {InvUiRequest::Kind::Commit, 0, EquipSlot::None};
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!policy.dealCanBalance);
        if (ImGui::Button("Уравнять рублями"))
            req = {InvUiRequest::Kind::BalanceRubles, 0, EquipSlot::None};
        ImGui::EndDisabled();
        if (winW >= 620.0f) ImGui::SameLine();
        ImGui::TextColored(
            crt::kPhosphorDim,
            "Tab сторона | Enter +1 / Backspace -1 (+Shift стек) | Esc выход");
    } else if (twoSided) {
        if (otherHasAny) {
            if (ImGui::Button("Взять всё [T]"))
                req = {InvUiRequest::Kind::TakeAll, 0, EquipSlot::None};
            if (winW >= 540.0f) ImGui::SameLine();
        }
        ImGui::TextColored(
            crt::kPhosphorDim,
            "Tab сторона | Enter взять/положить 1 (+Shift стек) | I/Esc выход");
    } else {
        ImGui::TextColored(
            crt::kPhosphorDim,
            "[ЛКМ/E] Левая рука  |  [ПКМ/Q] Правая  |  [U] Использовать  |  "
            "[R] Починить  |  [G] Бросить  |  [I/Esc] Закрыть");
    }
    ImGui::PopTextWrapPos();

    ImGui::End();
    return req;
}

} // namespace giga
