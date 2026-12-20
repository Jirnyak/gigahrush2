#include "game/event_bus.h"

namespace giga::game {

void EventBus::init() {
    // Size the ring to its fixed capacity once; index [0, kCapacity) is always
    // valid so publish() never reallocates. size_ is the live-count high mark.
    ring_.assign(kCapacity, Event{});
    size_ = 0;
    ++epoch_;
    dropped_ = 0;
    for (std::size_t i = 0; i < kEventTypeCount; ++i) {
        cycle_[i] = 0;
    }
    deeds_.assign(kDeedWindowCap, Fact{});
    deedActors_.assign(kDeedWindowCap, Entity{entt::null});
    deeds_forget();
}

bool EventBus::publish(const Event& e) {
    // шина без init(): кольцо пусто — считаем полным и роняем со счётом, а не пишем в пустой вектор
    if (ring_.empty() || size_ >= kCapacity) {
        ++dropped_;
        return false;
    }
    ring_[size_++] = e;
    const std::size_t ix = static_cast<std::size_t>(e.type);
    if (ix < kEventTypeCount) {
        ++cycle_[ix];
    }
    return true;
}

bool EventBus::publish(EventType type, std::uint32_t a, std::uint32_t b,
                       std::uint32_t c, std::uint64_t tick) {
    Event e;
    e.type = type;
    e.a = a;
    e.b = b;
    e.c = c;
    e.tick = tick;
    return publish(e);
}

} // namespace giga::game
