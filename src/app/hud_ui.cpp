#include "app/hud_ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <imgui.h>

#include "game/action.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "game/ranged_table.h"
#include "game/rpg.h"
#include "game/samosbor.h"
#include "render/crt_style.h"
#include "world/types.h"

namespace giga {

namespace {

const game::NpcRef* live_ref(const HudContext& c) {
    if (!c.reg || !c.pool || c.player == entt::null || !c.reg->valid(c.player))
        return nullptr;
    const auto* nr = c.reg->try_get<game::NpcRef>(c.player);
    return (nr && c.pool->valid(nr->id)) ? nr : nullptr;
}

bool has_non_ws(const char* s) {
    if (!s) return false;
    for (const char* p = s; *p != '\0'; ++p) {
        if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') return true;
    }
    return false;
}

float hud_corner_wrap_w() {
    const float w = ImGui::GetIO().DisplaySize.x;
    if (w < 680.0f) return std::max(120.0f, w * 0.44f - 16.0f);
    return std::min(420.0f, std::max(180.0f, w * 0.40f));
}

struct HpFlashState {
    game::NpcId npcId = game::kInvalidNpc;
    std::int16_t prevHp = -1;
    float timer = 0.0f;
    float maxDur = 0.45f;
    int delta = 0;
    bool isHeal = false;
};

HpFlashState g_hpFlash{};

void step_and_draw_hp_flash(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) {
        g_hpFlash = HpFlashState{};
        return;
    }
    const std::int16_t hp = c.pool->hp(nr->id);
    if (g_hpFlash.npcId != nr->id || g_hpFlash.prevHp < 0 || c.tick < 2u) {
        g_hpFlash.npcId = nr->id;
        g_hpFlash.prevHp = hp;
        g_hpFlash.timer = 0.0f;
        g_hpFlash.delta = 0;
    } else if (hp != g_hpFlash.prevHp) {
        const int diff = static_cast<int>(hp) - static_cast<int>(g_hpFlash.prevHp);
        if (diff < 0) {
            g_hpFlash.timer = 0.45f;
            g_hpFlash.maxDur = 0.45f;
            g_hpFlash.delta = diff;
            g_hpFlash.isHeal = false;
        } else if (diff > 0 && g_hpFlash.prevHp > 0) {
            g_hpFlash.timer = 0.40f;
            g_hpFlash.maxDur = 0.40f;
            g_hpFlash.delta = diff;
            g_hpFlash.isHeal = true;
        }
        g_hpFlash.prevHp = hp;
    }

    if (g_hpFlash.timer <= 0.0f) return;
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);
    g_hpFlash.timer = std::max(0.0f, g_hpFlash.timer - dt);
    const float t = g_hpFlash.maxDur > 0.0f ? (g_hpFlash.timer / g_hpFlash.maxDur) : 0.0f;
    if (t <= 0.0f) return;

    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    if (ds.x <= 0.0f || ds.y <= 0.0f) return;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const int edgeAlpha = static_cast<int>(std::clamp(t, 0.0f, 1.0f) * (g_hpFlash.isHeal ? 96.0f : 155.0f));
    const ImU32 colEdge = g_hpFlash.isHeal ? IM_COL32(55, 220, 95, edgeAlpha)
                                           : IM_COL32(215, 28, 36, edgeAlpha);
    const ImU32 colClear = g_hpFlash.isHeal ? IM_COL32(55, 220, 95, 0)
                                            : IM_COL32(215, 28, 36, 0);
    const float bandX = std::clamp(ds.x * 0.08f, 24.0f, 96.0f);
    const float bandY = std::clamp(ds.y * 0.09f, 24.0f, 96.0f);
    dl->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(ds.x, bandY), colEdge, colEdge, colClear, colClear);
    dl->AddRectFilledMultiColor(ImVec2(0.0f, ds.y - bandY), ImVec2(ds.x, ds.y), colClear, colClear, colEdge, colEdge);
    dl->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(bandX, ds.y), colEdge, colClear, colClear, colEdge);
    dl->AddRectFilledMultiColor(ImVec2(ds.x - bandX, 0.0f), ImVec2(ds.x, ds.y), colClear, colEdge, colEdge, colClear);

    if (g_hpFlash.delta != 0) {
        char dTxt[24];
        std::snprintf(dTxt, sizeof dTxt, "%+d ОЗ", g_hpFlash.delta);
        const ImVec2 tsz = ImGui::CalcTextSize(dTxt);
        const ImU32 txtCol = g_hpFlash.isHeal
                                 ? IM_COL32(89, 242, 102, static_cast<int>(t * 255.0f))
                                 : IM_COL32(240, 75, 85, static_cast<int>(t * 255.0f));
        dl->AddText(ImVec2(ds.x * 0.5f - tsz.x * 0.5f,
                           ds.y * 0.5f + 24.0f - (1.0f - t) * 18.0f),
                    txtCol, dTxt);
    }
}

