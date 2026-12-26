#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/object_ref.h"

namespace giga::game {

const char* deed_refusal_text(DeedRefusal r);

void deed_publish(EventBus& bus, const Deed& what, Entity actor, const vec3& pos,
                  std::uint64_t tick, std::uint32_t value = 0, std::uint8_t flags = 0,
                  DeedRefusal outcome = DeedRefusal::None, Entity over = entt::null);

// опыт берёт стоимость отсюда, а не из Fact::value: иначе вред кормил бы опытом вредителя
inline std::uint32_t deed_merit(const Fact& f) {
    return f.what.verb < kVerbCount && !kVerbHarm[f.what.verb] ? f.value : 0u;
}

}
