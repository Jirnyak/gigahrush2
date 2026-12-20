#include "game/loot.h"
#include "game/container.h"

#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

#include "core/lot.h"
#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/damage.h"
#include "game/equip.h"
#include "game/floor_column.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/loot_profile_table.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/npc_ref.h"
#include "game/prop_system.h"
#include "game/ranged_table.h"
#include "game/room_supply.h"
#include "game/tier.h"
#include "sim/cell_bins.h"
#include "world/world.h"
#include "world/types.h"


namespace giga::game {

namespace {

struct LootPending {
    std::uint32_t seed = 0;
};

struct LootQuery {
    std::int32_t budget = 0;
    std::uint8_t placeTier = 0;
    std::uint8_t holderTier = 0;
    std::uint8_t itemsMin = 0;
    std::uint8_t itemsMax = 0;
    std::uint8_t magsPerGun = 0;
    std::uint16_t catPct[static_cast<std::size_t>(ItemCategory::Count)] = {};
    std::uint16_t wearPct = 0;
    std::uint8_t cashPct = 0;
    ItemId cashItem = kInvalidItem;
    std::uint8_t bankPct = 0;
};

struct LootOut {
    std::int32_t spent = 0;
    std::int32_t bank = 0;
};

std::int64_t bundle_cost(const LootQuery& q, ItemId id) {
    if (!item_valid(id)) return 0;
    const std::int64_t v = item_def(id).value;
    const RangedDef* rd = ranged_for_item(id);
    if (rd == nullptr || ranged_is_thrown(id) || !item_valid(rd->ammo) ||
        q.magsPerGun == 0)
        return v;
    const std::int64_t av = item_def(rd->ammo).value;
    if (av <= 0) return v;
    return v + static_cast<std::int64_t>(rd->magazine) * q.magsPerGun * av;
}

std::uint64_t roll_weight(const LootQuery& q, ItemId id, std::int32_t left) {
    if (!item_valid(id)) return 0;
    const ItemDef& d = item_def(id);
    if (d.value < 0 || bundle_cost(q, id) > left) return 0;
    const std::size_t cat = d.category < static_cast<std::uint8_t>(ItemCategory::Count)
                                ? d.category
                                : 0u;
    std::uint64_t w = static_cast<std::uint64_t>(d.spawnWeight) * q.catPct[cat];
    if (d.equipRole != kNoEquipRole &&
        static_cast<ItemCategory>(d.category) != ItemCategory::Weapon)
        w = w * q.wearPct / 100u;
    return w * (tier_weight(d.tier, q.placeTier) + tier_weight(d.tier, q.holderTier));
}

LootOut loot_roll(const LootQuery& q, std::uint32_t seed, Inventory& into) {
    LootOut out;
    if (q.budget < 0) return out;
    std::int32_t left = q.budget;
    const std::uint8_t cashPct = q.cashPct > 100u ? 100u : q.cashPct;
    const std::uint8_t bankPct = q.bankPct > 100u ? 100u : q.bankPct;
    if (left > 0 && cashPct != 0 && item_valid(q.cashItem) &&
        item_def(q.cashItem).value > 0) {
        const std::int32_t unit = item_def(q.cashItem).value;
        std::int64_t want =
            static_cast<std::int64_t>(left) * cashPct / 100 / unit;
        while (want > 0) {
            const std::uint16_t chunk =
                static_cast<std::uint16_t>(want > 0xFFFF ? 0xFFFF : want);
            const std::uint16_t got = static_cast<std::uint16_t>(
                chunk - inventory_give(into, q.cashItem, chunk));
            if (got == 0) break;
            const std::int64_t add = static_cast<std::int64_t>(unit) * got;
            left -= static_cast<std::int32_t>(add);
            out.spent += static_cast<std::int32_t>(add);
            want -= got;
        }
    }
    const std::uint32_t pr = hash_u32(seed ^ 0xB0CCA700u);
    const std::uint32_t lo = q.itemsMin <= q.itemsMax ? q.itemsMin : q.itemsMax;
    const std::uint32_t n =
        q.itemsMax == 0
            ? 0u
            : lo + pr % (static_cast<std::uint32_t>(q.itemsMax) - lo + 1u);
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::uint32_t h = hash_u32(pr ^ ((k + 1u) * 0x9E3779B9u));
        std::uint64_t total = 0;
        for (const ItemId id : item_rows()) total += roll_weight(q, id, left);
        if (total == 0) break;  // в остаток не влезает ничего
        const std::uint64_t pick =
            ((static_cast<std::uint64_t>(h) << 32) | hash_u32(h ^ 0x5EEDu)) % total;
        std::uint64_t acc = 0;
        ItemId it = kInvalidItem;
        for (const ItemId id : item_rows()) {
            acc += roll_weight(q, id, left);
            if (pick < acc) {
                it = id;
                break;
            }
        }
        if (it == kInvalidItem) break;
        const ItemDef& d = item_def(it);
        const RangedDef* rd = ranged_for_item(it);
        const bool gunWithAmmo = rd != nullptr && !ranged_is_thrown(it) &&
                                 item_valid(rd->ammo) && q.magsPerGun > 0;
        std::uint16_t cnt = 1;
        if (d.stackMax > 1 && !gunWithAmmo) {
            cnt = static_cast<std::uint16_t>(1u + ((h >> 8) % 3u));
            if (d.value > 0) {
                const std::int32_t fit = left / d.value;
                if (fit < cnt) cnt = static_cast<std::uint16_t>(fit < 1 ? 1 : fit);
            }
        }
        const std::uint16_t got =
            static_cast<std::uint16_t>(cnt - inventory_give(into, it, cnt));
        if (got == 0) break;  // сумка полна
        const std::int64_t cost = static_cast<std::int64_t>(d.value) * got;
        left -= static_cast<std::int32_t>(cost);
        out.spent += static_cast<std::int32_t>(cost);

        if (gunWithAmmo) {
            std::uint32_t want = static_cast<std::uint32_t>(rd->magazine) * q.magsPerGun;
            const std::int32_t av = item_def(rd->ammo).value;
            if (av > 0) {
                const std::int32_t fit = left / av;
                if (static_cast<std::int32_t>(want) > fit)
                    want = fit > 0 ? static_cast<std::uint32_t>(fit) : 0u;
            }
            if (want > 0xFFFFu) want = 0xFFFFu;
            if (want > 0) {
                const std::uint16_t ag = static_cast<std::uint16_t>(
                    want - inventory_give(into, rd->ammo,
                                          static_cast<std::uint16_t>(want)));
                const std::int64_t ammoCost =
                    av > 0 ? static_cast<std::int64_t>(av) * ag : 0;
                left -= static_cast<std::int32_t>(ammoCost);
                out.spent += static_cast<std::int32_t>(ammoCost);
            }
        }
    }
    if (bankPct != 0 && left > 0)
        out.bank = static_cast<std::int32_t>(static_cast<std::int64_t>(left) *
                                             bankPct / 100);
    return out;
}

const LootProfile* loot_profile_pick(const LootProfile* table, std::size_t n,
                                     std::uint16_t faction, const char* module,
                                     std::uint32_t r) {
    if (table == nullptr) return nullptr;
    return row_lot(
        table, n, r,
        [&](const LootProfile& d) {
            if (static_cast<std::uint16_t>(d.faction) != faction) return false;
            if (d.module == nullptr || d.module[0] == '\0') return true;
            return module != nullptr && std::strcmp(d.module, module) == 0;
        },
        [](const LootProfile&) { return 1u; });
}

std::int32_t record_wealth(std::int32_t mean, std::uint32_t r) {
    if (mean <= 0) return 0;
    const std::uint64_t span = 2u * static_cast<std::uint64_t>(mean) + 1u;
    const std::uint64_t v = hash_u32(r ^ 0x5EA1D00Du) % span;
    const std::uint64_t cap =
        static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max());
    return static_cast<std::int32_t>(v > cap ? cap : v);
}

