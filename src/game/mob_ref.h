#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

// A live monster instance. Small and POD: the table row holds everything
// static, so an instance only carries what differs per spawn.
struct MobRef {
    std::uint8_t kind;
    std::uint8_t pack = 0;
    std::int16_t hp;
    std::int16_t maxHp;
};

}
