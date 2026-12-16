#include "game/samosbor.h"

static void test_samosbor_all() {
    { // ---- test_samosbor_variant_table ----
        // Sampling reproduces the weights, and every variant is reachable. A silent
        // off-by-one in the cumulative scan would strand the last row at 0 draws.
        SamosborRng rng{1234u};
        std::uint32_t hits[kSamosborVariantCount] = {};
        constexpr int kDraws = 121000;
        for (int i = 0; i < kDraws; ++i)
            ++hits[static_cast<std::size_t>(samosbor_pick_variant(rng))];
        int badHits = 0;
        for (std::size_t i = 0; i < kSamosborVariantCount; ++i) {
            CHECK_LOOP(badHits, hits[i] > 0);
            const double want = static_cast<double>(kSamosborVariants[i].weight) *
                                (static_cast<double>(kDraws) / kSamosborWeightTotal);
            const double got = static_cast<double>(hits[i]);
            CHECK_LOOP(badHits, std::fabs(got - want) < want * 0.10);
        }
        CHECK(badHits == 0);
    }

    { // ---- test_samosbor_depth_curve_is_monotonic ----
        float prev = -1.0f;
        for (int z = 0; z <= kFloorZSpan + 12; ++z) {
            const float duty = samosbor_duty01(z);
            CHECK(duty >= prev);
            prev = duty;

            // Depth is BIDIRECTIONAL: the roof at +50 is exactly as hostile as the
            // basement at -50. Nothing here may assume descent means negative.
            CHECK(samosbor_duty01(-z) == duty);

            // The two lerps the duty cycle is made of, each monotone on its own.
            if (z > 0) {
                CHECK(samosbor_duration_mean_ms(z) >= samosbor_duration_mean_ms(z - 1));
                CHECK(samosbor_cooldown_mean_ms(z) <= samosbor_cooldown_mean_ms(z - 1));
                CHECK(samosbor_duration_mean_ms(-z) == samosbor_duration_mean_ms(z));
                CHECK(samosbor_cooldown_mean_ms(-z) == samosbor_cooldown_mean_ms(z));
            }
        }
        // Strictly increasing over the live band, not merely non-decreasing: a flat
        // stretch would be a floor range where descending buys nothing.
        for (int z = 0; z < kFloorZSpan; ++z)
            CHECK(samosbor_duty01(z + 1) > samosbor_duty01(z));

        // ---- the endpoints ---------------------------------------------------
        // 30 s of hazard per 30 min at the surface: 30 / 1830 = 1.64%.
        CHECK(samosbor_duration_mean_ms(0) == 30u * 1000u);
        CHECK(samosbor_cooldown_mean_ms(0) == 30u * 60u * 1000u);
        CHECK(samosbor_duty01(0) > 0.014f);
        CHECK(samosbor_duty01(0) < 0.025f);

        // 15 min of hazard per 16 min at |z| = 50: 900 / 960 = 93.75%. A deep floor
        // is almost continuously in samosbor, and that IS the descent pressure.
        CHECK(samosbor_duration_mean_ms(50) == 15u * 60u * 1000u);
        CHECK(samosbor_cooldown_mean_ms(50) == 60u * 1000u);
        CHECK(samosbor_duty01(50) > 0.85f);
        CHECK(samosbor_duty01(-50) > 0.85f);
        CHECK(std::fabs(samosbor_duty01(50) - 0.9375f) < 0.001f);

        // The midpoint, so a future edit cannot satisfy both endpoints with a step
        // function and call it a curve. |z| = 25 is 7 min 45 s per 23 min 15 s.
        CHECK(std::fabs(samosbor_duty01(25) - 0.3333f) < 0.005f);

        // Roughly a 57x spread between the ends. The gradient is the whole feature.
        CHECK(samosbor_duty01(50) / samosbor_duty01(0) > 40.0f);
    }

    { // ---- test_samosbor_samplers_realize_the_curve ----
        const int zs[] = {0, 10, 25, 40, 50, -50};
        for (int z : zs) {
            SamosborRng rng{0xA5A5u + static_cast<std::uint32_t>(z * 7919)};
            double sumD = 0.0;
            constexpr int kSamples = 20000;
            for (int i = 0; i < kSamples; ++i)
                sumD += samosbor_duration_ms(z, SamosborVariant::Classic, rng);
            const double meanD = sumD / static_cast<double>(kSamples);
            const double wantD = static_cast<double>(samosbor_duration_mean_ms(z));
            CHECK(std::fabs(meanD - wantD) < wantD * 0.02);
        }

        SamosborRng rng{77u};
        bool durInBounds = true;
        for (int i = 0; i < 20000; ++i) {
            for (std::size_t v = 0; v < kSamosborVariantCount; ++v) {
                const std::uint32_t d =
                    samosbor_duration_ms(0, static_cast<SamosborVariant>(v), rng);
                // 30 s * 1.25 * 1.15 = 43.1 s is the widest a surface roll can go.
                if (d < kSamosborDurationFloorMs || d > 44u * 1000u) durInBounds = false;
            }
        }
        CHECK(durInBounds);

        bool slot50InBounds = true;
        for (std::uint64_t slot = 1; slot <= 200; ++slot) {
            const std::uint64_t slotStart = slot << kSamosborSlotShift;
            const SamosborScheduleSample s =
                samosbor_sample_at(0x5A303B0Du, 50, slotStart);
            if (!s.hasWave) { slot50InBounds = false; break; }
            if (s.waveStartTick < slotStart + ms_to_ticks(kSamosborMinIdleMs))
                slot50InBounds = false;
            if (s.cycleEndTick > slotStart + kSamosborSlotTicks)
                slot50InBounds = false;
        }
        CHECK(slot50InBounds);

        // The new-game timer is depth-independent 120..180 s (balance.md:102,
        // main.ts:3272) and every later gap comes off the curve instead.
        bool firstInBounds = true;
        std::uint32_t firstLo = 0xFFFFFFFFu, firstHi = 0;
        for (std::uint32_t i = 0; i < 5000u; ++i) {
            const SamosborScheduleSample s =
                samosbor_sample_at(0x9E3779B9u ^ i, 0, 0ull);
            const std::uint32_t first = static_cast<std::uint32_t>(
                s.activeStartTick * static_cast<std::uint64_t>(kSimStepMs));
            if (!s.hasWave || first < kSamosborFirstTimerMinMs ||
                first > kSamosborFirstTimerMaxMs)
                firstInBounds = false;
            firstLo = std::min(firstLo, first);
            firstHi = std::max(firstHi, first);
        }
        CHECK(firstInBounds);
        // And it actually spans the band rather than sitting on one endpoint.
        CHECK(firstLo < kSamosborFirstTimerMinMs + 2000u);
        CHECK(firstHi > kSamosborFirstTimerMaxMs - 2000u);

        // Variant durationMult actually reaches the duration. Meat (1.15) must
        // outlast maronary (0.82) on average by roughly 1.40x.
        double meat = 0.0, maronary = 0.0;
        for (int i = 0; i < 40000; ++i) {
            meat += samosbor_duration_ms(30, SamosborVariant::Meat, rng);
            maronary += samosbor_duration_ms(30, SamosborVariant::Maronary, rng);
        }
        const double ratio = meat / maronary;
        CHECK(ratio > 1.30 && ratio < 1.50);
    }

    { // ---- test_samosbor_state_machine ----
        constexpr std::uint32_t kSeed = 2026u;
        SamosborState st;
        samosbor_sync_floor(st, kSeed, 0, 0ull);
        CHECK(st.phase == static_cast<std::uint8_t>(SamosborPhase::Idle));
        CHECK(st.count == 0);
        CHECK(!samosbor_active(st));
        // Idle is the new-game timer minus the warning it ends with.
        CHECK(st.phaseMs >= kSamosborFirstTimerMinMs - kSamosborWarningMs);
        CHECK(st.phaseMs <= kSamosborFirstTimerMaxMs - kSamosborWarningMs);

        // Walk one full cycle at 16 ms and record the phase order and the dwell in
        // each phase. Deep floor, so the cycle is short enough to walk exactly.
        constexpr std::uint32_t kDt = 16;
        constexpr std::uint64_t kStepTicks = kDt / static_cast<std::uint32_t>(kSimStepMs);
        const int floorZ = -50;
        samosbor_sync_floor(st, kSeed, floorZ, 0ull);
        std::uint32_t dwell[static_cast<std::size_t>(SamosborPhase::Count)] = {};
        int warnings = 0, actives = 0, seals = 0, ends = 0, cycles = 0;
        std::uint8_t order[8] = {};
        int orderN = 0;
        order[orderN++] = st.phase;

        // Per-tick invariants accumulate into flags; one CHECK each after the walk.
        bool fromMatched = true, toMatched = true, changedMatched = true;
        bool orderFit = true;
        std::uint64_t tick = 0;
        for (int i = 0; i < 400000 && cycles < 1; ++i) {
            const std::uint8_t before = st.phase;
            const SamosborTransition tr =
                samosbor_step_floor(st, kSeed, floorZ, tick, tick + kStepTicks);
            tick += kStepTicks;
            dwell[before] += kDt;
            if (tr.from != before) fromMatched = false;
            if (tr.to != st.phase) toMatched = false;
            if (tr.changed != (tr.steps != 0)) changedMatched = false;
            if (tr.warningBegan) ++warnings;
            if (tr.activeBegan) ++actives;
            if (tr.sealed) ++seals;
            if (tr.activeEnded) ++ends;
            if (tr.cycleEnded) ++cycles;
            if (tr.changed) {
                if (orderN < 8) order[orderN++] = st.phase;
                else orderFit = false;
            }
        }
        CHECK(fromMatched);
        CHECK(toMatched);
        CHECK(changedMatched);
        CHECK(orderFit);

        // Idle -> Warning -> Active -> Aftermath -> Idle, no phase skipped.
        CHECK(orderN == 5);
        CHECK(order[0] == static_cast<std::uint8_t>(SamosborPhase::Idle));
        CHECK(order[1] == static_cast<std::uint8_t>(SamosborPhase::Warning));
        CHECK(order[2] == static_cast<std::uint8_t>(SamosborPhase::Active));
        CHECK(order[3] == static_cast<std::uint8_t>(SamosborPhase::Aftermath));
        CHECK(order[4] == static_cast<std::uint8_t>(SamosborPhase::Idle));

        CHECK(warnings == 1);
        CHECK(actives == 1);
        CHECK(ends == 1);
        CHECK(cycles == 1);
        CHECK(st.count == 1);
        // ONE seal per cycle, not a per-tick drain. Model it as a DoT and a 15-minute
        // samosbor at |z| = 50 deals 3600 HP instead of 4.
        CHECK(seals == 1);

        // Phase durations are what the constants say, within one tick.
        const std::size_t iW = static_cast<std::size_t>(SamosborPhase::Warning);
        const std::size_t iA = static_cast<std::size_t>(SamosborPhase::Active);
        const std::size_t iF = static_cast<std::size_t>(SamosborPhase::Aftermath);
        CHECK(dwell[iW] >= kSamosborWarningMs);
        CHECK(dwell[iW] < kSamosborWarningMs + kDt * 2);
        CHECK(dwell[iF] >= kSamosborAftermathMs);
        CHECK(dwell[iF] < kSamosborAftermathMs + kDt * 2);
        // Active dwell must be inside the |z| = 50 band: 15 min * 0.75 * 0.82 up to
        // 15 min * 1.25 * 1.15.
        CHECK(dwell[iA] > 550u * 1000u);
        CHECK(dwell[iA] < 1300u * 1000u);

        // A step that crosses no boundary reports nothing, so a caller can early-out
        // on !changed instead of diffing the phase itself.
        const SamosborTransition quiet =
            samosbor_step_floor(st, kSeed, floorZ, tick, tick + kStepTicks);
        CHECK(!quiet.changed);
        CHECK(quiet.steps == 0);
        CHECK(!quiet.warningBegan && !quiet.activeBegan && !quiet.sealed);
        CHECK(!quiet.activeEnded && !quiet.cycleEnded);
        CHECK(quiet.from == quiet.to);

        // dt == 0 is a no-op, not a transition. (A paused frame must not advance the
        // hazard clock.)
        const std::uint32_t before = st.phaseMs;
        const SamosborTransition zero =
            samosbor_step_floor(st, kSeed, floorZ, tick + kStepTicks, tick + kStepTicks);
        CHECK(!zero.changed);
        CHECK(st.phaseMs == before);

        // phase01 fills 0 -> 1 and never overshoots.
        CHECK(samosbor_phase01(st) >= 0.0f && samosbor_phase01(st) <= 1.0f);

        // A single huge dt is bounded, does not spin, and does not silently run
        // several samosbors. Four crossings is one cycle.
        SamosborState oneSlot;
        samosbor_sync_floor(oneSlot, kSeed, 50, 0ull);
        const SamosborTransition slotJump =
            samosbor_step_floor(oneSlot, kSeed, 50, 0ull, kSamosborSlotTicks);
        CHECK(slotJump.steps <= 4);
        CHECK(oneSlot.count <= 1);
        CHECK(oneSlot.phase < static_cast<std::uint8_t>(SamosborPhase::Count));

        SamosborState big;
        samosbor_sync_floor(big, kSeed, 50, 0ull);
        const SamosborTransition jump = samosbor_step_floor(
            big, kSeed, 50, 0ull,
            24ull * 60ull * 60ull * static_cast<std::uint64_t>(kSimHz));
        CHECK(jump.steps <= 20);
        CHECK(big.count <= 5);
        CHECK(big.phase < static_cast<std::uint8_t>(SamosborPhase::Count));

        // The seal moment carries the variant's shift: electric seals 14 s out,
        // maronary 8 s, classic 10 s.
        CHECK(samosbor_seal_before_end_ms(SamosborVariant::Classic) == 10u * 1000u);
        CHECK(samosbor_seal_before_end_ms(SamosborVariant::Electric) == 14u * 1000u);
        CHECK(samosbor_seal_before_end_ms(SamosborVariant::Maronary) == 8u * 1000u);
    }

    { // ---- test_samosbor_duty_cycle_end_to_end ----
        struct Case { int z; float lo; float hi; float tol; };
        const Case cases[] = {
            {  0, 0.010f, 0.030f, 0.05f},
            { 25, 0.28f,  0.39f,  0.05f},
            { 50, 0.78f,  0.94f,  0.12f},
            {-50, 0.78f,  0.94f,  0.12f},
        };
        for (const Case& c : cases) {
            constexpr std::uint32_t kSeeds = 4;
            constexpr std::uint64_t kStepTicks = kSimHz;
            constexpr std::uint64_t kDayTicks =
                24ull * 60ull * 60ull * static_cast<std::uint64_t>(kSimHz);
            std::uint64_t activeTicks = 0;
            std::uint64_t totalSteps = 0;
            std::uint32_t totalCycles = 0;
            for (std::uint32_t s = 0; s < kSeeds; ++s) {
                const std::uint32_t seed =
                    (0xC0FFEEu ^ static_cast<std::uint32_t>(c.z * 131071)) + s * 977u;
                SamosborState st;
                samosbor_sync_floor(st, seed, c.z, 0ull);
                for (std::uint64_t t = 0; t < kDayTicks; t += kStepTicks) {
                    (void)samosbor_step_floor(st, seed, c.z, t, t + kStepTicks);
                    if (samosbor_active(st)) ++activeTicks;
                    ++totalSteps;
                }
                totalCycles += st.count;
            }
            const float duty = static_cast<float>(activeTicks) /
                               static_cast<float>(totalSteps);
            CHECK(duty > c.lo);
            CHECK(duty < c.hi);
            // And it lands on what the closed form predicted.
            CHECK(std::fabs(duty - samosbor_duty01(c.z)) < c.tol);
            // A completed cycle is progression, and a deep floor grinds through many
            // more of them per hour than a shallow one.
            CHECK(totalCycles > 0u);
        }
    }

    { // ---- test_samosbor_threat_backoff ----

        // Normal ceiling: 6 in the outer radius still spawns, 7 backs off.
        CHECK(samosbor_fog_spawn_allowed(ThreatCensus{0, 6, 0}, false));
        CHECK(!samosbor_fog_spawn_allowed(ThreatCensus{0, 7, 0}, false));

        // The rare spike is exactly the high-risk lift of that gate: 8..10.
        CHECK(samosbor_fog_spawn_allowed(ThreatCensus{0, 7, 0}, true));
        CHECK(samosbor_fog_spawn_allowed(ThreatCensus{0, 9, 0}, true));

        // The hard maximum ignores highRisk. There is no floor hostile enough.
        CHECK(!samosbor_fog_spawn_allowed(ThreatCensus{0, 10, 0}, true));
        CHECK(!samosbor_fog_spawn_allowed(ThreatCensus{0, 10, 0}, false));
        CHECK(!samosbor_fog_spawn_allowed(ThreatCensus{0, 30, 0}, true));

        // Local crowding backs off regardless of the outer count or the floor: 4
        // inside 24 m means you are surrounded, and a fifth is not a fight.
        CHECK(samosbor_fog_spawn_allowed(ThreatCensus{3, 3, 0}, false));
        CHECK(!samosbor_fog_spawn_allowed(ThreatCensus{4, 4, 0}, true));
        CHECK(!samosbor_fog_spawn_allowed(ThreatCensus{4, 9, 0}, true));

        CHECK(samosbor_fog_spawn_allowed(ThreatCensus{2, 5, 2}, false));
        CHECK(!samosbor_fog_spawn_allowed(ThreatCensus{2, 5, 3}, false));
        CHECK(!samosbor_fog_spawn_allowed(ThreatCensus{2, 5, 3}, true));

        {
            ThreatCensus c;
            int spawned = 0;
            for (int tick = 0; tick < 100000; ++tick) {
                if (!samosbor_fog_spawn_allowed(c, true)) continue;
                ++spawned;
                if (c.withinOuter < 0xFFu) ++c.withinOuter;
            }
            CHECK(c.withinOuter == kThreatHardMaxOuter);
            CHECK(spawned == kThreatHardMaxOuter);
        }
        {
            // Same, on an ordinary floor: it settles at the normal ceiling.
            ThreatCensus c;
            for (int tick = 0; tick < 100000; ++tick)
                if (samosbor_fog_spawn_allowed(c, false)) ++c.withinOuter;
            CHECK(c.withinOuter == kThreatBackoffOuter);
            CHECK(c.withinOuter <= kThreatPressureMax);
        }
        {
            // Spawns landing close in settle on the near gate first, which is the
            // point: the outer budget must not be spendable all in one room.
            ThreatCensus c;
            for (int tick = 0; tick < 100000; ++tick)
                if (samosbor_fog_spawn_allowed(c, true)) { ++c.withinNear; ++c.withinOuter; }
            CHECK(c.withinNear == kThreatBackoffNear);
            CHECK(c.withinOuter == kThreatBackoffNear);
            CHECK(c.withinOuter < kThreatHardMaxOuter);
        }

        // Headroom agrees with the predicate and saturates at 0 rather than wrapping
        // (it is unsigned; an underflow here would read as 255 free slots).
        CHECK(samosbor_threat_headroom(ThreatCensus{0, 0, 0}, false) == kThreatBackoffNear);
        CHECK(samosbor_threat_headroom(ThreatCensus{0, 6, 0}, false) == 1);
        CHECK(samosbor_threat_headroom(ThreatCensus{0, 7, 0}, false) == 0);
        CHECK(samosbor_threat_headroom(ThreatCensus{3, 3, 0}, false) == 1);
        CHECK(samosbor_threat_headroom(ThreatCensus{4, 4, 0}, true) == 0);
        CHECK(samosbor_threat_headroom(ThreatCensus{0, 30, 0}, true) == 0);
        for (std::uint8_t n = 0; n <= 20; ++n) {
            const ThreatCensus c{static_cast<std::uint8_t>(n > 6 ? 6 : n), n, 0};
            const bool ok = samosbor_fog_spawn_allowed(c, true);
            CHECK(ok == (samosbor_threat_headroom(c, true) > 0));
        }

        CHECK(samosbor_threat_target(0, SamosborVariant::Classic, false) == 3);
        CHECK(samosbor_threat_target(50, SamosborVariant::Classic, false) == 7);
        CHECK(samosbor_threat_target(-50, SamosborVariant::Classic, false) == 7);
        for (int z = 0; z <= kFloorZSpan; ++z) {
            const std::uint8_t t = samosbor_threat_target(z, SamosborVariant::Classic, false);
            CHECK(t >= kThreatPressureMin && t <= kThreatPressureMax);
            if (z > 0)
                CHECK(t >= samosbor_threat_target(z - 1, SamosborVariant::Classic, false));
        }
        // Never 0 and never above the spike cap, for every variant and depth.
        for (std::size_t v = 0; v < kSamosborVariantCount; ++v)
            for (int z = -60; z <= 60; ++z)
                for (int hr = 0; hr < 2; ++hr) {
                    const std::uint8_t t = samosbor_threat_target(
                        z, static_cast<SamosborVariant>(v), hr != 0);
                    CHECK(t >= 1 && t <= kThreatSpikeMax);
                }
        CHECK(samosbor_threat_target(50, SamosborVariant::Meat, true) >
              samosbor_threat_target(50, SamosborVariant::Istotit, true));
        CHECK(samosbor_threat_target(0, SamosborVariant::Istotit, false) <
              kThreatPressureMin);
    }

    { // ---- test_samosbor_census_and_kind_gate ----
        Registry reg;
        const LayerId layer = 0;
        const vec3 origin{1.0f, 1.0f, 1.0f};

        auto add_mob = [&](vec3 pos, LayerId l) {
            Entity e = reg.create();
            Transform tr;
            tr.pos = pos;
            tr.layer = l;
            reg.emplace<Transform>(e, tr);
            reg.emplace<MobRef>(e, MobRef{0, 1, 10, 10});
            return e;
        };

        CHECK(samosbor_census(reg, layer, origin).withinOuter == 0);

        add_mob(vec3{2.0f, 1.0f, 1.0f}, layer);                 // 1 m: near
        add_mob(vec3{1.0f, 1.0f + 30.0f, 1.0f}, layer);          // 30 m: outer only
        add_mob(vec3{1.0f, 1.0f + 60.0f, 1.0f}, layer);          // 60 m: neither
        // Across the seam: x = kWorldExtent - 1 is 2 m from x = 1 on a torus.
        add_mob(vec3{kWorldExtent - 1.0f, 1.0f, 1.0f}, layer);
        // A different layer never counts, however close it is.
        add_mob(vec3{1.0f, 1.0f, 1.0f}, static_cast<LayerId>(layer + 1));

        const ThreatCensus c = samosbor_census(reg, layer, origin);
        CHECK(c.withinNear == 2);
        CHECK(c.withinOuter == 3);
        CHECK(c.withLos == 0);
        CHECK(c.withinOuter >= c.withinNear);
        CHECK(c.withLos <= c.withinOuter);

        MacroGrid losGrid;
        const vec3 losOrigin{11.0f, 11.0f, 11.0f};
        const vec3 losPts[3] = {
            vec3{13.0f, 11.0f, 11.0f},
            vec3{19.0f, 11.0f, 11.0f},
            vec3{11.0f, 41.0f, 11.0f},
        };
        const ThreatCensus clearC =
            samosbor_census_points(losPts, losOrigin, &losGrid);
        CHECK(clearC.withinNear == 2);
        CHECK(clearC.withinOuter == 3);
        CHECK(clearC.withLos == 3);
        losGrid.fill_cell(7, 5, 5, material_row("concrete"));
        const ThreatCensus blockedC =
            samosbor_census_points(losPts, losOrigin, &losGrid);
        CHECK(blockedC.withinOuter == 3);
        CHECK(blockedC.withLos == 2);

        static_assert(kThreatNearRadiusM == 24.0f);
        static_assert(kThreatOuterRadiusM == 40.0f);
        static_assert(kSamosborFogRadiusM == 8.0f);

        MobDef early{};
        early.minSamosbor = 0;
        MobDef third{};
        third.minSamosbor = 3;
        MobDef never{};
        never.minSamosbor = 99;

        CHECK(samosbor_allows_kind(early, 0));
        CHECK(!samosbor_allows_kind(third, 0));
        CHECK(!samosbor_allows_kind(third, 2));
        CHECK(samosbor_allows_kind(third, 3));
        CHECK(samosbor_allows_kind(third, 40));
        CHECK(!samosbor_allows_kind(never, 50));
        CHECK(!samosbor_allows_kind(never, 98));

        int fromStart = 0, gated = 0, sentinel = 0;
        int lowestGate = 99;
        for (std::size_t i = 0; i < kMobKindCount; ++i) {
            const MobDef& d = kMobTable[i];
            if (d.minSamosbor == 99) { ++sentinel; continue; }
            lowestGate = std::min(lowestGate, static_cast<int>(d.minSamosbor));
            if (samosbor_allows_kind(d, 0)) ++fromStart;
            else ++gated;
        }
        CHECK(lowestGate < 99);
        CHECK(gated > 0);
        CHECK(sentinel >= 1);
        CHECK(fromStart + gated + sentinel == static_cast<int>(kMobKindCount));

        int atOne = 0;
        for (std::size_t i = 0; i < kMobKindCount; ++i)
            if (kMobTable[i].minSamosbor != 99 && samosbor_allows_kind(kMobTable[i], 1))
                ++atOne;
        CHECK(atOne > fromStart && atOne < fromStart + gated);

        // Every kind except the 99 sentinel is reachable eventually, so no row is
        // dead content.
        int everReachable = 0;
        for (std::size_t i = 0; i < kMobKindCount; ++i)
            if (samosbor_allows_kind(kMobTable[i], 98)) ++everReachable;
        CHECK(everReachable == fromStart + gated);
    }

    { // ---- test_samosbor_unsheltered_pressure ----
        const SamosborPressure p = samosbor_unsheltered_pressure(SamosborVariant::Classic);
        CHECK(p.fogRadiusCells == 4);
        CHECK(p.fogStrength == 155);
        CHECK(p.hpDamage == 4);
        CHECK(p.psiDamage == 3);

        // Same for every variant today, and the header says why the parameter exists
        // anyway (the reference's fog seed is per-variant via fogSeedMult).
        int badPressure = 0;
        for (std::size_t v = 0; v < kSamosborVariantCount; ++v) {
            const SamosborPressure q =
                samosbor_unsheltered_pressure(static_cast<SamosborVariant>(v));
            CHECK_LOOP(badPressure, q.hpDamage == p.hpDamage && q.psiDamage == p.psiDamage);
        }
        CHECK(badPressure == 0);

        static_assert(kSamosborCooldownFloorMs ==
                      kSamosborWarningMs + kSamosborAftermathMs + kSamosborMinIdleMs);
        static_assert(kSamosborCooldownAtDepthMs >= kSamosborCooldownFloorMs);
        static_assert(kSamosborWarningMs == 30u * 1000u);
    }

    {
        constexpr std::uint32_t kSeedA = 0x5A303B0Du;
        constexpr std::uint32_t kSeedB = 0x13579BDFu;
        const int kFloorA = -50;
        const int kFloorB = 0;

        const SamosborScheduleSample waveA =
            samosbor_sample_at(kSeedA, kFloorA, kSamosborSlotTicks);
        CHECK(waveA.hasWave);
        CHECK(waveA.activeStartTick < waveA.sealTick);
        CHECK(waveA.sealTick < waveA.activeEndTick);

        const std::uint64_t tMid =
            waveA.activeStartTick + (waveA.sealTick - waveA.activeStartTick) / 2ull;
        SamosborState st;
        st.count = 4u;
        samosbor_sync_floor(st, kSeedA, kFloorA, tMid);
        CHECK(st.phase == static_cast<std::uint8_t>(SamosborPhase::Active));
        CHECK(st.variant == static_cast<std::uint8_t>(waveA.variant));
        CHECK(!st.sealed);
        CHECK(st.count == 4u);
        const std::uint32_t remBeforeLeave = st.phaseMs;

        const std::uint64_t tAway = tMid + 125ull;
        samosbor_sync_floor(st, kSeedB, kFloorB, tAway);
        CHECK(st.count == 4u);

        const std::uint64_t tReturn = tMid + 250ull;
        samosbor_sync_floor(st, kSeedA, kFloorA, tReturn);
        CHECK(st.phase == static_cast<std::uint8_t>(SamosborPhase::Active));
        CHECK(st.variant == static_cast<std::uint8_t>(waveA.variant));
        CHECK(st.count == 4u);
        CHECK(st.phaseMs + 250u * static_cast<std::uint32_t>(kSimStepMs) ==
              remBeforeLeave);

        const SamosborTransition trCrossSeal =
            samosbor_step_floor(st, kSeedA, kFloorA, tReturn, waveA.sealTick);
        CHECK(trCrossSeal.sealed);
        CHECK(st.sealed);

        SamosborState stLate;
        samosbor_sync_floor(stLate, kSeedA, kFloorA, waveA.sealTick + 10ull);
        CHECK(stLate.phase == static_cast<std::uint8_t>(SamosborPhase::Active));
        CHECK(stLate.sealed);
        const SamosborTransition trNoReseal = samosbor_step_floor(
            stLate, kSeedA, kFloorA, waveA.sealTick + 10ull,
            waveA.activeEndTick - 1ull);
        CHECK(!trNoReseal.sealed);

        const SamosborScheduleSample farWave =
            samosbor_sample_at(kSeedA, kFloorA, kSamosborSlotTicks * 8ull);
        CHECK(farWave.hasWave);
        SamosborState stJump;
        samosbor_sync_floor(stJump, kSeedA, kFloorA, 0ull);
        (void)samosbor_step_floor(stJump, kSeedA, kFloorA, 0ull,
                                  farWave.sealTick + 5ull);
        CHECK(stJump.phase == static_cast<std::uint8_t>(SamosborPhase::Active));
        CHECK(stJump.sealed);

        const SamosborScheduleSample diffSeed =
            samosbor_sample_at(kSeedB, kFloorA, kSamosborSlotTicks);
        CHECK(diffSeed.waveStartTick != waveA.waveStartTick ||
              diffSeed.variant != waveA.variant);
    }
}
