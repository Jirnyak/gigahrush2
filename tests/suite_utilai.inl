#include "game/ai.h"
#include "game/equip.h"
#include "game/faction_relations.h"
#include "game/guide.h"
#include "game/needs.h"
#include "game/room.h"
#include "game/wander.h"
#include "world/field.h"
#include "world/nav.h"

namespace utilai {

constexpr float kSentX = 777.0f;
constexpr float kSentY = -777.0f;

inline bool is_sentinel(const Velocity& v) {
    return v.v.x == kSentX && v.v.y == kSentY;
}

inline SteerRank claim_rank(const Registry& reg, Entity e, std::uint64_t tick) {
    const Steer* s = reg.try_get<Steer>(e);
    if (s == nullptr || !steer_claim_live(*s, tick)) return SteerRank::None;
    return s->rank;
}
inline std::size_t rank_slot(SteerRank r) { return static_cast<std::size_t>(r); }

// Layer under test. A bare id: nothing here pushes a LevelStack layer, because
// neither system reads the stack — `Transform::layer` is only ever compared.
constexpr LayerId kLayer = 0;

// Put an embodied NPC record on the floor at a macro cell centre.
inline Entity make_body(Registry& reg, NpcPool& pool, int cx, int cy, int cz,
                        Faction f, NpcId& outId) {
    const NpcId id = pool.spawn();
    pool.faction(id) = static_cast<std::uint16_t>(f);
    pool.brain(id) = static_cast<std::uint8_t>(f);
    pool.hp(id) = 100;
    pool.rpg(id) = neutral_rpg();
    const Entity e = embody(reg, pool, id, kLayer);
    reg.get<Transform>(e).pos =
        vec3{(static_cast<float>(cx) + 0.5f) * kCellSize,
             (static_cast<float>(cy) + 0.5f) * kCellSize,
             (static_cast<float>(cz) + 0.5f) * kCellSize};
    outId = id;
    return e;
}

inline void fold_u32(std::uint32_t& h, std::uint32_t v) {
    for (int b = 0; b < 4; ++b) {
        h ^= (v >> (b * 8)) & 0xFFu;
        h *= 16777619u;
    }
}
inline void fold_f32(std::uint32_t& h, float f) {
    // Exact, and without <cstring>: seconds at millisecond resolution, which is
    // finer than anything this suite advances by (kSimDt == 8 ms).
    fold_u32(h, static_cast<std::uint32_t>(f * 1000.0f + 0.5f));
}
inline std::uint32_t digest_memory(const AiMemory& mem, NpcId id,
                                   std::uint32_t h = 2166136261u) {
    const MemoryRow& r = mem.row(id);
    for (int i = 0; i < kMemSlots; ++i) {
        fold_u32(h, r.slot[i].packed);
        fold_f32(h, r.slot[i].seenAt);
    }
    return h;
}

inline Perception calm_citizen(std::uint32_t npcId, Faction f = Faction::Citizens) {
    Perception p;
    p.idSeed = identity_seed(npcId);
    // Мозг — профиль спавна; в тесте — та же строка, что у фракции
    // (порядок modules.csv зеркалит kFactionTraits).
    p.brainId = static_cast<std::uint8_t>(f);
    p.hp = 100.0f;
    p.maxHp = 100.0f;
    return p;
}

} // namespace utilai

static void test_guide_layer_and_target_kind() {
    constexpr float kSent = -7.25f;
    ZoneNav zn;
    Registry reg;
    auto body = [&](NpcId id, LayerId layer) {
        const Entity e = reg.create();
        reg.emplace<NpcRef>(e, NpcRef{id});
        reg.emplace<Transform>(e, Transform{vec3{16.0f, 16.0f, 16.0f}, layer});
        reg.emplace<Velocity>(e, Velocity{vec3{kSent, kSent, kSent}});
        return e;
    };
    const Entity e0 = body(1u, 0u);
    const Entity e1 = body(2u, 1u);
    const Target go = target_dir(vec3{1.0f, 0.0f, 0.0f}, kWalkSpeedMps);
    CHECK(steer_claim(reg, e0, 2u, SteerRank::Walk, go));
    CHECK(steer_claim(reg, e1, 2u, SteerRank::Walk, go));
    CHECK(guide_step(reg, zn, 0u, 2u, nullptr, nullptr).led == 1u);
    CHECK(std::fabs(reg.get<Velocity>(e0).v.x - kWalkSpeedMps) < 1e-4f);
    CHECK(reg.get<Velocity>(e1).v.x == kSent);
    CHECK(guide_step(reg, zn, 1u, 2u, nullptr, nullptr).led == 1u);
    CHECK(std::fabs(reg.get<Velocity>(e1).v.x - kWalkSpeedMps) < 1e-4f);

    CHECK(steer_claim(reg, e0, 3u, SteerRank::Flee, go));
    reg.get<Steer>(e0).target.kind = static_cast<TargetKind>(42);
    reg.get<Velocity>(e0).v = vec3{kSent, kSent, kSent};
    const GuideTick bad = guide_step(reg, zn, 0u, 3u, nullptr, nullptr);
    CHECK(bad.bogus == 1u && bad.led == 0u && bad.held == 0u);
    CHECK(reg.get<Velocity>(e0).v.x == kSent);
    reg.get<Steer>(e0).target = target_hold();
    const GuideTick held = guide_step(reg, zn, 0u, 3u, nullptr, nullptr);
    CHECK(held.bogus == 0u && held.held == 1u);
    CHECK(reg.get<Velocity>(e0).v.x == 0.0f);
    CHECK(reg.get<Velocity>(e0).v.z == kSent);
}

