#include "game/serve.h"

#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/container.h"
#include "game/deed.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/room_supply.h"

namespace giga::game {

namespace {

VerbId window_verb(const ActWindow& w) {
    if (w.durTicks == 0 || w.action >= kActionCount)
        return static_cast<VerbId>(kVerbCount);
    return kActionVerb[w.action];
}

bool item_hurts(ItemId item) {
    for (const EffectId fx : item_effects(item)) {
        const EffectDef& d = kEffectTable[fx];
        if (d.op == EffectOp::Bar && d.quantity == Quantity::Hp && d.value < 0.0f) return true;
    }
    return false;
}

// Ключ 1 — цена HP, безусловно: иначе аргмакс величины покупал бы сытость дефицитным HP
struct Lying {
    Entity box = entt::null;
    int slot = -1;
    ItemId item = kInvalidItem;
    std::int16_t amount = 0;
    bool free = false; // цена HP == 0
};
void best_in_slots(const ItemSlot* slots, int n, VerbId verb, Entity holder,
                   Lying& out) {
    for (int i = 0; i < n; ++i) {
        const ItemSlot& s = slots[i];
        if (s.item == kInvalidItem || s.count == 0) continue;
        if (!item_valid(s.item)) continue;
        const std::int16_t amt = item_verbs(s.item)[verb];
        if (amt <= 0) continue;
        const bool noCost = !item_hurts(s.item);
        if (out.slot >= 0) {
            // КЛЮЧ 1: класс цены решает безусловно.
            if (noCost != out.free) {
                if (!noCost) continue;
            } else if (amt < out.amount ||
                       (amt == out.amount && s.item >= out.item)) {
                continue; // КЛЮЧ 2: величина, ничья — младшему id
            }
        }
        out.box = holder;
        out.slot = i;
        out.item = s.item;
        out.amount = amt;
        out.free = noCost;
    }
}

Lying best_lying(Registry& reg, const FloorRooms& fr, RoomId room, LayerId layer,
                 VerbId verb) {
    Lying out;
    if (verb >= kVerbCount) return out;
    for (auto [e, c, t] : reg.view<Container, const Transform>().each()) {
        if (t.layer != layer || container_lock(reg, e) != kNoCond) continue;
        if (room_at_pos(fr, t.pos) != room) continue;
        best_in_slots(c.inv.slots, kInvSlots, verb, e, out);
    }
    return out;
}

// Вычитается: пикап деянием не изымается, иначе одна брошенная банка кормила бы этаж
std::int32_t pickup_offer(Registry& reg, const FloorRooms& fr, RoomId room,
                          LayerId layer, VerbId verb) {
    std::int32_t sum = 0;
    if (verb >= kVerbCount) return sum;
    for (auto [e, p, t] : reg.view<const Pickup, const Transform>().each()) {
        if (t.layer != layer) continue;
        if (p.item == kInvalidItem || !item_valid(p.item)) continue;
        if (room_at_pos(fr, t.pos) != room) continue;
        sum += static_cast<std::int32_t>(item_verbs(p.item)[verb]) *
               static_cast<std::int32_t>(p.count);
    }
    return sum;
}

int bag_slot_of(const Inventory& inv, ItemId item) {
    for (int i = 0; i < kInvSlots; ++i)
        if (inv.slots[i].item == item && inv.slots[i].count > 0) return i;
    return -1;
}

std::int32_t place_offer(const Room* r, VerbId verb) {
    if (r == nullptr || verb >= kVerbCount) return 0;
    return static_cast<std::int32_t>(r->declared[verb]) + r->supply[verb];
}

std::int32_t place_points(Registry& reg, const FloorRooms& fr, RoomId room,
                          LayerId layer, VerbId verb) {
    if (room == kNoRoom || room > fr.features.size() || verb >= kVerbCount)
        return 0;
    const std::int32_t offer =
        static_cast<std::int32_t>(fr.room_declared(room)[verb]) +
        fr.room_supply(room)[verb];
    return offer - pickup_offer(reg, fr, room, layer, verb);
}

void bag_carried_offer(const Inventory& inv, std::int32_t out[kVerbCount]) {
    for (std::size_t v = 0; v < kVerbCount; ++v) out[v] = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& sl = inv.slots[i];
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item))
            continue;
        for (std::size_t v = 0; v < kVerbCount; ++v) {
            if (kVerbAction[v] >= kActionCount) continue;
            const std::int32_t amt = item_verbs(sl.item)[v];
            if (amt > out[v]) out[v] = amt;
        }
    }
}

float would_gain(const Needs& row, VerbId verb, float amount) {
    Needs probe = row;
    const SatisfyResult s = needs_satisfy(probe, verb, amount);
    return s.served ? s.gained : 0.0f;
}

} // namespace

