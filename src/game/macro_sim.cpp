#include "game/macro_sim.h"

#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <limits>

#include "core/rng.h"
#include "game/floor_registry.h"
#include "game/npc_pool.h"
#include "game/population.h"
#include "game/rpg.h"

namespace giga::game {

namespace {

constexpr std::uint32_t kDaysPerYear = 365u;
constexpr std::uint64_t kTenthsPerDay = 10ull;
constexpr std::uint32_t kMacroBlobMagic = 0x4D534332u;

constexpr std::uint32_t kSaltDeath    = 0x00d3a7bu;
constexpr std::uint32_t kSaltAccident = 0x0acc1de7u;
constexpr std::uint32_t kSaltBirth    = 0x00b19b7u;
constexpr std::uint32_t kSaltParent   = 0x09a2e70u;
constexpr std::uint32_t kSaltBaby     = 0x0ba8100u;
constexpr std::uint32_t kSaltFamily   = 0x0fa3117u;
constexpr std::uint32_t kSaltXp       = 0x0e89031u;
constexpr std::uint32_t kSaltGrowth   = 0x090077bu;
constexpr std::uint32_t kSaltIncome   = 0x01c03e5u;
constexpr std::uint32_t kSaltMigrate  = 0x0319a70u;
constexpr std::uint32_t kSaltDest     = 0x0de5700u;
constexpr std::uint32_t kSaltEta      = 0x0e7a411u;

constexpr int kReservoir = 64;
constexpr int kSingleReservoir = 64;
constexpr std::uint8_t kAdultAge = 18;
constexpr std::uint8_t kMilestoneStep = 5;
constexpr std::uint8_t kMilestoneMin = 10;

float year_death_prob(int age, const MacroParams& p) {
    const int onset = static_cast<int>(p.mortalityOnset);
    const int ceiling = static_cast<int>(p.maxAge);
    if (age < onset) return 0.0f;
    if (ceiling <= onset) return p.mortalityPeak;
    const float span = static_cast<float>(ceiling - onset);
    const float t = static_cast<float>(age - onset) / span;
    return p.mortalityPeak * t * t;
}

std::uint64_t sat_add_u64(std::uint64_t a, std::uint64_t b) {
    const std::uint64_t lim = std::numeric_limits<std::uint64_t>::max();
    return a > lim - b ? lim : a + b;
}

std::uint32_t ticks_to_step_units(std::uint64_t deltaTicks) {
    const std::uint64_t whole = deltaTicks >> kMacroStepShift;
    const std::uint64_t roundUp =
        (deltaTicks & (kMacroStepTicks - 1ull)) >= (kMacroStepTicks >> 1) ? 1ull : 0ull;
    const std::uint64_t units64 = sat_add_u64(whole, roundUp);
    constexpr std::uint64_t kMaxU32 =
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max());
    if (units64 == 0ull) return 1u;
    return static_cast<std::uint32_t>(units64 > kMaxU32 ? kMaxU32 : units64);
}

std::uint32_t stochastic_round(float expected, std::uint32_t h) {
    if (!std::isfinite(expected) || !(expected > 0.0f)) return 0u;
    constexpr float kMaxU32F = 4294967040.0f;
    if (expected >= kMaxU32F) return std::numeric_limits<std::uint32_t>::max();
    const std::uint32_t whole = static_cast<std::uint32_t>(expected);
    const float frac = expected - static_cast<float>(whole);
    const std::uint32_t add =
        (whole < std::numeric_limits<std::uint32_t>::max() && rand01(h) < frac) ? 1u : 0u;
    return whole + add;
}

std::uint32_t grant_cold_xp(NpcPool& pool, NpcId id, std::uint32_t xpAmount,
                            std::uint32_t seed, const PerkMask& freePerks,
                            std::uint8_t& milestoneLevel) {
    milestoneLevel = 0;
    if (xpAmount == 0u) return 0u;
    const std::uint8_t beforeLv = pool.rpg(id).level;
    const XpAward aw =
        award_xp(pool.rpg(id), xpAmount, &pool.hp(id), &pool.max_hp(id));
    if (aw.levelsGained == 0) return 0u;
    npc_spend_attrs(pool.rpg(id), seed, &pool.hp(id), &pool.max_hp(id));
    npc_spend_perks(pool.rpg(id), seed ^ 0x51a7b3c1u, freePerks);
    if (aw.newLevel >= kMilestoneMin &&
        (aw.newLevel / kMilestoneStep) > (beforeLv / kMilestoneStep)) {
        milestoneLevel = aw.newLevel;
    }
    return static_cast<std::uint32_t>(aw.levelsGained);
}

void link_newborn_family(NpcPool& pool, NpcId baby, NpcId parent, NpcId spouse) {
    pool.set_relation(parent, baby, kRelFriendly, RelKind::Child);
    pool.set_relation(baby, parent, kRelFriendly, RelKind::Parent);
    if (spouse != kInvalidNpc && spouse != parent && pool.alive(spouse)) {
        pool.set_relation(spouse, baby, kRelFriendly, RelKind::Child);
        pool.set_relation(baby, spouse, kRelFriendly, RelKind::Parent);
    }
    const auto* row = pool.relations_if_present(parent);
    if (!row) return;
    const std::array<Relationship, kRelSlots> parentRels = *row;
    int linkedSibs = 0;
    for (const Relationship& r : parentRels) {
        if (r.target == kInvalidNpc || r.target == baby) continue;
        if (r.kind != RelKind::Child || !pool.alive(r.target)) continue;
        pool.set_relation(baby, r.target, kRelFriendly / 2, RelKind::Sibling);
        pool.set_relation(r.target, baby, kRelFriendly / 2, RelKind::Sibling);
        if (++linkedSibs >= 4) break;
    }
}

void write_u8(std::uint8_t*& dst, std::uint8_t v) { *dst++ = v; }
void write_u16(std::uint8_t*& dst, std::uint16_t v) {
    *dst++ = static_cast<std::uint8_t>(v & 0xFFu);
    *dst++ = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}
void write_u32(std::uint8_t*& dst, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        *dst++ = static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu);
}
void write_u64(std::uint8_t*& dst, std::uint64_t v) {
    for (int i = 0; i < 8; ++i)
        *dst++ = static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu);
}

