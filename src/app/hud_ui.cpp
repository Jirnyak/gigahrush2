#include "app/hud_ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <imgui.h>

#include "game/action.h"
#include "game/combat.h"
#include "game/damage.h"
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
#include "render/imgui_layer.h"
#include "world/types.h"

namespace giga {

namespace {

const game::NpcRef* live_ref(const HudContext& c) {
    if (!c.reg || !c.pool || c.player == entt::null || !c.reg->valid(c.player))
        return nullptr;
    const auto* nr = c.reg->try_get<const game::NpcRef>(c.player);
    return (nr && c.pool->valid(nr->id)) ? nr : nullptr;
}

std::size_t utf8_prefix_by_chars(const char* s, std::size_t maxChars,
                                 std::size_t maxBytes) {
    if (!s || maxChars == 0u || maxBytes == 0u) return 0u;
    std::size_t chars = 0u;
    std::size_t bytes = 0u;
    while (s[bytes] != '\0' && chars < maxChars) {
        const unsigned char b = static_cast<unsigned char>(s[bytes]);
        std::size_t step = 1u;
        if ((b & 0x80u) == 0u) step = 1u;
        else if ((b & 0xE0u) == 0xC0u) step = 2u;
        else if ((b & 0xF0u) == 0xE0u) step = 3u;
        else if ((b & 0xF8u) == 0xF0u) step = 4u;
        if (bytes + step > maxBytes) break;
        bool intact = true;
        for (std::size_t k = 1u; k < step; ++k) {
            if ((static_cast<unsigned char>(s[bytes + k]) & 0xC0u) != 0x80u) {
                intact = false;
                break;
            }
        }
        if (!intact) break;
        bytes += step;
        ++chars;
    }
    return bytes;
}

void format_short_item_name(const char* name, std::size_t maxChars, char* out,
                            std::size_t cap) {
    if (!out || cap == 0u) return;
    if (!name || !name[0]) {
        out[0] = '\0';
        return;
    }
    const std::size_t fullBytes = std::strlen(name);
    const std::size_t prefixBytes =
        utf8_prefix_by_chars(name, maxChars, cap - 1u);
    if (prefixBytes >= fullBytes) {
        std::memcpy(out, name, prefixBytes);
        out[prefixBytes] = '\0';
        return;
    }
    constexpr char kEllipsis[] = "…";
    constexpr std::size_t kEllipsisBytes = sizeof(kEllipsis) - 1u;
    const std::size_t cutChars = maxChars > 1u ? maxChars - 1u : 1u;
    const std::size_t room =
        cap > kEllipsisBytes + 1u ? cap - kEllipsisBytes - 1u : 0u;
    const std::size_t cutBytes = utf8_prefix_by_chars(name, cutChars, room);
    if (cutBytes > 0u) std::memcpy(out, name, cutBytes);
    if (cutBytes + kEllipsisBytes < cap) {
        std::memcpy(out + cutBytes, kEllipsis, kEllipsisBytes);
        out[cutBytes + kEllipsisBytes] = '\0';
    } else {
        out[cutBytes] = '\0';
    }
}

const char* hud_inv_key(const HudContext& c) {
    return (c.keyInventory && c.keyInventory[0]) ? c.keyInventory : "I";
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

struct HpFlashState {
    game::NpcId npcId = game::kInvalidNpc;
    std::int16_t prevHp = -1;
    float timer = 0.0f;
    float maxDur = 0.45f;
    int delta = 0;
    bool isHeal = false;
};

HpFlashState g_hpFlash{};

float hud_psi01(const HudContext& c) {
    if (!c.reg || c.player == entt::null || !c.reg->valid(c.player)) return 1.0f;
    const auto* rs = c.reg->try_get<const game::RpgStats>(c.player);
    if (!rs) return 1.0f;
    const std::uint16_t maxPsi = game::body_max_psi(*c.reg, c.player, c.tick);
    if (maxPsi == 0u) return 1.0f;
    return std::clamp(static_cast<float>(rs->psi) / static_cast<float>(maxPsi), 0.0f, 1.0f);
}

bool psi_fake_hp_active(const HudContext& c) {
    if (c.safeNoFlicker) return false;
    const float p = hud_psi01(c);
    if (p >= 0.25f) return false;
    // Краткое фальшивое замирание ОЗ (Eternal Darkness): ~2.4 с каждые ~14 с
    const std::uint64_t sec = c.tick / static_cast<std::uint64_t>(kSimHz);
    return (sec % 14ull) >= 11ull;
}

bool psi_ammo_glitch_active(const HudContext& c) {
    if (c.safeNoFlicker) return false;
    const float p = hud_psi01(c);
    if (p >= 0.25f) return false;
    const std::uint64_t phase = (c.tick / 16ull) % 29ull;
    return phase == 0ull || phase == 11ull;
}

float wrap_angle_pi(float a) {
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;
    a = std::fmod(a + kPi, kTwoPi);
    if (a < 0.0f) a += kTwoPi;
    return a - kPi;
}

bool reload_progress(const HudContext& c, float& frac, float& remS) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr || !c.reg) return false;
    const game::Inventory& inv = c.pool->inventory(nr->id);
    const auto* eq = c.reg->try_get<const game::Equipped>(c.player);
    const auto* act = c.reg->try_get<const game::Acting>(c.player);
    if (!eq || !act) return false;
    for (int h = 0; h < 2; ++h) {
        const game::ItemId hi = game::equipped_hand(inv, *eq, h == 1);
        const game::RangedDef* rd = game::ranged_for_item(hi);
        if (!rd || game::ranged_is_thrown(hi)) continue;
        const game::ActSlot hs = h == 1 ? game::ActSlot::HandR : game::ActSlot::HandL;
        if (game::acting_what(*act, hs, c.tick) != game::kActReload) continue;
        const game::ActWindow& rw = game::act_slot(*act, hs);
        const std::uint64_t el = game::act_elapsed(rw, c.tick);
        const std::uint64_t rem = el < rw.durTicks ? rw.durTicks - el : 0u;
        frac = rw.durTicks > 0
                   ? std::clamp(static_cast<float>(el) / static_cast<float>(rw.durTicks),
                                0.0f, 1.0f)
                   : 0.0f;
        remS = static_cast<float>(rem) * static_cast<float>(giga::kSimStepMs) * 0.001f;
        return true;
    }
    return false;
}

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
            g_hpFlash.timer = 0.70f;
            g_hpFlash.maxDur = 0.70f;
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
    const float safeMul = c.safeNoFlicker ? 0.45f : 1.0f;
    const int edgeAlpha = static_cast<int>(
        std::clamp(t, 0.0f, 1.0f) * (g_hpFlash.isHeal ? 96.0f : 155.0f) * safeMul);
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

