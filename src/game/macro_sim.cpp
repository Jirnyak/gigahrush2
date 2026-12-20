#include "game/macro_sim.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

#include "core/rng.h"
#include "game/npc_pool.h"
#include "game/persona_table.h"
#include "game/population.h"
#include "game/rpg.h"

namespace giga::game {

namespace {

constexpr std::uint32_t kMacroDumpMagic = 0x504D4447u;

constexpr std::uint32_t kSaltDeath    = 0x00d3a7bu;
constexpr std::uint32_t kSaltAccident = 0x0acc1de7u;
constexpr std::uint32_t kSaltBirth    = 0x00b19b7u;
constexpr std::uint32_t kSaltParent   = 0x09a2e70u;
constexpr std::uint32_t kSaltBaby     = 0x0ba8100u;
constexpr std::uint32_t kSaltBrain    = 0x0b7a140u;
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
        award_xp(pool.rpg(id), xpAmount,
                      quantity_e3(sheet_quantity(pool.rpg(id), Quantity::Xp)), &pool.hp(id));
    if (aw.levelsGained == 0) return 0u;
    npc_spend_attrs(pool.rpg(id), seed, &pool.hp(id));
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

void reservoir_put(NpcId* slots, int cap, int& seen, NpcId id, std::uint32_t t32,
                   std::uint32_t salt) {
    if (seen < cap) {
        slots[seen] = id;
    } else {
        const std::uint32_t j = hash3(id, t32, salt) % static_cast<std::uint32_t>(seen + 1);
        if (j < static_cast<std::uint32_t>(cap)) slots[j] = id;
    }
    ++seen;
}

} // namespace

void MacroSim::init() {
    if (!block_) {
        std::size_t bytes = 0;
        for_each_column(*this, [&]<class T>(NpcColumn<T>&) { bytes += sizeof(T) * kNpcPoolSize; });
        block_.reset(std::calloc(bytes, 1));
        if (!block_) std::abort();
        std::byte* at = static_cast<std::byte*>(block_.get());
        for_each_column(*this, [&]<class T>(NpcColumn<T>& col) {
            col.rows = reinterpret_cast<T*>(at);
            at += sizeof(T) * kNpcPoolSize;
        });
        std::fill_n(seenGen_.rows, kNpcPoolSize, kInvalidGen);
    } else {
        for_each_column(*this, [&]<class T>(NpcColumn<T>& col) {
            std::memset(static_cast<void*>(col.rows), 0, sizeof(T) * rows_);
        });
        std::fill_n(seenGen_.rows, rows_, kInvalidGen);
    }
    rows_ = 0;
    journeys_.clear();
    journeys_.shrink_to_fit();
    staleScratch_.clear();
    staleScratch_.shrink_to_fit();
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
    stats_ = MacroStats{};
}

void MacroSim::emit_event(const MacroEvent& e) {
    if (stepEventCount_ < kMacroEventCap) stepEvents_[stepEventCount_++] = e;
}

struct MacroStep {
    MacroSim& sim;
    NpcPool& pool;
    const MacroParams& params;
    const FloorColumn& floors;
    std::uint32_t stepUnits;
    float stepYearFrac;
    std::uint64_t prevWorldTick;
    std::uint64_t nextWorldTick;
    std::uint32_t nextClockUnits;
    std::uint64_t afterTenths;
    std::uint32_t t32;
    std::uint32_t target;
    const PerkMask& freePerks;

    std::uint32_t deaths = 0;
    std::uint32_t oldAgeDeaths = 0;
    std::uint32_t accidentDeaths = 0;
    std::uint32_t marriages = 0;
    std::uint32_t levelUps = 0;
    std::uint32_t births = 0;
    std::uint32_t blocked = 0;
    std::uint32_t departures = 0;
    std::uint32_t arrivals = 0;

    NpcId* parents;
    NpcId* singles;
    int fertile = 0;
    int singleCount = 0;

private:
    friend class MacroSim;

    struct Visit {
        NpcId id;
        std::uint32_t deltaUnits;
        float yearFrac;
        int age;
    };
    struct Row {
        const char* name;
        bool (*record)(MacroStep&, Visit&);
        void (*step)(MacroStep&);
    };

    static void records(MacroStep& s);
    static void die(MacroStep& s, NpcId id, int age, MacroEventKind kind);
    static void land(MacroStep& s);
    static void depart(MacroStep& s);

