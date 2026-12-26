#include "game/brains/brain_window.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "core/wrap.h"
#include "ecs/registry.h"
#include "game/brain.h"
#include "game/guide.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "game/settle.h"
#include "game/zone_nav.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

RoomId brain_zone_stroll(const BrainCtx& c, const BrainSelf& s, std::uint32_t salt,
                         float metres) {
    return zone_pick_near(c.zones, s.body.zone, salt,
                          zone_hops_for_metres(c.zones.part, metres));
}

SteerFail brain_zone_reach(const BrainCtx& c, const BrainSelf& s, RoomId target) {
    const vec3& pos = s.body.pos;
    return steer_to_zone(c.zones, c.gf, c.ground, pos, s.body.half, cell_of_metres(pos.x),
                         cell_of_metres(pos.y), cell_of_metres(pos.z), s.body.zone, target,
                         steer_climbs(c.reg, s.e), c.reg.try_get<const Motor>(s.e))
        .fail;
}

}