    // Красная дуга полученного урона вокруг перекрестия
    if (!g_hpFlash.isHeal && !c.hideCrosshair) {
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        const ImVec2 center{ds.x * 0.5f, ds.y * 0.5f};
        const float radius = 34.0f;
        const int arcAlpha = static_cast<int>(std::clamp(t, 0.0f, 1.0f) * 230.0f * safeMul);
        const ImU32 arcCol = IM_COL32(240, 52, 58, arcAlpha);
        fg->PathClear();
        fg->PathArcTo(center, radius, 0.25f, 1.32f, 12);
        fg->PathStroke(arcCol, 0, 3.0f);
        fg->PathClear();
        fg->PathArcTo(center, radius, 1.82f, 2.89f, 12);
        fg->PathStroke(arcCol, 0, 3.0f);
    }

    if (g_hpFlash.delta != 0) {
        char dTxt[32];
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

void draw_crosshair(const HudContext& c) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const ImVec2 center{ds.x * 0.5f, ds.y * 0.5f};
    ImVec4 colV = crt::kPhosphor;
    colV.w = 0.85f;

    bool anyEmptyMag = false;
    if (const game::NpcRef* nr = live_ref(c)) {
        const game::Inventory& inv = c.pool->inventory(nr->id);
        if (const auto* eq = c.reg->try_get<const game::Equipped>(c.player)) {
            for (int h = 0; h < 2; ++h) {
                const game::ItemId hi = game::equipped_hand(inv, *eq, h == 1);
                const game::RangedDef* rd = game::ranged_for_item(hi);
                if (rd && !game::ranged_is_thrown(hi)) {
                    const int at = game::equipped_index(inv, *eq, game::hand_slot(h == 1));
                    const std::uint32_t mag =
                        (at >= 0 && at < game::kInvSlots) ? game::charge_of(inv.slots[at]) : 0u;
                    if (mag == 0u) anyEmptyMag = true;
                }
            }
        }
    }
    if (anyEmptyMag) {
        colV = crt::kAmber;
        colV.w = 0.90f;
    }

    const ImU32 col = ImGui::GetColorU32(colV);
    constexpr float kGap = 3.0f, kLen = 7.0f;
    dl->AddLine({center.x - kGap - kLen, center.y}, {center.x - kGap, center.y}, col, 1.25f);
    dl->AddLine({center.x + kGap, center.y}, {center.x + kGap + kLen, center.y}, col, 1.25f);
    dl->AddLine({center.x, center.y - kGap - kLen}, {center.x, center.y - kGap}, col, 1.25f);
    dl->AddLine({center.x, center.y + kGap}, {center.x, center.y + kGap + kLen}, col, 1.25f);

    float tagY = center.y + 16.0f;
    float reloadFrac = 0.0f, reloadRemS = 0.0f;
    if (reload_progress(c, reloadFrac, reloadRemS)) {
        constexpr float kReloadRadius = 26.0f;
        constexpr float kHalfPi = 1.57079637050724029541f;
        dl->PathClear();
        dl->PathArcTo(center, kReloadRadius, -kHalfPi,
                      -kHalfPi + 6.28318530717958647692f * reloadFrac, 24);
        dl->PathStroke(crt::kAmberU32, 0, 2.5f);
        char rTxt[48];
        std::snprintf(rTxt, sizeof rTxt, "[ЗАРЯЖАНИЕ %.1fс]",
                      static_cast<double>(reloadRemS));
        const ImVec2 rsz = ImGui::CalcTextSize(rTxt);
        dl->AddText(ImVec2(center.x - rsz.x * 0.5f, tagY), crt::kAmberU32, rTxt);
        tagY += rsz.y + 2.0f;
    }
    if (anyEmptyMag) {
        const char* tag = "[МАГАЗИН ПУСТ · R]";
        const ImVec2 sz = ImGui::CalcTextSize(tag);
        dl->AddText(ImVec2(center.x - sz.x * 0.5f, tagY), crt::kAmberU32, tag);
    }

    if (c.freeCursorHint) {
        char banner[160];
        const char* mk = (c.keyMouselook && c.keyMouselook[0]) ? c.keyMouselook : "Tab";
        std::snprintf(banner, sizeof banner,
                      "[%s] Курсор свободен: нажмите %s, чтобы вернуть обзор", mk, mk);
        const ImVec2 bsz = ImGui::CalcTextSize(banner);
        const float bx = ds.x * 0.5f - bsz.x * 0.5f;
        const float by = std::max(62.0f, ds.y * 0.12f);
        dl->AddRectFilled(ImVec2(bx - 12.0f, by - 6.0f),
                          ImVec2(bx + bsz.x + 12.0f, by + bsz.y + 6.0f),
                          IM_COL32(8, 20, 10, 228), 2.0f);
        dl->AddRect(ImVec2(bx - 12.0f, by - 6.0f),
                    ImVec2(bx + bsz.x + 12.0f, by + bsz.y + 6.0f),
                    crt::kAmberU32, 2.0f, 0, 1.5f);
        dl->AddText(ImVec2(bx, by), crt::kAmberU32, banner);
    }
}

bool compass_live(const HudContext& c) {
    return c.compassValid;
}

void draw_compass(const HudContext& c) {
    if (!c.compassValid) return;
    const float w = std::clamp(ImGui::GetIO().DisplaySize.x * 0.24f, 220.0f, 340.0f);
    const float h = c.liftBeaconValid ? 42.0f : 28.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + w, p0.y + h);
    ImGui::Dummy(ImVec2(w, h));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(p0, p1, true);

