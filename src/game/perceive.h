#pragma once

#include <cmath>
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
struct LightVisBake;
struct LampTable;

inline constexpr float kLightDarkFloor = 0.12f;
inline constexpr float kLightHalfSat = 0.30f;
inline constexpr float kSightCloseFloorM = 1.75f;
inline constexpr float kMaxSightRangeM = 48.0f;
inline constexpr std::uint32_t kMaxSightRaysPerTick = 256u;

inline float perceive_light_factor(float light) {
    if (!std::isfinite(light) || !(light > 0.0f)) return kLightDarkFloor;
    return kLightDarkFloor + (1.0f - kLightDarkFloor) * (light / (light + kLightHalfSat));
}

bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at);

bool perceive_sees(const Registry& reg, const MacroGrid& grid,
                   Entity observer, Entity target, const vec3& targetPos,
                   const vec3& targetEye, const GravityField* gravity,
                   std::uint64_t tick, const LightVisBake* lightVis = nullptr,
                   const LampTable* lamps = nullptr,
                   const SubField<std::uint16_t>* subMat = nullptr,
                   const NpcPool* pool = nullptr);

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
    std::uint32_t budgetHit = 0;
};

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, NpcPool& pool,
                           const FoeMasks& foes, LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const ZoneNav* zones = nullptr,
                           const SoundField* sound = nullptr,
                           const SubField<std::uint16_t>* subMat = nullptr,
                           const LightVisBake* lightVis = nullptr,
                           const LampTable* lamps = nullptr);

} // namespace game
} // namespace giga

GIGA_ROW(giga::game::Senses);