static void test_utilai_all() {
    test_guide_layer_and_target_kind();
    using namespace utilai;

    {
        Needs fresh = needs_roll(12345u);
        CHECK(fresh.seeded != 0);

        Perception p;
        p.idSeed = identity_seed(7u);
        p.brainId = static_cast<std::uint8_t>(Faction::Citizens);
        p.hp = 100.0f;
        p.maxHp = 100.0f;

        float a[kVerbCount];
        float b[kVerbCount];
        score_verbs(p, fresh, a);
        score_verbs(p, fresh, b);
        // Purity: same inputs, same output, bit for bit. No stored RNG, no clock.
        for (std::size_t i = 0; i < kVerbCount; ++i) CHECK(a[i] == b[i]);

        // Every score is inside the band the reference clamps to.
        for (std::size_t d = 0; d < kDecisionVerbCount; ++d) {
            const VerbId v = kDecisionVerbs[d];
            CHECK(a[v] >= 0.0f);
            CHECK(a[v] <= 100.0f);
        }

        const std::uint8_t calm = select_verb_raw(a);
        CHECK(calm != kVerbFlee);
        CHECK(calm != kVerbSafety);
        CHECK(calm != kVerbHeal);   // hp == maxHp -> healthPressure 0

        Needs unseeded{};
        CHECK(unseeded.seeded == 0);
        float starving[kVerbCount];
        score_verbs(p, unseeded, starving);
        const std::uint8_t crisis = select_verb_raw(starving);
        CHECK(crisis == kVerbDrink || crisis == kVerbEat);
        CHECK(starving[kVerbDrink] > a[kVerbDrink]);
    }

    {
        float s[kVerbCount];
        for (std::size_t i = 0; i < kVerbCount; ++i) s[i] = 0.0f;

        // No valid incumbent -> raw argmax.
        s[kVerbWork] = 30.0f;
        CHECK(select_verb(s, kVerbNone) == kVerbWork);

        // A challenger inside the margin does NOT take over.
        s[kVerbSocial] = 30.0f + kSwitchMargin - 0.5f;
        CHECK(select_verb(s, kVerbWork) == kVerbWork);
        // Strictly past the margin, it does.
        s[kVerbSocial] = 30.0f + kSwitchMargin + 0.5f;
        CHECK(select_verb(s, kVerbWork) == kVerbSocial);

        for (std::size_t i = 0; i < kVerbCount; ++i) s[i] = 0.0f;
        s[kVerbWork] = 55.0f;
        s[kVerbFlee] = 57.0f;                       // выше, но внутри порога
        CHECK(s[kVerbFlee] > s[kVerbWork]);
        CHECK(s[kVerbFlee] <= s[kVerbWork] + kSwitchMargin);
        CHECK(select_verb(s, kVerbWork) == kVerbWork);
        // За порогом — перебивает, и БЕЗ всякой принадлежности к классу: тот
        // же ответ даёт мирное «общаться» с тем же счётом.
        s[kVerbFlee] = 55.0f + kSwitchMargin + 0.5f;
        CHECK(select_verb(s, kVerbWork) == kVerbFlee);
        for (std::size_t i = 0; i < kVerbCount; ++i) s[i] = 0.0f;
        s[kVerbWork] = 55.0f;
        s[kVerbSocial] = 55.0f + kSwitchMargin + 0.5f;
        CHECK(select_verb(s, kVerbSocial) == kVerbSocial);
        CHECK(select_verb(s, kVerbWork) == kVerbSocial);

        // Ties favour the lower index, which is why the enum order is frozen.
        for (std::size_t i = 0; i < kVerbCount; ++i) s[i] = 42.0f;
        CHECK(select_verb_raw(s) == 0);

        // The stickiness curve's stated band.
        CHECK(stickiness_amount(0.0f) == kStickBase);
        CHECK(stickiness_amount(1000.0f) == kStickBase + kStickCap);
        CHECK(stickiness_amount(10.0f) > stickiness_amount(1.0f));
    }

    {
        MacroGrid grid;
        Registry reg;
        NpcPool pool;
        pool.init();
        NpcId id = 0;
        const Entity e = make_body(reg, pool, 80, 40, 1, Faction::Citizens, id);
        CHECK(ai_init(reg, kLayer) == 1u);

        // The default-constructed config is the shipping one, and it is OFF.
        const AiConfig defaults;
        CHECK(!defaults.enabled);

        reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
        double now = 0.0;
        for (int t = 0; t < 50; ++t) {
            const AiTick tick =
                ai_step(reg, pool, grid, kLayer, now, kSimDt);
            CHECK(tick.considered == 0);
            CHECK(tick.replanned == 0);
            CHECK(tick.aiOwned == 0);
            now += static_cast<double>(kSimDt);
        }
        // Nothing steered, nothing decided, и ЗАЯВКИ НЕ ПОЯВИЛОСЬ ВОВСЕ.
        CHECK(is_sentinel(reg.get<Velocity>(e)));
        const AiBrain& b = reg.get<AiBrain>(e);
        CHECK(b.currentVerb == kVerbNone);
        CHECK(b.decisions == 0);
        CHECK(!reg.all_of<Steer>(e));

        NpcId bare = 0;
        const Entity naked = make_body(reg, pool, 10, 40, 1, Faction::Wild, bare);
        CHECK(!reg.all_of<AiBrain>(naked));
        CHECK(!reg.all_of<Steer>(naked));
        CHECK(!steer_claimed_by_stronger(reg, naked, SteerRank::Walk, 0));
    }

    {
        for (int c = 0; c < kMacroDim; c += 17) {
            const std::uint32_t pay = mem_pack_cell(c, kMacroDim - 1 - c, (c + 5) % kMacroDim);
            CHECK(mem_cell_x(pay) == c);
            CHECK(mem_cell_y(pay) == kMacroDim - 1 - c);
            CHECK(mem_cell_z(pay) == (c + 5) % kMacroDim);
        }
        CHECK(mem_pack_cell(127, 127, 127) == kMemPayloadMask); // 21 bits, all set

        const MemoryTrace probe = mem_trace(FactThreat, mem_pack_cell(3, 4, 5), 0.5f, 12.0f);
        CHECK(probe.kind() == FactThreat);
        CHECK(probe.payload() == mem_pack_cell(3, 4, 5));
        CHECK(std::fabs(probe.strength() - 0.5f) < 1.0f / static_cast<float>(kMemStrengthMax));
        CHECK(mem_trace(FactThreat, 0u, 0.0f, 0.0f).strength() == 0.0f);
        CHECK(mem_trace(FactThreat, 0u, 1.0f, 0.0f).strength() == 1.0f);
        CHECK(mem_trace(FactThreat, 0u, 9.0f, 0.0f).strength() == 1.0f);  // clamped
        CHECK(mem_trace(FactThreat, 0u, -9.0f, 0.0f).strength() == 0.0f); // clamped
        CHECK(probe.seenAt == 12.0f);
        CHECK(!probe.empty());
        CHECK(MemoryTrace{}.empty());   // a zeroed slot is EMPTY, not a fact about cell 0

        AiMemory mem;
        CHECK(mem.rows() == 0u);
        CHECK(mem.resident_bytes() == 0u);
        CHECK(mem.live_traces(7u, 0.0) == 0u);      // legal on an unallocated id
        CHECK(mem.row(999999u).slot[0].empty());    // ...and returns the blank row

        CHECK(ai_remember_cell(mem, 7u, FactThreat, 40, 40, 1, 1.0f, 0.0));
        CHECK(mem.rows() == kMemChunk);             // one chunk, not 2^20
        CHECK(mem.resident_bytes() >= kMemChunk * sizeof(MemoryRow));
        CHECK(mem.live_traces(7u, 0.0) == 1u);
        CHECK(mem.writes() == 1u);
        CHECK(mem.coalesced() == 0u);

        std::fprintf(stdout,
                     "[utilai] memory footprint: trace %zu B, row %zu B (%d slots) "
                     "-> %.1f KiB resident after 1 write (%u rows); projected %.1f "
                     "MiB at the full 2^20 macro cap\n",
                     sizeof(MemoryTrace), sizeof(MemoryRow), kMemSlots,
                     static_cast<double>(mem.resident_bytes()) / 1024.0, mem.rows(),
                     static_cast<double>(kNpcPoolSize) *
                         static_cast<double>(sizeof(MemoryRow)) / 1048576.0);

        for (int t = 1; t < 200; ++t)
            CHECK(ai_remember_cell(mem, 7u, FactThreat, 40, 40, 1, 1.0f,
                                   static_cast<double>(t) * 0.1));
        CHECK(mem.live_traces(7u, 20.0) == 1u);   // still ONE trace, not eight
        CHECK(mem.writes() == 1u);
        CHECK(mem.coalesced() == 199u);
        CHECK(mem.evictions() == 0u);
        std::fprintf(stdout,
                     "[utilai] coalescing: 200 sightings of one cell -> %u live "
                     "trace(s), %u write(s), %u coalesce(s), %u eviction(s)\n",
                     mem.live_traces(7u, 20.0), mem.writes(), mem.coalesced(),
                     mem.evictions());
        CHECK(std::fabs(mem.row(7u).slot[0].seenAt - 19.9f) < 1e-3f);

        AiMemory ring;
        for (int i = 0; i < kMemSlots; ++i) {
            // Descending strength: slot i holds 1.0 - 0.1*i, so slot 7 is weakest.
            CHECK(ai_remember_cell(ring, 3u, fact_of_verb(kVerbEat), 50 + i, 60, 1,
                                   1.0f - 0.1f * static_cast<float>(i), 0.0));
        }
        CHECK(ring.live_traces(3u, 0.0) == static_cast<std::uint32_t>(kMemSlots));
        CHECK(ring.writes() == static_cast<std::uint32_t>(kMemSlots));
        CHECK(ring.evictions() == 0u);
        const std::uint32_t keptSlot1 = ring.row(3u).slot[1].packed;
        // The ninth fact must displace the WEAKEST (slot 7), not the oldest.
        CHECK(ai_remember_cell(ring, 3u, fact_of_verb(kVerbEat), 99, 99, 1, 1.0f, 0.0));
        CHECK(ring.live_traces(3u, 0.0) == static_cast<std::uint32_t>(kMemSlots));
        CHECK(ring.evictions() == 1u);
        CHECK(ring.row(3u).slot[kMemSlots - 1].payload() == mem_pack_cell(99, 99, 1));
        CHECK(ring.row(3u).slot[1].packed == keptSlot1); // an innocent slot survived

        CHECK(mem_ttl_sec(FactThreat) == 900.0f);
        CHECK(mem_ttl_sec(fact_of_verb(kVerbEat)) == 720.0f);
        CHECK(mem_ttl_sec(FactNone) == 0.0f);
        AiMemory aging;
        CHECK(ai_remember_cell(aging, 5u, FactThreat, 10, 10, 1, 1.0f, 0.0));
        CHECK(aging.live_traces(5u, 899.0) == 1u);
        CHECK(aging.live_traces(5u, 900.0) == 0u); // exactly at the TTL: gone
        // ...and the dead slot is REUSED rather than a ninth allocated.
        CHECK(ai_remember_cell(aging, 5u, fact_of_verb(kVerbEat), 11, 11, 1, 1.0f, 901.0));
        CHECK(aging.live_traces(5u, 901.0) == 1u);
        CHECK(aging.writes() == 2u);
        CHECK(aging.evictions() == 0u);
        CHECK(aging.row(5u).slot[0].kind() == fact_of_verb(kVerbEat)); // slot 0, the expired one

        // The freshness curve is the reference's: 30 at t=0, 0 at exactly 900 s.
        CHECK(mem_freshness(0.0f) == kMemFreshnessMax);
        CHECK(mem_freshness(29.0f) == kMemFreshnessMax);
        CHECK(mem_freshness(30.0f) == kMemFreshnessMax - 1.0f);
        CHECK(mem_freshness(900.0f) == 0.0f);
        CHECK(mem_freshness(5000.0f) == 0.0f);

        AiMemory guard;
        CHECK(!ai_remember_cell(guard, 1u, fact_of_verb(kVerbCombat), 1, 2, 3, 1.0f, 0.0));
        CHECK(!guard.remember(1u, FactNone, 0u, 1.0f, 0.0));
        CHECK(guard.rows() == 0u);   // every refusal allocated nothing
        CHECK(guard.remember(1u, fact_of_verb(kVerbCombat), 1234u, 1.0f, 0.0));
        CHECK(ai_recall(guard, 1u, 0, 0, 0, 0.0).foe == 1234u);

        // forget() clears a row without shrinking the column.
        AiMemory forgetful;
        CHECK(ai_remember_cell(forgetful, 2u, FactThreat, 1, 1, 1, 1.0f, 0.0));
        forgetful.forget(2u);
        CHECK(forgetful.live_traces(2u, 0.0) == 0u);
        CHECK(forgetful.rows() == kMemChunk);
        forgetful.forget(999999u);   // out of range: legal no-op
    }

    float fleeCold = 0.0f;
    float fleeRemembered = 0.0f;
    {
        const Needs needs = needs_roll(0xBEEFu);
        Perception cold = calm_citizen(11u);
        float scoresCold[kVerbCount];
        score_verbs(cold, needs, scoresCold);
        const std::uint8_t pickCold = select_verb_raw(scoresCold);
        fleeCold = scoresCold[kVerbFlee];

        AiMemory mem;
        CHECK(ai_remember_cell(mem, 11u, FactThreat, 64, 64, 1, 1.0f, 0.0));
        // Recall AT the remembered cell, one instant later: proximity 1, freshness
        // 1, strength 1 -> rememberedThreat 1.0 -> threat pressure kMemThreatWeight.
        const MemoryRecall r = ai_recall(mem, 11u, 64, 64, 1, 0.0);
        CHECK(r.live == 1u);
        CHECK(std::fabs(r.threat - 1.0f) < 1e-6f);
        CHECK(!r.haveAway);   // the mark is on the body's OWN cell: no bearing

        Perception warm = calm_citizen(11u);
        apply_recall(r, warm.brainId, warm);
        CHECK(std::fabs(warm.rememberedThreat - 1.0f) < 1e-6f);
        float scoresWarm[kVerbCount];
        score_verbs(warm, needs, scoresWarm);
        const std::uint8_t pickWarm = select_verb_raw(scoresWarm);
        fleeRemembered = scoresWarm[kVerbFlee];

        CHECK(pickCold == kVerbWork);
        CHECK(pickWarm == kVerbFlee);
        CHECK(pickCold != pickWarm);
        CHECK(std::fabs((fleeRemembered - fleeCold) - kMemThreatWeight * 42.0f) < 0.01f);
        // ...and work is suppressed by the same threat pressure it raised flee by.
        CHECK(scoresWarm[kVerbWork] < scoresCold[kVerbWork]);

        std::fprintf(stdout,
                     "[utilai] MEMORY CHANGES THE DECISION: forgets -> '%s' (flee "
                     "%.1f); remembers one danger mark -> '%s' (flee %.1f), delta "
                     "+%.1f\n",
                     kVerbIds[pickCold], static_cast<double>(fleeCold),
                     kVerbIds[pickWarm], static_cast<double>(fleeRemembered),
                     static_cast<double>(fleeRemembered - fleeCold));

        const MemoryRecall far = ai_recall(mem, 11u, 64 + kMemRecallCells, 64, 1, 0.0);
        CHECK(far.live == 1u);
        CHECK(far.threat == 0.0f);
        CHECK(!far.haveAway);

        static_assert(kMacroDim - 2 > kMemRecallCells,
                      "the seam test needs the long way round to be out of recall "
                      "range, or it proves nothing about toroidal distance");
        AiMemory seamMem;
        CHECK(ai_remember_cell(seamMem, 12u, FactThreat, 1, 40, 1, 1.0f, 0.0));
        const MemoryRecall seam = ai_recall(seamMem, 12u, kMacroDim - 1, 40, 1, 0.0);
        CHECK(seam.live == 1u);
        CHECK(seam.threat > 0.0f);
        CHECK(seam.haveAway);
        CHECK(seam.awayX < 0.0f);   // the mark is +2 toroidally, so run in -x
        CHECK(std::fabs(seam.awayY) < 1e-6f);
        // Proximity is measured on the SHORT path: 2 cells of 12 -> 1 - 2/12.
        CHECK(std::fabs(seam.threat - (1.0f - 2.0f / static_cast<float>(kMemRecallCells))) <
              1e-5f);
    }
    {
        const Needs needs = needs_roll(0x5EEDu);
        AiMemory mem;

        auto arena = [&](std::uint32_t id, Faction f) {
            Perception p = calm_citizen(id, f);
            p.armed = true;
            p.visibleHostiles = 1.0f;
            p.threatDistance = 16.0f;
            return p;
        };

        constexpr std::uint32_t kIds = 512;
        std::uint32_t combatCold[2] = {0, 0};
        std::uint32_t fleeCold2[2] = {0, 0};
        std::uint32_t combatWarm[2] = {0, 0};
        std::uint32_t fleeWarm[2] = {0, 0};
        const Faction sides[2] = {Faction::Citizens, Faction::Liquidators};

        for (int s = 0; s < 2; ++s) {
            for (std::uint32_t id = 1; id <= kIds; ++id) {
                Perception cold = arena(id, sides[s]);
                float a[kVerbCount];
                score_verbs(cold, needs, a);
                const std::uint8_t pc = select_verb_raw(a);
                if (pc == kVerbCombat) ++combatCold[s];
                if (pc == kVerbFlee) ++fleeCold2[s];

                // The same body, having been hurt by somebody it can still name.
                mem.forget(id);
                CHECK(mem.remember(id, fact_of_verb(kVerbCombat), (id + 100000u) & kNpcIdMask, 1.0f, 0.0));
                const MemoryRecall r = ai_recall(mem, id, 0, 0, 0, 0.0);
                CHECK(r.foe == id + 100000u);
                CHECK(std::fabs(r.grudge - 1.0f) < 1e-6f);
                CHECK(r.threat == 0.0f);   // a grudge is not a place

                Perception warm = arena(id, sides[s]);
                apply_recall(r, warm.brainId, warm);
                // The signed split, asserted directly on the coefficients so the
                // distribution below has a mechanism behind it and not a guess.
                const BrainTraits& tr = brain_traits(warm.brainId);
                CHECK(std::fabs(warm.localScore[kVerbCombat] -
                                kMemAffordanceCap * tr.risk) < 1e-4f);
                CHECK(std::fabs(warm.localScore[kVerbFlee] -
                                kMemAffordanceCap * (1.0f - tr.risk)) < 1e-4f);
                float b[kVerbCount];
                score_verbs(warm, needs, b);
                const std::uint8_t pw = select_verb_raw(b);
                if (pw == kVerbCombat) ++combatWarm[s];
                if (pw == kVerbFlee) ++fleeWarm[s];
            }
        }

        std::fprintf(stdout,
                     "[utilai] one remembered attacker, %u identities each: "
                     "Citizens combat %u->%u flee %u->%u | Liquidators combat "
                     "%u->%u flee %u->%u\n",
                     kIds, combatCold[0], combatWarm[0], fleeCold2[0], fleeWarm[0],
                     combatCold[1], combatWarm[1], fleeCold2[1], fleeWarm[1]);

        CHECK(fleeWarm[0] > fleeCold2[0] + kIds / 8u);
        CHECK(combatWarm[0] < combatCold[0]);

        CHECK(combatWarm[1] == kIds);
        CHECK(combatCold[1] < kIds);
        // ...and the effect is opposite in SIGN, not merely different in size: flee
        // peaks at 23.4 for a Liquidator in this arena, so it never wins either way.
        CHECK(fleeCold2[1] == 0u);
        CHECK(fleeWarm[1] == 0u);
    }

    {
        const Needs needs = needs_roll(0xFADEu);
        AiMemory mem;
        CHECK(ai_remember_cell(mem, 21u, FactThreat, 33, 33, 1, 1.0f, 0.0));

        auto picks_flee = [&](double at) {
            const MemoryRecall r = ai_recall(mem, 21u, 33, 33, 1, at);
            Perception p = calm_citizen(21u);
            apply_recall(r, p.brainId, p);
            float s[kVerbCount];
            score_verbs(p, needs, s);
            return select_verb_raw(s) == kVerbFlee;
        };

        CHECK(picks_flee(0.0));      // just seen: flee by >12 points
        CHECK(!picks_flee(900.0));   // at the TTL: the trace is invisible

        int revertAt = -1;
        for (int age = 0; age <= 900; age += 30) {
            if (!picks_flee(static_cast<double>(age))) {
                revertAt = age;
                break;
            }
        }
        CHECK(revertAt >= 600);
        CHECK(revertAt < 900);
        // Monotone: once forgotten, it stays forgotten. A curve that flickered
        // would put the crowd back into the thrash hysteresis exists to stop.
        for (int age = revertAt; age <= 1200; age += 30)
            CHECK(!picks_flee(static_cast<double>(age)));

        std::fprintf(stdout,
                     "[utilai] freshness: a remembered danger mark stops changing "
                     "the decision at age %d s and expires entirely at %.0f s "
                     "(live traces %u -> %u)\n",
                     revertAt, static_cast<double>(mem_ttl_sec(FactThreat)),
                     mem.live_traces(21u, 0.0), mem.live_traces(21u, 900.0));
    }

    {
        MacroGrid grid;
        Registry reg;
        NpcPool pool;
        pool.init();
        AiMemory mem;
        NpcId id = 0;
        Entity e = make_body(reg, pool, 55, 55, 1, Faction::Citizens, id);
        CHECK(ai_remember_cell(mem, id, FactThreat, 55, 55, 1, 1.0f, 0.0));
        CHECK(ai_init(reg, kLayer) == 1u);

        AiConfig cfg;
        cfg.enabled = true;
        ai_step(reg, pool, grid, kLayer, 0.0, kSimDt, cfg, &mem);
        CHECK(reg.get<AiBrain>(e).currentVerb == kVerbFlee);
        const std::uint32_t before = digest_memory(mem, id);
        const std::uint16_t decisionsBefore = reg.get<AiBrain>(e).decisions;
        CHECK(decisionsBefore > 0u);

        // Ride the elevator: the record folds back and re-embodies as a NEW entity.
        fold_back(reg, pool, NpcRef{id, pool.generation(id)}, e);
        CHECK(!reg.valid(e));
        e = embody(reg, pool, id, kLayer);
        reg.get<Transform>(e).pos = vec3{55.5f * kCellSize, 55.5f * kCellSize,
                                        1.5f * kCellSize};
        CHECK(ai_init(reg, kLayer) == 1u);          // a brand-new brain...
        CHECK(reg.get<AiBrain>(e).decisions == 0u); // ...with no history
        CHECK(reg.get<AiBrain>(e).currentVerb == kVerbNone);
        CHECK(digest_memory(mem, id) == before);    // ...but the memory is intact

        // And it still decides the same way on the other side of the ride.
        const AiTick after = ai_step(reg, pool, grid, kLayer,
                                     static_cast<double>(kSimDt), kSimDt, cfg, &mem);
        CHECK(after.recalled == 1u);
        CHECK(reg.get<AiBrain>(e).currentVerb == kVerbFlee);
        std::fprintf(stdout,
                     "[utilai] body destroyed and rebuilt (the elevator path): brain "
                     "decisions %u -> 0, memory digest 0x%08x -> 0x%08x, intent "
                     "still '%s'\n",
                     decisionsBefore, before, digest_memory(mem, id),
                     kVerbIds[reg.get<AiBrain>(e).currentVerb]);
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        NpcId id = 0;
        Entity e = make_body(reg, pool, 32, 32, 1, Faction::Citizens, id);
        CHECK(ai_init(reg, kLayer) == 1u);
        AiBrain& brain = reg.get<AiBrain>(e);
        brain.currentVerb = kVerbPatrol;

        ZoneNav zn;
        zn.part.zones = 2;
        zn.part.at.assign(kMacroCells, static_cast<RoomId>(1));
        for (int cz = 0; cz < kMacroDim; ++cz)
            for (int cy = 0; cy < kMacroDim; ++cy)
                for (int cx = 48; cx < kMacroDim; ++cx)
                    zn.part.at[macro_index(cx, cy, cz)] = static_cast<RoomId>(2);
        zn.graph.zones = 2;
        zn.graph.offset = {0u, 1u, 2u};
        zn.graph.nbr = {static_cast<RoomId>(2), static_cast<RoomId>(1)};
        bake_zone_dist(zn.graph, zn.dist);
        zn.flow.planes = 1;
        zn.flow.dir.assign(kMacroCells, 1); // слот 0 = соседка, направление +x
        // `cells` несёт поперечник зоны, из него считается бюджет ноги в
        // прыжках ([game/zone_nav.h]). Ноль дал бы бюджет в один прыжок МОЛЧА.
        zn.part.cells = static_cast<std::uint32_t>(kMacroCells);
        CHECK(zn.built());
        CHECK(zone_hops_for_metres(zn.part, kPatrolLegMetres) >= 1u);

        // 1. НЕПОСТРОЕННЫЙ БЕЙК — NO-OP, НЕ UB (правило wander_step). Ни плана,
        //    ни ЗАЯВКИ, пока бейк в полёте.
        ZoneNav unbaked;
        PatrolTick t0 = ai_patrol_step(reg, unbaked, kLayer, nullptr, 1);
        CHECK(!reg.all_of<PatrolPlan>(e));
        CHECK(!reg.all_of<Steer>(e));   // компоненты не появилось ВООБЩЕ
        CHECK(t0.considered == 0u);

        Velocity& vel = reg.get<Velocity>(e);
        vel.v = vec3{kSentX, kSentY, 0.0f};
        PatrolTick t1 = ai_patrol_step(reg, zn, kLayer, nullptr, 1);
        CHECK(reg.all_of<PatrolPlan>(e));
        CHECK(reg.get<PatrolPlan>(e).zoneTo == static_cast<RoomId>(2));
        CHECK(claim_rank(reg, e, 1) == SteerRank::Patrol);
        CHECK(t1.considered == 1u);
        CHECK(t1.walking == 1u);
        CHECK(t1.arrived == 0u);
        CHECK(reg.get<Steer>(e).target.kind == TargetKind::Zone);
        CHECK(reg.get<Steer>(e).target.zone == static_cast<RoomId>(2));
        CHECK(reg.get<Steer>(e).target.speed == kErrandSpeed);
        CHECK(is_sentinel(vel));   // заявитель скорость не тронул
        const GuideTick g1 = guide_step(reg, zn, kLayer, 1, nullptr, nullptr);
        CHECK(g1.led == 1u);
        CHECK(g1.byRank[rank_slot(SteerRank::Patrol)] == 1u);
        CHECK(vel.v.x > 0.0f);  // вдоль поля...
        CHECK(vel.v.y == 0.0f); // ...и только вдоль него
        CHECK(vel.v.z == 0.0f); // ось гравитации принадлежит физике (NegZ)
        CHECK(std::fabs(vel.v.x - kErrandSpeed) < 1e-5f);

        reg.get<Transform>(e).pos.x = (50.0f + 0.5f) * kCellSize;
        PatrolTick t2 = ai_patrol_step(reg, zn, kLayer, nullptr, 2);
        CHECK(t2.arrived == 1u);
        CHECK(reg.get<PatrolPlan>(e).zoneTo == static_cast<RoomId>(1));
        CHECK(reg.get<PatrolPlan>(e).hops == 2u);

        GravityField sideways;
        sideways.regime = GravityRegime::PosX;
        sideways.global = vec3{9.81f, 0.0f, 0.0f};
        reg.get<Transform>(e).pos = vec3{(32.0f + 0.5f) * kCellSize,
                                        (32.0f + 0.5f) * kCellSize,
                                        (1.0f + 0.5f) * kCellSize};
        vel.v = vec3{0.25f, 0.0f, 0.0f};
        PatrolTick t3 = ai_patrol_step(reg, zn, kLayer, &sideways, 3);
        CHECK(vel.v.x == 0.25f); // сторож оси гравитации не тронут
        CHECK(claim_rank(reg, e, 3) == SteerRank::None);
        CHECK(t3.idle == 1u);
        CHECK(t3.walking == 0u);
        const GuideTick g3 = guide_step(reg, zn, kLayer, 3, &sideways, nullptr);
        CHECK(g3.stale == 1u);
        CHECK(g3.led + g3.held == 0u);
        CHECK(vel.v.x == 0.25f);

        CHECK(steer_claim(reg, e, 4, SteerRank::Flee,
                          target_dir(vec3{-1.0f, 0.0f, 0.0f}, kFleeSpeed)));
        vel.v = vec3{0.0f, 7.0f, 0.0f};
        PatrolTick t4 = ai_patrol_step(reg, zn, kLayer, nullptr, 4);
        CHECK(t4.considered == 0u); // отказ по рангу в знаменатель не входит
        CHECK(vel.v.y == 7.0f);
        // Заявка цела ЦЕЛИКОМ — и ранг, и цель: слабая поверх сильной не
        // ложится, а наряд её даже не пытался подать.
        CHECK(claim_rank(reg, e, 4) == SteerRank::Flee);
        CHECK(reg.get<Steer>(e).target.kind == TargetKind::Dir);

        reg.get<PatrolPlan>(e).cooldown = 0;
        CHECK(steer_claim(reg, e, 5, SteerRank::Walk,
                          target_zone(static_cast<RoomId>(1), kWalkSpeedMps)));
        PatrolTick t4b = ai_patrol_step(reg, zn, kLayer, nullptr, 5);
        CHECK(t4b.considered == 1u);
        CHECK(claim_rank(reg, e, 5) == SteerRank::Patrol);

        ZoneNav split = zn;
        {
            ZoneGraph disconnected;
            disconnected.zones = 2;
            disconnected.offset = {0u, 0u, 0u};
            bake_zone_dist(disconnected, split.dist);
        }
        reg.get<PatrolPlan>(e).zoneTo = kNoRoom;
        reg.get<PatrolPlan>(e).cooldown = 0;
        PatrolTick t5 = ai_patrol_step(reg, split, kLayer, nullptr, 6);
        CHECK(t5.unreachable == 1u);
        CHECK(t5.walking == 0u);
        CHECK(reg.get<PatrolPlan>(e).zoneTo == kNoRoom);
        CHECK(claim_rank(reg, e, 6) == SteerRank::None);

        CHECK(reg.get<PatrolPlan>(e).cooldown == kPatrolRepickCooldown);
        PatrolTick t6 = ai_patrol_step(reg, split, kLayer, nullptr, 7);
        CHECK(t6.unreachable == 0u);
        CHECK(t6.idle == 1u);
        CHECK(reg.get<PatrolPlan>(e).cooldown < kPatrolRepickCooldown);

        ZoneNav lone = zn;
        lone.graph.offset = {0u, 0u, 0u}; // обе зоны без соседок
        lone.graph.nbr.clear();
        CHECK(lone.built());
        reg.get<PatrolPlan>(e).zoneTo = kNoRoom;
        reg.get<PatrolPlan>(e).cooldown = 0;
        PatrolTick t7 = ai_patrol_step(reg, lone, kLayer, nullptr, 8);
        CHECK(t7.unreachable == 1u);
        CHECK(reg.get<PatrolPlan>(e).zoneTo == kNoRoom);
        CHECK(claim_rank(reg, e, 8) == SteerRank::None); // заявки нет — ведёт прогулка

        reg.emplace<Controller>(e, Controller{});
        brain.currentVerb = kVerbPatrol;
        vel.v = vec3{0.0f, 7.0f, 0.0f};
        const PatrolTick t8 = ai_patrol_step(reg, zn, kLayer, nullptr, 9);
        CHECK(vel.v.y == 7.0f);      // ввод человека не тронут
        CHECK(t8.considered == 0u);  // тело человека в знаменатель не входит
        CHECK(claim_rank(reg, e, 9) == SteerRank::None); // и заявки на него нет
        reg.remove<Controller>(e);
    }

    {
        ItemId anyGun = kInvalidItem;
        ItemId anyMelee = kInvalidItem;
        for (const ItemId it : item_rows()) {
            if (anyGun == kInvalidItem && ranged_for_item(it) != nullptr &&
                !ranged_is_thrown(it))
                anyGun = it;
            if (anyMelee == kInvalidItem && melee_for_item(it) != nullptr)
                anyMelee = it;
        }
        CHECK(anyGun != kInvalidItem);
        CHECK(anyMelee != kInvalidItem);

        MacroGrid grid;

        // 16a: Armed Liquidator sees a hostile Wild -> kVerbCombat.
        {
            Registry reg;
            NpcPool pool;
            pool.init();
            NpcId liqId = 0, wldId = 0;
            Entity liq = make_body(reg, pool, 30, 30, 1, Faction::Liquidators, liqId);
            Entity wld = make_body(reg, pool, 31, 30, 1, Faction::Wild, wldId); // 2 m away
            pool.inventory(liqId).slots[0] = ItemSlot{anyGun, 1};
            pool.inventory(liqId).slots[1] = ItemSlot{ranged_for_item(anyGun)->ammo, 5};
            CHECK(ai_init(reg, kLayer) == 2u);
            reg.emplace<Senses>(liq, Senses{wld, 2.0f, 1u, 0u, 1u});

            AiConfig cfg;
            cfg.enabled = true;
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;
            ai_step(reg, pool, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(liq).currentVerb == kVerbCombat);
        }

        // 16b: Unarmed Citizen with hostile Wild nearby stays unarmed and flees (not kVerbCombat).
        {
            Registry reg;
            NpcPool pool;
            pool.init();
            NpcId citId = 0, wldId = 0;
            Entity cit = make_body(reg, pool, 30, 30, 1, Faction::Citizens, citId);
            Entity wld = make_body(reg, pool, 31, 30, 1, Faction::Wild, wldId);
            CHECK(ai_init(reg, kLayer) == 2u);
            reg.emplace<Senses>(cit, Senses{wld, 2.0f, 1u, 0u, 1u});

            AiConfig cfg;
            cfg.enabled = true;
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;
            ai_step(reg, pool, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(cit).currentVerb == kVerbFlee);
            CHECK(reg.get<AiBrain>(cit).currentVerb != kVerbCombat);
        }

        // 16c: Strict Equipped decision: gun in bag but empty Equipped -> armed == false -> not kVerbCombat.
        {
            Registry reg;
            NpcPool pool;
            pool.init();
            NpcId liqId = 0, wldId = 0;
            Entity liq = make_body(reg, pool, 30, 30, 1, Faction::Liquidators, liqId);
            Entity wld = make_body(reg, pool, 31, 30, 1, Faction::Wild, wldId);
            pool.inventory(liqId).slots[0] = ItemSlot{anyGun, 1};
            reg.emplace<Equipped>(liq); // empty handL/handR -> strict read says unarmed
            CHECK(ai_init(reg, kLayer) == 2u);
            reg.emplace<Senses>(liq, Senses{wld, 2.0f, 1u, 0u, 1u});

            AiConfig cfg;
            cfg.enabled = true;
            cfg.hysteresis = false;
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;
            ai_step(reg, pool, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(liq).currentVerb != kVerbCombat);

            // Equipping the melee weapon in handL flips p.armed -> kVerbCombat.
            Equipped& eq = reg.get<Equipped>(liq);
            pool.inventory(liqId).slots[1] = ItemSlot{anyMelee, 1};
            CHECK(equip_item(pool.inventory(liqId), eq, 1));
            ai_step(reg, pool, grid, kLayer, 1.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 2);
            CHECK(reg.get<AiBrain>(liq).currentVerb == kVerbCombat);
        }

        // 16d: решение «бой» без ствола — замах дверью любого тела; тело при деле не дерётся
        {
            Registry reg;
            NpcPool pool;
            pool.init();
            NpcId liqId = 0, wldId = 0;
            Entity liq = make_body(reg, pool, 30, 30, 1, Faction::Liquidators, liqId);
            Entity wld = make_body(reg, pool, 30, 30, 1, Faction::Wild, wldId);
            reg.get<Transform>(wld).pos.x += 1.0f; // inside unarmed/melee reach
            pool.inventory(liqId).slots[0] = ItemSlot{anyMelee, 1};
            CHECK(ai_init(reg, kLayer) == 2u);
            CHECK(equip_item(pool.inventory(liqId), reg.get_or_emplace<Equipped>(liq), 0));
            reg.emplace<Senses>(liq, Senses{wld, 1.0f, 1u, 0u, 1u});
            auto brawl = [&](std::uint64_t from, std::uint64_t n) {
                std::uint32_t hits = 0;
                for (std::uint64_t t = from; t < from + n; ++t) {
                    reg.emplace_or_replace<Aim>(
                        liq, Aim{reg.get<Transform>(wld).pos,
                                 static_cast<std::uint32_t>(t)});
                    (void)ai_fight_step(reg, pool, kLayer, t, nullptr, nullptr, nullptr);
                    (void)look_step(reg, kLayer, steer_frame_of(nullptr), t);
                    hits += swing_step(reg, pool, nullptr, kLayer, t);
                }
                return hits;
            };

            reg.get<AiBrain>(liq).currentVerb = kVerbWork;
            reg.get<AiBrain>(wld).currentVerb = kVerbWork;
            CHECK(brawl(1u, 200u) == 0u);
            CHECK(pool.hp(wldId) == 100);

            AiConfig cfg;
            cfg.enabled = true;
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;
            ai_step(reg, pool, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 300u);
            CHECK(reg.get<AiBrain>(liq).currentVerb == kVerbCombat);
            CHECK(brawl(300u, 400u) > 0u);
            CHECK(pool.hp(wldId) < 100);
        }
    }

    {
        ItemId anyGun = kInvalidItem;
        ItemId anyMelee = kInvalidItem;
        for (const ItemId it : item_rows()) {
            if (anyGun == kInvalidItem && ranged_for_item(it) != nullptr &&
                !ranged_is_thrown(it))
                anyGun = it;
            if (anyMelee == kInvalidItem && melee_for_item(it) != nullptr)
                anyMelee = it;
        }
        CHECK(anyGun != kInvalidItem);
        CHECK(anyMelee != kInvalidItem);

        MacroGrid grid;
        // 17a: Unarmed Liquidator vs unarmed Wild at 4 m -> kVerbPatrol (equal odds).
        // Arming Wild flips hostilePower > allyPower * 1.25f -> strongerHostile -> kVerbFlee.
        {
            Registry reg;
            NpcPool pool;
            pool.init();
            NpcId liqId = 0, wldId = 0;
            Entity liq = make_body(reg, pool, 30, 30, 1, Faction::Liquidators, liqId);
            Entity wld = make_body(reg, pool, 32, 30, 1, Faction::Wild, wldId); // 4 m away
            CHECK(ai_init(reg, kLayer) == 2u);
            reg.emplace<Senses>(liq, Senses{wld, 4.0f, 1u, 0u, 1u});

            AiConfig cfg;
            cfg.enabled = true;
            cfg.hysteresis = false;
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;

            ai_step(reg, pool, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(liq).currentVerb == kVerbPatrol);

            // Armed foe against unarmed self -> strongerHostile -> kVerbFlee.
            pool.inventory(wldId).slots[0] = ItemSlot{anyGun, 1};
            pool.inventory(wldId).slots[1] = ItemSlot{ranged_for_item(anyGun)->ammo, 5};
            ai_step(reg, pool, grid, kLayer, 1.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 2);
            CHECK(reg.get<AiBrain>(liq).currentVerb == kVerbFlee);

            // Wounded melee self vs healthy gun foe -> strongerHostile -> kVerbFlee.
            pool.hp(liqId) = 60;
            pool.inventory(liqId).slots[0] = ItemSlot{anyMelee, 1};
            reg.get<Senses>(liq) = Senses{wld, 4.0f, 1u, 0u, 2u};
            ai_step(reg, pool, grid, kLayer, 2.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 3);
            CHECK(reg.get<AiBrain>(liq).currentVerb == kVerbFlee);

            // Dead Senses::foe is ignored safely without treating corpse as stronger hostile.
            reg.emplace<Dead>(wld, Dead{liq, 0});
            pool.hp(liqId) = 100;
            reg.get<Senses>(liq).visible = 0u;
            reg.get<Senses>(liq).foeDist = -1.0f;
            ai_step(reg, pool, grid, kLayer, 3.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 4);
            CHECK(reg.get<AiBrain>(liq).currentVerb == kVerbPatrol);
        }

        // 17c: Senses::heardDb -> Perception::gunfire (a loud noise alone).
        {
            Registry reg;
            NpcPool pool;
            pool.init();
            NpcId citId = 0, foeId = 0;
            Entity cit = make_body(reg, pool, 12, 12, 1, Faction::Citizens, citId);
            (void)make_body(reg, pool, 16, 12, 1, Faction::Wild, foeId);
            Needs calm{};
            calm.food = kNeedMax;
            calm.water = kNeedMax;
            calm.sleep = kNeedMax;
            calm.seeded = 1;
            pool.needs(citId) = calm;
            pool.needs(foeId) = calm;
            CHECK(ai_init(reg, kLayer) == 2u);

            // Loud gunshot heard alone (no visible foe) triggers
            // kVerbFlee via Perception::gunfire -> threat_max_pressure(0.75 * 1.0).
            reg.emplace<Senses>(cit, Senses{entt::null, -1.0f, 0u, static_cast<std::uint8_t>(kPainDb), 1u});
            AiConfig cfg;
            cfg.enabled = true;
            cfg.hysteresis = false;
            cfg.memory = false;
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;
            ai_step(reg, pool, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(cit).currentVerb == kVerbFlee);

        }
    }
}