    static bool demography(MacroStep& s, Visit& v);
    static bool experience(MacroStep& s, Visit& v);
    static bool income(MacroStep& s, Visit& v);
    static bool seek_spouse(MacroStep& s, Visit& v);
    static void marry(MacroStep& s);
    static bool seek_parent(MacroStep& s, Visit& v);
    static void give_birth(MacroStep& s);
    static void migrate(MacroStep& s);
    static void age_relations(MacroStep& s);
    static void turn_year(MacroStep& s);

    static constexpr Row kRows[] = {
        {"demography", demography, nullptr},
        {"experience", experience, nullptr},
        {"income", income, nullptr},
        {"marriage", seek_spouse, marry},
        {"birth", seek_parent, give_birth},
        {"migration", nullptr, migrate},
        {"relations", nullptr, age_relations},
        {"calendar", nullptr, turn_year},
    };
};

void MacroStep::records(MacroStep& s) {
    MacroSim& m = s.sim;
    NpcPool& pool = s.pool;
    const std::uint32_t n = pool.count();
    const std::uint32_t budget =
        (s.params.demoBudgetPerTick == 0u || s.params.demoBudgetPerTick >= n)
            ? n
            : s.params.demoBudgetPerTick;
    const std::uint32_t stepUnits = s.stepUnits;
    const std::uint32_t nextClockUnits = s.nextClockUnits;
    NpcId id = n > 0u ? (m.demoCursor_ % n) : 0u;
    for (std::uint32_t k = 0; k < budget; ++k, id = (id + 1u) % n) {
        if (!pool.alive(id)) {
            m.traveling_[id] = 0;
            continue;
        }
        const std::uint16_t curGen = pool.generation(id);
        std::uint32_t deltaUnits = stepUnits;
        if (m.seenGen_[id] != curGen) {
            m.seenGen_[id] = curGen;
            m.ageUnits_[id] = 0;
            m.traveling_[id] = 0;
            m.lastVisitUnits_[id] = nextClockUnits;
        } else {
            deltaUnits = nextClockUnits - m.lastVisitUnits_[id];
            if (deltaUnits == 0u) deltaUnits = stepUnits;
            m.lastVisitUnits_[id] = nextClockUnits;
        }

        // Воплощённых ведёт живая симуляция: макро-проход иначе старил бы до смерти тело на экране
        if (pool.embodied(id)) continue;

        Visit v{id, deltaUnits,
                static_cast<float>(deltaUnits) / static_cast<float>(kMacroAgeUnitsPerYear),
                static_cast<int>(pool.age(id))};
        // Свёртка, а не цикл по kRows: через указатель из цикла хуки не встраиваются — шаг на 40 % дольше
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (void)(... && (kRows[I].record == nullptr || kRows[I].record(s, v)));
        }(std::make_index_sequence<std::size(kRows)>{});
    }
    if (n > 0u) m.demoCursor_ = id;
}

void MacroStep::die(MacroStep& s, NpcId id, int age, MacroEventKind kind) {
    const NpcHandle h = s.pool.handle(id);
    const std::int16_t fl = s.pool.floor(id);
    s.sim.traveling_[id] = 0;
    s.pool.kill(id);
    ++s.deaths;
    s.sim.emit_event(MacroEvent{s.nextWorldTick, h, kInvalidHandle, fl, kNoFloorLabel,
                                static_cast<std::uint16_t>(age), kind, 0});
}

bool MacroStep::demography(MacroStep& s, Visit& v) {
    MacroSim& m = s.sim;
    NpcPool& pool = s.pool;
    const MacroParams& p = s.params;
    const NpcId id = v.id;
    const int oldAge = v.age;
    const int maxAge = static_cast<int>(p.maxAge);
    std::uint64_t u = static_cast<std::uint64_t>(m.ageUnits_[id]) +
                      static_cast<std::uint64_t>(v.deltaUnits);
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
    m.ageUnits_[id] = static_cast<std::uint16_t>(u);
    pool.age(id) = static_cast<std::uint8_t>(age);
    v.age = age;

    if (age > oldAge && oldAge < static_cast<int>(kAdultAge)) {
        pool.height_mm(id) = height_for_age(static_cast<std::uint8_t>(age), hash2(id, p.seed));
    }

    if (age >= maxAge) {
        die(s, id, age, MacroEventKind::DeathOldAge);
        ++s.oldAgeDeaths;
        return false;
    }
    const float yp = year_death_prob(age, p);
    if (yp > 0.0f && rand01(hash3(id, s.t32, kSaltDeath ^ p.seed)) < yp * v.yearFrac) {
        die(s, id, age, MacroEventKind::DeathOldAge);
        ++s.oldAgeDeaths;
        return false;
    }
    if (age >= static_cast<int>(kAdultAge) && p.accidentRatePerYear > 0.0f &&
        rand01(hash3(id, s.t32, kSaltAccident ^ p.seed)) < p.accidentRatePerYear * v.yearFrac) {
        die(s, id, age, MacroEventKind::DeathAccident);
        ++s.accidentDeaths;
        return false;
    }
    return true;
}

