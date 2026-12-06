#include "game/door_crowd.h"

#include "ecs/components.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/noise.h"

namespace giga::game {

// 16 тиков против 147-тикового окна досягаемости, девятикратный запас.
static constexpr std::uint64_t kDoorCrowdStagger = 16;

std::uint32_t door_crowd_step(World& w, Doors& doors, Registry& reg,
                              LayerId layer, std::uint64_t simTick,
                              std::vector<std::uint32_t>& dirty,
                              NoiseField* noise) {
    if (doors.list.empty()) return 0;
    std::uint32_t opened = 0;
    std::uint64_t seen = 0;
    auto view = reg.view<const Transform, const NpcRef>(
        entt::exclude<Dead, Corpse, Controller>);
    for (auto e : view) {
        const Transform& t = view.get<const Transform>(e);
        if (t.layer != layer) continue;
        if (((seen++) + simTick) % kDoorCrowdStagger != 0) continue;
        const std::uint32_t id = door_query_near_closed(w, doors, t.pos);
        if (id == kNoPortal) continue;
        door_open(w, doors.list[id], dirty);
        ++opened;
        if (noise != nullptr) {
            const NoiseProfile np{10.0f, 1200, 2, NoiseSource::Door};
            noise_publish(*noise, layer, doors.list[id].centre, np,
                          noise_actor_token(
                              static_cast<std::uint32_t>(entt::to_integral(e))));
        }
    }
    return opened;
}

} // namespace giga::game
