#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/fact.h"

namespace giga::game {

enum class EventType : std::uint16_t {
    None = 0,
    // A prop fell out of the world and needs a GPU handoff.
    // a = pos.x, b = pos.y, c = pos.z
    PropDetached,
    ContainerSupply,
    InteractSupply,
};

inline constexpr std::size_t kEventTypeCount = 4;
static_assert(static_cast<std::size_t>(EventType::InteractSupply) + 1 ==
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
    // 4 деяния на место тела этажа: 2^14 тел × 4
    static constexpr std::uint32_t kDeedWindowCap = 1u << 16;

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
        deedRead_ = deedNext_;
    }

    void deed_put(const Fact& f, Entity actor) {
        if (deeds_.empty()) return;
        const std::uint32_t seq = deedNext_++;
        Fact& slot = deeds_[seq & (kDeedWindowCap - 1u)];
        slot = f;
        slot.seq = seq;
        deedActors_[seq & (kDeedWindowCap - 1u)] = actor;
    }
    std::uint32_t deeds_begin() const {
        return deedNext_ - deedRead_ > kDeedWindowCap ? deedNext_ - kDeedWindowCap : deedRead_;
    }
    std::uint32_t deeds_end() const { return deedNext_; }
    const Fact& deed(std::uint32_t seq) const { return deeds_[seq & (kDeedWindowCap - 1u)]; }
    Entity deed_actor(std::uint32_t seq) const {
        return deedActors_[seq & (kDeedWindowCap - 1u)];
    }
    void deeds_forget() {
        deedNext_ = 0;
        deedRead_ = 0;
    }
    void deeds_load(const Fact* f, std::uint32_t n, std::uint32_t unread) {
        deeds_forget();
        if (deeds_.empty() || n == 0) return;
        for (std::uint32_t i = 0; i < n; ++i) {
            const std::uint32_t at = f[i].seq & (kDeedWindowCap - 1u);
            deeds_[at] = f[i];
            deedActors_[at] = Entity{entt::null};
        }
        deedNext_ = f[n - 1].seq + 1u;
        deedRead_ = deedNext_ - unread;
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
    std::vector<Fact> deeds_;
    std::vector<Entity> deedActors_;
    std::uint32_t deedNext_ = 0;
    std::uint32_t deedRead_ = 0;
};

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

#include "core/po2.h"

GIGA_PO2(giga::game::EventBus::kDeedWindowCap);
static_assert(giga::game::EventBus::kDeedWindowCap >= giga::game::EventBus::kCapacity);