void draw_crosshair(const HudContext&) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 c{ImGui::GetIO().DisplaySize.x * 0.5f,
                   ImGui::GetIO().DisplaySize.y * 0.5f};
    ImVec4 colV = crt::kPhosphor;
    colV.w = 0.85f;
    const ImU32 col = ImGui::GetColorU32(colV);
    constexpr float kGap = 3.0f, kLen = 7.0f;
    dl->AddLine({c.x - kGap - kLen, c.y}, {c.x - kGap, c.y}, col, 1.0f);
    dl->AddLine({c.x + kGap, c.y}, {c.x + kGap + kLen, c.y}, col, 1.0f);
    dl->AddLine({c.x, c.y - kGap - kLen}, {c.x, c.y - kGap}, col, 1.0f);
    dl->AddLine({c.x, c.y + kGap}, {c.x, c.y + kGap + kLen}, col, 1.0f);
}

void draw_health(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return;
    const std::int16_t hp = c.pool->hp(nr->id);
    const std::int16_t mx = c.pool->max_hp(nr->id);
    const float frac = mx > 0
                           ? std::clamp(static_cast<float>(hp > 0 ? hp : 0) /
                                            static_cast<float>(mx),
                                        0.0f, 1.0f)
                           : 0.0f;
    const ImVec4 barCol = hp <= 0        ? crt::kDanger
                        : frac <= 0.25f ? crt::kAmber
                                        : crt::kPhosphor;
    const float barW = std::min(160.0f, std::max(72.0f, ImGui::GetIO().DisplaySize.x * 0.22f));
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, barCol);
    ImGui::ProgressBar(frac, ImVec2(barW, 12.0f), "");
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (hp <= 0)
        ImGui::TextColored(crt::kDanger, "МЁРТВ");
    else
        ImGui::TextColored(frac <= 0.25f ? crt::kAmber : crt::kPhosphor, "ЗДР %d/%d",
                           hp, mx);
    if (c.reg && c.player != entt::null && c.reg->valid(c.player)) {
        if (const auto* rs = c.reg->try_get<game::RpgStats>(c.player)) {
            const std::uint32_t pts =
                static_cast<std::uint32_t>(rs->attrPoints) + game::perk_points(*rs);
            if (pts > 0u) {
                ImGui::TextColored(crt::kAmber, "УР. %u (+%u) [%s]",
                                   static_cast<unsigned>(rs->level),
                                   static_cast<unsigned>(pts),
                                   c.keyInventory ? c.keyInventory : "I");
            }
        }
    }
}

