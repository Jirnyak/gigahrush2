#include "game/floor_crates.h"

#include <cstdio>
#include <vector>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/loot.h"
#include "game/loot_roll.h"
#include "game/prop_system.h"
#include "game/room_supply.h"
#include "world/anchor.h"
#include "world/medium.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

ContainerKind pick_kind(const FloorSpec& spec, std::uint32_t h) {
    const CrateBand* tab = spec.crates;
    const std::size_t n = kMaxCrateBands;
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < n; ++i) total += tab[i].weight;
    if (total == 0) return ContainerKind::RoomStash; // зовущий проверил смесь
    std::uint32_t r = h % total;
    for (std::size_t i = 0; i < n; ++i) {
        if (r < tab[i].weight) return tab[i].kind;
        r -= tab[i].weight;
    }
    return ContainerKind::RoomStash;
}

// Модуль без ящиков (все веса 0) — законная строка правил, а не ошибка.
bool crates_wanted(const FloorSpec& spec) {
    for (std::size_t i = 0; i < kMaxCrateBands; ++i)
        if (spec.crates[i].weight != 0) return true;
    return false;
}

} // namespace

std::uint32_t container_budget(std::size_t roomCount) {
    std::uint32_t n = static_cast<std::uint32_t>(roomCount / 16u);
    if (n < kContainerFloorMin) n = kContainerFloorMin;
    return n;
}

Container crate_fill(ContainerKind kind, int floor, std::uint32_t seed) {
    Container c;
    c.kind = static_cast<std::uint8_t>(kind);
    (void)loot_by_profile(container_def(kind).profile, floor, seed, c.inv);
    return c;
}

Container& attach_crate(Registry& reg, Entity prop, ContainerKind kind, int floor,
                        std::uint32_t seed) {
    if (const Container* prev = reg.try_get<const Container>(prop);
        prev != nullptr && container_lock(reg, prop) == kNoCond) {
        for (const ItemSlot& s : prev->inv.slots)
            if (item_valid(s.item) && s.count > 0)
                publish_item_supply(reg, prop, s.item,
                                    -static_cast<std::int32_t>(s.count));
    }
    attach_prop_interact(reg, prop, container_def(kind).interact);
    Container& c = reg.emplace_or_replace<Container>(prop, crate_fill(kind, floor, seed));
    if (container_lock(reg, prop) == kNoCond)
        for (const ItemSlot& s : c.inv.slots)
            if (item_valid(s.item) && s.count > 0)
                publish_item_supply(reg, prop, s.item, s.count);
    return c;
}

ItemId crate_key(Registry& reg, ItemInstances& inst, Entity crate, int floor,
                 std::uint32_t room) {
    const Interactable* ia = reg.try_get<Interactable>(crate);
    if (ia == nullptr || !interact_valid(ia->row) ||
        interact_def(ia->row).needItem == 0)
        return kInvalidItem;
    const ItemId item =
        item_born(inst, item_of_row(interact_def(ia->row).needItem),
                  ObjectRef{ObjectKind::Room, 0, static_cast<std::int16_t>(floor), room});
    if (item != kInvalidItem) reg.emplace_or_replace<NeedItem>(crate, NeedItem{item});
    return item;
}

std::uint32_t spawn_floor_containers(Registry& reg, const World& world,
                                     int floorNumber, const FloorSpec& spec,
                                     LayerId layer, std::uint32_t seed,
                                     std::uint32_t cap, ItemInstances* inst) {
    if (!crates_wanted(spec)) return 0;
    // НАСТОЯЩИЕ комнаты этажа (rooms-object F): ящик селится в объявленной
    // модулем комнате — случайная комната, место в ней даёт дверь постановки.
    const FloorRooms* fr = rooms_in_ctx(reg);
    if (fr == nullptr || fr->empty()) {
        std::printf("[crates] floor %d: no declared rooms — spawn skipped\n",
                    floorNumber);
        return 0;
    }
    std::uint32_t want = container_budget(fr->size());
    if (cap && want > cap) want = cap;

    std::uint32_t made = 0, noSpot = 0, wet = 0, refused = 0, locked = 0;
    std::int64_t rub = 0;
    std::vector<std::pair<Entity, RoomId>> needy;
    std::vector<Entity> open;
    StandSpot spot;
    for (std::uint32_t i = 0; i < want; ++i) {
        const std::uint32_t h = giga::hash_u32(seed ^ (i * 0x85ebca6bu));
        const std::uint32_t roomIdx = h % static_cast<std::uint32_t>(fr->size());
        const RoomId id = static_cast<RoomId>(roomIdx + 1); // RoomId = индекс + 1
        if (room_stand_spots(world, *fr, id, giga::hash_u32(h ^ 0x51ED270Bu),
                             &spot, 1) == 0) {
            ++noSpot;
            continue;
        }
        const int ax = anchor_face_axis(spot.floorFace);
        const int dir = anchor_face_dir(spot.floorFace);
        const int ix = spot.cx + (ax == 0 ? dir : 0);
        const int iy = spot.cy + (ax == 1 ? dir : 0);
        const int iz = spot.cz + (ax == 2 ? dir : 0);
        if ((medium_level_at(world,
                             macro_index(wrap_macro(ix), wrap_macro(iy),
                                         wrap_macro(iz))) &
             0xFFFFu) >= kWetQuanta) {
            ++wet;
            continue;
        }
        const Entity e =
            place_prop_standing(reg, world, layer, spot.cx, spot.cy, spot.cz,
                                spot.floorFace, spot.backFace, PropId::SupplyCrate);
        if (e == entt::null) {
            ++refused;
            continue;
        }
        const ContainerKind kind = pick_kind(spec, giga::hash_u32(h ^ 0x5bf03635u));
        rub += inventory_value(
            attach_crate(reg, e, kind, floorNumber, giga::hash_u32(h ^ 0xc2b2ae35u))
                .inv);
        if (container_lock(reg, e) != kNoCond) ++locked;
        else open.push_back(e);
        if (interact_def(container_def(kind).interact).needItem != 0)
            needy.emplace_back(e, id);
        ++made;
    }
    std::uint32_t born = 0, homeless = 0;
    if (inst != nullptr) {
        for (std::size_t k = 0; k < needy.size(); ++k) {
            const auto [e, room] = needy[k];
            const ItemId item = crate_key(reg, *inst, e, floorNumber,
                                          static_cast<std::uint32_t>(room));
            if (item == kInvalidItem) continue;
            ++born;
            const std::uint32_t pick = giga::hash_u32(
                seed ^ 0x6b6579u ^ (static_cast<std::uint32_t>(k) * 0x9e3779b9u));
            if (open.empty()) {
                ++homeless;
            } else {
                const Entity dst = open[pick % open.size()];
                if (inventory_give(reg.get<Container>(dst).inv, item, 1) != 0)
                    ++homeless;
                else
                    publish_item_supply(reg, dst, item, 1);
            }
        }
    }
    std::printf("[crates] floor %d: %u of %u (no spot %u, wet %u, refused %u), "
                "под замком %u, предметов замков рождено %u (без ящика %u), ₽ %lld\n",
                floorNumber, made, want, noSpot, wet, refused, locked, born,
                homeless, static_cast<long long>(rub));
    return made;
}

} // namespace giga::game
