#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

// actions.csv называет перечислитель в нижнем регистре: переименование здесь — отказ генератора
enum class ActDelivery : std::uint8_t {
    Self,
    Contact,
    Projectile,
    Throw,
    Count
};

}
