#pragma once

#include <cstddef>
#include <cstdint>

#include "game/object_ref.h"

namespace giga::game {

// «звена нет» — не ноль: seq 0 — законный первый факт мира
inline constexpr std::uint32_t kFactNone = 0xFFFFFFFFu;

inline constexpr std::uint32_t kFactForever = 0xFFFFFFFFu;
inline constexpr std::uint32_t kFactNoCell = 0xFFFFFFFFu;
inline constexpr std::uint8_t kFactPlanned = 1u << 1;
inline constexpr std::uint8_t kFactBegun = 1u << 2;
inline constexpr std::uint8_t kFactKnown = 1u << 3;
// деятель отвечал напавшему первым: цену отношений такое деяние не несёт
inline constexpr std::uint8_t kFactDefence = 1u << 4;

// Исход деяния: исполнено или отказ с причиной; у отказа Fact::value — ноль
enum class [[nodiscard]] DeedRefusal : std::uint8_t {
    // исполнено
    None = 0,
    // слот тела занят: окно идёт или ещё должно свой эффект
    Busy,
    // глагол, вещь и тело не сходятся строками таблиц: деяния из них нет
    NoRow,
    // в названной ячейке нет предмета
    NoItem,
    // место этот глагол не даёт (коридор, пустая комната)
    NoPlace,
    // объект дальше досягаемости тела или за стеной
    Far,
    // объект не на якоре или не ведёт ни к чему
    Dead,
    // в объёме вещества стоит тело
    Body,
    // условие замка объекта ложно
    Locked,
    // в принимающий инвентарь не легло ничего
    NoRoom,
    Count
};

struct Fact {
    std::uint64_t tick = 0;
    std::uint32_t seq = 0;
    // хэндл, не номер: слот пула переиспользуется
    NpcHandle subject = kInvalidHandle;
    Deed what{};
    std::uint32_t value = 0;
    std::uint32_t duration = 0;
    std::uint32_t cell = kFactNoCell;
    std::int16_t floor = 0;
    std::uint8_t flags = 0;
    DeedRefusal outcome = DeedRefusal::None;
};

// LE wire width without padding: 8+4+4+(1+1+2+4)+4+4+4+4+2+1+1+1+1+1.
inline constexpr std::size_t kFactWire = 47;

constexpr bool fact_running(const Fact& f, std::uint64_t now) {
    return f.tick <= now && (f.duration == kFactForever || now - f.tick < f.duration);
}

}

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::Fact, 48);
