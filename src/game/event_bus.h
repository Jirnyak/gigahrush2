#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga::game {

enum class EventType : std::uint16_t {
    None = 0,
    NpcSpawned,
    NpcDied,
    NpcMigrated,
    RelationChanged,
    ItemTransferred,
    FloorEntered,
    // A prop fell out of the world and needs a GPU handoff.
    // a = pos.x, b = pos.y, c = pos.z
    PropDetached,
    Deed,
};

inline constexpr std::size_t kEventTypeCount = 9;
static_assert(static_cast<std::size_t>(EventType::Deed) + 1 ==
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

    // Allocate the ring once. Idempotent; also resets counters and the log.
    void init();

    // Publish an event for this cycle. Returns false (and bumps dropped()) if
    // the ring is already full. Mirrors into the log if logging is on.
    bool publish(const Event& e);

    // Convenience overload — build + publish without a temporary at call sites.
    bool publish(EventType type, std::uint32_t a = 0, std::uint32_t b = 0,
                 std::uint32_t c = 0, std::uint64_t tick = 0);

    const Event* events() const { return ring_.data(); }
    std::size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }

    void clear() {
        size_ = 0;
        for (std::size_t i = 0; i < kEventTypeCount; ++i) cycle_[i] = 0;
    }

    // Events dropped since init() because the ring was full (a tuning signal).
    std::uint64_t dropped() const { return dropped_; }

    // How many of `t` were published in the current cycle (reset by clear()).
    std::uint32_t cycle_count(EventType t) const {
        const std::size_t i = static_cast<std::size_t>(t);
        return i < kEventTypeCount ? cycle_[i] : 0u;
    }

    std::uint64_t total_count(EventType t) const {
        const std::size_t i = static_cast<std::size_t>(t);
        return i < kEventTypeCount ? total_[i] : 0u;
    }

    // Optional append-only history. Off by default. When on, every successfully
    // published event is also appended here and kept across clear() calls.
    void set_logging(bool on) { logging_ = on; }
    bool logging() const { return logging_; }
    const std::vector<Event>& log() const { return log_; }
    void clear_log() { log_.clear(); }

private:
    std::vector<Event> ring_;  // fixed capacity, reused each cycle
    std::size_t size_ = 0;     // live events in the ring this cycle
    std::uint64_t dropped_ = 0;
    std::uint32_t cycle_[kEventTypeCount] = {};
    std::uint64_t total_[kEventTypeCount] = {};
    bool logging_ = false;
    std::vector<Event> log_;   // grows only while logging_ is true
};

inline std::uint32_t pack_relation(std::int8_t v) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(v));
}
inline std::int8_t event_relation(std::uint32_t slot) {
    return static_cast<std::int8_t>(static_cast<std::int32_t>(slot));
}

} // namespace giga::game

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::Event, 24);
