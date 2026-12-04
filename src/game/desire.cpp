#include "game/desire.h"

#include <cstdio>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/condition.h"
#include "game/deed.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/ranged_table.h"
#include "game/verb_table.h"
#include "game/weapon_table.h"

namespace giga::game {

namespace {

using RowTest = bool (*)(ItemId);

bool heals(ItemId id) {
    return static_cast<UseEffect>(item_def(id).useEffect) == UseEffect::Heal;
}

std::uint64_t row_weight(ItemId id, std::int16_t floor) {
    return floor == kNoFloorLabel ? item_def(id).spawnWeight
                                  : item_weight_on_floor(id, floor);
}

ItemId pick_row(RowTest test, std::int16_t floor, std::uint32_t seed) {
    std::uint64_t total = 0;
    for (const ItemId id : item_rows())
        if (test(id)) total += row_weight(id, floor);
    if (total == 0) return kInvalidItem;
    std::uint64_t r = seed % total;
    for (const ItemId id : item_rows()) {
        if (!test(id)) continue;
        const std::uint64_t w = row_weight(id, floor);
        if (r < w) return id;
        r -= w;
    }
    return kInvalidItem;
}

ItemId pick_anywhere(RowTest test, std::int16_t floor, std::uint32_t seed) {
    const ItemId id = pick_row(test, floor, seed);
    return id != kInvalidItem ? id : pick_row(test, kNoFloorLabel, seed);
}

std::uint64_t worn_mask(const Equipped* eq) {
    if (eq == nullptr) return 0;
    std::uint64_t m = 0;
    for (const std::uint8_t i : {eq->handL, eq->armor, eq->handR})
        if (i < kInvSlots) m |= 1ull << i;
    return m;
}

Desire* desire_row(Desires& t, NpcHandle customer) {
    for (Desire& d : t.rows)
        if (d.customer == customer) return &d;
    return nullptr;
}

NpcHandle body_handle(const DesireCtx& c) {
    if (c.reg == nullptr || c.pool == nullptr || !c.reg->valid(c.executor))
        return kInvalidHandle;
    const NpcRef* ref = c.reg->try_get<NpcRef>(c.executor);
    if (ref == nullptr || !npc_ref_current(*c.pool, *ref)) return kInvalidHandle;
    return npc_handle(ref->id, ref->gen);
}

bool customer_live(const DesireCtx& c) {
    return c.pool != nullptr && c.pool->valid(c.customer) && c.pool->alive(c.customer);
}

bool can_hand_over(const DesireCtx& c, const Desire& d) {
    CondCtx cc;
    cc.reg = c.reg;
    cc.pool = c.pool;
    cc.self = c.executor;
    cc.item = item_of_row(d.target.id);
    cc.amount = d.amount;
    return cond_eval(cc, kQuestTable[d.quest].success);
}

}

NeedAsk desire_need(const NpcPool& pool, NpcId id, std::uint32_t seed) {
    NeedAsk a;
    if (!pool.valid(id) || !pool.alive(id)) return a;
    const Inventory& inv = pool.inventory(id);
    bool heal = false;
    bool food = false;
    bool drink = false;
    const RangedDef* dryGun = nullptr;
    ItemId broken = kInvalidItem;
    for (const ItemSlot& s : inv.slots) {
        if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
        const auto ue = static_cast<UseEffect>(item_def(s.item).useEffect);
        if (ue == UseEffect::Heal || ue == UseEffect::HealPsi) heal = true;
        if (item_feeds(s.item)) food = true;
        if (item_hydrates(s.item)) drink = true;
        if (broken == kInvalidItem && item_durability(s.item) > 0 && s.condition < 128)
            broken = s.item;
        const RangedDef* rd = ranged_for_item(s.item);
        if (dryGun == nullptr && rd != nullptr && !ranged_is_thrown(s.item) &&
            rd->ammo != kInvalidItem && inventory_count(inv, rd->ammo) == 0)
            dryGun = rd;
    }
    const std::int16_t hp = pool.hp(id);
    const std::int16_t maxHp = pool.max_hp(id);
    const Needs& n = pool.needs(id);
    const std::int16_t floor = pool.floor(id);
    a.amount = 1;
    if (maxHp > 0 && hp > 0 && hp * 2 <= maxHp && !heal) {
        a.need = Urgent::Wounded;
        a.target = pick_anywhere(heals, floor, seed);
    } else if (n.seeded != 0 && n.water <= kWaterWarnAt && !drink) {
        a.need = Urgent::Thirsty;
        a.target = pick_anywhere(item_hydrates, floor, seed);
    } else if (n.seeded != 0 && n.food <= kFoodWarnAt && !food) {
        a.need = Urgent::Hungry;
        a.target = pick_anywhere(item_feeds, floor, seed);
    } else if (dryGun != nullptr) {
        a.need = Urgent::NoAmmo;
        a.target = dryGun->ammo;
        a.amount = dryGun->magazine;
    } else if (broken != kInvalidItem) {
        a.need = Urgent::Broken;
        a.target = item_of_row(item_row(broken));
    }
    return a.target != kInvalidItem ? a : NeedAsk{};
}

void desire_sweep(Desires& t, const NpcPool& pool) {
    std::size_t w = 0;
    for (Desire d : t.rows) {
        if (!pool.handle_valid(d.customer)) continue;
        if (!pool.handle_valid(d.executor)) d.executor = kInvalidHandle;
        t.rows[w++] = d;
    }
    t.rows.resize(w);
}

DesireTalk desire_talk(const DesireCtx& c) {
    DesireTalk out;
    if (c.desires == nullptr || c.bus == nullptr || !customer_live(c)) return out;
    NpcPool& pool = *c.pool;
    const NpcHandle me = body_handle(c);
    const NpcHandle customer = pool.handle(c.customer);
    if (me == kInvalidHandle || me == customer) return out;
    desire_sweep(*c.desires, pool);

    Desire* d = desire_row(*c.desires, customer);
    if (d == nullptr) {
        const NeedAsk ask =
            desire_need(pool, c.customer, hash2(customer, static_cast<std::uint32_t>(c.tick)));
        out.outcome = DesireOutcome::NoNeed;
        if (ask.need == Urgent::None) return out;
        if (c.desires->rows.size() >= kDesireCap) {
            std::fprintf(stderr, "[желание] ОТКАЗ: таблица полна (%zu)\n",
                         c.desires->rows.size());
            return out;
        }
        Desire row;
        row.issued = c.tick;
        row.customer = customer;
        row.executor = me;
        row.target = ObjectRef{ObjectKind::Item, 0, 0, item_row(ask.target)};
        row.amount = ask.amount;
        row.quest = kQuestFromNeed;
        c.desires->rows.push_back(row);
        out.outcome = DesireOutcome::Asked;
        out.need = ask.need;
        out.target = ask.target;
        out.amount = ask.amount;
        out.xp = kQuestTable[row.quest].xp;
        return out;
    }

    out.target = item_of_row(d->target.id);
    out.amount = d->amount;
    out.xp = kQuestTable[d->quest].xp;
    if (d->executor != kInvalidHandle && d->executor != me) {
        out.outcome = DesireOutcome::Busy;
        return out;
    }
    d->executor = me;
    if (!can_hand_over(c, *d)) {
        out.outcome = DesireOutcome::Waiting;
        return out;
    }
    const NpcId mine = npc_handle_id(me);
    Inventory from = pool.inventory(mine);
    Inventory to = pool.inventory(c.customer);
    if (inventory_move(from, to, out.target, d->amount,
                       worn_mask(c.reg->try_get<Equipped>(c.executor))) != d->amount) {
        out.outcome = DesireOutcome::NotGiven;
        return out;
    }
    pool.inventory(mine) = from;
    pool.inventory(c.customer) = to;
    const Transform* tf = c.reg->try_get<Transform>(c.executor);
    deed_publish(*c.bus, kVerbFulfil, c.executor, customer, tf != nullptr ? tf->pos : vec3{},
                 c.tick, out.xp);
    *d = c.desires->rows.back();
    c.desires->rows.pop_back();
    out.outcome = DesireOutcome::Done;
    return out;
}

bool desire_marked(const DesireCtx& c) {
    if (c.desires == nullptr || !customer_live(c)) return false;
    const NpcHandle me = body_handle(c);
    const NpcHandle customer = c.pool->handle(c.customer);
    if (me == kInvalidHandle || me == customer) return false;
    for (const Desire& d : c.desires->rows) {
        if (d.customer != customer) continue;
        if (d.executor != me && c.pool->handle_valid(d.executor)) return false;
        return can_hand_over(c, d);
    }
    return desire_need(*c.pool, c.customer, 0).need != Urgent::None;
}

}
