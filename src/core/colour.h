#pragma once
#include <cmath>

#include "core/math.h"

namespace giga {

// Цвет любой строки данных записан дисплейным; CMake отдаёт это число шейдерам как GIGA_GAMMA
inline constexpr float kDisplayGamma = 2.2f;

inline vec3 display_to_linear(vec3 c) {
    return {std::pow(c.x, kDisplayGamma), std::pow(c.y, kDisplayGamma),
            std::pow(c.z, kDisplayGamma)};
}

} // namespace giga
