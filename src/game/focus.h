#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/interact_table.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

struct Focus {
    Entity entity = entt::null;
    InteractKind kind = InteractKind::Terminal;
    vec3 pos{0.0f, 0.0f, 0.0f};
    float dist = 0.0f;
    bool valid() const { return entity != entt::null; }
};

// Достаёт ли тело интерактор: жив, включён, на том же этаже, не дальше руки и без стены между
bool interactor_in_reach(const Registry& reg, const World& w, LayerId layer, Entity e,
                         const vec3& eye, float reachM);

Focus focus_pick(const Registry& reg, const World& w, LayerId layer,
                 const vec3& eye, const vec3& dir, float reachM,
                 Entity self = entt::null);

const char* focus_prompt(const Focus& f, const Registry* reg = nullptr);

}
