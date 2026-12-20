#pragma once

#include <cstddef>
#include <cstdint>

#include "core/row_law.h"
#include "game/object_ref.h"

namespace giga::game {

enum class TriggerSource : std::uint8_t { Bus = 0, Poll };

enum class TriggerRepeat : std::uint8_t { Every = 0, Once, Cooldown };

enum class TriggerWhere : std::uint8_t {
    None = 0,
    Floor,
};

inline constexpr std::size_t kTriggerRowsMax = 512;

struct TriggerRow {
    std::uint32_t id = 0;
    std::uint32_t pollPeriod = 0;
    std::uint32_t cooldownTicks = 0;
    std::uint32_t durationTicks = 0;
    std::uint32_t filterA = 0;
    std::uint32_t filterB = 0;
    std::uint32_t filterC = 0;
    Deed what{};
    std::uint16_t condId = 0;
    std::int16_t whereFloor = 0;
    std::uint8_t source = 0;
    std::uint8_t eventType = 0;
    std::uint8_t filterMask = 0;
    std::uint8_t where = 0;
    std::uint8_t repeat = 0;
    std::uint8_t enabled = 0;
    std::uint16_t pad_ = 0;
};
GIGA_ROW_BYTES(TriggerRow, 56);

} // namespace giga::game
