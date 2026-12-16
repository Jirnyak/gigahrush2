#include <cstring>

#include "core/tick.h"
#include "ecs/components.h"
#include "game/embody.h"
#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/mob_spawn.h"
#include "game/npc_pool.h"
#include "game/samosbor.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace samosborhud_detail {

// Mobs stand on the module's ground storey, one cell above the base slab
// (mob_spawn.cpp's kGroundZ). Restated because fog placement is only legal there.
inline const int kTestGroundZ = giga::game::floor_ground_z();

// A cell centre on the ground storey -- where a pressure anchor has to sit for the fog
// spawner's z-consistency test to have any legal candidates at all.
inline giga::vec3 ground_pos(int cx, int cy) {
    return giga::vec3{(static_cast<float>(cx) + 0.5f) * giga::kCellSize,
                      (static_cast<float>(cy) + 0.5f) * giga::kCellSize,
                      static_cast<float>(kTestGroundZ) * giga::kCellSize + 0.9f};
}

inline int annulus_air(const giga::World& w, int acx, int acy) {
    int n = 0;
    for (int dy = -giga::game::kThreatOuterRadiusCells;
         dy <= giga::game::kThreatOuterRadiusCells; ++dy)
        for (int dx = -giga::game::kThreatOuterRadiusCells;
             dx <= giga::game::kThreatOuterRadiusCells; ++dx) {
            const int r2 = dx * dx + dy * dy;
            if (r2 < giga::game::kThreatNearRadiusCells *
                         giga::game::kThreatNearRadiusCells)
                continue;
            if (r2 > giga::game::kThreatOuterRadiusCells *
                         giga::game::kThreatOuterRadiusCells)
                continue;
            if (w.grid().cell(acx + dx, acy + dy, kTestGroundZ) == giga::kCellAir) ++n;
        }
    return n;
}

inline bool valid_utf8(const char* s) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    while (*p != 0) {
        int need;
        if (*p < 0x80) need = 0;
        else if ((*p & 0xE0) == 0xC0) need = 1;
        else if ((*p & 0xF0) == 0xE0) need = 2;
        else if ((*p & 0xF8) == 0xF0) need = 3;
        else return false;   // a continuation byte, or 0xF8+, where a lead must be
        ++p;
        for (int i = 0; i < need; ++i, ++p)
            if ((*p & 0xC0) != 0x80) return false;
    }
    return true;
}

// A line is deliverable: non-empty, in bounds, and not a mangled multi-byte sequence.
inline bool speakable(const char* s, std::size_t cap) {
    return s[0] != 0 && std::strlen(s) < cap && valid_utf8(s);
}

// What one drive of the clock plus the fog spawner observed.
struct DriveResult {
    std::uint32_t cycles = 0;          // cycleEnded transitions seen
    std::uint32_t seals = 0;           // sealed transitions seen; must equal cycles
    std::uint32_t peakFog = 0;         // most FogSpawn records live at once
    std::uint32_t endFog[2] = {0, 0};  // fog records still live at each cycleEnded
    std::uint32_t totalArrived = 0;    // cold pool records embodied over the drive
    std::uint32_t totalFolded = 0;     // tagged records folded back over the drive
    std::uint32_t authoredAtEnd = 0;   // pool records alive at the end
    std::uint64_t ticks = 0;
};

