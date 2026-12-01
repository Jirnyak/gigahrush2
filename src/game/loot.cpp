#include "core/rng.h"
#include "game/loot.h"
#include "game/container.h"

#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/combat.h"   // Dead, MobRef window
#include "game/embody.h"
#include "game/equip.h"   // equipped_hand — рука переписи вещей
#include "game/loot_table.h"  // roll_kind_drop — the per-kind identity half of a roll
#include "game/mob_spawn.h"  // MobRef
#include "game/room_supply.h" // живые хуки: упало += / подобрано −= (S12.5)
#include "game/mob_table.h"
#include "game/prop_system.h" // Interactable::Kind::Loot — §18 interaction tag
#include "game/ranged_table.h"
#include "world/types.h"


namespace giga::game {

namespace {


// A dropped item is a small box on the ground. Bright warm gold: it must be
// findable in a lamp cone, and it must not collide with either the faction
// palette (green-teal/blue/violet/cyan/amber) or the monster one (the red axis).
// Gold sits between amber and white, brighter than any body.
constexpr vec3 kPickupColor{1.00f, 0.86f, 0.42f};
constexpr vec3 kPickupHalf{0.16f, 0.16f, 0.16f};

// Drops per tier. Trash mobs mostly leave nothing; a boss is worth the fight.
std::uint32_t rolls_for_tier(std::uint8_t tier) {
    switch (static_cast<MobTier>(tier)) {
        case MobTier::Trash:  return 1;   // ...and usually fails the odds below
        case MobTier::Light:  return 1;
        case MobTier::Medium: return 2;
        case MobTier::Heavy:  return 2;
        case MobTier::Elite:  return 3;
        case MobTier::Boss:   return 5;
        default:              return 1;
    }
}

// Percent chance each roll produces anything. Keeps a corridor of dead Sborka from
// carpeting the floor in gold while a real kill still feels paid.
std::uint32_t drop_chance_for_tier(std::uint8_t tier) {
    switch (static_cast<MobTier>(tier)) {
        case MobTier::Trash:  return 12;
        case MobTier::Light:  return 25;
        case MobTier::Medium: return 45;
        case MobTier::Heavy:  return 65;
        case MobTier::Elite:  return 85;
        case MobTier::Boss:   return 100;
        default:              return 20;
    }
}

// Ammo count bundled with a firearm — same rule as drop_weapon_ammo, pure data.
// Returns 0 if weapon is not ranged.
std::uint16_t weapon_ammo_count(ItemId weapon, std::uint32_t seed) {
    const RangedDef* def = ranged_for_item(weapon);
    if (!def) return 0;
    const std::uint32_t h = hash_u32(seed ^ 0xA11A3300u);
    std::uint16_t count;
    if (def->pellets > 1)
        count = static_cast<std::uint16_t>(4u + (h % 8u));
    else {
        const std::uint16_t base = def->magazine > 10 ? def->magazine : 10;
        count = static_cast<std::uint16_t>(base + (h % 20u));
    }
    const std::uint16_t cap = item_def(def->ammo).stackMax;
    if (cap && count > cap) count = cap;
    return count;
}

// Append one ItemSlot into a fixed POD buffer. Returns false if full.
bool push_slot(ItemSlot* out, std::uint8_t cap, std::uint8_t& n,
               ItemId id, std::uint16_t count) {
    if (!out || n >= cap || id == kInvalidItem || count == 0) return false;
    // The cell's count is u16 by law ([inventory.h]); the wire matches, so a
    // full ruble stack rides one slot with nothing to clamp against but itself.
    out[n++] = ItemSlot{id, count};
    return true;
}

} // namespace

std::uint32_t roll_mob_loot_slots(std::uint8_t mobKind, std::uint8_t mobTier,
                                  int floorNumber, std::uint32_t seed,
                                  ItemSlot* outSlots, std::uint8_t outCap) {
    if (!outSlots || outCap == 0) return 0;

    const std::uint32_t rolls = rolls_for_tier(mobTier);
    const std::uint32_t chance = drop_chance_for_tier(mobTier);

    std::vector<ItemId> pool;
    std::vector<std::uint32_t> cum;
    std::uint32_t total = 0;
    bool poolBuilt = false;

    std::uint8_t filled = 0;
    for (std::uint32_t r = 0; r < rolls; ++r) {
        if (filled >= outCap) break;
        std::uint32_t h = hash_u32(seed ^ (r * 0x9e3779b9u));
        if ((h % 100u) >= chance) continue;

        KindDrop kd = roll_kind_drop(mobKind, floorNumber, hash_u32(h ^ 0x10071ee7u));
        if (kd.item == kInvalidItem) {
            if (!poolBuilt) {
                poolBuilt = true;
                pool.reserve(64);
                cum.reserve(64);
                for (std::size_t i = 0; i < kItemCount; ++i) {
                    const ItemId cid = static_cast<ItemId>(i + 1);
                    const std::uint32_t w = item_weight_on_floor(cid, floorNumber);
                    if (w == 0) continue;
                    total += w;
                    pool.push_back(cid);
                    cum.push_back(total);
                }
            }
            if (total == 0) continue;
            const std::uint32_t pick = hash_u32(h) % total;
            std::size_t k = 0;
            while (k + 1 < pool.size() && pick >= cum[k]) ++k;
            kd.item = pool[k];
            kd.count = 1;
        }
        const ItemId id = kd.item;
        const std::uint16_t cap = item_def(id).stackMax;
        if (kd.count < 1) kd.count = 1;
        if (cap && kd.count > cap) kd.count = cap;

        if (!push_slot(outSlots, outCap, filled, id,
                       static_cast<std::uint16_t>(kd.count)))
            break;

        // Firearm → append ammo ItemSlot (mirror drop_weapon_ammo), no floor entity.
        const std::uint32_t j = hash_u32(h ^ 0x51ed270bu);
        if (const RangedDef* rdef = ranged_for_item(id)) {
            const std::uint16_t ac =
                weapon_ammo_count(id, seed ^ (j * 0x2545F491u));
            if (ac > 0)
                push_slot(outSlots, outCap, filled, rdef->ammo, ac);
        }
    }
    return filled;
}


std::int32_t inventory_value(const Inventory& inv) {
    std::int32_t total = 0;
    for (const ItemSlot& s : inv.slots) {
        if (s.item == kInvalidItem || !item_valid(s.item)) continue;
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
    }
    for (auto [e, tr, cb] : reg.view<const Transform, const CarriedBy>().each())
        if (tr.layer == layer) ++c.carried;
    return c;
}

Entity spawn_pickup(Registry& reg, LayerId layer, const vec3& pos, ItemId id,
                    std::uint16_t count, std::uint8_t condition) {
    // ID ПРИХОДИТ ИЗ ФАЙЛА. Этот глагол — единственный писатель пикапа, и один
    // из трёх его вызовов restore снимка этажа (save.cpp:1078), то есть `id`
    // здесь может быть любым числом с диска. Ниже `item_def(id)` разыменует
    // `kItemTable[id - 1]` ([item_table.h:165]) — при `id == 0` это индекс
    // МИНУС ОДИН, при `id > kItemCount` — за концом таблицы. Проверка есть у
    // соседей по файлу (`inventory_value`, `inventory_mass_g` гоняют
    // `item_valid` перед каждым `item_def`), сюда её не донесли.
    // Отказ громкий и ровно той формы, которую вызывающий уже ждёт: restore
    // считает удачи по `!= entt::null` и печатает разницу. Молчаливое
    // обрезание запрещено (S11), поэтому строка в stderr обязательна.
    if (!item_valid(id)) {
        std::fprintf(stderr,
                     "[loot] spawn_pickup: предмет %u вне таблицы (1..%u) — "
                     "пикап не создан; источник — запись снимка этажа\n",
                     static_cast<unsigned>(id),
                     static_cast<unsigned>(kItemCount));
        return entt::null;
    }
    Entity e = reg.create();
    Transform tr;
    tr.pos = pos;
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{kPickupHalf});
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
    reg.emplace<Renderable>(e, Renderable{kPickupColor});
    reg.emplace<Pickup>(e, Pickup{id, count, condition});
    // Упавшее СТАНОВИТСЯ местом (живой хук supply, S12.5): место бойни
    // само делается запасом и стягивает мародёров.
    supply_item_at(reg, tr.pos, id, static_cast<int>(count));
    // MASS: the bundle weighs its rounds, not one round — the same stack
    // multiply `inventory_mass_g` does; a pile on the floor and the same pile
    // in a pocket must not disagree about what they weigh.
    reg.emplace<Mass>(e, Mass{static_cast<float>(item_def(id).massG) * 0.001f *
                              static_cast<float>(count)});
    // НАВЕС ИНТЕРАКТОРА (владелец 2026-11-07): лут — тело с интерактором,
    // ДАЮЩИМ предмет: «[E] PICK UP» исполняется pickup_take по прицелу.
    // Досягаемость — из РОСТА смотрящего (body_reach), не из таблицы цели.
    // Авто-пылесос умер.
    reg.emplace<Interactable>(
        e, Interactable{Interactable::Kind::Loot, true});
    return e;
}

