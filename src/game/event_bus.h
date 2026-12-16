#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga::game {

enum class EventType : std::uint16_t {
    None = 0,
    NpcDied,
    RelationChanged,
    ItemTransferred,
    // A prop fell out of the world and needs a GPU handoff.
    // a = pos.x, b = pos.y, c = pos.z
    PropDetached,
    ContainerSupply,
    InteractSupply,
    Deed,
    SamosborPhase,
};

inline constexpr std::size_t kEventTypeCount = 9;
static_assert(static_cast<std::size_t>(EventType::SamosborPhase) + 1 ==
                  kEventTypeCount,
              "kEventTypeCount must cover every EventType value");

struct Event {
    EventType type = EventType::None;
    std::uint16_t d = 0;
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::uint32_t c = 0;
    std::uint64_t tick = 0; // producer-stamped time; 0 if the caller omits it
};

class EventBus {
public:
    // Ring capacity for a single drain cycle. Sized once at init(); the surplus
    // in an overfull cycle is dropped, never grown.
    static constexpr std::size_t kCapacity = 4096;

    // Allocate the ring once; idempotent, resets counters.
    void init();

    // Publish an event for this cycle; returns false and bumps dropped() if full.
    bool publish(const Event& e);

    // Convenience overload — build + publish without a temporary at call sites.
    bool publish(EventType type, std::uint32_t a = 0, std::uint32_t b = 0,
                 std::uint32_t c = 0, std::uint64_t tick = 0);

    const Event* events() const { return ring_.data(); }
    std::size_t size() const { return size_; }

    void clear() {
        size_ = 0;
        ++epoch_;
        for (std::size_t i = 0; i < kEventTypeCount; ++i) cycle_[i] = 0;
    }

    std::uint32_t epoch() const { return epoch_; }

    // Events dropped since init() because the ring was full (a tuning signal).
    std::uint64_t dropped() const { return dropped_; }

    // How many of `t` were published in the current cycle (reset by clear()).
    std::uint32_t cycle_count(EventType t) const {
        const std::size_t i = static_cast<std::size_t>(t);
        return i < kEventTypeCount ? cycle_[i] : 0u;
    }

private:
    std::vector<Event> ring_;  // fixed capacity, reused each cycle
    std::size_t size_ = 0;     // live events in the ring this cycle
    std::uint64_t dropped_ = 0;
    std::uint32_t cycle_[kEventTypeCount] = {};
    std::uint32_t epoch_ = 0;
};

inline std::uint32_t pack_relation(std::int8_t v) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(v));
}

inline std::uint32_t pack_event_cell(int cx, int cy, int cz) {
    return (static_cast<std::uint32_t>(cx) & 0xFFu) |
           ((static_cast<std::uint32_t>(cy) & 0xFFu) << 8) |
           ((static_cast<std::uint32_t>(cz) & 0xFFu) << 16);
}
inline void unpack_event_cell(std::uint32_t packed, int& cx, int& cy, int& cz) {
    cx = static_cast<int>(packed & 0xFFu);
    cy = static_cast<int>((packed >> 8) & 0xFFu);
    cz = static_cast<int>((packed >> 16) & 0xFFu);
}

} // namespace giga::game

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::Event, 24);
