#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/row_law.h"
#include "game/object_ref.h"

namespace giga::game {

enum class TriggerDoor : std::uint8_t {
    SamosborPhase = 0,
    SoundNow,
    FileFact,
    Count
};

enum class TriggerSource : std::uint8_t { Bus = 0, Poll, At };

enum class TriggerRepeat : std::uint8_t { Every = 0, Once, Cooldown };

enum class TriggerWhere : std::uint8_t {
    None = 0,
    Floor,
    Noise,
};

inline constexpr std::size_t kTriggerArgsBytes = 16;
inline constexpr std::size_t kTriggerRowsMax = 512;

struct TriggerRow {
    std::uint64_t atTick = 0;
    std::uint32_t id = 0;
    std::uint32_t pollPeriod = 0;
    ObjectRef anchor{};
    std::uint32_t cooldownTicks = 0;
    std::uint16_t condId = 0;
    std::uint16_t radiusCells = 0;
    std::uint8_t source = 0;
    std::uint8_t eventType = 0;
    std::uint8_t filterMask = 0;
    std::uint8_t where = 0;
    std::uint8_t door = 0;
    std::uint8_t repeat = 0;
    std::uint8_t enabled = 0;
    std::uint8_t pad_ = 0;
    std::uint32_t filterA = 0;
    std::uint32_t filterB = 0;
    std::uint32_t filterC = 0;
    std::array<std::uint8_t, kTriggerArgsBytes> args = {};
};
GIGA_ROW_BYTES(TriggerRow, 72);

inline constexpr std::size_t kTriggerArgsSamosborBeat = 0;
inline constexpr std::size_t kTriggerArgsSamosborVariant = 1;
inline constexpr std::size_t kTriggerArgsSamosborWarnMs = 4;
inline constexpr std::size_t kTriggerArgsSamosborActiveMs = 8;
inline constexpr std::size_t kTriggerArgsSamosborAfterMs = 12;
inline constexpr std::size_t kTriggerArgsSoundRow = 0;
inline constexpr std::size_t kTriggerArgsSoundSource = 1;
inline constexpr std::size_t kTriggerArgsFactVerb = 0;

constexpr std::uint32_t trigger_row_id(const char* name) {
    std::uint32_t h = 0x811c9dc5u;
    while (*name != '\0') {
        h ^= static_cast<std::uint8_t>(*name++);
        h *= 0x01000193u;
    }
    return h;
}

} // namespace giga::game
