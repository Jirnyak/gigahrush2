#pragma once

#include <cstdint>

#include "core/rng.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/mob_spawn.h"
#include "game/faction.h"
#include "game/guide.h"
#include "game/brain_table.h"
#include "game/npc_pool.h"
#include "game/zone_nav.h"
#include "world/level_stack.h"
#include "world/types.h"

// Pointer/reference parameters need only a declaration, so the header stays
// light; ai.cpp includes world/field.h + world/macro_grid.h for the definitions.
namespace giga {
template <class T> class Field;
class MacroGrid;
class World;
} // namespace giga

namespace giga::game {

// Решения ключуются VerbId (data/verbs.csv) — дорожка одна.

// Решающий словарь score_verbs: деяния и плановые дела мозгу не подчиняются — их ведут взаимодействия и квесты.
inline constexpr VerbId kDecisionVerbs[] = {
    kVerbSafety, kVerbCombat, kVerbFlee, kVerbToilet, kVerbDrink, kVerbEat,
    kVerbSleep,  kVerbWork,   kVerbHeal,  kVerbSocial, kVerbPatrol, kVerbWander,
};
inline constexpr std::size_t kDecisionVerbCount = sizeof(kDecisionVerbs);

struct AiBrain {
    std::uint8_t currentVerb = kVerbNone;
    // байт 1 — дыра выравнивания за u8: следующее узкое поле класть сюда, хвост раздует 16 Б
    std::uint16_t decisions = 0; // re-plan count
    std::uint16_t switches = 0;  // times currentVerb actually CHANGED
    // тип как у NpcPool::hp; ноль не сентинел: первый визит читает hp > 0 как лечение и лишь запоминает
    std::int16_t lastHp = 0;
    float stateTimer = 0.0f;     // seconds committed to currentVerb
    float nextDecisionAt = 0.0f; // absolute sim time of the next re-plan
};
static_assert(sizeof(AiBrain) == 16, "the whole brain is 16 bytes per body");

enum class Decider : std::uint8_t {
    Human,    // пульт ввода (Controller): решает человек; автомату делать нечего
    Resident,
    Monster,  // моб: собственное поведение (wander/investigate)
    None,     // труп ИЛИ ВЕЩЬ: решателя НЕТ — занятию тут нечего
};

inline Decider decider_of(const Registry& reg, Entity e) {
    if (reg.all_of<Corpse>(e)) return Decider::None;
    if (reg.all_of<Controller>(e)) return Decider::Human;
    if (reg.all_of<MobRef>(e)) return Decider::Monster;
    if (reg.all_of<NpcRef>(e)) return Decider::Resident;
    return Decider::None;
}

inline constexpr std::uint32_t kFnvPrime = 16777619u;    // FNV-1a 32
inline constexpr std::uint32_t kHashGolden = 0x9e3779b9u; // channel decorrelator

inline void fnv_fold(std::uint32_t& h, const char* s) {
    for (; *s != '\0'; ++s) {
        h ^= static_cast<std::uint32_t>(static_cast<unsigned char>(*s));
        h *= kFnvPrime;
    }
}

// channelSeed(idSeed, channel): fold the channel string into idSeed^golden, then
// finalise with mix32. Matches the reference channelSeed string path.
inline std::uint32_t channel_seed(std::uint32_t idSeed, const char* channel) {
    std::uint32_t h = idSeed ^ kHashGolden;
    fnv_fold(h, channel);
    return hash_u32(h);
}

inline std::uint32_t identity_seed(std::uint32_t npcId) {
    return hash_u32(0xa11fe000u ^ npcId);
}

// Signed jitter in [-amp, amp] (rand01 == the reference jitter01).
inline float jitter_signed(std::uint32_t channelSeed, float amp) {
    return (rand01(channelSeed) * 2.0f - 1.0f) * amp;
}

// Черты мозга — в data/modules.csv (brain_table.h, brain_traits): фракция чертами не занимается, только матрицы отношений.

struct Perception {
    // -- live today --
    std::uint32_t idSeed = 0;  // identity_seed(NpcId)
    std::uint8_t brainId = 0; // -> brain_traits()
    float hp = 0.0f;
    float maxHp = 0.0f;

    // -- per-body state from AiBrain, set by the driver --
    std::uint8_t currentVerb = kVerbNone;
    float stickinessAmount = 0.0f; // 0 when hysteresis is disabled

