#include "app/hud_ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <imgui.h>

#include "core/tick.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/combat.h"
#include "game/damage_channel.h"
#include "game/effect.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_charge.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"

namespace giga {

namespace {

const game::NpcRef* live_ref(const HudContext& c) {
    if (!c.reg || !c.pool || c.player == entt::null || !c.reg->valid(c.player))
        return nullptr;
    const auto* nr = c.reg->try_get<const game::NpcRef>(c.player);
    return (nr && c.pool->valid(nr->id)) ? nr : nullptr;
}

bool has_non_ws(const char* s) {
    if (!s) return false;
    for (const char* p = s; *p != '\0'; ++p) {
        if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') return true;
    }
    return false;
}

struct LineFade {
    char text[160] = {};
    std::uint64_t lastSeenTick = 0;
};

LineFade g_speechFade{};

// 0.5 с плавного затухания строки после исчезновения источника
constexpr std::uint64_t kFadeTicks = static_cast<std::uint64_t>(kSimHz) / 2u;

bool line_fade_visible(const LineFade& f, const HudContext& c, float& alpha) {
    if (f.text[0] != '\0' && c.tick - f.lastSeenTick < kFadeTicks) {
        alpha = 1.0f - static_cast<float>(c.tick - f.lastSeenTick) /
                          static_cast<float>(kFadeTicks);
        return alpha > 0.0f;
    }
    alpha = 0.0f;
    return false;
}

void line_fade_step(LineFade& f, const char* line, const HudContext& c, float& alpha) {
    if (has_non_ws(line)) {
        std::snprintf(f.text, sizeof f.text, "%s", line);
        std::size_t len = std::strlen(f.text);
        const unsigned char last = static_cast<unsigned char>(f.text[len - 1]);
        if (last >= 0x80u) {
            std::size_t lead = len;
            while (lead > 0 && static_cast<unsigned char>(f.text[lead - 1]) >= 0x80u &&
                   static_cast<unsigned char>(f.text[lead - 1]) < 0xC0u)
                --lead;
            if (lead > 0) {
                const unsigned char b = static_cast<unsigned char>(f.text[lead - 1]);
                const std::size_t need = b < 0xE0u ? 2u : (b < 0xF0u ? 3u : 4u);
                if (len - lead < need - 1) f.text[lead - 1] = '\0';
            }
        }
        f.lastSeenTick = c.tick;
        alpha = 1.0f;
        return;
    }
    if (c.safeNoFlicker) {
        f.text[0] = '\0';
        alpha = 0.0f;
        return;
    }
    line_fade_visible(f, c, alpha);
}

float hud_corner_wrap_w() {
    const float w = ImGui::GetIO().DisplaySize.x;
    if (w < 680.0f) return std::max(120.0f, w * 0.44f - 16.0f);
    return std::min(420.0f, std::max(180.0f, w * 0.40f));
}

void draw_crosshair(const HudContext&) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const ImVec2 center{ds.x * 0.5f, ds.y * 0.5f};
    ImVec4 colV = crt::kPhosphor;
    colV.w = 0.85f;
    const ImU32 col = ImGui::GetColorU32(colV);
    constexpr float kGap = 3.0f, kLen = 7.0f;
    dl->AddLine({center.x - kGap - kLen, center.y}, {center.x - kGap, center.y}, col, 1.25f);
    dl->AddLine({center.x + kGap, center.y}, {center.x + kGap + kLen, center.y}, col, 1.25f);
    dl->AddLine({center.x, center.y - kGap - kLen}, {center.x, center.y - kGap}, col, 1.25f);
    dl->AddLine({center.x, center.y + kGap}, {center.x, center.y + kGap + kLen}, col, 1.25f);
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
                        : frac <= 0.25f  ? crt::kAmber
                                         : crt::kPhosphor;
    const float barW = std::min(160.0f, std::max(72.0f, ImGui::GetIO().DisplaySize.x * 0.22f));
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, barCol);
    ImGui::ProgressBar(frac, ImVec2(barW, 12.0f), "");
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (hp <= 0)
        ImGui::TextColored(crt::kDanger, "МЁРТВ");
    else
        ImGui::TextColored(frac <= 0.25f ? crt::kAmber : crt::kPhosphor, "ЗДР %d/%d", hp, mx);
}

struct BodySignals {
    bool exposed = false;
    bool chemMaskSpent = false;
    bool exposedGas = false;
    std::uint8_t exposedChannel = 0xFFu;
    bool rooted = false;
    bool slowed = false;
    bool tremor = false;
    float overload = 0.0f;
    bool any() const {
        return exposed || rooted || slowed || tremor || overload > 0.0f;
    }
};

