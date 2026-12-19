#include "game/needs.h"

#include "core/rng.h"
#include "game/effect.h"
#include "game/rpg.h"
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

// Фикспоинт ([npcs.md]): бар живёт в u16 0..65535 (65535 = 100% = kNeedMax);
// конверсии — внутри NeedsBar ([npc_pool.h])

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

NeedsFloat needs_unpack(const Needs& n) {
    NeedsFloat v;
    v.food = n.food;
    v.water = n.water;
    v.sleep = n.sleep;
    v.pee = n.pee;
    v.poo = n.poo;
    v.hpDebt = n.hpDebt;
    v.seeded = n.seeded;
    return v;
}

void needs_pack(Needs& n, const NeedsFloat& v, std::uint32_t salt) {
    // Кламп на границе: целые бары всегда 0..100% (и hpDebt — тоже доля).
    // Соль на бар: один и тот же тик даёт каждому бару свой dither-ключ
    n.food = NeedsBar{}.assign(clamp_need(v.food), salt);
    n.water = NeedsBar{}.assign(clamp_need(v.water), salt ^ 0x9E3779B9u);
    n.sleep = NeedsBar{}.assign(clamp_need(v.sleep), salt ^ 0x85EBCA6Bu);
    n.pee = NeedsBar{}.assign(clamp_need(v.pee), salt ^ 0xC2B2AE35u);
    n.poo = NeedsBar{}.assign(clamp_need(v.poo), salt ^ 0x27D4EB2Fu);
    n.hpDebt = NeedsBar{}.assign(clamp_need(v.hpDebt), salt ^ 0x165667B1u);
    n.seeded = v.seeded;
}

float needs_band(const Needs& n, int band) {
    switch (band) {
        case 0: return n.food;
        case 1: return n.water;
        case 2: return n.sleep;
        case 3: return n.pee;
        case 4: return n.poo;
        default: return 0.0f;
    }
}

void needs_set_band(Needs& n, int band, float v) {
    switch (band) {
        case 0: n.food = clamp_need(v); break;
        case 1: n.water = clamp_need(v); break;
        case 2: n.sleep = clamp_need(v); break;
        case 3: n.pee = clamp_need(v); break;
        case 4: n.poo = clamp_need(v); break;
        default: break;
    }
}

static Needs needs_roll(std::uint32_t seed) {
    NeedsFloat v;
    v.seeded = 1;
    v.food  = kStartFoodLo  + u01(giga::hash_u32(seed ^ 0x9e3779b9u)) * (kStartFoodHi  - kStartFoodLo);
    v.water = kStartWaterLo + u01(giga::hash_u32(seed ^ 0x85ebca6bu)) * (kStartWaterHi - kStartWaterLo);
    v.sleep = kStartSleepLo + u01(giga::hash_u32(seed ^ 0xc2b2ae35u)) * (kStartSleepHi - kStartSleepLo);
    v.pee   = kStartPeeLo   + u01(giga::hash_u32(seed ^ 0x27d4eb2fu)) * (kStartPeeHi   - kStartPeeLo);
    v.poo   = kStartPooLo   + u01(giga::hash_u32(seed ^ 0x165667b1u)) * (kStartPooHi   - kStartPooLo);
    v.hpDebt = 0.0f;
    Needs n;
    needs_pack(n, v);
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
    NeedsFloat v = needs_unpack(n);
    v.food = clamp_need(v.food - kFoodDrainPerSec * phase);
    v.water = clamp_need(v.water - kWaterDrainPerSec * phase);
    v.sleep = clamp_need(v.sleep - kSleepDrainPerSec * phase);
    needs_pack(n, v);
    return n;
}

float body_upkeep(const Registry& reg, Entity e, std::uint64_t tick) {
    return body_quantity(reg, e, Quantity::Upkeep, tick);
}