bool MacroStep::experience(MacroStep& s, Visit& v) {
    NpcPool& pool = s.pool;
    const MacroParams& p = s.params;
    if (v.age >= static_cast<int>(kAdultAge) && p.liveXpPerYear > 0.0f) {
        const std::uint32_t t32 = s.t32;
        const std::uint32_t xpGrant =
            stochastic_round(p.liveXpPerYear * v.yearFrac, hash3(v.id, t32, kSaltXp ^ p.seed));
        std::uint8_t milestone = 0;
        s.levelUps += grant_cold_xp(pool, v.id, xpGrant, hash3(v.id, t32, kSaltGrowth ^ p.seed),
                                    s.freePerks, milestone);
        if (milestone > 0) {
            s.sim.emit_event(MacroEvent{s.nextWorldTick, pool.handle(v.id), kInvalidHandle,
                                        pool.floor(v.id), kNoFloorLabel,
                                        static_cast<std::uint16_t>(milestone),
                                        MacroEventKind::LevelMilestone, 0});
        }
    }
    return true;
}

bool MacroStep::income(MacroStep& s, Visit& v) {
    NpcPool& pool = s.pool;
    const MacroParams& p = s.params;
    if (v.age >= static_cast<int>(kAdultAge) && p.incomePerYearRub > 0.0f) {
        const std::uint32_t rub = stochastic_round(p.incomePerYearRub * v.yearFrac,
                                                   hash3(v.id, s.t32, kSaltIncome ^ p.seed));
        if (rub > 0u) {
            const std::int64_t sum = static_cast<std::int64_t>(pool.account(v.id)) +
                                     static_cast<std::int64_t>(rub);
            constexpr std::int64_t kMaxAcc =
                static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max());
            pool.account(v.id) = static_cast<std::int32_t>(sum > kMaxAcc ? kMaxAcc : sum);
        }
    }
    return true;
}

bool MacroStep::seek_spouse(MacroStep& s, Visit& v) {
    const MacroParams& p = s.params;
    if (v.age >= static_cast<int>(p.fertileLo) && v.age <= static_cast<int>(p.fertileHi) &&
        p.familyRatePerYear > 0.0f &&
        s.pool.find_relation(v.id, RelKind::Spouse, true) == kInvalidNpc) {
        reservoir_put(s.singles, kSingleReservoir, s.singleCount, v.id, s.t32,
                      kSaltFamily ^ p.seed);
    }
    return true;
}

void MacroStep::marry(MacroStep& s) {
    NpcPool& pool = s.pool;
    const std::uint32_t sFamily = kSaltFamily ^ s.params.seed;
    const int nSingles = s.singleCount < kSingleReservoir ? s.singleCount : kSingleReservoir;
    if (!(s.params.familyRatePerYear > 0.0f) || nSingles < 2) return;
    const float pairProb = s.params.familyRatePerYear * s.stepYearFrac;
    bool paired[kSingleReservoir] = {};
    for (int i = 0; i < nSingles; ++i) {
        if (paired[i]) continue;
        const NpcId a = s.singles[i];
        if (!pool.alive(a) || pool.embodied(a)) continue;
        if (rand01(hash3(a, s.t32, sFamily)) >= pairProb) continue;
        const std::int16_t flA = pool.floor(a);
        const std::uint8_t sexA = pool.sex(a);
        int partnerIdx = -1;
        for (int j = i + 1; j < nSingles; ++j) {
            if (paired[j]) continue;
            const NpcId b = s.singles[j];
            if (!pool.alive(b) || pool.embodied(b)) continue;
            if (pool.floor(b) != flA) continue;
            if (sexA != SexUnset && pool.sex(b) == sexA) continue;
            partnerIdx = j;
            break;
        }
        if (partnerIdx < 0) continue;
        const NpcId b = s.singles[partnerIdx];
        paired[i] = true;
        paired[partnerIdx] = true;
        pool.set_relation(a, b, kRelFriendly, RelKind::Spouse);
        pool.set_relation(b, a, kRelFriendly, RelKind::Spouse);
        ++s.marriages;
        s.sim.emit_event(MacroEvent{s.nextWorldTick, pool.handle(a), pool.handle(b), flA,
                                    kNoFloorLabel, 0u, MacroEventKind::Marriage, 0});
    }
}

