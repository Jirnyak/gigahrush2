#include "game/room_supply.h"

#include "game/container.h"
#include "game/item_table.h"
#include "game/loot.h"
#include "game/prop_system.h"

namespace giga::game {

RoomId room_at_pos(const FloorRooms& fr, const vec3& pos) {
    return room_at(fr, cell_of_metres(pos.x), cell_of_metres(pos.y),
                   cell_of_metres(pos.z));
}

void supply_add_item(FloorRooms& fr, RoomId room, std::uint16_t item,
                     int countDelta) {
    if (room == kNoRoom || room > fr.features.size() || !item_valid(item) ||
        countDelta == 0)
        return;
    auto& sup = room_ensure_supply(fr, room);
    const auto decl = fr.room_declared(room);
    const auto& vec = kItemVerbs[item - 1]; // item ids 1-based ([item_table.h])
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        sup[v] += static_cast<std::int32_t>(vec[v]) * countDelta;
        const std::int32_t bound = static_cast<std::int32_t>(decl[v]) + sup[v];
        if (bound > fr.maxOffer[v]) fr.maxOffer[v] = bound;
    }
    if (countDelta > 0) rooms_bin_ceil_raise(fr, room); // потолки бинов, room.h
}

void supply_add_interact(FloorRooms& fr, RoomId room, InteractId id, int sign) {
    if (room == kNoRoom || room > fr.features.size() || !interact_valid(id) ||
        sign == 0)
        return;
    auto& sup = room_ensure_supply(fr, room);
    const auto decl = fr.room_declared(room);
    const auto& vec = kInteractVerbs[static_cast<std::size_t>(id)];
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        sup[v] += static_cast<std::int32_t>(vec[v]) * sign;
        const std::int32_t bound = static_cast<std::int32_t>(decl[v]) + sup[v]; // храповик,
        if (bound > fr.maxOffer[v]) fr.maxOffer[v] = bound;                      // см. выше
    }
    if (sign > 0) rooms_bin_ceil_raise(fr, room); // потолки бинов, room.h
}

void rooms_supply_rebuild(FloorRooms& fr, Registry& reg, LayerId layer) {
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
            if (s.item != 0 && s.count > 0)
                supply_add_item(fr, room, s.item, static_cast<int>(s.count));
    }

    for (auto [e, p, t] : reg.view<const Pickup, const Transform>().each())
        if (t.layer == layer && p.item != kInvalidItem)
            supply_add_item(fr, room_at_pos(fr, t.pos), p.item,
                            static_cast<int>(p.count));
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

void supply_item_at(Registry& reg, const vec3& pos, std::uint16_t item,
                    int countDelta) {
    if (FloorRooms* fr = rooms_in_ctx(reg))
        supply_add_item(*fr, room_at_pos(*fr, pos), item, countDelta);
}

void supply_interact_at(Registry& reg, const vec3& pos, InteractId id, int sign) {
    if (FloorRooms* fr = rooms_in_ctx(reg))
        supply_add_interact(*fr, room_at_pos(*fr, pos), id, sign);
}

} // namespace giga::game
