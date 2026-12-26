#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

#include "core/table_guard.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/brain_face.h"
#include "game/effect.h"
#include "game/faction.h"
#include "game/object_ref.h"
#include "game/pairs.h"
#include "game/rpg.h"
#include "game/sound_table.h"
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
struct FoeMasks;
struct NpcRef;
struct LightVisBake;
struct LampTable;
struct FloorPlace;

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
    // ближайший ВОСПРИНЯТЫЙ враг (не ближайший вообще)
    Entity foe = entt::null;
    // метры до него; <0 == «врага не видно»
    float foeDist = -1.0f;
    std::uint8_t foeTier = 0;
    std::uint8_t foeSide = 0;
    // сколько врагов воспринято, кап 255
    std::uint8_t visible = 0;
    std::uint8_t blind = 0;
    // штамп последнего посещения — для старения
    std::uint32_t tick = 0;
    vec3 foeBearing{0.0f, 0.0f, 0.0f};
    Entity debtor = entt::null;
    float debtorDist = -1.0f;
    std::int32_t debt = 0;
    vec3 debtorBearing{0.0f, 0.0f, 0.0f};
};

struct PerceiveBody {
    Entity e;
    vec3 pos;
    const MobDef* row;
    BodySide side;
    vec3 eye;
    float vis;
    float light;
};

struct PerceiveScratch {
    std::vector<PerceiveBody> bodies;
    // самая заметная цель каждой стороны: дальше дальности глаза на неё кандидатов нет
    float sideVis[kFactionCount] = {};
};

struct PerceiveWorld {
    const MacroGrid* grid = nullptr;
    const SubField<std::uint16_t>* subMat = nullptr;
    const LightVisBake* lightVis = nullptr;
    const LampTable* lamps = nullptr;
};

// видит ли тело who тело target сейчас: деятеля называет только зрение
bool body_seen(const Registry& reg, const NpcPool& pool, const PerceiveWorld& world, Entity who,
               Entity target, std::uint64_t tick);

// свидетель дорогого деяния — первый, кто видит деятеля: признак ложится в сам факт окна
void witness_step(const Registry& reg, const NpcPool& pool, EventBus& bus, const FloorPlace& place,
                  const PerceiveWorld& world, LayerId layer, std::uint64_t tick);

// перепись: тела этажа ложатся в место по блокам 16 м и сторонам вражды
void census_step(const Registry& reg, const NpcPool& pool, LayerId layer, std::uint64_t tick,
                 FloorPlace& place, PerceiveScratch& scratch);

void perceive_step(Registry& reg, const MacroGrid& grid, const PairBook& pairs,
                   NpcPool& pool,
                   const FoeMasks& foes, const FloorPlace& place, PerceiveScratch& scratch,
                   LayerId layer,
                   std::uint64_t tick,
                   const SubField<std::uint16_t>* subMat,
                   const LightVisBake* lightVis,
                   const LampTable* lamps);

}
}

GIGA_ROW(giga::game::Senses);