bool MacroStep::seek_parent(MacroStep& s, Visit& v) {
    const MacroParams& p = s.params;
    if (v.age >= static_cast<int>(p.fertileLo) && v.age <= static_cast<int>(p.fertileHi))
        reservoir_put(s.parents, kReservoir, s.fertile, v.id, s.t32, kSaltParent ^ p.seed);
    return true;
}

void MacroStep::give_birth(MacroStep& s) {
    MacroSim& m = s.sim;
    NpcPool& pool = s.pool;
    const MacroParams& p = s.params;
    const int nRes = s.fertile < kReservoir ? s.fertile : kReservoir;
    if (nRes <= 0) return;
    const std::uint32_t sParent = kSaltParent ^ p.seed;
    const std::uint32_t sBaby = kSaltBaby ^ p.seed;
    const std::uint32_t living = pool.alive();
    const std::uint32_t target = s.target;

    float expected = static_cast<float>(s.deaths);
    expected += static_cast<float>(living) * p.growthRatePerYear * s.stepYearFrac;
    if (target > living) {
        expected += static_cast<float>(target - living) *
                    p.recoverGainPerYear * s.stepYearFrac;
    } else if (living > target) {
        expected -= static_cast<float>(living - target) *
                    p.recoverGainPerYear * s.stepYearFrac;
    }
    const float ceiling =
        static_cast<float>(s.deaths) +
        static_cast<float>(living) * p.maxGrowthPerYear * s.stepYearFrac;
    if (!std::isfinite(expected)) expected = 0.0f;
    if (std::isfinite(ceiling) && expected > ceiling) expected = ceiling;
    if (expected < 0.0f) expected = 0.0f;

    std::uint32_t whole = stochastic_round(expected, hash3(s.t32, 0u, kSaltBirth ^ p.seed));

    std::uint32_t room = pool.reserve_remaining();
    room = room > p.reserveFloor ? room - p.reserveFloor : 0u;
    if (whole > room) {
        s.blocked = whole - room;
        whole = room;
    }

    for (std::uint32_t k = 0; k < whole; ++k) {
        const std::uint32_t pick =
            hash3(s.t32, k + 1u, sParent) % static_cast<std::uint32_t>(nRes);
        const NpcId parent = s.parents[pick];
        const NpcId spouse = pool.find_relation(parent, RelKind::Spouse, true);
        const NpcId baby = pool.spawn();
        if (baby == kInvalidNpc) {
            s.blocked += whole - k;
            break;
        }
        if (m.rows_ < baby + 1u) m.rows_ = baby + 1u;

        m.ageUnits_[baby] = 0;
        m.lastVisitUnits_[baby] = s.nextClockUnits;
        m.seenGen_[baby] = pool.generation(baby);
        m.traveling_[baby] = 0;
        const std::uint32_t babyRoll = hash3(baby, s.t32, sBaby);
        RecordBirth b;
        b.sex = (hash3(s.t32, k, sBaby) & 1u) ? SexFemale : SexMale;
        b.heightMm = height_for_age(static_cast<std::uint8_t>(0), babyRoll);
        b.floor = pool.floor(parent);
        b.cx = pool.cx(parent);
        b.cy = pool.cy(parent);
        b.cz = pool.cz(parent);
        b.look = baby;
        b.faction = pool.faction(parent);
        b.brainRoll = hash3(baby, s.t32, kSaltBrain ^ p.seed);
        b.sheet = random_rpg(1, baby);
        const std::array<char, kNameLen> parentSur = pool.surname(parent);
        const NameRoll nm = roll_name(b.sex, babyRoll, parentSur.data());
        b.name = nm.name;
        b.surname = nm.surname;
        birth_record(pool, baby, b);
        if (p.familyRatePerYear > 0.0f) {
            link_newborn_family(pool, baby, parent, spouse);
        }
        m.emit_event(MacroEvent{s.nextWorldTick, pool.handle(baby), pool.handle(parent),
                                pool.floor(baby), kNoFloorLabel, 0u, MacroEventKind::Birth,
                                0});
        ++s.births;
    }
}

void MacroStep::migrate(MacroStep& s) {
    // Посадка — вне ворот миграции: выключи её на ходу, и летящие застрянут с traveling_
    land(s);
    depart(s);
}

