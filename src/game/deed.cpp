#include "game/deed.h"

#include <cmath>

#include "world/types.h"

namespace giga::game {

void deed_publish(EventBus& bus, VerbId verb, Entity actor, NpcHandle victim,
                  const vec3& pos, std::uint64_t tick, std::uint32_t value) {
    if (verb >= kVerbCount) return;
    const int cx = wrap_macro(static_cast<int>(std::floor(pos.x / kCellSize)));
    const int cy = wrap_macro(static_cast<int>(std::floor(pos.y / kCellSize)));
    const int cz = wrap_macro(static_cast<int>(std::floor(pos.z / kCellSize)));
    const std::uint32_t c = (static_cast<std::uint32_t>(verb) << 24) |
                            (static_cast<std::uint32_t>(cz) << 16) |
                            (static_cast<std::uint32_t>(cy) << 8) |
                            static_cast<std::uint32_t>(cx);
    // мир в ev.a — entt::null (все единицы), не 0: первая сущность целочисленно равна нулю
    Event ev;
    ev.type = EventType::Deed;
    ev.d = static_cast<std::uint16_t>(value > 65535u ? 65535u : value);
    ev.a = static_cast<std::uint32_t>(entt::to_integral(actor));
    ev.b = victim;
    ev.c = c;
    ev.tick = tick;
    bus.publish(ev);
}

} // namespace giga::game