struct MsReader {
    const std::uint8_t* p;
    std::size_t n;
    std::size_t at = 0;
    bool ok = true;
    std::uint8_t u8() {
        if (at >= n) { ok = false; return 0; }
        return p[at++];
    }
    std::uint16_t u16() {
        const std::uint32_t a = u8(), b = u8();
        return static_cast<std::uint16_t>(a | (b << 8));
    }
    std::uint32_t u32() {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i)
            v |= static_cast<std::uint32_t>(u8()) << (i * 8);
        return v;
    }
    std::uint64_t u64() {
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i)
            v |= static_cast<std::uint64_t>(u8()) << (i * 8);
        return v;
    }
};

} // namespace

void MacroSim::init() {
    // Освободить, а не только clear: повторный init() иначе держал бы память прошлого населения
    ageUnits_.clear();
    ageUnits_.shrink_to_fit();
    lastVisitUnits_.clear();
    lastVisitUnits_.shrink_to_fit();
    seenGen_.clear();
    seenGen_.shrink_to_fit();
    traveling_.clear();
    traveling_.shrink_to_fit();
    journeys_.clear();
    journeys_.shrink_to_fit();
    staleScratch_.clear();
    staleScratch_.shrink_to_fit();
    floors_.clear();
    floorIdx_.clear();
    migCursor_ = 0;
    demoCursor_ = 0;
    latchedTarget_ = 0;
    clockUnits_ = 0;
    tick_ = 0;
    worldTick_ = 0;
    dayTenths_ = 0;
    elapsedYearUnits_ = 0;
    cumBirths_ = 0;
    cumDeaths_ = 0;
    cumOldAgeDeaths_ = 0;
    cumAccidentDeaths_ = 0;
    cumMarriages_ = 0;
    cumLevelUps_ = 0;
    cumArrivals_ = 0;
    stepEventCount_ = 0;
    recentHead_ = 0;
    recentCount_ = 0;
    stats_ = MacroStats{};
}

void MacroSim::ensure_rows(std::uint32_t rows) {
    if (static_cast<std::uint32_t>(ageUnits_.size()) >= rows) return;
    const std::size_t oldSize = ageUnits_.size();
    std::size_t next = oldSize == 0u ? static_cast<std::size_t>(kNpcLazyChunk)
                                     : oldSize * 2u;
    if (next < static_cast<std::size_t>(rows)) next = static_cast<std::size_t>(rows);
    if (next > static_cast<std::size_t>(kNpcPoolSize))
        next = static_cast<std::size_t>(kNpcPoolSize);
    ageUnits_.resize(next, 0u);
    lastVisitUnits_.resize(next, clockUnits_);
    seenGen_.resize(next, kInvalidGen);
    traveling_.resize(next, 0u);
}

void MacroSim::emit_event(const MacroEvent& e) {
    if (stepEventCount_ < kMacroEventCap) stepEvents_[stepEventCount_++] = e;
    recentEvents_[recentHead_] = e;
    recentHead_ = (recentHead_ + 1u) & (kMacroEventCap - 1u);
    if (recentCount_ < kMacroEventCap) ++recentCount_;
}

const MacroEvent* MacroSim::recent_event_at(std::uint32_t i) const {
    if (i >= recentCount_) return nullptr;
    const std::uint32_t start =
        (recentHead_ + kMacroEventCap - recentCount_) & (kMacroEventCap - 1u);
    return &recentEvents_[(start + i) & (kMacroEventCap - 1u)];
}

void MacroSim::set_floors(const std::int16_t* labels, std::uint32_t count) {
    static_assert(kFloorSlots == 255, "the label -> index map covers the legal range");
    static_assert(kFloorSlots <= 32767, "an index into floors_ must fit std::int16_t");
    floors_.clear();
    floorIdx_.assign(static_cast<std::size_t>(kFloorSlots), static_cast<std::int16_t>(-1));
    if (labels == nullptr) return;
    floors_.reserve(count < static_cast<std::uint32_t>(kFloorSlots)
                        ? count
                        : static_cast<std::uint32_t>(kFloorSlots));
    for (std::uint32_t i = 0; i < count; ++i) {
        const int f = static_cast<int>(labels[i]);
        if (f < kMinFloor || f > kMaxFloor) continue;
        const std::size_t slot = static_cast<std::size_t>(f - kMinFloor);
        if (floorIdx_[slot] >= 0) continue;
        floorIdx_[slot] = static_cast<std::int16_t>(floors_.size());
        floors_.emplace_back(static_cast<std::int16_t>(f));
    }
}

void MacroSim::set_floors_from(const FloorRegistry& reg) {
    std::int16_t labels[kFloorSlots] = {};
    std::uint32_t n = 0;
    for (int f = kMinFloor; f <= kMaxFloor; ++f) {
        if (reg.module_at(f) == kInvalidModule) continue;
        labels[n++] = static_cast<std::int16_t>(f);
    }
    set_floors(labels, n);
}

int MacroSim::floor_index(std::int16_t label) const {
    if (floorIdx_.empty()) return -1;
    const int n = static_cast<int>(label);
    if (n < kMinFloor || n > kMaxFloor) return -1;
    return static_cast<int>(floorIdx_[static_cast<std::size_t>(n - kMinFloor)]);
}

