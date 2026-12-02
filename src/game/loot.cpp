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
#include "game/mob_spawn.h"  // MobRef
#include "game/room_supply.h" // живые хуки: упало += / подобрано −= (S12.5)
#include "game/mob_table.h"
#include "game/prop_system.h" // Interactable::Kind::Loot — §18 interaction tag
#include "game/loot_profile_table.h" // kLootProfiles — профиль трофея моба
#include "world/types.h"


namespace giga::game {

namespace {


// A dropped item is a small box on the ground. Bright warm gold: it must be
// findable in a lamp cone, and it must not collide with either the faction
// palette (green-teal/blue/violet/cyan/amber) or the monster one (the red axis).
// Gold sits between amber and white, brighter than any body.
constexpr vec3 kPickupColor{1.00f, 0.86f, 0.42f};
constexpr vec3 kPickupHalf{0.16f, 0.16f, 0.16f};

} // namespace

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

LootOut mob_trophy(std::uint8_t mobKind, int floorNumber, std::uint32_t seed,
                   Inventory& into) {
    if (static_cast<std::size_t>(mobKind) >= kMobKindCount) return {};
    const std::uint8_t pi = kMobTable[mobKind].lootProfile;
    if (pi >= kLootProfileCount) return {};
    // Тот же запрос, что у кармана жителя: среднее — доля полосы этажа из строки
    // профиля, бюджет — богатство тела одним законом (S34 п.7).
    LootQuery q = loot_query_of(kLootProfiles[pi], floorNumber);
    q.budget = record_wealth(q.budget, seed);
    return loot_roll(q, seed, into);
}

std::uint32_t loot_dead_mobs(Registry& reg, LayerId layer, int floorNumber,
                             std::uint32_t seed) {
    // CORP1 + C (2026-08-21): лут ложится прямо в КАНОНИЧЕСКИЙ носитель — Container
    // на Dead-сущности (finalize_deaths сохраняет за собой рождение идентичности и
    // физики трупа). На пол ничего не падает.
    //
    // Снимок сущностей сначала: emplace_or_replace может переаллоцировать хранилище
    // компонента и инвалидировать итератор живого вида.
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
        // Лут, лёгший в труп, СТАНОВИТСЯ местом (S12.5) — тем же хуком, что
        // `spawn_pickup`; без него запас комнаты не видел мобьей добычи.
        const vec3 at = reg.get<const Transform>(e).pos;
        for (const ItemSlot& s : box.inv.slots)
            if (s.item != kInvalidItem && s.count > 0) {
                ++staged;
                supply_item_at(reg, at, s.item, static_cast<int>(s.count));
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
