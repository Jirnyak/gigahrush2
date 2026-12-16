#include "render/inventory_ui.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"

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
                             bool /*shortBadge*/) {
    if (!eq || invSlot < 0 || invSlot >= kInvSlots) return nullptr;
    if (game::equip_cell(*eq, game::hand_slot(false)) == invSlot) return "ЛКМ";
    if (game::equip_cell(*eq, game::hand_slot(true)) == invSlot) return "ПКМ";
    for (std::size_t r = 0; r < game::kPersonSlots; ++r) {
        const EquipSlot slot = game::slot_of_row(r);
        if (game::equip_cell(*eq, slot) == invSlot) {
            switch (game::slot_role(slot)) {
                case game::FormRole::Sense:  return "ГОЛ";
                case game::FormRole::Core:  return "ПОЯС";
                case game::FormRole::Rigid: return "ТЕЛО";
                case game::FormRole::Support:   return "НОГИ";
                default:                    return "ЭКИП";
            }
        }
    }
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
            switch (game::slot_role(slot)) {
                case game::FormRole::Sense:   return "голова";
                case game::FormRole::Core:    return "пояс (артефакт)";
                case game::FormRole::Rigid:   return "тело";
                case game::FormRole::Support: return "ноги";
                default:                      return "снаряжение";
            }
        }
    }
    return nullptr;
}

