#include "game/serve.h"

#include "core/rng.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/ai.h"
#include "game/combat.h"
#include "game/container.h"
#include "game/embody.h"
#include "game/event_bus.h"
#include "game/guide.h"
#include "game/item_table.h"
#include "game/loot.h"
#include "game/needs.h"
#include "game/room_supply.h"
#include "game/deed.h"
#include "sim/controller.h"

namespace giga::game {

namespace {

VerbId window_verb(const ActWindow& w) {
    if (w.durTicks == 0 || w.action >= kActionCount)
        return static_cast<VerbId>(kVerbCount);
    return kActionVerb[w.action];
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
        const bool noCost = consumable_hp_cost(s.item) == 0;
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

// МОЧА — `relief_urine@game/needs.h`: один дом на оба канала облегчения
// (невольный слив клока и осознанное облегчение двери), материя мира.

float flow_total(Registry& reg, const FloorRooms& fr, RoomId room,
                 LayerId layer, VerbId verb) {
    const float body = needs_body_total(verb);
    if (body > 0.0f) return body;
    const std::int32_t pts = place_points(reg, fr, room, layer, verb);
    return pts > 0 ? static_cast<float>(pts) : 0.0f;
}

float flow_effect(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                  LayerId layer, VerbId verb, ItemId item, std::uint32_t ticks,
                  std::uint32_t dur, std::uint32_t done, std::uint64_t lastTick,
                  ServeTick& out) {
    if (ticks == 0 || dur == 0) return 0.0f;
    if (verb == kVerbHeal) {
        if (item == kInvalidItem) return 0.0f;
        const std::int64_t a = item_verbs(item)[kVerbHeal];
        const std::int64_t got = a * done / dur - a * (done - ticks) / dur;
        (void)apply_heal(ctx.reg, ctx.pool, e, static_cast<std::int16_t>(got));
        return 0.0f;
    }
    Needs& n = ctx.pool.needs(id);
    const float share = static_cast<float>(ticks) / static_cast<float>(dur);
    if (item != kInvalidItem) {
        const ConsumeResult res =
            apply_consumable(n, item, ctx.pool.hp(id), share);
        return res.food + res.water + res.sleep;
    }
    const RoomId room = room_at_pos(ctx.fr, pos);
    const float total = flow_total(ctx.reg, ctx.fr, room, layer, verb);
    const SatisfyResult sat = needs_satisfy(n, verb, total * share);
    if (needs_body_total(verb) > 0.0f && !room_offers(ctx.fr, room, verb) &&
        ctx.world != nullptr && ctx.excreted != nullptr) {
        const float p = static_cast<float>(kReliefUrineAtoms) /
                        static_cast<float>(dur);
        for (std::uint32_t i = 0; i < ticks; ++i) {
            const std::uint32_t h = giga::hash2(
                static_cast<std::uint32_t>(entt::to_integral(e)),
                static_cast<std::uint32_t>(lastTick - i));
            if (giga::rand01(h) >= p) continue;
            out.puddles += static_cast<std::uint32_t>(
                relief_urine(*ctx.world, pos, 1, *ctx.excreted));
        }
    }
    return sat.served ? sat.gained : 0.0f;
}

bool body_left(const Registry& reg, Entity e, std::uint64_t tick) {
    switch (decider_of(reg, e)) {
        case Decider::Resident:
            return steer_claimed_by_stronger(reg, e, SteerRank::Errand, tick);
        case Decider::Human: {
            const Controller* c = reg.try_get<Controller>(e);
            return c != nullptr && length(c->wishDir) > kWishMinLen;
        }
        case Decider::Monster:
        case Decider::None:
            return false; // окон деяния у них не бывает (нет `NpcRef`/мёртв)
    }
    return false;
}

float would_gain(const Needs& row, VerbId verb, float amount) {
    Needs probe = row;
    const SatisfyResult s = needs_satisfy(probe, verb, amount);
    return s.served ? s.gained : 0.0f;
}

} // namespace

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
    VerbId best = static_cast<VerbId>(kVerbCount);
    if (!item_valid(item)) return best;
    std::int16_t top = 0;
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        if (kVerbAction[v] >= kActionCount) continue; // утолить деянием нельзя
        const std::int16_t amt = item_verbs(item)[v];
        if (amt <= top) continue; // ничья — младшему глаголу
        top = amt;
        best = static_cast<VerbId>(v);
    }
    return best;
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

    ConsumeResult price{}; // цена предмета целиком — платится здесь, один раз
    NpcHandle whom = kInvalidHandle;
    if (verb == kVerbHeal) {
        if (item == kInvalidItem) return ServeRefusal::NoPlace;
        if (ctx.pool.hp(id) >= ctx.pool.max_hp(id)) return ServeRefusal::Full;
        whom = ctx.pool.handle(id);
    } else if (item != kInvalidItem) {
        Needs probe = row;
        price = apply_consumable(probe, item, ctx.pool.hp(id));
        if (!price.used || price.food + price.water + price.sleep <= 0.0f)
            return ServeRefusal::Full;
    } else {
        if (would_gain(row, verb, kNeedMax) <= 0.0f) return ServeRefusal::Full;
        if (would_gain(row, verb,
                       flow_total(ctx.reg, ctx.fr, room, layer, verb)) <= 0.0f)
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
        if (price.hpCost > 0)
            apply_damage(ctx.reg, ctx.pool, e, price.hpCost, kAttritionChannel,
                         kWorldActor);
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

bool serve_busy(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                LayerId layer, ServeTick& out) {
    Acting* act = ctx.reg.try_get<Acting>(e);
    if (act == nullptr) return false;
    ActWindow& w = act_slot(*act, ActSlot::Body);
    const VerbId mine = window_verb(w);
    if (mine >= kVerbCount) return false; // пустой слот или боевое окно
    const bool wasDone = w.applied != 0;
    const std::uint32_t ticks = acting_take_flow(*act, ActSlot::Body, ctx.tick);
    if (ticks > 0)
        out.reliefSum += flow_effect(ctx, e, id, pos, layer, mine, w.item, ticks,
                                     w.durTicks, w.applyTicks, w.startTick + w.applyTicks,
                                     out);
    if (!wasDone && w.applied != 0) ++out.applied; // окно отдало всё
    if (!act_busy(w, ctx.tick)) return false; // окно закрылось — тело вольно
    ++out.holding;
    return true;
}

bool serve_begin(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                 ServeTick& out) {
    if (const Acting* act = ctx.reg.try_get<Acting>(e);
        act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick))
        return false;

    const RoomId room = room_at_pos(ctx.fr, pos);
    const bool hasRoom = (room != kNoRoom && room <= ctx.fr.features.size());
    std::int32_t carried[kVerbCount];
    carried_offer(ctx.pool.inventory(id), carried);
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

void serve_step(const ServeCtx& ctx, LayerId layer, ServeTick& out) {
    (void)ctx.reg.storage<Dead>();
    auto view = ctx.reg.view<Acting, const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        Acting& act = view.get<Acting>(e);
        ActWindow& w = act_slot(act, ActSlot::Body);
        if (window_verb(w) >= kVerbCount) continue; // не деяние нужды
        if (!act_open(w, ctx.tick)) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!ctx.pool.valid(id)) continue;
        if (body_left(ctx.reg, e, ctx.tick)) {
            if (break_action(act, ActSlot::Body, kBreakLeave, ctx.tick).broken)
                ++out.broke;
            continue;
        }
        // (2)+(3) контакт и «держит ли» — один опрос на тело.
        serve_busy(ctx, e, id, tr.pos, layer, out);
    }
}

} // namespace giga::game
