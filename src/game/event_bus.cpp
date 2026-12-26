#include "game/event_bus.h"

namespace giga::game {

void EventBus::init() {
    ring_.assign(kCapacity, Event{});
    size_ = 0;
    ++epoch_;
    dropped_ = 0;
    deeds_.assign(kDeedWindowCap, Fact{});
    deedActors_.assign(kDeedWindowCap, Entity{entt::null});
    deedOver_.assign(kDeedWindowCap, Entity{entt::null});
    deeds_forget();
}

bool EventBus::publish(const Event& e) {
    // шина без init(): кольцо пусто — считаем полным и роняем со счётом, а не пишем в пустой вектор
    if (ring_.empty() || size_ >= kCapacity) {
        ++dropped_;
        return false;
    }
    ring_[size_++] = e;
    return true;
}

bool EventBus::publish(EventType type, std::uint32_t a, std::uint32_t b,
                       std::uint32_t c) {
    Event e;
    e.type = type;
    e.a = a;
    e.b = b;
    e.c = c;
    return publish(e);
}

const Fact* EventBus::deed_of(Entity who, std::uint32_t& at) const {
    while (at != deedNext_) {
        const std::uint32_t seq = at++;
        if (deed_actor(seq) == who) return &deed(seq);
    }
    return nullptr;
}

}