void body_ceilings(Registry& reg, NpcPool& pool, Entity e, NpcId id, std::uint64_t tick) {
    RpgStats* rs = reg.try_get<RpgStats>(e);
    if (rs == nullptr || !pool.valid(id)) return;
    // Эффект body-потолка ушёл вместе с колонкой maxHp_: максимум вычисляется на чтении из rpg_.
    // Инвариант hp ≤ max держим тем же клампом, но уже от листа.
    if (pool.hp(id) > pool.max_hp(id)) pool.hp(id) = pool.max_hp(id);
    const std::uint16_t psiCap = body_max_psi(reg, e, tick);
    if (rs->psi > psiCap) rs->psi = psiCap;
}

void needs_advance(Needs& n, float dt, const NeedsFlow& flow, ReliefResult* voided,
                   std::uint64_t tick) {
    if (dt <= 0.0f) return;
    NeedsFloat v = needs_unpack(n);
    const float eat = kFoodDrainPerSec * flow.upkeep * dt;
    const float drink =
        kWaterDrainPerSec * flow.upkeep * (1.0f + kRunWaterGain * flow.run) * dt;
    const float ate = spend(v.food, eat);
    const float drank = spend(v.water, drink);
    v.poo = clamp_need(v.poo + ate);
    v.pee = clamp_need(v.pee + drank);
    // hpDebt — доля 0..100%: кламп не даёт накопить больше одного целого урона
    v.hpDebt = clamp_need(v.hpDebt + (eat - ate) + (drink - drank));
    v.sleep = clamp_need(v.sleep - kSleepDrainPerSec *
                                   (1.0f + kOverloadSleepGain * flow.overload) * dt);
    if (v.pee >= kNeedMax) {
        if (voided) voided->pee += v.pee;
        v.pee = 0.0f;
    }
    if (v.poo >= kNeedMax) {
        if (voided) voided->poo += v.poo;
        v.poo = 0.0f;
    }
    needs_pack(n, v, static_cast<std::uint32_t>(tick));
}

std::uint8_t needs_failed_mask(const Needs& n) {
    const NeedsFloat v = needs_unpack(n);
    std::uint8_t m = 0;
    if (v.food  <= 0.0f)     m |= NeedFood;
    if (v.water <= 0.0f)     m |= NeedWater;
    if (v.sleep <= 0.0f)     m |= NeedSleep;
    if (v.pee   >= kNeedMax) m |= NeedPee;
    if (v.poo   >= kNeedMax) m |= NeedPoo;
    return m;
}

std::uint8_t needs_warn_mask(const Needs& n) {
    const NeedsFloat v = needs_unpack(n);
    std::uint8_t m = 0;
    if (v.food  < kFoodWarnAt)  m |= NeedFood;
    if (v.water < kWaterWarnAt) m |= NeedWater;
    if (v.sleep < kSleepWarnAt) m |= NeedSleep;
    if (v.pee   > kPeeWarnAt)   m |= NeedPee;
    if (v.poo   > kPooWarnAt)   m |= NeedPoo;
    return m;
}

static float needs_hp_rate(const Needs& n, float upkeep) {
    const NeedsFloat v = needs_unpack(n);
    float rate = 0.0f;
    if (v.food <= 0.0f) rate += kFoodDrainPerSec * upkeep;
    if (v.water <= 0.0f) rate += kWaterDrainPerSec * upkeep;
    return rate;
}

float needs_seconds_to_damage(const Needs& n, float upkeep) {
    if (needs_hp_rate(n, upkeep) > 0.0f) return 0.0f;
    const NeedsFloat v = needs_unpack(n);

    float soonest = v.food / (kFoodDrainPerSec * upkeep);
    const float water = v.water / (kWaterDrainPerSec * upkeep);
    if (water < soonest) soonest = water;
    return soonest;
}

float needs_speed_scale(const Needs& n) {
    return needs_unpack(n).sleep <= 0.0f ? kSleepExhaustedSpeedScale : 1.0f;
}
int relief_urine(World& w, const vec3& pos, int count,
                 std::vector<std::uint32_t>& cells) {
    return pour_matter(w, pos, material_row("urine"), count, cells);
}

