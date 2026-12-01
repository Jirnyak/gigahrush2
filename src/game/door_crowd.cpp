#include "game/door_crowd.h"

#include "ecs/components.h"    // Transform, Controller — «тело в досягаемости»
#include "game/combat.h"       // Dead, Corpse — трупы двери не открывают
#include "game/embody.h"       // NpcRef — житель, который сам открывает дверь

namespace giga::game {

// Стаггер толпы: выведен в [door_crowd.h] — 16 тиков против 147-тикового окна
// досягаемости, девятикратный запас.
static constexpr std::uint64_t kDoorCrowdStagger = 16;

std::uint32_t door_crowd_step(World& w, Doors& doors, Registry& reg,
                              LayerId layer, std::uint64_t simTick,
                              std::vector<std::uint32_t>& dirty) {
    if (doors.list.empty()) return 0;
    std::uint32_t opened = 0;
    std::uint64_t seen = 0;
    for (auto e : reg.view<const Transform, const NpcRef>()) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        if (reg.all_of<Controller>(e)) continue;  // человека ведёт кнопка E
        if (((seen++) + simTick) % kDoorCrowdStagger != 0) continue;
        const std::uint32_t id = door_query_near(doors, t.pos);
        if (id == kNoPortal) continue;
        if (!door_closed(w, doors.list[id])) continue;  // открыта — не хлопать
        if (door_toggle_near(w, doors, reg, layer, t.pos, dirty) != kNoPortal)
            ++opened;
    }
    return opened;
}

} // namespace giga::game