float serve_flow_total(Registry& reg, const FloorRooms& fr, RoomId room,
                       LayerId layer, VerbId verb) {
    const float body = needs_body_total(verb);
    if (body > 0.0f) return body;
    const std::int32_t pts = place_points(reg, fr, room, layer, verb);
    return pts > 0 ? static_cast<float>(pts) : 0.0f;
}

ServePick serve_pick(const Room& r, const DemandE3 demand[kVerbCount]) {
    std::int32_t offer[kVerbCount];
    for (std::size_t v = 0; v < kVerbCount; ++v)
        offer[v] = place_offer(&r, static_cast<VerbId>(v));
    return serve_pick_offer(offer, demand);
}

ServePick serve_pick_offer(const std::int32_t offerVec[kVerbCount],
                           const DemandE3 demand[kVerbCount]) {
    ServePick out;
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        if (kVerbAction[v] >= kActionCount) continue;
        const std::int32_t offer = offerVec[v];
        const std::int64_t term =
            static_cast<std::int64_t>(demand[v]) * static_cast<std::int64_t>(offer);
        if (term <= out.term) continue; // ничья уходит МЛАДШЕМУ глаголу
        out.term = term;
        out.offer = offer;
        out.verb = static_cast<VerbId>(v);
    }
    return out;
}

const char* serve_refusal_text(ServeRefusal r) {
    switch (r) {
        case ServeRefusal::None: return "";
        case ServeRefusal::Busy: return "ЗАНЯТ";
        case ServeRefusal::NoRow: return "ЭТИМ НЕ УТОЛИТЬ";
        case ServeRefusal::NoItem: return "ПРЕДМЕТА НЕТ";
        case ServeRefusal::Full: return "НЕ ХОЧЕТСЯ";
        case ServeRefusal::NoPlace: return "ЗДЕСЬ НЕЧЕМ";
    }
    return "";
}

VerbId serve_item_verb(ItemId item) {
    const ActionId a = item_action(item);
    return a < kActionCount ? kActionVerb[a] : static_cast<VerbId>(kVerbCount);
}

ServeRefusal serve_start(const ServeCtx& ctx, Entity e, NpcId id,
                         const vec3& pos, VerbId verb, ItemId item,
                         ServeTick& out) {
    if (verb >= kVerbCount || kVerbAction[verb] >= kActionCount)
        return ServeRefusal::NoRow;
    Acting* act = ctx.reg.try_get<Acting>(e);
    if (act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick))
        return ServeRefusal::Busy;

    // СТРОКА НУЖД — ОДНА НА ВСЕХ РЕШАТЕЛЕЙ (`needs_row_for`, [game/needs.h]):
    // проба судит ту же строку, по которой решали «чего я хочу».
    const Needs row = needs_row_for(ctx.pool, id);
    const Transform* tr = ctx.reg.try_get<const Transform>(e);
    const LayerId layer = tr != nullptr ? tr->layer : LayerId{0};
    const RoomId room = room_at_pos(ctx.fr, pos);
    const bool hasRoom = (room != kNoRoom && room <= ctx.fr.features.size());

    Lying lying;
    if (item != kInvalidItem) {
        if (bag_slot_of(ctx.pool.inventory(id), item) < 0)
            return ServeRefusal::NoItem;
        if (serve_item_verb(item) != verb) return ServeRefusal::NoRow;
    } else if (hasRoom) {
        lying = best_lying(ctx.reg, ctx.fr, room, layer, verb);
        if (lying.slot >= 0) item = lying.item;
    }

    NpcHandle whom = kInvalidHandle;
    if (verb == kVerbHeal) {
        if (item == kInvalidItem) return ServeRefusal::NoPlace;
        if (ctx.pool.hp(id) >= ctx.pool.max_hp(id)) return ServeRefusal::Full;
        whom = ctx.pool.handle(id);
    } else if (item != kInvalidItem) {
        if (would_gain(row, verb, static_cast<float>(item_verbs(item)[verb])) <= 0.0f)
            return ServeRefusal::Full;
    } else {
        if (would_gain(row, verb, kNeedMax) <= 0.0f) return ServeRefusal::Full;
        if (would_gain(row, verb,
                       serve_flow_total(ctx.reg, ctx.fr, room, layer, verb)) <= 0.0f)
            return ServeRefusal::NoPlace;
    }

    const ActionId a = kVerbAction[verb];
    if (act == nullptr) act = &ctx.reg.emplace<Acting>(e);
    const ActCarrier carrier{
        .lenMs = item != kInvalidItem ? item_use_ms(item) : 0u, .item = item};
    Inventory& bag = ctx.pool.inventory(id);
    ItemSlot* from = nullptr;
    if (lying.slot >= 0)
        from = &ctx.reg.get<Container>(lying.box).inv.slots[lying.slot];
    else if (item != kInvalidItem)
        from = &bag.slots[bag_slot_of(bag, item)];
    if (!act_start(*act, a, carrier, ctx.tick, ActPurse{.carrier = from, .bag = &bag}))
        return ServeRefusal::Busy;

    if (item != kInvalidItem) {
        if (lying.slot >= 0) {
            publish_item_supply(ctx.reg, lying.box, item, -1, ctx.bus);
            ++out.consumed;
        } else {
            ++out.bag;
        }
        for (const EffectId fx : item_effects(item)) {
            std::int16_t hpDelta = 0;
            if (!effect_land_needs(ctx.reg, ctx.pool, e, id, fx, ctx.tick, &hpDelta))
                continue;
            if (hpDelta > 0) {
                std::int16_t& hp = ctx.pool.hp(id);
                const std::int16_t cap = ctx.pool.max_hp(id);
                if (hp < cap) {
                    const std::int16_t roomHp = static_cast<std::int16_t>(cap - hp);
                    hp = static_cast<std::int16_t>(hp + (hpDelta < roomHp ? hpDelta : roomHp));
                }
            } else if (hpDelta < 0) {
                const std::int16_t dmg = static_cast<std::int16_t>(-hpDelta);
                std::int16_t& hp = ctx.pool.hp(id);
                if (hp > dmg) {
                    hp = static_cast<std::int16_t>(hp - dmg);
                } else if (hp > 0) {
                    const std::int16_t cut = static_cast<std::int16_t>(hp - 1);
                    hp = 1;
                    ctx.pool.needs(id).hpDebt += static_cast<float>(dmg - cut);
                }
            }
        }
        if (ctx.bus != nullptr)
            ctx.bus->publish(EventType::ItemTransferred, id, kInvalidNpc, item_bits(item),
                             ctx.tick);
    }
    if (ctx.bus != nullptr)
        deed_publish(*ctx.bus, verb, e, whom, pos, ctx.tick);
    ++out.began;
    ++out.byVerb[verb];
    return ServeRefusal::None;
}

