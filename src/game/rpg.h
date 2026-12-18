#pragma once

#include <array>
#include <cstdint>
#include <type_traits>
#include "core/po2.h"
#include "core/table_guard.h"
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
struct AttrRow {
    Attr attr;
    const char* tag;
};
inline constexpr AttrRow kAttrRows[] = {
    {Attr::Str, "str"}, {Attr::Agi, "agi"}, {Attr::Int, "int"}, {Attr::Cha, "cha"},
    {Attr::Wil, "wil"}, {Attr::End, "end"}, {Attr::Vit, "vit"}, {Attr::Spd, "spd"},
};
GIGA_TABLE_BY_ENUM(kAttrRows, &AttrRow::attr, Attr::Count);
inline constexpr std::array<const char*, kAttrCount> kAttrTag = [] {
    std::array<const char*, kAttrCount> out{};
    for (std::size_t i = 0; i < kAttrCount; ++i) out[i] = kAttrRows[i].tag;
    return out;
}();
inline constexpr std::uint32_t kStartAttrPoints = kAttrCount;
inline constexpr std::uint8_t kAttrBase = 1;

std::uint32_t xp_for_level(std::uint8_t level);

std::uint8_t clamp_rpg_level(int level);

// 12 слов: лист ровно 64 Б (16 Б шапки + 48 Б маски) — степень двойки без пустых байт
inline constexpr std::size_t kPerkWords = 12;

struct RpgStats {
    std::uint32_t xp = 0;          // 0  toward the NEXT level, not cumulative
    std::uint16_t psi = 100;       // 4  current; max is derived
    std::uint8_t level = 1;        // 6
    std::uint8_t attrPoints = 0;   // 7  unspent
    std::uint8_t attr[kAttrCount] = {kAttrBase, kAttrBase, kAttrBase, kAttrBase,
                                     kAttrBase, kAttrBase, kAttrBase, kAttrBase};
    std::uint32_t perks[kPerkWords] = {};
};
static_assert(sizeof(RpgStats) == 64, "RpgStats must stay a tight POD");
static_assert(kAttrCount == 8, "инициализатор attr перечисляет восемь баз");
GIGA_PO2(sizeof(RpgStats));
static_assert(kPerkCount <= kPerkWords * 32);
static_assert(kPerkBuyable.size() == kPerkWords);

// перк на уровнях 1, 3, 5 …: (уровень + 1) / 2, к 100-му — 50 перков
inline constexpr std::uint8_t kPerkEveryLevels = 2;

inline bool has_perk(const RpgStats& r, PerkId p) {
    return p < kPerkCount && ((r.perks[p >> 5] >> (p & 31u)) & 1u) != 0;
}
inline bool perk_buyable(PerkId p) {
    return p < kPerkCount && ((kPerkBuyable[p >> 5] >> (p & 31u)) & 1u) != 0;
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
void npc_spend_attrs(RpgStats& r, std::uint32_t seed, std::int16_t* hp = nullptr);
void npc_spend_perks(RpgStats& r, std::uint32_t seed, const PerkMask& allowed);
static_assert(std::is_trivially_copyable_v<RpgStats>);

static_assert(kPerNone >= kAttrCount);
static_assert(static_cast<std::size_t>(Quantity::Count) - static_cast<std::size_t>(Quantity::Str) ==
              kAttrCount);
static_assert(attr_quantity(static_cast<std::size_t>(Attr::Str)) == Quantity::Str &&
              attr_quantity(static_cast<std::size_t>(Attr::Agi)) == Quantity::Agi &&
              attr_quantity(static_cast<std::size_t>(Attr::Int)) == Quantity::Int &&
              attr_quantity(static_cast<std::size_t>(Attr::Cha)) == Quantity::Cha &&
              attr_quantity(static_cast<std::size_t>(Attr::Wil)) == Quantity::Wil &&
              attr_quantity(static_cast<std::size_t>(Attr::End)) == Quantity::End &&
              attr_quantity(static_cast<std::size_t>(Attr::Vit)) == Quantity::Vit &&
              attr_quantity(static_cast<std::size_t>(Attr::Spd)) == Quantity::Spd);

struct EffectMask {
    std::uint64_t bits[(kEffectCount + 63) / 64] = {};
};
inline void effect_mask_add(EffectMask& m, EffectId id) {
    if (id < kEffectCount) m.bits[id >> 6] |= std::uint64_t{1} << (id & 63u);
}
void perk_effects(const RpgStats& r, EffectMask& m);
float held_quantity(const RpgStats* r, const EffectMask& held, Quantity q);

float sheet_laws(const RpgStats& r, Quantity q);
float sheet_quantity(const RpgStats& r, Quantity q);
std::uint16_t quantity_e3(float k);

inline constexpr std::uint32_t kCarryBaseG = 64000;
std::uint32_t carry_capacity_g(float carryQ);
std::uint32_t carry_capacity_g(const RpgStats& r);

// Base + per-level linear growth, straight from the reference constants.
inline constexpr std::uint16_t kBaseHp = 100;
inline constexpr std::uint16_t kHpPerLevel = 1;
inline constexpr std::uint16_t kBasePsi = 100;
inline constexpr std::uint16_t kPsiPerLevel = 1;

// Level component only, before the attribute multiplier.
std::uint16_t level_hp(std::uint8_t level);
std::uint16_t level_psi(std::uint8_t level);

std::uint16_t hp_ceiling(std::uint8_t level, float hpmaxQ);
std::uint16_t psi_ceiling(std::uint8_t level, float psimaxQ);
std::uint16_t max_hp(const RpgStats& r);
std::uint16_t max_psi(const RpgStats& r);
void psi_add(RpgStats& r, int delta, std::uint16_t cap);

RpgStats fresh_rpg(std::uint8_t level = 1);

std::uint64_t xp_total(const RpgStats& r);

RpgStats random_rpg(std::uint8_t level, std::uint32_t seed);

inline constexpr std::uint16_t kHeavyWeaponCooldownMs = 650;
std::uint16_t heavy_cooldown_e3(std::uint16_t heavyE3, std::uint16_t baseCooldownMs);

std::int16_t melee_damage(const RpgStats& r, ItemId weaponId,
                          std::int16_t weaponDamage, std::uint16_t meleeE3);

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
                 std::int16_t* hp = nullptr);
XpAward award_granted(RpgStats& r, std::uint32_t granted,
                      std::int16_t* hp = nullptr);

bool spend_attr_point(RpgStats& r, Attr a, std::int16_t* hp = nullptr);

void sheet_laws_print(const double attrSum[kAttrCount], double bodies, std::uint64_t tick,
                      int floor);

[[nodiscard]] std::uint16_t capability_e3(const RpgStats* stats,
                                          std::uint8_t verbId) noexcept;
[[nodiscard]] float capability(const RpgStats* stats,
                               std::uint8_t verbId) noexcept;

} // namespace giga::game
