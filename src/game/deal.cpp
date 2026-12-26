#include "game/deal.h"

#include <algorithm>

#include "ecs/components.h"
#include "game/body_sheet.h"
#include "game/container.h"
#include "game/damage.h"
#include "game/equip.h"
#include "game/event_bus.h"
#include "game/inventory.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/loot.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/prey.h"
#include "game/room_supply.h"

namespace giga::game {

namespace {

struct Holder {
    Inventory* bag = nullptr;
    NpcId rec = kInvalidNpc;
    // сумка на живом теле: у неё есть хозяин, какая бы комната ни была вокруг
    bool body = false;
};

Holder holder_of(const DealCtx& c, Entity e) {
    if (const BodySheet s = body_sheet(c.reg, c.pool, e); s.bag != nullptr)
        return Holder{s.bag, s.side.id, true};
    if (Container* box = c.reg.try_get<Container>(e)) return Holder{&box->inv};
    return Holder{};
}

std::uint16_t cell_move(ItemSlot& from, Inventory& to, std::uint32_t want) {
    const std::uint16_t n = static_cast<std::uint16_t>(std::min<std::uint32_t>(want, from.count));
    const std::uint16_t moved = static_cast<std::uint16_t>(
        n - inventory_give(to, from.item, n, stack_part(from, n).charge));
    stack_drop(from, moved);
    return moved;
}

void bag_changed(const DealCtx& c, Entity e, const Holder& h) {
    if (h.rec == kInvalidNpc) return;
    if (Equipped* eq = c.reg.try_get<Equipped>(e)) equip_forget_stale(*h.bag, *eq);
    sync_armour(c.reg, c.pool, e);
}

// надетое на живом теле занято, как вещь в чужой руке: с тела его снимают только с трупа
bool worn_cell(const Registry& reg, Entity holder, int cell) {
    const Equipped* eq = reg.try_get<const Equipped>(holder);
    if (eq == nullptr) return false;
    for (const std::uint8_t at : eq->at)
        if (at == cell) return true;
    return false;
}

void rummage(const DealCtx& c, Entity actor, SoundRow sound, const vec3& at) {
    if (c.noise == nullptr) return;
    (void)noise_publish(*c.noise, c.layer, at, sound_noise(sound),
                        noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(actor))));
}

SoundRow holder_sound(const DealCtx& c, Entity at, const Holder& h) {
    return h.body || c.reg.all_of<Corpse>(at) ? SoundRow::CorpseSearch : SoundRow::CrateOpen;
}

ObjectRef holder_record(const DealCtx& c, const Holder& h) {
    return h.rec != kInvalidNpc ? record_ref(c.pool.handle(h.rec)) : ObjectRef{};
}

ObjectRef owner_of(const DealCtx& c, Entity at, const Holder& from) {
    if (from.body) return holder_record(c, from);
    const Owner* named = c.reg.try_get<const Owner>(at);
    return named != nullptr && c.pool.handle_valid(record_of(named->who)) ? named->who
                                                                          : ObjectRef{};
}

inline bool foreign(const DealCtx& c, const Holder& own, const Holder& from,
                    const ObjectRef& owner) {
    if (from.body) return true;
    return owner.kind != ObjectKind::None && owner != holder_record(c, own);
}

DeedRefusal take(const DealCtx& c, Entity e, const Holder& own, const Deed& deed) {
    const Entity at = static_cast<Entity>(deed.object.id);
    if (deed.object.kind != ObjectKind::Interactor || at == e || !c.reg.valid(at) ||
        !c.reg.all_of<Transform>(at))
        return DeedRefusal::Dead;
    const Pickup* lying = c.reg.try_get<const Pickup>(at);
    const Holder from = lying != nullptr ? Holder{} : holder_of(c, at);
    if (lying == nullptr && from.bag == nullptr) return DeedRefusal::Dead;
    if (lying != nullptr) {
        const Anchor* held = c.reg.try_get<const Anchor>(at);
        if (held != nullptr && held->to != e && c.reg.valid(held->to)) return DeedRefusal::Busy;
    }
    ItemSlot thing = lying != nullptr ? ItemSlot{lying->item, lying->count, lying->charge}
                                      : ItemSlot{};
    ItemSlot* cells = lying != nullptr ? &thing : from.bag->slots;
    const bool all = lying == nullptr && deed.slot == 0;
    int first = 0;
    int last = lying != nullptr ? 1 : kInvSlots;
    if (lying == nullptr && !all) {
        if (deed.slot > kInvSlots) return DeedRefusal::NoItem;
        first = deed.slot - 1;
        last = deed.slot;
    }
    // запертый ящик в запасе комнаты не числится: вычитать из запаса нечего
    const bool supply =
        lying != nullptr || (!from.body && container_lock(c.reg, at) == kNoCond);
    const vec3 pos = c.reg.get<const Transform>(at).pos;
    const ObjectRef owner = owner_of(c, at, from);
    const bool rob = foreign(c, own, from, owner);

    std::uint32_t left = deed.amount == 0 ? ~std::uint32_t{0} : deed.amount;
    std::uint32_t moved = 0;
    std::int64_t taken = 0;
    ItemId what = kInvalidItem;
    bool found = false;
    bool worn = false;
    for (int i = first; i < last && left > 0; ++i) {
        const ItemId item = cells[i].item;
        if (!item_valid(item) || cells[i].count == 0) continue;
        if (from.body && worn_cell(c.reg, at, i)) {
            worn = true;
            continue;
        }
        found = true;
        // не цена × штуки: початая верхняя стоит меньше целой
        const std::int64_t held = stack_value(cells[i]);
        const std::uint16_t n = cell_move(cells[i], *own.bag, left);
        if (n == 0) continue;
        taken += held - stack_value(cells[i]);
        what = item;
        moved += n;
        left -= n;
        if (supply)
            publish_item_supply(c.reg, at, item, -static_cast<std::int32_t>(n), &c.bus);
    }
    if (!found) return worn ? DeedRefusal::Busy : DeedRefusal::NoItem;
    if (moved == 0) return DeedRefusal::NoRoom;

    if (lying == nullptr) {
        rummage(c, e, holder_sound(c, at, from), pos);
        bag_changed(c, at, from);
    } else {
        pickup_leave(c.reg, at, thing);
    }
    bag_changed(c, e, own);

    // объект факта кражи — владелец: по нему свидетель судит «врага» и цену своей жертвы
    const ObjectRef object = rob && owner.kind != ObjectKind::None ? owner
                             : all                                 ? ObjectRef{}
                                                                   : item_ref(what);
    Entity robbed = entt::null;
    if (rob && from.body) robbed = at;
    else if (rob)
        if (const std::uint32_t body = c.pool.body_no(npc_handle_id(record_of(owner)));
            body != kPairNobody)
            robbed = static_cast<Entity>(body);
    deed_publish(c.bus, Deed{object, moved, rob ? kVerbRob : kVerbTake}, e, pos, c.tick,
                 rob ? static_cast<std::uint32_t>(taken) : 0u, 0, DeedRefusal::None, robbed);
    return DeedRefusal::None;
}

