#pragma once

#include <cstdint>

#include "ecs/components.h"

namespace giga::game {

Appearance appearance_of(std::uint8_t sexCode, std::uint8_t age,
                         std::uint16_t faction, std::uint32_t seed,
                         std::uint8_t silhouette = kNoSilhouette,
                         std::uint8_t hair = 0);

}
