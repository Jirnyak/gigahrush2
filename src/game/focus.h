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
    // What::Entity
    Entity entity = entt::null;
    // What::Portal
    std::uint32_t portal = kNoPortal;
    // строка таблицы (для Entity)
    InteractKind kind = InteractKind::Terminal;
    vec3 pos{0.0f, 0.0f, 0.0f};
    float dist = 0.0f;
    bool valid() const { return what != What::None; }
};

Focus focus_pick(const Registry& reg, const World& w, LayerId layer,
                 const vec3& eye, const vec3& dir, float reachM,
                 const Doors& doors, Entity self = entt::null);

const char* focus_prompt(const Focus& f, const World& w, const Doors& doors,
                         const Registry* reg = nullptr);

}