void draw_needs(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return;
    const game::Needs& nd = c.pool->needs(nr->id);
    auto reserveCol = [&](float v, float warnAt) -> ImVec4 {
        if (nd.seeded == 0) return crt::kPhosphorDim;
        if (v <= 0.0f) return crt::kDanger;
        if (v <= warnAt) return crt::kAmber;
        return crt::kPhosphorDim;
    };
    const bool narrow = ImGui::GetIO().DisplaySize.x < 680.0f;
    const float barW = narrow ? 38.0f : 48.0f;
    auto draw_need_bar = [&](const char* tag, float val, float warnAt, bool sameLine) {
        if (sameLine) ImGui::SameLine();
        const float pct01 = std::clamp(val / game::kNeedMax, 0.0f, 1.0f);
        const int pct = static_cast<int>(std::lround(pct01 * 100.0f));
        const ImVec4 col = reserveCol(val, warnAt);
        char overlay[16];
        std::snprintf(overlay, sizeof overlay, "%d%%", pct);
        ImGui::TextColored(col, "%s", tag);
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, col);
        ImGui::ProgressBar(pct01, ImVec2(barW, std::max(17.0f, ImGui::GetFontSize() + 2.0f)), overlay);
        ImGui::PopStyleColor();
    };
    draw_need_bar("ЕДА", nd.food, game::kFoodWarnAt, false);
    draw_need_bar("ВОДА", nd.water, game::kWaterWarnAt, true);
    draw_need_bar("СОН", nd.sleep, game::kSleepWarnAt, !narrow);
    if (nd.seeded != 0 &&
        (nd.pee >= game::kPeeWarnAt || nd.poo >= game::kPooWarnAt)) {
        const bool full = nd.pee >= game::kNeedMax || nd.poo >= game::kNeedMax;
        ImGui::SameLine();
        ImGui::TextColored(full ? crt::kDanger : crt::kAmber, "ТУАЛЕТ [%s]",
                           c.keyRelief ? c.keyRelief : "P");
    }
}

void draw_psi(const HudContext& c) {
    if (!c.reg || c.player == entt::null || !c.reg->valid(c.player)) return;
    const auto* rs = c.reg->try_get<game::RpgStats>(c.player);
    if (!rs) return;
    ImGui::TextColored(crt::kPhosphorDim, "ПСИ %u/%u", rs->psi,
                       game::body_max_psi(*c.reg, c.player, c.tick));
}

void draw_hands(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return;
    const game::Inventory& inv = c.pool->inventory(nr->id);
    const auto* eq = c.reg->try_get<game::Equipped>(c.player);
    const float wrapW = hud_corner_wrap_w();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);

    for (int h = 0; h < 2; ++h) {
        const char* tag = h == 1 ? "ПКМ" : "ЛКМ";
        const game::ItemId hi =
            eq ? game::equipped_hand(inv, *eq, h == 1) : game::kInvalidItem;
        const game::RangedDef* rd = game::ranged_for_item(hi);
        if (rd && !game::ranged_is_thrown(hi)) {
            const int at = eq ? game::equipped_index(inv, *eq, game::hand_slot(h == 1)) : -1;
            const game::ActSlot hs =
                h == 1 ? game::ActSlot::HandR : game::ActSlot::HandL;
            const auto* act = c.reg->try_get<game::Acting>(c.player);
            const bool reloading =
                act && game::acting_what(*act, hs, c.tick) == game::kActReload;
            if (reloading) {
                const game::ActWindow& rw = game::act_slot(*act, hs);
                const std::uint64_t el = game::act_elapsed(rw, c.tick);
                const std::uint64_t rem = el < rw.durTicks ? rw.durTicks - el : 0u;
                ImGui::TextColored(
                    crt::kAmber, "%s: %s  %s %.1fс", tag,
                    game::item_name(hi),
                    game::kActionNames[game::kActReload],
                    static_cast<double>(rem) *
                        static_cast<double>(giga::kSimStepMs) * 0.001);
            } else {
                const std::uint32_t mag =
                    (at >= 0 && at < game::kInvSlots) ? game::charge_of(inv.slots[at]) : 0u;
                ImGui::TextColored(mag == 0u ? crt::kAmber : crt::kPhosphor,
                                   "%s: %s  %u/%u", tag, game::item_name(hi),
                                   mag, rd->magazine);
            }
        } else if (rd) {
            ImGui::TextColored(crt::kPhosphor, "%s: %s", tag, game::item_name(hi));
        } else {
            ImGui::TextColored(crt::kPhosphorDim, "%s: %s", tag,
                               hi == game::kInvalidItem ? "кулаки"
                                                        : game::item_name(hi));
        }
    }
    ImGui::PopTextWrapPos();
}

const game::EffectSlots* hud_effects(const HudContext& c) {
    return c.reg != nullptr && c.player != entt::null && c.reg->valid(c.player)
               ? c.reg->try_get<const game::EffectSlots>(c.player)
               : nullptr;
}

