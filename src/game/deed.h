#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/object_ref.h"

namespace giga::game {

void deed_publish(EventBus& bus, const Deed& what, Entity actor, const vec3& pos,
                  std::uint64_t tick, std::uint32_t value, std::uint8_t flags = 0);
inline void deed_publish(EventBus& bus, const Deed& what, Entity actor, const vec3& pos,
                         std::uint64_t tick) {
    if (what.verb >= kVerbCount) return;
    deed_publish(bus, what, actor, pos, tick, kVerbXp[what.verb]);
}

} // namespace giga::game