    const float cx = (p0.x + p1.x) * 0.5f;
    const float lineY = p0.y + 24.0f;
    constexpr float kFovSpanRad = 2.094395f; // 120 deg видимой ленты
    const float pxPerRad = w / kFovSpanRad;

    dl->AddLine(ImVec2(p0.x, lineY), ImVec2(p1.x, lineY),
                crt::kCellEdgeU32, 1.0f);
    // Центральная засечка-курсор
    dl->AddTriangleFilled(ImVec2(cx - 4.0f, p0.y + 1.0f),
                          ImVec2(cx + 4.0f, p0.y + 1.0f),
                          ImVec2(cx, p0.y + 6.0f), crt::kAmberU32);

    struct DirMark { float rad; const char* lbl; bool major; };
    static constexpr float kPi = 3.14159265358979323846f;
    static constexpr DirMark kDirs[] = {
        { 0.0f,          "В",  true},
        { 0.25f * kPi,   "СВ", false},
        { 0.50f * kPi,   "С",  true},
        { 0.75f * kPi,   "СЗ", false},
        { kPi,           "З",  true},
        {-0.75f * kPi,   "ЮЗ", false},
        {-0.50f * kPi,   "Ю",  true},
        {-0.25f * kPi,   "ЮВ", false},
    };
    ImFont* sm = gpu::imgui_font_small();
    if (sm) ImGui::PushFont(sm);
    for (const DirMark& dm : kDirs) {
        const float rel = wrap_angle_pi(dm.rad - c.yawRad);
        const float x = cx - rel * pxPerRad;
        if (x < p0.x - 16.0f || x > p1.x + 16.0f) continue;
        dl->AddLine(ImVec2(x, lineY - (dm.major ? 7.0f : 4.0f)),
                    ImVec2(x, lineY),
                    dm.major ? crt::kPhosphorU32 : crt::kPhosphorDimU32, 1.0f);
        const ImVec2 tsz = ImGui::CalcTextSize(dm.lbl);
        dl->AddText(ImVec2(x - tsz.x * 0.5f, p0.y + 5.0f),
                    dm.major ? crt::kPhosphorU32 : crt::kPhosphorDimU32, dm.lbl);
    }

    if (c.liftBeaconValid) {
        const float rel = wrap_angle_pi(c.liftBearingRad - c.yawRad);
        const float rawX = cx - rel * pxPerRad;
        const float clampX = std::clamp(rawX, p0.x + 28.0f, p1.x - 28.0f);
        const char* arrow = rawX < p0.x + 18.0f ? "◀" : (rawX > p1.x - 18.0f ? "▶" : "▲");
        char lbuf[48];
        std::snprintf(lbuf, sizeof lbuf, "%s Л%.0fм", arrow,
                      static_cast<double>(std::max(0.0f, c.liftDistM)));
        const ImVec2 lsz = ImGui::CalcTextSize(lbuf);
        const float lx = std::clamp(clampX - lsz.x * 0.5f, p0.x + 2.0f, p1.x - lsz.x - 2.0f);
        const float ly = lineY + 2.0f;
        dl->AddRectFilled(ImVec2(lx - 2.0f, ly),
                          ImVec2(lx + lsz.x + 2.0f, ly + lsz.y + 1.0f),
                          IM_COL32(12, 20, 6, 210));
        dl->AddText(ImVec2(lx, ly), crt::kAmberU32, lbuf);
    }
    if (sm) ImGui::PopFont();
    dl->PopClipRect();
}

bool hotbar_live(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return false;
    const game::Inventory& inv = c.pool->inventory(nr->id);
    for (std::int8_t s : c.hotbarSlots) {
        if (s >= 0 && s < game::kInvSlots &&
            game::item_valid(inv.slots[s].item) && inv.slots[s].count > 0u)
            return true;
    }
    return false;
}

void draw_hotbar(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return;
    const game::Inventory& inv = c.pool->inventory(nr->id);
    const auto* eq = c.reg->try_get<const game::Equipped>(c.player);
    ImFont* sm = gpu::imgui_font_small();
    if (sm) ImGui::PushFont(sm);
    for (std::size_t i = 0; i < c.hotbarSlots.size(); ++i) {
        if (i > 0u) ImGui::SameLine();
        const std::int8_t s = c.hotbarSlots[i];
        const bool valid = s >= 0 && s < game::kInvSlots &&
                           game::item_valid(inv.slots[s].item) &&
                           inv.slots[s].count > 0u;
        const bool equipped = valid && eq != nullptr && game::equip_holds(*eq, static_cast<std::size_t>(s));
        if (valid) {
            const game::ItemSlot& sl = inv.slots[s];
            const game::RangedDef* rd = game::ranged_for_item(sl.item);
            char shortName[64];
            if (rd && !game::ranged_is_thrown(sl.item)) {
                format_short_item_name(game::item_name(sl.item), 10u, shortName, sizeof shortName);
                const std::uint32_t mag = game::charge_of(sl);
                ImGui::TextColored(mag == 0u ? crt::kDanger
                                             : (equipped ? crt::kAmber : crt::kPhosphor),
                                   "[%zu] %s %u/%u", i + 1u, shortName,
                                   static_cast<unsigned>(mag),
                                   static_cast<unsigned>(rd->magazine));
            } else if (sl.count > 1u) {
                format_short_item_name(game::item_name(sl.item), 10u, shortName, sizeof shortName);
                ImGui::TextColored(equipped ? crt::kAmber : crt::kPhosphor,
                                   "[%zu] %s ×%u", i + 1u, shortName,
                                   static_cast<unsigned>(sl.count));
            } else {
                format_short_item_name(game::item_name(sl.item), 12u, shortName, sizeof shortName);
                ImGui::TextColored(equipped ? crt::kAmber : crt::kPhosphor,
                                   "[%zu] %s", i + 1u, shortName);
            }
        } else {
            ImGui::TextColored(crt::kMuted, "[%zu] —", i + 1u);
        }
    }
    if (sm) ImGui::PopFont();
}