constexpr std::uint16_t kWaterWarnSubs = static_cast<std::uint16_t>(kSubVoxels / 4); // четверть клетки (по колено)

bool status_live(const HudContext& c) {
    if (const game::EffectSlots* fx = hud_effects(c);
        fx != nullptr && game::effects_any(*fx, c.tick))
        return true;
    return c.gas.valid && (c.gas.gas > 0 || c.gas.water >= kWaterWarnSubs);
}

void draw_status(const HudContext& c) {
    if (const game::EffectSlots* fx = hud_effects(c)) {
        constexpr std::uint64_t kHz = static_cast<std::uint64_t>(kSimHz);
        for (std::size_t i = 0; i < game::kEffectCount; ++i) {
            if (c.tick >= fx->until[i]) continue;
            const std::uint64_t rem = fx->until[i] - c.tick;
            const std::uint64_t sec = rem / kHz + (rem % kHz != 0u ? 1u : 0u);
            ImGui::TextColored(crt::kAmber, "%s %lluс", game::kEffectNames[i],
                               static_cast<unsigned long long>(sec));
        }
    }
    if (c.gas.valid) {
        constexpr std::uint32_t kSubs = static_cast<std::uint32_t>(kSubVoxels);
        if (c.gas.gas > 0) {
            const std::uint32_t gasPct = std::min<std::uint32_t>(
                100u, (static_cast<std::uint32_t>(c.gas.gas) * 100u + kSubs - 1u) / kSubs);
            ImGui::TextColored(crt::kDanger, "ГАЗ %u%%", gasPct);
        }
        if (c.gas.water >= kWaterWarnSubs) {
            const std::uint32_t waterPct = std::min<std::uint32_t>(
                100u, (static_cast<std::uint32_t>(c.gas.water) * 100u) / kSubs);
            ImGui::TextColored(crt::kAmber, "ВОДА %u%%", waterPct);
        }
    }
}

bool interact_live(const HudContext& c) {
    return c.interactPrompt != nullptr && c.interactPrompt[0] != '\0';
}

void draw_interact(const HudContext& c) {
    if (!c.interactPrompt || !c.interactPrompt[0]) return;
    const float maxW = std::max(200.0f, ImGui::GetIO().DisplaySize.x * 0.55f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(520.0f, maxW));
    ImGui::TextColored(crt::kAmber, "%s", c.interactPrompt);
    ImGui::PopTextWrapPos();
}

const game::ActWindow* deed_window(const HudContext& c) {
    if (!c.reg || c.player == entt::null || !c.reg->valid(c.player))
        return nullptr;
    const auto* act = c.reg->try_get<game::Acting>(c.player);
    if (!act) return nullptr;
    const game::ActWindow& w = game::act_slot(*act, game::ActSlot::Body);
    if (!game::act_busy(w, c.tick) || w.action >= game::kActionCount ||
        game::kActionVerb[w.action] >= game::kVerbCount)
        return nullptr;
    return &w;
}

bool deed_live(const HudContext& c) {
    return (c.deedNote != nullptr && c.deedNote[0] != '\0') ||
           deed_window(c) != nullptr;
}

void draw_deed(const HudContext& c) {
    if (const game::ActWindow* w = deed_window(c)) {
        const std::uint64_t el = game::act_elapsed(*w, c.tick);
        const std::uint64_t rem = el < w->durTicks ? w->durTicks - el : 0u;
        const float frac = w->durTicks > 0
                               ? static_cast<float>(el) /
                                     static_cast<float>(w->durTicks)
                               : 0.0f;
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kAmber);
        ImGui::ProgressBar(frac, ImVec2(160.0f, 12.0f), "");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::TextColored(
            crt::kAmber, "%s %.1fс", game::kActionNames[w->action],
            static_cast<double>(rem) *
                static_cast<double>(giga::kSimStepMs) * 0.001);
    }
    if (c.deedNote && c.deedNote[0]) {
        const float maxW = std::min(520.0f, std::max(200.0f, ImGui::GetIO().DisplaySize.x * 0.55f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + maxW);
        ImGui::TextColored(crt::kPhosphorDim, "%s", c.deedNote);
        ImGui::PopTextWrapPos();
    }
}