void MacroStep::land(MacroStep& s) {
    MacroSim& m = s.sim;
    NpcPool& pool = s.pool;
    if (m.journeys_.empty()) return;
    m.staleScratch_.clear();
    std::size_t w = 0;
    for (std::size_t r = 0; r < m.journeys_.size(); ++r) {
        const MacroSim::Journey j = m.journeys_[r];
        if (!pool.alive(j.id)) {
            m.traveling_[j.id] = 0;
            continue;
        }
        // Слот переработан: traveling_ не сносить — новый жилец мог уже выехать; добивается после
        if (pool.generation(j.id) != j.gen) {
            m.staleScratch_.emplace_back(j.id);
            continue;
        }
        if (j.etaWorldTick > s.nextWorldTick) {
            m.journeys_[w++] = j;
            continue;
        }
        m.traveling_[j.id] = 0;
        if (pool.embodied(j.id)) continue;
        const std::int16_t fromFloor = pool.floor(j.id);
        pool.set_floor(j.id, j.toFloor);
        ++s.arrivals;
        if (s.params.travelXpPerTrip > 0u && pool.age(j.id) >= kAdultAge) {
            std::uint8_t milestone = 0;
            s.levelUps += grant_cold_xp(pool, j.id, s.params.travelXpPerTrip,
                                        hash3(j.id, s.t32, (kSaltGrowth ^ s.params.seed) ^ 0x17u),
                                        s.freePerks, milestone);
            if (milestone > 0) {
                m.emit_event(MacroEvent{s.nextWorldTick, pool.handle(j.id), kInvalidHandle,
                                        j.toFloor, fromFloor,
                                        static_cast<std::uint16_t>(milestone),
                                        MacroEventKind::LevelMilestone, 0});
            }
        }
        m.emit_event(MacroEvent{s.nextWorldTick, pool.handle(j.id), kInvalidHandle,
                                j.toFloor, fromFloor, 0u, MacroEventKind::Migration, 0});
    }
    m.journeys_.resize(w);
    for (const NpcId sid : m.staleScratch_) {
        if (!m.traveling_[sid]) continue;
        bool hasLive = false;
        for (const MacroSim::Journey& liveJ : m.journeys_) {
            if (liveJ.id == sid) {
                hasLive = true;
                break;
            }
        }
        if (!hasLive) m.traveling_[sid] = 0;
    }
}

void MacroStep::depart(MacroStep& s) {
    MacroSim& m = s.sim;
    NpcPool& pool = s.pool;
    const MacroParams& p = s.params;
    if (!(s.floors.count >= 2u && p.migrateRatePerYear > 0.0f)) return;
    const std::uint32_t total = pool.count();
    std::uint32_t budget = p.migrateRecordsPerTick;
    if (budget > total) budget = total;
    if (budget == 0u) return;
    const float visitYears =
        s.stepYearFrac * static_cast<float>(total) / static_cast<float>(budget);
    const float departProb = p.migrateRatePerYear * visitYears;
    const std::uint32_t inFlight = static_cast<std::uint32_t>(m.journeys_.size());
    const std::uint32_t room = p.maxJourneys > inFlight ? p.maxJourneys - inFlight : 0u;
    const std::uint32_t nFloors = s.floors.count;
    const std::uint32_t sMigrate = kSaltMigrate ^ p.seed;
    const std::uint32_t sDest = kSaltDest ^ p.seed;
    const std::uint32_t sEta = kSaltEta ^ p.seed;

    NpcId id = m.migCursor_ % total;
    for (std::uint32_t k = 0; k < budget; ++k, id = (id + 1u) % total) {
        if (!pool.alive(id) || pool.embodied(id) || m.traveling_[id]) continue;
        // continue, не break: break заморозил бы курсор у капа, остаток пула не обходился бы
        if (s.departures >= room) continue;
        if (rand01(hash3(id, s.t32, sMigrate)) >= departProb) continue;

        const std::int16_t cur = pool.floor(id);
        int ci = -1;
        for (std::uint32_t f = 0; f < nFloors; ++f)
            if (s.floors.numbers[f] == cur) ci = static_cast<int>(f);

        const std::uint32_t h = hash3(id, s.t32, sDest);
        std::int16_t dst = 0;
        int dz = 1;
        if (ci < 0) {
            dst = s.floors.numbers[h % nFloors];
        } else {
            std::uint32_t d = h % (nFloors - 1u);
            if (d >= static_cast<std::uint32_t>(ci)) ++d;
            dst = s.floors.numbers[d];
            dz = static_cast<int>(dst) - static_cast<int>(cur);
            if (dz < 0) dz = -dz;
        }

        const float jitter = 0.8f + rand01(hash3(id, s.t32, sEta)) * 0.55f;
        float travelDays =
            (p.travelBaseDays + p.travelPerFloorDays * static_cast<float>(dz)) * jitter;
        if (!std::isfinite(travelDays) || travelDays < 0.0f) travelDays = 0.0f;
        if (travelDays > 36500.0f) travelDays = 36500.0f;
        std::uint64_t travelTenths = static_cast<std::uint64_t>(
            travelDays * static_cast<float>(kTenthsPerDay) + 0.5f);
        if (travelTenths == 0ull) travelTenths = 1ull;
        std::uint64_t travelWorldTicks = static_cast<std::uint64_t>(
            (travelDays / static_cast<float>(kDaysPerYear)) * static_cast<float>(kYearTicks) +
            0.5f);
        if (travelWorldTicks < kMacroStepTicks) travelWorldTicks = kMacroStepTicks;

        MacroSim::Journey j{};
        j.id = id;
        j.toFloor = dst;
        j.gen = pool.generation(id);
        j.etaTenths = sat_add_u64(s.afterTenths, travelTenths);
        j.etaWorldTick = sat_add_u64(s.nextWorldTick, travelWorldTicks);
        m.journeys_.emplace_back(j);
        m.traveling_[id] = 1;
        ++s.departures;
    }
    m.migCursor_ = id;
}

