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
    const char* fac = game::faction_name(
        static_cast<game::Faction>(pool.faction(id) % game::kFactionCount));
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

void log_population_armament(const game::NpcPool& pool) {
    std::uint32_t armed[game::kFactionCount] = {};
    std::uint32_t loaded[game::kFactionCount] = {};
    std::uint32_t all[game::kFactionCount] = {};
    for (game::NpcId id = 0; id < pool.count(); ++id) {
        if (!pool.alive(id)) continue;
        const std::uint16_t f = pool.faction(id);
        if (f >= game::kFactionCount) continue;
        ++all[f];
        game::ItemId gun = game::kInvalidItem;
        const game::Inventory& inv = pool.inventory(id);
        for (const game::ItemSlot& sl : inv.slots) {
            if (game::ranged_for_item(sl.item) &&
                !game::ranged_is_thrown(sl.item)) {
                gun = sl.item;
                break;
            }
        }
        if (gun == game::kInvalidItem) continue;
        ++armed[f];
        const game::ItemId ammo = game::ranged_for_item(gun)->ammo;
        for (const game::ItemSlot& sl : inv.slots) {
            if (sl.item == ammo && sl.count > 0) {
                ++loaded[f];
                break;
            }
        }
    }
    std::fprintf(stderr,
                 "[pop] снаряжение (ствол/с патронами/всего): горожане "
                 "%u/%u/%u ликвидаторы %u/%u/%u культисты %u/%u/%u "
                 "учёные %u/%u/%u дикие %u/%u/%u\n",
                 armed[0], loaded[0], all[0], armed[1], loaded[1], all[1],
                 armed[2], loaded[2], all[2], armed[3], loaded[3], all[3],
                 armed[4], loaded[4], all[4]);
}

} // namespace giga::app