inline DriveResult drive_two_cycles(const giga::World& w, int floorZ,
                                    std::uint8_t danger, giga::vec3 anchorA,
                                    giga::vec3 anchorB, std::uint32_t authored,
                                    bool guardCallOnActive) {
    using namespace giga;
    using namespace giga::game;

    DriveResult out;
    Registry reg;
    NpcPool pool;
    pool.init();
    const std::uint32_t floorSeed = 0x5A303B0Du;
    seed_floor_population(pool, static_cast<std::int16_t>(floorZ), 40u, floorSeed);
    FloorRooms rooms;
    rooms_declare(rooms, floorZ, floor_spec(FloorKind::Padic), floorSeed);
    const LayerId layer = 0;
    // The authored baseline is now pool embodiment, not table mobs: `authored`
    // heads stay live on the layer through the whole drive, untouched by fog.
    for (std::uint32_t i = 0; i < authored; ++i)
        if (embody(reg, pool, static_cast<NpcId>(i), layer) == entt::null) break;

    constexpr std::uint32_t kSeed = 0x5A303B0Du;
    SamosborState st;
    samosbor_sync_floor(st, kSeed, floorZ, 0ull);
    TriggerWalk walk;
    walk.birth(floorZ, kSeed, 0ull);
    vec3 anchor = anchorA;

    for (std::uint64_t t = 0; t < 600000u && out.cycles < 2u; ++t) {
        const SamosborTransition tr =
            walk.frame(st, kSeed, floorZ, t, t + 1ull);
        if (tr.sealed) ++out.seals;

        FogTickReport rep;
        if (!guardCallOnActive || samosbor_active(st))
            rep = samosbor_fog_tick_at(reg, pool, w, rooms, st, tr, layer, anchor,
                                       floorZ, danger, t);
        out.totalArrived += rep.arrived;
        out.totalFolded += rep.folded;

        // The count can only move on a tick that arrived or folded, so sampling here
        // is exact AND avoids an O(n) sweep on the other 99.9% of ticks.
        if (rep.arrived != 0u || rep.folded != 0u) {
            const std::uint32_t live = count_layer_fog_records(reg, layer);
            if (live > out.peakFog) out.peakFog = live;
        }

        if (tr.cycleEnded) {
            out.endFog[out.cycles < 2u ? out.cycles : 1u] =
                count_layer_fog_records(reg, layer);
            ++out.cycles;
            anchor = anchorB;   // the player walked
        }
        out.ticks = t + 1u;
    }

    // Fold whatever the drive left behind, then count the non-fog bodies left on
    // the layer: a clean exit returns exactly the authored baseline, untouched.
    fold_layer_fog_records(reg, pool, layer);
    std::uint32_t bodies = 0;
    for (auto e : reg.view<const NpcRef, const Transform>())
        if (reg.get<const Transform>(e).layer == layer &&
            !reg.all_of<FogSpawn>(e))
            ++bodies;
    out.authoredAtEnd = bodies;
    return out;
}

} // namespace samosborhud_detail

