#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

struct MobRef {
    std::uint8_t kind;
    std::uint8_t pack = 0;
    std::int16_t hp;
    std::int16_t maxHp;
};

}