const char* exposure_label(const BodySignals& sig) {
    if (sig.exposedChannel == static_cast<std::uint8_t>(game::DamageChannel::Fire))
        return "ОЖОГ";
    if (sig.exposedChannel == static_cast<std::uint8_t>(game::DamageChannel::Chemistry)) {
        if (sig.exposedGas)
            return sig.chemMaskSpent ? "ГАЗ · ИП-4 ПУСТ" : "ГАЗ";
        return "КИСЛОТА";
    }
    if (sig.exposedChannel == static_cast<std::uint8_t>(game::DamageChannel::Psi))
        return "ПСИ-СРЕДА";
    return sig.chemMaskSpent ? "СРЕДА · ФИЛЬТР 0%" : "СРЕДА";
}

BodySignals sample_body_signals(const HudContext& c) {
    BodySignals out{};
    if (!c.reg || c.player == entt::null || !c.reg->valid(c.player)) return out;
    if (const auto* exp = c.reg->try_get<const game::MatterExposure>(c.player)) {
        if (exp->debt > 0.0f || exp->elapsed < 0.25f) {
            out.exposed = true;
            out.exposedChannel = exp->channel;
            out.exposedGas = exp->gas;
            const game::NpcRef* nr = live_ref(c);
            const game::Inventory* inv =
                nr != nullptr ? &static_cast<const game::NpcPool*>(c.pool)->inventory(nr->id)
                              : nullptr;
            const auto* eq = c.reg->try_get<const game::Equipped>(c.player);
            if (inv && eq) {
                const int idx = game::equipped_index(*inv, *eq, game::kSenseSlot);
                if (idx >= 0) {
                    const game::ItemSlot& s = inv->slots[static_cast<std::size_t>(idx)];
                    const std::size_t chemCh =
                        static_cast<std::size_t>(game::DamageChannel::Chemistry);
                    if (game::item_valid(s.item) &&
                        game::item_def(s.item).resist[chemCh] > 0 &&
                        game::item_charge_max(s.item) > 0 &&
                        game::wear255(s.item, s.charge) == 0) {
                        out.chemMaskSpent = true;
                    }
                }
            }
        }
    }
    if (const auto* ex = c.reg->try_get<const game::Exertion>(c.player)) {
        if (ex->overload > 0.0f) out.overload = ex->overload;
    }
    out.rooted = locked_now<MoveLock>(*c.reg, c.player, c.tick);
    if (const auto* fx = c.reg->try_get<const game::EffectSlots>(c.player)) {
        for (std::size_t i = 0; i < game::kEffectCount; ++i) {
            if (fx->until[i] <= c.tick) continue;
            const game::EffectDef& d = game::kEffectTable[i];
            if (d.durTicks == 0u) continue;
            if (d.op == game::EffectOp::Root) {
                out.rooted = true;
            } else if (d.quantity == game::Quantity::Speed &&
                       d.op == game::EffectOp::Pct && d.value < 0.0f) {
                out.slowed = true;
            } else if (d.quantity == game::Quantity::Spread &&
                       d.op == game::EffectOp::Pct && d.value > 0.0f) {
                out.tremor = true;
            }
        }
    }
    return out;
}

bool needs_live(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return false;
    const game::Needs& nd = c.pool->needs(nr->id);
    if (nd.seeded != 0 &&
        (nd.food <= game::kFoodWarnAt || nd.water <= game::kWaterWarnAt ||
         nd.sleep <= game::kSleepWarnAt || nd.pee >= game::kPeeWarnAt ||
         nd.poo >= game::kPooWarnAt)) {
        return true;
    }
    return sample_body_signals(c).any();
}

