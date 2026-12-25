#include "game/desire.h"

#include "core/lot.h"
#include "core/rng.h"
#include "ecs/components.h"
#include "game/damage.h"
#include "game/deal.h"
#include "game/equip.h"
#include "game/floor_column.h"
#include "game/item_table.h"
#include "game/npc_ref.h"
#include "game/tier.h"
#include "game/verb_table.h"
#include "game/item_charge.h"
#include "game/weapon_table.h"

namespace giga::game {

namespace {

using RowTest = bool (*)(ItemId);

// половина нового (255): износ больше половины — вещь сломана
constexpr std::uint8_t kBrokenBelow = 128;

bool slot_broken(const ItemSlot& s) {
    return item_valid(s.item) && item_durability(s.item) > 0 &&
           wear255(s.item, s.charge) < kBrokenBelow;
}

bool heals(ItemId id) { return item_verbs(id)[kVerbHeal] > 0; }
bool feeds(ItemId id) { return item_verbs(id)[kVerbEat] > 0; }
bool hydrates(ItemId id) { return item_verbs(id)[kVerbDrink] > 0; }

std::uint64_t row_weight(ItemId id, std::uint8_t tier) {
    const ItemDef& d = item_def(id);
    return static_cast<std::uint64_t>(d.spawnWeight) * tier_weight(d.tier, tier);
}

ItemId pick_row(RowTest test, std::uint8_t tier, std::uint32_t seed) {
    const std::size_t row = row_lot(kItemCount, seed, [&](std::size_t i) -> std::uint64_t {
        const ItemId id = item_of_row(static_cast<std::uint32_t>(i + 1));
        return test(id) ? row_weight(id, tier) : 0u;
    });
    return row < kItemCount ? item_of_row(static_cast<std::uint32_t>(row + 1)) : kInvalidItem;
}

std::uint8_t floor_tier(const FloorColumn* floors, std::int16_t floor) {
    const FloorRow* row = floors->at(floor);
    return row != nullptr ? row->tier : 0;
}

std::uint64_t hand_over_skip(const Inventory& inv, const Equipped* eq, ItemId item) {
    std::uint64_t m = 0;
    if (eq != nullptr)
        for (const std::uint8_t i : eq->at)
            if (i < kInvSlots) m |= 1ull << i;
    for (int i = 0; i < kInvSlots; ++i)
        if (inv.slots[i].item == item && slot_broken(inv.slots[i])) m |= 1ull << i;
    return m;
}

Desire* desire_row(Desires& t, const ObjectRef& customer) {
    for (Desire& d : t.rows)
        if (d.customer == customer) return &d;
    return nullptr;
}

NpcHandle body_handle(const DesireCtx& c) {
    if (!c.reg->valid(c.executor) || c.reg->any_of<Dead, Corpse>(c.executor))
        return kInvalidHandle;
    const NpcRef* ref = c.reg->try_get<const NpcRef>(c.executor);
    if (ref == nullptr || !npc_ref_current(*c.pool, *ref) || !c.pool->alive(ref->id))
        return kInvalidHandle;
    return npc_handle(ref->id, ref->gen);
}

bool customer_live(const DesireCtx& c) {
    return c.pool->valid(c.customer) && c.pool->alive(c.customer);
}

bool can_hand_over(const DesireCtx& c, const Desire& d, NpcHandle me) {
    if (!is_row(d.what.object, RowTable::Items) || d.quest >= kQuestCount || d.what.amount == 0)
        return false;
    const ItemId item = item_of(d.what.object);
    if (!item_valid(item)) return false;
    const Inventory& inv = c.pool->inventory(npc_handle_id(me));
    return inventory_count(inv, item, hand_over_skip(inv, c.reg->try_get<const Equipped>(c.executor),
                                                     item)) >= d.what.amount;
}

struct NeedAsk {
    Urgent need = Urgent::None;
    ItemId target = kInvalidItem;
    std::uint16_t amount = 0;
};

struct StockAsk {
    QuestId quest = kNoQuest;
    ItemId target = kInvalidItem;
    std::uint16_t amount = 0;
};

bool asks(const QuestDef& quest, const ObjectRef& customer) {
    return quest.customer.kind == ObjectKind::None || quest.customer == customer;
}

StockAsk desire_stock(const NpcPool& pool, NpcId id, std::uint32_t seed) {
    if (!pool.valid(id) || !pool.alive(id)) return {};
    const Inventory& inv = pool.inventory(id);
    const ObjectRef me = record_ref(pool.handle(id));
    const auto open = [&](const QuestDef& quest) {
        const ItemId item = item_of(quest.what.object);
        return quest.source == QuestSource::Stock && quest.what.amount > 0 &&
               item_valid(item) && asks(quest, me) &&
               inventory_count(inv, item) < quest.what.amount;
    };
    const std::size_t row = row_lot(
        kQuestCount, seed, [&](std::size_t i) { return open(kQuestTable[i]) ? 1u : 0u; });
    if (row == kQuestCount) return {};
    const QuestDef& quest = kQuestTable[row];
    return StockAsk{static_cast<QuestId>(row), item_of(quest.what.object),
                    static_cast<std::uint16_t>(quest.what.amount)};
}

}

static NeedAsk desire_need(const NpcPool& pool, const FloorColumn* floors, NpcId id,
                           std::uint32_t seed) {
    if (!pool.valid(id) || !pool.alive(id) ||
        !asks(kQuestTable[kQuestFromNeed], record_ref(pool.handle(id))))
        return {};
    const Inventory& inv = pool.inventory(id);
    bool heal = false;
    bool food = false;
    bool drink = false;
    ItemId dryGun = kInvalidItem;
    ItemId broken = kInvalidItem;
    for (const ItemSlot& s : inv.slots) {
        if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
        if (heals(s.item)) heal = true;
        if (feeds(s.item)) food = true;
        if (hydrates(s.item)) drink = true;
        if (broken == kInvalidItem && slot_broken(s)) {
            bool whole = false;
            for (const ItemSlot& o : inv.slots)
                if (o.count != 0 && item_valid(o.item) && item_row(o.item) == item_row(s.item) &&
                    !slot_broken(o))
                    whole = true;
            if (!whole) broken = s.item;
        }
        const ItemId fill = item_charge_fill(s.item);
        if (dryGun == kInvalidItem && item_charge_capacity(s.item) &&
            item_charge_max(s.item) > 0 && item_valid(fill) && inventory_count(inv, fill) == 0)
            dryGun = s.item;
    }
    const std::int16_t hp = pool.hp(id);
    const int maxHp = max_hp(pool.rpg(id), pool.body(id));
    const NeedsFloat nf = needs_unpack(pool.needs(id));
    const std::uint8_t tier = floor_tier(floors, pool.floor(id));
    const auto ask = [](Urgent need, ItemId target, std::uint16_t amount) {
        return item_valid(target) && amount > 0 ? NeedAsk{need, target, amount} : NeedAsk{};
    };
    NeedAsk a;
    if (maxHp > 0 && hp > 0 && hp * 2 <= maxHp && !heal)
        a = ask(Urgent::Wounded, pick_row(heals, tier, seed), 1);
    if (a.need == Urgent::None && nf.seeded != 0 && nf.water <= kWaterWarnAt && !drink)
        a = ask(Urgent::Thirsty, pick_row(hydrates, tier, seed), 1);
    if (a.need == Urgent::None && nf.seeded != 0 && nf.food <= kFoodWarnAt && !food)
        a = ask(Urgent::Hungry, pick_row(feeds, tier, seed), 1);
    if (a.need == Urgent::None && dryGun != kInvalidItem)
        a = ask(Urgent::NoAmmo, item_charge_fill(dryGun), item_charge_max(dryGun));
    if (a.need == Urgent::None && broken != kInvalidItem)
        a = ask(Urgent::Broken, item_of_row(item_row(broken)), 1);
    return a;
}

void desire_sweep(Desires& t, const NpcPool& pool, std::uint64_t tick) {
    std::size_t w = 0;
    for (Desire d : t.rows) {
        if (!pool.handle_valid(record_of(d.customer))) continue;
        if (d.quest >= kQuestCount || !is_row(d.what.object, RowTable::Items)) continue;
        if (d.what.amount > 0 && !item_valid(item_of(d.what.object))) continue;
        if (!pool.handle_valid(d.executor)) d.executor = kInvalidHandle;
        if (d.what.amount == 0 && tick >= d.since && (tick - d.since) >= kDesireRestTicks)
            continue;
        t.rows[w++] = d;
    }
    t.rows.resize(w);
}

DesireTalk desire_talk(const DesireCtx& c) {
    DesireTalk out;
    if (!customer_live(c)) return out;
    NpcPool& pool = *c.pool;
    const NpcHandle me = body_handle(c);
    const NpcHandle customer = pool.handle(c.customer);
    if (me == kInvalidHandle || me == customer) return out;
    desire_sweep(*c.desires, pool, c.tick);
    const NpcId mine = npc_handle_id(me);
    out.debt = pool.owed(mine, c.customer);

    Desire* d = desire_row(*c.desires, record_ref(customer));
    if (d == nullptr) {
        const std::uint32_t seed = hash2(customer, static_cast<std::uint32_t>(c.tick));
        const NeedAsk ask = desire_need(pool, c.floors, c.customer, seed);
        QuestId qid = kNoQuest;
        ItemId target = kInvalidItem;
        std::uint16_t amount = 0;
        Urgent urgent = Urgent::None;
        if (ask.need != Urgent::None) {
            qid = kQuestFromNeed;
            target = ask.target;
            amount = ask.amount;
            urgent = ask.need;
        } else {
            const StockAsk st = desire_stock(pool, c.customer, seed);
            qid = st.quest;
            target = st.target;
            amount = st.amount;
        }
        out.outcome = out.debt > 0 ? DesireOutcome::Owed : DesireOutcome::NoNeed;
        if (qid == kNoQuest || !item_valid(target) || amount == 0) return out;
        const QuestDef& quest = kQuestTable[qid];
        Desire row;
        row.since = c.tick;
        row.customer = record_ref(customer);
        row.executor = me;
        row.what = Deed{item_ref(target), amount, quest.what.verb};
        row.quest = qid;
        c.desires->rows.push_back(row);
        out.outcome = DesireOutcome::Asked;
        out.need = urgent;
        out.target = target;
        out.amount = amount;
        return out;
    }

    if (d->quest >= kQuestCount) return out;
    out.target = item_of(d->what.object);
    out.amount = static_cast<std::uint16_t>(d->what.amount);
    if (d->what.amount == 0) {
        out.outcome = out.debt > 0 ? DesireOutcome::Owed : DesireOutcome::Resting;
        return out;
    }
    if (!item_valid(out.target)) return out;
    d->executor = me;
    if (!can_hand_over(c, *d, me)) {
        out.outcome = DesireOutcome::Waiting;
        return out;
    }
    const Inventory& bag = pool.inventory(mine);
    const std::uint64_t skip =
        hand_over_skip(bag, c.reg->try_get<const Equipped>(c.executor), out.target);
    const DealCtx table{.reg = *c.reg,
                        .pool = pool,
                        .bus = *c.bus,
                        .tick = c.tick,
                        .bonus = kQuestTable[d->quest].bonusValue};
    Deed part{ObjectRef{ObjectKind::Interactor, {}, 0,
                        static_cast<std::uint32_t>(entt::to_integral(c.customerBody))},
              d->what.amount, d->what.verb};
    for (int i = 0; i < kInvSlots && part.amount > 0; ++i) {
        const ItemSlot& cell = bag.slots[i];
        if (((skip >> i) & 1u) != 0 || cell.item != out.target) continue;
        const std::uint32_t had = cell.count;
        part.slot = static_cast<std::uint8_t>(i + 1);
        if (deal(table, c.executor, part) != DeedRefusal::None) break;
        part.amount -= had - cell.count;
    }
    d->what.amount = part.amount;
    if (part.amount > 0) {
        out.outcome = DesireOutcome::NotGiven;
        return out;
    }
    d->since = c.tick;
    out.debt = pool.owed(mine, c.customer);
    out.outcome = DesireOutcome::Done;
    return out;
}

bool desire_marked(const DesireCtx& c) {
    if (!customer_live(c)) return false;
    const NpcHandle me = body_handle(c);
    const NpcHandle customer = c.pool->handle(c.customer);
    if (me == kInvalidHandle || me == customer) return false;
    const auto has_offer = [&]() {
        return desire_need(*c.pool, c.floors, c.customer, 0).need != Urgent::None ||
               desire_stock(*c.pool, c.customer, 0).quest != kNoQuest;
    };
    const bool owed = c.pool->owed(npc_handle_id(me), c.customer) > 0;
    for (const Desire& d : c.desires->rows) {
        if (d.customer != record_ref(customer)) continue;
        if (d.quest >= kQuestCount || !is_row(d.what.object, RowTable::Items)) continue;
        if (d.what.amount == 0)
            return owed || (c.tick >= d.since && (c.tick - d.since) >= kDesireRestTicks &&
                            has_offer());
        return owed || can_hand_over(c, d, me);
    }
    return owed || has_offer();
}

}
