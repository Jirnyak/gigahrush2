#include "game/container.h"

#include "ecs/components.h"
#include "game/prop_system.h"
#include "game/room_supply.h"

namespace giga::game {

namespace {

constexpr vec3 kOpenColour{0.16f, 0.18f, 0.15f};

} // namespace

bool container_mark_opened(Registry& reg, Entity e, Container& c) {
    c.opened = true;
    Renderable* r = reg.try_get<Renderable>(e);
    if (r == nullptr) return false;
    if (r->color.x == kOpenColour.x && r->color.y == kOpenColour.y &&
        r->color.z == kOpenColour.z)
        return false;
    r->color = kOpenColour;
    return true;
}

CondId container_lock(const Registry& reg, Entity e) {
    const Interactable* ia = reg.try_get<Interactable>(e);
    return ia != nullptr && interact_valid(ia->row) ? interact_def(ia->row).need
                                                    : kNoCond;
}

std::uint16_t container_take_slot(Registry& reg, Entity box, Inventory& to,
                                  int slot, std::uint16_t want) {
    if (!reg.valid(box) || slot < 0 || slot >= kInvSlots) return 0;
    Container* c = reg.try_get<Container>(box);
    const Transform* t = reg.try_get<const Transform>(box);
    if (c == nullptr || t == nullptr) return 0;
    ItemSlot& sl = c->inv.slots[slot];
    if (!item_valid(sl.item) || sl.count == 0) return 0;
    const std::uint16_t n = want < sl.count ? want : sl.count;
    const std::uint16_t moved =
        static_cast<std::uint16_t>(n - inventory_give(to, sl.item, n, sl.condition));
    if (moved == 0) return 0;
    if (container_lock(reg, box) == kNoCond)
        supply_item_at(reg, t->pos, sl.item, -static_cast<int>(moved));
    sl.count = static_cast<std::uint16_t>(sl.count - moved);
    if (sl.count == 0) sl = ItemSlot{};
    return moved;
}

std::uint16_t container_put(Registry& reg, Entity box, ItemSlot& from, std::uint16_t want) {
    if (!reg.valid(box) || !item_valid(from.item) || from.count == 0) return 0;
    Container* c = reg.try_get<Container>(box);
    const Transform* t = reg.try_get<const Transform>(box);
    if (c == nullptr || t == nullptr) return 0;
    const std::uint16_t n = want < from.count ? want : from.count;
    const std::uint16_t moved =
        static_cast<std::uint16_t>(n - inventory_give(c->inv, from.item, n, from.condition));
    if (moved == 0) return 0;
    if (container_lock(reg, box) == kNoCond)
        supply_item_at(reg, t->pos, from.item, +static_cast<int>(moved));
    from.count = static_cast<std::uint16_t>(from.count - moved);
    if (from.count == 0) from = ItemSlot{};
    return moved;
}

} // namespace giga::game
