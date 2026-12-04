#include "game/container.h"

#include <cstdio>
#include <vector>

#include "core/wrap.h"
#include "core/rng.h"
#include "ecs/components.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/room_supply.h"
#include "game/prop_system.h"
#include "world/anchor.h"
#include "world/surface.h"
#include "world/medium.h"
#include "world/materials.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

constexpr vec3 kOpenColour{0.16f, 0.18f, 0.15f};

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

std::uint32_t build_pool(ContainerKind kind, int floorZ, std::int32_t cap,
                         std::vector<ItemId>& pool,
                         std::vector<std::uint32_t>& cum) {
    std::uint32_t total = 0;
    for (const ItemId id : item_rows()) {
        const std::uint32_t w = item_weight_on_floor(id, floorZ);
        if (w == 0) continue;
        const ItemDef& d = item_def(id);
        if (d.value > cap) continue;
        // A weapon crate carries weapons and ammo and nothing else; that is what makes
        // it worth crossing a floor for rather than being a differently-coloured stash.
        if (kind == ContainerKind::WeaponCrate) {
            const auto cat = static_cast<ItemCategory>(d.category);
            if (cat != ItemCategory::Weapon && cat != ItemCategory::Ammo) continue;
        }
        // A public box is survival support, per the reference: consumables only. This
        // is why it stays useful at depth without ever being a jackpot.
        if (kind == ContainerKind::PublicBox) {
            const auto cat = static_cast<ItemCategory>(d.category);
            if (cat != ItemCategory::Food && cat != ItemCategory::Drink &&
                cat != ItemCategory::Medicine && cat != ItemCategory::Ammo)
                continue;
        }
        total += w;
        pool.push_back(id);
        cum.push_back(total);
    }
    return total;
}

void roll_cash(Container& c, ContainerKind kind, std::int32_t cap,
               std::uint32_t seed) {
    if (kind == ContainerKind::WeaponCrate) return;
    const std::uint32_t hc = giga::hash_u32(seed ^ 0xCA5B0117u);
    std::int32_t cash = static_cast<std::int32_t>(
        hc % static_cast<std::uint32_t>(cap + 1));
    if (kind == ContainerKind::PublicBox)
        cash = static_cast<std::int32_t>(hc % 121u);
    if (cash > 65535) cash = 65535;
    if (cash > 0) {
        c.inv.slots[kContainerRollSlots - 1] =
            ItemSlot{kItemRuble, static_cast<std::uint16_t>(cash), 255};
    }
}

Container roll_in_room(ContainerKind kind, int floorZ, std::uint32_t seed) {
    Container c;
    c.kind = static_cast<std::uint8_t>(kind);

    // THE rule: the floor's band sets the ceiling, the kind takes a fixed share of it.
    // A public box on floor -50 is still a public box.
    const std::int32_t bandCap = kLootValueCap[economy_band(floorZ)];
    const std::int32_t cap =
        bandCap * kContainerCapPct[static_cast<std::size_t>(kind)] / 100;

    // Candidate items, weighted by the same depth-gated spawn weight the mob-drop path
    // uses, so one item table drives both.
    std::vector<ItemId> pool;
    std::vector<std::uint32_t> cum;
    std::uint32_t total = build_pool(kind, floorZ, cap, pool, cum);
    if (total == 0) {           // no legal item here; the cash still rides
        roll_cash(c, kind, cap, seed);
        return c;
    }

    // How many slots this kind fills. A safe holds fewer, better things.
    const std::uint32_t h0 = giga::hash_u32(seed);
    int fill;
    switch (kind) {
        case ContainerKind::PublicBox:   fill = 1 + static_cast<int>(h0 % 2u); break;
        case ContainerKind::Safe:        fill = 1 + static_cast<int>(h0 % 2u); break;
        case ContainerKind::WeaponCrate: fill = 3; break;   // ammo + two weapons
        default:                         fill = 1 + static_cast<int>(h0 % 3u); break;
    }
    if (fill > kContainerRollSlots) fill = kContainerRollSlots;

    // патроны кладутся напрямую: у всех строк ammo в items.csv spawn_w_milli = 0, ролл их не выдаст
    int firstSlot = 0;
    if (kind == ContainerKind::WeaponCrate) {
        ItemId ammo = kInvalidItem;
        std::int32_t cheapest = 0;
        for (const ItemId id : item_rows()) {
            const ItemDef& d = item_def(id);
            if (static_cast<ItemCategory>(d.category) != ItemCategory::Ammo) continue;
            if (d.value <= 0 || d.value > cap) continue;
            if (d.stackMax < 8) continue;              // a useful quantity, not one round
            if (ammo == kInvalidItem || d.value < cheapest) {
                ammo = id;
                cheapest = d.value;
            }
        }
        if (ammo != kInvalidItem) {
            const std::uint16_t st = item_def(ammo).stackMax;
            const std::uint32_t n = 8u + (giga::hash_u32(seed ^ 0xA11A0u) % 16u);
            c.inv.slots[0] =
                ItemSlot{ammo, static_cast<std::uint16_t>(n > st ? st : n), 255};
            firstSlot = 1;
        }
    }

    for (int i = firstSlot; i < fill; ++i) {
        const std::uint32_t h = giga::hash_u32(seed ^ (static_cast<std::uint32_t>(i + 1) *
                                                 0x9e3779b9u));
        const std::uint32_t r = h % total;
        std::size_t lo = 0, hi = cum.size() - 1;
        while (lo < hi) {
            const std::size_t mid = (lo + hi) / 2;
            if (cum[mid] <= r) lo = mid + 1; else hi = mid;
        }
        const ItemId id = pool[lo];
        const std::uint16_t stack = item_def(id).stackMax;
        // Consumables and ammo come in useful numbers; anything else comes as one.
        std::uint32_t n = 1;
        if (stack > 1) n = 1u + ((h >> 8) % (stack < 12u ? stack : 12u));
        c.inv.slots[i] = ItemSlot{id, static_cast<std::uint16_t>(n), 255};
    }

    roll_cash(c, kind, cap, seed);
    return c;
}

} // namespace