MacroStats MacroSim::step(NpcPool& pool, const MacroParams& params) {
    if (params.stepTicks > 0ull) {
        const std::uint64_t deltaTicks = params.stepTicks;
        const std::uint32_t stepUnits = ticks_to_step_units(deltaTicks);
        const std::uint64_t beforeTenths = calendar_day_tenths(worldTick_);
        const std::uint64_t afterTenths =
            calendar_day_tenths(sat_add_u64(worldTick_, deltaTicks));
        const std::uint64_t tenthsAdv =
            afterTenths >= beforeTenths ? (afterTenths - beforeTenths) : 0ull;
        return step_impl(pool, params, deltaTicks, stepUnits, tenthsAdv,
                         calendar_year_frac(deltaTicks), true);
    }

    const int days = params.daysPerTick > 0 ? params.daysPerTick : 1;
    const float yearFrac =
        static_cast<float>(days) / static_cast<float>(kDaysPerYear);
    const std::uint64_t units64 =
        (static_cast<std::uint64_t>(days) * kMacroAgeUnitsPerYear +
         kDaysPerYear / 2u) /
        kDaysPerYear;
    constexpr std::uint64_t kMaxU32 =
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max());
    const std::uint32_t stepUnits =
        units64 == 0ull ? 1u
                        : static_cast<std::uint32_t>(units64 > kMaxU32 ? kMaxU32 : units64);
    const std::uint64_t deltaTicks =
        (static_cast<std::uint64_t>(days) * kYearTicks + kDaysPerYear / 2u) /
        kDaysPerYear;
    const std::uint64_t tenthsAdv =
        static_cast<std::uint64_t>(days) * kTenthsPerDay;
    return step_impl(pool, params, deltaTicks, stepUnits, tenthsAdv, yearFrac, false);
}

MacroStats MacroSim::step_world(NpcPool& pool, std::uint64_t simTick,
                                const MacroParams& params) {
    if (tick_ > 0ull && simTick <= worldTick_) {
        stepEventCount_ = 0;
        stats_.eventsEmitted = 0;
        return stats_;
    }
    const std::uint64_t deltaTicks =
        simTick > worldTick_ ? (simTick - worldTick_) : kMacroStepTicks;
    const std::uint32_t stepUnits = ticks_to_step_units(deltaTicks);
    const std::uint64_t beforeTenths = calendar_day_tenths(worldTick_);
    const std::uint64_t targetTick =
        simTick > worldTick_ ? simTick : sat_add_u64(worldTick_, deltaTicks);
    const std::uint64_t afterTenths = calendar_day_tenths(targetTick);
    const std::uint64_t tenthsAdv =
        afterTenths >= beforeTenths ? (afterTenths - beforeTenths) : 0ull;
    return step_impl(pool, params, deltaTicks, stepUnits, tenthsAdv,
                     calendar_year_frac(deltaTicks), true);
}