LootQuery loot_query_of(const LootProfile& def, std::int32_t budget,
                        std::uint8_t placeTier, std::uint8_t holderTier) {
    LootQuery q;
    q.budget = budget;
    q.placeTier = placeTier;
    q.holderTier = holderTier;
    q.itemsMin = def.itemsMin;
    q.itemsMax = def.itemsMax;
    q.magsPerGun = def.magsPerGun;
    for (std::size_t c = 0; c < static_cast<std::size_t>(ItemCategory::Count); ++c)
        q.catPct[c] = def.catPct[c];
    q.wearPct = def.wearPct;
    q.cashPct = def.cashPct;
    q.cashItem = def.cashItem;
    q.bankPct = def.bankPct;
    return q;
}

} // namespace

Entity spawn_pickup(Registry& reg, LayerId layer, const vec3& pos, ItemId id,
                    std::uint16_t count, std::uint16_t charge, const quat& q,
                    const vec3& vel) {
    if (count == 0u) return entt::null;
    if (!item_valid(id)) {
        std::fprintf(stderr,
                     "[loot] spawn_pickup: предмет %" PRIu32
                     " вне таблицы (1..%" PRIu32
                     ") — пикап не создан; источник — запись снимка этажа\n",
                     static_cast<std::uint32_t>(item_bits(id)),
                     static_cast<std::uint32_t>(kItemCount));
        return entt::null;
    }
    // Масса всей стопки, как в inventory_mass_g: на полу и в кармане вес обязан совпадать
    const float massKg = static_cast<float>(item_def(id).massG) * 0.001f *
                         static_cast<float>(count);
    const Entity e =
        spawn_prop_body(reg, layer, pos, vel, q, item_def(id).prop, massKg);
    if (e == entt::null) return entt::null;
    reg.emplace<Pickup>(e, Pickup{id, count, charge});
    publish_item_supply(reg, e, id, static_cast<int>(count));
    reg.emplace_or_replace<Mass>(e, Mass{massKg});
    reg.emplace<Interactable>(
        e, Interactable{Interactable::Kind::Loot, true});
    return e;
}