void draw_needs(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return;
    const game::Needs& nd = c.pool->needs(nr->id);
    if (nd.seeded != 0) {
        auto reserveCol = [&](float v, float warnAt) -> ImVec4 {
            if (v <= 0.0f) return crt::kDanger;
            if (v <= warnAt) return crt::kAmber;
            return crt::kPhosphorDim;
        };
        const bool narrow = ImGui::GetIO().DisplaySize.x < 680.0f;
        const float barW = std::max(narrow ? 42.0f : 52.0f,
                                    ImGui::CalcTextSize("100%").x + 12.0f);
        bool drawnAny = false;
        auto draw_need_bar = [&](const char* tag, float val, float warnAt) {
            if (val > warnAt) return;
            if (drawnAny) ImGui::SameLine();
            drawnAny = true;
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
        draw_need_bar("ЕДА", nd.food, game::kFoodWarnAt);
        draw_need_bar("ВОДА", nd.water, game::kWaterWarnAt);
        draw_need_bar("СОН", nd.sleep, game::kSleepWarnAt);
        if (nd.pee >= game::kPeeWarnAt || nd.poo >= game::kPooWarnAt) {
            const bool full = nd.pee >= game::kNeedMax || nd.poo >= game::kNeedMax;
            if (drawnAny) ImGui::SameLine();
            ImGui::TextColored(full ? crt::kDanger : crt::kAmber, "ТУАЛЕТ");
        }
    }
    const BodySignals sig = sample_body_signals(c);
    if (!sig.any()) return;
    bool tagDrawn = false;
    auto put_tag = [&](const ImVec4& col, const char* text) {
        if (tagDrawn) ImGui::SameLine(0.0f, 8.0f);
        tagDrawn = true;
        ImGui::TextColored(col, "%s", text);
    };
    if (sig.exposed) {
        put_tag(crt::kDanger, exposure_label(sig));
    }
    if (sig.overload > 0.0f) {
        char buf[32];
        const int pct = std::max(1, static_cast<int>(std::lround(sig.overload * 100.0f)));
        std::snprintf(buf, sizeof buf, "ГРУЗ +%d%%", pct);
        put_tag(sig.overload >= 0.5f ? crt::kDanger : crt::kAmber, buf);
    }
    if (sig.rooted) put_tag(crt::kDanger, "СКОВАН");
    if (sig.slowed) put_tag(crt::kAmber, "ЗАМЕДЛЕН");
    if (sig.tremor) put_tag(crt::kAmber, "ТРЕМОР");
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
    const auto* act = c.reg->try_get<const game::Acting>(c.player);
    if (!act) return nullptr;
    const game::ActWindow& body = game::act_slot(*act, game::ActSlot::Body);
    if (game::act_busy(body, c.tick) && body.action < game::kActionCount &&
        game::kActionVerb[body.action] < game::kVerbCount)
        return &body;
    constexpr game::ActSlot kHands[] = {game::ActSlot::HandR, game::ActSlot::HandL};
    for (game::ActSlot slot : kHands) {
        const game::ActWindow& hw = game::act_slot(*act, slot);
        if (game::act_busy(hw, c.tick) && hw.action == game::kActReload)
            return &hw;
    }
    return nullptr;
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

bool speech_live(const HudContext& c) {
    if (has_non_ws(c.speechLine)) return true;
    float a = 0.0f;
    return !c.safeNoFlicker && line_fade_visible(g_speechFade, c, a);
}

void draw_speech(const HudContext& c) {
    float alpha = 0.0f;
    line_fade_step(g_speechFade, c.speechLine, c, alpha);
    if (alpha <= 0.0f) return;
    const float wrapW = hud_corner_wrap_w();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    ImVec4 col = crt::kPhosphorDim;
    col.w *= alpha;
    ImGui::TextColored(col, "%s", g_speechFade.text);
    ImGui::PopTextWrapPos();
}

HudElement g_elements[] = {
    {"crosshair", "Прицел",             HudSlot::Center,     true, draw_crosshair},
    {"speech",    "Речь рядом",         HudSlot::SpeechFeed, true, draw_speech, speech_live},
    {"health",    "Здоровье",           HudSlot::BottomLeft, true, draw_health},
    {"needs",     "Потребности",        HudSlot::BottomLeft, true, draw_needs, needs_live},
    {"interact",  "Подсказка действия", HudSlot::Center,     true, draw_interact, interact_live},
    {"deed",      "Полоса действия",    HudSlot::Center,     true, draw_deed, deed_live},
};

void begin_slot_window(HudSlot slot, float speechBottomY) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    // 0.75 × кегль: 12 px при базовых 16 px, тянется за uiScale 0.85..1.35
    const float kPad = std::clamp(ImGui::GetFontSize() * 0.75f, 8.0f, 24.0f);
    ImVec2 pos{0.0f, 0.0f}, pivot{0.0f, 0.0f};
    const char* id = "";
    switch (slot) {
    case HudSlot::SpeechFeed:
        pos = {kPad, std::max(80.0f, speechBottomY)};
        pivot = {0, 1}; id = "##hud_sf"; break;
    case HudSlot::BottomLeft:
        pos = {kPad, ds.y - kPad}; pivot = {0, 1}; id = "##hud_bl"; break;
    case HudSlot::Center:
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
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float kPad = std::clamp(ImGui::GetFontSize() * 0.75f, 8.0f, 24.0f);
    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    float speechBottomY = std::max(80.0f, ds.y - kPad - lineH * 5.6f - 28.0f);
    // BottomLeft рисуется раньше SpeechFeed: реплики встают над его настоящей высотой.
    constexpr HudSlot kSlots[] = {HudSlot::BottomLeft, HudSlot::SpeechFeed, HudSlot::Center};
    for (HudSlot slot : kSlots) {
        bool opened = false;
        for (const HudElement& el : g_elements) {
            if (el.slot != slot || !el.on) continue;
            if (el.live && !el.live(ctx)) continue;
            if (el.draw == draw_crosshair) {
                if (!ctx.hideCrosshair) el.draw(ctx);
                continue;
            }
            if (!opened) { begin_slot_window(slot, speechBottomY); opened = true; }
            el.draw(ctx);
        }
        if (opened) {
            if (slot == HudSlot::BottomLeft) {
                speechBottomY = std::max(80.0f, ImGui::GetWindowPos().y - kPad);
            }
            ImGui::End();
        }
    }
}

}