void draw_health(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return;
    const bool fakeHp = psi_fake_hp_active(c);
    const std::int16_t realHp = c.pool->hp(nr->id);
    const std::int16_t mx = c.pool->max_hp(nr->id);
    const std::int16_t hp = (fakeHp && realHp > 0 && mx > 0) ? mx : realHp;
    const float frac = mx > 0
                           ? std::clamp(static_cast<float>(hp > 0 ? hp : 0) /
                                            static_cast<float>(mx),
                                        0.0f, 1.0f)
                           : 0.0f;
    const ImVec4 barCol = hp <= 0        ? crt::kDanger
                        : fakeHp         ? crt::kAmber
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
        ImGui::TextColored((frac <= 0.25f || fakeHp) ? crt::kAmber : crt::kPhosphor, "ЗДР %d/%d",
                           hp, mx);
    if (c.reg && c.player != entt::null && c.reg->valid(c.player)) {
        if (const auto* rs = c.reg->try_get<const game::RpgStats>(c.player)) {
            const std::uint32_t pts =
                static_cast<std::uint32_t>(rs->attrPoints) + game::perk_points(*rs);
            if (pts > 0u) {
                ImGui::SameLine();
                ImGui::TextColored(crt::kAmber, "· УР. %u (+%u) [%s]",
                                   static_cast<unsigned>(rs->level),
                                   static_cast<unsigned>(pts),
                                   c.keyInventory ? c.keyInventory : "I");
            }
        }
    }
}

bool needs_live(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return false;
    const game::Needs& nd = c.pool->needs(nr->id);
    if (nd.seeded == 0) return false;
    return nd.food <= game::kFoodWarnAt || nd.water <= game::kWaterWarnAt ||
           nd.sleep <= game::kSleepWarnAt || nd.pee >= game::kPeeWarnAt ||
           nd.poo >= game::kPooWarnAt;
}

void draw_needs(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return;
    const game::Needs& nd = c.pool->needs(nr->id);
    if (nd.seeded == 0) return;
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
        ImGui::TextColored(full ? crt::kDanger : crt::kAmber, "ТУАЛЕТ [%s]",
                           c.keyRelief ? c.keyRelief : "P");
    }
}

bool psi_live(const HudContext& c) {
    return hud_psi01(c) < 0.85f;
}

void draw_psi(const HudContext& c) {
    if (!c.reg || c.player == entt::null || !c.reg->valid(c.player)) return;
    const auto* rs = c.reg->try_get<const game::RpgStats>(c.player);
    if (!rs) return;
    const std::uint16_t maxPsi = game::body_max_psi(*c.reg, c.player, c.tick);
    const float p01 = maxPsi > 0u
                          ? std::clamp(static_cast<float>(rs->psi) / static_cast<float>(maxPsi),
                                       0.0f, 1.0f)
                          : 1.0f;
    if (p01 < 0.30f) {
        ImGui::TextColored(crt::kDanger, "ПСИ %u/%u [ПОМЕХИ]", rs->psi, maxPsi);
    } else if (p01 < 0.55f) {
        ImGui::TextColored(crt::kAmber, "ПСИ %u/%u [СДВИГ]", rs->psi, maxPsi);
    } else {
        ImGui::TextColored(crt::kPhosphorDim, "ПСИ %u/%u", rs->psi, maxPsi);
    }
}

bool hands_live(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return false;
    const auto* eq = c.reg->try_get<const game::Equipped>(c.player);
    if (!eq) return false;
    const game::Inventory& inv = c.pool->inventory(nr->id);
    return game::equipped_hand(inv, *eq, false) != game::kInvalidItem ||
           game::equipped_hand(inv, *eq, true) != game::kInvalidItem;
}

void draw_hands(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return;
    const game::Inventory& inv = c.pool->inventory(nr->id);
    const auto* eq = c.reg->try_get<const game::Equipped>(c.player);
    if (!eq) return;
    const float wrapW = hud_corner_wrap_w();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);

    for (int h = 0; h < 2; ++h) {
        const game::ItemId hi = game::equipped_hand(inv, *eq, h == 1);
        if (hi == game::kInvalidItem) continue;
        const char* tag = h == 1 ? "ПКМ" : "ЛКМ";
        const game::RangedDef* rd = game::ranged_for_item(hi);
        if (rd && !game::ranged_is_thrown(hi)) {
            const int at = game::equipped_index(inv, *eq, game::hand_slot(h == 1));
            const game::ActSlot hs =
                h == 1 ? game::ActSlot::HandR : game::ActSlot::HandL;
            const auto* act = c.reg->try_get<const game::Acting>(c.player);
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
                const bool psiGlitch = psi_ammo_glitch_active(c);
                if (psiGlitch) {
                    ImGui::TextColored(crt::kAmber, "%s: %s  \?\?/%u [СБОЙ]", tag,
                                       game::item_name(hi), rd->magazine);
                } else {
                    ImGui::TextColored(mag == 0u ? crt::kDanger : crt::kPhosphor,
                                       "%s: %s  %u/%u%s", tag, game::item_name(hi),
                                       mag, rd->magazine,
                                       mag == 0u ? " [ПУСТО]" : "");
                }
            }
        } else if (rd) {
            ImGui::TextColored(crt::kPhosphor, "%s: %s", tag, game::item_name(hi));
        } else {
            ImGui::TextColored(crt::kPhosphorDim, "%s: %s", tag, game::item_name(hi));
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

bool hud_effect_is_penalty(std::size_t idx) {
    if (idx >= game::kEffectCount) return false;
    const game::EffectDef& ef = game::kEffectTable[idx];
    if (ef.op == game::EffectOp::Root) return true;
    if (ef.op == game::EffectOp::Bar) return ef.value < 0.0f;
    const float delta =
        (ef.op == game::EffectOp::Inv) ? (1.0f / (1.0f + ef.value) - 1.0f) : ef.value;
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

bool player_critically_wounded(const HudContext& c) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr) return false;
    const std::int16_t hp = c.pool->hp(nr->id);
    const std::int16_t mx = c.pool->max_hp(nr->id);
    return hp > 0 && mx > 0 && static_cast<int>(hp) * 4 <= static_cast<int>(mx);
}