std::uint32_t drop_dead_hands(Registry& reg, NpcPool& pool, const LevelStack& stack,
                              LayerId layer) {
    if (!stack.valid(layer)) return 0;
    const GravityFrame gf = steer_frame_of(&stack.layer(layer).gravity());
    struct Fallen {
        vec3 pos;
        quat q;
        vec3 vel;
        ItemSlot thing;
    };
    static thread_local std::vector<Fallen> fallen;
    fallen.clear();
    static thread_local std::vector<Entity> freed;
    freed.clear();
    for (auto [e, a, rb] : reg.view<const Anchor, const RigidBody>().each())
        if (reg.valid(a.to) && reg.all_of<Dead>(a.to)) freed.push_back(e);
    for (Entity e : freed) anchor_release(reg, e);
    auto view = reg.view<const Dead, const Transform, const NpcRef, Equipped>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const NpcRef& ref = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, ref) || !pool.alive(ref.id)) continue;
        Inventory& inv = pool.inventory(ref.id);
        Equipped& eq = view.get<Equipped>(e);
        const Velocity* vel = reg.try_get<const Velocity>(e);
        for (std::size_t r = 0; r < kPersonSlots; ++r) {
            const EquipSlot slot = slot_of_row(r);
            const FormRole role = slot_role(slot);
            if (role != FormRole::Grasp && role != FormRole::Rigid &&
                role != FormRole::Sense)
                continue;
            const int idx = equipped_index(inv, eq, slot);
            if (idx < 0) continue;
            const ItemSlot thing = inv.slots[idx];
            Fallen f{tr.pos, quat{}, vel != nullptr ? vel->v : vec3{}, thing};
            const PropId prop = item_def(thing.item).prop;
            Frame at;
            if (prop_valid(prop) && body_slot_frame(reg, e, gf, slot, at)) {
                f.pos = wrap_pos(at.pos + quat_rotate(at.q, prop_grip_centre(prop_def(prop))),
                                 kWorldExtent);
                f.q = at.q;
            }
            inv.slots[idx] = ItemSlot{};
            eq.at[r] = kEquipNone;
            fallen.push_back(f);
        }
    }
    for (const Fallen& f : fallen)
        spawn_pickup(reg, layer, f.pos, f.thing.item, f.thing.count, f.thing.charge, f.q,
                     f.vel);
    return static_cast<std::uint32_t>(fallen.size());
}

// проб клетки под ключ: куб вокруг ящика наполовину твёрд, восемь проб находят воздух 255 раз из 256
constexpr std::uint32_t kKeyTries = 8;

