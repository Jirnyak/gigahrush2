#pragma once

#include "game/effect_table.h"
#include "game/mob_kind.h"

#include <array>
#include <span>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace giga::game {

// HP-banded, DERIVED — the reference authors no tier field anywhere.
enum class MobTier : std::uint8_t { Trash, Light, Medium, Heavy, Elite, Boss, Count };

// Лишь флаги, общие нескольким видам; повадка одного вида — значение MobBehaviour, не бит
enum class AiFlag : std::uint32_t {
    None         = 0u,
    // Shared by more than one kind in the reference.
    FoodBait     = 1u << 0,  // 10 kinds — drawn to food/bait
    WallBias     = 1u << 1,  //  4 kinds — prefers/benefits from wall-adjacency
    Flying       = 1u << 2,  //  2 kinds — ignores fine floor blockers
    WaterStrider = 1u << 3,  //  2 kinds — no speed penalty in liquid
    // Structural bits promoted out of the reference's optional fields, so the hot
    // path can test them generically instead of comparing kinds.
    Ranged       = 1u << 4,  // has a projectile attack
    Boss         = 1u << 5,  // carries a readability/telegraph block
    Rare         = 1u << 6,  // ecology.rare — gated spawn
    Immobile     = 1u << 7,  // speed == 0 (turret/plant/carpet)
    GazeLocksMove = 1u << 8,
    GazeLocksAct  = 1u << 9,
    // 10..31 reserved for future shared bits.
};

constexpr AiFlag operator|(AiFlag a, AiFlag b) noexcept {
    return static_cast<AiFlag>(static_cast<std::uint32_t>(a) |
                               static_cast<std::uint32_t>(b));
}
constexpr bool has_flag(std::uint32_t set, AiFlag bit) noexcept {
    return (set & static_cast<std::uint32_t>(bit)) != 0u;
}

enum class MobBehaviour : std::uint8_t {
    Plain = 0,
    WeakWallBreach, DebrisLurker, LampPowered, LightLock, DocumentHunter,
    DocumentScent, DrainArmor, WaterPressureLine, RangedClause, CloseReveal,
    WallBrace, FogOffset, ScentOvercommit, GarbageSurround, SourceSwarm,
    SlimeScavenger, SlimeStrider, MeatGrowth, BlackWaterWake,
    RootedPlant, RoomBoundAberration, LastSoundBeam, MeatWorm, ScrapWake,
    BaitLine, SecondBeat, OfficeField, HostParasite, ProtocolPressure,
    CrowdShove, NetPossessor, DeadEcho, FalsePatrol, DefensiveNeutral,
    WebSpitter, FalsePhase, WetLineShot, PackFlank, FogSwimmer,
    ParasiteLeader, RootHive, FractureSprint, LurkingFurniture, LightFollower,
    Melee,
    Count
};

enum class MobPackMode : std::uint8_t { Loner = 0, Crowd, Territorial, Roamer, Count };

enum class ProjType : std::uint8_t { Bullet = 0, Web, Grenade, Count };

enum class FloorBit : std::uint8_t {
    ZMinus50 = 1u << 0,
    ZMinus36 = 1u << 1,
    ZMinus26 = 1u << 2,
    Z0       = 1u << 3,
    ZPlus14  = 1u << 4,
    ZPlus30  = 1u << 5,
};

