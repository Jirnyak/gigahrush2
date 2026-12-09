#include "game/needs.h"

#include <cmath>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/effect.h"
#include "game/rpg.h"
#include "game/embody.h"
#include "game/inventory.h"
#include "game/deed.h"
#include "world/destruct.h"
#include "world/materials.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr std::uint32_t kSaltNeedsSubstitute = 0x0a1eed5u;

// Top 24 bits match float's mantissa so every representable step is reachable once.
float u01(std::uint32_t h) {
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

float clamp_need(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > kNeedMax) return kNeedMax;
    return v;
}

float spend(float& bar, float amount) {
    const float before = bar;
    bar = clamp_need(bar - amount);
    return before - bar;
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
    n.hpDebt = 0.0f;
    n.seeded = 1;
    return n;
}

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
    // фаза разносит по суткам только запасы: давления катятся своим разбросом, а не фиктивной тратой
    n.food = clamp_need(n.food - kFoodDrainPerSec * phase);
    n.water = clamp_need(n.water - kWaterDrainPerSec * phase);
    n.sleep = clamp_need(n.sleep - kSleepDrainPerSec * phase);
    return n;
}

float body_upkeep(const Registry& reg, Entity e, std::uint64_t tick) {
    const RpgStats* rs = reg.try_get<const RpgStats>(e);
    const float sheet = rs != nullptr ? sheet_quantity(*rs, Quantity::Upkeep) : 1.0f;
    return sheet * body_quantity(reg, e, Quantity::Upkeep, tick);
}

void needs_advance(Needs& n, float dt, const NeedsFlow& flow, ReliefResult* voided) {
    if (dt <= 0.0f) return;
    const float eat = kFoodDrainPerSec * flow.upkeep * dt;
    const float drink =
        kWaterDrainPerSec * flow.upkeep * (1.0f + kRunWaterGain * flow.run) * dt;
    const float ate = spend(n.food, eat);
    const float drank = spend(n.water, drink);
    n.poo = clamp_need(n.poo + ate);
    n.pee = clamp_need(n.pee + drank);
    n.hpDebt += (eat - ate) + (drink - drank);
    n.sleep = clamp_need(n.sleep - kSleepDrainPerSec *
                                       (1.0f + kOverloadSleepGain * flow.overload) * dt);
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
    if (n.sleep <= 0.0f)     m |= NeedSleep;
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

float needs_hp_rate(const Needs& n, float upkeep) {
    float rate = 0.0f;
    if (n.food <= 0.0f) rate += kFoodDrainPerSec * upkeep;
    if (n.water <= 0.0f) rate += kWaterDrainPerSec * upkeep;
    return rate;
}

float needs_seconds_to_damage(const Needs& n, float upkeep) {
    if (needs_hp_rate(n, upkeep) > 0.0f) return 0.0f;

    float soonest = n.food / (kFoodDrainPerSec * upkeep);
    const float water = n.water / (kWaterDrainPerSec * upkeep);
    if (water < soonest) soonest = water;
    return soonest;
}

float needs_speed_scale(const Needs& n) {
    return n.sleep <= 0.0f ? kSleepExhaustedSpeedScale : 1.0f;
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
        const float upkeep = body_upkeep(reg, e, tick);
        const Exertion* ex = reg.try_get<const Exertion>(e);
        needs_advance(n, dt,
                      NeedsFlow{upkeep, ex != nullptr ? ex->run : 0.0f,
                                ex != nullptr ? ex->overload : 0.0f},
                      &voided);
        if (bus != nullptr && (voided.pee > 0.0f || voided.poo > 0.0f))
            deed_publish(*bus, kVerbToilet, e, kInvalidHandle, tr.pos, tick);
        if (voided.pee > 0.0f && world != nullptr && excreted != nullptr)
            out.puddles += static_cast<std::uint32_t>(
                relief_urine(*world, tr.pos, kReliefUrineAtoms, *excreted));
        ++out.bodies;

        if (camera) {
            out.ticked = true;
            out.failed = needs_failed_mask(n);
            out.warned = needs_warn_mask(n);
            out.speedScale = needs_speed_scale(n);
            out.secondsToDamage = needs_seconds_to_damage(n, upkeep);
        }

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

bool effect_land(Registry& reg, NpcPool& pool, Entity e, NpcId id, EffectId fx,
                 std::uint64_t tick) {
    if (fx >= kEffectCount) return false;
    const EffectDef& d = kEffectTable[fx];
    if (d.op != EffectOp::Bar) return effect_apply(reg, e, fx, tick);
    if (!pool.valid(id) || !pool.alive(id)) return false;
    Needs& n = pool.needs(id);
    switch (d.quantity) {
        case Quantity::Hp: {
            const auto v = static_cast<std::int16_t>(d.value);
            if (v < 0)
                apply_damage(reg, pool, e, static_cast<std::int16_t>(-v), kAttritionChannel,
                             kWorldActor);
            else
                apply_heal(reg, pool, e, v);
            return true;
        }
        case Quantity::Food:
            n.food = clamp_need(n.food + d.value);
            return true;
        case Quantity::Water:
            n.water = clamp_need(n.water + d.value);
            return true;
        case Quantity::Sleep:
            n.sleep = clamp_need(n.sleep + d.value);
            return true;
        case Quantity::Psi: {
            RpgStats* rs = reg.try_get<RpgStats>(e);
            psi_add(rs != nullptr ? *rs : pool.rpg(id), static_cast<int>(d.value));
            return true;
        }
        case Quantity::Speed:
        case Quantity::Spread:
        case Quantity::Hpmax:
        case Quantity::Psimax:
        case Quantity::Melee:
        case Quantity::Cooldown:
        case Quantity::Heavycooldown:
        case Quantity::Force:
        case Quantity::Carry:
        case Quantity::Xp:
        case Quantity::Upkeep:
        case Quantity::Count:
            return false;
    }
    return false;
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
            fill(n.food);
            break;
        case kVerbDrink:
            fill(n.water);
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
            break;
    }
    return out;
}

} // namespace giga::game