static void test_samosborhud_all() {
    using namespace samosborhud_detail;

    { // ---- test_samosborhud_beat_is_a_level_not_an_edge ---------------------
        constexpr std::uint32_t kSeed = 0x5A303B0Du;
        const SamosborScheduleSample slot0 = samosbor_sample_at(kSeed, 0, 0ull);
        const std::uint64_t startTick =
            slot0.waveStartTick - ms_to_ticks(kSamosborMinIdleMs);
        SamosborState st;
        samosbor_sync_floor(st, kSeed, 0, startTick);
        TriggerWalk walk;
        walk.birth(0, kSeed, startTick);
        CHECK(st.phase == static_cast<std::uint8_t>(SamosborPhase::Idle));
        CHECK(st.phaseMs == kSamosborMinIdleMs);
        CHECK(st.phaseMs == 3000u);

        std::uint32_t nIdleNone = 0, nWarning = 0, nImpact = 0, nSeal = 0;
        std::uint32_t nClear = 0, nNoneInActive = 0, nBeatInIdle = 0;
        std::uint32_t seals = 0, cycles = 0;
        bool alarmAgrees = true;
        bool pulseInRange = true;
        bool warningNeverSilent = true;
        std::uint32_t activeTotalMs = 0;

        for (std::uint64_t i = 0; i < 200000ull && cycles == 0; ++i) {
            const std::uint64_t t = startTick + i;
            const SamosborTransition tr =
                walk.frame(st, kSeed, 0, t, t + 1ull);
            if (tr.sealed) ++seals;
            if (tr.activeBegan) activeTotalMs = st.phaseTotalMs;
            if (tr.cycleEnded) ++cycles;

            const SamosborBeat b = samosbor_beat(st);
            const SamosborAlarm a = samosbor_alarm(st);
            if (a.beat != static_cast<std::uint8_t>(b)) alarmAgrees = false;
            if (a.on != (b != SamosborBeat::None)) alarmAgrees = false;
            if (a.on && !speakable(a.text, kSamosborBeatTextCap)) alarmAgrees = false;
            if (!a.on && a.text[0] != 0) alarmAgrees = false;
            if (a.pulse < 0.0f || a.pulse > 1.0f) pulseInRange = false;

            switch (static_cast<SamosborPhase>(st.phase)) {
                case SamosborPhase::Idle:
                    if (b == SamosborBeat::None) ++nIdleNone; else ++nBeatInIdle;
                    break;
                case SamosborPhase::Warning:
                    if (b == SamosborBeat::Warning) ++nWarning;
                    else warningNeverSilent = false;
                    break;
                case SamosborPhase::Active:
                    if (b == SamosborBeat::Impact) ++nImpact;
                    else if (b == SamosborBeat::Seal) ++nSeal;
                    else ++nNoneInActive;
                    break;
                default:
                    if (b == SamosborBeat::Clear) ++nClear;
                    break;
            }
        }

        CHECK(cycles == 1u);
        CHECK(alarmAgrees);
        CHECK(pulseInRange);
        CHECK(warningNeverSilent);
        CHECK(nBeatInIdle == 0u);
        CHECK(nIdleNone == 3000u / static_cast<std::uint32_t>(kSimStepMs));

        CHECK(nWarning == kSamosborWarningMs / static_cast<std::uint32_t>(kSimStepMs));
        CHECK(nWarning == 3750u);

        CHECK(activeTotalMs >= 18000u);
        CHECK(nImpact ==
              kSamosborBeatImpactMs / static_cast<std::uint32_t>(kSimStepMs));   // 500
        CHECK(nSeal >= kSamosborBeatSealMs / static_cast<std::uint32_t>(kSimStepMs));
        CHECK(nSeal <=
              kSamosborBeatSealMs / static_cast<std::uint32_t>(kSimStepMs) + 1u);
        CHECK(nClear + 1u >=
              kSamosborBeatClearMs / static_cast<std::uint32_t>(kSimStepMs));
        CHECK(nClear <= kSamosborBeatClearMs / static_cast<std::uint32_t>(kSimStepMs));
        CHECK(nClear < kSamosborAftermathMs / static_cast<std::uint32_t>(kSimStepMs));
        // And the middle of a long Active is deliberately quiet. A banner that never
        // goes away is a banner the player stops reading.
        CHECK(nNoneInActive > 0u);

        // ONE seal for the whole cycle -- the DoT regression, counted. At 4 HP a tick a
        // 15-minute Active at |z| = 50 would bill 450000 HP instead of 4.
        CHECK(seals == 1u);
        CHECK(samosbor_unsheltered_pressure(SamosborVariant::Classic).hpDamage ==
              kSamosborUnshelteredHp);
    }

    { // ---- test_samosborhud_alarm_is_one_call --------------------------------
        // The shape the call site depends on: one call, no buffer, no latch, and a
        // string that is safe to hand straight to ImGui::TextColored("%s", ...).
        SamosborState off;   // Idle, never armed
        const SamosborAlarm quiet = samosbor_alarm(off);
        CHECK(!quiet.on);
        CHECK(quiet.text[0] == 0);
        CHECK(quiet.pulse == 0.0f);
        CHECK(quiet.beat == static_cast<std::uint8_t>(SamosborBeat::None));

        SamosborState worst;
        worst.phase = static_cast<std::uint8_t>(SamosborPhase::Warning);
        worst.variant = static_cast<std::uint8_t>(SamosborVariant::Meat);
        worst.phaseMs = kSamosborWarningMs;        // -> "30", two digits
        worst.phaseTotalMs = kSamosborWarningMs;
        worst.count = 0xFFFFu;                     // -> "65535", five digits
        const SamosborAlarm loud = samosbor_alarm(worst);
        CHECK(loud.on);
        CHECK(loud.beat == static_cast<std::uint8_t>(SamosborBeat::Warning));
        CHECK(valid_utf8(loud.text));
        CHECK(std::strlen(loud.text) == 121u);
        CHECK(std::strlen(loud.text) + 38u == kSamosborBeatTextCap - 1u);

        // Every one of the four live beats renders. Built by hand because reaching Seal
        // and Clear honestly costs a whole cycle, which the block above already drives.
        SamosborState imp = worst;
        imp.phase = static_cast<std::uint8_t>(SamosborPhase::Active);
        imp.phaseTotalMs = 900u * 1000u;
        imp.phaseMs = 900u * 1000u;                // elapsed 0 -> Impact
        const SamosborAlarm impact = samosbor_alarm(imp);
        CHECK(impact.beat == static_cast<std::uint8_t>(SamosborBeat::Impact));
        CHECK(speakable(impact.text, kSamosborBeatTextCap));

        SamosborState sea = imp;
        sea.variant = static_cast<std::uint8_t>(SamosborVariant::Classic);
        sea.sealed = true;
        sea.phaseMs = kSamosborSealBeforeEndMs - 1000u;   // 1 s past the seal
        const SamosborAlarm seal = samosbor_alarm(sea);
        CHECK(seal.beat == static_cast<std::uint8_t>(SamosborBeat::Seal));
        CHECK(speakable(seal.text, kSamosborBeatTextCap));

        SamosborState aft = imp;
        aft.phase = static_cast<std::uint8_t>(SamosborPhase::Aftermath);
        aft.phaseTotalMs = kSamosborAftermathMs;
        aft.phaseMs = kSamosborAftermathMs;               // elapsed 0 -> Clear
        const SamosborAlarm clear = samosbor_alarm(aft);
        CHECK(clear.beat == static_cast<std::uint8_t>(SamosborBeat::Clear));
        CHECK(speakable(clear.text, kSamosborBeatTextCap));

        SamosborState mid = sea;
        mid.phaseMs = 400u * 1000u;
        CHECK(samosbor_beat(mid) == SamosborBeat::None);

        char small[64] = {'x', 0};
        CHECK(!samosbor_beat_text(worst, small, sizeof(small)));
        CHECK(small[0] == 'x');
        char full[kSamosborBeatTextCap] = {'x', 0};
        CHECK(!samosbor_beat_text(off, full, sizeof(full)));   // beat None, cap fine
        CHECK(full[0] == 'x');

        std::uint32_t slowPeaks = 0, fastPeaks = 0;
        float prev = -1.0f;
        bool wasRising = false;
        SamosborState win = worst;
        win.count = 0;
        for (std::uint32_t left = kSamosborWarningMs;
             left > static_cast<std::uint32_t>(kSimStepMs);
             left -= static_cast<std::uint32_t>(kSimStepMs)) {
            win.phaseMs = left;
            const float p = samosbor_beat_pulse01(win);
            if (p > prev) {
                wasRising = true;
            } else if (wasRising && p < prev) {
                if (left < kSamosborBeatFastPulseMs) ++fastPeaks; else ++slowPeaks;
                wasRising = false;
            }
            prev = p;
        }
        // 25 s of 1 Hz then 5 s of 4 Hz -> 25 and 20 apexes. Bands with one period of
        // slack at each end, because the sweep starts and stops mid-period.
        CHECK(slowPeaks >= 24u);
        CHECK(slowPeaks <= 26u);
        CHECK(fastPeaks >= 19u);
        CHECK(fastPeaks <= 21u);
        CHECK(fastPeaks > slowPeaks * 3u / 4u);

        const SamosborScheduleSample midWave =
            samosbor_sample_at(0x5A303B0Du, -50, kSamosborSlotTicks);
        SamosborState arrived;
        samosbor_sync_floor(arrived, 0x5A303B0Du, -50,
                            midWave.activeStartTick + 10ull);
        const SamosborAlarm arrivedImpact = samosbor_alarm(arrived);
        CHECK(arrivedImpact.on);
        CHECK(arrivedImpact.beat == static_cast<std::uint8_t>(SamosborBeat::Impact));
        samosbor_sync_floor(arrived, 0x5A303B0Du, -50,
                            midWave.sealTick + 10ull);
        const SamosborAlarm arrivedSeal = samosbor_alarm(arrived);
        CHECK(arrivedSeal.on);
        CHECK(arrivedSeal.beat == static_cast<std::uint8_t>(SamosborBeat::Seal));
        samosbor_sync_floor(arrived, 0x5A303B0Du, -50,
                            midWave.activeEndTick + 10ull);
        const SamosborAlarm arrivedClear = samosbor_alarm(arrived);
        CHECK(arrivedClear.on);
        CHECK(arrivedClear.beat == static_cast<std::uint8_t>(SamosborBeat::Clear));
    }

    { // ---- test_samosborhud_variant_prose_is_paired --------------------------
        CHECK(std::strcmp(samosbor_variant_effect_ru(SamosborVariant::Maronary),
                          "\xd0\xb2\xd0\xb5\xd1\x89\xd0\xb8 \xd1\x81\xd1\x82\xd0\xb0"
                          "\xd0\xbd\xd1\x83\xd1\x82 \xd0\xbd\xd0\xb5 \xd1\x81\xd0\xb2"
                          "\xd0\xbe\xd0\xb8\xd0\xbc\xd0\xb8") == 0);
        CHECK(std::strcmp(samosbor_variant_effect_ru(SamosborVariant::Veretar),
                          "\xd1\x87\xd1\x82\xd0\xbe-\xd1\x82\xd0\xbe \xd0\xb8\xd1\x81"
                          "\xd1\x87\xd0\xb5\xd0\xb7\xd0\xbd\xd0\xb5\xd1\x82 \xd0\xb8 "
                          "\xd0\xbe\xd1\x81\xd1\x82\xd0\xb0\xd0\xb2\xd0\xb8\xd1\x82 "
                          "\xd0\xb1\xd0\xb5\xd0\xbb\xd1\x8b\xd0\xb9 \xd0\xbf\xd0\xb5"
                          "\xd1\x81\xd0\xbe\xd0\xba") == 0);
        CHECK(std::strcmp(samosbor_variant_name_ru(SamosborVariant::Meat),
                          "\xd0\x9a\xd1\x80\xd0\xb0\xd1\x81\xd0\xbd\xd1\x8b\xd0\xb9 "
                          "\xd0\xb1\xd0\xb8\xd0\xbe\xd0\xbb\xd0\xbe\xd0\xb3\xd0\xb8"
                          "\xd1\x87\xd0\xb5\xd1\x81\xd0\xba\xd0\xb8\xd0\xb9") == 0);
        // The two byte figures samosbor.h sizes its cap against.
        CHECK(std::strlen(samosbor_variant_name_ru(SamosborVariant::Meat)) == 41u);
        CHECK(std::strlen(samosbor_variant_effect_ru(SamosborVariant::Veretar)) == 68u);

        // Every row present, well-formed, and distinct from every other. A duplicated
        // clause is the other way a shifted row hides.
        bool allOk = true, allDistinct = true;
        for (std::size_t i = 0; i < kSamosborVariantCount; ++i) {
            const SamosborVariant v = static_cast<SamosborVariant>(i);
            if (!valid_utf8(samosbor_variant_name_ru(v))) allOk = false;
            if (!valid_utf8(samosbor_variant_effect_ru(v))) allOk = false;
            if (samosbor_variant_name_ru(v)[0] == 0) allOk = false;
            if (samosbor_variant_effect_ru(v)[0] == 0) allOk = false;
            for (std::size_t j = i + 1; j < kSamosborVariantCount; ++j)
                if (std::strcmp(samosbor_variant_effect_ru(v),
                                samosbor_variant_effect_ru(
                                    static_cast<SamosborVariant>(j))) == 0)
                    allDistinct = false;
        }
        CHECK(allOk);
        CHECK(allDistinct);

        CHECK(samosbor_variant_name_ru(static_cast<SamosborVariant>(200)) ==
              samosbor_variant_name_ru(SamosborVariant::Classic));
        CHECK(samosbor_variant_effect_ru(static_cast<SamosborVariant>(7)) ==
              samosbor_variant_effect_ru(SamosborVariant::Classic));
    }

    { // ---- test_samosborhud_fog_population_returns_to_baseline ---------------
        World w;
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        generate_floor(w, -50, spec, 11u);
        const std::uint8_t danger = danger_for_hostility(spec.hostility);
        CHECK(danger == 5);                       // Derelict is the high-risk floor
        CHECK(danger >= kFogHighRiskDanger);

        CHECK(annulus_air(w, 64, 64) > 200);
        CHECK(annulus_air(w, 34, 94) > 200);
        const vec3 anchorA = ground_pos(64, 64);
        const vec3 anchorB = ground_pos(34, 94);

        const std::uint32_t kAuthored = 5;
        const DriveResult good =
            drive_two_cycles(w, -50, danger, anchorA, anchorB, kAuthored, false);
        const DriveResult bad =
            drive_two_cycles(w, -50, danger, anchorA, anchorB, kAuthored, true);

        // Both drives really did complete two cycles, and each cycle sealed exactly
        // once. The ratchet comparison is only meaningful if the clocks agree.
        CHECK(good.cycles == 2u);
        CHECK(bad.cycles == 2u);
        CHECK(good.seals == 2u);
        CHECK(bad.seals == 2u);
        CHECK(good.ticks == bad.ticks);

        CHECK(good.totalArrived > 0u);
        CHECK(good.peakFog > 0u);
        CHECK(good.peakFog <= static_cast<std::uint32_t>(kThreatSpikeMax));
        CHECK(good.peakFog >= 1u);

        CHECK(good.endFog[0] == 0u);
        CHECK(good.endFog[1] == 0u);
        CHECK(good.totalFolded == good.totalArrived);
        CHECK(good.authoredAtEnd == kAuthored);

        CHECK(bad.totalFolded == 0u);
        CHECK(bad.endFog[0] > 0u);
        CHECK(bad.endFog[1] > bad.endFog[0]);
        CHECK(bad.peakFog > good.peakFog);
        // The pool is untouched either way: folding returns records, none die.
        CHECK(bad.authoredAtEnd == kAuthored);

        CHECK(bad.endFog[1] >= static_cast<std::uint32_t>(kThreatPressureMin) * 2u);
    }
}