bool hud_effect_drains_hp(std::size_t idx) {
    if (idx >= game::kEffectCount) return false;
    const game::EffectDef& ef = game::kEffectTable[idx];
    return ef.op == game::EffectOp::Bar && ef.quantity == game::Quantity::Hp &&
           ef.value < 0.0f;
}

bool player_has_hp_drain_effect(const HudContext& c) {
    const game::EffectSlots* fx = hud_effects(c);
    if (!fx) return false;
    for (std::size_t i = 0; i < game::kEffectCount; ++i) {
        if (c.tick < fx->until[i] && hud_effect_drains_hp(i)) return true;
    }
    return false;
}

bool head_gear_wear_pct(const HudContext& c, int& outPct) {
    outPct = 100;
    const game::NpcRef* nr = live_ref(c);
    if (!nr || !c.reg) return false;
    const auto* eq = c.reg->try_get<const game::Equipped>(c.player);
    if (!eq) return false;
    const game::Inventory& inv = c.pool->inventory(nr->id);
    const int idx = game::equipped_index(inv, *eq, game::role_slot(game::FormRole::Sense));
    if (idx < 0 || idx >= game::kInvSlots) return false;
    const game::ItemSlot& sl = inv.slots[idx];
    if (!game::item_valid(sl.item) || sl.count == 0u) return false;
    if (game::item_charge_max(sl.item) == 0u || game::item_charge_capacity(sl.item))
        return false;
    outPct = static_cast<int>(game::wear255(sl.item, sl.charge)) * 100 / 255;
    return true;
}

bool find_worn_equipped_item(const HudContext& c, game::ItemId& outItem,
                             int& outPct) {
    const game::NpcRef* nr = live_ref(c);
    if (!nr || !c.reg) return false;
    const auto* eq = c.reg->try_get<const game::Equipped>(c.player);
    if (!eq) return false;
    const game::Inventory& inv = c.pool->inventory(nr->id);
    int worstPct = 101;
    game::ItemId worstItem = game::kInvalidItem;
    for (std::uint8_t idx : eq->at) {
        if (idx >= game::kInvSlots) continue;
        const game::ItemSlot& sl = inv.slots[idx];
        if (!game::item_valid(sl.item) || sl.count == 0u) continue;
        if (game::item_charge_max(sl.item) == 0u ||
            game::item_charge_capacity(sl.item))
            continue;
        const std::uint8_t w = game::wear255(sl.item, sl.charge);
        if (w > 51u) continue;
        const int pct = static_cast<int>(w) * 100 / 255;
        if (pct < worstPct) {
            worstPct = pct;
            worstItem = sl.item;
        }
    }
    if (worstItem == game::kInvalidItem) return false;
    outItem = worstItem;
    outPct = worstPct;
    return true;
}

bool player_gas_unprotected(const HudContext& c, int& outChemResist,
                            game::ItemId& outHeadItem, bool& outHeadIntact) {
    outChemResist = -100;
    outHeadItem = game::kInvalidItem;
    outHeadIntact = false;
    const game::NpcRef* nr = live_ref(c);
    const game::Equipped* eq =
        (c.reg && c.player != entt::null && c.reg->valid(c.player))
            ? c.reg->try_get<const game::Equipped>(c.player)
            : nullptr;
    if (nr && eq) {
        outHeadItem = game::equipped_item(c.pool->inventory(nr->id), *eq,
                                          game::role_slot(game::FormRole::Sense));
        outHeadIntact =
            game::equipped_intact_index(c.pool->inventory(nr->id), *eq,
                                        game::role_slot(game::FormRole::Sense)) >= 0;
    }
    if (c.reg && c.player != entt::null && c.reg->valid(c.player)) {
        if (const auto* ar = c.reg->try_get<const game::Armour>(c.player)) {
            outChemResist =
                ar->resist[static_cast<std::size_t>(game::DamageChannel::Chemistry)];
            if (outChemResist > 95) outChemResist = 95;
        }
    }
    const bool mask = outHeadIntact && game::item_valid(outHeadItem);
    return c.gas.valid && c.gas.gas > 0 && (!mask || outChemResist < 50);
}