bool effect_land_needs(Registry& reg, NpcPool& pool, Entity e, NpcId id,
                       EffectId fx, std::uint64_t tick,
                       std::int16_t* hpDeltaOut) {
    if (hpDeltaOut != nullptr) *hpDeltaOut = 0;
    if (fx >= kEffectCount) return false;
    const EffectDef& d = kEffectTable[fx];
    if (d.op != EffectOp::Bar) return effect_apply(reg, e, fx, tick);
    if (!pool.valid(id) || !pool.alive(id)) return false;
    Needs& n = pool.needs(id);
    switch (d.quantity) {
        case Quantity::Hp:
            if (hpDeltaOut != nullptr)
                *hpDeltaOut = static_cast<std::int16_t>(d.value);
            return true;
        case Quantity::Food: {
            NeedsFloat v = needs_unpack(n);
            v.food = clamp_need(v.food + d.value);
            needs_pack(n, v);
            return true;
        }
        case Quantity::Water: {
            NeedsFloat v = needs_unpack(n);
            v.water = clamp_need(v.water + d.value);
            needs_pack(n, v);
            return true;
        }
        case Quantity::Sleep: {
            NeedsFloat v = needs_unpack(n);
            v.sleep = clamp_need(v.sleep + d.value);
            needs_pack(n, v);
            return true;
        }
        case Quantity::Psi: {
            RpgStats* rs = reg.try_get<RpgStats>(e);
            if (rs != nullptr)
                psi_add(*rs, static_cast<int>(d.value), body_max_psi(reg, e, tick));
            else
                psi_add(pool.rpg(id), static_cast<int>(d.value), max_psi(pool.rpg(id)));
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
        case Quantity::SightRange:
        case Quantity::SightFov:
        case Quantity::Hearing:
        case Quantity::Visibility:
        case Quantity::Noise:
        case Quantity::Str:
        case Quantity::Agi:
        case Quantity::Int:
        case Quantity::Cha:
        case Quantity::Wil:
        case Quantity::End:
        case Quantity::Vit:
        case Quantity::Spd:
        case Quantity::Count:
            return false;
    }
    return false;
}

static ReliefResult relieve_needs(Needs& n, float peeAmount, float pooAmount) {
    ReliefResult out;
    NeedsFloat v = needs_unpack(n);
    if (peeAmount > 0.0f) {
        const float before = v.pee;
        v.pee = clamp_need(v.pee - peeAmount);
        out.pee = before - v.pee;
    }
    if (pooAmount > 0.0f) {
        const float before = v.poo;
        v.poo = clamp_need(v.poo - pooAmount);
        out.poo = before - v.poo;
    }
    needs_pack(n, v);
    return out;
}

float needs_body_total(VerbId verb) {
    // Один switch «глагол → бар» живёт в `needs_satisfy`; этот — его вопрос
    // «чей объём»: у запасов объём даёт МЕСТО или предмет, у облегчения — ТЕЛО.
    return verb == kVerbToilet ? kNeedMax : 0.0f;
}

SatisfyResult needs_satisfy(Needs& n, VerbId verb, float amount) {
    SatisfyResult out;
    NeedsFloat v = needs_unpack(n);
    const auto fill = [&](float& bar) {
        if (amount <= 0.0f) return false;
        out.gained = top_up(bar, amount);
        out.served = true;
        return true;
    };
    switch (verb) {
        case kVerbSleep:
            fill(v.sleep);
            break;
        case kVerbEat:
            fill(v.food);
            break;
        case kVerbDrink:
            fill(v.water);
            break;
        case kVerbToilet: {
            if (amount <= 0.0f) return out;
            const ReliefResult r = relieve_needs(n, amount, amount);
            out.gained = r.pee + r.poo;
            out.relievedPee = r.pee;
            // «Нечего снимать» — тоже отказ значением: пустое тело не
            // облегчается, и вызывающий не начнёт деяния, которое ничего не даст.
            out.served = out.gained > 0.0f;
            return out;
        }
        default:
            break;
    }
    needs_pack(n, v);
    return out;
}

} // namespace giga::game