DeedRefusal give(const DealCtx& c, Entity e, const Holder& own, const Deed& deed) {
    if (deed.slot == 0 || deed.slot > kInvSlots) return DeedRefusal::NoItem;
    ItemSlot& cell = own.bag->slots[deed.slot - 1];
    const ItemId item = cell.item;
    if (!item_valid(item) || cell.count == 0) return DeedRefusal::NoItem;
    if (deed.object.kind == ObjectKind::Bag) {
        if (deed.object.id >= kInvSlots) return DeedRefusal::NoItem;
        const std::uint8_t from = static_cast<std::uint8_t>(deed.slot - 1);
        const std::uint8_t to = static_cast<std::uint8_t>(deed.object.id);
        if (from != to) {
            (void)cell_shift(*own.bag, c.reg.try_get<Equipped>(e), from, to);
            bag_changed(c, e, own);
        }
        deed_publish(c.bus, deed, e, c.reg.get<const Transform>(e).pos, c.tick);
        return DeedRefusal::None;
    }
    const std::uint16_t want =
        deed.amount == 0 || deed.amount > cell.count ? cell.count
                                                     : static_cast<std::uint16_t>(deed.amount);
    vec3 pos = c.reg.get<const Transform>(e).pos;
    std::uint16_t moved = 0;
    std::uint32_t given = 0;
    std::uint8_t flags = 0;
    if (deed.object.kind == ObjectKind::None) {
        const ItemSlot part = stack_part(cell, want);
        if (spawn_pickup(c.reg, c.layer, BodyState{.pos = pos}, part.item, part.count,
                         part.charge, holder_record(c, own)) == entt::null)
            return DeedRefusal::NoRoom;
        stack_drop(cell, want);
        moved = want;
    } else {
        const Entity at = static_cast<Entity>(deed.object.id);
        if (deed.object.kind != ObjectKind::Interactor || at == e || !c.reg.valid(at) ||
            !c.reg.all_of<Transform>(at))
            return DeedRefusal::Dead;
        const Holder to = holder_of(c, at);
        if (to.bag == nullptr) return DeedRefusal::Dead;
        const std::int64_t had = inventory_count(*to.bag, item);
        const std::int64_t held = stack_value(cell);
        moved = cell_move(cell, *to.bag, want);
        if (moved == 0) return DeedRefusal::NoRoom;
        if (to.rec != kInvalidNpc) {
            given = static_cast<std::uint32_t>(held - stack_value(cell));
            flags = kFactKnown;
            (void)pair_give(c.reg, c.pool, {e, own.rec}, {at, to.rec}, given, c.tick);
        }
        pos = c.reg.get<const Transform>(at).pos;
        if (!to.body) {
            // Две початые сливаются в одну: в ящике прибавилось меньше вещей, чем ушло из клетки
            if (container_lock(c.reg, at) == kNoCond)
                publish_item_supply(
                    c.reg, at, item,
                    static_cast<std::int32_t>(inventory_count(*to.bag, item) - had), &c.bus);
            rummage(c, e, holder_sound(c, at, to), pos);
        }
        bag_changed(c, at, to);
    }
    bag_changed(c, e, own);
    deed_publish(c.bus, Deed{item_ref(item), moved, kVerbGive}, e, pos, c.tick, given, flags);
    return DeedRefusal::None;
}

}

DeedRefusal deal(const DealCtx& ctx, Entity e, const Deed& deed) {
    const Holder own = holder_of(ctx, e);
    if (own.bag == nullptr) return DeedRefusal::NoRoom;
    return deed.verb == kVerbTake   ? take(ctx, e, own, deed)
           : deed.verb == kVerbGive ? give(ctx, e, own, deed)
                                    : DeedRefusal::NoRow;
}

}
