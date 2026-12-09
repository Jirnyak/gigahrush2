#include "game/room_supply.h"

#include <algorithm>

#include "game/container.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/prop_system.h"

namespace giga::game {

namespace {

template <class VerbArray>
void add_verb_supply(FloorRooms& fr, RoomId room, const VerbArray& vec,
                     int mult) {
    auto& sup = room_ensure_supply(fr, room);
    const auto decl = fr.room_declared(room);
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        sup[v] += static_cast<std::int32_t>(vec[v]) * mult;
        const std::int32_t bound = static_cast<std::int32_t>(decl[v]) + sup[v];
        if (bound > fr.maxOffer[v]) fr.maxOffer[v] = bound;
    }
    if (mult > 0) rooms_bin_ceil_raise(fr, room);
}

void supply_count(FloorRooms& fr, const Registry& reg, LayerId layer) {
    fr.supplies.assign(1, {}); // слот 0: дефолтное нулевое предложение
    for (auto& rec : fr.records) rec.supplyIdx = 0;

    for (auto [e, ia, t] : reg.view<const Interactable, const Transform>().each())
        if (t.layer == layer && interact_valid(ia.row) &&
            !reg.all_of<DynamicBodyTag>(e))
            supply_add_interact(fr, room_at_pos(fr, t.pos), ia.row, +1);

    // ЗАПАС: содержимое контейнеров (ящики и трупы — один Container).
    for (auto [e, c, t] : reg.view<const Container, const Transform>().each()) {
        if (t.layer != layer || container_lock(reg, e) != kNoCond) continue;
        const RoomId room = room_at_pos(fr, t.pos);
        for (const ItemSlot& s : c.inv.slots)
            if (s.item != kInvalidItem && s.count > 0)
                supply_add_item(fr, room, s.item, static_cast<int>(s.count));
    }

    for (auto [e, p, t] : reg.view<const Pickup, const Transform>().each())
        if (t.layer == layer && p.item != kInvalidItem)
            supply_add_item(fr, room_at_pos(fr, t.pos), p.item,
                            static_cast<int>(p.count));
}

} // namespace

RoomId room_at_pos(const FloorRooms& fr, const vec3& pos) {
    return room_at(fr, cell_of_metres(pos.x), cell_of_metres(pos.y),
                   cell_of_metres(pos.z));
}

void supply_add_item(FloorRooms& fr, RoomId room, ItemId item,
                     int countDelta) {
    if (room == kNoRoom || room > fr.features.size() || !item_valid(item) ||
        countDelta == 0)
        return;
    add_verb_supply(fr, room, item_verbs(item), countDelta);
}

void supply_add_interact(FloorRooms& fr, RoomId room, InteractId id, int sign) {
    if (room == kNoRoom || room > fr.features.size() || !interact_valid(id) ||
        sign == 0)
        return;
    add_verb_supply(fr, room, kInteractVerbs[static_cast<std::size_t>(id)], sign);
}

void rooms_supply_rebuild(FloorRooms& fr, Registry& reg, LayerId layer) {
    if (const EventBus* bus = reg.ctx().find<EventBus>()) {
        fr.supplyBusEpoch = bus->epoch();
        fr.supplyBusFrom = static_cast<std::uint32_t>(bus->size());
    }
    supply_cells_book(reg, layer);
    supply_count(fr, reg, layer);
    fr.supplyCounted = true;
}

std::uint64_t rooms_supply_print(const FloorRooms& fr, std::uint32_t& rooms) {
    rooms = 0;
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < fr.records.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1);
        const auto sup = fr.room_supply(id);
        bool any = false;
        for (std::size_t v = 0; v < kVerbCount; ++v) {
            const std::int32_t x = sup[v];
            any = any || x != 0;
            for (int b = 0; b < 4; ++b) {
                h ^= static_cast<std::uint8_t>(
                    static_cast<std::uint32_t>(x) >> (8 * b));
                h *= 0x100000001b3ull;
            }
        }
        rooms += any ? 1u : 0u;
    }
    return h;
}

FloorRooms* rooms_in_ctx(Registry& reg) {
    return reg.ctx().find<FloorRooms>();
}

std::uint32_t rooms_supply_drift(const FloorRooms& fr, const Registry& reg,
                                 LayerId layer) {
    FloorRooms truth = fr;
    supply_count(truth, reg, layer);
    std::uint32_t rooms = 0;
    for (std::size_t i = 0; i < fr.records.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1);
        const auto a = fr.room_supply(id);
        const auto b = truth.room_supply(id);
        if (!std::equal(a.begin(), a.end(), b.begin())) ++rooms;
    }
    return rooms;
}

void rooms_supply_step(FloorRooms& fr, const EventBus& bus) {
    const std::size_t n = bus.size();
    const Event* batch = bus.events();
    const std::size_t from =
        (fr.supplyBusEpoch == bus.epoch() && fr.supplyBusFrom <= n)
            ? fr.supplyBusFrom
            : 0u;
    fr.supplyBusEpoch = bus.epoch();
    fr.supplyBusFrom = static_cast<std::uint32_t>(n);
    for (std::size_t i = from; i < n; ++i) {
        const Event& ev = batch[i];
        switch (ev.type) {
            case EventType::PropDetached: {
                const InteractId id = static_cast<InteractId>(ev.d);
                if (ev.d != kNoInteractId && interact_valid(id)) {
                    const vec3 pos{static_cast<float>(ev.a),
                                   static_cast<float>(ev.b),
                                   static_cast<float>(ev.c)};
                    supply_add_interact(fr, room_at_pos(fr, pos), id, -1);
                }
                break;
            }
            case EventType::ContainerSupply: {
                int cx = 0, cy = 0, cz = 0;
                unpack_event_cell(ev.a, cx, cy, cz);
                const ItemId item = static_cast<ItemId>(ev.b);
                const std::int32_t delta = static_cast<std::int32_t>(ev.c);
                supply_add_item(fr, room_at(fr, cx, cy, cz), item, delta);
                break;
            }
            case EventType::InteractSupply: {
                int cx = 0, cy = 0, cz = 0;
                unpack_event_cell(ev.a, cx, cy, cz);
                const InteractId id = static_cast<InteractId>(ev.d);
                const int sign = static_cast<int>(static_cast<std::int32_t>(ev.b));
                supply_add_interact(fr, room_at(fr, cx, cy, cz), id, sign);
                break;
            }
            default:
                break;
        }
    }
}

} // namespace giga::game