void MacroStep::age_relations(MacroStep& s) {
    const std::uint64_t days =
        calendar_day(s.nextWorldTick) - calendar_day(s.prevWorldTick);
    if (days == 0u) return;
    NpcPool& pool = s.pool;
    const std::uint32_t n = pool.count();
    for (NpcId id = 0; id < n; ++id) {
        if (!pool.alive(id)) continue;
        for (Relationship& r : pool.rel_[id]) {
            if (r.days == 0u) continue;
            if (r.days > days) {
                r.days = static_cast<std::uint8_t>(r.days - days);
            } else if (r.kind == RelKind::None) {
                r = Relationship{};
            } else {
                r.affinity = 0;
                r.days = 0;
            }
        }
    }
}

void MacroStep::turn_year(MacroStep& s) {
    if (!calendar_year_border(s.prevWorldTick, s.nextWorldTick)) return;
    const std::uint32_t newYear = static_cast<std::uint32_t>(calendar_year(s.nextWorldTick));
    s.sim.emit_event(MacroEvent{s.nextWorldTick, kInvalidHandle, kInvalidHandle, kNoFloorLabel,
                                kNoFloorLabel,
                                static_cast<std::uint16_t>(newYear > 65535u ? 65535u : newYear),
                                MacroEventKind::YearTurned, 0});
}

MacroStats MacroSim::step_world(NpcPool& pool, std::uint64_t simTick,
                                const MacroParams& params,
                                const FloorColumn& floors) {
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
    const std::uint64_t targetTenths = calendar_day_tenths(targetTick);
    const std::uint64_t tenthsAdvance =
        targetTenths >= beforeTenths ? (targetTenths - beforeTenths) : 0ull;

    const std::uint32_t n = pool.count();
    if (rows_ < n) rows_ = n;
    if (journeys_.capacity() < params.maxJourneys)
        journeys_.reserve(params.maxJourneys);
    stepEventCount_ = 0;
    if (latchedTarget_ == 0u) latchedTarget_ = pool.alive();
    const PerkMask freePerks = perk_free_mask();
    NpcId parents[kReservoir] = {};
    NpcId singles[kSingleReservoir] = {};

    MacroStep s{.sim = *this,
           .pool = pool,
           .params = params,
           .floors = floors,
           .stepUnits = stepUnits,
           .stepYearFrac = calendar_year_frac(deltaTicks),
           .prevWorldTick = worldTick_,
           .nextWorldTick = sat_add_u64(worldTick_, deltaTicks),
           .nextClockUnits = clockUnits_ + stepUnits,
           .afterTenths = sat_add_u64(dayTenths_, tenthsAdvance),
           .t32 = static_cast<std::uint32_t>(tick_),
           .target = params.targetPopulation != 0u ? params.targetPopulation : latchedTarget_,
           .freePerks = freePerks,
           .parents = parents,
           .singles = singles};
    MacroStep::records(s);
    for (const MacroStep::Row& row : MacroStep::kRows)
        if (row.step != nullptr) row.step(s);

    ++tick_;
    worldTick_ = s.nextWorldTick;
    clockUnits_ = s.nextClockUnits;
    dayTenths_ = s.afterTenths;
    elapsedYearUnits_ =
        sat_add_u64(elapsedYearUnits_, static_cast<std::uint64_t>(stepUnits));

    cumBirths_ += s.births;
    cumDeaths_ += s.deaths;
    cumOldAgeDeaths_ += s.oldAgeDeaths;
    cumAccidentDeaths_ += s.accidentDeaths;
    cumMarriages_ += s.marriages;
    cumLevelUps_ += s.levelUps;
    cumArrivals_ += s.arrivals;

    stats_.living = pool.alive();
    stats_.deaths = s.deaths;
    stats_.births = s.births;
    stats_.birthsBlocked = s.blocked;
    stats_.departures = s.departures;
    stats_.arrivals = s.arrivals;
    stats_.inTransit = static_cast<std::uint32_t>(journeys_.size());
    stats_.reserveRemaining = pool.reserve_remaining();
    stats_.target = s.target;
    stats_.tick = tick_;
    stats_.dayTenths = dayTenths_;
    stats_.worldTick = worldTick_;
    stats_.year = static_cast<std::uint32_t>(calendar_year(worldTick_));
    stats_.marriages = s.marriages;
    stats_.levelUps = s.levelUps;
    stats_.accidentDeaths = s.accidentDeaths;
    stats_.eventsEmitted = stepEventCount_;
    return stats_;
}

