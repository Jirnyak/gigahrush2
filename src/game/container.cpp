#include "game/container.h"

#include "ecs/components.h"
#include "game/event_bus.h"
#include "game/prop_system.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr vec3 kOpenColour{0.16f, 0.18f, 0.15f};

std::uint16_t transfer_slot(Registry& reg, Entity box, ItemSlot& src,
                            Inventory& dst, std::uint16_t want,
                            std::int32_t sign, EventBus* bus,
                            const vec3& pos) {
    if (!item_valid(src.item) || src.count == 0 || want == 0) return 0;
    const std::uint16_t n = want < src.count ? want : src.count;
    const std::uint16_t moved = static_cast<std::uint16_t>(
        n - inventory_give(dst, src.item, n, src.condition));
    if (moved == 0) return 0;
    if (container_lock(reg, box) == kNoCond)
        publish_item_supply(reg, pos, src.item,
                            sign * static_cast<std::int32_t>(moved), bus);
    src.count = static_cast<std::uint16_t>(src.count - moved);
    if (src.count == 0) src = ItemSlot{};
    return moved;
}

} // namespace

void publish_item_supply(Registry& reg, const vec3& pos, ItemId item,
                         std::int32_t delta, EventBus* bus) {
    EventBus* out = bus != nullptr ? bus : reg.ctx().find<EventBus>();
    if (out == nullptr || delta == 0) return;
    out->publish(EventType::ContainerSupply,
                 pack_event_cell(cell_of_metres(pos.x), cell_of_metres(pos.y),
                                 cell_of_metres(pos.z)),
                 item_bits(item), static_cast<std::uint32_t>(delta));
}

bool container_mark_opened(Registry& reg, Entity e, Container& c) {
    c.opened = true;
    if (!reg.valid(e)) return false;
    Renderable* r = reg.try_get<Renderable>(e);
    if (r == nullptr) return false;
    if (r->color.x == kOpenColour.x && r->color.y == kOpenColour.y &&
        r->color.z == kOpenColour.z)
        return false;
    r->color = kOpenColour;
    return true;
}

CondId container_lock(const Registry& reg, Entity e) {
    if (!reg.valid(e)) return kNoCond;
    const Interactable* ia = reg.try_get<Interactable>(e);
    return ia != nullptr && interact_valid(ia->row) ? interact_def(ia->row).need
                                                    : kNoCond;
}

std::uint16_t container_take_slot(Registry& reg, Entity box, Inventory& to,
                                  int slot, std::uint16_t want,
                                  EventBus* bus) {
    if (!reg.valid(box) || slot < 0 || slot >= kInvSlots) return 0;
    Container* c = reg.try_get<Container>(box);
    const Transform* t = reg.try_get<const Transform>(box);
    if (c == nullptr || t == nullptr) return 0;
    return transfer_slot(reg, box, c->inv.slots[slot], to, want, -1, bus,
                         t->pos);
}

std::uint16_t container_put(Registry& reg, Entity box, ItemSlot& from,
                            std::uint16_t want, EventBus* bus) {
    if (!reg.valid(box)) return 0;
    Container* c = reg.try_get<Container>(box);
    const Transform* t = reg.try_get<const Transform>(box);
    if (c == nullptr || t == nullptr) return 0;
    return transfer_slot(reg, box, from, c->inv, want, +1, bus, t->pos);
}

} // namespace giga::game