MacroStats MacroSim::step_impl(NpcPool& pool, const MacroParams& params,
                               std::uint64_t deltaTicks,
                               std::uint32_t stepUnits,
                               std::uint64_t tenthsAdvance,
                               float stepYearFrac, bool worldClock) {
    const std::uint32_t n = pool.count();
    ensure_rows(n);
    if (journeys_.capacity() < params.maxJourneys)
        journeys_.reserve(params.maxJourneys);

    stepEventCount_ = 0;

    const std::uint64_t prevWorldTick = worldTick_;
    const std::uint64_t nextWorldTick = sat_add_u64(worldTick_, deltaTicks);
    const std::uint32_t nextClockUnits = clockUnits_ + stepUnits;
    const std::uint32_t t32 = static_cast<std::uint32_t>(tick_);

    const std::uint32_t sDeath    = kSaltDeath ^ params.seed;
    const std::uint32_t sAccident = kSaltAccident ^ params.seed;
    const std::uint32_t sBirth    = kSaltBirth ^ params.seed;
    const std::uint32_t sParent   = kSaltParent ^ params.seed;
    const std::uint32_t sBaby     = kSaltBaby ^ params.seed;
    const std::uint32_t sFamily   = kSaltFamily ^ params.seed;
    const std::uint32_t sXp       = kSaltXp ^ params.seed;
    const std::uint32_t sGrowth   = kSaltGrowth ^ params.seed;
    const std::uint32_t sIncome   = kSaltIncome ^ params.seed;
    const std::uint32_t sMigrate  = kSaltMigrate ^ params.seed;
    const std::uint32_t sDest     = kSaltDest ^ params.seed;
    const std::uint32_t sEta      = kSaltEta ^ params.seed;

    if (latchedTarget_ == 0u) latchedTarget_ = pool.alive();

    const PerkMask freePerks = perk_free_mask();

    std::uint32_t deaths = 0;
    std::uint32_t oldAgeDeaths = 0;
    std::uint32_t accidentDeaths = 0;
    std::uint32_t marriages = 0;
    std::uint32_t levelUps = 0;

    NpcId reservoir[kReservoir] = {};
    int fertile = 0;

    NpcId singles[kSingleReservoir] = {};
    int singleCount = 0;

    const std::uint32_t demoBudget =
        (params.demoBudgetPerTick == 0u || params.demoBudgetPerTick >= n)
            ? n
            : params.demoBudgetPerTick;
    NpcId scanId = n > 0u ? (demoCursor_ % n) : 0u;

    for (std::uint32_t k = 0; k < demoBudget;
         ++k, scanId = (scanId + 1u) % n) {
        const NpcId id = scanId;
        if (!pool.alive(id)) {
            traveling_[id] = 0;
            continue;
        }

        const std::uint16_t curGen = pool.generation(id);
        std::uint32_t deltaUnits = stepUnits;
        if (seenGen_[id] != curGen) {
            seenGen_[id] = curGen;
            ageUnits_[id] = 0;
            traveling_[id] = 0;
            lastVisitUnits_[id] = nextClockUnits;
        } else {
            deltaUnits = nextClockUnits - lastVisitUnits_[id];
            if (deltaUnits == 0u) deltaUnits = stepUnits;
            lastVisitUnits_[id] = nextClockUnits;
        }

        // Воплощённых ведёт живая симуляция: макро-проход иначе старил бы до смерти тело на экране
        if (pool.embodied(id)) continue;

        const float recYearFrac =
            static_cast<float>(deltaUnits) / static_cast<float>(kMacroAgeUnitsPerYear);

        const int oldAge = static_cast<int>(pool.age(id));
        const int maxAge = static_cast<int>(params.maxAge);
        std::uint64_t u =
            static_cast<std::uint64_t>(ageUnits_[id]) + static_cast<std::uint64_t>(deltaUnits);
        int age = oldAge;
        if (age < maxAge) {
            const std::uint64_t addYears = u / kMacroAgeUnitsPerYear;
            const std::uint64_t roomYears = static_cast<std::uint64_t>(maxAge - age);
            if (addYears >= roomYears) {
                age = maxAge;
                u = kMacroAgeUnitsPerYear - 1u;
            } else {
                age += static_cast<int>(addYears);
                u %= kMacroAgeUnitsPerYear;
            }
        } else {
            u = kMacroAgeUnitsPerYear - 1u;
        }
        ageUnits_[id] = static_cast<std::uint16_t>(u);
        pool.age(id) = static_cast<std::uint8_t>(age);

        if (age > oldAge && oldAge < static_cast<int>(kAdultAge)) {
            pool.height_mm(id) = height_for_age(static_cast<std::uint8_t>(age),
                                                hash2(id, params.seed));
        }

        const bool storyProtected = pool.is_story(id);
        if (!storyProtected && age >= maxAge) {
            const NpcHandle h = pool.handle(id);
            const std::int16_t fl = pool.floor(id);
            traveling_[id] = 0;
            pool.kill(id);
            ++deaths;
            ++oldAgeDeaths;
            emit_event(MacroEvent{nextWorldTick, h, kInvalidHandle, fl,
                                  kNoFloorLabel, static_cast<std::uint16_t>(age),
                                  MacroEventKind::DeathOldAge, 0});
            continue;
        }
        const float yp = year_death_prob(age, params);
        if (!storyProtected && yp > 0.0f &&
            rand01(hash3(id, t32, sDeath)) < yp * recYearFrac) {
            const NpcHandle h = pool.handle(id);
            const std::int16_t fl = pool.floor(id);
            traveling_[id] = 0;
            pool.kill(id);
            ++deaths;
            ++oldAgeDeaths;
            emit_event(MacroEvent{nextWorldTick, h, kInvalidHandle, fl,
                                  kNoFloorLabel, static_cast<std::uint16_t>(age),
                                  MacroEventKind::DeathOldAge, 0});
            continue;
        }
        if (!storyProtected && age >= static_cast<int>(kAdultAge) &&
            params.accidentRatePerYear > 0.0f &&
            rand01(hash3(id, t32, sAccident)) <
                params.accidentRatePerYear * recYearFrac) {
            const NpcHandle h = pool.handle(id);
            const std::int16_t fl = pool.floor(id);
            traveling_[id] = 0;
            pool.kill(id);
            ++deaths;
            ++accidentDeaths;
            emit_event(MacroEvent{nextWorldTick, h, kInvalidHandle, fl,
                                  kNoFloorLabel, static_cast<std::uint16_t>(age),
                                  MacroEventKind::DeathAccident, 0});
            continue;
        }

        if (age >= static_cast<int>(kAdultAge)) {
            if (params.liveXpPerYear > 0.0f) {
                const std::uint32_t xpGrant = stochastic_round(
                    params.liveXpPerYear * recYearFrac, hash3(id, t32, sXp));
                std::uint8_t milestone = 0;
                const std::uint32_t gained = grant_cold_xp(
                    pool, id, xpGrant, hash3(id, t32, sGrowth), freePerks,
                    milestone);
                levelUps += gained;
                if (milestone > 0) {
                    emit_event(MacroEvent{
                        nextWorldTick, pool.handle(id), kInvalidHandle,
                        pool.floor(id), kNoFloorLabel,
                        static_cast<std::uint16_t>(milestone),
                        MacroEventKind::LevelMilestone, 0});
                }
            }
            if (params.incomePerYearRub > 0.0f) {
                const std::uint32_t rub = stochastic_round(
                    params.incomePerYearRub * recYearFrac,
                    hash3(id, t32, sIncome));
                if (rub > 0u) {
                    const std::int64_t sum =
                        static_cast<std::int64_t>(pool.account(id)) +
                        static_cast<std::int64_t>(rub);
                    constexpr std::int64_t kMaxAcc =
                        static_cast<std::int64_t>(
                            std::numeric_limits<std::int32_t>::max());
                    pool.account(id) = static_cast<std::int32_t>(
                        sum > kMaxAcc ? kMaxAcc : sum);
                }
            }
        }

        if (age >= static_cast<int>(params.fertileLo) &&
            age <= static_cast<int>(params.fertileHi)) {
            if (fertile < kReservoir) {
                reservoir[fertile] = id;
            } else {
                const std::uint32_t j =
                    hash3(id, t32, sParent) %
                    static_cast<std::uint32_t>(fertile + 1);
                if (j < static_cast<std::uint32_t>(kReservoir))
                    reservoir[j] = id;
            }
            ++fertile;

            if (params.familyRatePerYear > 0.0f &&
                pool.find_relation(id, RelKind::Spouse, true) == kInvalidNpc) {
                if (singleCount < kSingleReservoir) {
                    singles[singleCount] = id;
                } else {
                    const std::uint32_t j =
                        hash3(id, t32, sFamily) %
                        static_cast<std::uint32_t>(singleCount + 1);
                    if (j < static_cast<std::uint32_t>(kSingleReservoir))
                        singles[j] = id;
                }
                ++singleCount;
            }
        }
    }
    if (n > 0u) demoCursor_ = scanId;

    const int nSingles =
        singleCount < kSingleReservoir ? singleCount : kSingleReservoir;
    if (params.familyRatePerYear > 0.0f && nSingles >= 2) {
        const float pairProb = params.familyRatePerYear * stepYearFrac;
        bool paired[kSingleReservoir] = {};
        for (int i = 0; i < nSingles; ++i) {
            if (paired[i]) continue;
            const NpcId a = singles[i];
            if (!pool.alive(a) || pool.embodied(a)) continue;
            if (rand01(hash3(a, t32, sFamily)) >= pairProb) continue;
            const std::int16_t flA = pool.floor(a);
            const std::uint8_t sexA = pool.sex(a);
            int partnerIdx = -1;
            for (int j = i + 1; j < nSingles; ++j) {
                if (paired[j]) continue;
                const NpcId b = singles[j];
                if (!pool.alive(b) || pool.embodied(b)) continue;
                if (pool.floor(b) != flA) continue;
                if (sexA != SexUnset && pool.sex(b) == sexA) continue;
                partnerIdx = j;
                break;
            }
            if (partnerIdx < 0) continue;
            const NpcId b = singles[partnerIdx];
            paired[i] = true;
            paired[partnerIdx] = true;
            pool.set_relation(a, b, kRelFriendly, RelKind::Spouse);
            pool.set_relation(b, a, kRelFriendly, RelKind::Spouse);
            ++marriages;
            emit_event(MacroEvent{nextWorldTick, pool.handle(a), pool.handle(b),
                                  flA, kNoFloorLabel, 0u,
                                  MacroEventKind::Marriage, 0});
        }
    }

    std::uint32_t living = pool.alive();
    std::uint32_t births = 0;
    std::uint32_t blocked = 0;
    const std::uint32_t target =
        params.targetPopulation != 0u ? params.targetPopulation : latchedTarget_;
    const int nRes = fertile < kReservoir ? fertile : kReservoir;
    if (nRes > 0) {
        float expected = static_cast<float>(deaths);
        expected += static_cast<float>(living) * params.growthRatePerYear * stepYearFrac;
        if (target > living) {
            expected += static_cast<float>(target - living) *
                        params.recoverGainPerYear * stepYearFrac;
        } else if (living > target) {
            expected -= static_cast<float>(living - target) *
                        params.recoverGainPerYear * stepYearFrac;
        }
        const float ceiling =
            static_cast<float>(deaths) +
            static_cast<float>(living) * params.maxGrowthPerYear * stepYearFrac;
        if (!std::isfinite(expected)) expected = 0.0f;
        if (std::isfinite(ceiling) && expected > ceiling) expected = ceiling;
        if (expected < 0.0f) expected = 0.0f;

        std::uint32_t whole =
            stochastic_round(expected, hash3(t32, 0u, sBirth));

        std::uint32_t room = pool.reserve_remaining();
        room = room > params.reserveFloor ? room - params.reserveFloor : 0u;
        if (whole > room) {
            blocked = whole - room;
            whole = room;
        }

        const bool assignNames = pool.has_names();
        for (std::uint32_t k = 0; k < whole; ++k) {
            const std::uint32_t pick =
                hash3(t32, k + 1u, sParent) % static_cast<std::uint32_t>(nRes);
            const NpcId parent = reservoir[pick];
            const NpcId spouse =
                pool.find_relation(parent, RelKind::Spouse, true);
            const NpcId baby = pool.spawn();
            if (baby == kInvalidNpc) {
                blocked += whole - k;
                break;
            }
            ensure_rows(baby + 1u);

            ageUnits_[baby] = 0;
            lastVisitUnits_[baby] = nextClockUnits;
            seenGen_[baby] = pool.generation(baby);
            traveling_[baby] = 0;
            pool.age(baby) = 0;
            const std::uint32_t babyRoll = hash3(baby, t32, sBaby);
            pool.sex(baby) = (hash3(t32, k, sBaby) & 1u) ? SexFemale : SexMale;
            pool.height_mm(baby) =
                height_for_age(static_cast<std::uint8_t>(0), babyRoll);
            pool.set_floor(baby, pool.floor(parent));
            pool.cx(baby) = pool.cx(parent);
            pool.cy(baby) = pool.cy(parent);
            pool.cz(baby) = pool.cz(parent);
            pool.faction(baby) = pool.faction(parent);
            pool.brain(baby) = pool.brain(parent); // мозг наследуется с домом (Б28 §5.2)
            give_sheet(pool, baby, random_rpg(1, baby));
            if (assignNames) {
                const std::array<char, kNameLen> parentSur = pool.surname(parent);
                assign_npc_name(pool, baby, babyRoll, parentSur.data());
            }
            if (params.familyRatePerYear > 0.0f) {
                link_newborn_family(pool, baby, parent, spouse);
            }
            emit_event(MacroEvent{nextWorldTick, pool.handle(baby),
                                  pool.handle(parent), pool.floor(baby),
                                  kNoFloorLabel, 0u, MacroEventKind::Birth, 0});
            ++births;
        }
        living = pool.alive();
    }

    const std::uint64_t afterTenths = sat_add_u64(dayTenths_, tenthsAdvance);
    std::uint32_t departures = 0;
    std::uint32_t arrivals = 0;

    // Посадка — вне ворот миграции: выключи её на ходу, и летящие застрянут с traveling_
    if (!journeys_.empty()) {
        staleScratch_.clear();
        std::size_t w = 0;
        for (std::size_t r = 0; r < journeys_.size(); ++r) {
            const Journey j = journeys_[r];
            if (!pool.alive(j.id)) {
                traveling_[j.id] = 0;
                continue;
            }
            // Слот переработан: traveling_ не сносить — новый жилец мог уже выехать; добивается после
            if (pool.generation(j.id) != j.gen) {
                staleScratch_.emplace_back(j.id);
                continue;
            }
            const bool landed = worldClock
                                    ? (j.etaWorldTick <= nextWorldTick)
                                    : (j.etaTenths <= afterTenths);
            if (!landed) {
                journeys_[w++] = j;
                continue;
            }
            traveling_[j.id] = 0;
            if (!pool.embodied(j.id)) {
                const std::int16_t fromFloor = pool.floor(j.id);
                pool.set_floor(j.id, j.toFloor);
                ++arrivals;
                if (params.travelXpPerTrip > 0u &&
                    pool.age(j.id) >= kAdultAge) {
                    std::uint8_t milestone = 0;
                    levelUps += grant_cold_xp(
                        pool, j.id, params.travelXpPerTrip,
                        hash3(j.id, t32, sGrowth ^ 0x17u), freePerks,
                        milestone);
                    if (milestone > 0) {
                        emit_event(MacroEvent{
                            nextWorldTick, pool.handle(j.id), kInvalidHandle,
                            j.toFloor, fromFloor,
                            static_cast<std::uint16_t>(milestone),
                            MacroEventKind::LevelMilestone, 0});
                    }
                }
                emit_event(MacroEvent{nextWorldTick, pool.handle(j.id),
                                      kInvalidHandle, j.toFloor, fromFloor, 0u,
                                      MacroEventKind::Migration, 0});
            }
        }
        journeys_.resize(w);
        for (const NpcId sid : staleScratch_) {
            if (!traveling_[sid]) continue;
            bool hasLive = false;
            for (const Journey& liveJ : journeys_) {
                if (liveJ.id == sid) {
                    hasLive = true;
                    break;
                }
            }
            if (!hasLive) traveling_[sid] = 0;
        }
    }

    if (floors_.size() >= 2u && params.migrateRatePerYear > 0.0f) {
        const float departProb = params.migrateRatePerYear * stepYearFrac;
        const std::uint32_t total = pool.count();
        if (total > 0u) {
            std::uint32_t budget = params.migrateRecordsPerTick;
            if (budget > total) budget = total;
            const std::uint32_t inFlight =
                static_cast<std::uint32_t>(journeys_.size());
            const std::uint32_t room =
                params.maxJourneys > inFlight ? params.maxJourneys - inFlight : 0u;
            const std::uint32_t nFloors =
                static_cast<std::uint32_t>(floors_.size());

            NpcId id = migCursor_ % total;
            for (std::uint32_t k = 0; k < budget; ++k, id = (id + 1u) % total) {
                if (!pool.alive(id) || pool.embodied(id) || traveling_[id]) continue;
                // continue, не break: break заморозил бы курсор у капа, остаток пула не обходился бы
                if (departures >= room) continue;
                if (rand01(hash3(id, t32, sMigrate)) >= departProb) continue;

                const std::int16_t cur = pool.floor(id);
                const int ci = floor_index(cur);

                const std::uint32_t h = hash3(id, t32, sDest);
                std::int16_t dst = 0;
                int dz = 1;
                if (ci < 0) {
                    dst = floors_[h % nFloors];
                } else {
                    std::uint32_t d = h % (nFloors - 1u);
                    if (d >= static_cast<std::uint32_t>(ci)) ++d;
                    dst = floors_[d];
                    dz = static_cast<int>(dst) - static_cast<int>(cur);
                    if (dz < 0) dz = -dz;
                }

                const float jitter = 0.8f + rand01(hash3(id, t32, sEta)) * 0.55f;
                float travelDays = (params.travelBaseDays +
                                    params.travelPerFloorDays *
                                        static_cast<float>(dz)) *
                                   jitter;
                if (!std::isfinite(travelDays) || travelDays < 0.0f) travelDays = 0.0f;
                if (travelDays > 36500.0f) travelDays = 36500.0f;
                std::uint64_t travelTenths = static_cast<std::uint64_t>(
                    travelDays * static_cast<float>(kTenthsPerDay) + 0.5f);
                if (travelTenths == 0ull) travelTenths = 1ull;
                std::uint64_t travelWorldTicks = static_cast<std::uint64_t>(
                    (travelDays / static_cast<float>(kDaysPerYear)) *
                        static_cast<float>(kYearTicks) +
                    0.5f);
                if (travelWorldTicks < kMacroStepTicks)
                    travelWorldTicks = kMacroStepTicks;

                Journey j{};
                j.id = id;
                j.toFloor = dst;
                j.gen = pool.generation(id);
                j.etaTenths = sat_add_u64(afterTenths, travelTenths);
                j.etaWorldTick = sat_add_u64(nextWorldTick, travelWorldTicks);
                journeys_.emplace_back(j);
                traveling_[id] = 1;
                ++departures;
            }
            migCursor_ = id;
        }
    }

    if (calendar_year_border(prevWorldTick, nextWorldTick)) {
        const std::uint32_t newYear =
            static_cast<std::uint32_t>(calendar_year(nextWorldTick));
        emit_event(MacroEvent{nextWorldTick, kInvalidHandle, kInvalidHandle,
                              kNoFloorLabel, kNoFloorLabel,
                              static_cast<std::uint16_t>(newYear > 65535u ? 65535u : newYear),
                              MacroEventKind::YearTurned, 0});
    }

    ++tick_;
    worldTick_ = nextWorldTick;
    clockUnits_ = nextClockUnits;
    dayTenths_ = afterTenths;
    elapsedYearUnits_ =
        sat_add_u64(elapsedYearUnits_, static_cast<std::uint64_t>(stepUnits));

    cumBirths_ += births;
    cumDeaths_ += deaths;
    cumOldAgeDeaths_ += oldAgeDeaths;
    cumAccidentDeaths_ += accidentDeaths;
    cumMarriages_ += marriages;
    cumLevelUps_ += levelUps;
    cumArrivals_ += arrivals;

    stats_.living = living;
    stats_.deaths = deaths;
    stats_.births = births;
    stats_.birthsBlocked = blocked;
    stats_.departures = departures;
    stats_.arrivals = arrivals;
    stats_.inTransit = static_cast<std::uint32_t>(journeys_.size());
    stats_.reserveRemaining = pool.reserve_remaining();
    stats_.target = target;
    stats_.tick = tick_;
    stats_.dayTenths = dayTenths_;
    stats_.worldTick = worldTick_;
    stats_.year = static_cast<std::uint32_t>(calendar_year(worldTick_));
    stats_.marriages = marriages;
    stats_.levelUps = levelUps;
    stats_.accidentDeaths = accidentDeaths;
    stats_.eventsEmitted = stepEventCount_;
    return stats_;
}