std::uint32_t drop_mob_loot(Registry& reg, LayerId layer, const vec3& pos,
                            std::uint8_t mobKind, std::uint8_t mobTier,
                            int floorNumber, std::uint32_t seed) {
    const std::uint32_t rolls = rolls_for_tier(mobTier);
    const std::uint32_t chance = drop_chance_for_tier(mobTier);

    // The floor's droppable set, the FALLBACK half of each roll. Room mask 0 =
    // "anywhere", because a monster carries what it carries regardless of which room it
    // died in. Cumulative weights, so the pick is one scan.
    //
    // **Built lazily, on the first roll the authored table does not answer.** Scanning
    // 446 rows through `item_weight_on_floor` (a divide + an `exp` past the band cap) is
    // the most expensive thing in this function, and a Trash corpse fails its single 12%
    // roll seven times out of eight — so on the common path it is now not built at all.
    std::vector<ItemId> pool;
    std::vector<std::uint32_t> cum;
    std::uint32_t total = 0;
    bool poolBuilt = false;

    std::uint32_t made = 0;
    for (std::uint32_t r = 0; r < rolls; ++r) {
        std::uint32_t h = hash_u32(seed ^ (r * 0x9e3779b9u));
        if ((h % 100u) >= chance) continue;

        // ---- WHAT falls. The tier envelope above already decided HOW MUCH. -------
        // The mob's own authored row gets first refusal ([loot_table.h]): 136 reference
        // rows across all 69 kinds, so a dead Rebar leaves rebar and a dead Robot leaves
        // a circuit board instead of both drawing the same anonymous catalog sample.
        // A hit SUBSTITUTES for the catalog pick rather than adding to it, which is why
        // the per-kill item count — and therefore the whole economy — is unchanged.
        // A miss (and every kind at every depth can miss) falls through to the catalog,
        // exactly as every kind did before the table existed.
        KindDrop kd = roll_kind_drop(mobKind, floorNumber, hash_u32(h ^ 0x10071ee7u));
        if (kd.item == kInvalidItem) {
            if (!poolBuilt) {
                poolBuilt = true;
                pool.reserve(64);
                cum.reserve(64);
                for (std::size_t i = 0; i < kItemCount; ++i) {
                    const ItemId cid = static_cast<ItemId>(i + 1);
                    const std::uint32_t w = item_weight_on_floor(cid, floorNumber);
                    if (w == 0) continue;
                    total += w;
                    pool.push_back(cid);
                    cum.push_back(total);
                }
            }
            if (total == 0) continue;   // nothing legal on this floor; the roll is void
            const std::uint32_t pick = hash_u32(h) % total;
            std::size_t k = 0;
            while (k + 1 < pool.size() && pick >= cum[k]) ++k;
            kd.item = pool[k];
            kd.count = 1;
        }
        const ItemId id = kd.item;

        // Scatter slightly so multiple drops from one corpse are separately
        // visible rather than one box hiding the others.
        const std::uint32_t j = hash_u32(h ^ 0x51ed270bu);
        const float ox = (static_cast<float>(j & 0xFFu) / 255.0f - 0.5f) * 1.2f;
        const float oy = (static_cast<float>((j >> 8) & 0xFFu) / 255.0f - 0.5f) * 1.2f;

        // Never over the item's own stack cap: a single pickup carrying more than an
        // inventory slot may legally hold is silently truncated by the pickup path. The
        // authored counts are 1..2 and every count-bearing row stacks well past that, so
        // this is the rule stated rather than a bug fixed.
        const std::uint16_t cap = item_def(id).stackMax;
        if (kd.count < 1) kd.count = 1;
        if (cap && kd.count > cap) kd.count = cap;
        spawn_pickup(reg, layer, vec3{pos.x + ox, pos.y + oy, pos.z}, id,
                     kd.count);
        ++made;

        // A gun without bullets is a paperweight. Bundle its ammo at the moment it
        // drops, because the CATALOG roller cannot produce ammo any other way — all 17
        // AMMO rows have spawn weight 0. [loot.h drop_weapon_ammo]
        //
        // Runs on the authored item too, unconditionally, and that is deliberate rather
        // than sloppy: it is a no-op for every row the table can produce. Measured — the
        // five WEAPON-category authored items are rebar, pipe and the three psi clots, and
        // none of the five appears in `kRangedTable`, so `ranged_for_item` answers nullptr
        // for all of them. One call site covers both halves of the roll; a guard would
        // only encode which half we are in.
        made += drop_weapon_ammo(reg, layer,
                                 vec3{pos.x + ox, pos.y + oy, pos.z}, id,
                                 seed ^ (j * 0x2545F491u));
    }
    return made;
}