bool loot_lock(Registry& reg, ItemInstances& inst, const World& world, LayerId layer,
               int floor, InteractId lock, std::uint32_t anomaly, Place near,
               std::uint32_t reach, std::uint32_t seed) {
    if (!interact_valid(lock) || interact_def(lock).needItem == 0) return false;
    const auto metres = [](int c, int a) {
        return (static_cast<float>(c) + (static_cast<float>(a) + 0.5f) / kSubDim) * kCellSize;
    };
    const int nc = static_cast<int>(place_cell(near));
    const int na = place_atom(near);
    const vec3 from{metres(nc % kMacroDim, na % kSubDim),
                    metres(nc / kMacroDim % kMacroDim, na / kSubDim % kSubDim),
                    metres(nc / kMacroDim / kMacroDim, na / kSubDim / kSubDim)};
    Entity box = entt::null;
    float best = 0.0f;
    for (auto [e, c, t] :
         reg.view<const Container, const Transform>(entt::exclude<Corpse, NeedItem>).each()) {
        if (t.layer != layer) continue;
        const float d2 = wrap_dist2(from, t.pos, kWorldExtent);
        if (box == entt::null || d2 < best) {
            box = e;
            best = d2;
        }
    }
    if (box == entt::null) return false;
    const ItemId item =
        item_born(inst, item_of_row(interact_def(lock).needItem),
                  row_ref(RowTable::Anomalies, anomaly, static_cast<std::int16_t>(floor)));
    if (item == kInvalidItem) return false;
    const vec3 home = reg.get<const Transform>(box).pos;
    vec3 at = home;
    const int span = 2 * static_cast<int>(reach) + 1;
    for (std::uint32_t k = 0; k < kKeyTries; ++k) {
        const std::uint32_t h = hash2(seed ^ 0x6B657973u, k);
        const int x = wrap_macro(cell_coord(home.x) - static_cast<int>(reach) +
                                 static_cast<int>(h % static_cast<std::uint32_t>(span)));
        const int y = wrap_macro(cell_coord(home.y) - static_cast<int>(reach) +
                                 static_cast<int>((h >> 10) % static_cast<std::uint32_t>(span)));
        const int z = wrap_macro(cell_coord(home.z) - static_cast<int>(reach) +
                                 static_cast<int>((h >> 20) % static_cast<std::uint32_t>(span)));
        if (!world.grid().mask(x, y, z).empty()) continue;
        at = vec3{metres(x, kSubDim / 2), metres(y, kSubDim / 2), metres(z, kSubDim / 2)};
        break;
    }
    if (container_lock(reg, box) == kNoCond)
        for (const ItemSlot& s : reg.get<const Container>(box).inv.slots)
            if (item_valid(s.item) && s.count > 0)
                publish_item_supply(reg, box, s.item, -static_cast<std::int32_t>(s.count));
    attach_prop_interact(reg, box, lock);
    reg.emplace_or_replace<NeedItem>(box, NeedItem{item});
    spawn_pickup(reg, layer, at, item, 1);
    std::fprintf(stderr,
                 "[замок] этаж %d: ящик заперт в клетке %d %d %d, ключ № %u в клетке %d %d %d, "
                 "%.1f м от ящика\n",
                 floor, wrap_macro(cell_coord(home.x)), wrap_macro(cell_coord(home.y)),
                 wrap_macro(cell_coord(home.z)), static_cast<unsigned>(item_inst(item)),
                 wrap_macro(cell_coord(at.x)), wrap_macro(cell_coord(at.y)),
                 wrap_macro(cell_coord(at.z)),
                 static_cast<double>(std::sqrt(wrap_dist2(at, home, kWorldExtent))));
    return true;
}

void loot_request(Registry& reg, Entity holder, std::uint32_t seed) {
    reg.emplace_or_replace<LootPending>(holder, LootPending{seed});
}