void MacroSim::save_state(std::vector<std::uint8_t>& out) const {
    const std::size_t rows = ageUnits_.size();
    const std::size_t jn = journeys_.size();
    const std::size_t headerBytes = 4 + 8 * 3 + 4 * 4 + 8 * 8 + 4;
    const std::size_t rowBytes = rows * (2 + 4 + 2 + 1);
    const std::size_t journeyBytes = 4 + jn * (4 + 2 + 2 + 8 + 8);
    out.resize(headerBytes + rowBytes + journeyBytes);
    std::uint8_t* dst = out.data();

    write_u32(dst, kMacroBlobMagic);
    write_u64(dst, tick_);
    write_u64(dst, worldTick_);
    write_u64(dst, dayTenths_);
    write_u32(dst, clockUnits_);
    write_u32(dst, migCursor_);
    write_u32(dst, demoCursor_);
    write_u32(dst, latchedTarget_);
    write_u64(dst, elapsedYearUnits_);
    write_u64(dst, cumBirths_);
    write_u64(dst, cumDeaths_);
    write_u64(dst, cumOldAgeDeaths_);
    write_u64(dst, cumAccidentDeaths_);
    write_u64(dst, cumMarriages_);
    write_u64(dst, cumLevelUps_);
    write_u64(dst, cumArrivals_);

    write_u32(dst, static_cast<std::uint32_t>(rows));
    for (std::size_t i = 0; i < rows; ++i) write_u16(dst, ageUnits_[i]);
    for (std::size_t i = 0; i < rows; ++i) write_u32(dst, lastVisitUnits_[i]);
    for (std::size_t i = 0; i < rows; ++i) write_u16(dst, seenGen_[i]);
    for (std::size_t i = 0; i < rows; ++i) write_u8(dst, traveling_[i]);

    write_u32(dst, static_cast<std::uint32_t>(jn));
    for (const Journey& j : journeys_) {
        write_u32(dst, j.id);
        write_u16(dst, static_cast<std::uint16_t>(j.toFloor));
        write_u16(dst, j.gen);
        write_u64(dst, j.etaTenths);
        write_u64(dst, j.etaWorldTick);
    }
}

