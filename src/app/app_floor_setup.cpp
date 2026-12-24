#include "app/app_floor_setup.h"

#include <cstdio>
#include <cstdlib>

#include "core/text.h"
#include "game/faction.h"
#include "game/mob_spawn.h"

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

}
