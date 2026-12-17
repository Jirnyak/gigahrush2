#include "game/loot.h"
#include "game/container.h"

#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/combat.h"
#include "game/equip.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/npc_ref.h"
#include "game/prop_system.h"
#include "game/room_supply.h"
#include "world/types.h"


namespace giga::game {

std::int32_t inventory_value(const Inventory& inv) {
    std::int32_t total = 0;
    for (const ItemSlot& s : inv.slots) {
        if (s.item == kInvalidItem || s.count == 0u || !item_valid(s.item))
            continue;
        total += item_def(s.item).value * static_cast<std::int32_t>(s.count);
    }
    return total;
}

ThingCensus thing_census(const Registry& reg, NpcPool& pool, LayerId layer) {
    ThingCensus c;
    for (auto [e, tr, pk] : reg.view<const Transform, const Pickup>().each()) {
        if (tr.layer != layer) continue;
        ++c.lying;
        c.lyingItems += pk.count;
    }
    for (auto [e, tr, ref] : reg.view<const Transform, const NpcRef>().each()) {
        if (tr.layer != layer || reg.any_of<Dead, Corpse>(e)) continue;
        if (!pool.valid(ref.id)) continue;
        ++c.bodies;
        const Equipped* eq = reg.try_get<const Equipped>(e);
        if (eq == nullptr) continue;
        const Inventory& inv = pool.inventory(ref.id);
        const std::uint32_t held =
            (equipped_hand(inv, *eq, false) != kInvalidItem ? 1u : 0u) +
            (equipped_hand(inv, *eq, true) != kInvalidItem ? 1u : 0u);
        c.hands += held;
        if (held > 0) ++c.armed;
        const BodyParts* bp = reg.try_get<const BodyParts>(e);
        const BodyPlan* plan = reg.try_get<const BodyPlan>(e);
        if (bp != nullptr && plan != nullptr && bp->count > form_def(plan->form).count)
            c.shown += bp->count - form_def(plan->form).count;
    }
    for (auto [e, tr, a, rb] : reg.view<const Transform, const Anchor, const RigidBody>().each())
        if (tr.layer == layer) ++c.carried;
    return c;
}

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

static LootOut mob_trophy(std::uint8_t mobKind, int floorNumber, std::uint32_t seed,
                   Inventory& into) {
    if (static_cast<std::size_t>(mobKind) >= kMobKindCount) return {};
    return loot_by_profile(kMobTable[mobKind].lootProfile, floorNumber, seed, into);
}

std::uint32_t loot_dead_mobs(Registry& reg, LayerId layer, int floorNumber,
                             std::uint32_t seed) {
    std::vector<Entity> dead;
    for (auto e : reg.view<const Dead, const MobRef, const Transform>()) {
        if (reg.get<const Transform>(e).layer != layer) continue;
        // Уже положено в это окно смерти — не перекатывать.
        if (reg.all_of<Container>(e)) continue;
        dead.push_back(e);
    }

    std::uint32_t staged = 0;
    for (Entity e : dead) {
        if (!reg.valid(e) || !reg.all_of<MobRef>(e)) continue;
        const MobRef& m = reg.get<const MobRef>(e);
        const std::uint32_t key =
            static_cast<std::uint32_t>(entt::to_integral(e));

        Container box{};
        (void)mob_trophy(m.kind, floorNumber, seed ^ key, box.inv);
        for (const ItemSlot& s : box.inv.slots)
            if (s.item != kInvalidItem && s.count > 0) {
                ++staged;
                publish_item_supply(reg, e, s.item, static_cast<int>(s.count));
            }
        reg.emplace_or_replace<Container>(e, box);
    }
    return staged;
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

CorpseLootResult loot_corpse_interact(Registry& reg, NpcPool& pool, EventBus& bus,
                                       NpcId to, LayerId layer,
                                       const vec3& fromPos, float maxReach,
                                       std::uint64_t tick) {
    CorpseLootResult res{};
    if (!(maxReach > 0.0f) || !std::isfinite(maxReach)) return res;
    Entity targetCorpse = entt::null;
    float minDistSq = maxReach * maxReach;

    for (auto e : reg.view<const Corpse, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const float distSq = wrap_dist2(fromPos, tr.pos, kWorldExtent);
        if (distSq < minDistSq) {
            minDistSq = distSq;
            targetCorpse = e;
        }
    }

    if (targetCorpse == entt::null) return res;
    res.foundCorpse = true;

    // Искателя проверить до отметки searched: без него труп остался бы «обысканным» с вещами
    if (!pool.valid(to)) return res;

    auto& corpse = reg.get<Corpse>(targetCorpse);
    corpse.searched = true;

    Inventory& inv = pool.inventory(to);
    Container* box = reg.try_get<Container>(targetCorpse);
    if (box) {
        for (int i = 0; i < kInvSlots; ++i) {
            ItemSlot& sl = box->inv.slots[i];
            if (!item_valid(sl.item) || sl.count == 0) continue;
            const std::uint16_t unplaced =
                inventory_give(inv, sl.item, sl.count, sl.charge);
            const std::uint16_t moved =
                static_cast<std::uint16_t>(sl.count - unplaced);
            if (moved == 0) continue;
            publish_item_supply(reg, targetCorpse, sl.item,
                                -static_cast<int>(moved));
            res.roublesGained +=
                item_def(sl.item).value * static_cast<std::int32_t>(moved);
            res.itemsTaken++;
            bus.publish(EventType::ItemTransferred, kInvalidNpc, to,
                        item_bits(sl.item), tick);
            sl.count = unplaced;
            if (sl.count == 0) sl = ItemSlot{};
        }
    }

    if (corpse.searched && (!box || box->inv.empty())) {
        if (Interactable* ia = reg.try_get<Interactable>(targetCorpse))
            ia->active = false;
    }

    return res;
}



} // namespace giga::game
