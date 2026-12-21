#include "app/app_floor_setup.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "app/app_light_bridge.h"
#include "app/app_prof_stats.h"
#include "core/text.h"
#include "ecs/components.h"
#include "game/container.h"
#include "game/door.h"
#include "game/faction.h"
#include "game/floor_gen.h"
#include "game/interactor.h"
#include "game/item_instance.h"
#include "game/mob_spawn.h"
#include "game/prop_system.h"
#include "game/ranged_pick.h"
#include "game/ranged_table.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/room_supply.h"
#include "render/gpu_light_grid.h"
#include "sim/physics.h"
#include "world/world.h"

namespace giga::app {

void npc_title(const game::NpcPool& pool, game::NpcId id, char* out,
               std::size_t cap) {
    if (!out || cap == 0) return;
    if (!pool.valid(id)) {
        out[0] = '\0';
        return;
    }
    const char* fac = game::faction_name(pool.faction(id));
    const char* first = pool.name(id).data();
    const char* last = pool.surname(id).data();
    const bool hasFirst = first && first[0] != '\0';
    const bool hasLast = last && last[0] != '\0';
    if (hasFirst && hasLast)
        std::snprintf(out, cap, "%s %s · %s", first, last, fac);
    else if (hasFirst || hasLast)
        std::snprintf(out, cap, "%s · %s", hasFirst ? first : last, fac);
    else
        std::snprintf(out, cap, "%s", fac);
    out[utf8_fit(out)] = '\0';
}

} // namespace giga::app
