#pragma once

#include <cstddef>
#include <cstdint>

#include "game/rpg.h"

namespace giga::game {

struct MobRef {
    std::uint8_t kind;
    std::int16_t hp;
    RpgStats rpg;
};

}
