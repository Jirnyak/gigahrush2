#include "game/needs.h"

#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/embody.h"
#include "game/inventory.h"
#include "game/deed.h"
#include "world/destruct.h"
#include "world/materials.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

#include "core/rng.h"

// Uniform [0, 1) from a hash, using the top 24 bits — exactly a float's mantissa,
// so every representable step is reachable and none is reachable twice.
float u01(std::uint32_t h) {
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

float clamp_need(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > kNeedMax) return kNeedMax;
    return v;
}

void digest(float& pending, float& actual, float rate) {
    if (pending <= 0.0f) return;
    const float moved = pending < rate ? pending : rate;
    pending -= moved;
    actual = clamp_need(actual + moved);
}

// Add to a reserve and report what fitted rather than what was offered. This is
// the whole "report what LANDED" rule in three lines.
float top_up(float& bar, float amount) {
    const float before = bar;
    bar = clamp_need(bar + amount);
    return bar - before;
}

} // namespace

Needs needs_roll(std::uint32_t seed) {
    Needs n;
    n.food  = kStartFoodLo  + u01(giga::hash_u32(seed ^ 0x9e3779b9u)) * (kStartFoodHi  - kStartFoodLo);
    n.water = kStartWaterLo + u01(giga::hash_u32(seed ^ 0x85ebca6bu)) * (kStartWaterHi - kStartWaterLo);
    n.sleep = kStartSleepLo + u01(giga::hash_u32(seed ^ 0xc2b2ae35u)) * (kStartSleepHi - kStartSleepLo);
    n.pee   = kStartPeeLo   + u01(giga::hash_u32(seed ^ 0x27d4eb2fu)) * (kStartPeeHi   - kStartPeeLo);
    n.poo   = kStartPooLo   + u01(giga::hash_u32(seed ^ 0x165667b1u)) * (kStartPooHi   - kStartPooLo);
    n.pendingPee = 0.0f;
    n.pendingPoo = 0.0f;
    n.hpDebt = 0.0f;
    n.seeded = 1;
    return n;
}

inline constexpr std::uint32_t kSaltNeedsSubstitute = 0x0a1eed5u;

void needs_new_trip(NpcPool& pool, NpcId id) {
    if (!pool.valid(id)) return;
    pool.needs(id) = needs_roll(giga::hash_u32(id + 1u));
}

Needs needs_row_for(NpcPool& pool, NpcId id) {
    const Needs& row = pool.needs(id);
    if (row.seeded != 0) return row;
    return needs_roll(giga::hash2(id, kSaltNeedsSubstitute));
}

Needs needs_roll_resident(std::uint32_t seed) {
    Needs n = needs_roll(seed);
    const float phase =
        u01(giga::hash_u32(seed ^ 0xd4ec1e5eu)) * kResidentPhaseMaxSec;
    needs_advance(n, phase);
    return n;
}

void needs_advance(Needs& n, float dt, ReliefResult* voided) {
    if (dt <= 0.0f) return;
    n.food  = clamp_need(n.food  - kFoodDrainPerSec  * dt);
    n.water = clamp_need(n.water - kWaterDrainPerSec * dt);
    n.sleep = clamp_need(n.sleep - kSleepDrainPerSec * dt);
    digest(n.pendingPee, n.pee, kPeeDigestPerSec * dt);
    digest(n.pendingPoo, n.poo, kPooDigestPerSec * dt);
    if (n.pee >= kNeedMax) {
        if (voided) voided->pee += n.pee;
        n.pee = 0.0f;
    }
    if (n.poo >= kNeedMax) {
        if (voided) voided->poo += n.poo;
        n.poo = 0.0f;
    }
}

std::uint8_t needs_failed_mask(const Needs& n) {
    std::uint8_t m = 0;
    if (n.food  <= 0.0f)     m |= NeedFood;
    if (n.water <= 0.0f)     m |= NeedWater;
    if (n.sleep <= 0.0f)     m |= NeedSleep;   // reported, but costs 0 HP/s
    if (n.pee   >= kNeedMax) m |= NeedPee;
    if (n.poo   >= kNeedMax) m |= NeedPoo;
    return m;
}

std::uint8_t needs_warn_mask(const Needs& n) {
    std::uint8_t m = 0;
    if (n.food  < kFoodWarnAt)  m |= NeedFood;
    if (n.water < kWaterWarnAt) m |= NeedWater;
    if (n.sleep < kSleepWarnAt) m |= NeedSleep;
    if (n.pee   > kPeeWarnAt)   m |= NeedPee;
    if (n.poo   > kPooWarnAt)   m |= NeedPoo;
    return m;
}

float needs_hp_rate(const Needs& n) {
    const std::uint8_t f = needs_failed_mask(n);
    float rate = 0.0f;
    if (f & NeedFood)  rate += kHungerHpPerSec;
    if (f & NeedWater) rate += kDehydrationHpPerSec;
    return rate;
}