struct MobDef {
    std::uint32_t aiFlags;         //  0  AiFlag bitmask
    std::uint16_t hp;              //  4  8..1000
    std::uint16_t dmg;             //  6  0..1000
    std::uint16_t speedMmps;       //  8  м/с * 1000 (мм/с), 0..17000
    std::uint16_t attackCdMs;      // 10  seconds * 1000, 240..3800
    std::uint16_t meleeReachMm;    // 12  м * 1000 (мм), 2100..3100
    std::uint16_t projSpeedCmps;   // 14  м/с * 100 (см/с), 0 = melee only
    std::uint16_t spawnWeightX10;  // 16  ecology.spawnWeight * 10, 0..85
    std::uint16_t shotRangeMm;     // 18  м * 1000 (мм), 0 = melee only
    std::uint16_t minRangeMm;      // 20  dead zone; inside it a ranged kind closes
    std::uint16_t windupMs;        // 22  telegraph before the shot leaves
    std::uint8_t kind;             // 24  MobKind; must equal the row index
    std::uint8_t tier;             // 25  MobTier, derived
    std::uint8_t behaviour;        // 26  MobBehaviour
    std::uint8_t projType;         // 27  ProjType
    std::uint8_t minSamosbor;      // 28  ecology.minSamosborCount; 99 = never
    std::uint8_t floorMask;        // 29  FloorBit bitmask
    std::uint8_t packMode;         // 30  MobPackMode
    std::uint8_t packMin;          // 31  1..8
    std::uint8_t packMax;          // 32  1..16
    std::uint8_t packSpread;       // 33  клетки сетки (2 м), 0..10
    std::uint16_t killXp;          // 34
    // Граммы, как у пропов и предметов: u32 вмещает от патрона до кабины лифта
    std::uint32_t massG;           // 36
    std::uint8_t lootProfile;      // 40
};
static_assert(sizeof(MobDef) == 44, "MobDef must stay a tight 44-byte row");
static_assert(offsetof(MobDef, massG) == 36 && offsetof(MobDef, lootProfile) == 40,
              "смещения в комментариях — правда");
static_assert(alignof(MobDef) == 4);
static_assert(std::is_trivially_copyable_v<MobDef>);
static_assert(offsetof(MobDef, projSpeedCmps) == 14, "hot prefix boundary moved");

// Generated from data/mobs.csv by tools/gen_mob_table.py. Do not hand-edit the
// rows; edit the CSV and regenerate.
extern const std::array<MobDef, kMobKindCount> kMobTable;

// Display names, Russian, parallel to kMobTable. Kept out of MobDef so the row
// stays pointer-free and trivially serializable.
extern const std::array<const char*, kMobKindCount> kMobNames;

extern const std::array<std::uint16_t, kMobKindCount + 1> kMobHitEffectAt;
extern const EffectId kMobHitEffectList[];
extern const std::array<std::uint16_t, kMobKindCount + 1> kMobAuraEffectAt;
extern const EffectId kMobAuraEffectList[];

inline std::span<const EffectId> mob_hit_effects(std::uint8_t kind) {
    if (kind >= kMobKindCount) return {};
    return {kMobHitEffectList + kMobHitEffectAt[kind],
            static_cast<std::size_t>(kMobHitEffectAt[kind + 1u] - kMobHitEffectAt[kind])};
}
inline std::span<const EffectId> mob_aura_effects(std::uint8_t kind) {
    if (kind >= kMobKindCount) return {};
    return {kMobAuraEffectList + kMobAuraEffectAt[kind],
            static_cast<std::size_t>(kMobAuraEffectAt[kind + 1u] - kMobAuraEffectAt[kind])};
}

inline const MobDef& mob_def(MobKind k) {
    return kMobTable[static_cast<std::size_t>(k)];
}
inline const char* mob_name(MobKind k) {
    return kMobNames[static_cast<std::size_t>(k)];
}

extern const std::array<const char*, kMobKindCount> kMobTokens;

inline const char* mob_token(MobKind k) {
    return kMobTokens[static_cast<std::size_t>(k)];
}

MobKind mob_kind_from_token(const char* token);

inline constexpr int kFloorZSpan = 50;      // |z| at which the curve saturates
inline constexpr int kMobBudgetCap = 4096;  // shared live-actor pool

// clamp(|z| / 50, 0, 1) — the single depth input both budgets share.
float mob_depth01(int floorZ);

// Resolved monster head-count for a floor. Saturates at kMobBudgetCap.
int mob_count_for_floor(int floorZ, std::uint8_t danger);

std::uint8_t mob_level_for_floor(int floorZ, std::uint8_t danger);

std::uint16_t mob_hp_at_level(std::uint16_t baseHp, std::uint8_t level);

} // namespace giga::game
