#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

struct MobRef {
    std::uint8_t kind;
    std::int16_t hp;
};

}
