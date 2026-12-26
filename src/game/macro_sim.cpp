#include "game/macro_sim.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>

#include "core/rng.h"
#include "game/body_mesh_table.h"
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
constexpr std::uint32_t kSaltHair     = 0x04a17c3u;
constexpr std::uint32_t kSaltFamily   = 0x0fa3117u;
constexpr std::uint32_t kSaltXp       = 0x0e89031u;
constexpr std::uint32_t kSaltGrowth   = 0x090077bu;
constexpr std::uint32_t kSaltIncome   = 0x01c03e5u;

constexpr int kReservoir = 64;
constexpr int kSingleReservoir = 64;
constexpr std::uint8_t kAdultAge = 18;

float year_death_prob(int age, const MacroParams& p) {
    const int onset = static_cast<int>(p.mortalityOnset);
    const int ceiling = static_cast<int>(p.maxAge);
    if (age < onset) return 0.0f;
    if (ceiling <= onset) return p.mortalityPeak;
    const float span = static_cast<float>(ceiling - onset);
    const float t = static_cast<float>(age - onset) / span;
    return p.mortalityPeak * t * t;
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

void grant_cold_xp(NpcPool& pool, NpcId id, std::uint32_t xpAmount, const GrowthLot* lot) {
    if (xpAmount == 0u) return;
    sheet_grow(pool.sheet(id), xpAmount,
               quantity_e3(sheet_quantity(pool.rpg(id), Quantity::Xp)), lot);
}

std::uint32_t handle_of(const NpcPool& pool, NpcId id) {
    return npc_handle(id, pool.generation(id));
}

NpcId kin_of(const NpcPool& pool, NpcId id, RelKind kind, bool lead) {
    NpcId found = kInvalidNpc;
    pairs_each(pool.pairs(), handle_of(pool, id), [&](const PairView& v) {
        const NpcId other = npc_handle_id(v.other);
        if (found == kInvalidNpc && v.kind == kind && v.lead == lead && pool.alive(other))
            found = other;
    });
    return found;
}

void link_newborn_family(NpcPool& pool, NpcId baby, NpcId parent, NpcId spouse,
                         std::uint64_t tick) {
    // братья — живые дети ведущего родителя, первые четыре; список снят до записи: запись двигает книгу
    NpcId sibs[4];
    int nSibs = 0;
    pairs_each(pool.pairs(), handle_of(pool, parent), [&](const PairView& v) {
        const NpcId other = npc_handle_id(v.other);
        if (nSibs < 4 && v.kind == RelKind::Parent && v.lead && other != baby && pool.alive(other))
            sibs[nSibs++] = other;
    });
    PairBook& book = pool.pairs();
    const std::uint32_t child = handle_of(pool, baby);
    pairs_near(book, handle_of(pool, parent), child, kRelFriendly, kRelFriendly, RelKind::Parent, tick);
    if (spouse != kInvalidNpc && spouse != parent && pool.alive(spouse))
        pairs_near(book, handle_of(pool, spouse), child, kRelFriendly, kRelFriendly, RelKind::Parent,
                   tick);
    for (int i = 0; i < nSibs; ++i)
        pairs_near(book, child, handle_of(pool, sibs[i]), kRelFriendly / 2, kRelFriendly / 2,
                   RelKind::Sibling, tick);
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

}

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
    demoCursor_ = 0;
    latchedTarget_ = 0;
}

struct MacroStep {
    MacroSim& sim;
    NpcPool& pool;
    const MacroParams& params;
    float stepYearFrac;
    std::uint32_t nextClockUnits;
    std::uint32_t t32;
    std::uint32_t target;
    const PerkMask& freePerks;
    NpcId seat;
    std::uint64_t tick;

    std::uint32_t deaths = 0;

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
    static void die(MacroStep& s, NpcId id);

    static bool demography(MacroStep& s, Visit& v);
    static bool experience(MacroStep& s, Visit& v);
    static bool income(MacroStep& s, Visit& v);
    static bool seek_spouse(MacroStep& s, Visit& v);
    static void marry(MacroStep& s);
    static bool seek_parent(MacroStep& s, Visit& v);
    static void give_birth(MacroStep& s);

    static constexpr Row kRows[] = {
        {"demography", demography, nullptr},
        {"experience", experience, nullptr},
        {"income", income, nullptr},
        {"marriage", seek_spouse, marry},
        {"birth", seek_parent, give_birth},
    };
};

