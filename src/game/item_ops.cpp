#include "game/item_ops.h"

#include "game/condition_body.h"
#include "game/deed.h"
#include "game/equip.h"
#include "game/event_bus.h"
#include "game/item_charge.h"
#include "game/item_instance.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"

namespace giga::game {

namespace {

inline constexpr std::uint32_t kNoSlot = static_cast<std::uint32_t>(kInvSlots);

const NpcRef* resolve_actor(const ItemOpCtx& ctx) {
    if (ctx.reg == nullptr || ctx.pool == nullptr || !ctx.reg->valid(ctx.actor)) return nullptr;
    const NpcRef* ref = ctx.reg->try_get<const NpcRef>(ctx.actor);
    if (ref == nullptr || !npc_ref_current(*ctx.pool, *ref) || !ctx.pool->alive(ref->id))
        return nullptr;
    return ref;
}

bool cond_ok(const ItemOpCtx& ctx, CondId cond) {
    if (cond == kNoCond) return true;
    const BodyView* view = body_view_of(*ctx.reg);
    return view != nullptr && cond_holds_body(*view, cond, ctx.actor);
}

std::uint32_t find_matching_slot(const Inventory& inv, ItemId query) {
    const bool exact = item_inst(query) != 0;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kInvSlots); ++i) {
        const ItemSlot& s = inv.slots[i];
        if (s.count == 0 || !item_valid(s.item)) continue;
        if (exact ? (s.item == query) : (item_row(s.item) == item_row(query))) return i;
    }
    return kNoSlot;
}

std::uint32_t find_chargeable_slot(const Inventory& inv, const Equipped* eq, ItemId query) {
    const bool exact = item_inst(query) != 0;
    const auto matches = [&](const ItemSlot& s) {
        if (s.count == 0 || !item_valid(s.item)) return false;
        if (!(exact ? (s.item == query) : (item_row(s.item) == item_row(query)))) return false;
        const std::uint16_t cap = item_charge_max(s.item);
        return cap > 0 && charge_of(s) < cap;
    };
    if (eq != nullptr) {
        for (const EquipSlot slot : {EquipSlot::Tool, EquipSlot::Weapon, EquipSlot::Armor}) {
            const int idx = equipped_index(inv, *eq, slot);
            if (idx >= 0 && matches(inv.slots[idx])) return static_cast<std::uint32_t>(idx);
        }
    }
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kInvSlots); ++i)
        if (matches(inv.slots[i])) return i;
    return kNoSlot;
}

std::uint32_t find_any_slot(const Inventory& inv, ItemId query) {
    const bool exact = item_inst(query) != 0;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kInvSlots); ++i) {
        const ItemSlot& s = inv.slots[i];
        if (s.count == 0 || !item_valid(s.item)) continue;
        if (exact ? (s.item == query) : (item_row(s.item) == item_row(query))) return i;
    }
    return kNoSlot;
}

std::int64_t count_reagent(const Inventory& inv, ItemId query) {
    return item_inst(query) != 0 ? inventory_count(inv, query)
                                 : inventory_count_of_row(inv, query);
}

bool consume_from_slot(Inventory& inv, std::uint32_t idx, std::uint16_t n) {
    if (idx >= static_cast<std::uint32_t>(kInvSlots) || n == 0) return false;
    ItemSlot& s = inv.slots[idx];
    if (s.count < n) return false;
    s.count = static_cast<std::uint16_t>(s.count - n);
    if (s.count == 0) s = ItemSlot{};
    return true;
}

bool consume_reagent(Inventory& inv, ItemId query, std::uint16_t n) {
    if (n == 0) return true;
    if (count_reagent(inv, query) < static_cast<std::int64_t>(n)) return false;
    const bool exact = item_inst(query) != 0;
    std::uint16_t left = n;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kInvSlots) && left > 0; ++i) {
        ItemSlot& s = inv.slots[i];
        if (s.count == 0 || !item_valid(s.item)) continue;
        if (!(exact ? (s.item == query) : (item_row(s.item) == item_row(query)))) continue;
        const std::uint16_t take = s.count < left ? s.count : left;
        s.count = static_cast<std::uint16_t>(s.count - take);
        if (s.count == 0) s = ItemSlot{};
        left = static_cast<std::uint16_t>(left - take);
    }
    return left == 0;
}

