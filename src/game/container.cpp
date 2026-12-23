#include "game/container.h"

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/event_bus.h"
#include "game/item_charge.h"
#include "game/noise.h"
#include "game/prop_system.h"
#include "game/room.h"
#include "world/types.h"

namespace giga::game {

namespace {

std::uint32_t supply_cell_of(const vec3& pos) {
    return pack_event_cell(cell_of_metres(pos.x), cell_of_metres(pos.y),
                           cell_of_metres(pos.z));
}

RoomId room_of_cell(const FloorRooms& fr, std::uint32_t cell) {
    int cx = 0, cy = 0, cz = 0;
    unpack_event_cell(cell, cx, cy, cz);
    return room_at(fr, cx, cy, cz);
}

void move_supply(EventBus& bus, std::uint32_t was, std::uint32_t now,
                 ItemId item, std::uint16_t count) {
    if (!item_valid(item) || count == 0) return;
    const std::int32_t n = static_cast<std::int32_t>(count);
    bus.publish(EventType::ContainerSupply, was, item_bits(item),
                static_cast<std::uint32_t>(-n));
    bus.publish(EventType::ContainerSupply, now, item_bits(item),
                static_cast<std::uint32_t>(n));
}

std::uint16_t transfer_slot(Registry& reg, Entity box, ItemSlot& src,
                            Inventory& dst, std::uint16_t want,
                            std::int32_t sign, EventBus* bus,
                            NoiseField* noise) {
    if (!item_valid(src.item) || src.count == 0 || want == 0) return 0;
    for (const ItemSlot& s : dst.slots)
        if (&src == &s) return 0;
    const std::uint16_t n = want < src.count ? want : src.count;
    const std::int64_t had = inventory_count(dst, src.item);
    const std::uint16_t moved = static_cast<std::uint16_t>(
        n - inventory_give(dst, src.item, n, stack_part(src, n).charge));
    if (moved == 0) return 0;
    // Две початые сливаются в одну: в ящике прибавилось меньше вещей, чем ушло из клетки
    const std::int32_t delta =
        sign < 0 ? -static_cast<std::int32_t>(moved)
                 : static_cast<std::int32_t>(inventory_count(dst, src.item) - had);
    if (container_lock(reg, box) == kNoCond)
        publish_item_supply(reg, box, src.item, delta, bus);
    if (noise != nullptr) {
        if (const Transform* tr = reg.try_get<const Transform>(box))
            noise_publish(*noise, tr->layer, tr->pos,
                          sound_noise(SoundRow::CrateOpen), kNoiseAnonActor);
    }
    stack_drop(src, moved);
    return moved;
}

}

void publish_item_supply(Registry& reg, Entity holder, ItemId item,
                         std::int32_t delta, EventBus* bus) {
    if (delta == 0 || !item_valid(item) || !reg.valid(holder)) return;
    std::uint32_t cell = 0;
    if (const SupplyCell* sc = reg.try_get<SupplyCell>(holder)) {
        cell = sc->cell;
    } else {
        const Transform* t = reg.try_get<const Transform>(holder);
        if (t == nullptr) return;
        cell = supply_cell_of(t->pos);
        reg.emplace<SupplyCell>(holder, SupplyCell{cell});
    }
    if (!supply_open(reg.ctx().find<FloorRooms>())) return;
    EventBus* out = bus != nullptr ? bus : reg.ctx().find<EventBus>();
    if (out == nullptr) return;
    out->publish(EventType::ContainerSupply, cell, item_bits(item),
                 static_cast<std::uint32_t>(delta));
}

void supply_cells_book(Registry& reg, LayerId layer) {
    for (auto [e, c, t] : reg.view<const Container, const Transform>().each())
        if (t.layer == layer)
            reg.emplace_or_replace<SupplyCell>(e, SupplyCell{supply_cell_of(t.pos)});
    for (auto [e, p, t] : reg.view<const Pickup, const Transform>().each())
        if (t.layer == layer)
            reg.emplace_or_replace<SupplyCell>(e, SupplyCell{supply_cell_of(t.pos)});
}

std::uint32_t supply_cells_follow(Registry& reg, LayerId layer, EventBus& bus) {
    const FloorRooms* fr = reg.ctx().find<FloorRooms>();
    std::uint32_t moved = 0;
    for (auto [e, sc, t] :
         reg.view<SupplyCell, const Transform>(entt::exclude<StaticPropTag>).each()) {
        if (t.layer != layer) continue;
        const std::uint32_t now = supply_cell_of(t.pos);
        if (now == sc.cell) continue;
        const std::uint32_t was = sc.cell;
        sc.cell = now;
        if (fr != nullptr && room_of_cell(*fr, was) == room_of_cell(*fr, now))
            continue;
        ++moved;
        if (const Pickup* p = reg.try_get<const Pickup>(e))
            move_supply(bus, was, now, p->item, p->count);
        const Container* c = reg.try_get<const Container>(e);
        if (c == nullptr || container_lock(reg, e) != kNoCond) continue;
        for (const ItemSlot& s : c->inv.slots)
            move_supply(bus, was, now, s.item, s.count);
    }
    return moved;
}

CondId container_lock(const Registry& reg, Entity e) {
    if (!reg.valid(e)) return kNoCond;
    const Interactable* ia = reg.try_get<const Interactable>(e);
    return ia != nullptr && interact_valid(ia->row) ? interact_def(ia->row).need
                                                    : kNoCond;
}

std::uint16_t container_take_slot(Registry& reg, Entity box, Inventory& to,
                                  int slot, std::uint16_t want,
                                  EventBus* bus, NoiseField* noise) {
    if (!reg.valid(box) || slot < 0 || slot >= kInvSlots) return 0;
    Container* c = reg.try_get<Container>(box);
    if (c == nullptr || !reg.all_of<Transform>(box)) return 0;
    return transfer_slot(reg, box, c->inv.slots[slot], to, want, -1, bus, noise);
}

std::uint16_t container_put(Registry& reg, Entity box, ItemSlot& from,
                            std::uint16_t want, EventBus* bus,
                            NoiseField* noise) {
    if (!reg.valid(box)) return 0;
    Container* c = reg.try_get<Container>(box);
    if (c == nullptr || !reg.all_of<Transform>(box)) return 0;
    return transfer_slot(reg, box, from, c->inv, want, +1, bus, noise);
}

}