bool MacroSim::load_state(const std::uint8_t* bytes, std::size_t n) {
    constexpr std::size_t kMinBytes = 4 + 8 * 3 + 4 * 4 + 8 * 8 + 4 + 4;
    if (!bytes || n < kMinBytes) return false;
    MsReader r{bytes, n};
    if (r.u32() != kMacroBlobMagic) return false;

    const std::uint64_t tick = r.u64();
    const std::uint64_t worldTick = r.u64();
    const std::uint64_t dayTenths = r.u64();
    const std::uint32_t clockUnits = r.u32();
    const std::uint32_t mig = r.u32();
    const std::uint32_t demo = r.u32();
    const std::uint32_t target = r.u32();
    const std::uint64_t elapsedUnits = r.u64();
    const std::uint64_t cumBirths = r.u64();
    const std::uint64_t cumDeaths = r.u64();
    const std::uint64_t cumOldAge = r.u64();
    const std::uint64_t cumAcc = r.u64();
    const std::uint64_t cumMarriages = r.u64();
    const std::uint64_t cumLevelUps = r.u64();
    const std::uint64_t cumArrivals = r.u64();

    const std::uint32_t rows = r.u32();
    if (!r.ok || rows > kNpcPoolSize) return false;
    const std::size_t rowBytes = static_cast<std::size_t>(rows) * 9u;
    if (n - r.at < rowBytes + 4u) return false;
    std::vector<std::uint16_t> ageUnits(rows);
    for (std::uint32_t i = 0; i < rows; ++i) ageUnits[i] = r.u16();
    std::vector<std::uint32_t> lastVisit(rows);
    for (std::uint32_t i = 0; i < rows; ++i) lastVisit[i] = r.u32();
    std::vector<std::uint16_t> seenGen(rows);
    for (std::uint32_t i = 0; i < rows; ++i) seenGen[i] = r.u16();
    std::vector<std::uint8_t> traveling(rows);
    for (std::uint32_t i = 0; i < rows; ++i) traveling[i] = r.u8() ? 1u : 0u;
    if (!r.ok) return false;

    const std::uint32_t jn = r.u32();
    if (!r.ok || jn > kNpcPoolSize) return false;
    const std::size_t journeyBytes = static_cast<std::size_t>(jn) * 24u;
    if (n - r.at != journeyBytes) return false;
    std::vector<Journey> journeys(jn);
    for (std::uint32_t i = 0; i < jn; ++i) {
        journeys[i].id = r.u32();
        journeys[i].toFloor = static_cast<std::int16_t>(r.u16());
        journeys[i].gen = r.u16();
        journeys[i].etaTenths = r.u64();
        journeys[i].etaWorldTick = r.u64();
        if (journeys[i].id >= rows || journeys[i].toFloor < kMinFloor ||
            journeys[i].toFloor > kMaxFloor)
            return false;
    }
    if (!r.ok || r.at != n) return false;

    tick_ = tick;
    worldTick_ = worldTick;
    dayTenths_ = dayTenths;
    clockUnits_ = clockUnits;
    migCursor_ = mig;
    demoCursor_ = demo;
    latchedTarget_ = target;
    elapsedYearUnits_ = elapsedUnits;
    cumBirths_ = cumBirths;
    cumDeaths_ = cumDeaths;
    cumOldAgeDeaths_ = cumOldAge;
    cumAccidentDeaths_ = cumAcc;
    cumMarriages_ = cumMarriages;
    cumLevelUps_ = cumLevelUps;
    cumArrivals_ = cumArrivals;
    ageUnits_ = std::move(ageUnits);
    lastVisitUnits_ = std::move(lastVisit);
    seenGen_ = std::move(seenGen);
    traveling_ = std::move(traveling);
    journeys_ = std::move(journeys);
    stepEventCount_ = 0;
    recentHead_ = 0;
    recentCount_ = 0;
    stats_ = MacroStats{};
    stats_.tick = tick_;
    stats_.worldTick = worldTick_;
    stats_.dayTenths = dayTenths_;
    stats_.year = static_cast<std::uint32_t>(calendar_year(worldTick_));
    stats_.inTransit = static_cast<std::uint32_t>(journeys_.size());
    stats_.target = latchedTarget_;
    return true;
}