float needs_seconds_to_damage(const Needs& n) {
    if (needs_hp_rate(n) > 0.0f) return 0.0f;

    float soonest = n.food / kFoodDrainPerSec;
    const float water = n.water / kWaterDrainPerSec;
    if (water < soonest) soonest = water;

    // Давления к урону больше не ведут (кап сливается клоком) — часами
    // повреждения они быть перестали; предупреждение живёт в warn_mask.
    return soonest;
}

float needs_speed_scale(const Needs& n) {
    float scale = 1.0f;
    if (n.sleep < kSleepExhaustedAt) scale *= kSleepExhaustedSpeedScale; // 0.5f exhaustion penalty
    if (n.food <= 0.0f)              scale *= 0.75f; // 25% starvation penalty
    if (n.water <= 0.0f)             scale *= 0.65f; // 35% dehydration penalty
    return scale;
}

int relief_urine(World& w, const vec3& pos, int count,
                 std::vector<std::uint32_t>& cells) {
    return pour_matter(w, pos, kMatUrine, count, cells);
}

NeedsTick needs_step(Registry& reg, NpcPool& pool, LayerId layer, float dt,
                     AiMemory* mem, double now, EventBus* bus,
                     std::uint64_t tick, World* world,
                     std::vector<std::uint32_t>* excreted) {
    NeedsTick out;
    if (dt <= 0.0f) return out;

    (void)reg.storage<Dead>();
    auto view = reg.view<const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) continue;

        const bool camera = reg.all_of<CameraTag>(e);
        Needs& n = pool.needs(id);
        if (n.seeded == 0) n = needs_roll_resident(giga::hash_u32(id + 1u));

        ReliefResult voided;
        needs_advance(n, dt, &voided);
        if (bus != nullptr && (voided.pee > 0.0f || voided.poo > 0.0f))
            deed_publish(*bus, kVerbToilet, e, kInvalidNpc, tr.pos, tick);
        if (voided.pee > 0.0f && world != nullptr && excreted != nullptr)
            out.puddles += static_cast<std::uint32_t>(
                relief_urine(*world, tr.pos, kReliefUrineAtoms, *excreted));
        ++out.bodies;

        // До выхода по rate <= 0: в лазарете лечится и тот, у кого ни одна нужда не провалена
        if (n.hpBank >= 1.0f) {
            const float whole = std::floor(n.hpBank);
            n.hpBank -= whole;
            std::int16_t& hp = pool.hp(id);
            const std::int16_t maxHp = pool.max_hp(id);
            const float room = static_cast<float>(maxHp - hp);
            const std::int16_t gain =
                static_cast<std::int16_t>(whole < room ? whole : room);
            if (gain > 0) hp = static_cast<std::int16_t>(hp + gain);
        }

        if (camera) {
            out.ticked = true;
            out.failed = needs_failed_mask(n);
            out.warned = needs_warn_mask(n);
            out.speedScale = needs_speed_scale(n);
            out.secondsToDamage = needs_seconds_to_damage(n);
        }

        const float rate = needs_hp_rate(n);
        if (rate <= 0.0f) continue;

        n.hpDebt += rate * dt;
        if (n.hpDebt < 1.0f) continue;

        float whole = std::floor(n.hpDebt);
        n.hpDebt -= whole;
        if (whole > 32767.0f) whole = 32767.0f; // a catch-up dt cannot overflow int16

        const DamageResult r = apply_damage(reg, pool, e,
                                            static_cast<std::int16_t>(whole),
                                            kAttritionChannel, kWorldActor);
        if (camera) {
            out.hpLost = r.applied;
            out.lethal = r.lethal;
        } else if (r.lethal) {
            ++out.crowdKilled;
        }
    }
    return out;
}

bool item_feeds(ItemId id) {
    if (!item_valid(id)) return false;
    switch (static_cast<UseEffect>(item_def(id).useEffect)) {
        case UseEffect::Feed:
        case UseEffect::FeedRisky:
        case UseEffect::FeedPsi:
            return true;
        default:
            return false;
    }
}

bool item_hydrates(ItemId id) {
    if (!item_valid(id)) return false;
    switch (static_cast<UseEffect>(item_def(id).useEffect)) {
        case UseEffect::Drink:
        case UseEffect::DrinkStim:
            return true;
        default:
            return false;
    }
}

std::int16_t consumable_hp_cost(ItemId id) {
    if (!item_valid(id)) return 0;
    switch (static_cast<UseEffect>(item_def(id).useEffect)) {
        case UseEffect::FeedRisky:     return kRiskyFeedHpCost;
        case UseEffect::SleepingPills: return kSleepingPillsHpCost;
        default:                       return 0;
    }
}

