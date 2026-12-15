#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

// actions.csv называет перечислитель в нижнем регистре: переименование здесь — отказ генератора
enum class ActPose : std::uint8_t {
    Shoot,
    Reload,
    Hurl,
    Swing,
    Maul,
    Shot,
    Ready,
    Torch,
    Count
};
inline constexpr std::size_t kActPoseCount = static_cast<std::size_t>(ActPose::Count);

enum class ActDelivery : std::uint8_t {
    Self,
    Contact,
    Projectile,
    Throw,
    Count
};

}
