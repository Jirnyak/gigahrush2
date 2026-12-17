#pragma once

#include "game/action_table.h"
#include "game/mob_kind.h"
#include "game/proj_speed.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace giga::game {

// HP-banded, DERIVED — the reference authors no tier field anywhere.
enum class MobTier : std::uint8_t { Trash, Light, Medium, Heavy, Elite, Boss, Count };

enum class AiFlag : std::uint32_t {
    None     = 0u,
    Ranged   = 1u << 0,
    Immobile = 1u << 1,
};

constexpr AiFlag operator|(AiFlag a, AiFlag b) noexcept {
    return static_cast<AiFlag>(static_cast<std::uint32_t>(a) |
                               static_cast<std::uint32_t>(b));
}
constexpr bool has_flag(std::uint32_t set, AiFlag bit) noexcept {
    return (set & static_cast<std::uint32_t>(bit)) != 0u;
}

enum class MobPackMode : std::uint8_t { Loner = 0, Crowd, Territorial, Roamer, Count };

enum class ProjType : std::uint8_t { Bullet = 0, Web, Grenade, Count };

inline constexpr std::size_t kMobActsMax = 3;
inline constexpr ActionId kNoMobAct = static_cast<ActionId>(kActionCount);
inline constexpr std::uint8_t kMobNoSilhouette = 0xFFu;

// Легаси-заселение снесено (Б14/З11): FloorBit/floorMask, spawnWeightX10,
// mob_count_for_floor и mob_level_for_floor ушли со спавном — жителей выдаёт макропоп.
struct MobDef {
    std::uint32_t aiFlags;         //  0  AiFlag bitmask
    std::uint16_t hp;              //  4  8..1000
    std::uint16_t dmg;             //  6  0..1000
    std::uint16_t speedMmps;       //  8  м/с * 1000 (мм/с), 0..17000
    std::uint16_t attackCdMs;      // 10  seconds * 1000, 240..3800
    std::uint16_t meleeReachMm;    // 12  м * 1000 (мм), 2100..3100
    std::uint16_t projSpeedDmps;   // 14  дм/с, proj_speed_mps; 0 = melee only
    std::uint16_t shotRangeMm;     // 16  м * 1000 (мм), 0 = melee only
    std::uint16_t minRangeMm;      // 18  dead zone; inside it a ranged kind closes
    std::uint16_t windupMs;        // 20  telegraph before the shot leaves
    std::uint8_t kind;             // 22  MobKind; must equal the row index
    std::uint8_t tier;             // 23  MobTier, derived
    std::uint8_t projType;         // 24  ProjType
    std::uint8_t packMode;         // 25  MobPackMode
    std::uint8_t packMin;          // 26  1..8
    std::uint8_t packMax;          // 27  1..16
    std::uint8_t packSpread;       // 28  клетки сетки (2 м), 0..10
    std::uint8_t silhouette;       // 29  индекс data/silhouettes.csv (kMobNoSilhouette = примитив)
    std::uint16_t killXp;          // 30
    // Граммы, как у пропов и предметов: u32 вмещает от патрона до кабины лифта
    std::uint32_t massG;           // 32
    std::uint8_t lootProfile;      // 36
    ActionId acts[kMobActsMax];    // 37  строки actions.csv по имени, хвост — kNoMobAct
    std::uint8_t sightM;
    std::uint8_t fovDeg;
    std::uint16_t hearingE3;
    std::uint16_t visE3;
    std::uint16_t padSense_;
};
static_assert(sizeof(MobDef) == 48, "MobDef must stay a tight 48-byte row");
static_assert(offsetof(MobDef, massG) == 32 && offsetof(MobDef, lootProfile) == 36,
              "смещения в комментариях — правда");
static_assert(alignof(MobDef) == 4);
static_assert(std::is_trivially_copyable_v<MobDef>);
static_assert(offsetof(MobDef, projSpeedDmps) == 14, "hot prefix boundary moved");

// Generated from data/mobs.csv by tools/gen_mob_table.py. Do not hand-edit the
// rows; edit the CSV and regenerate.
extern const std::array<MobDef, kMobKindCount> kMobTable;

// Display names, Russian, parallel to kMobTable. Kept out of MobDef so the row
// stays pointer-free and trivially serializable.
extern const std::array<const char*, kMobKindCount> kMobNames;

inline ActionId mob_act(const MobDef& d, ActDelivery v) {
    for (const ActionId a : d.acts)
        if (a < kActionCount && kActionDelivery[a] == v) return a;
    return kNoMobAct;
}

inline const MobDef& mob_def(MobKind k) {
    const std::size_t i = static_cast<std::size_t>(k);
    return kMobTable[i < kMobKindCount ? i : 0u];
}
inline const char* mob_name(MobKind k) {
    const std::size_t i = static_cast<std::size_t>(k);
    return i < kMobKindCount ? kMobNames[i] : "?";
}

extern const std::array<const char*, kMobKindCount> kMobTokens;

inline const char* mob_token(MobKind k) {
    const std::size_t i = static_cast<std::size_t>(k);
    return i < kMobKindCount ? kMobTokens[i] : "?";
}

MobKind mob_kind_from_token(const char* token);

inline constexpr int kFloorZSpan = 50;      // |z| at which the curve saturates
inline constexpr int kMobBudgetCap = 4096;  // shared live-actor pool

// clamp(|z| / 50, 0, 1) — the samosbor schedule's one depth input (safe_depth01,
// базис Б2). The spawn budgets that once read it went with the legacy spawner.
float mob_depth01(int floorZ);

std::uint16_t mob_hp_at_level(std::uint16_t baseHp, std::uint8_t level);

} // namespace giga::game