bool alerts_live(const HudContext& c) {
    if (c.samosbor) {
        const auto ph = static_cast<game::SamosborPhase>(c.samosbor->phase);
        if (ph == game::SamosborPhase::Warning || ph == game::SamosborPhase::Active ||
            game::samosbor_alarm(*c.samosbor).on)
            return true;
    }
    return c.needsTick && c.needsTick->failed != 0;
}

void draw_alerts(const HudContext& c) {
    const float maxAlertW =
        std::min(560.0f, std::max(200.0f, ImGui::GetIO().DisplaySize.x * 0.65f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + maxAlertW);
    if (c.samosbor) {
        const auto ph = static_cast<game::SamosborPhase>(c.samosbor->phase);
        const game::SamosborAlarm a = game::samosbor_alarm(*c.samosbor);
        const bool urgent = ph == game::SamosborPhase::Warning ||
                            ph == game::SamosborPhase::Active;
        if (a.on && a.text[0]) {
            ImVec4 col = crt::kDanger;
            col.w = urgent ? (0.65f + 0.35f * a.pulse) : (0.55f + 0.45f * a.pulse);
            ImGui::TextColored(col, "%s", a.text);
        }
        if (urgent) {
            ImVec4 col = crt::kDanger;
            col.w = 0.65f + 0.35f * a.pulse;
            if (c.shelterValid) {
                if (c.sheltered) {
                    ImGui::TextColored(crt::kPhosphor, "[УКРЫТ ЗА ГЕРМОЙ]");
                } else {
                    ImGui::TextColored(col, "[НЕТ УКРЫТИЯ — В ЛИФТ ИЛИ ГЕРМООТСЕК!]");
                }
            }
            const float prog = game::samosbor_phase01(*c.samosbor);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                  c.sheltered ? crt::kPhosphor : crt::kDanger);
            ImGui::ProgressBar(prog, ImVec2(std::min(260.0f, maxAlertW), 8.0f), "");
            ImGui::PopStyleColor();
            const auto v = static_cast<game::SamosborVariant>(c.samosbor->variant);
            const char* vEff = game::samosbor_variant_effect_ru(v);
            if (vEff && vEff[0])
                ImGui::TextColored(crt::kAmber, "%s", vEff);
        }
    }
    if (c.needsTick && c.needsTick->failed != 0)
        ImGui::TextColored(crt::kDanger, "ИСТОЩЕНИЕ: ПОТЕРЯ ЗДОРОВЬЯ");
    ImGui::PopTextWrapPos();
}

bool rumour_live(const HudContext& c) {
    return has_non_ws(c.rumourLine);
}

void draw_rumour(const HudContext& c) {
    if (!has_non_ws(c.rumourLine)) return;
    const float wrapW = hud_corner_wrap_w();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    ImGui::TextColored(crt::kAmber, "\"%s\"", c.rumourLine);
    ImGui::PopTextWrapPos();
}

bool speech_live(const HudContext& c) {
    return has_non_ws(c.speechLine);
}

void draw_speech(const HudContext& c) {
    if (!has_non_ws(c.speechLine)) return;
    const float wrapW = hud_corner_wrap_w();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    ImGui::TextColored(crt::kPhosphorDim, "%s", c.speechLine);
    ImGui::PopTextWrapPos();
}

bool objective_live(const HudContext& c) {
    return (c.floorName && c.floorName[0]) || has_non_ws(c.activeObjective);
}

void draw_objective(const HudContext& c) {
    const float wrapW = hud_corner_wrap_w();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    if (c.floorName && c.floorName[0]) {
        ImGui::TextColored(crt::kAmber, "ЭТАЖ %d: %s", c.floorNumber, c.floorName);
    } else if (c.floorNumber != 0) {
        ImGui::TextColored(crt::kAmber, "ЭТАЖ %d", c.floorNumber);
    }
    if (has_non_ws(c.activeObjective)) {
        ImGui::TextColored(crt::kPhosphor, "%s", c.activeObjective);
    }
    ImGui::PopTextWrapPos();
}

bool hints_live(const HudContext& c) {
    return !(c.hasSeenInventory && c.hasSeenJournal);
}

