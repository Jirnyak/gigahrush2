#pragma once

#include <cstdint>

namespace giga::game {

enum class ObjectKind : std::uint8_t {
    None = 0,
    Item,
    Count
};

struct ObjectRef {
    ObjectKind kind = ObjectKind::None;
    std::uint8_t pad_[3] = {};
    std::uint32_t id = 0;
};
static_assert(sizeof(ObjectRef) == 8);

}