std::uint32_t drop_weapon_ammo(Registry& reg, LayerId layer, const vec3& pos,
                               ItemId weapon, std::uint32_t seed) {
    const RangedDef* def = ranged_for_item(weapon);
    if (!def) return 0;
    const std::uint32_t h = hash_u32(seed ^ 0xA11A3300u);

    // Shotguns get shells by the handful; everything else gets at least a magazine
    // plus change, so the magazine size — not the item's rarity — decides the bundle.
    std::uint16_t count;
    if (def->pellets > 1)
        count = static_cast<std::uint16_t>(4u + (h % 8u));            // 4..11
    else {
        const std::uint16_t base = def->magazine > 10 ? def->magazine : 10;
        count = static_cast<std::uint16_t>(base + (h % 20u));         // base..base+19
    }
    // Never exceed the item's own stack cap, or a single pickup would carry more than
    // an inventory slot can legally hold and the pickup path would silently drop the rest.
    const std::uint16_t cap = item_def(def->ammo).stackMax;
    if (cap && count > cap) count = cap;

    // Beside the gun, not inside it: two pickups at the same point are one pickup you
    // can see.
    spawn_pickup(reg, layer, vec3{pos.x + 0.45f, pos.y - 0.35f, pos.z},
                 def->ammo, count);
    return 1;
}


