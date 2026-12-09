#pragma once

#include "core/math.h"
#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/serve.h"
#include "world/level_stack.h"

namespace giga::game {

bool serve_busy(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                LayerId layer, ServeTick& out);

void serve_step(const ServeCtx& ctx, LayerId layer, ServeTick& out);

}