bool serve_begin(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                 ServeTick& out) {
    if (const Acting* act = ctx.reg.try_get<Acting>(e);
        act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick))
        return false;

    const RoomId room = room_at_pos(ctx.fr, pos);
    const bool hasRoom = (room != kNoRoom && room <= ctx.fr.features.size());
    std::int32_t carried[kVerbCount];
    bag_carried_offer(ctx.pool.inventory(id), carried);
    bool anyCarried = false;
    for (std::size_t v = 0; v < kVerbCount; ++v) anyCarried |= carried[v] > 0;
    if (!hasRoom && !anyCarried) {
        ++out.corridor;
        return false;
    }

    // СТРОКА НУЖД — ОДНА НА ВСЕХ РЕШАТЕЛЕЙ (`needs_row_for`, [game/needs.h]).
    const Needs row = needs_row_for(ctx.pool, id);
    DemandE3 demand[kVerbCount];
    body_demand(row, static_cast<float>(ctx.pool.hp(id)),
                static_cast<float>(ctx.pool.max_hp(id)), demand);

    std::int32_t offer[kVerbCount];
    const auto decl = ctx.fr.room_declared(room);
    const auto sup = ctx.fr.room_supply(room);
    for (std::size_t v = 0; v < kVerbCount; ++v)
        offer[v] = (hasRoom ? (static_cast<std::int32_t>(decl[v]) + sup[v]) : 0) +
                   carried[v];
    const ServePick p = serve_pick_offer(offer, demand);
    if (p.verb >= kVerbCount) {
        ++out.nothing;
        return false;
    }
    ItemId item = kInvalidItem;
    const Transform* tr = ctx.reg.try_get<const Transform>(e);
    const LayerId layer = tr != nullptr ? tr->layer : LayerId{0};
    const bool placeGives =
        hasRoom &&
        (place_points(ctx.reg, ctx.fr, room, layer, p.verb) > 0 ||
         best_lying(ctx.reg, ctx.fr, room, layer, p.verb).slot >= 0);
    if (!placeGives) {
        Lying own;
        best_in_slots(ctx.pool.inventory(id).slots, kInvSlots, p.verb, e, own);
        item = own.item;
    }
    // ОКНО ОТКРЫВАЕТ ОДНА ДВЕРЬ — та же, что у человека.
    if (serve_start(ctx, e, id, pos, p.verb, item, out) !=
        ServeRefusal::None) {
        ++out.nothing;
        return false;
    }
    return true;
}

bool serve_holding(const Registry& reg, Entity e, std::uint64_t tick) {
    const Acting* act = reg.try_get<Acting>(e);
    if (act == nullptr) return false;
    const ActWindow& w = act_slot(*act, ActSlot::Body);
    if (window_verb(w) >= kVerbCount) return false;
    return act_open(w, tick);
}

} // namespace giga::game