ConsumeResult apply_consumable(Needs& n, ItemId item, std::int16_t hp,
                               float share) {
    ConsumeResult out;
    if (!item_valid(item)) return out;
    if (share <= 0.0f) return out;
    if (share > 1.0f) share = 1.0f;

    const UseEffect eff = static_cast<UseEffect>(item_def(item).useEffect);
    const float a = static_cast<float>(item_def(item).useA) * share;
    if (a <= 0.0f) return out;   // nothing to give; `used` stays false

    float pooShare = 0.0f;
    float peeShare = 0.0f;
    const std::int16_t cost = consumable_hp_cost(item);

    switch (eff) {
        case UseEffect::Feed:
            out.food = top_up(n.food, a);
            pooShare = kFeedPooShare;
            peeShare = kFeedPeeShare;
            break;

        case UseEffect::FeedPsi:
            out.food = top_up(n.food, a);
            pooShare = kFeedPooShare;
            peeShare = kFeedPeeShare;
            break;

        case UseEffect::FeedRisky:
            out.food = top_up(n.food, a);
            pooShare = kRiskyPooShare;
            peeShare = kRiskyPeeShare;
            break;

        case UseEffect::Drink:
            out.water = top_up(n.water, a);
            peeShare = kDrinkPeeShare;
            break;

        case UseEffect::DrinkStim:
            out.water = top_up(n.water, a);
            out.sleep = top_up(n.sleep, kDrinkStimSleepBonus * share);
            peeShare = kDrinkPeeShare;
            break;

        case UseEffect::SleepingPills:
            out.sleep = top_up(n.sleep, a);
            n.water = clamp_need(n.water - kSleepingPillsWaterCost * share);
            n.food  = clamp_need(n.food  - kSleepingPillsFoodCost * share);
            break;

        default:
            return out;   // not a needs consumable at all
    }

    // Pressure is queued from the LABEL, not from what fitted — see the header.
    out.pooQueued = a * pooShare;
    out.peeQueued = a * peeShare;
    n.pendingPoo += out.pooQueued;
    n.pendingPee += out.peeQueued;

    // Bad food never kills: the reference floors it at 1 HP (`items.ts:33`). Clamp
    // the reported cost so the caller's `apply_damage` cannot be lethal either.
    if (cost > 0) {
        const std::int16_t survivable = static_cast<std::int16_t>(hp > 1 ? hp - 1 : 0);
        out.hpCost = cost < survivable ? cost : survivable;
    }

    out.item = item;
    out.used = true;
    return out;
}

ReliefResult relieve_needs(Needs& n, float peeAmount, float pooAmount) {
    ReliefResult out;
    if (peeAmount > 0.0f) {
        const float before = n.pee;
        n.pee = clamp_need(n.pee - peeAmount);
        out.pee = before - n.pee;
    }
    if (pooAmount > 0.0f) {
        const float before = n.poo;
        n.poo = clamp_need(n.poo - pooAmount);
        out.poo = before - n.poo;
    }
    return out;
}

float needs_body_total(VerbId verb) {
    // Один switch «глагол → бар» живёт в `needs_satisfy`; этот — его вопрос
    // «чей объём»: у запасов объём даёт МЕСТО или предмет, у облегчения — ТЕЛО.
    return verb == kVerbToilet ? kNeedMax : 0.0f;
}

SatisfyResult needs_satisfy(Needs& n, VerbId verb, float amount) {
    SatisfyResult out;
    const auto fill = [&](float& bar) {
        if (amount <= 0.0f) return false;
        out.gained = top_up(bar, amount);
        out.served = true;
        return true;
    };
    switch (verb) {
        case kVerbSleep:
            fill(n.sleep);
            break;
        case kVerbEat:
            if (!fill(n.food)) break;
            // Что входит — то выходит: доли те же, что у предмета, и от
            // ЗАЯВЛЕННОЙ величины (см. шапку в [needs.h]).
            n.pendingPoo += amount * kFeedPooShare;
            n.pendingPee += amount * kFeedPeeShare;
            out.pooQueued = amount * kFeedPooShare;
            out.peeQueued = amount * kFeedPeeShare;
            break;
        case kVerbDrink:
            if (!fill(n.water)) break;
            n.pendingPee += amount * kDrinkPeeShare;
            out.peeQueued = amount * kDrinkPeeShare;
            break;
        case kVerbToilet: {
            if (amount <= 0.0f) break;
            const ReliefResult r = relieve_needs(n, amount, amount);
            out.gained = r.pee + r.poo;
            out.relievedPee = r.pee;
            // «Нечего снимать» — тоже отказ значением: пустое тело не
            // облегчается, и вызывающий не начнёт деяния, которое ничего не даст.
            out.served = out.gained > 0.0f;
            break;
        }
        default:
            break; // глагол не про клок нужд — served остаётся false
    }
    return out;
}

} // namespace giga::game
