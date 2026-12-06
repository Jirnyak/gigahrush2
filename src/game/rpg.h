#pragma once

#include <cstdint>
#include <type_traits>
#include "core/po2.h"
#include "game/item_table.h"

#include "game/mob_table.h"
#include "game/perk_table.h"

namespace giga::game {

// 255 = максимум u8, где лежат уровень и атрибуты: зажим у потолка не спутать с переносом в 0
inline constexpr std::uint8_t kRpgLevelCap = 255;
inline constexpr std::uint8_t kRpgAttributeCap = 255;

enum class Attr : std::uint8_t { Str = 0, Agi, Int, Cha, Wil, End, Vit, Spd, Count };
inline constexpr std::size_t kAttrCount = static_cast<std::size_t>(Attr::Count);
GIGA_PO2(kAttrCount);
inline constexpr const char* kAttrTag[kAttrCount] = {"str", "agi", "int", "cha",
                                                     "wil", "end", "vit", "spd"};
inline constexpr std::uint32_t kStartAttrPoints = kAttrCount;

std::uint32_t xp_for_level(std::uint8_t level);

std::uint8_t clamp_rpg_level(int level);

// 128 бит: десятки перков с рангами по 2–3 — 60–120 строк perks.csv
inline constexpr std::size_t kPerkWords = 4;

struct RpgStats {
    std::uint32_t xp = 0;          // 0  toward the NEXT level, not cumulative
    std::uint16_t psi = 100;       // 4  current; max is derived
    std::uint8_t level = 1;        // 6
    std::uint8_t attrPoints = 0;   // 7  unspent
    std::uint8_t attr[kAttrCount] = {};  // 8  восемь байт со смещения 8 — одно слово u64
    std::uint32_t perks[kPerkWords] = {};
};
static_assert(sizeof(RpgStats) == 32, "RpgStats must stay a tight POD");
GIGA_PO2(sizeof(RpgStats));
static_assert(kPerkCount <= kPerkWords * 32);

// перк каждый 2-й уровень (манифест, схема Fallout/Underrail): к 100-му — 50 перков
inline constexpr std::uint8_t kPerkEveryLevels = 2;

inline bool has_perk(const RpgStats& r, PerkId p) {
    return p < kPerkCount && ((r.perks[p >> 5] >> (p & 31u)) & 1u) != 0;
}
struct PerkMask {
    std::uint32_t bits[kPerkWords] = {};
};
inline bool perk_in(const PerkMask& m, PerkId p) {
    return p < kPerkCount && ((m.bits[p >> 5] >> (p & 31u)) & 1u) != 0;
}
inline void perk_add(PerkMask& m, PerkId p) {
    if (p < kPerkCount) m.bits[p >> 5] |= 1u << (p & 31u);
}
PerkMask perk_free_mask();

std::uint32_t perks_taken(const RpgStats& r);
std::uint32_t perk_points(const RpgStats& r);
bool take_perk(RpgStats& r, PerkId p, const PerkMask& allowed);
PerkId pick_perk(const RpgStats& r, std::uint32_t seed, const PerkMask& allowed);
void npc_spend_attrs(RpgStats& r, std::uint32_t seed, std::int16_t* hp = nullptr,
                     std::int16_t* maxHp = nullptr);
void npc_spend_perks(RpgStats& r, std::uint32_t seed, const PerkMask& allowed);
static_assert(std::is_trivially_copyable_v<RpgStats>);

inline constexpr std::uint32_t kCarryBaseG = 64000;
inline constexpr std::uint32_t kCarryPerEndG = 4000;

inline constexpr std::uint32_t carry_capacity_g(const RpgStats& r) {
    return kCarryBaseG +
           kCarryPerEndG * static_cast<std::uint32_t>(r.attr[static_cast<std::size_t>(Attr::End)]);
}

// Base + per-level linear growth, straight from the reference constants.
inline constexpr std::uint16_t kBaseHp = 100;
inline constexpr std::uint16_t kHpPerLevel = 1;
inline constexpr std::uint16_t kBasePsi = 100;
inline constexpr std::uint16_t kPsiPerLevel = 1;

// Level component only, before the attribute multiplier.
std::uint16_t level_hp(std::uint8_t level);
std::uint16_t level_psi(std::uint8_t level);

std::uint16_t max_hp(const RpgStats& r);
std::uint16_t max_psi(const RpgStats& r);

RpgStats fresh_rpg(std::uint8_t level = 1);

std::uint64_t xp_total(const RpgStats& r);

RpgStats random_rpg(std::uint8_t level, std::uint32_t seed);

std::uint16_t str_melee_dmg_mult_e3(const RpgStats& r);
std::uint16_t spd_move_speed_mult_e3(const RpgStats& r);
std::uint16_t agi_attack_speed_mult_e3(const RpgStats& r);   // <1000 = faster
std::uint16_t agi_ranged_spread_mult_e3(const RpgStats& r);  // <1000 = tighter
std::uint16_t int_xp_mult_e3(const RpgStats& r);

inline constexpr std::uint16_t kHeavyWeaponCooldownMs = 650;
std::uint16_t str_heavy_weapon_speed_mult_e3(const RpgStats& r,
                                            std::uint16_t baseCooldownMs);

std::int16_t melee_damage(const RpgStats& r, ItemId weaponId,
                          std::int16_t weaponDamage);

std::uint32_t xp_for_monster_kill(MobKind kind, std::uint8_t monsterLevel);
std::uint32_t xp_for_npc_kill(std::uint8_t npcLevel);

// What one `award_xp` call did. Returned rather than pushed to a message log,
// because `giga_game` has no HUD — the caller turns this into a feed line.
struct XpAward {
    std::uint32_t granted = 0;      // after the INT multiplier
    std::uint8_t levelsGained = 0;
    std::uint8_t newLevel = 1;
    bool atCap = false;
};

XpAward award_xp(RpgStats& r, std::uint32_t amount,
                 std::int16_t* hp = nullptr, std::int16_t* maxHp = nullptr);

bool spend_attr_point(RpgStats& r, Attr a,
                      std::int16_t* hp = nullptr, std::int16_t* maxHp = nullptr);

[[nodiscard]] std::uint16_t capability_e3(const RpgStats* stats,
                                          std::uint8_t verbId) noexcept;
[[nodiscard]] float capability(const RpgStats* stats,
                               std::uint8_t verbId) noexcept;

} // namespace giga::game