std::uint32_t loot_dead_mobs(Registry& reg, LayerId layer, int floorNumber,
                             std::uint32_t seed) {
    // CORP1 + C (2026-08-21): stage loot straight into the CANONICAL holder —
    // a Container component on the Dead entity (finalize keeps sole right to
    // birth Corpse identity/physics). CorpseLootPending — четвёртая копия
    // носителя, жившая один тик, — умерла. No floor Pickup spawn — that was
    // the double-drop defect (empty corpse + gold boxes on the floor).
    //
    // Snapshot entity ids first: emplace_or_replace can reallocate component
    // storage and invalidate a live view iterator.
    std::vector<Entity> dead;
    for (auto e : reg.view<const Dead, const MobRef, const Transform>()) {
        if (reg.get<const Transform>(e).layer != layer) continue;
        // Already staged this death window — do not re-roll.
        if (reg.all_of<Container>(e)) continue;
        dead.push_back(e);
    }

    std::uint32_t staged = 0;
    for (Entity e : dead) {
        if (!reg.valid(e) || !reg.all_of<MobRef>(e)) continue;
        const MobRef& m = reg.get<const MobRef>(e);
        const std::uint8_t tier = kMobTable[m.kind].tier;
        const std::uint32_t key =
            static_cast<std::uint32_t>(entt::to_integral(e));

        Container box{};
        staged += static_cast<std::uint32_t>(roll_mob_loot_slots(
            m.kind, tier, floorNumber, seed ^ key, box.inv.slots,
            static_cast<std::uint8_t>(kMaxCorpseSlots)));
        reg.emplace_or_replace<Container>(e, box);
        // Лут, лёгший в труп, СТАНОВИТСЯ местом (S12.5) — тем же хуком, что
        // `spawn_pickup` выше; без него запас комнаты не видел мобьей добычи,
        // а одна дверь утоления, съев её, вычитала из чужого (ревью 2026-11-14).
        const vec3 at = reg.get<const Transform>(e).pos;
        for (const ItemSlot& s : box.inv.slots)
            if (s.item != kInvalidItem && s.count > 0)
                supply_item_at(reg, at, s.item, static_cast<int>(s.count));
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
    const vec3 at = reg.get<Transform>(pickup).pos;
    if (!item_valid(p.item)) {
        // Мусорная запись — убрать молча (прежний пылесос делал то же).
        reg.destroy(pickup);
        r.destroyed = true;
        return r;
    }

    // THE transfer primitive does the stacking ([item_table.h]
    // inventory_give): same-condition top-up, explicit condition on fresh
    // slots, clamp-before-store. The remainder STAYS ON THE FLOOR as a
    // smaller Pickup — the old auto path once both destroyed the overflow
    // of a clamped merge and paid `gained` for it, a silent discard that
    // briefly made 64 slots a soft constraint.
    Inventory& inv = pool.inventory(to);
    const std::uint16_t unplaced = inventory_give(inv, p.item, p.count, p.condition);
    const std::uint16_t placed = static_cast<std::uint16_t>(p.count - unplaced);
    if (placed == 0) return r;  // full: it stays where it is, табличка честна

    // Подобранное покидает МЕСТО (живой хук supply, S12.5): носимое
    // принадлежит агенту, а не комнате.
    supply_item_at(reg, at, p.item, -static_cast<int>(placed));
    r.placed = placed;
    r.gained = item_def(p.item).value * static_cast<std::int32_t>(placed);

    // `a` = from (the world, kInvalidNpc), `b` = to, `c` = item id.
    bus.publish(EventType::ItemTransferred, kInvalidNpc, to, p.item, tick);
    if (unplaced == 0) {
        reg.destroy(pickup);
        r.destroyed = true;
    } else {
        reg.get<Pickup>(pickup).count = unplaced;
    }
    return r;
}

namespace {

bool resolve_camera_holder(Registry& reg, const NpcPool& pool, LayerId layer,
                           NpcId& outId) {
    for (auto e : reg.view<const CameraTag, const Transform, const NpcRef>()) {
        if (reg.get<const Transform>(e).layer != layer) continue;
        const NpcId id = reg.get<const NpcRef>(e).id;
        if (!pool.valid(id)) return false;
        outId = id;
        return true;
    }
    return false;
}

std::int16_t apply_heal_slot(NpcPool& pool, EventBus& bus, NpcId selfId,
                             int slot, std::int16_t amt, std::uint64_t tick) {
    const std::int16_t hp = pool.hp(selfId);
    const std::int16_t maxHp = pool.max_hp(selfId);
    const std::int16_t missing = static_cast<std::int16_t>(maxHp - hp);
    if (missing <= 0 || amt <= 0) return 0;

    Inventory& inv = pool.inventory(selfId);
    const std::int16_t healed = amt < missing ? amt : missing;
    pool.hp(selfId) = static_cast<std::int16_t>(hp + healed);

    const ItemId used = inv.slots[slot].item;
    if (--inv.slots[slot].count == 0) inv.slots[slot] = ItemSlot{};
    bus.publish(EventType::ItemTransferred, selfId, kInvalidNpc, used, tick);
    return healed;
}

} // namespace

std::int16_t use_best_heal(Registry& reg, NpcPool& pool, EventBus& bus,
                           LayerId layer, std::uint64_t tick) {
    NpcId selfId = kInvalidNpc;
    if (!resolve_camera_holder(reg, pool, layer, selfId)) return 0;

    const std::int16_t missing =
        static_cast<std::int16_t>(pool.max_hp(selfId) - pool.hp(selfId));
    if (missing <= 0) return 0;   // nothing to heal; do not burn a bandage

    Inventory& inv = pool.inventory(selfId);

    // Smallest heal that still covers the wound, else the largest we have. So a
    // full medkit is not spent on a scratch, and a scratch's worth of bandage is
    // not withheld when it is all there is.
    int best = -1;
    std::int16_t bestAmt = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& s = inv.slots[i];
        if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
        const ItemDef& d = item_def(s.item);
        if (d.useEffect != static_cast<std::uint8_t>(UseEffect::Heal)) continue;
        const std::int16_t amt = static_cast<std::int16_t>(d.useA);
        if (amt <= 0) continue;

        if (best < 0) { best = i; bestAmt = amt; continue; }
        const bool bestCovers = bestAmt >= missing;
        const bool thisCovers = amt >= missing;
        if (thisCovers && (!bestCovers || amt < bestAmt)) { best = i; bestAmt = amt; }
        else if (!thisCovers && !bestCovers && amt > bestAmt) { best = i; bestAmt = amt; }
    }
    if (best < 0) return 0;
    return apply_heal_slot(pool, bus, selfId, best, bestAmt, tick);
}

