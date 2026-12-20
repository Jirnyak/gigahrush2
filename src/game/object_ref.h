#pragma once

#include <cstdint>

#include "game/verb_table.h"

namespace giga::game {

enum class ObjectKind : std::uint8_t {
    None = 0,
    Item,
    Room,
    CtxItem,
    Zone,
    SpawnPoint,
    Interactor,
    Anomaly,
    Record,
    Count
};

struct ObjectRef {
    ObjectKind kind = ObjectKind::None;
    std::uint8_t pad_ = 0;
    std::int16_t floor = 0;
    std::uint32_t id = 0;
};
static_assert(sizeof(ObjectRef) == 8);

struct Deed {
    ObjectRef object{};
    std::uint32_t amount = 0;
    VerbId verb = kVerbNone;
    std::uint8_t pad_[3]{};
};
static_assert(sizeof(Deed) == 16);

}
