#pragma once

#include <cstdint>

#include "core/table_guard.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "world/level_stack.h"
#include "world/los.h"

namespace giga {
class MacroGrid;
struct GravityField;
template <class T>
class SubField;

namespace game {

// NpcPool живёт в giga::game: объявление в giga сделало бы имя неоднозначным при обоих using
class NpcPool;
struct NoiseField;
struct FoeMasks;
struct MobRef;
struct ZoneNav;
struct SoundField;

inline constexpr float kWitnessSightM = 25.0f;
inline constexpr float kGazeCosHalfAngle = 0.7071068f;  // cos 45°

bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at);

enum class SenseClass : std::uint8_t { Monster = 0, Resident, Human, Count };
constexpr std::size_t kSenseClassCount =
    static_cast<std::size_t>(SenseClass::Count);

struct SenseRow {
    SenseClass cls;
    const char* name;
    float sightM;      // дальность зрения, метры
    float fovCos;      // косинус ПОЛОВИНЫ угла обзора; > 1 == слепой
    float hearingMult; // множитель радиуса слышимого шума
};

extern const SenseRow kSenseRows[kSenseClassCount];

struct Senses {
    Entity foe = entt::null;     // ближайший ВОСПРИНЯТЫЙ враг (не ближайший вообще)
    float foeDist = -1.0f;       // метры до него; <0 == «врага не видно»
    std::uint8_t visible = 0;    // сколько врагов воспринято, кап 255
    std::uint8_t heardDb = 0;    // уровень услышанного у тела, целые дБ, 0 == тишина
    std::uint32_t tick = 0;      // штамп последнего посещения — для старения
};

inline constexpr std::uint64_t kPerceivePeriod = 8;

struct PerceiveTick {
    std::uint32_t bodies = 0;     // тел посещено
    std::uint32_t blind = 0;      // из них слепых по строке таблицы
    std::uint32_t scanned = 0;
    std::uint32_t pairsNear = 0;  // пар прошло слой+дистанцию
    std::uint32_t pairsCone = 0;  // из них прошло конус
    std::uint32_t rays = 0;       // маршей заплачено
    std::uint32_t occluded = 0;   // из них заслонено — ЧТО СИСТЕМА ОТКЛОНИЛА
    std::uint32_t sawFoe = 0;     // тел, увидевших врага
    std::uint32_t heard = 0;      // тел, услышавших шум
    std::uint32_t claimSight = 0; // заявок рангом Chase
    std::uint32_t claimAim = 0;   // заявок прицела на видимого врага (Ш2б)
    std::uint32_t claimNoise = 0; // заявок рангом Noise
    std::uint32_t offended = 0;
    std::uint32_t turned = 0;
};

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, NpcPool& pool,
                           const FoeMasks& foes, LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const ZoneNav* zones = nullptr,
                           const SoundField* sound = nullptr,
                           const SubField<std::uint16_t>* subMat = nullptr);

} // namespace game
} // namespace giga

GIGA_ROW(giga::game::Senses);