void MacroStep::records(MacroStep& s) {
    MacroSim& m = s.sim;
    NpcPool& pool = s.pool;
    const std::uint32_t n = pool.count();
    const std::uint32_t budget = std::min(s.params.demoBudgetPerTick, n);
    const std::uint32_t nextClockUnits = s.nextClockUnits;
    NpcId id = n > 0u ? (m.demoCursor_ % n) : 0u;
    for (std::uint32_t k = 0; k < budget; ++k, id = (id + 1u) % n) {
        if (!pool.alive(id)) continue;
        const std::uint16_t curGen = pool.generation(id);
        std::uint32_t deltaUnits = 1u;
        if (m.seenGen_[id] != curGen) {
            m.seenGen_[id] = curGen;
            m.ageUnits_[id] = 0;
            m.lastVisitUnits_[id] = nextClockUnits;
        } else {
            deltaUnits = nextClockUnits - m.lastVisitUnits_[id];
            m.lastVisitUnits_[id] = nextClockUnits;
        }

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

void MacroStep::die(MacroStep& s, NpcId id) {
    s.pool.kill(id);
    ++s.deaths;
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
    age_record(pool, id, static_cast<std::uint8_t>(age),
               hash2(pool.handle(id), kSaltHair ^ p.seed));
    v.age = age;

    if (age > oldAge && oldAge < static_cast<int>(kAdultAge)) {
        pool.height_mm(id) =
            height_for_age(pool.body(id), static_cast<std::uint8_t>(age), hash2(id, p.seed));
    }

    // Запись с телом на этаже убивает только этаж: pool.kill оставил бы тело без здоровья, урон по нему не идёт
    if (pool.embodied(id)) return true;
    if (age >= maxAge) {
        die(s, id);
        return false;
    }
    const float yp = year_death_prob(age, p);
    if (yp > 0.0f && rand01(hash3(id, s.t32, kSaltDeath ^ p.seed)) < yp * v.yearFrac) {
        die(s, id);
        return false;
    }
    if (age >= static_cast<int>(kAdultAge) && p.accidentRatePerYear > 0.0f &&
        rand01(hash3(id, s.t32, kSaltAccident ^ p.seed)) < p.accidentRatePerYear * v.yearFrac) {
        die(s, id);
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
        const GrowthLot lot{hash3(v.id, t32, kSaltGrowth ^ p.seed), s.freePerks};
        grant_cold_xp(pool, v.id, xpGrant, v.id != s.seat ? &lot : nullptr);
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
        kin_of(s.pool, v.id, RelKind::Spouse, true) == kInvalidNpc &&
        kin_of(s.pool, v.id, RelKind::Spouse, false) == kInvalidNpc) {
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
        if (!pool.alive(a)) continue;
        if (rand01(hash3(a, s.t32, sFamily)) >= pairProb) continue;
        const std::int16_t flA = pool.floor(a);
        const std::uint8_t sexA = pool.sex(a);
        int partnerIdx = -1;
        for (int j = i + 1; j < nSingles; ++j) {
            if (paired[j]) continue;
            const NpcId b = s.singles[j];
            if (!pool.alive(b)) continue;
            if (pool.floor(b) != flA) continue;
            if (sexA != SexUnset && pool.sex(b) == sexA) continue;
            partnerIdx = j;
            break;
        }
        if (partnerIdx < 0) continue;
        const NpcId b = s.singles[partnerIdx];
        paired[i] = true;
        paired[partnerIdx] = true;
        pairs_near(pool.pairs(), handle_of(pool, a), handle_of(pool, b), kRelFriendly, kRelFriendly,
                   RelKind::Spouse, s.tick);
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
    if (whole > room) whole = room;

    for (std::uint32_t k = 0; k < whole; ++k) {
        const std::uint32_t pick =
            hash3(s.t32, k + 1u, sParent) % static_cast<std::uint32_t>(nRes);
        const NpcId parent = s.parents[pick];
        NpcId spouse = kin_of(pool, parent, RelKind::Spouse, true);
        if (spouse == kInvalidNpc) spouse = kin_of(pool, parent, RelKind::Spouse, false);
        const NpcId baby = pool.spawn();
        if (baby == kInvalidNpc) break;
        if (m.rows_ < baby + 1u) m.rows_ = baby + 1u;

        m.ageUnits_[baby] = 0;
        m.lastVisitUnits_[baby] = s.nextClockUnits;
        m.seenGen_[baby] = pool.generation(baby);
        const std::uint32_t babyRoll = hash3(baby, s.t32, sBaby);
        RecordBirth b;
        b.sex = (hash3(s.t32, k, sBaby) & 1u) ? SexFemale : SexMale;
        b.body = pool.body_kind(parent);
        b.heightMm = height_for_age(mob_def(b.body), static_cast<std::uint8_t>(0), babyRoll);
        b.floor = pool.floor(parent);
        b.cx = pool.cx(parent);
        b.cy = pool.cy(parent);
        b.cz = pool.cz(parent);
        b.faction = pool.faction(parent);
        b.roll = hash3(baby, s.t32, kSaltBrain ^ p.seed);
        b.sheet = random_rpg(1, baby, mob_def(b.body));
        const std::array<char, kNameLen> parentSur = pool.surname(parent);
        const NameRoll nm = roll_name(b.sex, babyRoll, parentSur.data());
        b.name = nm.name;
        b.surname = nm.surname;
        birth_record(pool, baby, b);
        if (p.familyRatePerYear > 0.0f) {
            link_newborn_family(pool, baby, parent, spouse, s.tick);
        }
    }
}

void MacroSim::step_world(NpcPool& pool, std::uint64_t simTick, const MacroParams& params,
                          NpcId seat) {
    const std::uint32_t clockUnits = static_cast<std::uint32_t>(calendar_macro_index(simTick));
    const std::uint32_t n = pool.count();
    if (rows_ < n) rows_ = n;
    if (latchedTarget_ == 0u) latchedTarget_ = pool.alive();
    const PerkMask freePerks = perk_free_mask();
    NpcId parents[kReservoir] = {};
    NpcId singles[kSingleReservoir] = {};

    MacroStep s{.sim = *this,
           .pool = pool,
           .params = params,
           .stepYearFrac = calendar_year_frac(kMacroStepTicks),
           .nextClockUnits = clockUnits,
           .t32 = clockUnits - 1u,
           .target = latchedTarget_,
           .freePerks = freePerks,
           .seat = seat,
           .tick = simTick,
           .parents = parents,
           .singles = singles};
    MacroStep::records(s);
    for (const MacroStep::Row& row : MacroStep::kRows)
        if (row.step != nullptr) row.step(s);
}

namespace {

struct DumpHead {
    std::uint32_t magic;
    std::uint32_t layout;
    std::uint32_t rows;
    std::uint32_t freeHead;
    std::uint32_t freeTail;
    std::uint32_t freeCount;
    std::uint32_t demoCursor;
    std::uint32_t latchedTarget;
    std::uint32_t pairs;
};
static_assert(std::has_unique_object_representations_v<DumpHead>);

}

std::uint32_t MacroSim::dump_layout(const NpcPool& pool, std::size_t& rowBytes) const {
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
    layout = (layout ^ static_cast<std::uint32_t>(sizeof(PairWire))) * 16777619u;
    return (layout ^ kPersonaPrint) * 16777619u;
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
    h.freeHead = pool.freeHead_;
    h.freeTail = pool.freeTail_;
    h.freeCount = pool.freeCount_;
    h.demoCursor = demoCursor_;
    h.latchedTarget = latchedTarget_;
    h.pairs = pool.pairs().count;

    out.resize(sizeof(DumpHead) + rowBytes * rows + sizeof(FloorColumn) + sizeof(PairWire) * h.pairs);
    std::uint8_t* at = out.data();
    std::memcpy(at, &h, sizeof h);
    at += sizeof h;
    std::uint8_t* const flags = at;
    auto put = [&]<class T>(const NpcColumn<T>& col) {
        std::memcpy(at, static_cast<const void*>(col.rows), sizeof(T) * rows);
        at += sizeof(T) * rows;
    };
    NpcPool::for_each_record_column(pool, put);
    for (std::uint32_t i = 0; i < rows; ++i)
        flags[i] &= static_cast<std::uint8_t>(~NpcEmbodied);
    for_each_column(*this, put);
    std::memcpy(at, &floors, sizeof(FloorColumn));
    at += sizeof(FloorColumn);
    std::vector<PairWire> wire(h.pairs);
    pairs_dump(pool.pairs(), wire.data());
    std::memcpy(at, wire.data(), sizeof(PairWire) * h.pairs);
}

bool MacroSim::raise(NpcPool& pool, FloorColumn& floors, const std::uint8_t* bytes,
                     std::size_t n) {
    if (!bytes || n < sizeof(DumpHead)) return false;
    DumpHead h{};
    std::memcpy(&h, bytes, sizeof h);
    std::size_t rowBytes = 0;
    const std::uint32_t layout = dump_layout(pool, rowBytes);
    if (h.magic != kMacroDumpMagic || h.layout != layout || h.rows > kNpcPoolSize)
        return false;
    if (n != sizeof(DumpHead) + rowBytes * h.rows + sizeof(FloorColumn) + sizeof(PairWire) * h.pairs)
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
        if (pool.brain(i) >= kBrainCount || pool.hair(i) > kBodyAtlasLayers) return false;
    for_each_column(*this, take);
    std::memcpy(&floors, at, sizeof(FloorColumn));
    at += sizeof(FloorColumn);
    std::vector<PairWire> wire(h.pairs);
    std::memcpy(wire.data(), at, sizeof(PairWire) * h.pairs);
    if (!pairs_raise(pool.pairs(), wire.data(), h.pairs)) return false;

    pool.count_ = h.rows;
    pool.freeHead_ = h.freeHead;
    pool.freeTail_ = h.freeTail;
    pool.freeCount_ = h.freeCount;
    pool.rebuild_derived();
    rows_ = h.rows;
    demoCursor_ = h.demoCursor;
    latchedTarget_ = h.latchedTarget;
    return true;
}

}