const char* equip_role_label(game::FormRole role) {
    switch (role) {
        case game::FormRole::Grasp:   return "рука (ЛКМ / ПКМ)";
        case game::FormRole::Rigid:   return "тело";
        case game::FormRole::Sense:   return "голова";
        case game::FormRole::Core:    return "пояс (артефакт)";
        case game::FormRole::Support: return "ноги";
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

const char* quantity_label_ru(game::Quantity q);
void format_cond_ru(game::CondId cid, char* out, std::size_t cap);

bool effect_is_penalty(const game::EffectDef& ef) {
    if (ef.op == game::EffectOp::Root) return true;
    if (ef.op == game::EffectOp::Bar) return ef.value < 0.0f;
    const float delta =
        (ef.op == game::EffectOp::Inv)
            ? (1.0f / (1.0f + ef.value) - 1.0f)
            : ef.value;
    switch (ef.quantity) {
        case game::Quantity::Spread:
        case game::Quantity::Cooldown:
        case game::Quantity::Heavycooldown:
        case game::Quantity::Upkeep:
            return delta > 0.0001f;
        default:
            return delta < -0.0001f;
    }
}

bool format_effect_line_ru(game::EffectId fx, char* out, std::size_t cap) {
    if (!out || cap == 0u || fx >= game::kEffectCount) return false;
    out[0] = '\0';
    const game::EffectDef& ef = game::kEffectTable[fx];
    char condTxt[64] = {};
    if (ef.when < game::kCondCount) format_cond_ru(ef.when, condTxt, sizeof condTxt);
    if (ef.op == game::EffectOp::Bar) {
        const char* qn = bar_quantity_name(ef.quantity);
        if (!qn) return false;
        if (condTxt[0])
            std::snprintf(out, cap, "%s %+.0f (%s)", qn, static_cast<double>(ef.value), condTxt);
        else
            std::snprintf(out, cap, "%s %+.0f", qn, static_cast<double>(ef.value));
        return true;
    }
    if (ef.op == game::EffectOp::Root) {
        const double sec = static_cast<double>(ef.durTicks) *
                           static_cast<double>(kSimStepMs) * 0.001;
        std::snprintf(out, cap, "Обездвиживание (%.1f с)", sec);
        return true;
    }
    const double pct = static_cast<double>(
        ef.op == game::EffectOp::Inv
            ? (1.0f / (1.0f + ef.value) - 1.0f) * 100.0f
            : ef.value * 100.0f);
    const char* qn = quantity_label_ru(ef.quantity);
    if (ef.durTicks > 0u) {
        const double sec = static_cast<double>(ef.durTicks) *
                           static_cast<double>(kSimStepMs) * 0.001;
        if (condTxt[0])
            std::snprintf(out, cap, "%s %+.0f%% (%.0f с, %s)", qn, pct, sec, condTxt);
        else
            std::snprintf(out, cap, "%s %+.0f%% (%.0f с)", qn, pct, sec);
    } else if (condTxt[0]) {
        std::snprintf(out, cap, "%s %+.0f%% (%s)", qn, pct, condTxt);
    } else {
        std::snprintf(out, cap, "%s %+.0f%%", qn, pct);
    }
    return true;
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

struct ItemBadges {
    bool contraband = false;
    bool science = false;
    bool gift = false;
};

bool str_has_ci(const char* hay, const char* needle) {
    if (!hay || !needle || !*needle) return false;
    return std::strstr(hay, needle) != nullptr;
}

const char* item_id_str(ItemId id) {
    if (!game::item_valid(id)) return "";
    const std::size_t idx = static_cast<std::size_t>(game::item_row(id)) - 1u;
    return idx < game::kItemIdStrs.size() ? game::kItemIdStrs[idx] : "";
}

ItemBadges classify_item_badges(ItemId id) {
    ItemBadges b{};
    if (!game::item_valid(id)) return b;
    const game::ItemDef& d = game::item_def(id);
    const char* s = item_id_str(id);
    if (d.equipRole == game::FormRole::Core ||
        str_has_ci(s, "seam_") || str_has_ci(s, "veretar_lens") ||
        str_has_ci(s, "copper_anchor") || str_has_ci(s, "void_spike") ||
        str_has_ci(s, "bottled_voice") || str_has_ci(s, "strange_clot") ||
        str_has_ci(s, "siren_shard") || str_has_ci(s, "artifact") ||
        str_has_ci(s, "dar_")) {
        b.gift = true;
    }
    if (str_has_ci(s, "sample") || str_has_ci(s, "blue_glow") ||
        str_has_ci(s, "slime_motor") || str_has_ci(s, "slime_sense") ||
        str_has_ci(s, "slime_calcified") || str_has_ci(s, "sterile_swab") ||
        str_has_ci(s, "veretar_sand") || str_has_ci(s, "spore_print") ||
        str_has_ci(s, "detector") || str_has_ci(s, "dosimeter") ||
        str_has_ci(s, "bau69") || str_has_ci(s, "ato41")) {
        b.science = true;
    }
    if (str_has_ci(s, "forged") || str_has_ci(s, "stolen") ||
        str_has_ci(s, "black_market") || str_has_ci(s, "contraband") ||
        str_has_ci(s, "scrubbed") || str_has_ci(s, "braga") ||
        str_has_ci(s, "samogon") || str_has_ci(s, "knuckles") ||
        str_has_ci(s, "shark_scale") || str_has_ci(s, "failsafe_charge")) {
        b.contraband = true;
    }
    return b;
}

int item_rarity_tier(ItemId id, const ItemBadges& badges) {
    if (!game::item_valid(id)) return 0;
    if (badges.gift) return 3;
    const std::int32_t v = game::item_def(id).value;
    if (v >= 15000) return 3;
    if (v >= 2000) return 2;
    if (v >= 350 || badges.science) return 1;
    return 0;
}

ImU32 rarity_tint_bg(int tier) {
    switch (tier) {
        case 3: return IM_COL32(42, 16, 56, 210);
        case 2: return IM_COL32(36, 28, 8, 205);
        case 1: return IM_COL32(8, 30, 32, 205);
        default: return crt::kCellBgU32;
    }
}

ImU32 rarity_accent_col(int tier) {
    switch (tier) {
        case 3: return IM_COL32(204, 118, 255, 255);
        case 2: return IM_COL32(246, 202, 74, 255);
        case 1: return IM_COL32(88, 224, 212, 255);
        default: return crt::kPhosphorDimU32;
    }
}

enum class ItemGlyphKind : std::uint8_t {
    Pistol,
    AssaultRifle,
    Shotgun,
    SniperHeavy,
    Grenade,
    MeleeAxe,
    MeleeCrowbar,
    MeleeBlade,
    ArmorVest,
    GasMaskHelmet,
    Artifact,
    Medkit,
    Syringe,
    BandagePills,
    FoodCan,
    FoodBread,
    DrinkBottle,
    AmmoBox,
    Key,
    Document,
    Tool,
    Money,
    SampleVial,
    Component
};

ItemGlyphKind classify_glyph(ItemId id, const ItemBadges& badges) {
    if (!game::item_valid(id)) return ItemGlyphKind::Component;
    const game::ItemDef& d = game::item_def(id);
    const char* s = item_id_str(id);

    if (badges.gift) return ItemGlyphKind::Artifact;
    if (d.parPct == 100u && d.value > 0) return ItemGlyphKind::Money;

    if (d.equipRole == game::FormRole::Sense || str_has_ci(s, "gasmask") ||
        str_has_ci(s, "helmet") || str_has_ci(s, "ip4") || str_has_ci(s, "respirator") ||
        str_has_ci(s, "ushanka") || str_has_ci(s, "mask")) {
        return ItemGlyphKind::GasMaskHelmet;
    }
    if (d.equipRole == game::FormRole::Rigid || str_has_ci(s, "armor") ||
        str_has_ci(s, "vest") || str_has_ci(s, "robe") || str_has_ci(s, "suit") ||
        str_has_ci(s, "jacket")) {
        return ItemGlyphKind::ArmorVest;
    }

    if (const game::RangedDef* r = game::ranged_for_item(id)) {
        if (game::ranged_is_thrown(id) || str_has_ci(s, "grenade") ||
            str_has_ci(s, "charge") || str_has_ci(s, "mine")) {
            return ItemGlyphKind::Grenade;
        }
        if (r->pellets > 1u || str_has_ci(s, "shotgun") || str_has_ci(s, "toz") ||
            str_has_ci(s, "chizh")) {
            return ItemGlyphKind::Shotgun;
        }
        if (str_has_ci(s, "pistol") || str_has_ci(s, "makarov") || str_has_ci(s, "tt_") ||
            str_has_ci(s, "nagant") || str_has_ci(s, "revolver") ||
            game::item_carry(id) == game::PoseId::PistolReady) {
            return ItemGlyphKind::Pistol;
        }
        if (str_has_ci(s, "svt") || str_has_ci(s, "rifle") || str_has_ci(s, "sniper") ||
            str_has_ci(s, "bau") || str_has_ci(s, "ato") || str_has_ci(s, "flamer") ||
            str_has_ci(s, "foam") || str_has_ci(s, "agnia") || str_has_ci(s, "roks") ||
            r->cooldownMs >= 750u) {
            return ItemGlyphKind::SniperHeavy;
        }
        return ItemGlyphKind::AssaultRifle;
    }

    if (game::melee_for_item(id) != nullptr ||
        d.category == static_cast<std::uint8_t>(game::ItemCategory::Weapon)) {
        if (str_has_ci(s, "axe") || str_has_ci(s, "hammer") || str_has_ci(s, "sledge") ||
            str_has_ci(s, "shovel") || str_has_ci(s, "pick")) {
            return ItemGlyphKind::MeleeAxe;
        }
        if (str_has_ci(s, "knife") || str_has_ci(s, "bayonet") || str_has_ci(s, "blade") ||
            str_has_ci(s, "shiv") || str_has_ci(s, "machete")) {
            return ItemGlyphKind::MeleeBlade;
        }
        return ItemGlyphKind::MeleeCrowbar;
    }

    const auto cat = static_cast<game::ItemCategory>(d.category);
    if (cat == game::ItemCategory::Medicine) {
        if (str_has_ci(s, "kit") || str_has_ci(s, "medkit") || str_has_ci(s, "sanitary") ||
            str_has_ci(s, "aid"))
            return ItemGlyphKind::Medkit;
        if (str_has_ci(s, "syringe") || str_has_ci(s, "inhaler") || str_has_ci(s, "stim") ||
            str_has_ci(s, "inject") || str_has_ci(s, "ampoule"))
            return ItemGlyphKind::Syringe;
        return ItemGlyphKind::BandagePills;
    }
    if (cat == game::ItemCategory::Food) {
        if (str_has_ci(s, "can") || str_has_ci(s, "stew") || str_has_ci(s, "ration") ||
            str_has_ci(s, "tin"))
            return ItemGlyphKind::FoodCan;
        return ItemGlyphKind::FoodBread;
    }
    if (cat == game::ItemCategory::Drink) return ItemGlyphKind::DrinkBottle;
    if (cat == game::ItemCategory::Ammo) {
        if (str_has_ci(s, "vog") || str_has_ci(s, "foam")) return ItemGlyphKind::Grenade;
        return ItemGlyphKind::AmmoBox;
    }
    if (cat == game::ItemCategory::Key || str_has_ci(s, "_key")) return ItemGlyphKind::Key;
    if (cat == game::ItemCategory::Note || game::item_is_document(id) ||
        game::craft_source_for_item(id) != game::kCraftSourceCount ||
        str_has_ci(s, "coupon") || str_has_ci(s, "ticket")) {
        if (str_has_ci(s, "coupon")) return ItemGlyphKind::Money;
        return ItemGlyphKind::Document;
    }
    if (cat == game::ItemCategory::Tool || game::item_lights(id)) return ItemGlyphKind::Tool;
    if (badges.science || str_has_ci(s, "vial") || str_has_ci(s, "acid") ||
        str_has_ci(s, "alcohol") || str_has_ci(s, "spirit") || str_has_ci(s, "syringe")) {
        return ItemGlyphKind::SampleVial;
    }
    if (str_has_ci(s, "bottle")) return ItemGlyphKind::DrinkBottle;
    return ItemGlyphKind::Component;
}

void draw_item_glyph(ImDrawList* dl, ImVec2 a, ImVec2 b, ItemId id,
                     const ItemBadges& badges, ImU32 col) {
    const float w = b.x - a.x;
    const float h = b.y - a.y;
    const float s = std::min(w, h);
    const float ox = a.x + (w - s) * 0.5f;
    const float oy = a.y + (h - s) * 0.5f;
    auto px = [&](float fx, float fy) { return ImVec2(ox + fx * s, oy + fy * s); };
    const float lw = std::max(1.25f, s * 0.042f);
    const ImU32 fillSoft = (col & 0x00FFFFFFu) | 0x44000000u;
    const ImU32 fillMid = (col & 0x00FFFFFFu) | 0x88000000u;

    switch (classify_glyph(id, badges)) {
        case ItemGlyphKind::Pistol: {
            dl->AddRectFilled(px(0.20f, 0.28f), px(0.84f, 0.44f), fillMid, 1.0f);
            dl->AddRect(px(0.20f, 0.28f), px(0.84f, 0.44f), col, 1.0f, 0, lw);
            dl->AddLine(px(0.84f, 0.34f), px(0.92f, 0.34f), col, lw * 1.2f);
            const ImVec2 grip[4] = {px(0.22f, 0.44f), px(0.42f, 0.44f),
                                    px(0.34f, 0.82f), px(0.16f, 0.80f)};
            dl->AddConvexPolyFilled(grip, 4, fillSoft);
            dl->AddPolyline(grip, 4, col, ImDrawFlags_Closed, lw);
            dl->AddRect(px(0.42f, 0.44f), px(0.56f, 0.58f), col, 0.0f, 0, lw * 0.8f);
            dl->AddLine(px(0.48f, 0.46f), px(0.46f, 0.54f), col, lw * 0.8f);
            break;
        }
        case ItemGlyphKind::AssaultRifle: {
            dl->AddLine(px(0.10f, 0.60f), px(0.30f, 0.48f), col, lw * 2.0f);
            dl->AddRectFilled(px(0.28f, 0.40f), px(0.68f, 0.54f), fillMid);
            dl->AddRect(px(0.28f, 0.40f), px(0.68f, 0.54f), col, 0.0f, 0, lw);
            dl->AddLine(px(0.68f, 0.45f), px(0.94f, 0.45f), col, lw * 1.3f);
            dl->AddLine(px(0.88f, 0.45f), px(0.88f, 0.36f), col, lw);
            const ImVec2 mag[4] = {px(0.50f, 0.54f), px(0.60f, 0.54f),
                                   px(0.67f, 0.82f), px(0.56f, 0.84f)};
            dl->AddConvexPolyFilled(mag, 4, fillSoft);
            dl->AddPolyline(mag, 4, col, ImDrawFlags_Closed, lw);
            dl->AddLine(px(0.34f, 0.54f), px(0.30f, 0.72f), col, lw * 1.4f);
            break;
        }
        case ItemGlyphKind::Shotgun: {
            dl->AddLine(px(0.10f, 0.68f), px(0.36f, 0.50f), col, lw * 2.2f);
            dl->AddLine(px(0.34f, 0.46f), px(0.92f, 0.34f), col, lw * 1.6f);
            dl->AddLine(px(0.38f, 0.52f), px(0.88f, 0.42f), col, lw * 1.1f);
            dl->AddRectFilled(px(0.50f, 0.44f), px(0.72f, 0.52f), fillMid);
            dl->AddRect(px(0.50f, 0.44f), px(0.72f, 0.52f), col, 0.0f, 0, lw);
            break;
        }
        case ItemGlyphKind::SniperHeavy: {
            dl->AddRectFilled(px(0.10f, 0.50f), px(0.32f, 0.62f), fillSoft);
            dl->AddRect(px(0.10f, 0.50f), px(0.32f, 0.62f), col, 0.0f, 0, lw);
            dl->AddRectFilled(px(0.32f, 0.44f), px(0.66f, 0.56f), fillMid);
            dl->AddRect(px(0.32f, 0.44f), px(0.66f, 0.56f), col, 0.0f, 0, lw);
            dl->AddLine(px(0.66f, 0.48f), px(0.96f, 0.48f), col, lw * 1.4f);
            dl->AddRectFilled(px(0.38f, 0.28f), px(0.62f, 0.37f), fillMid, 1.5f);
            dl->AddRect(px(0.38f, 0.28f), px(0.62f, 0.37f), col, 1.5f, 0, lw);
            dl->AddLine(px(0.44f, 0.37f), px(0.44f, 0.44f), col, lw);
            dl->AddLine(px(0.56f, 0.37f), px(0.56f, 0.44f), col, lw);
            dl->AddLine(px(0.76f, 0.50f), px(0.84f, 0.72f), col, lw);
            break;
        }
        case ItemGlyphKind::Grenade: {
            dl->AddCircleFilled(px(0.50f, 0.60f), s * 0.24f, fillMid, 12);
            dl->AddCircle(px(0.50f, 0.60f), s * 0.24f, col, 12, lw);
            dl->AddLine(px(0.30f, 0.60f), px(0.70f, 0.60f), col, lw * 0.8f);
            dl->AddLine(px(0.50f, 0.36f), px(0.50f, 0.84f), col, lw * 0.8f);
            dl->AddRectFilled(px(0.42f, 0.24f), px(0.58f, 0.36f), fillSoft);
            dl->AddRect(px(0.42f, 0.24f), px(0.58f, 0.36f), col, 0.0f, 0, lw);
            dl->AddCircle(px(0.68f, 0.26f), s * 0.08f, col, 10, lw);
            dl->AddLine(px(0.58f, 0.28f), px(0.62f, 0.28f), col, lw);
            break;
        }
        case ItemGlyphKind::MeleeAxe: {
            dl->AddLine(px(0.22f, 0.84f), px(0.68f, 0.22f), col, lw * 1.8f);
            const ImVec2 head[4] = {px(0.54f, 0.24f), px(0.82f, 0.30f),
                                    px(0.76f, 0.56f), px(0.48f, 0.42f)};
            dl->AddConvexPolyFilled(head, 4, fillMid);
            dl->AddPolyline(head, 4, col, ImDrawFlags_Closed, lw);
            break;
        }
        case ItemGlyphKind::MeleeBlade: {
            const ImVec2 blade[3] = {px(0.38f, 0.56f), px(0.84f, 0.16f), px(0.48f, 0.64f)};
            dl->AddConvexPolyFilled(blade, 3, fillMid);
            dl->AddPolyline(blade, 3, col, ImDrawFlags_Closed, lw);
            dl->AddLine(px(0.30f, 0.52f), px(0.52f, 0.72f), col, lw * 1.4f);
            dl->AddLine(px(0.38f, 0.62f), px(0.20f, 0.82f), col, lw * 2.0f);
            break;
        }
        case ItemGlyphKind::MeleeCrowbar: {
            dl->AddLine(px(0.20f, 0.82f), px(0.72f, 0.28f), col, lw * 1.8f);
            dl->AddLine(px(0.72f, 0.28f), px(0.84f, 0.26f), col, lw * 1.5f);
            dl->AddLine(px(0.84f, 0.26f), px(0.86f, 0.40f), col, lw * 1.3f);
            dl->AddLine(px(0.20f, 0.82f), px(0.14f, 0.86f), col, lw * 1.5f);
            break;
        }
        case ItemGlyphKind::ArmorVest: {
            const ImVec2 vest[8] = {
                px(0.26f, 0.20f), px(0.40f, 0.20f), px(0.50f, 0.32f),
                px(0.60f, 0.20f), px(0.74f, 0.20f), px(0.80f, 0.82f),
                px(0.20f, 0.82f), px(0.26f, 0.20f)};
            dl->AddConvexPolyFilled(vest, 7, fillSoft);
            dl->AddPolyline(vest, 7, col, ImDrawFlags_Closed, lw);
            dl->AddRectFilled(px(0.32f, 0.40f), px(0.68f, 0.66f), fillMid);
            dl->AddRect(px(0.32f, 0.40f), px(0.68f, 0.66f), col, 0.0f, 0, lw * 0.9f);
            dl->AddLine(px(0.32f, 0.53f), px(0.68f, 0.53f), col, lw * 0.8f);
            break;
        }
        case ItemGlyphKind::GasMaskHelmet: {
            dl->AddCircleFilled(px(0.50f, 0.46f), s * 0.28f, fillSoft, 14);
            dl->AddCircle(px(0.50f, 0.46f), s * 0.28f, col, 14, lw);
            dl->AddCircleFilled(px(0.38f, 0.44f), s * 0.09f, fillMid, 10);
            dl->AddCircle(px(0.38f, 0.44f), s * 0.09f, col, 10, lw);
            dl->AddCircleFilled(px(0.62f, 0.44f), s * 0.09f, fillMid, 10);
            dl->AddCircle(px(0.62f, 0.44f), s * 0.09f, col, 10, lw);
            dl->AddRectFilled(px(0.40f, 0.66f), px(0.60f, 0.86f), fillMid, 2.0f);
            dl->AddRect(px(0.40f, 0.66f), px(0.60f, 0.86f), col, 2.0f, 0, lw);
            break;
        }
        case ItemGlyphKind::Artifact: {
            const ImVec2 gem[4] = {px(0.50f, 0.14f), px(0.82f, 0.50f),
                                   px(0.50f, 0.86f), px(0.18f, 0.50f)};
            dl->AddConvexPolyFilled(gem, 4, fillMid);
            dl->AddPolyline(gem, 4, col, ImDrawFlags_Closed, lw * 1.2f);
            dl->AddCircle(px(0.50f, 0.50f), s * 0.14f, col, 12, lw);
            dl->AddLine(px(0.50f, 0.14f), px(0.50f, 0.36f), col, lw * 0.8f);
            dl->AddLine(px(0.50f, 0.64f), px(0.50f, 0.86f), col, lw * 0.8f);
            break;
        }
        case ItemGlyphKind::Medkit: {
            dl->AddRectFilled(px(0.18f, 0.30f), px(0.82f, 0.80f), fillSoft, 2.0f);
            dl->AddRect(px(0.18f, 0.30f), px(0.82f, 0.80f), col, 2.0f, 0, lw);
            dl->AddRect(px(0.38f, 0.18f), px(0.62f, 0.30f), col, 1.0f, 0, lw);
            dl->AddRectFilled(px(0.44f, 0.40f), px(0.56f, 0.70f), col);
            dl->AddRectFilled(px(0.35f, 0.49f), px(0.65f, 0.61f), col);
            break;
        }
        case ItemGlyphKind::Syringe: {
            dl->AddLine(px(0.76f, 0.24f), px(0.90f, 0.10f), col, lw);
            dl->AddLine(px(0.30f, 0.70f), px(0.74f, 0.26f), col, lw * 3.0f);
            dl->AddLine(px(0.24f, 0.62f), px(0.38f, 0.76f), col, lw * 1.4f);
            dl->AddLine(px(0.28f, 0.72f), px(0.16f, 0.84f), col, lw * 1.4f);
            dl->AddLine(px(0.12f, 0.78f), px(0.22f, 0.88f), col, lw * 1.4f);
            break;
        }
        case ItemGlyphKind::BandagePills: {
            dl->AddCircleFilled(px(0.42f, 0.50f), s * 0.22f, fillSoft, 12);
            dl->AddCircle(px(0.42f, 0.50f), s * 0.22f, col, 12, lw);
            dl->AddCircle(px(0.42f, 0.50f), s * 0.08f, col, 8, lw);
            dl->AddRectFilled(px(0.42f, 0.60f), px(0.84f, 0.74f), fillMid);
            dl->AddRect(px(0.42f, 0.60f), px(0.84f, 0.74f), col, 0.0f, 0, lw);
            break;
        }
        case ItemGlyphKind::FoodCan: {
            dl->AddRectFilled(px(0.24f, 0.28f), px(0.76f, 0.80f), fillSoft, 2.0f);
            dl->AddRect(px(0.24f, 0.28f), px(0.76f, 0.80f), col, 2.0f, 0, lw);
            dl->AddLine(px(0.24f, 0.42f), px(0.76f, 0.42f), col, lw * 0.9f);
            dl->AddLine(px(0.24f, 0.66f), px(0.76f, 0.66f), col, lw * 0.9f);
            dl->AddRectFilled(px(0.34f, 0.48f), px(0.66f, 0.60f), fillMid);
            dl->AddLine(px(0.42f, 0.20f), px(0.64f, 0.28f), col, lw);
            break;
        }
        case ItemGlyphKind::FoodBread: {
            dl->AddRectFilled(px(0.18f, 0.36f), px(0.82f, 0.76f), fillSoft, s * 0.14f);
            dl->AddRect(px(0.18f, 0.36f), px(0.82f, 0.76f), col, s * 0.14f, 0, lw);
            dl->AddLine(px(0.34f, 0.40f), px(0.42f, 0.56f), col, lw);
            dl->AddLine(px(0.50f, 0.40f), px(0.58f, 0.56f), col, lw);
            dl->AddLine(px(0.66f, 0.40f), px(0.72f, 0.56f), col, lw);
            break;
        }
        case ItemGlyphKind::DrinkBottle: {
            dl->AddRectFilled(px(0.32f, 0.38f), px(0.68f, 0.84f), fillSoft, 3.0f);
            dl->AddRectFilled(px(0.34f, 0.56f), px(0.66f, 0.82f), fillMid, 2.0f);
            dl->AddRect(px(0.32f, 0.38f), px(0.68f, 0.84f), col, 3.0f, 0, lw);
            dl->AddRect(px(0.42f, 0.16f), px(0.58f, 0.38f), col, 1.0f, 0, lw);
            dl->AddLine(px(0.39f, 0.16f), px(0.61f, 0.16f), col, lw * 1.3f);
            break;
        }
        case ItemGlyphKind::AmmoBox: {
            for (int i = 0; i < 3; ++i) {
                const float x0 = 0.20f + static_cast<float>(i) * 0.22f;
                const float x1 = x0 + 0.14f;
                dl->AddRectFilled(px(x0, 0.40f), px(x1, 0.82f), fillMid);
                dl->AddRect(px(x0, 0.40f), px(x1, 0.82f), col, 0.0f, 0, lw);
                dl->AddTriangleFilled(px(x0, 0.40f), px((x0 + x1) * 0.5f, 0.18f),
                                      px(x1, 0.40f), col);
            }
            break;
        }
        case ItemGlyphKind::Key: {
            dl->AddCircle(px(0.32f, 0.34f), s * 0.16f, col, 12, lw * 1.2f);
            dl->AddCircle(px(0.32f, 0.34f), s * 0.06f, col, 8, lw * 0.8f);
            dl->AddLine(px(0.44f, 0.46f), px(0.82f, 0.82f), col, lw * 1.5f);
            dl->AddLine(px(0.66f, 0.66f), px(0.76f, 0.56f), col, lw * 1.3f);
            dl->AddLine(px(0.76f, 0.76f), px(0.86f, 0.66f), col, lw * 1.3f);
            break;
        }
        case ItemGlyphKind::Document: {
            const ImVec2 pg[5] = {px(0.24f, 0.16f), px(0.62f, 0.16f),
                                  px(0.76f, 0.30f), px(0.76f, 0.84f),
                                  px(0.24f, 0.84f)};
            dl->AddConvexPolyFilled(pg, 5, fillSoft);
            dl->AddPolyline(pg, 5, col, ImDrawFlags_Closed, lw);
            dl->AddLine(px(0.62f, 0.16f), px(0.62f, 0.30f), col, lw * 0.9f);
            dl->AddLine(px(0.62f, 0.30f), px(0.76f, 0.30f), col, lw * 0.9f);
            dl->AddLine(px(0.32f, 0.42f), px(0.68f, 0.42f), col, lw * 0.85f);
            dl->AddLine(px(0.32f, 0.54f), px(0.66f, 0.54f), col, lw * 0.85f);
            dl->AddLine(px(0.32f, 0.66f), px(0.56f, 0.66f), col, lw * 0.85f);
            dl->AddCircle(px(0.64f, 0.72f), s * 0.06f, col, 8, lw * 0.9f);
            break;
        }
        case ItemGlyphKind::Tool: {
            dl->AddLine(px(0.22f, 0.78f), px(0.66f, 0.34f), col, lw * 2.0f);
            dl->AddCircle(px(0.72f, 0.28f), s * 0.16f, col, 12, lw * 1.2f);
            dl->AddRectFilled(px(0.72f, 0.14f), px(0.88f, 0.28f), crt::kCellBgU32);
            dl->AddCircle(px(0.22f, 0.78f), s * 0.08f, col, 8, lw);
            break;
        }
        case ItemGlyphKind::Money: {
            dl->AddRectFilled(px(0.16f, 0.30f), px(0.84f, 0.72f), fillSoft, 1.5f);
            dl->AddRect(px(0.16f, 0.30f), px(0.84f, 0.72f), col, 1.5f, 0, lw);
            dl->AddRectFilled(px(0.42f, 0.30f), px(0.58f, 0.72f), fillMid);
            dl->AddRect(px(0.42f, 0.30f), px(0.58f, 0.72f), col, 0.0f, 0, lw * 0.9f);
            dl->AddCircle(px(0.28f, 0.51f), s * 0.06f, col, 8, lw * 0.85f);
            dl->AddCircle(px(0.72f, 0.51f), s * 0.06f, col, 8, lw * 0.85f);
            break;
        }
        case ItemGlyphKind::SampleVial: {
            dl->AddRect(px(0.42f, 0.16f), px(0.58f, 0.28f), col, 0.0f, 0, lw);
            const ImVec2 flask[4] = {px(0.42f, 0.28f), px(0.58f, 0.28f),
                                     px(0.76f, 0.82f), px(0.24f, 0.82f)};
            dl->AddConvexPolyFilled(flask, 4, fillSoft);
            const ImVec2 liq[4] = {px(0.34f, 0.56f), px(0.66f, 0.56f),
                                   px(0.74f, 0.80f), px(0.26f, 0.80f)};
            dl->AddConvexPolyFilled(liq, 4, fillMid);
            dl->AddPolyline(flask, 4, col, ImDrawFlags_Closed, lw);
            break;
        }
        case ItemGlyphKind::Component: {
            dl->AddRectFilled(px(0.26f, 0.26f), px(0.74f, 0.74f), fillSoft, 1.5f);
            dl->AddRect(px(0.26f, 0.26f), px(0.74f, 0.74f), col, 1.5f, 0, lw);
            dl->AddRectFilled(px(0.38f, 0.38f), px(0.62f, 0.62f), fillMid);
            for (int i = 0; i < 3; ++i) {
                const float f = 0.34f + static_cast<float>(i) * 0.16f;
                dl->AddLine(px(f, 0.16f), px(f, 0.26f), col, lw * 0.9f);
                dl->AddLine(px(f, 0.74f), px(f, 0.84f), col, lw * 0.9f);
                dl->AddLine(px(0.16f, f), px(0.26f, f), col, lw * 0.9f);
                dl->AddLine(px(0.74f, f), px(0.84f, f), col, lw * 0.9f);
            }
            break;
        }
    }
}

void draw_item_badges_inline(const ItemBadges& b) {
    if (!b.contraband && !b.science && !b.gift) return;
    bool any = false;
    if (b.gift) {
        ImGui::TextColored(ImVec4(0.84f, 0.52f, 1.0f, 1.0f), "[ДАР ШВА]");
        any = true;
    }
    if (b.science) {
        if (any) ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.35f, 0.88f, 0.92f, 1.0f), "[НАУКА]");
        any = true;
    }
    if (b.contraband) {
        if (any) ImGui::SameLine();
        ImGui::TextColored(crt::kAmber, "[КОНТРАБАНДА]");
    }
}

int item_total_resist(ItemId id, std::uint16_t rawCharge) {
    if (!game::item_valid(id)) return 0;
    const game::ItemDef& d = game::item_def(id);
    const std::uint8_t cond = game::wear255(id, rawCharge);
    int sum = 0;
    for (std::size_t c = 0; c < game::kItemResistChannels; ++c)
        sum += game::wear_resist_scale(d.resist[c], cond);
    return sum;
}

void draw_equip_comparison(const ItemSlot& hovered, const game::Inventory& ownInv,
                           const game::Equipped* eq, int hoveredSlot, bool isOwn) {
    if (!eq || !game::item_valid(hovered.item)) return;
    const game::ItemDef& hd = game::item_def(hovered.item);
    if (hd.equipRole == game::kNoEquipRole) return;

    int cmpIdx = -1;
    if (hd.equipRole == game::FormRole::Grasp) {
        cmpIdx = game::equipped_index(ownInv, *eq, game::hand_slot(false));
        if (cmpIdx < 0 || (isOwn && cmpIdx == hoveredSlot))
            cmpIdx = game::equipped_index(ownInv, *eq, game::hand_slot(true));
    } else {
        cmpIdx = game::equipped_index(ownInv, *eq, game::role_slot(hd.equipRole));
    }
    if (cmpIdx < 0 || cmpIdx >= kInvSlots || (isOwn && cmpIdx == hoveredSlot)) return;

    const ItemSlot& cur = ownInv.slots[cmpIdx];
    if (!game::item_valid(cur.item) || cur.count == 0u) return;

    ImGui::Separator();
    ImGui::TextColored(crt::kPhosphorDim, "Сравнение с надетым: %s",
                       game::item_name(cur.item));

    const game::RangedDef* hr = game::ranged_for_item(hovered.item);
    const game::RangedDef* cr = game::ranged_for_item(cur.item);
    const game::MeleeDef* hm = game::melee_for_item(hovered.item);
    const game::MeleeDef* cm = game::melee_for_item(cur.item);
    if (hr || cr || hm || cm) {
        const float hdps = hr ? game::ranged_dps(*hr)
                              : (hm && hm->cooldownMs > 0u
                                     ? static_cast<float>(hm->dmg) * 1000.0f /
                                           static_cast<float>(hm->cooldownMs)
                                     : 0.0f);
        const float cdps = cr ? game::ranged_dps(*cr)
                              : (cm && cm->cooldownMs > 0u
                                     ? static_cast<float>(cm->dmg) * 1000.0f /
                                           static_cast<float>(cm->cooldownMs)
                                     : 0.0f);
        const float diff = hdps - cdps;
        if (std::fabs(diff) >= 0.5f) {
            ImGui::TextColored(diff > 0.0f ? crt::kPhosphor : crt::kDanger,
                               "  Урон/с: %.1f (%+.1f)",
                               static_cast<double>(hdps), static_cast<double>(diff));
        }
    }

    const int hRes = item_total_resist(hovered.item, hovered.charge);
    const int cRes = item_total_resist(cur.item, cur.charge);
    if (hRes > 0 || cRes > 0) {
        const int rdiff = hRes - cRes;
        ImGui::TextColored(rdiff >= 0 ? crt::kPhosphor : crt::kDanger,
                           "  Сумм. защита: %d%% (%+d%%)", hRes, rdiff);
    }

    const int massDiffG =
        static_cast<int>(hd.massG) - static_cast<int>(game::item_def(cur.item).massG);
    if (massDiffG != 0) {
        ImGui::TextColored(massDiffG < 0 ? crt::kPhosphor : crt::kAmber,
                           "  Масса: %+.2f кг",
                           static_cast<double>(massDiffG) * 0.001);
    }

    if (hd.equipRole == game::FormRole::Sense || hd.equipRole == game::FormRole::Core ||
        hd.equipRole == game::FormRole::Rigid) {
        bool curHasFx = false;
        for (const game::EffectId fx : game::item_effects(cur.item)) {
            if (fx < game::kEffectCount) {
                curHasFx = true;
                break;
            }
        }
        if (curHasFx) {
            ImGui::TextColored(crt::kPhosphorDim, "  Сейчас в слоте:");
            for (const game::EffectId fx : game::item_effects(cur.item)) {
                if (fx >= game::kEffectCount) continue;
                char ebuf[160] = {};
                if (!format_effect_line_ru(fx, ebuf, sizeof ebuf)) continue;
                const bool pen = effect_is_penalty(game::kEffectTable[fx]);
                ImGui::TextColored(pen ? crt::kDanger : crt::kPhosphor,
                                   pen ? "    - %s" : "    + %s", ebuf);
            }
        }
    }
}

struct InvDragPayload {
    bool fromOwn = true;
    std::uint8_t slot = 0;
};
constexpr const char* kInvDragType = "GH2_INV_SLOT";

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

    {
        bool hasPros = false;
        bool hasCons = false;
        for (const game::EffectId fx : game::item_effects(id)) {
            if (fx >= game::kEffectCount) continue;
            if (effect_is_penalty(game::kEffectTable[fx])) hasCons = true;
            else hasPros = true;
        }
        const bool showSplitHeaders = hasPros && hasCons;
        if (hasPros) {
            if (showSplitHeaders) {
                ImGui::TextColored(crt::kPhosphor, "ДАРЫ / ПЛЮСЫ:");
            }
            for (const game::EffectId fx : game::item_effects(id)) {
                if (fx >= game::kEffectCount) continue;
                if (effect_is_penalty(game::kEffectTable[fx])) continue;
                char ebuf[160] = {};
                if (format_effect_line_ru(fx, ebuf, sizeof ebuf)) {
                    ImGui::TextColored(crt::kPhosphor, "  + %s", ebuf);
                }
            }
        }
        if (hasCons) {
            if (showSplitHeaders) {
                ImGui::TextColored(crt::kDanger, "ЦЕНА / ШТРАФ:");
            }
            for (const game::EffectId fx : game::item_effects(id)) {
                if (fx >= game::kEffectCount) continue;
                if (!effect_is_penalty(game::kEffectTable[fx])) continue;
                char ebuf[160] = {};
                if (format_effect_line_ru(fx, ebuf, sizeof ebuf)) {
                    ImGui::TextColored(crt::kDanger, "  - %s", ebuf);
                }
            }
        }
    }

    int rPosCount = 0;
    int rNegCount = 0;
    for (std::size_t c = 0; c < game::kItemResistChannels; ++c) {
        if (d.resist[c] > 0) ++rPosCount;
        else if (d.resist[c] < 0) ++rNegCount;
    }
    if (rPosCount > 0 || rNegCount > 0) {
        const std::uint8_t cond = game::wear255(id, s.charge);
        if (rPosCount > 0) {
            char rbuf[192] = {};
            int written = std::snprintf(rbuf, sizeof rbuf, "+ Защита:");
            std::size_t pos = written > 0 ? static_cast<std::size_t>(written) : 0u;
            bool first = true;
            for (std::size_t c = 0;
                 c < game::kItemResistChannels && pos + 1u < sizeof rbuf; ++c) {
                if (d.resist[c] <= 0) continue;
                const int eff = game::wear_resist_scale(d.resist[c], cond);
                const char* chName = c < game::kDamageChannels
                                         ? game::kDamageChannelNames[c]
                                         : "?";
                const int w = std::snprintf(rbuf + pos, sizeof rbuf - pos,
                                            first ? " %s +%d%%" : ", %s +%d%%",
                                            chName, eff);
                first = false;
                if (w <= 0) break;
                const std::size_t step = static_cast<std::size_t>(w);
                if (step >= sizeof rbuf - pos) break;
                pos += step;
            }
            if (pos > 0u) ImGui::TextColored(crt::kPhosphor, "%s", rbuf);
        }
        if (rNegCount > 0) {
            char rbuf[192] = {};
            int written = std::snprintf(rbuf, sizeof rbuf, "- Уязвимость:");
            std::size_t pos = written > 0 ? static_cast<std::size_t>(written) : 0u;
            bool first = true;
            for (std::size_t c = 0;
                 c < game::kItemResistChannels && pos + 1u < sizeof rbuf; ++c) {
                if (d.resist[c] >= 0) continue;
                const char* chName = c < game::kDamageChannels
                                         ? game::kDamageChannelNames[c]
                                         : "?";
                const int w = std::snprintf(rbuf + pos, sizeof rbuf - pos,
                                            first ? " %s %d%%" : ", %s %d%%",
                                            chName, static_cast<int>(d.resist[c]));
                first = false;
                if (w <= 0) break;
                const std::size_t step = static_cast<std::size_t>(w);
                if (step >= sizeof rbuf - pos) break;
                pos += step;
            }
            if (pos > 0u) ImGui::TextColored(crt::kDanger, "%s", rbuf);
        }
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
                       const game::Equipped* eq, int slotIdx, bool isOwn,
                       bool isHeavyTop, std::uint32_t capacityG) {
    if (!game::item_valid(s.item)) return;
    const game::ItemDef& d = game::item_def(s.item);
    const ItemBadges badges = classify_item_badges(s.item);
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(360.0f);
    ImGui::TextColored(crt::kPhosphor, "%s", game::item_name(s.item));
    draw_item_badges_inline(badges);
    if (isHeavyTop && capacityG > 0u) {
        const std::uint64_t stackG =
            static_cast<std::uint64_t>(d.massG) * static_cast<std::uint64_t>(s.count);
        const double sharePct =
            (static_cast<double>(stackG) * 100.0) / static_cast<double>(capacityG);
        ImGui::TextColored(crt::kAmber,
                           "В ТОП-3 ПО ВЕСУ: %.2f кг (%.0f%% лимита)",
                           static_cast<double>(stackG) / 1000.0, sharePct);
    }
    if (isOwn && eq) {
        if (const char* eqName = equip_slot_card_name(eq, slotIdx))
            ImGui::TextColored(crt::kPhosphor, "Экипировано: %s", eqName);
    }
    draw_item_ttx(s, ownInv, true);
    draw_equip_comparison(s, ownInv, eq, slotIdx, isOwn);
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

struct CellDrawActions {
    int rmbCell = -1;
    int shiftClickCell = -1;
    bool hasDrop = false;
    InvDragPayload dropSrc{};
    int dropDst = -1;
};

void draw_cells(ImDrawList* dl, ImVec2 g0, float cell, const ItemSlot* slots,
                int count, int* sel, bool focused, bool* clickedFocus,
                const game::Equipped* eq, const char* idPrefix,
                const game::Inventory& ownInv, bool isOwn,
                const std::array<std::int8_t, 5>* hotbar,
                const bool* heavyMask, std::uint32_t capacityG,
                const std::uint16_t* qty, CellDrawActions& acts) {
    ImFont* smallFont = gpu::imgui_font_small();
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
        const ItemBadges badges = filled ? classify_item_badges(s.item) : ItemBadges{};
        const int tier = filled ? item_rarity_tier(s.item, badges) : 0;

        dl->AddRectFilled(a, b, filled ? rarity_tint_bg(tier) : crt::kCellBgU32);
        for (float y = a.y + 3.0f; y < b.y; y += 4.0f)
            dl->AddRectFilled(ImVec2(a.x, y), ImVec2(b.x, y + 1.0f),
                              crt::kScanlineU32);

        ImU32 edgeCol = filled && tier > 0 ? rarity_accent_col(tier) : crt::kCellEdgeU32;
        float edgeW = filled && tier > 0 ? 1.25f : 1.0f;
        if (selected) {
            edgeCol = crt::kPhosphorU32;
            edgeW = 2.0f;
        } else if (broken) {
            edgeCol = crt::kDangerU32;
            edgeW = 1.6f;
        } else if (emptyGun) {
            edgeCol = crt::kAmberU32;
            edgeW = 1.6f;
        } else if (equipped) {
            edgeCol = crt::kPhosphorU32;
            edgeW = 1.5f;
        }
        const bool heavyTop = isOwn && heavyMask != nullptr && heavyMask[i];
        if (heavyTop && !selected) {
            edgeCol = crt::kAmberU32;
            edgeW = 1.6f;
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
            if (ImGui::GetIO().KeyShift && filled) {
                acts.shiftClickCell = i;
            }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            *sel = i;
            *clickedFocus = true;
            acts.rmbCell = i;
        }
        if (filled && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            const InvDragPayload payload{isOwn, static_cast<std::uint8_t>(i)};
            ImGui::SetDragDropPayload(kInvDragType, &payload, sizeof(payload));
            ImGui::TextColored(crt::kPhosphor, "%s", game::item_name(s.item));
            if (s.count > 1u)
                ImGui::TextColored(crt::kAmber, "×%u", static_cast<unsigned>(s.count));
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(kInvDragType)) {
                if (pl->DataSize == sizeof(InvDragPayload)) {
                    acts.hasDrop = true;
                    std::memcpy(&acts.dropSrc, pl->Data, sizeof(InvDragPayload));
                    acts.dropDst = i;
                }
            }
            ImGui::EndDragDropTarget();
        }
        const bool hovered = filled && ImGui::IsItemHovered();

        if (!filled) continue;

        ImU32 glyphCol = tier > 0 ? rarity_accent_col(tier) : crt::kPhosphorDimU32;
        if (broken) glyphCol = crt::kDangerU32;
        else if (emptyGun) glyphCol = crt::kAmberU32;
        else if (selected || equipped) glyphCol = crt::kPhosphorU32;

        draw_item_glyph(dl, ImVec2(a.x + 5.0f, a.y + 6.0f), ImVec2(b.x - 5.0f, b.y - 10.0f),
                        s.item, badges, glyphCol);

        if (smallFont) ImGui::PushFont(smallFont);

        if (s.count > 1 || onScales > 0) {
            char cnt[16];
            if (onScales > 0)
                std::snprintf(cnt, sizeof cnt, "%u/%u",
                              static_cast<unsigned>(onScales),
                              static_cast<unsigned>(s.count));
            else
                std::snprintf(cnt, sizeof cnt, "×%u",
                              static_cast<unsigned>(s.count));
            const ImVec2 sz = ImGui::CalcTextSize(cnt);
            const float tx = std::max(a.x + 2.0f, b.x - sz.x - 2.0f);
            const float ty = b.y - sz.y - 5.0f;
            dl->AddRectFilled(ImVec2(tx - 1.0f, ty), ImVec2(b.x - 1.0f, b.y - 5.0f),
                              IM_COL32(2, 8, 3, 185));
            dl->AddText(ImVec2(tx, ty),
                        onScales > 0 ? crt::kAmberU32 : crt::kPhosphorU32, cnt);
        } else if (game::item_charge_capacity(s.item)) {
            char magBuf[16];
            const std::uint16_t mag = game::charge_of(s);
            const std::uint16_t cap = game::item_charge_max(s.item);
            std::snprintf(magBuf, sizeof magBuf, "%u/%u",
                          static_cast<unsigned>(mag), static_cast<unsigned>(cap));
            const ImVec2 sz = ImGui::CalcTextSize(magBuf);
            const float tx = std::max(a.x + 2.0f, b.x - sz.x - 2.0f);
            const float ty = b.y - sz.y - 5.0f;
            dl->AddRectFilled(ImVec2(tx - 1.0f, ty), ImVec2(b.x - 1.0f, b.y - 5.0f),
                              IM_COL32(2, 8, 3, 185));
            dl->AddText(ImVec2(tx, ty),
                        mag == 0u ? crt::kAmberU32 : crt::kPhosphorU32, magBuf);
        } else if (broken) {
            const char* btxt = "0%";
            const ImVec2 sz = ImGui::CalcTextSize(btxt);
            const float tx = std::max(a.x + 2.0f, b.x - sz.x - 2.0f);
            const float ty = b.y - sz.y - 5.0f;
            dl->AddText(ImVec2(tx, ty), crt::kDangerU32, btxt);
        }

        // Полоска магазина или прочности внизу ячейки
        if (game::item_charge_capacity(s.item)) {
            const std::uint16_t mag = game::charge_of(s);
            const std::uint16_t cap = game::item_charge_max(s.item);
            const float frac = cap > 0u ? std::clamp(static_cast<float>(mag) / static_cast<float>(cap), 0.0f, 1.0f) : 0.0f;
            const float fullW = b.x - a.x - 4.0f;
            dl->AddRectFilled(ImVec2(a.x + 2.0f, b.y - 4.0f), ImVec2(b.x - 2.0f, b.y - 1.5f),
                              IM_COL32(10, 24, 12, 220));
            const ImU32 mc = mag == 0u ? crt::kDangerU32
                           : (frac < 0.3f ? crt::kAmberU32 : crt::kPhosphorU32);
            dl->AddRectFilled(ImVec2(a.x + 2.0f, b.y - 4.0f),
                              ImVec2(a.x + 2.0f + fullW * frac, b.y - 1.5f), mc);
        } else if (const std::uint8_t w = game::wear255(s.item, s.charge);
                   game::item_durability(s.item) > 0 && w < 255) {
            const float fullW = b.x - a.x - 4.0f;
            const float barW = broken ? fullW : fullW * (static_cast<float>(w) / 255.0f);
            const ImU32 wc = w < 64 ? crt::kDangerU32
                             : (w < 128 ? crt::kAmberU32 : crt::kPhosphorDimU32);
            dl->AddRectFilled(ImVec2(a.x + 2.0f, b.y - 4.0f), ImVec2(b.x - 2.0f, b.y - 1.5f),
                              IM_COL32(10, 24, 12, 220));
            dl->AddRectFilled(ImVec2(a.x + 2.0f, b.y - 4.0f),
                              ImVec2(a.x + 2.0f + barW, b.y - 1.5f), wc);
        }

        if (heavyTop) {
            const char* htag = "ТЯЖ";
            const ImVec2 hsz = ImGui::CalcTextSize(htag);
            dl->AddRectFilled(ImVec2(b.x - hsz.x - 3.0f, a.y + 1.0f),
                              ImVec2(b.x - 1.0f, a.y + hsz.y + 2.0f),
                              IM_COL32(46, 18, 4, 215));
            dl->AddText(ImVec2(b.x - hsz.x - 2.0f, a.y + 1.0f), crt::kAmberU32, htag);
        } else if (badges.gift || badges.science || badges.contraband) {
            const char* mtag = badges.gift ? "Д" : (badges.science ? "Н" : "К");
            const ImU32 mcol = badges.gift ? IM_COL32(214, 130, 255, 255)
                             : (badges.science ? IM_COL32(88, 228, 236, 255)
                                               : crt::kAmberU32);
            const ImVec2 msz = ImGui::CalcTextSize(mtag);
            dl->AddText(ImVec2(b.x - msz.x - 2.0f, a.y + 1.0f), mcol, mtag);
        }

        // Номер ячейки быстрого пояса 1..5
        if (isOwn && hotbar != nullptr) {
            for (std::size_t hb = 0; hb < hotbar->size(); ++hb) {
                if ((*hotbar)[hb] == i) {
                    char hbBuf[8];
                    std::snprintf(hbBuf, sizeof hbBuf, "[%zu]", hb + 1u);
                    dl->AddText(ImVec2(a.x + 2.0f, b.y - ImGui::GetTextLineHeight() - 5.0f),
                                crt::kAmberU32, hbBuf);
                    break;
                }
            }
        }

        if (equipped) {
            dl->AddLine(ImVec2(a.x + 1, a.y + 7), ImVec2(a.x + 1, a.y + 1),
                        crt::kPhosphorU32, 2.0f);
            dl->AddLine(ImVec2(a.x + 1, a.y + 1), ImVec2(a.x + 7, a.y + 1),
                        crt::kPhosphorU32, 2.0f);
            if (const char* badge = equip_slot_label(eq, i, false)) {
                dl->AddRectFilled(ImVec2(a.x + 2.0f, a.y + 1.0f),
                                  ImVec2(a.x + 4.0f + ImGui::CalcTextSize(badge).x,
                                         a.y + 2.0f + ImGui::GetTextLineHeight()),
                                  IM_COL32(2, 10, 3, 200));
                dl->AddText(ImVec2(a.x + 3.0f, a.y + 1.0f), crt::kPhosphorU32, badge);
            }
        }

        if (smallFont) ImGui::PopFont();
        if (hovered) draw_cell_tooltip(s, ownInv, eq, i, isOwn, heavyTop, capacityG);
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
                    req.slot = static_cast<std::uint16_t>(a);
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
                        req.slot = static_cast<std::uint16_t>(p);
                    }
                }
                for (const game::EffectId eid : pd.effects) {
                    if (eid >= game::kEffectCount) continue;
                    char lineBuf[160] = {};
                    if (!format_effect_line_ru(eid, lineBuf, sizeof lineBuf)) continue;
                    const bool isPen = effect_is_penalty(game::kEffectTable[eid]);
                    if (isPen) {
                        ImGui::TextColored(crt::kDanger, "  - ЦЕНА: %s", lineBuf);
                    } else {
                        ImGui::TextColored(taken ? crt::kText : crt::kPhosphor,
                                           "  + %s", lineBuf);
                    }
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
    const float availW = std::max(280.0f, vp->WorkSize.x - 16.0f);
    const float availH = std::max(260.0f, vp->WorkSize.y - 16.0f);

    float cell = 52.0f;
    float cardW = 396.0f;
    bool stacked = false;
    float winW = availW;
    if (st.activeTab == 1 && hasSheet) {
        winW = std::clamp(vp->WorkSize.x * 0.80f, std::min(560.0f, availW),
                          std::min(980.0f, availW));
    } else {
        const float grids = static_cast<float>((twoSided ? 2 : 1) * kInvCols);
        const float fixedPad = pad * (twoSided ? 4.0f : 3.0f);
        if (grids * 48.0f + 260.0f + fixedPad > availW) {
            if (!twoSided && grids * 44.0f + 240.0f + fixedPad <= availW) {
                cell = std::clamp((availW - 280.0f - fixedPad) / grids, 44.0f, 56.0f);
                cardW = std::max(240.0f, availW - grids * cell - fixedPad);
                winW = grids * cell + cardW + fixedPad;
            } else {
                stacked = true;
                const float maxGridW = std::max(200.0f, availW - pad * 2.0f);
                cell = std::clamp(maxGridW / static_cast<float>(kInvCols), 44.0f, 54.0f);
                cardW = std::max(240.0f, availW - pad * 2.0f);
                winW = availW;
            }
        } else {
            cell = std::clamp((availW - cardW - fixedPad) / grids, 48.0f, 56.0f);
            if (grids * cell + cardW + fixedPad > availW) {
                cardW = std::max(260.0f, availW - grids * cell - fixedPad);
            }
            const float gridW = cell * kInvCols;
            const float otherW = twoSided ? gridW + pad : 0.0f;
            winW = std::min(availW, otherW + gridW + cardW + pad * 3.0f);
        }
    }

    const float gridW = cell * kInvCols;
    const float otherW = (!stacked && twoSided) ? gridW + pad : 0.0f;
    const float minWinH = (st.activeTab == 1 && hasSheet)
                              ? std::min(480.0f, availH)
                              : std::min(availH, cell * kInvCols + (twoSided ? 228.0f : 212.0f));
    const char* title =
        (policy.title && policy.title[0]) ? policy.title : "ИНВЕНТАРЬ";
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
               vp->WorkPos.y + vp->WorkSize.y * 0.5f),
        ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(
        ImVec2(winW, (st.activeTab == 1 && hasSheet) ? std::min(availH, 640.0f) : 0.0f),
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

    if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
    ImGui::TextColored(crt::kPhosphor, "%s", title);
    if (gpu::imgui_font_heading()) ImGui::PopFont();
    const float titleEndX =
        ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 12.0f;
    if (capacityG > 0) {
        const float frac =
            static_cast<float>(carriedG) / static_cast<float>(capacityG);
        const float barX = std::max(titleEndX, winW * 0.5f - 100.0f);
        const float barW = std::min(220.0f, std::max(80.0f, winW - barX - pad));
        if (barX + 70.0f <= winW) ImGui::SameLine(barX);
        char wbuf[48];
        std::snprintf(wbuf, sizeof wbuf, "%.1f / %.1f кг",
                      static_cast<double>(carriedG) / 1000.0,
                      static_cast<double>(capacityG) / 1000.0);
        ImGui::PushStyleColor(
            ImGuiCol_PlotHistogram,
            frac > 1.0f    ? crt::kDanger
            : frac > 0.85f ? crt::kAmber
                           : crt::kPhosphorDim);
        ImGui::ProgressBar(frac > 1.0f ? 1.0f : frac, ImVec2(barW, 16.0f),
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
    if (st.activeTab == 0) {
        if (hasSheet) ImGui::SameLine();
        static constexpr const char* kSortModes[] = {
            "По категории", "По весу", "По цене"
        };
        st.sortMode = std::clamp(st.sortMode, 0, 2);
        ImGui::SetNextItemWidth(136.0f);
        ImGui::Combo("##sort_mode", &st.sortMode, kSortModes, 3);
        ImGui::SameLine();
        if (ImGui::Button("Сортировать и слить [X]") ||
            (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_X, false))) {
            req.kind = InvUiRequest::Kind::Sort;
            req.sortMode = static_cast<std::uint8_t>(st.sortMode);
        }
    }
    ImGui::Separator();

    if (st.activeTab == 1 && hasSheet) {
        const float footerH = ImGui::GetTextLineHeightWithSpacing() + 12.0f;
        const float bodyAvailH = std::max(180.0f, ImGui::GetContentRegionAvail().y - footerH - 54.0f);
        draw_character_sheet(st, policy, req, bodyAvailH);
        ImGui::Separator();
        ImGui::TextColored(crt::kPhosphorDim, "[%s / %s] Закрыть",
                           policy.keyInventory ? policy.keyInventory : "I",
                           policy.keyMenu ? policy.keyMenu : "Esc");
        ImGui::End();
        return req;
    }

    // Очистка протухших слотов быстрого пояса
    for (std::int8_t& hbSlot : st.hotbar) {
        if (hbSlot >= 0) {
            if (hbSlot >= kInvSlots ||
                !game::item_valid(inv.slots[hbSlot].item) ||
                inv.slots[hbSlot].count == 0u) {
                hbSlot = -1;
            }
        }
    }

    // Привязка выбранного слота рюкзака на быстрый пояс клавишами 1..5
    if (!st.focusOther && !ImGui::GetIO().WantTextInput &&
        st.sel >= 0 && st.sel < kInvSlots &&
        game::item_valid(inv.slots[st.sel].item) && inv.slots[st.sel].count > 0u) {
        for (int hb = 0; hb < 5; ++hb) {
            const ImGuiKey nk = static_cast<ImGuiKey>(ImGuiKey_1 + hb);
            if (ImGui::IsKeyPressed(nk, false)) {
                for (int k = 0; k < 5; ++k) {
                    if (st.hotbar[static_cast<std::size_t>(k)] == st.sel)
                        st.hotbar[static_cast<std::size_t>(k)] = -1;
                }
                st.hotbar[static_cast<std::size_t>(hb)] = static_cast<std::int8_t>(st.sel);
                break;
            }
        }
    }

    // Полоса экипировки (ЛКМ, ПКМ, ТЕЛО, ГОЛОВА, ПОЯС — клик, [E] и Drag-and-Drop)
    if (policy.allowEquip && eq != nullptr) {
        const ItemSlot* selOwn =
            (!st.focusOther && st.sel >= 0 && st.sel < kInvSlots &&
             game::item_valid(inv.slots[st.sel].item) && inv.slots[st.sel].count > 0u)
                ? &inv.slots[st.sel]
                : nullptr;
        const game::FormRole selRole =
            selOwn ? game::item_def(selOwn->item).equipRole : game::kNoEquipRole;

        auto draw_equip_drop_box = [&](const char* label, EquipSlot slot,
                                       const char* hintRu) {
            const int cellIdx = game::equipped_index(inv, *eq, slot);
            const bool occupied = cellIdx >= 0 && cellIdx < kInvSlots &&
                                  game::item_valid(inv.slots[cellIdx].item);
            const game::FormRole sRole = game::slot_role(slot);
            const bool selFits = !occupied && selOwn != nullptr && selRole == sRole;
            char boxLabel[64];
            if (occupied) {
                std::snprintf(boxLabel, sizeof boxLabel, "%s: %.13s##eq_%d", label,
                              game::item_name(inv.slots[cellIdx].item),
                              static_cast<int>(slot));
            } else if (selFits) {
                std::snprintf(boxLabel, sizeof boxLabel, "%s: +Надеть##eq_%d", label,
                              static_cast<int>(slot));
            } else {
                std::snprintf(boxLabel, sizeof boxLabel, "%s: —##eq_%d", label,
                              static_cast<int>(slot));
            }
            const bool isRootSlot = (sRole == game::FormRole::Core);
            if (occupied) {
                ImGui::PushStyleColor(ImGuiCol_Text,
                                      isRootSlot ? ImVec4(0.84f, 0.56f, 1.0f, 1.0f)
                                                 : crt::kPhosphor);
            } else if (selFits) {
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kAmber);
            }
            if (ImGui::Button(boxLabel)) {
                if (occupied) {
                    req = {InvUiRequest::Kind::Unequip, static_cast<std::uint8_t>(cellIdx), slot};
                } else if (selFits) {
                    req = {InvUiRequest::Kind::Equip, static_cast<std::uint8_t>(st.sel), slot};
                }
            }
            if (occupied || selFits) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(320.0f);
                if (occupied) {
                    ImGui::TextColored(crt::kPhosphor, "%s: %s", label,
                                       game::item_name(inv.slots[cellIdx].item));
                    ImGui::TextColored(crt::kPhosphorDim,
                                       "ЛКМ — снять  |  Перетащите предмет — заменить");
                } else {
                    ImGui::TextColored(crt::kAmber, "%s (%s)", label, hintRu);
                    if (selFits) {
                        ImGui::TextColored(crt::kPhosphor,
                                           "ЛКМ — надеть «%s»",
                                           game::item_name(selOwn->item));
                    } else {
                        ImGui::TextColored(crt::kPhosphorDim,
                                           "Перетащите подходящий предмет или выберите его и нажмите [E]");
                    }
                }
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(kInvDragType)) {
                    if (pl->DataSize == sizeof(InvDragPayload)) {
                        InvDragPayload src{};
                        std::memcpy(&src, pl->Data, sizeof(InvDragPayload));
                        if (src.fromOwn) {
                            req = {InvUiRequest::Kind::Equip, src.slot, slot};
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }
        };

        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(crt::kPhosphorDim, "ЭКИП:");
        ImGui::SameLine();
        draw_equip_drop_box("ЛКМ", game::hand_slot(false), "левая рука");
        ImGui::SameLine();
        draw_equip_drop_box("ПКМ", game::hand_slot(true), "правая рука");
        ImGui::SameLine();
        draw_equip_drop_box("ТЕЛО", game::kTorsoSlot, "броня и одежда");
        const EquipSlot headSlot = game::role_slot(game::FormRole::Sense);
        if (game::equip_slot_valid(headSlot)) {
            ImGui::SameLine();
            draw_equip_drop_box("ГОЛОВА", headSlot, "противогаз, шлем, линза");
        }
        const EquipSlot rootSlot = game::role_slot(game::FormRole::Core);
        if (game::equip_slot_valid(rootSlot)) {
            ImGui::SameLine();
            draw_equip_drop_box("ПОЯС", rootSlot, "артефакты и Дары Шва");
        }

        // Отдельная строка быстрого доступа 1..5 (не сталкивается по ширине с ЭКИП)
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(crt::kAmber, "БЫСТР. 1-5:");
        for (int hb = 0; hb < 5; ++hb) {
            ImGui::SameLine();
            const std::int8_t sidx = st.hotbar[static_cast<std::size_t>(hb)];
            char hbBtn[48];
            if (sidx >= 0 && sidx < kInvSlots && game::item_valid(inv.slots[sidx].item)) {
                std::snprintf(hbBtn, sizeof hbBtn, "[%d] %.10s##hb%d", hb + 1,
                              game::item_name(inv.slots[sidx].item), hb);
            } else {
                std::snprintf(hbBtn, sizeof hbBtn, "[%d] —##hb%d", hb + 1, hb);
            }
            if (ImGui::SmallButton(hbBtn)) {
                if (sidx >= 0) {
                    st.sel = sidx;
                    st.focusOther = false;
                }
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                st.hotbar[static_cast<std::size_t>(hb)] = -1;
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(kInvDragType)) {
                    if (pl->DataSize == sizeof(InvDragPayload)) {
                        InvDragPayload src{};
                        std::memcpy(&src, pl->Data, sizeof(InvDragPayload));
                        if (src.fromOwn) {
                            for (int k = 0; k < 5; ++k) {
                                if (st.hotbar[static_cast<std::size_t>(k)] == static_cast<std::int8_t>(src.slot))
                                    st.hotbar[static_cast<std::size_t>(k)] = -1;
                            }
                            st.hotbar[static_cast<std::size_t>(hb)] = static_cast<std::int8_t>(src.slot);
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }
        }
        ImGui::Separator();
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 top = ImGui::GetCursorScreenPos();
    bool clickOther = false, clickOwn = false;
    bool otherHasAny = false;
    CellDrawActions otherActs{};
    CellDrawActions ownActs{};
    ImVec2 g0(top.x + otherW, top.y + (twoSided ? 18.0f : 0.0f));
    float gridsBottomY = top.y + (twoSided ? 18.0f : 0.0f) + cell * kInvCols;
    bool heavyMask[kInvSlots]{};
    if (capacityG > 0u &&
        static_cast<std::uint64_t>(carriedG) * 100ull >
            static_cast<std::uint64_t>(capacityG) * 85ull) {
        int topIdx[3] = {-1, -1, -1};
        std::uint64_t topMass[3] = {0u, 0u, 0u};
        for (int i = 0; i < kInvSlots; ++i) {
            const ItemSlot& s = inv.slots[i];
            if (!game::item_valid(s.item) || s.count == 0u) continue;
            const std::uint64_t m =
                static_cast<std::uint64_t>(game::item_def(s.item).massG) *
                static_cast<std::uint64_t>(s.count);
            if (m == 0u) continue;
            for (int k = 0; k < 3; ++k) {
                if (m > topMass[k]) {
                    for (int j = 2; j > k; --j) {
                        topMass[j] = topMass[j - 1];
                        topIdx[j] = topIdx[j - 1];
                    }
                    topMass[k] = m;
                    topIdx[k] = i;
                    break;
                }
            }
        }
        for (int idx : topIdx) {
            if (idx >= 0 && idx < kInvSlots) heavyMask[idx] = true;
        }
    }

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
                   nullptr, "oc", inv, false, nullptr, nullptr, capacityG,
                   policy.otherQty, otherActs);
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
    draw_cells(dl, g0, cell, inv.slots, kInvSlots, &st.sel, !st.focusOther,
               &clickOwn, eq, "cell", inv, true, &st.hotbar, heavyMask, capacityG,
               policy.ownQty, ownActs);
    if (clickOther) st.focusOther = true;
    if (clickOwn) st.focusOther = false;
    st.sel = std::clamp(st.sel, 0, kInvSlots - 1);
    if (twoSided) st.selOther = std::clamp(st.selOther, 0, otherCount - 1);

    // Обработка Drag-and-Drop
    if (ownActs.hasDrop && ownActs.dropDst >= 0 && ownActs.dropDst < kInvSlots) {
        if (ownActs.dropSrc.fromOwn) {
            if (ownActs.dropSrc.slot != static_cast<std::uint8_t>(ownActs.dropDst)) {
                req.kind = InvUiRequest::Kind::MoveSlot;
                req.slot = ownActs.dropSrc.slot;
                req.dstSlot = static_cast<std::uint8_t>(ownActs.dropDst);
                st.sel = ownActs.dropDst;
            }
        } else if (twoSided) {
            req = {policy.deal ? InvUiRequest::Kind::Offer : InvUiRequest::Kind::Take,
                   ownActs.dropSrc.slot, EquipSlot::None, true, kWholeStack};
        }
    } else if (otherActs.hasDrop && twoSided && otherActs.dropSrc.fromOwn) {
        req = {policy.deal ? InvUiRequest::Kind::Offer : InvUiRequest::Kind::Give,
               otherActs.dropSrc.slot, EquipSlot::None, false, kWholeStack};
    }

    // Обработка Shift+ЛКМ (мгновенный перенос/бартер или быстрая экипировка/применение)
    if (req.kind == InvUiRequest::Kind::None && otherActs.shiftClickCell >= 0 && twoSided) {
        req = {policy.deal ? InvUiRequest::Kind::Offer : InvUiRequest::Kind::Take,
               static_cast<std::uint8_t>(otherActs.shiftClickCell),
               EquipSlot::None, true, kWholeStack};
    } else if (req.kind == InvUiRequest::Kind::None && ownActs.shiftClickCell >= 0) {
        const int sc = ownActs.shiftClickCell;
        if (twoSided) {
            req = {policy.deal ? InvUiRequest::Kind::Offer : InvUiRequest::Kind::Give,
                   static_cast<std::uint8_t>(sc), EquipSlot::None, false, kWholeStack};
        } else {
            const ItemSlot& ss = inv.slots[sc];
            if (game::item_valid(ss.item) && ss.count > 0u) {
                const bool canUseItem =
                    game::serve_item_verb(ss.item) < game::kVerbCount ||
                    game::craft_source_for_item(ss.item) != game::kCraftSourceCount;
                const game::FormRole rl = game::item_def(ss.item).equipRole;
                if (policy.allowUse && canUseItem) {
                    req = {InvUiRequest::Kind::Use, static_cast<std::uint8_t>(sc), EquipSlot::None};
                } else if (policy.allowEquip && rl != game::kNoEquipRole) {
                    const EquipSlot es = rl == game::FormRole::Grasp ? game::hand_slot(false) : game::role_slot(rl);
                    const bool equippedHere = eq && game::equip_cell(*eq, es) == sc;
                    req = {equippedHere ? InvUiRequest::Kind::Unequip : InvUiRequest::Kind::Equip,
                           static_cast<std::uint8_t>(sc), es};
                }
            }
        }
    }

    if (req.kind == InvUiRequest::Kind::None && policy.allowEquip && ownActs.rmbCell >= 0) {
        const ItemSlot& rs = inv.slots[ownActs.rmbCell];
        if (rs.item != kInvalidItem && rs.count > 0 &&
            game::item_valid(rs.item) &&
            game::item_def(rs.item).equipRole == game::FormRole::Grasp) {
            const bool inR =
                eq && game::equip_cell(*eq, game::hand_slot(true)) == ownActs.rmbCell;
            req = {inR ? InvUiRequest::Kind::Unequip
                       : InvUiRequest::Kind::Equip,
                   static_cast<std::uint8_t>(ownActs.rmbCell), game::hand_slot(true)};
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
        const ItemBadges selBadges = classify_item_badges(sel.item);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + cardInnerW);
        ImGui::TextColored(crt::kPhosphor, "%s", game::item_name(sel.item));
        draw_item_badges_inline(selBadges);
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
                    const char* wearLabel =
                        d.equipRole == game::FormRole::Core   ? "На пояс [E]"
                        : d.equipRole == game::FormRole::Sense ? "На голову [E]"
                                                              : "Надеть [E]";
                    const char* unwearLabel =
                        d.equipRole == game::FormRole::Core   ? "Снять с пояса [E]"
                        : d.equipRole == game::FormRole::Sense ? "Снять с головы [E]"
                                                              : "Снять [E]";
                    const bool keyE =
                        !ImGui::GetIO().WantTextInput &&
                        ImGui::IsKeyPressed(ImGuiKey_E, false);
                    if (decidedHere) {
                        if (place_btn(unwearLabel) || keyE)
                            req = {InvUiRequest::Kind::Unequip, slot8, es};
                    } else {
                        if (place_btn(wearLabel) || keyE)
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
                const bool gKey = ImGui::IsKeyPressed(ImGuiKey_G, false);
                if (place_btn("Выбросить 1 [G]") || (gKey && !ImGui::GetIO().KeyShift))
                    req = {InvUiRequest::Kind::Drop, slot8, EquipSlot::None};
                if (stack) {
                    if (place_btn("Стек [Shift+G]") || (gKey && ImGui::GetIO().KeyShift))
                        req = {InvUiRequest::Kind::DropStack, slot8, EquipSlot::None};
                } else if (gKey && ImGui::GetIO().KeyShift) {
                    req = {InvUiRequest::Kind::DropStack, slot8, EquipSlot::None};
                }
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
            "Tab сторона | Shift+ЛКМ/Перетащить стек | [%s/%s] выход",
            policy.keyInventory ? policy.keyInventory : "I",
            policy.keyMenu ? policy.keyMenu : "Esc");
    } else {
        ImGui::TextColored(
            crt::kPhosphorDim,
            "[ЛКМ/E] Левая/Надеть | [ПКМ/Q] Правая | [U] Применить | [G/Shift+G] Бросить 1/стек | "
            "[1-5] Быстр. слот | [X] Сорт | [%s/%s] Закрыть",
            policy.keyInventory ? policy.keyInventory : "I",
            policy.keyMenu ? policy.keyMenu : "Esc");
    }
    ImGui::PopTextWrapPos();

    ImGui::End();
    return req;
}

} // namespace giga
