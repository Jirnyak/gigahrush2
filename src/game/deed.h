#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/verb_table.h"

namespace giga::game {

using NpcHandle = std::uint32_t;

// жертва — не человек (моб): свидетель не судит; хэндлом не бывает — поколение 0xFFF зарезервировано
inline constexpr NpcHandle kDeedNotPerson = 0xFFFFFFFEu;

void deed_publish(EventBus& bus, VerbId verb, Entity actor, NpcHandle victim,
                  const vec3& pos, std::uint64_t tick, std::uint32_t value);
inline void deed_publish(EventBus& bus, VerbId verb, Entity actor, NpcHandle victim,
                         const vec3& pos, std::uint64_t tick) {
    if (verb >= kVerbCount) return;
    deed_publish(bus, verb, actor, victim, pos, tick, kVerbXp[verb]);
}


// Декодер слова `c` — глагол и макро-клетка места.
inline std::uint8_t deed_verb(std::uint32_t c) {
    return static_cast<std::uint8_t>(c >> 24);
}
inline void deed_cell(std::uint32_t c, int& x, int& y, int& z) {
    x = static_cast<int>(c & 0xFFu);
    y = static_cast<int>((c >> 8) & 0xFFu);
    z = static_cast<int>((c >> 16) & 0xFFu);
}

} // namespace giga::game