std::uint32_t loot_direct(Registry& reg, NpcPool& pool, LayerId layer,
                          const FloorRow& row) {
    static thread_local std::vector<Entity> pending;
    pending.clear();
    for (const Entity e : reg.view<const Dead, const Bag>()) pending.push_back(e);
    for (const Entity e : pending) {
        Container box{};
        box.inv = reg.get<const Bag>(e).inv;
        reg.remove<Bag>(e);
        reg.emplace_or_replace<Container>(e, box);
        for (const ItemSlot& s : box.inv.slots)
            if (item_valid(s.item) && s.count > 0)
                publish_item_supply(reg, e, s.item, static_cast<std::int32_t>(s.count));
    }
    pending.clear();
    for (auto [e, p, t] : reg.view<const LootPending, const Transform>().each())
        if (t.layer == layer) pending.push_back(e);
    if (pending.empty()) return 0;

    const char* module = kFloorKindNames[static_cast<std::size_t>(row.kind)];
    const auto of_row = [](std::uint8_t r) {
        return r < kLootProfileCount ? &kLootProfiles[r] : nullptr;
    };
    const auto of_record = [&](NpcId id) {
        return loot_profile_pick(kLootProfiles, kLootProfileCount, pool.faction(id),
                                 module, hash2(row.seed, id));
    };
    const auto of_mob = [&](const MobRef& m) {
        return m.kind < kMobKindCount ? of_row(kMobTable[m.kind].lootProfile) : nullptr;
    };

    std::uint64_t shares = 0;
    std::uint32_t holders = 0;
    const auto count = [&](const LootProfile* p) {
        if (p == nullptr) return;
        shares += p->share;
        ++holders;
    };
    for (auto [e, c, t] :
         reg.view<const Container, const Transform>(entt::exclude<Corpse>).each())
        if (t.layer == layer)
            count(of_row(container_def(static_cast<ContainerKind>(c.kind)).profile));
    for (auto [e, m, t] :
         reg.view<const MobRef, const Transform>(entt::exclude<Dead>).each())
        if (t.layer == layer) count(of_mob(m));
    for (auto [e, n, t] :
         reg.view<const NpcRef, const Transform>(entt::exclude<Dead>).each())
        if (t.layer == layer && npc_ref_current(pool, n)) count(of_record(n.id));

    std::uint32_t filled = 0;
    std::int64_t spent = 0;
    for (const Entity e : pending) {
        const std::uint32_t seed = hash2(row.seed, reg.get<const LootPending>(e).seed);
        reg.remove<LootPending>(e);
        const LootProfile* profile = nullptr;
        std::uint8_t holderTier = row.tier;
        Inventory* into = nullptr;
        NpcId record = kInvalidNpc;
        Container* box = reg.all_of<Corpse>(e) ? nullptr : reg.try_get<Container>(e);
        if (box != nullptr) {
            const ContainerDef& def = container_def(static_cast<ContainerKind>(box->kind));
            profile = of_row(def.profile);
            holderTier = def.tier;
            into = &box->inv;
        } else if (const MobRef* m = reg.try_get<const MobRef>(e);
                   m != nullptr && !reg.all_of<Dead>(e) && !reg.all_of<Bag>(e)) {
            profile = of_mob(*m);
            if (m->kind < kMobKindCount) holderTier = kMobTable[m->kind].tier;
            into = &reg.emplace_or_replace<Bag>(e).inv;
        } else if (const NpcRef* n = reg.try_get<const NpcRef>(e);
                   n != nullptr && npc_ref_current(pool, *n) && pool.alive(n->id) &&
                   !pool.bag_filled(n->id)) {
            record = n->id;
            pool.set_bag_filled(record);
            holderTier = pool.level(record);
            profile = of_record(record);
            into = &pool.inventory(record);
        }
        if (profile == nullptr || into == nullptr || shares == 0) continue;
        const std::uint64_t mean = static_cast<std::uint64_t>(row.value) * profile->share / shares;
        const std::uint64_t cap =
            static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max());
        const LootQuery q = loot_query_of(
            *profile,
            record_wealth(static_cast<std::int32_t>(mean > cap ? cap : mean), seed),
            row.tier, holderTier);
        const LootOut out = loot_roll(q, seed, *into);
        if (record != kInvalidNpc) {
            const std::int64_t sum = static_cast<std::int64_t>(pool.account(record)) + out.bank;
            pool.account(record) = static_cast<std::int32_t>(
                sum > static_cast<std::int64_t>(cap) ? static_cast<std::int64_t>(cap) : sum);
        } else if (box != nullptr && container_lock(reg, e) == kNoCond) {
            for (const ItemSlot& s : box->inv.slots)
                if (item_valid(s.item) && s.count > 0)
                    publish_item_supply(reg, e, s.item, static_cast<std::int32_t>(s.count));
        }
        ++filled;
        spent += out.spent;
    }
    std::fprintf(stderr,
                 "[лут] стоимость этажа %u, тир %u: инвентарей %u, сумма долей %llu, "
                 "наполнено %u, выдано на %lld\n",
                 row.value, static_cast<unsigned>(row.tier), holders,
                 static_cast<unsigned long long>(shares), filled,
                 static_cast<long long>(spent));
    return filled;
}


PickupTakeResult pickup_take(Registry& reg, NpcPool& pool, EventBus& bus,
                             Entity pickup, NpcId to, std::uint64_t tick) {
    PickupTakeResult r{};
    if (!pool.valid(to)) return r;
    if (!reg.valid(pickup) || !reg.all_of<Pickup>(pickup) ||
        !reg.all_of<Transform>(pickup))
        return r;

    const Pickup p = reg.get<Pickup>(pickup);
    if (!item_valid(p.item) || p.count == 0u) {
        reg.destroy(pickup);
        r.destroyed = true;
        return r;
    }

    Inventory& inv = pool.inventory(to);
    const std::uint16_t unplaced = inventory_give(inv, p.item, p.count, p.charge);
    const std::uint16_t placed = static_cast<std::uint16_t>(p.count - unplaced);
    if (placed == 0) return r;

    publish_item_supply(reg, pickup, p.item, -static_cast<int>(placed));
    r.placed = placed;
    r.gained = item_def(p.item).value * static_cast<std::int32_t>(placed);

    bus.publish(EventType::ItemTransferred, kInvalidNpc, to, item_bits(p.item), tick);
    if (unplaced == 0) {
        reg.destroy(pickup);
        r.destroyed = true;
    } else {
        reg.get<Pickup>(pickup).count = unplaced;
    }
    return r;
}

} // namespace giga::game