namespace {

struct DumpHead {
    std::uint32_t magic;
    std::uint32_t layout;
    std::uint32_t rows;
    std::uint32_t journeys;
    std::uint32_t recycled;
    std::uint32_t freeHead;
    std::uint32_t freeTail;
    std::uint32_t freeCount;
    std::uint32_t recycle;
    std::uint32_t clockUnits;
    std::uint32_t migCursor;
    std::uint32_t demoCursor;
    std::uint32_t latchedTarget;
    std::uint32_t pad;
    std::uint64_t tick;
    std::uint64_t worldTick;
    std::uint64_t dayTenths;
    std::uint64_t elapsedYearUnits;
    std::uint64_t cumBirths;
    std::uint64_t cumDeaths;
    std::uint64_t cumOldAgeDeaths;
    std::uint64_t cumAccidentDeaths;
    std::uint64_t cumMarriages;
    std::uint64_t cumLevelUps;
    std::uint64_t cumArrivals;
};
static_assert(std::has_unique_object_representations_v<DumpHead>);

} // namespace

std::uint32_t MacroSim::dump_layout(const NpcPool& pool, std::size_t& rowBytes) const {
    static_assert(std::has_unique_object_representations_v<Journey>);
    static_assert(std::has_unique_object_representations_v<FloorColumn>);
    std::uint32_t layout = 2166136261u;
    auto measure = [&]<class T>(const NpcColumn<T>&) {
        static_assert(std::has_unique_object_representations_v<T>);
        rowBytes += sizeof(T);
        layout = (layout ^ static_cast<std::uint32_t>(sizeof(T))) * 16777619u;
    };
    NpcPool::for_each_record_column(pool, measure);
    for_each_column(*this, measure);
    layout = (layout ^ static_cast<std::uint32_t>(sizeof(FloorColumn))) * 16777619u;
    layout = (layout ^ kPersonaPrint) * 16777619u;
    return (layout ^ static_cast<std::uint32_t>(sizeof(Journey))) * 16777619u;
}

void MacroSim::dump(const NpcPool& pool, const FloorColumn& floors,
                    std::vector<std::uint8_t>& out) const {
    const std::uint32_t rows = pool.count_;
    std::size_t rowBytes = 0;
    const std::uint32_t layout = dump_layout(pool, rowBytes);

    DumpHead h{};
    h.magic = kMacroDumpMagic;
    h.layout = layout;
    h.rows = rows;
    h.journeys = static_cast<std::uint32_t>(journeys_.size());
    h.recycled = pool.recycled_;
    h.freeHead = pool.freeHead_;
    h.freeTail = pool.freeTail_;
    h.freeCount = pool.freeCount_;
    h.recycle = pool.recycle_ ? 1u : 0u;
    h.clockUnits = clockUnits_;
    h.migCursor = migCursor_;
    h.demoCursor = demoCursor_;
    h.latchedTarget = latchedTarget_;
    h.tick = tick_;
    h.worldTick = worldTick_;
    h.dayTenths = dayTenths_;
    h.elapsedYearUnits = elapsedYearUnits_;
    h.cumBirths = cumBirths_;
    h.cumDeaths = cumDeaths_;
    h.cumOldAgeDeaths = cumOldAgeDeaths_;
    h.cumAccidentDeaths = cumAccidentDeaths_;
    h.cumMarriages = cumMarriages_;
    h.cumLevelUps = cumLevelUps_;
    h.cumArrivals = cumArrivals_;

    out.resize(sizeof(DumpHead) + rowBytes * rows + sizeof(FloorColumn) +
               journeys_.size() * sizeof(Journey));
    std::uint8_t* at = out.data();
    std::memcpy(at, &h, sizeof h);
    at += sizeof h;
    std::uint8_t* const flags = at;
    auto put = [&]<class T>(const NpcColumn<T>& col) {
        std::memcpy(at, static_cast<const void*>(col.rows), sizeof(T) * rows);
        at += sizeof(T) * rows;
    };
    NpcPool::for_each_record_column(pool, put);
    for (std::uint32_t i = 0; i < rows; ++i) {
        flags[i] &= static_cast<std::uint8_t>(~NpcEmbodied);
        if ((flags[i] & NpcAlive) == 0) flags[i] &= static_cast<std::uint8_t>(~NpcPlayer);
    }
    for_each_column(*this, put);
    std::memcpy(at, &floors, sizeof(FloorColumn));
    at += sizeof(FloorColumn);
    if (!journeys_.empty())
        std::memcpy(at, journeys_.data(), journeys_.size() * sizeof(Journey));
}

