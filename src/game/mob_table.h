#pragma once

#include "game/action_table.h"
#include "game/mob_kind.h"
#include "game/proj_speed.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace giga::game {

enum class AiFlag : std::uint32_t {
    None     = 0u,
    Ranged   = 1u << 0,
    Immobile = 1u << 1,
    // мозг даёт запись мира: без неё тело этого вида не рождается
    Recorded = 1u << 2,
};

constexpr AiFlag operator|(AiFlag a, AiFlag b) noexcept {
    return static_cast<AiFlag>(static_cast<std::uint32_t>(a) |
                               static_cast<std::uint32_t>(b));
}
constexpr bool has_flag(std::uint32_t set, AiFlag bit) noexcept {
    return (set & static_cast<std::uint32_t>(bit)) != 0u;
}

enum class MobPackMode : std::uint8_t { Loner = 0, Crowd, Territorial, Roamer, Count };

inline constexpr std::size_t kMobActsMax = 3;
inline constexpr ActionId kNoMobAct = static_cast<ActionId>(kActionCount);
inline constexpr std::uint8_t kMobNoSilhouette = 0xFFu;

struct MobDef {
    //  0  AiFlag bitmask
    std::uint32_t aiFlags;
    std::uint16_t hp;
    //  6  скорость удара руки, дм/с
    std::uint16_t strikeDmps;
    //  8  м/с * 1000 (мм/с), 0..17000
    std::uint16_t speedMmps;
    // 10  seconds * 1000, 240..3800
    std::uint16_t attackCdMs;
    // 12  рука вида, м * 1000 (мм): на это число тело бьёт и берёт
    std::uint16_t reachMm;
    // 14  дм/с, proj_speed_mps; 0 = melee only
    std::uint16_t projSpeedDmps;
    // 16  м * 1000 (мм), 0 = melee only
    std::uint16_t shotRangeMm;
    // 18  dead zone; inside it a ranged kind closes
    std::uint16_t minRangeMm;
    // 20  telegraph before the shot leaves
    std::uint16_t windupMs;
    // 22  MobKind; must equal the row index
    std::uint8_t kind;
    // 23  тир строки 0..255
    std::uint8_t tier;
    // 24  ProjType
    std::uint8_t projType;
    // 25  MobPackMode
    std::uint8_t packMode;
    std::uint8_t packMin;
    std::uint8_t packMax;
    // 28  клетки сетки (2 м), 0..10
    std::uint8_t packSpread;
    // 29  индекс data/silhouettes.csv (kMobNoSilhouette = примитив)
    std::uint8_t silhouette;
    std::uint16_t value;
    // Граммы, как у пропов и предметов: u32 вмещает от патрона до кабины лифта
    std::uint32_t massG;
    std::uint8_t lootProfile;
    // 37  строки actions.csv по имени, хвост — kNoMobAct
    ActionId acts[kMobActsMax];
    std::uint8_t sightM;
    std::uint8_t fovDeg;
    std::uint16_t hearingE3;
    std::uint16_t visE3;
    std::uint16_t widthMm;
    std::uint16_t heightMm;
    // 50  строка props.csv снаряда, 255 — не стреляет
    std::uint8_t projProp;
    std::uint8_t darkPct;
    // 52  сотые доли скорости хода, с которыми вид лезет по грани; 0 — не лазает
    std::uint8_t climbPct;
    // 53  строка factions.csv
    std::uint8_t faction;
    // 54  анкета вида при рождении, порядок attributes.csv; 0 — закон матрицы множит на 1
    std::uint8_t attr[8];
    // 64  маска строк perks.csv
    std::uint32_t perks[12];
    // груз без штрафа, граммы: он же сила мотора поз
    std::uint32_t carryG;
    std::uint16_t runMmps;
    std::uint16_t psi;
};
static_assert(sizeof(MobDef) == 120 && offsetof(MobDef, perks) == 64,
              "MobDef: 62 байта, выравнивание маски, маска, груз, бег и пси");
static_assert(offsetof(MobDef, massG) == 32 && offsetof(MobDef, lootProfile) == 36,
              "смещения в комментариях — правда");
static_assert(alignof(MobDef) == 4);
static_assert(std::is_trivially_copyable_v<MobDef>);
static_assert(offsetof(MobDef, projSpeedDmps) == 14, "hot prefix boundary moved");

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

// shared live-actor pool
inline constexpr int kMobBudgetCap = 4096;

}
