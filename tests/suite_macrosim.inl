#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "core/rng.h"
#include "core/tick.h"
#include "game/chronicle.h"
#include "game/condition.h"
#include "game/conversation.h"
#include "game/desire.h"
#include "game/faction.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/macro_sim.h"
#include "game/npc_pool.h"
#include "game/population.h"
#include "game/session.h"
#include "game/witness.h"

static void test_macrosim_all() {
    static_assert(kSimHz == 125, "the sim is 125 Hz; 120 is the stale figure");
    static_assert(kMacroStepTicks == 256ull, "2^8 ticks = 2.048 s per macro step");
    static_assert(kMacroPeriodTicks == 256u, "macro period must be 2^8 ticks");
    static_assert(kMacroStepTicks * static_cast<std::uint64_t>(kSimStepMs) == 2048ull,
                  "2^8 ticks * 2^3 ms = 2^11 ms exact");
    static_assert(kShiftTicks == (1ull << 18), "shift is 2^18 ticks");
    static_assert(kYearTicks == (1ull << 22), "year is 2^22 ticks");
    static_assert(kMacroStepsPerYear == 16384ull, "2^14 macro steps per year");

    auto digest = [](NpcPool& p, const MacroSim& s) -> std::uint64_t {
        std::uint64_t h = 1469598103934665603ull;
        auto fold = [&h](std::uint64_t v) {
            h ^= v;
            h *= 1099511628211ull;
        };
        fold(p.count());
        fold(p.alive());
        fold(s.tick());
        fold(s.day_tenths());
        fold(s.in_transit());
        for (NpcId id = 0; id < p.count(); ++id) {
            fold(p.alive(id) ? 1u : 0u);
            fold(p.age(id));
            fold(p.sex(id));
            fold(p.level(id));
            fold(static_cast<std::uint16_t>(p.floor(id)));
            fold(p.faction(id));
            fold(static_cast<std::uint16_t>(p.hp(id)));
            fold(p.height_mm(id));
            fold(p.cx(id));
            fold(p.cy(id));
            fold(p.cz(id));
        }
        return h;
    };

    // The demo stack's shape: sparse and mostly BELOW the hub, which is the whole
    // reason destinations are drawn from a registered set instead of a [lo,hi] band.
    const std::int16_t kStack[5] = {-50, -14, 0, 14, 30};

    { // ---- 1. the population is stationary, and living never loses the dead ----
        NpcPool pool;
        pool.init();
        for (int i = 0; i < 5; ++i) {
            // 800 per floor, seeded as one contiguous id run each — the invariant the
            // social probe leans on ([macro_sim.cpp] kSocialProbeSpan).
            seed_uniform(pool, static_cast<int>(kStack[i]), 800u,
                                  100u + static_cast<std::uint32_t>(i));
        }
        CHECK(pool.count() == 4000u);
        CHECK(pool.alive() == 4000u);

        MacroSim sim;
        sim.init();
        MacroParams p{};   // targetPopulation 0 -> latch whatever the pool starts with

        std::uint32_t lo = 0xFFFFFFFFu;
        std::uint32_t hi = 0;
        std::uint32_t totalDeaths = 0;
        std::uint32_t totalBirths = 0;
        bool aliveMatches = true;
        bool targetLatched = true;
        std::uint32_t peakDeaths = 0;
        std::printf("  macrosim: population curve (4000 seeded, 7 days/tick, "
                    "target latched)\n");
        for (int t = 0; t < 400; ++t) {
            const MacroStats st = sim.step(pool, p);
            // THE bookkeeping invariant: the sweep's own tally must equal the pool's
            // maintained counter, every tick, or one of the two is lying.
            if (st.living != pool.alive()) aliveMatches = false;
            if (st.target != 4000u) targetLatched = false;
            if (st.living < lo) lo = st.living;
            if (st.living > hi) hi = st.living;
            if (st.deaths > peakDeaths) peakDeaths = st.deaths;
            totalDeaths += st.deaths;
            totalBirths += st.births;
            if (t % 50 == 0 || t == 399) {
                std::printf("    tick %3d  living %5u  deaths %4u  births %4u  "
                            "reserve %7u  day %.0f\n",
                            t, st.living, st.deaths, st.births, st.reserveRemaining,
                            static_cast<double>(st.dayTenths) * 0.1);
            }
        }
        CHECK(aliveMatches);
        CHECK(targetLatched);   // the latch fired once and never moved
        // Modelled band for this exact algorithm at n=4000 over 400 ticks (7.67
        // simulated years) is [+0.00%, +0.12%]; 2% is the guard rail, not the claim.
        CHECK(lo >= 4000u - 80u);
        CHECK(hi <= 4000u + 80u);
        // Slots consumed == births, because the pool never reclaims one.
        CHECK(pool.count() == 4000u + totalBirths);
        CHECK(pool.alive() == 4000u + totalBirths - totalDeaths);
        std::printf("    over 400 ticks: living %u..%u (target 4000), deaths %u, "
                    "births %u, peak deaths/tick %u, slots consumed %u of %u\n",
                    lo, hi, totalDeaths, totalBirths, peakDeaths,
                    pool.count() - 4000u, kNpcPoolSize - 4000u);
    }

    { // ---- 2. determinism, and the seed knob is actually live ----
        MacroParams p{};
        p.migrateRatePerYear = 4.0f;
        p.migrateRecordsPerTick = 256;

        std::uint64_t dA = 0;
        std::uint64_t dB = 0;
        {
            NpcPool a;
            NpcPool b;
            a.init();
            b.init();
            for (int i = 0; i < 5; ++i) {
                seed_uniform(a, static_cast<int>(kStack[i]), 400u, 7u + static_cast<std::uint32_t>(i));
                seed_uniform(b, static_cast<int>(kStack[i]), 400u, 7u + static_cast<std::uint32_t>(i));
            }
            CHECK(a.count() == b.count());

            MacroSim sa;
            MacroSim sb;
            sa.init();
            sb.init();
            sa.set_floors(kStack, 5u);
            sb.set_floors(kStack, 5u);
            CHECK(sa.floor_count() == 5u);

            for (int t = 0; t < 40; ++t) {
                const MacroStats x = sa.step(a, p);
                const MacroStats y = sb.step(b, p);
                if (x.living != y.living || x.deaths != y.deaths ||
                    x.births != y.births || x.departures != y.departures ||
                    x.arrivals != y.arrivals || x.inTransit != y.inTransit) {
                    CHECK(false);
                    break;
                }
            }
            dA = digest(a, sa);
            dB = digest(b, sb);
        }
        CHECK(dA == dB);

        {
            NpcPool c;
            c.init();
            for (int i = 0; i < 5; ++i) {
                seed_uniform(c, static_cast<int>(kStack[i]), 400u, 7u + static_cast<std::uint32_t>(i));
            }
            MacroSim sc;
            sc.init();
            sc.set_floors(kStack, 5u);
            MacroParams q = p;
            q.seed = p.seed ^ 0x5bd1e995u;
            for (int t = 0; t < 40; ++t) (void)sc.step(c, q);
            CHECK(digest(c, sc) != dA);
        }
        std::printf("    macrosim: 40 ticks x 2000 records, digest 0x%016llx reproduced exactly\n",
                    static_cast<unsigned long long>(dA));
    }

    { // ---- 3. migration is BOUNDED: the same work at 20x the population ----
        // Budgets deliberately small and the population deliberately large, so an O(n)
        // term would show as a departure count that tracks the pool size.
        MacroParams p{};
        p.migrateRecordsPerTick = 64;
        p.migrateRatePerYear = 20.0f;     // ~38% of every visited record departs
        p.maxJourneys = 128;              // caps the LANDING pass independently
        p.travelBaseDays = 0.5f;
        p.travelPerFloorDays = 0.0f;      // flat ETA, so landings bunch up

        double msSmall = 0.0;
        double msLarge = 0.0;
        for (int pass = 0; pass < 2; ++pass) {
            const std::uint32_t per = pass == 0 ? 400u : 8000u;   // 2,000 vs 40,000
            NpcPool pool;
            pool.init();
            for (int i = 0; i < 5; ++i) {
                seed_uniform(pool, static_cast<int>(kStack[i]), per,
                                      21u + static_cast<std::uint32_t>(i));
            }
            MacroSim sim;
            sim.init();
            sim.set_floors(kStack, 5u);

            bool bounded = true;
            std::uint32_t maxDep = 0;
            std::uint32_t maxArr = 0;
            const auto t0 = std::chrono::steady_clock::now();
            for (int t = 0; t < 60; ++t) {
                const MacroStats st = sim.step(pool, p);
                if (st.departures > p.migrateRecordsPerTick) bounded = false;
                if (st.inTransit > p.maxJourneys) bounded = false;
                if (st.arrivals > p.maxJourneys) bounded = false;
                if (st.departures > maxDep) maxDep = st.departures;
                if (st.arrivals > maxArr) maxArr = st.arrivals;
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double ms =
                std::chrono::duration<double, std::milli>(t1 - t0).count() / 60.0;
            if (pass == 0) msSmall = ms; else msLarge = ms;

            CHECK(bounded);
            CHECK(maxDep > 0u);            // it actually migrated
            CHECK(maxDep <= 64u);          // ...within the budget, at BOTH sizes
            CHECK(maxArr <= 128u);
            // Every label still legal and still in the registered set.
            bool inSet = true;
            for (NpcId id = 0; id < pool.count(); ++id) {
                if (!pool.alive(id)) continue;
                const int f = static_cast<int>(pool.floor(id));
                bool found = false;
                for (int i = 0; i < 5; ++i)
                    if (f == static_cast<int>(kStack[i])) found = true;
                if (!found) inSet = false;
            }
            CHECK(inSet);
            std::printf("    macrosim: %u records, budget 64/tick -> max departures "
                        "%u, max arrivals %u, %.3f ms/step\n",
                        pool.count(), maxDep, maxArr, ms);
        }
        std::printf("    macrosim: step cost 2,000 -> 40,000 records: %.3f -> %.3f "
                    "ms/step (20x population; the O(n) sweep, not the bounded pass)\n",
                    msSmall, msLarge);
    }

    { // ---- 4. a negative floor label survives a migration relabel ----
        // Mortality and births OFF, so the only thing that can change is the label:
        // any drift in count()/alive() here would be this block's own fault.
        NpcPool pool;
        pool.init();
        seed_uniform(pool, -50, 200u, 909u);
        CHECK(pool.count() == 200u);
        CHECK(pool.floor(0) == -50);
        CHECK(pool.floor(0) < 0);

        MacroSim sim;
        sim.init();
        sim.set_floors(kStack, 5u);

        MacroParams p{};
        p.maxAge = 255;
        p.mortalityPeak = 0.0f;
        p.accidentRatePerYear = 0.0f;
        p.migrateRatePerYear = 40.0f;
        p.migrateRecordsPerTick = 256;
        p.travelBaseDays = 0.1f;
        p.travelPerFloorDays = 0.0f;

        std::uint32_t dep = 0;
        std::uint32_t arr = 0;
        for (int t = 0; t < 60; ++t) {
            const MacroStats st = sim.step(pool, p);
            CHECK(st.deaths == 0u);
            CHECK(st.births == 0u);
            dep += st.departures;
            arr += st.arrivals;
        }
        CHECK(pool.count() == 200u);
        CHECK(pool.alive() == 200u);
        CHECK(dep == arr + sim.in_transit());
        CHECK(dep > 0u);

        int negatives = 0;
        int positives = 0;
        int offOrigin = 0;
        bool legal = true;
        for (NpcId id = 0; id < pool.count(); ++id) {
            const int f = static_cast<int>(pool.floor(id));
            if (f < kMinFloor || f > kMaxFloor) legal = false;
            bool found = false;
            for (int i = 0; i < 5; ++i)
                if (f == static_cast<int>(kStack[i])) found = true;
            if (!found) legal = false;
            if (f < 0) ++negatives;
            if (f > 0) ++positives;
            if (f != -50) ++offOrigin;
        }
        CHECK(legal);
        CHECK(offOrigin > 0);   // people actually moved
        CHECK(positives > 0);   // ...upward, across the sign boundary
        CHECK(negatives > 0);   // ...and a negative label still READS as negative
        std::printf("    macrosim: 200 records seeded on floor -50, %u departures / "
                    "%u arrivals -> %d still negative, %d positive, %d off origin\n",
                    dep, arr, negatives, positives, offOrigin);
    }


    { // ---- 6. the reserve floor stops births, and SAYS it stopped them ----
        NpcPool pool;
        pool.init();
        seed_uniform(pool, 0, 2000u, 55u);
        MacroSim sim;
        sim.init();

        MacroParams p{};
        p.targetPopulation = 4000u;         // a real deficit, so births are wanted
        p.reserveFloor = kNpcPoolSize;      // ...and no room at all to grant them
        const std::uint32_t before = pool.count();
        std::uint32_t blocked = 0;
        std::uint32_t born = 0;
        for (int t = 0; t < 20; ++t) {
            const MacroStats st = sim.step(pool, p);
            blocked += st.birthsBlocked;
            born += st.births;
            CHECK(st.target == 4000u);
        }
        CHECK(born == 0u);
        CHECK(blocked > 0u);                // the refusal is REPORTED, not silent
        CHECK(pool.count() == before);      // and no slot was consumed

        p.reserveFloor = 0u;
        const MacroStats open = sim.step(pool, p);
        CHECK(open.births > 0u);            // ...and births resume when there is room
        CHECK(open.birthsBlocked == 0u);
        CHECK(pool.count() == before + open.births);
        std::printf("    macrosim: reserve floor refused %u births over 20 ticks, "
                    "then %u landed once it was lifted\n",
                    blocked, open.births);
    }

    { // ---- 7. set_floors_from() reads the live registry, and rejects nonsense ----
        FloorRegistry reg;
        reg.assign(-50, static_cast<ModuleId>(0));
        reg.assign(-14, static_cast<ModuleId>(1));
        reg.assign(0, static_cast<ModuleId>(2));
        MacroSim sim;
        sim.init();
        CHECK(sim.floor_count() == 0u);     // init() clears the destination set
        sim.set_floors_from(reg);
        CHECK(sim.floor_count() == 3u);

        // Out-of-range and duplicate labels are dropped rather than indexed.
        const std::int16_t dirty[6] = {0, 0, 30, 30, -128, 127};
        sim.set_floors(dirty, 6u);
        CHECK(sim.floor_count() == 3u);     // {0, 30, 127}; -128 is below kMinFloor
        sim.set_floors(nullptr, 9u);
        CHECK(sim.floor_count() == 0u);
    }

    {
        const WorldCalendar c0 = calendar_at(0ull);
        CHECK(c0.year == 0u && c0.shiftInYear == 0u && c0.cycleInYear == 0u &&
              c0.stepInYear == 0u);
        const WorldCalendar cStep = calendar_at(kMacroStepTicks);
        CHECK(cStep.macroStep == 1ull && cStep.stepInShift == 1u && cStep.year == 0u);
        const WorldCalendar cShift = calendar_at(kShiftTicks);
        CHECK(cShift.shift == 1ull && cShift.shiftInYear == 1u &&
              cShift.shiftInCycle == 1u && cShift.stepInShift == 0u);
        const WorldCalendar cYear = calendar_at(kYearTicks);
        CHECK(cYear.year == 1u && cYear.shiftInYear == 0u && cYear.cycleInYear == 0u &&
              cYear.stepInYear == 0u);

        const std::uint64_t tProbe =
            3ull * kYearTicks + 5ull * kShiftTicks + 7ull * kMacroStepTicks + 13ull;
        const WorldCalendar cP = calendar_at(tProbe);
        CHECK(cP.year == 3u && cP.shiftInYear == 5u && cP.cycleInYear == 2u &&
              cP.shiftInCycle == 1u && cP.stepInShift == 7u);
        CHECK(cP.macroStep == tProbe / kMacroStepTicks);
        CHECK(cP.shift == tProbe / kShiftTicks);
        CHECK(cP.year == static_cast<std::uint32_t>(tProbe / kYearTicks));

        CHECK(calendar_macro_border(kMacroStepTicks - 1ull, kMacroStepTicks));
        CHECK(!calendar_macro_border(kMacroStepTicks, kMacroStepTicks));
        CHECK(calendar_shift_border(kShiftTicks - 1ull, kShiftTicks));
        CHECK(!calendar_shift_border(kShiftTicks, kShiftTicks + 1ull));
        CHECK(calendar_year_border(kYearTicks - 1ull, kYearTicks));
        CHECK(!calendar_year_border(kYearTicks, kYearTicks + kShiftTicks));
        CHECK(calendar_day_tenths(kYearTicks) == 3650ull);
        CHECK(calendar_day_tenths(3ull * kYearTicks) == 10950ull);
        static_assert(kMacroStepYearFrac * static_cast<float>(kMacroStepsPerYear) == 1.0f);
        float yearFracSum = kMacroStepYearFrac * static_cast<float>(kMacroStepsPerYear);
        CHECK(yearFracSum == 1.0f);
    }

    {
        NpcPool pool;
        pool.init();
        pool.set_recycling(true);
        const std::int16_t kWorldFloors[3] = {-14, 0, 6};
        for (int i = 0; i < 3; ++i) {
            seed_uniform(pool, static_cast<int>(kWorldFloors[i]), 400u,
                                  700u + static_cast<std::uint32_t>(i));
        }
        const NpcId storyElder = 0u;
        const NpcId storyChild = 500u;
        pool.age(storyElder) = 99u;
        pool.rpg(storyElder) = random_rpg(1u, storyElder);
        pool.hp(storyElder) = pool.max_hp(storyElder);
        const std::int32_t startElderAcc = pool.account(storyElder);
        const std::uint32_t startElderPerks = perks_taken(pool.rpg(storyElder));
        pool.set_story(storyElder, true);
        pool.age(storyChild) = 5u;
        const std::uint16_t startChildHeight = height_for_age(5u, hash2(storyChild, 0x9e3779b9u));
        pool.height_mm(storyChild) = startChildHeight;
        pool.set_story(storyChild, true);

        MacroSim sim;
        sim.init();
        sim.set_floors(kWorldFloors, 3u);
        Chronicle chron;
        chron.init();

        MacroParams p = MacroParams::world_calendar();
        p.reserveFloor = 0u;
        p.migrateRatePerYear = 1.5f;
        p.familyRatePerYear = 0.6f;

        constexpr std::uint64_t kBatchTicks = 64ull * kMacroStepTicks;
        constexpr std::uint32_t kSteps = static_cast<std::uint32_t>((3ull * kYearTicks) / kBatchTicks);

        std::uint32_t lo = 0xFFFFFFFFu;
        std::uint32_t hi = 0u;
        std::uint32_t yearTurnsSeen = 0u;
        bool aliveSynced = true;
        std::uint64_t curTick = 0ull;
        for (std::uint32_t s = 0; s < kSteps; ++s) {
            curTick += kBatchTicks;
            const MacroStats st = sim.step_world(pool, curTick, p);
            if (st.living != pool.alive()) aliveSynced = false;
            if (st.living < lo) lo = st.living;
            if (st.living > hi) hi = st.living;
            (void)chronicle_macro_ingest(chron, sim);
            for (std::uint32_t ei = 0; ei < sim.last_event_count(); ++ei) {
                if (sim.last_events()[ei].kind == MacroEventKind::YearTurned)
                    ++yearTurnsSeen;
            }
        }

        const std::uint64_t ticksBeforePause = sim.tick();
        (void)sim.step_world(pool, curTick, p);
        CHECK(sim.tick() == ticksBeforePause);

        const MacroDemographics endDem = macro_collect_demographics(pool, sim);
        CHECK(aliveSynced);
        CHECK(sim.world_clock() == 3ull * kYearTicks);
        CHECK(endDem.calendar.year == 3u && endDem.calendar.shiftInYear == 0u);
        CHECK(lo >= 1200u - 120u && hi <= 1200u + 120u);
        CHECK(pool.alive(storyElder));
        CHECK(pool.alive(storyChild));
        CHECK(pool.age(storyChild) == 8u);
        CHECK(pool.height_mm(storyChild) > startChildHeight);
        CHECK(endDem.storyPinned == 2u);
        CHECK(endDem.married > 0u && endDem.families > 0u);
        CHECK(endDem.parentLinks > 0u && endDem.childLinks > 0u);
        CHECK(endDem.cumMarriages > 0ull);
        CHECK(pool.rpg(storyElder).level > 1u);
        CHECK(perks_taken(pool.rpg(storyElder)) > startElderPerks);
        CHECK(pool.account(storyElder) > startElderAcc);
        CHECK(endDem.cumLevelUps > 0ull);
        CHECK(endDem.cumBirths > 0ull && endDem.cumDeaths > 0ull);
        CHECK(endDem.birthRatePer1kYear > 0.0f && endDem.deathRatePer1kYear > 0.0f);
        CHECK(yearTurnsSeen == 3u);
        CHECK(chron.macro_filed() > 0u && chron.macro_live() > 0u);
        const MacroEvent* lastYearEv = nullptr;
        for (std::uint32_t i = chron.macro_live(); i-- > 0u && lastYearEv == nullptr;)
            if (chron.macro_nth(i)->kind == MacroEventKind::YearTurned)
                lastYearEv = chron.macro_nth(i);
        CHECK(lastYearEv != nullptr);
        char evBuf[160] = {};
        const std::size_t evLen =
            lastYearEv ? macro_event_line(*lastYearEv, pool, evBuf, sizeof(evBuf)) : 0u;
        CHECK(evLen > 0u && std::strstr(evBuf, "year_turn") != nullptr);

        char sumBuf[512] = {};
        const std::size_t sumLen = macro_format_summary(endDem, sumBuf, sizeof(sumBuf));
        CHECK(sumLen > 0u && std::strstr(sumBuf, "[macro] cal=Y3") != nullptr);
        macro_probe_print(pool, sim);
    }

    {
        NpcPool poolA;
        poolA.init();
        seed_uniform(poolA, 0, 3000u, 111u);
        seed_uniform(poolA, 6, 3000u, 222u);
        const std::int16_t kTwo[2] = {0, 6};

        MacroSim simA;
        simA.init();
        simA.set_floors(kTwo, 2u);
        MacroParams p = MacroParams::world_calendar(0x12345678u);
        p.demoBudgetPerTick = 512u;
        p.reserveFloor = 0u;
        p.familyRatePerYear = 0.0f;
        p.migrateRatePerYear = 4.0f;

        std::uint64_t curTick = 0ull;
        bool synced = true;
        for (int i = 0; i < 20; ++i) {
            curTick += 16ull * kMacroStepTicks;
            const MacroStats st = simA.step_world(poolA, curTick, p);
            if (st.living != poolA.alive()) synced = false;
        }
        CHECK(synced);

        std::vector<std::uint8_t> poolBlob;
        std::vector<std::uint8_t> simBlob;
        poolA.save_rows(poolBlob);
        simA.save_state(simBlob);

        NpcPool poolB;
        poolB.init();
        CHECK(poolB.load_rows(poolBlob.data(), poolBlob.size()));
        MacroSim simB;
        simB.init();
        CHECK(simB.load_state(simBlob.data(), simBlob.size()));
        simB.set_floors(kTwo, 2u);
        CHECK(simB.world_clock() == simA.world_clock());
        CHECK(simB.cum_births() == simA.cum_births());
        CHECK(simB.cum_deaths() == simA.cum_deaths());
        CHECK(simB.cum_level_ups() == simA.cum_level_ups());
        CHECK(simB.elapsed_year_units() == simA.elapsed_year_units());
        CHECK(!simB.load_state(simBlob.data(), simBlob.size() - 1u));

        for (int i = 0; i < 5; ++i) {
            curTick += 16ull * kMacroStepTicks;
            (void)simA.step_world(poolA, curTick, p);
            (void)simB.step_world(poolB, curTick, p);
        }
        CHECK(digest(poolA, simA) == digest(poolB, simB));
    }

    {
        NpcPool emptyPool;
        emptyPool.init();
        MacroSim emptySim;
        emptySim.init();
        MacroParams pNan{};
        pNan.growthRatePerYear = std::numeric_limits<float>::quiet_NaN();
        pNan.recoverGainPerYear = std::numeric_limits<float>::infinity();
        pNan.maxGrowthPerYear = std::numeric_limits<float>::quiet_NaN();
        pNan.travelBaseDays = std::numeric_limits<float>::quiet_NaN();
        pNan.travelPerFloorDays = std::numeric_limits<float>::infinity();
        pNan.liveXpPerYear = std::numeric_limits<float>::infinity();
        const MacroStats stEmpty = emptySim.step(emptyPool, pNan);
        CHECK(stEmpty.living == 0u && stEmpty.births == 0u && stEmpty.deaths == 0u &&
              stEmpty.inTransit == 0u);
        const MacroDemographics dEmpty = macro_collect_demographics(emptyPool, emptySim);
        CHECK(dEmpty.living == 0u && dEmpty.avgAge == 0.0f && dEmpty.birthRatePer1kYear == 0.0f &&
              dEmpty.deathRatePer1kYear == 0.0f);

        NpcPool poolChunk;
        poolChunk.init();
        seed_uniform(poolChunk, 0, kNpcLazyChunk - 6u, 777u);
        MacroSim simChunk;
        simChunk.init();
        MacroParams pChunk{};
        pChunk.targetPopulation = kNpcLazyChunk + 100u;
        pChunk.reserveFloor = 0u;
        pChunk.recoverGainPerYear = 5.0f;
        pChunk.maxGrowthPerYear = 2.0f;
        pChunk.daysPerTick = 30;
        (void)simChunk.step(poolChunk, pChunk);
        CHECK(poolChunk.count() > kNpcLazyChunk &&
              poolChunk.surname(poolChunk.count() - 1u)[0] != '\0');

        NpcPool poolSat;
        poolSat.init();
        const NpcId storyNpc = poolSat.spawn();
        poolSat.age(storyNpc) = 20u;
        poolSat.set_story(storyNpc, true);
        MacroSim simSat;
        simSat.init();
        MacroParams pSat{};
        pSat.stepTicks = std::numeric_limits<std::uint64_t>::max() - 10ull;
        (void)simSat.step(poolSat, pSat);
        (void)simSat.step(poolSat, pSat);
        CHECK(simSat.world_clock() == std::numeric_limits<std::uint64_t>::max());

        MacroSim simHugeDays;
        simHugeDays.init();
        MacroParams pHugeDays{};
        pHugeDays.stepTicks = 0ull;
        pHugeDays.daysPerTick = std::numeric_limits<std::int32_t>::max();
        pHugeDays.maxAge = 100u;
        (void)simHugeDays.step(poolSat, pHugeDays);
        CHECK(poolSat.alive(storyNpc) && poolSat.age(storyNpc) == 100u);

        NpcPool poolTrA;
        poolTrA.init();
        seed_uniform(poolTrA, 0, 200u, 321u);
        const std::int16_t kPair[2] = {0, 6};
        MacroSim simTrA;
        simTrA.init();
        simTrA.set_floors(kPair, 2u);
        MacroParams pTr{};
        pTr.maxAge = 255u;
        pTr.mortalityPeak = 0.0f;
        pTr.accidentRatePerYear = 0.0f;
        pTr.familyRatePerYear = 0.0f;
        pTr.migrateRatePerYear = 80.0f;
        pTr.migrateRecordsPerTick = 200u;
        pTr.travelBaseDays = 20.0f;
        pTr.travelPerFloorDays = 0.0f;
        pTr.daysPerTick = 1;
        (void)simTrA.step(poolTrA, pTr);

        std::vector<std::uint8_t> trPoolBlob;
        std::vector<std::uint8_t> trSimBlob;
        poolTrA.save_rows(trPoolBlob);
        simTrA.save_state(trSimBlob);

        std::vector<std::uint8_t> badRows(116u, 0u);
        badRows[0] = 0x32u;
        badRows[1] = 0x43u;
        badRows[2] = 0x53u;
        badRows[3] = 0x4Du;
        badRows[108] = static_cast<std::uint8_t>(kNpcPoolSize & 0xFFu);
        badRows[109] = static_cast<std::uint8_t>((kNpcPoolSize >> 8) & 0xFFu);
        badRows[110] = static_cast<std::uint8_t>((kNpcPoolSize >> 16) & 0xFFu);
        badRows[111] = static_cast<std::uint8_t>((kNpcPoolSize >> 24) & 0xFFu);
        MacroSim simBad;
        simBad.init();
        CHECK(!simBad.load_state(badRows.data(), badRows.size()));

        std::vector<std::uint8_t> badFloor = trSimBlob;
        if (badFloor.size() >= 20u) {
            badFloor[badFloor.size() - 20u] = 0x00u;
            badFloor[badFloor.size() - 19u] = 0x80u;
        }
        CHECK(!simBad.load_state(badFloor.data(), badFloor.size()));

        NpcPool poolTrB;
        poolTrB.init();
        (void)poolTrB.load_rows(trPoolBlob.data(), trPoolBlob.size());
        MacroSim simTrB;
        simTrB.init();
        (void)simTrB.load_state(trSimBlob.data(), trSimBlob.size());
        simTrB.set_floors(kPair, 2u);
        CHECK(simTrA.in_transit() > 0u && simTrB.in_transit() == simTrA.in_transit());

        pTr.migrateRatePerYear = 0.0f;
        pTr.daysPerTick = 60;
        (void)simTrB.step(poolTrB, pTr);
        CHECK(simTrB.in_transit() == 0u);
        CHECK(simTrB.cum_arrivals() > 0ull);
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        World world;
        FloorRooms rooms;
        Chronicle chron;
        chron.init();
        FactionRelations rel{};
        rel.reset();

        const std::uint8_t kOwn = static_cast<std::uint8_t>(Faction::Own);
        const std::uint8_t kCit = static_cast<std::uint8_t>(Faction::Citizens);

        const NpcId actorId = pool.spawn();
        pool.faction(actorId) = static_cast<std::uint16_t>(Faction::Own);
        pool.hp(actorId) = 100;
        pool.rpg(actorId) = neutral_rpg();
        const Entity actor = embody_as_player(reg, pool, actorId, 0);
        reg.get<Transform>(actor).pos = vec3{1.0f, 40.0f, 4.0f};

        const NpcId witId = pool.spawn();
        pool.faction(witId) = static_cast<std::uint16_t>(Faction::Citizens);
        pool.hp(witId) = 100;
        pool.rpg(witId) = neutral_rpg();
        const Entity wit = embody(reg, pool, witId, 0);
        reg.get<Transform>(wit).pos = vec3{kWorldExtent - 1.0f, 40.0f, 4.0f};

        const NpcId vic1 = pool.spawn();
        pool.faction(vic1) = static_cast<std::uint16_t>(Faction::Citizens);
        const NpcHandle vic1H = pool.handle(vic1);
        pool.kill(vic1);

        const std::int8_t beforeWrap = rel.at(kOwn, kCit);
        deed_publish(bus, kVerbKill, actor, vic1H, vec3{1.0f, 40.0f, 4.0f}, 10u);
        const WitnessTick wtWrap = witness_step(reg, pool, rel, bus, rooms, chron, world, 0, 0, 10u);
        CHECK(wtWrap.witnessed == 1u && wtWrap.changes == 1u);
        CHECK(rel.at(kOwn, kCit) == beforeWrap - 15);
        bus.clear();

        const std::uint32_t chronBeforeDup = chron.live();
        deed_publish(bus, kVerbKill, actor, vic1H, vec3{1.0f, 40.0f, 4.0f}, 20u);
        deed_publish(bus, kVerbKill, actor, vic1H, vec3{1.0f, 40.0f, 4.0f}, 20u);
        const WitnessTick wtDup = witness_step(reg, pool, rel, bus, rooms, chron, world, 0, 0, 20u);
        CHECK(wtDup.deeds == 1u && wtDup.witnessed == 1u && wtDup.changes == 1u);
        CHECK(chron.live() == chronBeforeDup + 1u);
        bus.clear();

        const float qNan = std::numeric_limits<float>::quiet_NaN();
        reg.get<Transform>(wit).pos = vec3{qNan, 40.0f, 4.0f};
        deed_publish(bus, kVerbKill, actor, vic1H, vec3{1.0f, 40.0f, 4.0f}, 21u);
        const WitnessTick wtNan = witness_step(reg, pool, rel, bus, rooms, chron, world, 0, 0, 21u);
        CHECK(wtNan.witnessed == 0u && wtNan.changes == 0u);
        bus.clear();

        reg.get<Transform>(wit).pos = vec3{kWorldExtent - 1.0f, 40.0f, 4.0f};
        if (auto* box = reg.try_get<AABB>(wit)) box->half = vec3{qNan, qNan, qNan};
        deed_publish(bus, kVerbKill, actor, vic1H, vec3{1.0f, 40.0f, 4.0f}, 22u);
        const WitnessTick wtNanBox =
            witness_step(reg, pool, rel, bus, rooms, chron, world, 0, 0, 22u);
        CHECK(wtNanBox.witnessed == 1u);
        if (auto* box = reg.try_get<AABB>(wit)) box->half = vec3{0.4f, 0.4f, 0.9f};
        bus.clear();

        deed_publish(bus, kVerbKill, entt::null, vic1H, vec3{1.0f, 40.0f, 4.0f}, 23u);
        const WitnessTick wtNull = witness_step(reg, pool, rel, bus, rooms, chron, world, 0, 0, 23u);
        CHECK(wtNull.witnessed == 0u && wtNull.changes == 0u);
        bus.clear();

        pool.set_recycling(true);
        pool.kill(witId);
        for (int tries = 0; tries < 4 && !pool.alive(witId); ++tries) {
            const NpcId r = pool.spawn();
            pool.faction(r) = static_cast<std::uint16_t>(Faction::Citizens);
        }
        deed_publish(bus, kVerbKill, actor, vic1H, vec3{1.0f, 40.0f, 4.0f}, 24u);
        const WitnessTick wtStaleWit =
            witness_step(reg, pool, rel, bus, rooms, chron, world, 0, 0, 24u);
        CHECK(wtStaleWit.witnessed == 0u && wtStaleWit.changes == 0u);
        bus.clear();

        const NpcId freshWitId = pool.spawn();
        pool.faction(freshWitId) = static_cast<std::uint16_t>(Faction::Citizens);
        pool.hp(freshWitId) = 100;
        pool.rpg(freshWitId) = neutral_rpg();
        const Entity freshWit = embody(reg, pool, freshWitId, 0);
        reg.get<Transform>(freshWit).pos = vec3{3.0f, 40.0f, 4.0f};

        const NpcId vic2 = pool.spawn();
        pool.faction(vic2) = static_cast<std::uint16_t>(Faction::Citizens);
        const NpcHandle staleVicH = pool.handle(vic2);
        pool.kill(vic2);
        for (int tries = 0; tries < 4 && !pool.alive(vic2); ++tries) {
            const NpcId r = pool.spawn();
            pool.faction(r) = static_cast<std::uint16_t>(Faction::Citizens);
        }
        rel.reset();
        const std::int8_t beforeRecVic = rel.at(kOwn, kCit);
        deed_publish(bus, kVerbKill, actor, staleVicH, vec3{1.0f, 40.0f, 4.0f}, 25u);
        const WitnessTick wtRecVic =
            witness_step(reg, pool, rel, bus, rooms, chron, world, 0, 0, 25u);
        CHECK(wtRecVic.witnessed == 1u && rel.at(kOwn, kCit) == beforeRecVic - 10);
        bus.clear();
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        Desires desires;
        std::uint64_t tick = 1000u;

        const NpcId pid = pool.spawn();
        pool.hp(pid) = 100;
        pool.rpg(pid) = neutral_rpg();
        const Entity pBody = embody_as_player(reg, pool, pid, 0);

        const NpcId cid = pool.spawn();
        pool.rpg(cid) = neutral_rpg();
        pool.hp(cid) = 30;
        pool.set_floor(cid, 0);
        (void)embody(reg, pool, cid, 0);

        CondView cv{};
        cv.body.reg = &reg;
        cv.body.pool = &pool;
        cv.body.tick = &tick;

        const NeedAsk ask = desire_need(pool, cid, 77u);
        CHECK(ask.need == Urgent::Wounded && item_valid(ask.target) && ask.amount > 0u);

        DesireCtx dc{&cv, &reg, &pool, &desires, &bus, pBody, cid, tick};
        const DesireTalk tAsk = desire_talk(dc);
        CHECK(tAsk.outcome == DesireOutcome::Asked && item_valid(tAsk.target) && tAsk.amount > 0u);

        (void)inventory_give(pool.inventory(pid), tAsk.target, tAsk.amount);
        const DesireTalk tDone = desire_talk(dc);
        CHECK(tDone.outcome == DesireOutcome::Done && tDone.debt > 0u);

        const NpcHandle custH = pool.handle(cid);
        const NpcHandle execH = pool.handle(pid);
        desire_settle(desires, custH, execH, -50);
        CHECK(desire_debt(desires, custH, execH) == tDone.debt);
        CHECK(desire_debt(desires, custH, kInvalidHandle) == 0);
        desire_settle(desires, custH, execH, static_cast<std::int64_t>(tDone.debt));
        CHECK(desire_debt(desires, custH, execH) == 0);

        desire_sweep(desires, pool, 500u);
        dc.tick = 500u;
        const bool markedEarly = desire_marked(dc);
        CHECK(desires.rows.size() == 1u && !markedEarly);

        Desire corrupt{};
        corrupt.since = 1000u;
        corrupt.customer = custH;
        corrupt.executor = execH;
        corrupt.target = ObjectRef{ObjectKind::Item, 0, 0, 0u};
        corrupt.amount = 1u;
        corrupt.quest = kNoQuest;
        desires.rows.push_back(corrupt);
        desire_sweep(desires, pool, 1001u);
        const std::size_t afterCorruptSweep = desires.rows.size();
        pool.kill(cid);
        desire_sweep(desires, pool, 1002u);
        CHECK(afterCorruptSweep == 1u && desires.rows.empty());
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        Desires desires;
        SpeechMemory speech{};
        std::uint64_t tick = 3000u;

        const NpcId pid = pool.spawn();
        pool.hp(pid) = 100;
        pool.rpg(pid) = neutral_rpg();
        const Entity pBody = embody_as_player(reg, pool, pid, 0);

        const NpcId cid = pool.spawn();
        pool.hp(cid) = 100;
        pool.rpg(cid) = neutral_rpg();
        pool.set_floor(cid, 0);
        const Entity cBody = embody(reg, pool, cid, 0);

        CondView cv{};
        cv.body.reg = &reg;
        cv.body.pool = &pool;
        cv.body.tick = &tick;

        static_assert(kQuestCount >= 6u);
        CHECK(desire_need(pool, cid, 77u).need == Urgent::None);

        DesireCtx dc{&cv, &reg, &pool, &desires, &bus, pBody, cid, tick};
        CHECK(desire_marked(dc));
        const DesireTalk tAsk = desire_talk(dc);
        const QuestId q1 = desires.rows.empty() ? kNoQuest : desires.rows[0].quest;
        CHECK(tAsk.outcome == DesireOutcome::Asked && tAsk.need == Urgent::None &&
              q1 != kQuestFromNeed && q1 < kQuestCount &&
              kQuestTable[q1].source == QuestSource::Stock &&
              tAsk.target == item_of_row(kQuestTable[q1].stockItemRow) &&
              tAsk.amount == kQuestTable[q1].stockAmount &&
              tAsk.xp == kQuestTable[q1].fulfilXp);

        const DesireTalk tWait = desire_talk(dc);
        CHECK(tWait.outcome == DesireOutcome::Waiting);

        (void)inventory_give(pool.inventory(pid), tAsk.target, tAsk.amount);
        const std::int64_t unitVal =
            item_def(tAsk.target).value > 0 ? item_def(tAsk.target).value : 0;
        const std::uint32_t expectDebt = static_cast<std::uint32_t>(
            unitVal * static_cast<std::int64_t>(tAsk.amount) +
            static_cast<std::int64_t>(kQuestTable[q1].bonusValue));
        const DesireTalk tDone = desire_talk(dc);
        CHECK(tDone.outcome == DesireOutcome::Done && tDone.xp == kQuestTable[q1].fulfilXp &&
              tDone.debt == expectDebt &&
              inventory_count(pool.inventory(cid), tAsk.target) >= tAsk.amount);

        desire_settle(desires, pool.handle(cid), pool.handle(pid),
                      static_cast<std::int64_t>(tDone.debt));
        dc.tick = tick + kDesireRestTicks;
        const DesireTalk tNext = desire_talk(dc);
        const QuestId q2 = desires.rows.empty() ? kNoQuest : desires.rows[0].quest;
        CHECK(tNext.outcome == DesireOutcome::Asked && q2 != q1 && q2 < kQuestCount &&
              kQuestTable[q2].source == QuestSource::Stock);

        desires.rows.clear();
        char line[256] = {};
        ConvContext cc{&cv, &reg, &pool, pBody, cBody, cid, &speech, 7u, &desires, &bus,
                       dc.tick, line, sizeof(line)};
        ConvState st{};
        CHECK(conv_enter(cc, kVerbSocial, st));
        ConvOption opts[kConvMaxOptions]{};
        const std::size_t nOpts = conv_options(cc, st, opts, kConvMaxOptions);
        std::size_t desIdx = kConvMaxOptions;
        for (std::size_t i = 0; i < nOpts; ++i)
            if (opts[i].door == ConvDoor::Desire) {
                desIdx = i;
                break;
            }
        const ConvStep ds = desIdx < nOpts ? conv_choose(cc, st, desIdx) : ConvStep{};
        CHECK(desIdx < nOpts && ds.chosen && item_valid(st.item) && st.n > 0u && line[0] != '\0');

        desires.rows.clear();
        for (std::size_t i = 0; i < kQuestCount; ++i)
            if (kQuestTable[i].source == QuestSource::Stock)
                (void)inventory_give(pool.inventory(cid), item_of_row(kQuestTable[i].stockItemRow),
                                     kQuestTable[i].stockAmount);
        CHECK(!desire_marked(dc) && desire_talk(dc).outcome == DesireOutcome::NoNeed);
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        Desires desires;
        SpeechMemory speech{};
        std::uint64_t tick = 2000u;

        const NpcId pid = pool.spawn();
        const NpcId nid = pool.spawn();
        pool.hp(pid) = 100;
        pool.rpg(pid) = neutral_rpg();
        pool.hp(nid) = 100;
        pool.rpg(nid) = neutral_rpg();
        const ItemId rub = money_unit();
        if (rub != kInvalidItem) {
            (void)inventory_give(pool.inventory(pid), rub, 500u);
            (void)inventory_give(pool.inventory(nid), rub, 500u);
        }
        const ItemId diceItem = item_of_row(kCondTable[3].atoms[0].obj.id);
        if (item_valid(diceItem)) (void)inventory_give(pool.inventory(pid), diceItem, 1u);

        const Entity pBody = embody_as_player(reg, pool, pid, 0);
        const Entity nBody = embody(reg, pool, nid, 0);

        CondView cv{};
        cv.body.reg = &reg;
        cv.body.pool = &pool;
        cv.body.tick = &tick;

        char line[256] = {};
        ConvContext cc{&cv, &reg, &pool, pBody, nBody, nid, &speech, 42u, &desires, &bus, tick,
                       line, sizeof(line)};
        ConvState st{};

        const bool entered = conv_enter(cc, kVerbSocial, st);
        const DialogueId startNode = st.node;
        CHECK(entered && st.node < kDialogueCount);
        CHECK(conv_options(cc, st, nullptr, kConvMaxOptions) == 0u);

        ConvOption opts[kConvMaxOptions]{};
        const std::size_t nOpts = conv_options(cc, st, opts, kConvMaxOptions);
        CHECK(nOpts > 0u && nOpts <= kConvMaxOptions);

        std::size_t subs[kConvMaxOptions]{};
        std::size_t nSubs = 0;
        {
            const DialogueNode& mn = kDialogueNodes[startNode];
            for (std::size_t i = 0, seen = 0; i < mn.answerCount; ++i) {
                const DialogueAnswer& a = kDialogueAnswers[mn.firstAnswer + i];
                bool open = true;
                bool named = false;
                CondCtx cctx{&cv, pBody, nBody, kInvalidItem, 0};
                for (const CondId cid : a.anyOf) {
                    if (cid == kNoCond) continue;
                    named = true;
                    if (cond_eval(cctx, cid)) {
                        open = true;
                        break;
                    }
                    open = false;
                }
                if (!named) open = true;
                if (!open) continue;
                if (a.door == ConvDoor::None && a.next < kDialogueCount &&
                    kDialogueNodes[a.next].firstAnswer != mn.firstAnswer &&
                    nSubs < kConvMaxOptions)
                    subs[nSubs++] = seen;
                ++seen;
            }
        }
        const std::size_t subIdx = nSubs > 0u ? subs[0] : nOpts;
        if (subIdx < nOpts) (void)conv_choose(cc, st, subIdx);
        ConvOption subOpts[kConvMaxOptions]{};
        const std::size_t nSub = conv_options(cc, st, subOpts, kConvMaxOptions);
        CHECK(subIdx < nOpts && nSub > 0u && nSub <= kConvMaxOptions && line[0] != '\0');

        if (nSub > 0u) (void)conv_choose(cc, st, nSub - 1u);
        CHECK(st.node == startNode);

        std::size_t nBack = conv_options(cc, st, opts, kConvMaxOptions);
        std::size_t progIdx = kConvMaxOptions;
        for (std::size_t i = 0; i < nBack; ++i)
            if (opts[i].door == ConvDoor::Program) progIdx = i;
        for (std::size_t s = 0; progIdx == kConvMaxOptions && s < nSubs; ++s) {
            (void)conv_choose(cc, st, subs[s]);
            if (st.node == kNoDialogue) break;
            nBack = conv_options(cc, st, opts, kConvMaxOptions);
            for (std::size_t i = 0; i < nBack; ++i)
                if (opts[i].door == ConvDoor::Program) progIdx = i;
            if (progIdx == kConvMaxOptions && st.node < kDialogueCount &&
                kDialogueNodes[st.node].firstAnswer !=
                    kDialogueNodes[startNode].firstAnswer &&
                nBack > 0u) {
                (void)conv_choose(cc, st, nBack - 1u);
                nBack = conv_options(cc, st, opts, kConvMaxOptions);
            }
        }
        const ConvStep diceStep =
            progIdx < nBack ? conv_choose(cc, st, progIdx) : ConvStep{};
        CHECK(progIdx < nBack && diceStep.chosen && diceStep.door == ConvDoor::Program &&
              st.session != entt::null && session_live(reg, st.session));

        const Entity liveSess = st.session;
        pool.kill(nid);
        CHECK(conv_options(cc, st, opts, kConvMaxOptions) == 0u);

        const ConvStep deadStep = conv_choose(cc, st, 0u);
        CHECK(!deadStep.chosen && st.node == kNoDialogue && st.session == entt::null &&
              !reg.valid(liveSess) && line[0] == '\0');

        st.node = 200u;
        const ConvStep oobStep = conv_choose(cc, st, 0u);
        CHECK(!oobStep.chosen && st.node == kNoDialogue);
    }
}