MacroDemographics macro_collect_demographics(const NpcPool& pool,
                                             const MacroSim& sim) {
    MacroDemographics d{};
    d.calendar = sim.calendar();
    d.totalSlots = pool.count();
    d.inTransit = sim.in_transit();
    d.reserveRemaining = pool.reserve_remaining();
    d.target = sim.latched_target();
    d.cumBirths = sim.cum_births();
    d.cumDeaths = sim.cum_deaths();
    d.cumOldAgeDeaths = sim.cum_old_age_deaths();
    d.cumAccidentDeaths = sim.cum_accident_deaths();
    d.cumMarriages = sim.cum_marriages();
    d.cumLevelUps = sim.cum_level_ups();
    d.cumArrivals = sim.cum_arrivals();

    std::uint64_t ageSum = 0;
    std::uint64_t levelSum = 0;
    std::int64_t accountSum = 0;

    const std::uint32_t n = pool.count();
    for (NpcId id = 0; id < n; ++id) {
        if (!pool.alive(id)) continue;
        ++d.living;
        if (pool.embodied(id)) ++d.embodied;
        if (pool.is_story(id)) ++d.storyPinned;

        const std::uint32_t age = static_cast<std::uint32_t>(pool.age(id));
        ageSum += age;
        if (age > d.maxAgeSeen) d.maxAgeSeen = age;
        if (age < kAdultAge) ++d.children;
        else if (age < 55u) ++d.adults;
        else ++d.elders;

        const RpgStats& rs = pool.rpg(id);
        levelSum += rs.level;
        if (rs.level > d.maxLevel) d.maxLevel = rs.level;
        d.totalPerks += perks_taken(rs);
        accountSum += pool.account(id);

        if (const auto* row = pool.relations_if_present(id)) {
            bool hasLiveSpouse = false;
            for (const Relationship& r : *row) {
                if (r.target == kInvalidNpc) continue;
                if (r.kind == RelKind::Spouse && pool.alive(r.target))
                    hasLiveSpouse = true;
                else if (r.kind == RelKind::Parent)
                    ++d.parentLinks;
                else if (r.kind == RelKind::Child)
                    ++d.childLinks;
            }
            if (hasLiveSpouse) ++d.married;
        }
    }

    d.families = d.married / 2u;
    if (d.living > 0u) {
        const float inv = 1.0f / static_cast<float>(d.living);
        d.avgAge = static_cast<float>(ageSum) * inv;
        d.avgLevel = static_cast<float>(levelSum) * inv;
        d.avgAccountRub = static_cast<float>(accountSum) * inv;
    }

    d.elapsedYears = static_cast<float>(sim.elapsed_year_units()) /
                     static_cast<float>(kMacroAgeUnitsPerYear);
    if (d.elapsedYears > 0.0f && d.living > 0u) {
        const float norm = 1000.0f / (static_cast<float>(d.living) * d.elapsedYears);
        d.birthRatePer1kYear = static_cast<float>(d.cumBirths) * norm;
        d.deathRatePer1kYear = static_cast<float>(d.cumDeaths) * norm;
    }
    return d;
}

