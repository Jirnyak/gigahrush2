#pragma once

#include <cstdint>

#include "game/verb_table.h"

namespace giga::game {

enum class ObjectKind : std::uint8_t {
    None = 0,
    Row,
    CtxItem,
    Zone,
    SpawnPoint,
    Interactor,
    Record,
    Body,
    Count
};

enum class RowTable : std::uint8_t { Items, Anomalies, Programs, Perks, Count };

using NpcHandle = std::uint32_t;
inline constexpr NpcHandle kInvalidHandle = 0xFFFFFFFFu;

using NpcId = std::uint32_t;
inline constexpr NpcId kInvalidNpc = 0xFFFFFFFFu;

using RoomId = std::uint16_t;
inline constexpr RoomId kNoRoom = 0;

struct ObjectRef {
    ObjectKind kind = ObjectKind::None;
    RowTable table{};
    std::int16_t floor = 0;
    std::uint32_t id = 0;
    friend constexpr bool operator==(const ObjectRef&, const ObjectRef&) = default;
};
static_assert(sizeof(ObjectRef) == 8);

constexpr ObjectRef row_ref(RowTable t, std::uint32_t row, std::int16_t floor = 0) {
    return ObjectRef{ObjectKind::Row, t, floor, row};
}
constexpr bool is_row(const ObjectRef& o, RowTable t) {
    return o.kind == ObjectKind::Row && o.table == t;
}

struct Deed {
    ObjectRef object{};
    std::uint32_t amount = 0;
    VerbId verb = kVerbNone;
    VerbId said = kVerbNone;
    std::uint8_t pad_[2]{};
    friend constexpr bool operator==(const Deed&, const Deed&) = default;
};
static_assert(sizeof(Deed) == 16);

constexpr Deed say_deed(const Deed& phrase) {
    return Deed{phrase.object, phrase.amount, kVerbSay, phrase.verb};
}
constexpr Deed said_phrase(const Deed& say) { return Deed{say.object, say.amount, say.said}; }

}
