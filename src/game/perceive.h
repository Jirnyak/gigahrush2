#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

#include "core/table_guard.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/effect.h"
#include "game/object_ref.h"
#include "game/verb_table.h"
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
class EventBus;
struct NoiseField;
struct FoeMasks;
struct MobRef;
struct NpcRef;
struct SoundField;
struct LightVisBake;
struct LampTable;
struct FloorPlace;

inline constexpr float kBodySightM = 25.0f;
inline constexpr std::uint8_t kBodyFovDeg = 45;
inline constexpr float kBodyHearing = 1.0f;
inline constexpr float kBodyVis = 1.0f;
inline constexpr float kBodyDarkSight = 0.12f;
inline constexpr float kLightHalfSat = 0.30f;
inline constexpr float kSightCloseFloorM = 1.75f;

inline float deed_level_db(const Registry& reg, Entity actor, VerbId verb, std::uint64_t tick) {
    if (verb >= kVerbCount || kVerbSound[verb] >= SoundRow::Count) return 0.0f;
    const float db = sound_def(kVerbSound[verb]).levelDb;
    const float q = body_quantity(reg, actor, Quantity::Noise, tick);
    if (!(db > 0.0f) || !std::isfinite(q) || !(q > 0.0f)) return 0.0f;
    return db + 20.0f * std::log10(q);
}

inline float perceive_light_factor(float light, float dark) {
    if (!std::isfinite(light) || !(light > 0.0f)) return dark;
    return dark + (1.0f - dark) * (light / (light + kLightHalfSat));
}

bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at);

struct Senses {
    Entity foe = entt::null;     // ближайший ВОСПРИНЯТЫЙ враг (не ближайший вообще)
    float foeDist = -1.0f;       // метры до него; <0 == «врага не видно»
    std::uint8_t visible = 0;    // сколько врагов воспринято, кап 255
    std::uint8_t heardDb = 0;    // уровень услышанного у тела, целые дБ, 0 == тишина
    std::uint8_t blind = 0;
    std::uint32_t tick = 0;      // штамп последнего посещения — для старения
    vec3 foeBearing{0.0f, 0.0f, 0.0f};
    vec3 heardAt{0.0f, 0.0f, 0.0f};
    vec3 heardSource{0.0f, 0.0f, 0.0f};
    float heardPathM = 0.0f;
    Entity speaker = entt::null;
    std::uint32_t phraseSeq = 0;
    Deed phrase{};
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
    std::uint32_t offended = 0;
};

struct PerceiveBody {
    Entity e;
    vec3 pos;
    const MobRef* mr;
    const NpcRef* nr;
    vec3 eye;
    float vis;
    float light;
};

struct PerceiveSaid {
    Entity who;
    std::uint32_t seq;
    vec3 at;
    float db;
    Deed phrase;
};

struct PerceiveDeed {
    std::uint32_t seq;
    Entity actor;
    vec3 at;
    float db;
    float vis;
};

struct PerceiveScratch {
    std::vector<PerceiveBody> bodies;
    std::vector<PerceiveSaid> said;
    std::vector<PerceiveDeed> deeds;
};

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, const EventBus& bus, NpcPool& pool,
                           const FoeMasks& foes, FloorPlace& place, PerceiveScratch& scratch,
                           std::uint16_t* witnessed,
                           LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const SoundField* sound = nullptr,
                           const SubField<std::uint16_t>* subMat = nullptr,
                           const LightVisBake* lightVis = nullptr,
                           const LampTable* lamps = nullptr);

} // namespace game
} // namespace giga

GIGA_ROW(giga::game::Senses);
