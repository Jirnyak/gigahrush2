#include "game/serve.h"

#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/container.h"
#include "game/deed.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/needs_step.h"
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
    // цена HP == 0
    bool free = false;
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
            if (noCost != out.free) {
                if (!noCost) continue;
            } else if (amt < out.amount ||
                       (amt == out.amount && s.item >= out.item)) {
                // КЛЮЧ 2: величина, ничья — младшему id
                continue;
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
    for (auto [e, c, t] : reg.view<const Container, const Transform>().each()) {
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

std::int32_t place_points(Registry& reg, const FloorRooms& fr, RoomId room,
                          LayerId layer, VerbId verb) {
    if (room == kNoRoom || room > fr.features.size() || verb >= kVerbCount)
        return 0;
    const std::int32_t offer =
        static_cast<std::int32_t>(fr.room_declared(room)[verb]) +
        fr.room_supply(room)[verb];
    return offer - pickup_offer(reg, fr, room, layer, verb);
}

float would_gain(const Needs& row, VerbId verb, float amount) {
    Needs probe = row;
    const SatisfyResult s = needs_satisfy(probe, verb, amount);
    return s.served ? s.gained : 0.0f;
}

struct ServePick {
    VerbId verb = static_cast<VerbId>(kVerbCount);
    // declared + supply по этому глаголу, очки
    std::int32_t offer = 0;
    // спрос × предложение — слагаемое ТОЙ ЖЕ суммы
    std::int64_t term = 0;
};

}

float serve_flow_total(Registry& reg, const FloorRooms& fr, RoomId room,
                       LayerId layer, VerbId verb) {
    const float body = needs_body_total(verb);
    if (body > 0.0f) return body;
    const std::int32_t pts = place_points(reg, fr, room, layer, verb);
    return pts > 0 ? static_cast<float>(pts) : 0.0f;
}

static ServePick serve_pick_offer(const std::int32_t offerVec[kVerbCount],
                           const DemandE3 demand[kVerbCount]) {
    ServePick out;
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        if (kVerbAction[v] >= kActionCount) continue;
        const std::int32_t offer = offerVec[v];
        const std::int64_t term =
            static_cast<std::int64_t>(demand[v]) * static_cast<std::int64_t>(offer);
        // ничья уходит МЛАДШЕМУ глаголу
        if (term <= out.term) continue;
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

namespace {

struct ServePlan {
    Lying lying;
    ItemSlot* from = nullptr;
    ItemId item = kInvalidItem;
    NpcHandle whom = kInvalidHandle;
    ActionId action = static_cast<ActionId>(kActionCount);
};

// Суд без записи: отказов у начала деяния ровно столько же, поэтому выбор и исполнение судят одно
ServeRefusal serve_judge(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos, VerbId verb,
                         ItemId item, ActionId namedAct, ServePlan& plan) {
    if (verb >= kVerbCount) return ServeRefusal::NoRow;
    const ActionId a = namedAct < kActionCount ? namedAct : kVerbAction[verb];
    if (a >= kActionCount || (namedAct < kActionCount && kActionVerb[a] != verb))
        return ServeRefusal::NoRow;
    const Acting* act = ctx.reg.try_get<const Acting>(e);
    if (act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick))
        return ServeRefusal::Busy;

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

    Inventory& bag = ctx.pool.inventory(id);
    ItemSlot* from = nullptr;
    if (lying.slot >= 0)
        from = &ctx.reg.get<Container>(lying.box).inv.slots[lying.slot];
    else if (item != kInvalidItem)
        from = &bag.slots[bag_slot_of(bag, item)];
    const ActCarrier carrier{
        .lenMs = item != kInvalidItem ? item_use_ms(item) : 0u, .item = item};
    if (act != nullptr && act_open(act_slot(*act, act_slot_of(a, carrier.right)), ctx.tick))
        return ServeRefusal::Busy;
    if (!act_can_pay(a, carrier, ActPurse{.carrier = from, .bag = &bag}))
        return ServeRefusal::Busy;
    plan = ServePlan{lying, from, item, whom, a};
    return ServeRefusal::None;
}

}

ServeRefusal serve_start(const ServeCtx& ctx, Entity e, NpcId id,
                         const vec3& pos, VerbId verb, ItemId named,
                         ServeTick& out, const ActionId namedAct) {
    ServePlan plan;
    if (const ServeRefusal no = serve_judge(ctx, e, id, pos, verb, named, namedAct, plan);
        no != ServeRefusal::None)
        return no;
    const ItemId item = plan.item;
    const ActCarrier carrier{
        .lenMs = item != kInvalidItem ? item_use_ms(item) : 0u, .item = item};
    if (!act_start(ctx.reg.get_or_emplace<Acting>(e), plan.action, carrier, ctx.tick,
                   ActPurse{.carrier = plan.from, .bag = &ctx.pool.inventory(id)}))
        return ServeRefusal::Busy;

    if (item != kInvalidItem) {
        if (plan.lying.slot >= 0) {
            publish_item_supply(ctx.reg, plan.lying.box, item, -1, ctx.bus);
            ++out.consumed;
        } else {
            ++out.bag;
        }
        for (const EffectId fx : item_effects(item))
            (void)effect_land(ctx.reg, ctx.pool, e, id, fx, ctx.tick);
    }
    if (ctx.bus != nullptr)
        deed_publish(*ctx.bus, Deed{record_ref(plan.whom), 0, verb}, e, pos, ctx.tick);
    ++out.began;
    ++out.byVerb[verb];
    return ServeRefusal::None;
}

Deed serve_pick(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos, ServeTick& out) {
    if (const Acting* act = ctx.reg.try_get<const Acting>(e);
        act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick))
        return Deed{};

    const RoomId room = room_at_pos(ctx.fr, pos);
    const bool hasRoom = (room != kNoRoom && room <= ctx.fr.features.size());
    std::int32_t carried[kVerbCount];
    carried_offer(ctx.pool.inventory(id), carried);
    bool anyCarried = false;
    for (std::size_t v = 0; v < kVerbCount; ++v) anyCarried |= carried[v] > 0;
    if (!hasRoom && !anyCarried) {
        ++out.corridor;
        return Deed{};
    }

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
        return Deed{};
    }
    Deed deed;
    deed.verb = p.verb;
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
        if (own.slot >= 0) deed.object = bag_ref(static_cast<std::uint32_t>(own.slot));
    }
    ServePlan plan;
    if (serve_judge(ctx, e, id, pos, p.verb, item, static_cast<ActionId>(kActionCount), plan) !=
        ServeRefusal::None) {
        ++out.nothing;
        return Deed{};
    }
    return deed;
}

bool serve_holding(const Registry& reg, Entity e, std::uint64_t tick) {
    const Acting* act = reg.try_get<Acting>(e);
    if (act == nullptr) return false;
    const ActWindow& w = act_slot(*act, ActSlot::Body);
    if (window_verb(w) >= kVerbCount) return false;
    return act_open(w, tick);
}

}