std::size_t macro_format_summary(const MacroDemographics& d, char* out,
                                 std::size_t cap) {
    if (out == nullptr || cap == 0u) return 0u;
    const int w = std::snprintf(
        out, cap,
        "[macro] cal=Y%" PRIu32 " S%02" PRIu32 "/%" PRIu32 " C%" PRIu32 "/%" PRIu32
        " step=%" PRIu32 "/%" PRIu64 " | "
        "pop=%" PRIu32 "/%" PRIu32 " (ch=%" PRIu32 " ad=%" PRIu32 " el=%" PRIu32
        " avg_age=%.1f emb=%" PRIu32 " story=%" PRIu32 " tr=%" PRIu32 ") | "
        "fam=%" PRIu32 " married=%" PRIu32 " links=%" PRIu32 "/%" PRIu32 " | "
        "rpg=lv%.2f(max%" PRIu32 ") perks=%" PRIu32 " acc=%.0f | "
        "yr=%.2f rate/1k/yr=+%.1f/-%.1f (b=%" PRIu64 " d=%" PRIu64
        " old=%" PRIu64 " acc=%" PRIu64 " m=%" PRIu64 " lvup=%" PRIu64 ")",
        d.calendar.year,
        static_cast<std::uint32_t>(d.calendar.shiftInYear), kShiftsPerYear,
        static_cast<std::uint32_t>(d.calendar.cycleInYear), kCyclesPerYear,
        static_cast<std::uint32_t>(d.calendar.stepInYear), kMacroStepsPerYear,
        d.living, d.target, d.children, d.adults, d.elders, d.avgAge,
        d.embodied, d.storyPinned, d.inTransit,
        d.families, d.married, d.parentLinks, d.childLinks,
        d.avgLevel, d.maxLevel, d.totalPerks, d.avgAccountRub,
        d.elapsedYears, d.birthRatePer1kYear, d.deathRatePer1kYear,
        d.cumBirths, d.cumDeaths, d.cumOldAgeDeaths, d.cumAccidentDeaths,
        d.cumMarriages, d.cumLevelUps);
    if (w < 0) {
        out[0] = '\0';
        return 0u;
    }
    return static_cast<std::size_t>(w) < cap ? static_cast<std::size_t>(w)
                                             : cap - 1u;
}

void macro_probe_print(const NpcPool& pool, const MacroSim& sim) {
    const MacroDemographics d = macro_collect_demographics(pool, sim);
    char buf[512] = {};
    (void)macro_format_summary(d, buf, sizeof(buf));
    std::printf("%s\n", buf);
}

} // namespace giga::game