void draw_hazard_edge_vignette(const HudContext& c) {
    if (g_hpFlash.timer > 0.0f) return;
    int chemRes = -100;
    game::ItemId headIt = game::kInvalidItem;
    bool headOk = false;
    const bool toxicUnprotected =
        player_gas_unprotected(c, chemRes, headIt, headOk);
    int headWearPct = 100;
    const bool headHasWear = head_gear_wear_pct(c, headWearPct);
    const bool filterNearEmpty =
        c.gas.valid && c.gas.gas > 0 && headOk && headHasWear && headWearPct <= 15;
    const bool critWound =
        player_critically_wounded(c) || player_has_hp_drain_effect(c);
    if (!toxicUnprotected && !filterNearEmpty && !critWound) return;

    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    if (ds.x <= 0.0f || ds.y <= 0.0f) return;
    const float wave =
        c.safeNoFlicker
            ? 0.55f
            : (0.45f + 0.55f * (0.5f + 0.5f * std::sin(static_cast<float>(c.tick) * 0.025f)));
    const bool gasWarn = toxicUnprotected || filterNearEmpty;
    const int alpha = static_cast<int>(
        std::clamp(wave * (gasWarn ? 92.0f : 76.0f), 18.0f, 110.0f));
    const ImU32 colEdge = gasWarn ? IM_COL32(196, 178, 32, alpha)
                                  : IM_COL32(195, 26, 34, alpha);
    const ImU32 colClear = gasWarn ? IM_COL32(196, 178, 32, 0)
                                   : IM_COL32(195, 26, 34, 0);
    const float bandX = std::clamp(ds.x * 0.06f, 20.0f, 76.0f);
    const float bandY = std::clamp(ds.y * 0.07f, 20.0f, 76.0f);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(ds.x, bandY), colEdge, colEdge, colClear, colClear);
    dl->AddRectFilledMultiColor(ImVec2(0.0f, ds.y - bandY), ImVec2(ds.x, ds.y), colClear, colClear, colEdge, colEdge);
    dl->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(bandX, ds.y), colEdge, colClear, colClear, colEdge);
    dl->AddRectFilledMultiColor(ImVec2(ds.x - bandX, 0.0f), ImVec2(ds.x, ds.y), colClear, colEdge, colEdge, colClear);
}

bool status_live(const HudContext& c) {
    if (player_critically_wounded(c) || c.carryFrac > 0.90f) return true;
    game::ItemId wornIt = game::kInvalidItem;
    int wornPct = 100;
    if (find_worn_equipped_item(c, wornIt, wornPct)) return true;
    if (const game::EffectSlots* fx = hud_effects(c);
        fx != nullptr && game::effects_any(*fx, c.tick))
        return true;
    return c.gas.valid && (c.gas.gas > 0 || c.gas.water >= kWaterWarnSubs);
}