void draw_hints(const HudContext& c) {
    const float wrapW = hud_corner_wrap_w();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    ImGui::TextColored(crt::kPhosphorDim,
                       "[%s] Действие  [%s] Рюкзак  [%s] Журнал  [%s] Нужда  [%s] Меню",
                       c.keyInteract ? c.keyInteract : "F",
                       c.keyInventory ? c.keyInventory : "I",
                       c.keyJournal ? c.keyJournal : "J",
                       c.keyRelief ? c.keyRelief : "P",
                       c.keyMenu ? c.keyMenu : "Esc");
    ImGui::PopTextWrapPos();
}

HudElement g_elements[] = {
    {"crosshair", "Прицел",             HudSlot::Center,      true, draw_crosshair},
    {"rumour",    "Слухи",              HudSlot::BottomLeft,  true, draw_rumour, rumour_live},
    {"speech",    "Речь рядом",         HudSlot::BottomLeft,  true, draw_speech, speech_live},
    {"health",    "Здоровье",           HudSlot::BottomLeft,  true, draw_health},
    {"needs",     "Потребности",        HudSlot::BottomLeft,  true, draw_needs},
    {"psi",       "ПСИ",                HudSlot::BottomLeft,  true, draw_psi},
    {"objective", "Трекер цели",        HudSlot::TopRight,    true, draw_objective, objective_live},
    {"hands",     "Руки",               HudSlot::BottomRight, true, draw_hands},
    {"hints",     "Подсказки клавиш",   HudSlot::BottomRight, true, draw_hints, hints_live},
    {"status",    "Состояние",          HudSlot::TopLeft,     true, draw_status, status_live},
    {"interact",  "Подсказка действия", HudSlot::Center,      true, draw_interact, interact_live},
    {"deed",      "Деяние",             HudSlot::Center,      true, draw_deed, deed_live},
    {"alerts",    "Тревоги",            HudSlot::Center,      true, draw_alerts, alerts_live},
};

void begin_slot_window(HudSlot slot) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    constexpr float kPad = 12.0f;
    ImVec2 pos{0.0f, 0.0f}, pivot{0.0f, 0.0f};
    const char* id = "";
    switch (slot) {
    case HudSlot::TopLeft:
        pos = {kPad, kPad}; pivot = {0, 0}; id = "##hud_tl"; break;
    case HudSlot::TopRight:
        pos = {ds.x - kPad, kPad}; pivot = {1, 0}; id = "##hud_tr"; break;
    case HudSlot::BottomLeft:
        pos = {kPad, ds.y - kPad}; pivot = {0, 1}; id = "##hud_bl"; break;
    case HudSlot::BottomRight:
        pos = {ds.x - kPad, ds.y - kPad}; pivot = {1, 1}; id = "##hud_br"; break;
    case HudSlot::Center:
        // Ниже прицела, чтобы алерт не закрывал то, во что целишься.
        pos = {ds.x * 0.5f, ds.y * 0.5f + 48.0f}; pivot = {0.5f, 0}; id = "##hud_c";
        break;
    }
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
    ImGui::SetNextWindowBgAlpha(crt::kHudBgAlpha);
    ImGui::Begin(id, nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoNav);
}

}

HudElement* hud_elements(std::size_t& count) {
    count = sizeof(g_elements) / sizeof(g_elements[0]);
    return g_elements;
}

void hud_ui_draw(const HudContext& ctx) {
    if (ctx.stereo3d) return;
    step_and_draw_hp_flash(ctx);
    constexpr HudSlot kSlots[] = {HudSlot::TopLeft, HudSlot::TopRight,
                                  HudSlot::BottomLeft, HudSlot::BottomRight,
                                  HudSlot::Center};
    for (HudSlot slot : kSlots) {
        bool opened = false;
        for (const HudElement& el : g_elements) {
            if (el.slot != slot || !el.on) continue;
            if (el.live && !el.live(ctx)) continue;
            if (el.draw == draw_crosshair) {
                if (!ctx.hideCrosshair) el.draw(ctx);
                continue;
            }
            if (!opened) { begin_slot_window(slot); opened = true; }
            el.draw(ctx);
        }
        if (opened) {
            ImGui::End();
        }
    }
}

}
