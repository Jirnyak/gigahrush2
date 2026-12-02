#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/mob_table.h"

namespace giga::game {

enum class TerrainPref : std::uint8_t { Any = 0, Wet, Count };

enum class BaitBit : std::uint16_t {
    Food     = 1u << 0,   // bait_food     — any FOOD item
    Meat     = 1u << 1,   // bait_meat
    Fungal   = 1u << 2,   // bait_fungal
    Govnyak  = 1u << 3,   // bait_govnyak / the govnyak marker kind
    Document = 1u << 4,   // bait_document — papers, permits, stamps
    Starch   = 1u << 5,   // bait_starch
    Sugar    = 1u << 6,   // bait_sugar
    Stale    = 1u << 7,   // bait_stale
    Wet      = 1u << 8,   // bait_wet
    Risky    = 1u << 9,   // bait_risky / bad_batch
};

// Не 0: ноль — DamageChannel::Kinetic, всем видам досталась бы уязвимость к кинетике
inline constexpr std::uint8_t kNoVulnChannel = 0xFFu;

inline constexpr std::uint16_t kTraitUnit = 100u;

struct MonsterTraits {
    // --- armour: the same units, order and width as combat.h Armour::resist ---
    std::int8_t resist[6];             //  0..5  % mitigation per DamageChannel; <0 = vulnerable
    std::uint8_t terrain;              //  6     TerrainPref
    std::uint8_t vulnChannel;          //  7     DamageChannel, or kNoVulnChannel
    std::uint16_t wetMoveX100;         //  8..9  pace multiplier standing in liquid
    std::uint16_t dryMoveX100;         // 10..11 pace multiplier on dry cells
    std::uint16_t wetDmgX100;          // 12..13 OUTGOING melee multiplier, wet
    std::uint16_t dryDmgX100;          // 14..15 OUTGOING melee multiplier, dry
    std::uint16_t wetIncomingX100;     // 16..17 INCOMING multiplier while wet (drain armour)
    std::uint16_t wetRegenMilliHps;    // 18..19 HP/s * 1000 regenerated while wet
    std::uint16_t baitMask;            // 20..21 BaitBit bitmask
    std::uint8_t vulnFloorPct;         // 22     minimum damage as % of maxHp; 0 = none
    std::uint8_t kind;                 // 23     MobKind; must equal the row index
    std::uint8_t authored;             // 24     1 = a CSV row exists, 0 = the default row
    std::uint8_t pad_;                 // 25     align-2 tail padding (explicit)
};
static_assert(sizeof(MonsterTraits) == 26, "MonsterTraits must stay a tight 26-byte row");
static_assert(alignof(MonsterTraits) == 2);
static_assert(std::is_trivially_copyable_v<MonsterTraits>);
static_assert(offsetof(MonsterTraits, wetMoveX100) == 8, "the byte prefix moved");

extern const std::size_t kMonsterTraitRows;

extern const std::array<MonsterTraits, kMobKindCount> kMonsterTraits;

const MonsterTraits& monster_traits(std::uint8_t kind);

inline const MonsterTraits& monster_traits(MobKind k) {
    return monster_traits(static_cast<std::uint8_t>(k));
}

bool cell_wet(const std::uint32_t* medium, int x, int y, int z);

bool pos_wet(const std::uint32_t* medium, const vec3& pos);

float trait_wet_regen_hps(std::uint8_t kind);

std::int16_t trait_counterplay_damage(std::uint8_t kind, std::uint8_t channel,
                                      std::int16_t base, std::int16_t maxHp);

bool sync_monster_armour(Registry& reg, Entity e, std::uint8_t kind);

} // namespace giga::game
