#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/door.h"
#include "game/interact_table.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

struct Focus {
    enum class What : std::uint8_t { None = 0, Entity, Portal };
    What what = What::None;
    Entity entity = entt::null;      // What::Entity
    std::uint32_t portal = kNoPortal; // What::Portal
    InteractKind kind = InteractKind::Terminal; // строка таблицы (для Entity)
    vec3 pos{0.0f, 0.0f, 0.0f};
    float dist = 0.0f;
    bool valid() const { return what != What::None; }
};

Focus focus_pick(const Registry& reg, const World& w, LayerId layer,
                 const vec3& eye, const vec3& dir, float reachM,
                 const Doors& doors, Entity self = entt::null);

struct FocusDebug {
    std::uint32_t entTotal = 0, entReach = 0, entCone = 0, entSeen = 0;
    std::uint32_t portTotal = 0, portReach = 0, portCone = 0, portSeen = 0;
    // Ближайшие кандидаты по 3D-дистанции (не вдоль луча): ответ на «я
    // стою у кнопки, а прицел молчит — далеко ли она на самом деле и где».
    vec3 nearEntPos{0, 0, 0};
    float nearEntDist = 1e9f;
    vec3 nearPortPos{0, 0, 0};
    float nearPortDist = 1e9f;
};
Focus focus_pick_debug(const Registry& reg, const World& w, LayerId layer,
                       const vec3& eye, const vec3& dir, float reachM,
                       const Doors& doors, FocusDebug& dbg,
                       Entity self = entt::null);

const char* focus_prompt(const Focus& f, const World& w, const Doors& doors,
                         const Registry* reg = nullptr);

} // namespace giga::game
