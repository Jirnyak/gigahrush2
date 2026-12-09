#include "game/rpg.h"

#include <cmath>
#include <cstdio>

#include "core/rng.h"
#include "game/verb_table.h"

namespace giga::game {
namespace {

consteval bool sheet_laws_lawful() {
    for (const EffectDef& d : kEffectTable)
        if (d.per != kPerNone &&
            (d.per >= kAttrCount || d.durTicks != 0 || d.when != kNoCond ||
             (d.op != EffectOp::Pct && d.op != EffectOp::Inv) || quantity_is_bar(d.quantity)))
            return false;
    for (const PerkDef& p : kPerkTable)
        for (const EffectId id : p.effects)
            if (id < kEffectCount && kEffectTable[id].per != kPerNone) return false;
    return true;
}
static_assert(sheet_laws_lawful(),
              "effects.csv: закон листа (per) — pct или inv в множитель, навсегда, без условия; "
              "перк его не называет, носитель — лист");

// Зажим в u16, а не перенос: переполненный множитель читался бы как дебафф
std::uint16_t to_e3(float mult) {
    const float scaled = mult * 1000.0f;
    if (!(scaled > 0.0f)) return 0;              // also catches NaN
    const int r = static_cast<int>(scaled + 0.5f);
    return static_cast<std::uint16_t>(r > 65535 ? 65535 : r);
}

// Round-half-up into u16, the same shape `mob_table.cpp` uses.
std::uint16_t round_u16(float v) {
    if (!(v > 0.0f)) return 0;
    const int r = static_cast<int>(v + 0.5f);
    return static_cast<std::uint16_t>(r > 65535 ? 65535 : r);
}

// base * (1 + 0.22*(level-1)), rounded — the shared curve of every kill price.
std::uint32_t scale_kill_xp(std::uint32_t base, std::uint8_t level) {
    const std::uint8_t lv = level < 1 ? 1 : level;
    const float v = static_cast<float>(base) *
                    (1.0f + 0.22f * (static_cast<float>(lv) - 1.0f));
    const float r = v + 0.5f;
    return r > 4294967040.0f ? 4294967040u : static_cast<std::uint32_t>(r);
}

void credit_max_hp_gain(const RpgStats& r, std::int16_t* hp, std::int16_t* maxHp) {
    if (maxHp == nullptr) return;
    const std::int16_t newMax = static_cast<std::int16_t>(max_hp(r));
    const int diff = static_cast<int>(newMax) - static_cast<int>(*maxHp);
    *maxHp = newMax;
    if (hp == nullptr) return;
    const int gain = diff > 0 ? diff : 0;
    const int raised = static_cast<int>(*hp) + gain;
    *hp = static_cast<std::int16_t>(raised > newMax ? newMax : raised);
}

} // namespace

std::uint8_t clamp_rpg_level(int level) {
    if (level < 1) return 1;
    return static_cast<std::uint8_t>(level > kRpgLevelCap ? kRpgLevelCap : level);
}

std::uint32_t xp_for_level(std::uint8_t level) {
    if (level <= 1) return 0;
    const std::uint32_t rank = static_cast<std::uint32_t>(level) - 1u;
    return 75u + 25u * rank + 10u * rank * (rank - 1u);
}

std::uint64_t xp_total(const RpgStats& r) {
    const std::uint64_t m = r.level > 1 ? static_cast<std::uint64_t>(r.level) - 1u : 0u;
    const std::uint64_t sum = 75u * m + 25u * m * (m + 1u) / 2u +
                              (m > 0 ? 10u * (m - 1u) * m * (m + 1u) / 3u : 0u);
    return sum + r.xp;
}

std::uint16_t level_hp(std::uint8_t level) {
    const std::uint8_t lv = clamp_rpg_level(level);
    return static_cast<std::uint16_t>(kBaseHp + kHpPerLevel * (lv - 1));
}

std::uint16_t level_psi(std::uint8_t level) {
    const std::uint8_t lv = clamp_rpg_level(level);
    return static_cast<std::uint16_t>(kBasePsi + kPsiPerLevel * (lv - 1));
}

float sheet_quantity(const RpgStats& r, Quantity q) {
    float k = 1.0f;
    for (const EffectDef& d : kEffectTable)
        if (d.per < kAttrCount && d.quantity == q)
            k *= op_factor(d.op, d.value, static_cast<float>(r.attr[d.per]));
    return k;
}

std::uint16_t sheet_e3(const RpgStats& r, Quantity q) {
    return to_e3(sheet_quantity(r, q));
}

std::uint32_t carry_capacity_g(const RpgStats& r) {
    const float g = static_cast<float>(kCarryBaseG) * sheet_quantity(r, Quantity::Carry);
    return g > 0.0f ? static_cast<std::uint32_t>(g + 0.5f) : 0u;
}

std::uint16_t max_hp(const RpgStats& r) {
    return round_u16(static_cast<float>(level_hp(r.level)) *
                     sheet_quantity(r, Quantity::Hpmax));
}

std::uint16_t max_psi(const RpgStats& r) {
    return round_u16(static_cast<float>(level_psi(r.level)) *
                     sheet_quantity(r, Quantity::Psimax));
}

void psi_add(RpgStats& r, int delta) {
    const int cap = static_cast<int>(max_psi(r));
    const int v = static_cast<int>(r.psi) + delta;
    r.psi = static_cast<std::uint16_t>(v < 0 ? 0 : (v > cap ? cap : v));
}

RpgStats fresh_rpg(std::uint8_t level) {
    RpgStats r;
    r.level = clamp_rpg_level(level);
    r.psi = max_psi(r);
    return r;
}

RpgStats random_rpg(std::uint8_t level, std::uint32_t seed) {
    RpgStats r;
    r.level = clamp_rpg_level(level);
    const std::uint32_t points = kStartAttrPoints + static_cast<std::uint32_t>(r.level) - 1u;
    for (std::uint32_t i = 0; i < points; ++i) {
        const std::size_t slot = hash2(seed, i) & (kAttrCount - 1u);
        if (r.attr[slot] < kRpgAttributeCap) ++r.attr[slot];
    }
    npc_spend_perks(r, seed, perk_free_mask());
    r.psi = max_psi(r);
    return r;
}

PerkMask perk_free_mask() {
    PerkMask m;
    for (PerkId p = 0; p < kPerkCount; ++p)
        if (kPerkTable[p].need == kNoCond) perk_add(m, p);
    return m;
}

std::uint32_t perks_taken(const RpgStats& r) {
    std::uint32_t n = 0;
    for (PerkId p = 0; p < kPerkCount; ++p) n += has_perk(r, p) ? 1u : 0u;
    return n;
}

std::uint32_t perk_points(const RpgStats& r) {
    const std::uint32_t granted = r.level / kPerkEveryLevels;
    const std::uint32_t taken = perks_taken(r);
    return granted > taken ? granted - taken : 0u;
}

bool take_perk(RpgStats& r, PerkId p, const PerkMask& allowed) {
    if (!perk_in(allowed, p) || has_perk(r, p) || perk_points(r) == 0) return false;
    const PerkId prev = kPerkTable[p].prev;
    if (prev != kNoPerk && !has_perk(r, prev)) return false;
    r.perks[p >> 5] |= 1u << (p & 31u);
    return true;
}

PerkId pick_perk(const RpgStats& r, std::uint32_t seed, const PerkMask& allowed) {
    std::uint32_t total = 0;
    for (PerkId p = 0; p < kPerkCount; ++p) {
        const PerkId prev = kPerkTable[p].prev;
        if (!perk_in(allowed, p) || has_perk(r, p) ||
            (prev != kNoPerk && !has_perk(r, prev)))
            continue;
        total += kPerkTable[p].weight;
    }
    if (total == 0) return kNoPerk;
    std::uint32_t x = hash_u32(seed) % total;
    for (PerkId p = 0; p < kPerkCount; ++p) {
        const PerkId prev = kPerkTable[p].prev;
        if (!perk_in(allowed, p) || has_perk(r, p) ||
            (prev != kNoPerk && !has_perk(r, prev)))
            continue;
        if (x < kPerkTable[p].weight) return p;
        x -= kPerkTable[p].weight;
    }
    return kNoPerk;
}

void npc_spend_attrs(RpgStats& r, std::uint32_t seed, std::int16_t* hp,
                     std::int16_t* maxHp) {
    for (std::uint32_t i = 0; r.attrPoints > 0; ++i) {
        const Attr a = static_cast<Attr>(hash2(seed, i) & (kAttrCount - 1u));
        if (!spend_attr_point(r, a, hp, maxHp)) break;
    }
}

void npc_spend_perks(RpgStats& r, std::uint32_t seed, const PerkMask& allowed) {
    for (std::uint32_t k = 0; perk_points(r) > 0; ++k)
        if (!take_perk(r, pick_perk(r, hash2(seed ^ 0x9E3779B9u, k), allowed), allowed))
            break;
}

std::uint16_t heavy_cooldown_e3(const RpgStats& r, std::uint16_t baseCooldownMs) {
    if (baseCooldownMs < kHeavyWeaponCooldownMs) return 1000;
    return sheet_e3(r, Quantity::Heavycooldown);
}

std::int16_t melee_damage(const RpgStats& r, ItemId weaponId,
                          std::int16_t weaponDamage) {
    const int levelBonus = static_cast<int>(r.level) - 1;
    int base;
    if (weaponId != kInvalidItem) {
        const int wd = weaponDamage > 0 ? static_cast<int>(weaponDamage) : 0;
        base = wd + levelBonus;
    } else {
        // Bare-handed damage is the level itself and ignores the weapon number
        // entirely — the reference's `Math.max(1, Math.floor(rpg.level))`.
        base = r.level < 1 ? 1 : static_cast<int>(r.level);
    }
    const std::uint16_t capE3 = capability_e3(&r, kVerbStrike);
    const float scaled = static_cast<float>(base) *
                         (static_cast<float>(sheet_e3(r, Quantity::Melee)) / 1000.0f) *
                         (static_cast<float>(capE3) / 1000.0f);
    const int out = static_cast<int>(scaled + 0.5f);
    return static_cast<std::int16_t>(out > 32767 ? 32767 : (out < 0 ? 0 : out));
}

std::uint32_t xp_for_monster_kill(MobKind kind, std::uint8_t monsterLevel) {
    return scale_kill_xp(kMobTable[static_cast<std::size_t>(kind)].killXp, monsterLevel);
}

std::uint32_t xp_for_npc_kill(std::uint8_t npcLevel) {
    return scale_kill_xp(kVerbXp[kVerbKill], npcLevel);
}

XpAward award_xp(RpgStats& r, std::uint32_t amount,
                 std::int16_t* hp, std::int16_t* maxHp) {
    XpAward out;
    r.level = clamp_rpg_level(r.level);

    if (r.level >= kRpgLevelCap) {
        r.xp = 0;
        const std::uint16_t cap = max_psi(r);
        if (r.psi > cap) r.psi = cap;
        out.newLevel = r.level;
        out.atCap = true;
        return out;
    }

    // The INT bonus applies HERE and only here, so no caller can double it.
    const std::uint64_t adjusted =
        (static_cast<std::uint64_t>(amount) *
         static_cast<std::uint64_t>(sheet_e3(r, Quantity::Xp)) + 500ull) / 1000ull;
    out.newLevel = r.level;
    if (adjusted == 0) return out;

    out.granted = adjusted > 0xFFFFFFFFull ? 0xFFFFFFFFu
                                           : static_cast<std::uint32_t>(adjusted);
    // Saturate rather than wrap: xp is spent down by every level-up below, so this
    // only bites for an absurd single award.
    const std::uint64_t pooled =
        static_cast<std::uint64_t>(r.xp) + static_cast<std::uint64_t>(out.granted);
    r.xp = pooled > 0xFFFFFFFFull ? 0xFFFFFFFFu
                                  : static_cast<std::uint32_t>(pooled);

    while (r.level < kRpgLevelCap) {
        const std::uint32_t need = xp_for_level(static_cast<std::uint8_t>(r.level + 1));
        if (r.xp < need) break;
        r.xp -= need;
        ++r.level;
        if (r.attrPoints < 255) ++r.attrPoints;
        r.psi = max_psi(r);   // full PSI on level up
        credit_max_hp_gain(r, hp, maxHp);
        ++out.levelsGained;
    }

    if (r.level >= kRpgLevelCap) {
        r.xp = 0;
        out.atCap = true;
    }
    out.newLevel = r.level;
    return out;
}

bool spend_attr_point(RpgStats& r, Attr a, std::int16_t* hp, std::int16_t* maxHp) {
    if (a >= Attr::Count) return false;
    if (r.attrPoints == 0) return false;
    const std::size_t slot = static_cast<std::size_t>(a);
    if (r.attr[slot] >= kRpgAttributeCap) return false;

    const std::uint16_t oldPsiMax = max_psi(r);
    --r.attrPoints;
    ++r.attr[slot];

    if (a == Attr::Vit) credit_max_hp_gain(r, hp, maxHp);
    if (a == Attr::Wil) {
        const std::uint16_t newMax = max_psi(r);
        const int gain = static_cast<int>(newMax) - static_cast<int>(oldPsiMax);
        const int raised = static_cast<int>(r.psi) + (gain > 0 ? gain : 0);
        r.psi = static_cast<std::uint16_t>(raised > newMax ? newMax : raised);
    }
    return true;
}

std::uint16_t capability_e3(const RpgStats* stats, std::uint8_t verbId) noexcept {
    (void)stats;
    if (verbId >= kVerbCount) return 1000u;
    return 1000u;
}

float capability(const RpgStats* stats, std::uint8_t verbId) noexcept {
    return static_cast<float>(capability_e3(stats, verbId)) / 1000.0f;
}

void sheet_laws_print(const double attrSum[kAttrCount], double bodies, std::uint64_t tick,
                      int floor) {
    char row[1536];
    std::size_t at = 0;
    const auto put = [&](const char* fmt, auto... args) {
        if (at >= sizeof(row)) return;
        const int n = std::snprintf(row + at, sizeof(row) - at, fmt, args...);
        if (n > 0) at += static_cast<std::size_t>(n);
    };
    put("[законы] tick=%llu этаж=%d", static_cast<unsigned long long>(tick), floor);
    for (std::size_t a = 0; a < kAttrCount; ++a) {
        const double mean = bodies > 0.0 ? attrSum[a] / bodies : 0.0;
        unsigned laws = 0;
        for (const EffectDef& d : kEffectTable) laws += d.per == a ? 1u : 0u;
        put(" | %s %.2f: законов %u", kAttrTag[a], mean, laws);
        for (std::size_t i = 0; i < kEffectCount; ++i) {
            const EffectDef& d = kEffectTable[i];
            if (d.per != a) continue;
            put(" %s %s%.2f%%/оч ×%.3f", kEffectIds[i], d.op == EffectOp::Inv ? "÷" : "+",
                static_cast<double>(d.value) * 100.0,
                static_cast<double>(op_factor(d.op, d.value, static_cast<float>(mean))));
        }
    }
    std::fprintf(stderr, "%s\n", row);
}

} // namespace giga::game