std::uint32_t container_budget(std::size_t roomCount) {
    std::uint32_t n = static_cast<std::uint32_t>(roomCount / 16u);
    if (n < kContainerFloorMin) n = kContainerFloorMin;
    return n;
}

Container roll_container(ContainerKind kind, int floorZ, std::uint32_t seed) {
    return roll_in_room(kind, floorZ, seed);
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
        attach_prop_interact(reg, e, container_interact(kind));
        reg.emplace<Container>(
            e, roll_in_room(kind, floorNumber, giga::hash_u32(h ^ 0xc2b2ae35u)));
        if (container_lock(reg, e) != kNoCond) ++locked;
        else open.push_back(e);
        if (interact_def(container_interact(kind)).needItem != 0)
            needy.emplace_back(e, id);
        ++made;
    }
    std::uint32_t born = 0, homeless = 0;
    if (inst != nullptr) {
        for (std::size_t k = 0; k < needy.size(); ++k) {
            const auto [e, room] = needy[k];
            const InteractId row = reg.get<const Interactable>(e).row;
            const ItemId item = item_born(
                *inst, item_of_row(interact_def(row).needItem),
                ObjectRef{ObjectKind::Room, 0, static_cast<std::int16_t>(floorNumber),
                          static_cast<std::uint32_t>(room)});
            if (item == kInvalidItem) continue;
            reg.emplace<NeedItem>(e, NeedItem{item});
            ++born;
            const std::uint32_t pick = giga::hash_u32(
                seed ^ 0x6b6579u ^ (static_cast<std::uint32_t>(k) * 0x9e3779b9u));
            if (open.empty() ||
                inventory_give(reg.get<Container>(open[pick % open.size()]).inv,
                               item, 1) != 0)
                ++homeless;
        }
    }
    std::printf("[crates] floor %d: %u of %u (no spot %u, wet %u, refused %u), "
                "под замком %u, предметов замков рождено %u (без ящика %u)\n",
                floorNumber, made, want, noSpot, wet, refused, locked, born,
                homeless);
    return made;
}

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
                                  int slot) {
    if (!reg.valid(box) || slot < 0 || slot >= kInvSlots) return 0;
    Container* c = reg.try_get<Container>(box);
    const Transform* t = reg.try_get<const Transform>(box);
    if (c == nullptr || t == nullptr) return 0;
    ItemSlot& sl = c->inv.slots[slot];
    if (!item_valid(sl.item) || sl.count == 0) return 0;
    const std::uint16_t unplaced =
        inventory_give(to, sl.item, sl.count, sl.condition);
    const std::uint16_t moved = static_cast<std::uint16_t>(sl.count - unplaced);
    if (moved == 0) return 0; // сумка полна — остаток в ящике
    if (container_lock(reg, box) == kNoCond)
        supply_item_at(reg, t->pos, sl.item, -static_cast<int>(moved));
    sl.count = unplaced;
    if (sl.count == 0) sl = ItemSlot{};
    return moved;
}

bool container_put_one(Registry& reg, Entity box, ItemSlot& from) {
    if (!reg.valid(box) || !item_valid(from.item) || from.count == 0)
        return false;
    Container* c = reg.try_get<Container>(box);
    const Transform* t = reg.try_get<const Transform>(box);
    if (c == nullptr || t == nullptr) return false;
    if (inventory_give(c->inv, from.item, 1, from.condition) != 0) return false;
    if (container_lock(reg, box) == kNoCond)
        supply_item_at(reg, t->pos, from.item, +1);
    if (--from.count == 0) from = ItemSlot{};
    return true;
}

} // namespace giga::game