void notify_op(const ItemOpCtx& ctx, NpcId actorId, ItemId consumed, ItemId produced,
               VerbId verb, std::uint16_t xp) {
    if (ctx.bus == nullptr) return;
    if (item_valid(consumed))
        ctx.bus->publish(EventType::ItemTransferred, actorId, kInvalidNpc,
                         item_bits(consumed), ctx.tick);
    if (item_valid(produced))
        ctx.bus->publish(EventType::ItemTransferred, kInvalidNpc, actorId,
                         item_bits(produced), ctx.tick);
    if (verb < kVerbCount && xp > 0)
        deed_publish(*ctx.bus, verb, ctx.actor, kDeedNotPerson, ctx.pos, ctx.tick, xp);
}

void clean_equipped(const ItemOpCtx& ctx, const Inventory& inv) {
    if (Equipped* eq = ctx.reg->try_get<Equipped>(ctx.actor))
        (void)equip_forget_stale(inv, *eq);
}

} // namespace

ItemOpFail item_op_can_apply(const ItemOpCtx& ctx, const ItemOpSpec& spec) {
    if (spec.kind >= ItemOpKind::Count) return ItemOpFail::BadSpec;
    const NpcRef* ref = resolve_actor(ctx);
    if (ref == nullptr) return ItemOpFail::NoActor;
    if (!cond_ok(ctx, spec.cond)) return ItemOpFail::ConditionFailed;
    const Inventory& inv = ctx.pool->inventory(ref->id);

    switch (spec.kind) {
        case ItemOpKind::Grant: {
            if (!item_valid(spec.sourceItem) || !item_valid(spec.targetItem) || spec.count == 0)
                return ItemOpFail::BadSpec;
            const std::uint32_t srcIdx = find_matching_slot(inv, spec.sourceItem);
            if (srcIdx == kNoSlot) return ItemOpFail::MissingSource;
            Inventory probe = inv;
            (void)consume_from_slot(probe, srcIdx, 1u);
            if (inventory_give(probe, item_of_row(item_row(spec.targetItem)), spec.count) != 0)
                return ItemOpFail::NoSpace;
            return ItemOpFail::None;
        }
        case ItemOpKind::Transform: {
            if (!item_valid(spec.sourceItem) || !item_valid(spec.targetItem))
                return ItemOpFail::BadSpec;
            const std::uint32_t srcIdx = find_matching_slot(inv, spec.sourceItem);
            if (srcIdx == kNoSlot) return ItemOpFail::MissingSource;
            const ItemId actualSrc = inv.slots[srcIdx].item;
            if (item_inst(actualSrc) != 0 && ctx.instances != nullptr &&
                item_instance_of(*ctx.instances, actualSrc) != nullptr &&
                ctx.instances->rows.size() >= kItemInstanceCap)
                return ItemOpFail::InstanceCap;
            Inventory probe = inv;
            (void)consume_from_slot(probe, srcIdx, 1u);
            if (inventory_give(probe, item_of_row(item_row(spec.targetItem)), 1u) != 0)
                return ItemOpFail::NoSpace;
            return ItemOpFail::None;
        }
        case ItemOpKind::Recharge: {
            if (!item_valid(spec.sourceItem) || spec.chargeDelta == 0) return ItemOpFail::BadSpec;
            if (item_charge_max(spec.sourceItem) == 0) return ItemOpFail::NoChargeCap;
            if (find_any_slot(inv, spec.sourceItem) == kNoSlot) return ItemOpFail::MissingSource;
            const Equipped* eq = ctx.reg->try_get<const Equipped>(ctx.actor);
            if (find_chargeable_slot(inv, eq, spec.sourceItem) == kNoSlot)
                return ItemOpFail::AlreadyFull;
            if (item_valid(spec.targetItem) && spec.count > 0 &&
                count_reagent(inv, spec.targetItem) < static_cast<std::int64_t>(spec.count))
                return ItemOpFail::MissingReagent;
            return ItemOpFail::None;
        }
        case ItemOpKind::Count:
            break;
    }
    return ItemOpFail::BadSpec;
}

ItemOpResult item_op_grant(const ItemOpCtx& ctx, ItemId sourceItem, ItemId targetItem,
                           std::uint16_t count, CondId cond, std::uint16_t xp, VerbId verb) {
    ItemOpSpec spec{};
    spec.kind = ItemOpKind::Grant;
    spec.cond = cond;
    spec.verb = verb;
    spec.sourceItem = sourceItem;
    spec.targetItem = targetItem;
    spec.count = count;
    spec.xp = xp;
    return item_op_execute(ctx, spec);
}