    float visibleHostiles = 0.0f;
    float threatDistance = -1.0f; // metres; -1 == reference `undefined`
    float hostilePower = 0.0f;
    float allyPower = 0.0f;
    bool strongerHostile = false;
    bool armed = false;
    float monster = 0.0f;
    float gunfire = 0.0f;
};

// 7 — отгружаемый порог FSM эталона, не дефолт 8: на 8 выбор расходится на границе гистерезиса
inline constexpr float kSwitchMargin = 7.0f;
inline constexpr float kRethinkBaseSec = 1.5f;   // re-plan cadence lower bound
inline constexpr float kRethinkSpreadSec = 2.5f; // + rand01*spread -> [1.5, 4.0]
inline constexpr float kStickBase = 5.0f;        // stickiness at t=0
inline constexpr float kStickCap = 7.0f;         // max growth of the bonus
inline constexpr float kStickPerSec = 0.18f;     // growth per second held

// The re-plan stagger's jitter channel: a distinct hash stream from the score
// jitter, so cadence phase is uncorrelated with the score nudges.
inline constexpr const char* kRethinkChannel = "utility_rethink";

inline constexpr float kFleeSpeed = kRunSpeedMps;

inline constexpr float kErrandSpeed = kWalkSpeedMps;


// Stickiness bonus for the current intent: 5 + min(7, t*0.18) -> [5, 12].
inline float stickiness_amount(float stateTimer) {
    const float grown = stateTimer * kStickPerSec;
    return kStickBase + (grown < kStickCap ? grown : kStickCap);
}

inline std::uint8_t select_verb_raw(const float scores[kVerbCount]) {
    std::uint8_t best = 0;
    for (std::uint8_t i = 1; i < kVerbCount; ++i) {
        if (scores[i] > scores[best]) best = i;
    }
    return best;
}

inline std::uint8_t select_verb(const float scores[kVerbCount],
                                std::uint8_t current) {
    const std::uint8_t best = select_verb_raw(scores);
    if (current >= kVerbCount) return best;
    if (best == current) return current;
    if (scores[best] > scores[current] + kSwitchMargin) return best;
    return current;
}

struct AiConfig {
    bool enabled = false;
    bool hysteresis = true;
    float rethinkBaseSec = kRethinkBaseSec;
    float rethinkSpreadSec = kRethinkSpreadSec;
};

// What one `ai_step` did. Returned rather than only published so a HUD or a test
// can print it without re-scanning the registry.
struct AiTick {
    std::uint32_t considered = 0; // bodies in scope on this layer
    std::uint32_t replanned = 0;  // bodies whose deadline came due
    std::uint32_t switches = 0;   // committed intent actually CHANGED
    std::uint32_t aiOwned = 0;    // bodies ai_step steered (wander skipped them)
    std::uint32_t wanderOwned = 0; // bodies delegated to wander_step
    std::uint32_t grudges = 0;
    std::uint32_t byVerb[kVerbCount] = {};
};

std::uint32_t ai_init(Registry& reg, LayerId layer);

AiTick ai_step(Registry& reg, NpcPool& pool,
               const MacroGrid& grid, LayerId layer, double now, float dt,
               const AiConfig& cfg = {},
               const void* doorsDead = nullptr,
               const World* world = nullptr,
               std::uint64_t tick = 0, const ZoneNav* zones = nullptr);

} // namespace giga::game

namespace giga {
struct GravityField;
class World;
} // namespace giga

namespace giga::game {

struct PatrolTick {
    std::uint32_t considered = 0;  // тел с IntentPatrol в слое
    std::uint32_t walking = 0;     // тел, которые проход ВЁЛ (забрал токен)
    std::uint32_t arrived = 0;     // ног завершено этим тиком (цель достигнута)
    std::uint32_t unreachable = 0; // целей брошено: маршрута нет
    std::uint32_t repicked = 0;
    std::uint32_t offnav = 0;      // тело вне проходимого множества — вандеру
    std::uint32_t idle = 0;        // тел без хода (делегируют wander_step)
    std::uint32_t zoneDistSum = 0;
    std::uint32_t zoneDistBodies = 0;
};

PatrolTick ai_patrol_step(Registry& reg, const ZoneNav& zones, LayerId layer,
                          const GravityField* gravity, std::uint64_t tick,
                          const MacroGrid* grid = nullptr);

void ai_equip_step(Registry& reg, const NpcPool& pool, LayerId layer,
                   std::uint64_t tick);

std::uint32_t ai_fight_step(Registry& reg, const NpcPool& pool, LayerId layer,
                            std::uint64_t tick, const ZoneNav* zones,
                            const GravityField* gravity, const MacroGrid* grid);

} // namespace giga::game
