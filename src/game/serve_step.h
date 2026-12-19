#pragma once

#include "core/math.h"
#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/serve.h"
#include "world/level_stack.h"

namespace giga::game {

void serve_step(const ServeCtx& ctx, LayerId layer, ServeTick& out);

}