void draw_status(const HudContext& c) {
    int chemResist = -100;
    game::ItemId headItem = game::kInvalidItem;
    bool headIntact = false;
    (void)player_gas_unprotected(c, chemResist, headItem, headIntact);

    const float slowPulse =
        c.safeNoFlicker
            ? 1.0f
            : (0.78f + 0.22f * std::sin(static_cast<float>(c.tick) * 0.02f));
    const char* invKey = hud_inv_key(c);

    if (player_critically_wounded(c)) {
        ImVec4 wc = crt::kDanger;
        wc.w = slowPulse;
        ImGui::TextColored(wc, "[РАНА: АПТЕЧКА ИЛИ БИНТ · %s / 1-5]", invKey);
    }
    if (c.carryFrac > 1.0f) {
        const int carryPct = static_cast<int>(std::lround(c.carryFrac * 100.0f));
        ImGui::TextColored(crt::kDanger, "[ПЕРЕГРУЗ %d%% · СБРОСЬТЕ ЛИШНЕЕ · %s]",
                           carryPct, invKey);
    } else if (c.carryFrac > 0.90f) {
        const int carryPct = static_cast<int>(std::lround(c.carryFrac * 100.0f));
        ImGui::TextColored(crt::kAmber, "[ГРУЗ %d%% · ПОЧТИ ПРЕДЕЛ]", carryPct);
    }
    {
        game::ItemId wornIt = game::kInvalidItem;
        int wornPct = 100;
        if (find_worn_equipped_item(c, wornIt, wornPct)) {
            if (wornPct <= 0) {
                ImVec4 bc = crt::kDanger;
                bc.w = slowPulse;
                ImGui::TextColored(bc, "[СЛОМАНО: %s · ЗАМЕНИТЕ %s]",
                                   game::item_name(wornIt), invKey);
            } else {
                ImGui::TextColored(crt::kAmber, "[ИЗНОС: %s %d%%]",
                                   game::item_name(wornIt), wornPct);
            }
        }
    }
    if (c.gas.valid) {
        if (c.gas.gas > 0) {
            const bool mask = headIntact && game::item_valid(headItem);
            int headWearPct = 100;
            const bool headHasWear = head_gear_wear_pct(c, headWearPct);
            if (mask && chemResist >= 50) {
                if (headHasWear && headWearPct <= 10) {
                    ImVec4 gc = crt::kDanger;
                    gc.w = slowPulse;
                    ImGui::TextColored(
                        gc, "[ГАЗ · ФИЛЬТР %d%% · СРОЧНО СМЕНИТЕ %s / 1-5]",
                        headWearPct, invKey);
                } else if (headHasWear && headWearPct <= 25) {
                    ImGui::TextColored(
                        crt::kAmber, "[ГАЗ · %s НА ИСХОДЕ (%d%%) · ЗАПАС %s]",
                        game::item_name(headItem), headWearPct, invKey);
                } else if (headHasWear) {
                    ImGui::TextColored(
                        crt::kPhosphor, "[ГАЗ · %s (%d%%) · ХИМ %d%%]",
                        game::item_name(headItem), headWearPct, chemResist);
                } else {
                    ImGui::TextColored(crt::kPhosphor, "[ГАЗ · %s · ХИМ %d%%]",
                                       game::item_name(headItem), chemResist);
                }
            } else if (mask) {
                ImGui::TextColored(crt::kAmber,
                                   "[ГАЗ · СЛАБЫЙ ФИЛЬТР (%d%%) · СМЕНИТЕ %s]",
                                   chemResist, invKey);
            } else if (game::item_valid(headItem) && !headIntact) {
                ImVec4 gc = crt::kDanger;
                gc.w = slowPulse;
                ImGui::TextColored(gc, "[ГАЗ · ПРОТИВОГАЗ СЛОМАН · %s]", invKey);
            } else {
                ImVec4 gc = crt::kDanger;
                gc.w = slowPulse;
                ImGui::TextColored(gc, "[ГАЗ · НАДЕНЬТЕ ИП-4 · %s / 1-5]", invKey);
            }
        }
        if (c.gas.water >= kWaterWarnSubs) {
            const bool deep = c.gas.water >= static_cast<std::uint16_t>(kSubVoxels / 2);
            ImGui::TextColored(deep ? crt::kDanger : crt::kAmber,
                               deep ? "[ЗАТОПЛЕНИЕ: ГЛУБОКО]" : "[ВОДА ПО КОЛЕНО]");
        }
    }
    if (const game::EffectSlots* fx = hud_effects(c)) {
        constexpr std::uint64_t kHz = static_cast<std::uint64_t>(kSimHz);
        for (std::size_t i = 0; i < game::kEffectCount; ++i) {
            if (c.tick >= fx->until[i]) continue;
            const std::uint64_t rem = fx->until[i] - c.tick;
            const std::uint64_t sec = rem / kHz + (rem % kHz != 0u ? 1u : 0u);
            const bool pen = hud_effect_is_penalty(i);
            if (hud_effect_drains_hp(i)) {
                ImVec4 dc = crt::kDanger;
                dc.w = slowPulse;
                ImGui::TextColored(dc, "[!] %s %lluс · ЛЕЧИТЬ [%s / 1-5]",
                                   game::kEffectNames[i],
                                   static_cast<unsigned long long>(sec), invKey);
            } else {
                ImGui::TextColored(pen ? crt::kDanger : crt::kPhosphor, "%s %s %lluс",
                                   pen ? "[-]" : "[+]", game::kEffectNames[i],
                                   static_cast<unsigned long long>(sec));
            }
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
    const auto* act = c.reg->try_get<const game::Acting>(c.player);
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
    if (!c.safeNoFlicker && hud_psi01(c) < 0.20f) {
        const std::uint64_t mod = c.tick % (35ull * static_cast<std::uint64_t>(kSimHz));
        if (mod < static_cast<std::uint64_t>(kSimHz / 2u)) return true;
    }
    return c.needsTick && c.needsTick->failed != 0;
}

void draw_samosbor_shelter_badge(bool sheltered, float pulseEff, bool safeNoFlicker) {
    ImFont* hf = gpu::imgui_font_heading();
    if (hf) ImGui::PushFont(hf);
    const char* txt = sheltered ? "В УКРЫТИИ (ГЕРМА)"
                                : "СНАРУЖИ · УКРОЙТЕСЬ В ЛИФТЕ ИЛИ ЗА ГЕРМОЙ!";
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const ImVec2 tsz = ImGui::CalcTextSize(txt);
    const float px = ds.x * 0.5f - tsz.x * 0.5f;
    const float py = std::max(96.0f, ds.y * 0.16f);
    const float padX = tsz.y * 0.8f;
    const float padY = tsz.y * 0.5f;
    const float aMul = safeNoFlicker ? 1.0f : (0.72f + 0.28f * pulseEff);
    const int a = static_cast<int>(255.0f * std::clamp(aMul, 0.0f, 1.0f));
    const ImU32 txtCol = sheltered ? IM_COL32(89, 242, 102, a) : IM_COL32(240, 75, 85, a);
    const ImU32 bgCol = sheltered ? IM_COL32(8, 20, 10, a) : IM_COL32(30, 6, 8, a);
    const ImU32 borCol = sheltered ? IM_COL32(89, 242, 102, a) : IM_COL32(230, 79, 92, a);
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    fg->AddRectFilled(ImVec2(px - padX, py - padY),
                      ImVec2(px + tsz.x + padX, py + tsz.y + padY), bgCol);
    fg->AddRect(ImVec2(px - padX, py - padY),
                ImVec2(px + tsz.x + padX, py + tsz.y + padY), borCol, 0.0f, 0, 2.0f);
    fg->AddText(ImVec2(px, py), txtCol, txt);
    if (hf) ImGui::PopFont();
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
        const float pulseEff = c.safeNoFlicker ? 1.0f : a.pulse;
        if (a.on && a.text[0]) {
            ImVec4 col = crt::kDanger;
            col.w = urgent ? (0.65f + 0.35f * pulseEff) : (0.55f + 0.45f * pulseEff);
            ImGui::TextColored(col, "%s", a.text);
        }
        if (urgent || ph == game::SamosborPhase::Aftermath) {
            if (urgent && c.shelterValid) {
                draw_samosbor_shelter_badge(c.sheltered, pulseEff, c.safeNoFlicker);
            }
            const float prog = game::samosbor_phase01(*c.samosbor);
            const std::uint32_t remMs =
                c.samosbor->phaseTotalMs > c.samosbor->phaseMs
                    ? (c.samosbor->phaseTotalMs - c.samosbor->phaseMs)
                    : 0u;
            const std::uint32_t remSec = (remMs + 999u) / 1000u;
            const char* phaseTag = ph == game::SamosborPhase::Warning
                                       ? "ДО ВОЛНЫ"
                                       : (ph == game::SamosborPhase::Active ? "ВОЛНА" : "ОТБОЙ");
            char barLbl[48];
            std::snprintf(barLbl, sizeof barLbl, "%s %02u:%02u", phaseTag,
                          static_cast<unsigned>(remSec / 60u),
                          static_cast<unsigned>(remSec % 60u));
            ImGui::PushStyleColor(
                ImGuiCol_PlotHistogram,
                ph == game::SamosborPhase::Aftermath ? crt::kAmber
                                                     : (c.sheltered ? crt::kPhosphor : crt::kDanger));
            ImGui::ProgressBar(prog, ImVec2(std::min(280.0f, maxAlertW), 16.0f), barLbl);
            ImGui::PopStyleColor();
            if (urgent) {
                const auto v = static_cast<game::SamosborVariant>(c.samosbor->variant);
                const char* vEff = game::samosbor_variant_effect_ru(v);
                if (vEff && vEff[0])
                    ImGui::TextColored(crt::kAmber, "%s", vEff);
            }
        }
    }
    if (!c.safeNoFlicker && hud_psi01(c) < 0.20f) {
        const std::uint64_t mod = c.tick % (35ull * static_cast<std::uint64_t>(kSimHz));
        if (mod < static_cast<std::uint64_t>(kSimHz / 2u)) {
            ImGui::TextColored(crt::kDanger, "!! ГЕРМА ПРОБИТА: НЕ ОГЛЯДЫВАЙСЯ !!");
        }
    }
    if (c.needsTick && c.needsTick->failed != 0)
        ImGui::TextColored(crt::kDanger, "ИСТОЩЕНИЕ: ЕШЬТЕ ИЛИ ПЕЙТЕ [%s]",
                           hud_inv_key(c));
    ImGui::PopTextWrapPos();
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
    const float dispW = ImGui::GetIO().DisplaySize.x;
    const float wrapW = (dispW >= 900.0f)
                            ? std::max(hud_corner_wrap_w(), dispW * 0.55f)
                            : hud_corner_wrap_w();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    ImGui::TextColored(crt::kPhosphorDim,
                       "[%s] Действие  [%s] Рюкзак  [%s] Книжка  [%s] Нужда  [%s] Меню",
                       c.keyInteract ? c.keyInteract : "F",
                       c.keyInventory ? c.keyInventory : "I",
                       c.keyJournal ? c.keyJournal : "J",
                       c.keyRelief ? c.keyRelief : "P",
                       c.keyMenu ? c.keyMenu : "Esc");
    ImGui::PopTextWrapPos();
}

HudElement g_elements[] = {
    {"crosshair", "Прицел",             HudSlot::Center,       true, draw_crosshair},
    {"compass",   "Компас",             HudSlot::TopCenter,    true, draw_compass, compass_live},
    {"speech",    "Речь рядом",         HudSlot::SpeechFeed,   true, draw_speech, speech_live},
    {"health",    "Здоровье",           HudSlot::BottomLeft,   true, draw_health},
    {"needs",     "Потребности",        HudSlot::BottomLeft,   true, draw_needs, needs_live},
    {"psi",       "ПСИ",                HudSlot::BottomLeft,   true, draw_psi, psi_live},
    {"hotbar",    "Быстрый пояс (1-5)", HudSlot::BottomCenter, true, draw_hotbar, hotbar_live},
    {"objective", "Текущая цель",       HudSlot::TopRight,     true, draw_objective, objective_live},
    {"hands",     "Руки",               HudSlot::BottomRight,  true, draw_hands, hands_live},
    {"hints",     "Подсказки клавиш",   HudSlot::BottomRight,  true, draw_hints, hints_live},
    {"status",    "Состояние",          HudSlot::TopLeft,      true, draw_status, status_live},
    {"interact",  "Подсказка действия", HudSlot::Center,       true, draw_interact, interact_live},
    {"deed",      "Полоса действия",    HudSlot::Center,       true, draw_deed, deed_live},
    {"alerts",    "Тревоги",            HudSlot::Center,       true, draw_alerts, alerts_live},
};

void begin_slot_window(HudSlot slot, float speechBottomY) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    // 0.75 × кегль: 12 px при базовых 16 px, тянется за uiScale 0.85..1.35
    const float kPad = std::clamp(ImGui::GetFontSize() * 0.75f, 8.0f, 24.0f);
    ImVec2 pos{0.0f, 0.0f}, pivot{0.0f, 0.0f};
    const char* id = "";
    switch (slot) {
    case HudSlot::TopLeft:
        pos = {kPad, kPad}; pivot = {0, 0}; id = "##hud_tl"; break;
    case HudSlot::TopCenter:
        pos = {ds.x * 0.5f, kPad}; pivot = {0.5f, 0}; id = "##hud_tc"; break;
    case HudSlot::TopRight:
        pos = {ds.x - kPad, kPad}; pivot = {1, 0}; id = "##hud_tr"; break;
    case HudSlot::SpeechFeed:
        // Отдельный контейнер строго выше фактического верхнего края BottomLeft —
        // появление реплик и слухов никогда не перекрывает и не сдвигает виталы.
        pos = {kPad, std::max(80.0f, speechBottomY)};
        pivot = {0, 1}; id = "##hud_sf"; break;
    case HudSlot::BottomLeft:
        pos = {kPad, ds.y - kPad}; pivot = {0, 1}; id = "##hud_bl"; break;
    case HudSlot::BottomCenter:
        pos = {ds.x * 0.5f, ds.y - kPad}; pivot = {0.5f, 1}; id = "##hud_bc"; break;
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
    draw_hazard_edge_vignette(ctx);
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float kPad = std::clamp(ImGui::GetFontSize() * 0.75f, 8.0f, 24.0f);
    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    float speechBottomY = std::max(80.0f, ds.y - kPad - lineH * 5.6f - 28.0f);
    // BottomLeft рисуется раньше SpeechFeed, чтобы SpeechFeed встал точно над его реальной высотой.
    constexpr HudSlot kSlots[] = {HudSlot::TopLeft, HudSlot::TopCenter, HudSlot::TopRight,
                                  HudSlot::BottomLeft, HudSlot::SpeechFeed,
                                  HudSlot::BottomCenter, HudSlot::BottomRight,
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