bool MacroSim::raise(NpcPool& pool, FloorColumn& floors, const std::uint8_t* bytes,
                     std::size_t n) {
    if (!bytes || n < sizeof(DumpHead)) return false;
    DumpHead h{};
    std::memcpy(&h, bytes, sizeof h);
    std::size_t rowBytes = 0;
    const std::uint32_t layout = dump_layout(pool, rowBytes);
    if (h.magic != kMacroDumpMagic || h.layout != layout || h.rows > kNpcPoolSize ||
        h.journeys > kNpcPoolSize)
        return false;
    if (n != sizeof(DumpHead) + rowBytes * h.rows + sizeof(FloorColumn) +
                 static_cast<std::size_t>(h.journeys) * sizeof(Journey))
        return false;

    pool.init();
    init();
    const std::uint8_t* at = bytes + sizeof h;
    auto take = [&]<class T>(NpcColumn<T>& col) {
        std::memcpy(static_cast<void*>(col.rows), at, sizeof(T) * h.rows);
        at += sizeof(T) * h.rows;
    };
    NpcPool::for_each_record_column(pool, take);
    for (NpcId i = 0; i < h.rows; ++i)
        if (pool.brain(i) >= kBrainCount) return false;
    for_each_column(*this, take);
    std::memcpy(&floors, at, sizeof(FloorColumn));
    at += sizeof(FloorColumn);
    journeys_.resize(h.journeys);
    if (h.journeys != 0u)
        std::memcpy(journeys_.data(), at, static_cast<std::size_t>(h.journeys) * sizeof(Journey));

    pool.count_ = h.rows;
    pool.recycled_ = h.recycled;
    pool.freeHead_ = h.freeHead;
    pool.freeTail_ = h.freeTail;
    pool.freeCount_ = h.freeCount;
    pool.recycle_ = h.recycle != 0u;
    pool.rebuild_derived();
    rows_ = h.rows;
    tick_ = h.tick;
    worldTick_ = h.worldTick;
    dayTenths_ = h.dayTenths;
    clockUnits_ = h.clockUnits;
    migCursor_ = h.migCursor;
    demoCursor_ = h.demoCursor;
    latchedTarget_ = h.latchedTarget;
    elapsedYearUnits_ = h.elapsedYearUnits;
    cumBirths_ = h.cumBirths;
    cumDeaths_ = h.cumDeaths;
    cumOldAgeDeaths_ = h.cumOldAgeDeaths;
    cumAccidentDeaths_ = h.cumAccidentDeaths;
    cumMarriages_ = h.cumMarriages;
    cumLevelUps_ = h.cumLevelUps;
    cumArrivals_ = h.cumArrivals;
    stepEventCount_ = 0;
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
        " avg_age=%.1f emb=%" PRIu32 " tr=%" PRIu32 ") | "
        "fam=%" PRIu32 " married=%" PRIu32 " links=%" PRIu32 "/%" PRIu32 " | "
        "rpg=lv%.2f(max%" PRIu32 ") perks=%" PRIu32 " acc=%.0f | "
        "yr=%.2f rate/1k/yr=+%.1f/-%.1f (b=%" PRIu64 " d=%" PRIu64
        " old=%" PRIu64 " acc=%" PRIu64 " m=%" PRIu64 " lvup=%" PRIu64 ")",
        d.calendar.year,
        static_cast<std::uint32_t>(d.calendar.shiftInYear), kShiftsPerYear,
        static_cast<std::uint32_t>(d.calendar.cycleInYear), kCyclesPerYear,
        static_cast<std::uint32_t>(d.calendar.stepInYear), kMacroStepsPerYear,
        d.living, d.target, d.children, d.adults, d.elders, d.avgAge,
        d.embodied, d.inTransit,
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