std::int16_t use_heal_item(Registry& reg, NpcPool& pool, EventBus& bus,
                           LayerId layer, ItemId item, std::uint64_t tick) {
    if (!item_valid(item)) return 0;
    const ItemDef& d = item_def(item);
    if (d.useEffect != static_cast<std::uint8_t>(UseEffect::Heal)) return 0;
    const std::int16_t amt = static_cast<std::int16_t>(d.useA);
    if (amt <= 0) return 0;

    NpcId selfId = kInvalidNpc;
    if (!resolve_camera_holder(reg, pool, layer, selfId)) return 0;

    const Inventory& inv = pool.inventory(selfId);
    for (int i = 0; i < kInvSlots; ++i) {
        if (inv.slots[i].item == item && inv.slots[i].count > 0)
            return apply_heal_slot(pool, bus, selfId, i, amt, tick);
    }
    return 0;
}

CorpseLootResult loot_corpse_interact(Registry& reg, NpcPool& pool, EventBus& bus,
                                       LayerId layer, const vec3& playerPos,
                                       float maxReach, std::uint64_t tick) {
    CorpseLootResult res{};
    Entity targetCorpse = entt::null;
    float minDistSq = maxReach * maxReach;

    for (auto e : reg.view<const Corpse, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        // wrap_dist2 — все три оси завёрнуты одной формой ядра. Раньше y был
        // голой разностью (труп в 2 м через y-шов «не виден» для обыска —
        // базлайн гейта B, ужат этим коммитом).
        const float distSq = wrap_dist2(playerPos, tr.pos, kWorldExtent);
        if (distSq < minDistSq) {
            minDistSq = distSq;
            targetCorpse = e;
        }
    }

    if (targetCorpse == entt::null) return res;
    res.foundCorpse = true;

    // Resolve the player BEFORE marking searched or touching slots. A missing
    // CameraTag/NpcRef must not brick the corpse (searched=true with loot still
    // inside) or destroy items the player never absorbed.
    Entity self = entt::null;
    NpcId selfId = kInvalidNpc;
    for (auto e : reg.view<const CameraTag, const Transform, const NpcRef>()) {
        if (reg.get<const Transform>(e).layer == layer) {
            self = e;
            selfId = reg.get<const NpcRef>(e).id;
            break;
        }
    }
    if (self == entt::null || !pool.valid(selfId)) return res;

    auto& corpse = reg.get<Corpse>(targetCorpse);
    // Player reached the body and is about to rifle it — mark searched even if
    // the inventory is full and nothing moves (they looked; loot stays for later).
    corpse.searched = true;

    // C: сток трупа — канонический Container; ручной дрейн (ещё одна копия
    // закона добавления, И терявшая condition — дюп-ремонт обыском) умер в
    // пользу единственного примитива inventory_give.
    Inventory& inv = pool.inventory(selfId);
    Container* box = reg.try_get<Container>(targetCorpse);
    if (box) {
        for (int i = 0; i < kInvSlots; ++i) {
            ItemSlot& sl = box->inv.slots[i];
            if (!item_valid(sl.item) || sl.count == 0) continue;
            const std::uint16_t unplaced =
                inventory_give(inv, sl.item, sl.count, sl.condition);
            const std::uint16_t moved =
                static_cast<std::uint16_t>(sl.count - unplaced);
            // `continue`, НЕ `break`: отказ ПО СЛОТУ локален. `inventory_give`
            // доливает частичный стек ТОГО ЖЕ предмета и ТОГО ЖЕ износа
            // ([inventory_give.cpp] проход 1), поэтому «этому слоту места нет»
            // не значит «места нет никому» — при забитых 64 слотах патроны не
            // влезают, а бинты долились бы в начатый стек, и `break` не брал
            // их никогда.
            //
            // ЭТО НЕ ЗАКРЫВАЕТ bugs.md Б2. Живой путь игрока — экран обыска
            // (`take_box_slot`, [main.cpp]), и там закон УЖЕ верен: отказ это
            // `return` из пер-слотовой лямбды, а TakeAll зовёт её в цикле. Эта
            // функция прод-вызывающих не имеет (харнесс-бэкенд, сказано в
            // [main.cpp] у шва обыска), так что правка лечит будущую вторую
            // реализацию, а не жалобу владельца. Причина Б2 не найдена.
            if (moved == 0) continue;
            res.roublesGained +=
                item_def(sl.item).value * static_cast<std::int32_t>(moved);
            res.itemsTaken++;
            bus.publish(EventType::ItemTransferred, kInvalidNpc, selfId,
                        sl.item, tick);
            sl.count = unplaced;
            if (sl.count == 0) sl = ItemSlot{};
        }
    }

    // [jirnyak.md] §18: empty searched corpse drops out of the interact set so
    // find_nearest_interactable / HUD stop advertising LOOT CORPSE.
    if (corpse.searched && (!box || box->inv.empty())) {
        if (Interactable* ia = reg.try_get<Interactable>(targetCorpse))
            ia->active = false;
    }

    return res;
}



} // namespace giga::game