ItemOpResult item_op_transform(const ItemOpCtx& ctx, ItemId sourceItem, ItemId targetItem,
                               CondId cond, std::uint16_t xp, VerbId verb) {
    ItemOpSpec spec{};
    spec.kind = ItemOpKind::Transform;
    spec.cond = cond;
    spec.verb = verb;
    spec.sourceItem = sourceItem;
    spec.targetItem = targetItem;
    spec.count = 1u;
    spec.xp = xp;
    return item_op_execute(ctx, spec);
}

ItemOpResult item_op_recharge(const ItemOpCtx& ctx, ItemId targetItem, ItemId reagentItem,
                              std::uint16_t reagentCount, std::uint16_t chargeDelta,
                              CondId cond, std::uint16_t xp, VerbId verb) {
    ItemOpSpec spec{};
    spec.kind = ItemOpKind::Recharge;
    spec.cond = cond;
    spec.verb = verb;
    spec.sourceItem = targetItem;
    spec.targetItem = reagentItem;
    spec.count = reagentCount;
    spec.chargeDelta = chargeDelta;
    spec.xp = xp;
    return item_op_execute(ctx, spec);
}

ItemOpResult item_op_execute(const ItemOpCtx& ctx, const ItemOpSpec& spec) {
    ItemOpResult out{};
    out.fail = item_op_can_apply(ctx, spec);
    if (!out.ok()) return out;

    const NpcRef* ref = resolve_actor(ctx);
    Inventory& inv = ctx.pool->inventory(ref->id);

    switch (spec.kind) {
        case ItemOpKind::Grant: {
            const std::uint32_t srcIdx = find_matching_slot(inv, spec.sourceItem);
            const ItemId consumed = inv.slots[srcIdx].item;
            const ItemId granted = item_of_row(item_row(spec.targetItem));
            (void)consume_from_slot(inv, srcIdx, 1u);
            (void)inventory_give(inv, granted, spec.count);
            clean_equipped(ctx, inv);
            notify_op(ctx, ref->id, consumed, granted, spec.verb, spec.xp);
            out.produced = granted;
            out.quantity = spec.count;
            out.chargeAfter = charge_of(granted, kChargeNew);
            return out;
        }
        case ItemOpKind::Transform: {
            const std::uint32_t srcIdx = find_matching_slot(inv, spec.sourceItem);
            const ItemId consumed = inv.slots[srcIdx].item;
            const ItemId targetRow = item_of_row(item_row(spec.targetItem));
            ItemId produced = targetRow;
            if (item_inst(consumed) != 0 && ctx.instances != nullptr) {
                if (const ItemInstance* orig = item_instance_of(*ctx.instances, consumed)) {
                    const ItemId born = item_born(*ctx.instances, targetRow, orig->bound);
                    if (born == kInvalidItem) {
                        out.fail = ItemOpFail::InstanceCap;
                        return out;
                    }
                    produced = born;
                }
            }
            (void)consume_from_slot(inv, srcIdx, 1u);
            (void)inventory_give(inv, produced, 1u);
            clean_equipped(ctx, inv);
            notify_op(ctx, ref->id, consumed, produced, spec.verb, spec.xp);
            out.produced = produced;
            out.quantity = 1u;
            out.chargeAfter = charge_of(produced, kChargeNew);
            return out;
        }
        case ItemOpKind::Recharge: {
            const Equipped* eq = ctx.reg->try_get<const Equipped>(ctx.actor);
            const std::uint32_t dstIdx = find_chargeable_slot(inv, eq, spec.sourceItem);
            ItemId reagentUsed = kInvalidItem;
            if (item_valid(spec.targetItem) && spec.count > 0) {
                if (!consume_reagent(inv, spec.targetItem, spec.count)) {
                    out.fail = ItemOpFail::MissingReagent;
                    return out;
                }
                reagentUsed = item_of_row(item_row(spec.targetItem));
            }
            ItemSlot& dst = inv.slots[dstIdx];
            if (!recharge_slot(dst, spec.chargeDelta)) {
                out.fail = ItemOpFail::AlreadyFull;
                return out;
            }
            clean_equipped(ctx, inv);
            notify_op(ctx, ref->id, reagentUsed, kInvalidItem, spec.verb, spec.xp);
            out.produced = dst.item;
            out.quantity = 1u;
            out.chargeAfter = charge_of(dst);
            return out;
        }
        case ItemOpKind::Count:
            break;
    }
    out.fail = ItemOpFail::BadSpec;
    return out;
}

} // namespace giga::game
