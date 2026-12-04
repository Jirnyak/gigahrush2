#include "game/ai.h"
#include "game/equip.h"
#include "game/faction_relations.h"
#include "game/guide.h"
#include "game/needs.h"
#include "game/room.h"
#include "game/wander.h"
#include "sim/diffusion.h"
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
inline bool claimed(const Registry& reg, Entity e, std::uint64_t tick) {
    return claim_rank(reg, e, tick) != SteerRank::None;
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
    pool.hp(id) = 100;
    pool.max_hp(id) = 100;
    const Entity e = embody(reg, pool, id, kLayer);
    reg.get<Transform>(e).pos =
        vec3{(static_cast<float>(cx) + 0.5f) * kCellSize,
             (static_cast<float>(cy) + 0.5f) * kCellSize,
             (static_cast<float>(cz) + 0.5f) * kCellSize};
    outId = id;
    return e;
}

// Snapshot every body's Velocity to the sentinel.
inline void arm_sentinels(Registry& reg, const std::vector<Entity>& bodies) {
    for (Entity e : bodies) reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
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
    p.faction = static_cast<std::uint16_t>(f);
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
        p.faction = static_cast<std::uint16_t>(Faction::Citizens);
        p.hp = 100.0f;
        p.maxHp = 100.0f;
        p.danger = 0.0f;

        float a[kIntentCount];
        float b[kIntentCount];
        score_intents(p, fresh, a);
        score_intents(p, fresh, b);
        // Purity: same inputs, same output, bit for bit. No stored RNG, no clock.
        for (int i = 0; i < kIntentCount; ++i) CHECK(a[i] == b[i]);

        // Every score is inside the band the reference clamps to.
        for (int i = 0; i < kIntentCount; ++i) {
            CHECK(a[i] >= 0.0f);
            CHECK(a[i] <= 100.0f);
        }

        const std::uint8_t calm = select_intent_raw(a);
        CHECK(calm != IntentFlee);
        CHECK(calm != IntentSafety);
        CHECK(calm != IntentHeal);   // hp == maxHp -> healthPressure 0

        // Turn the one live threat channel up and flee must overtake it. Nothing
        // else changed, so this isolates the diffusion field's contribution.
        p.danger = 100.0f;
        float hot[kIntentCount];
        score_intents(p, fresh, hot);
        CHECK(hot[IntentFlee] > a[IntentFlee]);
        CHECK(select_intent_raw(hot) == IntentFlee);

        Needs unseeded{};
        CHECK(unseeded.seeded == 0);
        float starving[kIntentCount];
        p.danger = 0.0f;
        score_intents(p, unseeded, starving);
        const std::uint8_t crisis = select_intent_raw(starving);
        CHECK(crisis == IntentDrink || crisis == IntentEat);
        CHECK(starving[IntentDrink] > a[IntentDrink]);
    }

    {
        float s[kIntentCount];
        for (int i = 0; i < kIntentCount; ++i) s[i] = 0.0f;

        // No valid incumbent -> raw argmax.
        s[IntentWork] = 30.0f;
        CHECK(select_intent(s, kIntentNone) == IntentWork);

        // A challenger inside the margin does NOT take over.
        s[IntentSocial] = 30.0f + kSwitchMargin - 0.5f;
        CHECK(select_intent(s, IntentWork) == IntentWork);
        // Strictly past the margin, it does.
        s[IntentSocial] = 30.0f + kSwitchMargin + 0.5f;
        CHECK(select_intent(s, IntentWork) == IntentSocial);

        for (int i = 0; i < kIntentCount; ++i) s[i] = 0.0f;
        s[IntentWork] = 55.0f;
        s[IntentFlee] = 57.0f;                       // выше, но внутри порога
        CHECK(s[IntentFlee] > s[IntentWork]);
        CHECK(s[IntentFlee] <= s[IntentWork] + kSwitchMargin);
        CHECK(select_intent(s, IntentWork) == IntentWork);
        // За порогом — перебивает, и БЕЗ всякой принадлежности к классу: тот
        // же ответ даёт мирное «общаться» с тем же счётом.
        s[IntentFlee] = 55.0f + kSwitchMargin + 0.5f;
        CHECK(select_intent(s, IntentWork) == IntentFlee);
        for (int i = 0; i < kIntentCount; ++i) s[i] = 0.0f;
        s[IntentWork] = 55.0f;
        s[IntentSocial] = 55.0f + kSwitchMargin + 0.5f;
        CHECK(select_intent(s, IntentSocial) == IntentSocial);
        CHECK(select_intent(s, IntentWork) == IntentSocial);

        {
            Perception calm = calm_citizen(4242u);
            Needs full{};
            full.food = kNeedMax;
            full.water = kNeedMax;
            full.sleep = kNeedMax;
            full.seeded = 1;
            float quiet[kIntentCount];
            score_intents(calm, full, quiet);
            Perception scared = calm;
            scared.danger = 1.0f;          // поле опасности на капе
            scared.visibleHostiles = 2;
            float alarmed[kIntentCount];
            score_intents(scared, full, alarmed);
            CHECK(alarmed[IntentFlee] - alarmed[IntentWork] >
                  quiet[IntentFlee] - quiet[IntentWork] + 10.0f * kSwitchMargin);
            CHECK(select_intent(alarmed, IntentWork) == IntentFlee);
        }

        // Ties favour the lower index, which is why the enum order is frozen.
        for (int i = 0; i < kIntentCount; ++i) s[i] = 42.0f;
        CHECK(select_intent_raw(s) == 0);

        // The stickiness curve's stated band.
        CHECK(stickiness_amount(0.0f) == kStickBase);
        CHECK(stickiness_amount(1000.0f) == kStickBase + kStickCap);
        CHECK(stickiness_amount(10.0f) > stickiness_amount(1.0f));
    }

    std::uint32_t switchesOn = 0;
    std::uint32_t switchesOff = 0;
    {
        constexpr int kBodies = 8;
        constexpr int kTicks = 100;
        constexpr float kCalmDanger = 2.0f;  // threat 0.02 -> work leads
        constexpr float kScaryDanger = 25.0f; // threat 0.25 -> flee leads

        MacroGrid grid;              // all air; only the gradient's wall test reads it
        Field<float> danger(0.0f);

        for (int arm = 0; arm < 2; ++arm) {
            const bool hyst = (arm == 0);

            Registry reg;
            NpcPool pool;
            pool.init();

            std::vector<Entity> bodies;
            for (int i = 0; i < kBodies; ++i) {
                NpcId id = 0;
                bodies.push_back(
                    make_body(reg, pool, 20 + i, 20, 1, Faction::Citizens, id));
            }
            CHECK(ai_init(reg, kLayer) == static_cast<std::uint32_t>(kBodies));

            AiConfig cfg;
            cfg.enabled = true;
            cfg.hysteresis = hyst;
            cfg.rethinkBaseSec = 0.0f;   // re-plan every tick
            cfg.rethinkSpreadSec = 0.0f;

            double now = 0.0;
            std::uint32_t replans = 0;
            for (int t = 0; t < kTicks; ++t) {
                danger.fill((t % 2) == 0 ? kCalmDanger : kScaryDanger);
                const AiTick tick =
                    ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg);
                CHECK(tick.considered == static_cast<std::uint32_t>(kBodies));
                replans += tick.replanned;
                now += static_cast<double>(kSimDt);
            }
            CHECK(replans == static_cast<std::uint32_t>(kBodies * kTicks));

            std::uint32_t total = 0;
            for (Entity e : bodies) total += reg.get<AiBrain>(e).switches;
            if (hyst) switchesOn = total; else switchesOff = total;

            for (Entity e : bodies) CHECK(!reg.all_of<Steer>(e));
        }

        std::fprintf(stdout,
                     "[utilai] intent switches over %d re-plans (%d bodies x %d "
                     "ticks): hysteresis ON = %u, OFF = %u\n",
                     kBodies * kTicks, kBodies, kTicks, switchesOn, switchesOff);
        std::fprintf(stdout,
                     "[utilai] per 100 re-plans per body: ON = %.1f, OFF = %.1f\n",
                     100.0 * static_cast<double>(switchesOn) /
                         static_cast<double>(kBodies * kTicks),
                     100.0 * static_cast<double>(switchesOff) /
                         static_cast<double>(kBodies * kTicks));

        CHECK(switchesOff >= static_cast<std::uint32_t>(kBodies * (kTicks - 20)));
        CHECK(switchesOn <= static_cast<std::uint32_t>(kBodies));
        CHECK(switchesOff > switchesOn * 10u + 10u);
    }

    {
        constexpr int kGroup = 12;   // bodies per group
        constexpr int kTicks = 200;  // >> kWanderPeriod, so every body is visited

        MacroGrid grid;   // all air
        Field<float> danger(0.0f);
        for (int x = 64; x < kMacroDim; ++x)
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    danger.at(x, y, z) = static_cast<float>((x - 63) * 4);

        ZoneNav zn;
        zone_fixture::arm_zones_plus_x(zn);
        CHECK(zn.built());                      // or wander_step returns at once
        // Два чтения шага подделаны, и оба проверены: таблица ведёт из зоны 1 в
        // зону 2, плоскость соседки говорит «+x», и «+x» правда горизонтален.
        CHECK(zone_walk_dir(zn, 1, 2, 20, 30, 1, 2) == 1);
        CHECK(nav::kNavDir[1][2] == 0);         // +x really is a horizontal step

        Registry reg;
        NpcPool pool;
        pool.init();

        std::vector<Entity> groupA;   // calm half: wander must own these
        std::vector<Entity> groupB;   // ramp half: ai must own these
        std::vector<Entity> all;
        for (int i = 0; i < kGroup; ++i) {
            NpcId id = 0;
            groupA.push_back(
                make_body(reg, pool, 20 + i, 30, 1, Faction::Citizens, id));
            groupB.push_back(
                make_body(reg, pool, 70 + i, 30, 1, Faction::Citizens, id));
        }
        for (Entity e : groupA) all.push_back(e);
        for (Entity e : groupB) all.push_back(e);

        const vec3 gB = diffusion_gradient(danger, grid, 70, 30, 1);
        const vec3 gA = diffusion_gradient(danger, grid, 20, 30, 1);
        CHECK(gB.x * gB.x + gB.y * gB.y > kMinFleeGrad2);
        CHECK(gA.x * gA.x + gA.y * gA.y <= kMinFleeGrad2);

        CHECK(wander_init(reg, kLayer) ==
              static_cast<std::uint32_t>(2 * kGroup));
        CHECK(ai_init(reg, kLayer) == static_cast<std::uint32_t>(2 * kGroup));

        AiConfig cfg;
        cfg.enabled = true;   // hysteresis left ON: this is the shipping config

        CHECK(kFleeSpeed == kRunSpeedMps);
        CHECK(kErrandSpeed == kWalkSpeedMps);

        std::uint32_t selfWriters = 0;    // заявитель тронул скорость САМ
        std::uint32_t wroteNoClaim = 0;   // писатель написал тело без ЖИВОЙ заявки
        std::uint32_t claimedNotLed = 0;  // заявка подана, а ведения не случилось
        std::uint32_t ledMismatch = 0;    // «написанных тел» != `led + held`
        std::uint32_t movedTotal = 0, ledTotal = 0, heldTotal = 0;
        std::uint32_t byRank[kSteerRankCount] = {};
        std::uint32_t staleTotal = 0, bogusTotal = 0;
        std::uint32_t unresolvedTotal = 0, foreignTotal = 0;
        std::uint32_t fleeOnCalm = 0;     // спокойная половина заявила БЕГСТВО
        std::uint32_t calmOnRamp = 0;     // половина с градиентом НЕ заявила бегство

        double now = 0.0;
        for (int t = 0; t < kTicks; ++t) {
            const std::uint64_t tk = static_cast<std::uint64_t>(t);
            arm_sentinels(reg, all);

            const AiTick tick =
                ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg,
                        nullptr, nullptr, nullptr, nullptr, tk);
            CHECK(tick.considered == static_cast<std::uint32_t>(2 * kGroup));
            CHECK(tick.aiOwned + tick.wanderOwned == tick.considered);
            ai_patrol_step(reg, zn, kLayer, nullptr, tk);
            wander_step(reg, grid, pool, zn, kLayer, tk);

            for (Entity e : all)
                if (!is_sentinel(reg.get<Velocity>(e))) ++selfWriters;

            for (Entity e : groupA)
                if (claim_rank(reg, e, tk) == SteerRank::Flee) ++fleeOnCalm;
            for (Entity e : groupB)
                if (claim_rank(reg, e, tk) != SteerRank::Flee) ++calmOnRamp;

            // ОДИН ПРОХОД ВЕДЕНИЯ.
            const GuideTick g = guide_step(reg, zn, kLayer, tk, nullptr, nullptr);
            std::uint32_t moved = 0;
            for (Entity e : all) {
                const bool w = !is_sentinel(reg.get<Velocity>(e));
                const bool c = claimed(reg, e, tk);
                if (w) ++moved;
                if (w && !c) ++wroteNoClaim;
                if (!w && c) ++claimedNotLed;
            }
            if (moved != g.led + g.held) ++ledMismatch;
            movedTotal += moved;
            ledTotal += g.led;
            heldTotal += g.held;
            for (std::size_t r = 0; r < kSteerRankCount; ++r)
                byRank[r] += g.byRank[r];
            staleTotal += g.stale;
            bogusTotal += g.bogus;
            unresolvedTotal += g.unresolved;
            foreignTotal += g.foreign;

            now += static_cast<double>(kSimDt);
        }

        std::fprintf(stdout,
                     "[utilai] %d тиков x %d тел: заявители написали скорость %u "
                     "раз (обязан ноль), ведение написало %u тел (%u по цели + %u "
                     "владеемым нулём); по рангам бегство %u, наряд %u, прогулка "
                     "%u; заявок прошлого тика %u\n",
                     kTicks, 2 * kGroup, selfWriters, movedTotal, ledTotal,
                     heldTotal, byRank[rank_slot(SteerRank::Flee)],
                     byRank[rank_slot(SteerRank::Patrol)],
                     byRank[rank_slot(SteerRank::Walk)], staleTotal);

        // THE assertions this whole lane exists for.
        CHECK(selfWriters == 0);     // писатель ОДИН, и он не здесь
        CHECK(wroteNoClaim == 0);    // без живой заявки тело не пишется ВООБЩЕ
        CHECK(claimedNotLed == 0);   // заявлено -> проведено (заявка исполнима)
        CHECK(ledMismatch == 0);     // ровно одна запись на тело
        CHECK(movedTotal == ledTotal + heldTotal);
        CHECK(ledTotal > 0);
        CHECK(byRank[rank_slot(SteerRank::Flee)] > 0);
        CHECK(byRank[rank_slot(SteerRank::Walk)] > 0);
        CHECK(byRank[rank_slot(SteerRank::None)] == 0);
        // САМОПРОВЕРКИ ПРОХОДА. Непонятный байт, недостижимая ЗАЯВЛЕННАЯ цель и
        // заявка на чужом теле обязаны быть нулём — это не статистика.
        CHECK(bogusTotal == 0);
        CHECK(unresolvedTotal == 0);
        CHECK(foreignTotal == 0);
        CHECK(staleTotal > 0);
        CHECK(fleeOnCalm == 0);
        CHECK(calmOnRamp == 0);

        const std::uint64_t kDirTick = static_cast<std::uint64_t>(kTicks);
        arm_sentinels(reg, all);
        ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg, nullptr,
                nullptr, nullptr, nullptr, kDirTick);
        std::uint32_t steeredBeforeGuide = 0;
        for (Entity e : all)
            if (!is_sentinel(reg.get<Velocity>(e))) ++steeredBeforeGuide;
        CHECK(steeredBeforeGuide == 0);
        const GuideTick gDir = guide_step(reg, zn, kLayer, kDirTick, nullptr, nullptr);
        CHECK(gDir.led == static_cast<std::uint32_t>(kGroup));   // только B
        CHECK(gDir.held == 0u);
        CHECK(gDir.byRank[rank_slot(SteerRank::Flee)] ==
              static_cast<std::uint32_t>(kGroup));
        for (Entity e : groupB) {
            const Velocity& v = reg.get<Velocity>(e);
            CHECK(v.v.x < 0.0f);
            CHECK(v.v.z == 0.0f);   // z is gravity's, never the writer's
            const float sp = std::sqrt(v.v.x * v.v.x + v.v.y * v.v.y);
            CHECK(std::fabs(sp - kFleeSpeed) < 1e-3f);
        }
        for (Entity e : groupA) CHECK(is_sentinel(reg.get<Velocity>(e)));

        const std::uint64_t kStrongTick = 1000;
        std::uint32_t handClaims = 0;
        for (Entity e : all)
            if (steer_claim(reg, e, kStrongTick, SteerRank::Flee,
                            target_dir(vec3{-1.0f, 0.0f, 0.0f}, kFleeSpeed)))
                ++handClaims;
        CHECK(handClaims == static_cast<std::uint32_t>(2 * kGroup));
        arm_sentinels(reg, all);
        const WanderTick wStrong =
            wander_step(reg, grid, pool, zn, kLayer, kStrongTick);
        CHECK(wStrong.considered == 0u);
        CHECK(wStrong.walking == 0u);
        std::uint32_t overwritten = 0, touched = 0;
        for (Entity e : all) {
            const Steer& s = reg.get<Steer>(e);
            if (s.rank != SteerRank::Flee || s.target.kind != TargetKind::Dir ||
                s.target.dir.x != -1.0f)
                ++overwritten;
            if (!is_sentinel(reg.get<Velocity>(e))) ++touched;
        }
        CHECK(overwritten == 0u);
        CHECK(touched == 0u);
        // ...и ведёт тело именно СИЛЬНАЯ заявка: -x на темпе паники.
        const GuideTick gStrong =
            guide_step(reg, zn, kLayer, kStrongTick, nullptr, nullptr);
        CHECK(gStrong.led == static_cast<std::uint32_t>(2 * kGroup));
        CHECK(gStrong.byRank[rank_slot(SteerRank::Flee)] ==
              static_cast<std::uint32_t>(2 * kGroup));
        std::uint32_t wrongDir = 0;
        for (Entity e : all) {
            const Velocity& v = reg.get<Velocity>(e);
            if (v.v.x >= 0.0f || std::fabs(v.v.y) > 1e-6f ||
                std::fabs(std::sqrt(v.v.x * v.v.x + v.v.y * v.v.y) - kFleeSpeed) >
                    1e-3f)
                ++wrongDir;
        }
        CHECK(wrongDir == 0u);

        for (Entity e : all) reg.get<Steer>(e).rank = SteerRank::None;
        std::uint32_t visited = 0, walkClaims = 0, walkLed = 0;
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t) {
            const std::uint64_t tk = kStrongTick + 1 + t;
            arm_sentinels(reg, all);
            visited += wander_step(reg, grid, pool, zn, kLayer, tk).considered;
            guide_step(reg, zn, kLayer, tk, nullptr, nullptr);
            for (Entity e : all) {
                if (claim_rank(reg, e, tk) == SteerRank::Walk) ++walkClaims;
                if (!is_sentinel(reg.get<Velocity>(e))) ++walkLed;
            }
        }
        CHECK(visited == static_cast<std::uint32_t>(2 * kGroup));
        CHECK(walkClaims == static_cast<std::uint32_t>(2 * kGroup));
        CHECK(walkLed == static_cast<std::uint32_t>(2 * kGroup));
        std::fprintf(stdout,
                     "[utilai] гейт заявки: при сильной заявке прогулка "
                     "рассмотрела %u тел и написала %u; без заявки за период "
                     "стаггера рассмотрела %u, заявила %u, ведение написало %u\n",
                     wStrong.considered, touched, visited, walkClaims, walkLed);

        const std::uint64_t kBadTick = kStrongTick + 100;
        const Entity victim = groupA[0];
        CHECK(steer_claim(reg, victim, kBadTick, SteerRank::Walk,
                          target_dir(vec3{1.0f, 0.0f, 0.0f}, kWalkSpeedMps)));
        CHECK(steer_claim_live(reg.get<Steer>(victim), kBadTick));
        reg.get<Steer>(victim).rank = static_cast<SteerRank>(42);
        CHECK(!steer_claim_live(reg.get<Steer>(victim), kBadTick));
        CHECK(!steer_claimed_by_stronger(reg, victim, SteerRank::Walk, kBadTick));
        arm_sentinels(reg, all);
        const GuideTick gBad = guide_step(reg, zn, kLayer, kBadTick, nullptr, nullptr);
        CHECK(gBad.bogus == 1u);
        CHECK(gBad.led + gBad.held == 0u);   // ни это тело, ни чужие просрочки
        CHECK(is_sentinel(reg.get<Velocity>(victim)));
        std::uint32_t victimWalk = 0, victimLed = 0;
        for (std::uint64_t t = 1; t <= kWanderPeriod; ++t) {
            const std::uint64_t tk = kBadTick + t;
            arm_sentinels(reg, all);
            wander_step(reg, grid, pool, zn, kLayer, tk);
            guide_step(reg, zn, kLayer, tk, nullptr, nullptr);
            if (claim_rank(reg, victim, tk) == SteerRank::Walk) ++victimWalk;
            if (!is_sentinel(reg.get<Velocity>(victim))) ++victimLed;
        }
        CHECK(victimWalk == 1u);
        CHECK(victimLed == 1u);
        std::fprintf(stdout,
                     "[utilai] испорченный байт ранга (42): заявка не жива, "
                     "ведение не написало тело (bogus %u), прогулка подхватила "
                     "его за %u тиков стаггера\n",
                     gBad.bogus, kWanderPeriod);
    }

    {
        MacroGrid grid;
        Field<float> danger(0.0f);
        for (int x = 0; x < kMacroDim; ++x)
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    danger.at(x, y, z) = static_cast<float>(x * 2);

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
                ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt);
            CHECK(tick.considered == 0);
            CHECK(tick.replanned == 0);
            CHECK(tick.aiOwned == 0);
            now += static_cast<double>(kSimDt);
        }
        // Nothing steered, nothing decided, и ЗАЯВКИ НЕ ПОЯВИЛОСЬ ВОВСЕ.
        CHECK(is_sentinel(reg.get<Velocity>(e)));
        const AiBrain& b = reg.get<AiBrain>(e);
        CHECK(b.currentIntent == kIntentNone);
        CHECK(b.decisions == 0);
        CHECK(!reg.all_of<Steer>(e));

        NpcId bare = 0;
        const Entity naked = make_body(reg, pool, 10, 40, 1, Faction::Wild, bare);
        CHECK(!reg.all_of<AiBrain>(naked));
        CHECK(!reg.all_of<Steer>(naked));
        CHECK(!steer_claimed_by_stronger(reg, naked, SteerRank::Walk, 0));
    }

    {
        MacroGrid grid;
        Field<float> danger(0.0f);
        for (int x = 0; x < kMacroDim; ++x)
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    danger.at(x, y, z) = static_cast<float>(x * 2);

        Registry reg;
        NpcPool pool;
        pool.init();
        NpcId id = 0;
        const Entity e = make_body(reg, pool, 80, 40, 1, Faction::Citizens, id);
        CHECK(ai_init(reg, kLayer) == 1u);
        ZoneNav zn;   // непостроенный: цель-ПЕЛЕНГ нава не спрашивает вовсе

        AiConfig cfg;
        cfg.enabled = true;

        double now = 0.0;
        ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg, nullptr,
                nullptr, nullptr, nullptr, 1);
        CHECK(reg.get<AiBrain>(e).currentIntent == IntentFlee);
        CHECK(claim_rank(reg, e, 1) == SteerRank::Flee);

        danger.fill(90.0f);
        now += static_cast<double>(kSimDt);
        reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
        const AiTick t2 = ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt,
                                  cfg, nullptr, nullptr, nullptr, nullptr, 2);
        CHECK(reg.get<AiBrain>(e).currentIntent == IntentFlee);
        CHECK(claim_rank(reg, e, 2) == SteerRank::None);
        CHECK(t2.wanderOwned == 1);
        CHECK(t2.aiOwned == 0);
        CHECK(is_sentinel(reg.get<Velocity>(e)));   // заявитель не пишет никогда
        CHECK(reg.all_of<Steer>(e));
        const GuideTick gStale = guide_step(reg, zn, kLayer, 2, nullptr, nullptr);
        CHECK(gStale.stale == 1u);
        CHECK(gStale.led + gStale.held == 0u);
        CHECK(is_sentinel(reg.get<Velocity>(e)));

        for (int x = 0; x < kMacroDim; ++x)
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    danger.at(x, y, z) = static_cast<float>(x * 2);
        now += static_cast<double>(kSimDt);
        ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg, nullptr,
                nullptr, nullptr, nullptr, 3);
        CHECK(claim_rank(reg, e, 3) == SteerRank::Flee);

        reg.emplace<CameraTag>(e, CameraTag{});
        reg.emplace<Controller>(e, Controller{7.0f, {0, 0, 0}, false});
        now += static_cast<double>(kSimDt);
        reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
        const AiTick t3 = ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt,
                                  cfg, nullptr, nullptr, nullptr, nullptr, 4);
        CHECK(claim_rank(reg, e, 4) == SteerRank::None);
        CHECK(t3.considered == 0);   // out of scope entirely once possessed
        CHECK(is_sentinel(reg.get<Velocity>(e)));

        CHECK(steer_claim(reg, e, 5, SteerRank::Flee,
                          target_dir(vec3{-1.0f, 0.0f, 0.0f}, kFleeSpeed)));
        const GuideTick gHuman = guide_step(reg, zn, kLayer, 5, nullptr, nullptr);
        CHECK(gHuman.foreign == 1u);
        CHECK(is_sentinel(reg.get<Velocity>(e)));

        reg.remove<CameraTag>(e);
        reg.remove<Controller>(e);
        reg.emplace<Corpse>(e, Corpse{});
        CHECK(steer_claim(reg, e, 6, SteerRank::Flee,
                          target_dir(vec3{-1.0f, 0.0f, 0.0f}, kFleeSpeed)));
        const GuideTick gDead = guide_step(reg, zn, kLayer, 6, nullptr, nullptr);
        CHECK(gDead.foreign == 1u);
        CHECK(is_sentinel(reg.get<Velocity>(e)));
        reg.remove<Corpse>(e);

        now += static_cast<double>(kSimDt);
        ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg, nullptr,
                nullptr, nullptr, nullptr, 7);
        CHECK(claim_rank(reg, e, 7) == SteerRank::Flee);
        CHECK(steer_claimed_by_stronger(reg, e, SteerRank::Walk, 7));
        AiConfig off;              // отгрузочная конфигурация: ИИ выключен
        CHECK(!off.enabled);
        now += static_cast<double>(kSimDt);
        const AiTick t4 = ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt,
                                  off, nullptr, nullptr, nullptr, nullptr, 8);
        CHECK(t4.considered == 0u);
        CHECK(claim_rank(reg, e, 8) == SteerRank::None);
        CHECK(!steer_claimed_by_stronger(reg, e, SteerRank::Walk, 8));
    }

    {
        MacroGrid grid;
        Field<float> danger(0.0f);
        for (int x = 0; x < kMacroDim; ++x)
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    danger.at(x, y, z) = static_cast<float>(x);

        std::vector<std::uint32_t> intents[2];
        std::vector<std::uint32_t> decisions[2];
        std::vector<float> vx[2];

        for (int run = 0; run < 2; ++run) {
            Registry reg;
            NpcPool pool;
            pool.init();
            std::vector<Entity> bodies;
            for (int i = 0; i < 16; ++i) {
                NpcId id = 0;
                bodies.push_back(make_body(reg, pool, 60 + i, 50, 1,
                                           static_cast<Faction>(i % 5), id));
            }
            ai_init(reg, kLayer);

            AiConfig cfg;
            cfg.enabled = true;
            ZoneNav zn;
            double now = 0.0;
            for (int t = 0; t < 600; ++t) {   // ~4.8 s: several full re-plan cycles
                const std::uint64_t tk = static_cast<std::uint64_t>(t);
                ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg,
                        nullptr, nullptr, nullptr, nullptr, tk);
                guide_step(reg, zn, kLayer, tk, nullptr, nullptr);
                now += static_cast<double>(kSimDt);
            }
            std::uint32_t steered = 0;
            for (Entity e : bodies) {
                const AiBrain& b = reg.get<AiBrain>(e);
                intents[run].push_back(b.currentIntent);
                decisions[run].push_back(b.decisions);
                const float x = reg.get<Velocity>(e).v.x;
                if (x != 0.0f) ++steered;
                vx[run].push_back(x);
            }
            CHECK(steered > 0u);
            // The staggered cadence really did fire several times per body, so
            // the comparison covers re-planning and not just the first commit.
            for (std::uint32_t d : decisions[run]) CHECK(d >= 2u);
        }
        CHECK(intents[0].size() == intents[1].size());
        for (std::size_t i = 0; i < intents[0].size(); ++i) {
            CHECK(intents[0][i] == intents[1][i]);
            CHECK(decisions[0][i] == decisions[1][i]);
            CHECK(vx[0][i] == vx[1][i]);
        }
    }

    {
        for (int c = 0; c < kMacroDim; c += 17) {
            const std::uint32_t pay = mem_pack_cell(c, kMacroDim - 1 - c, (c + 5) % kMacroDim);
            CHECK(mem_cell_x(pay) == c);
            CHECK(mem_cell_y(pay) == kMacroDim - 1 - c);
            CHECK(mem_cell_z(pay) == (c + 5) % kMacroDim);
        }
        CHECK(mem_pack_cell(127, 127, 127) == kMemPayloadMask); // 21 bits, all set

        const MemoryTrace probe = mem_trace(MemDanger, mem_pack_cell(3, 4, 5), 0.5f, 12.0f);
        CHECK(probe.kind() == MemDanger);
        CHECK(probe.payload() == mem_pack_cell(3, 4, 5));
        CHECK(std::fabs(probe.strength() - 0.5f) < 1.0f / 127.0f);
        CHECK(mem_trace(MemDanger, 0u, 0.0f, 0.0f).strength() == 0.0f);
        CHECK(mem_trace(MemDanger, 0u, 1.0f, 0.0f).strength() == 1.0f);
        CHECK(mem_trace(MemDanger, 0u, 9.0f, 0.0f).strength() == 1.0f);  // clamped
        CHECK(mem_trace(MemDanger, 0u, -9.0f, 0.0f).strength() == 0.0f); // clamped
        CHECK(probe.seenAt == 12.0f);
        CHECK(!probe.empty());
        CHECK(MemoryTrace{}.empty());   // a zeroed slot is EMPTY, not a fact about cell 0

        AiMemory mem;
        CHECK(mem.rows() == 0u);
        CHECK(mem.resident_bytes() == 0u);
        CHECK(mem.live_traces(7u, 0.0) == 0u);      // legal on an unallocated id
        CHECK(mem.row(999999u).slot[0].empty());    // ...and returns the blank row

        CHECK(ai_remember_cell(mem, 7u, MemDanger, 40, 40, 1, 1.0f, 0.0));
        CHECK(mem.rows() == kMemChunk);             // one chunk, not 2^20
        CHECK(mem.resident_bytes() >= kMemChunk * sizeof(MemoryRow));
        CHECK(mem.live_traces(7u, 0.0) == 1u);
        CHECK(mem.writes() == 1u);
        CHECK(mem.coalesced() == 0u);

        std::fprintf(stdout,
                     "[utilai] memory footprint: trace %zu B, row %zu B (%d slots) "
                     "-> %.1f KiB resident after 1 write (%u rows); projected %.1f "
                     "MiB at the 950k active target, %.1f MiB at the full 2^20\n",
                     sizeof(MemoryTrace), sizeof(MemoryRow), kMemSlots,
                     static_cast<double>(mem.resident_bytes()) / 1024.0, mem.rows(),
                     static_cast<double>(kNpcActiveTarget) *
                         static_cast<double>(sizeof(MemoryRow)) / 1048576.0,
                     static_cast<double>(kNpcPoolSize) *
                         static_cast<double>(sizeof(MemoryRow)) / 1048576.0);

        for (int t = 1; t < 200; ++t)
            CHECK(ai_remember_cell(mem, 7u, MemDanger, 40, 40, 1, 1.0f,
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
            CHECK(ai_remember_cell(ring, 3u, MemFood, 50 + i, 60, 1,
                                   1.0f - 0.1f * static_cast<float>(i), 0.0));
        }
        CHECK(ring.live_traces(3u, 0.0) == static_cast<std::uint32_t>(kMemSlots));
        CHECK(ring.writes() == static_cast<std::uint32_t>(kMemSlots));
        CHECK(ring.evictions() == 0u);
        const std::uint32_t keptSlot1 = ring.row(3u).slot[1].packed;
        // The ninth fact must displace the WEAKEST (slot 7), not the oldest.
        CHECK(ai_remember_cell(ring, 3u, MemFood, 99, 99, 1, 1.0f, 0.0));
        CHECK(ring.live_traces(3u, 0.0) == static_cast<std::uint32_t>(kMemSlots));
        CHECK(ring.evictions() == 1u);
        CHECK(ring.row(3u).slot[kMemSlots - 1].payload() == mem_pack_cell(99, 99, 1));
        CHECK(ring.row(3u).slot[1].packed == keptSlot1); // an innocent slot survived

        CHECK(mem_ttl_sec(MemDanger) == 900.0f);
        CHECK(mem_ttl_sec(MemFood) == 720.0f);
        CHECK(mem_ttl_sec(MemNone) == 0.0f);
        AiMemory aging;
        CHECK(ai_remember_cell(aging, 5u, MemDanger, 10, 10, 1, 1.0f, 0.0));
        CHECK(aging.live_traces(5u, 899.0) == 1u);
        CHECK(aging.live_traces(5u, 900.0) == 0u); // exactly at the TTL: gone
        // ...and the dead slot is REUSED rather than a ninth allocated.
        CHECK(ai_remember_cell(aging, 5u, MemFood, 11, 11, 1, 1.0f, 901.0));
        CHECK(aging.live_traces(5u, 901.0) == 1u);
        CHECK(aging.writes() == 2u);
        CHECK(aging.evictions() == 0u);
        CHECK(aging.row(5u).slot[0].kind() == MemFood); // slot 0, the expired one

        // The freshness curve is the reference's: 30 at t=0, 0 at exactly 900 s.
        CHECK(mem_freshness(0.0f) == kMemFreshnessMax);
        CHECK(mem_freshness(29.0f) == kMemFreshnessMax);
        CHECK(mem_freshness(30.0f) == kMemFreshnessMax - 1.0f);
        CHECK(mem_freshness(900.0f) == 0.0f);
        CHECK(mem_freshness(5000.0f) == 0.0f);

        AiMemory guard;
        CHECK(!ai_remember_cell(guard, 1u, MemFoe, 1, 2, 3, 1.0f, 0.0));
        CHECK(!guard.remember(1u, MemNone, 0u, 1.0f, 0.0));
        CHECK(guard.rows() == 0u);   // every refusal allocated nothing
        CHECK(guard.remember(1u, MemFoe, 1234u, 1.0f, 0.0));
        CHECK(ai_recall(guard, 1u, 0, 0, 0, 0.0).foe == 1234u);

        // forget() clears a row without shrinking the column.
        AiMemory forgetful;
        CHECK(ai_remember_cell(forgetful, 2u, MemDanger, 1, 1, 1, 1.0f, 0.0));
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
        float scoresCold[kIntentCount];
        score_intents(cold, needs, scoresCold);
        const std::uint8_t pickCold = select_intent_raw(scoresCold);
        fleeCold = scoresCold[IntentFlee];

        AiMemory mem;
        CHECK(ai_remember_cell(mem, 11u, MemDanger, 64, 64, 1, 1.0f, 0.0));
        // Recall AT the remembered cell, one instant later: proximity 1, freshness
        // 1, strength 1 -> rememberedThreat 1.0 -> threat pressure kMemThreatWeight.
        const MemoryRecall r = ai_recall(mem, 11u, 64, 64, 1, 0.0);
        CHECK(r.live == 1u);
        CHECK(std::fabs(r.threat - 1.0f) < 1e-6f);
        CHECK(!r.haveAway);   // the mark is on the body's OWN cell: no bearing

        Perception warm = calm_citizen(11u);
        apply_recall(r, warm.faction, warm);
        CHECK(std::fabs(warm.rememberedThreat - 1.0f) < 1e-6f);
        float scoresWarm[kIntentCount];
        score_intents(warm, needs, scoresWarm);
        const std::uint8_t pickWarm = select_intent_raw(scoresWarm);
        fleeRemembered = scoresWarm[IntentFlee];

        CHECK(cold.danger == 0.0f);
        CHECK(warm.danger == 0.0f);
        CHECK(pickCold == IntentWork);
        CHECK(pickWarm == IntentFlee);
        CHECK(pickCold != pickWarm);
        CHECK(std::fabs((fleeRemembered - fleeCold) - kMemThreatWeight * 42.0f) < 0.01f);
        // ...and work is suppressed by the same threat pressure it raised flee by.
        CHECK(scoresWarm[IntentWork] < scoresCold[IntentWork]);

        std::fprintf(stdout,
                     "[utilai] MEMORY CHANGES THE DECISION (live danger field == 0 "
                     "in BOTH arms): forgets -> '%s' (flee %.1f); remembers one "
                     "danger mark -> '%s' (flee %.1f), delta +%.1f\n",
                     kIntentName[pickCold], static_cast<double>(fleeCold),
                     kIntentName[pickWarm], static_cast<double>(fleeRemembered),
                     static_cast<double>(fleeRemembered - fleeCold));

        const MemoryRecall far = ai_recall(mem, 11u, 64 + kMemRecallCells, 64, 1, 0.0);
        CHECK(far.live == 1u);
        CHECK(far.threat == 0.0f);
        CHECK(!far.haveAway);

        static_assert(kMacroDim - 2 > kMemRecallCells,
                      "the seam test needs the long way round to be out of recall "
                      "range, or it proves nothing about toroidal distance");
        AiMemory seamMem;
        CHECK(ai_remember_cell(seamMem, 12u, MemDanger, 1, 40, 1, 1.0f, 0.0));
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
        constexpr int kBodies = 12;
        constexpr int kHot = 10;   // ticks of live danger
        constexpr int kCold = 10;  // ticks after it evaporates

        MacroGrid grid;
        std::uint32_t fleeing[3] = {0, 0, 0};
        std::uint32_t traces[3] = {0, 0, 0};

        for (int arm = 0; arm < 3; ++arm) {
            Field<float> danger(0.0f);
            Registry reg;
            NpcPool pool;
            pool.init();
            AiMemory store;
            std::vector<Entity> bodies;
            std::vector<NpcId> ids;
            for (int i = 0; i < kBodies; ++i) {
                NpcId id = 0;
                bodies.push_back(
                    make_body(reg, pool, 30 + i, 70, 1, Faction::Citizens, id));
                ids.push_back(id);
            }
            CHECK(ai_init(reg, kLayer) == static_cast<std::uint32_t>(kBodies));

            AiConfig cfg;
            cfg.enabled = true;
            cfg.hysteresis = false;
            cfg.memory = (arm == 2);
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;
            AiMemory* memPtr = (arm == 0) ? nullptr : &store;

            double now = 0.0;
            danger.fill(100.0f);   // unitish -> 1.0: maximum severity, worth filing
            for (int t = 0; t < kHot; ++t) {
                const AiTick tick = ai_step(reg, pool, &danger, grid, kLayer, now,
                                            kSimDt, cfg, memPtr);
                CHECK(tick.considered == static_cast<std::uint32_t>(kBodies));
                now += static_cast<double>(kSimDt);
            }
            for (Entity e : bodies)
                CHECK(reg.get<AiBrain>(e).currentIntent == IntentFlee);

            if (arm == 2) {
                CHECK(store.writes() == static_cast<std::uint32_t>(kBodies));
                CHECK(store.coalesced() ==
                      static_cast<std::uint32_t>(kBodies * (kHot - 1)));
                CHECK(store.evictions() == 0u);
            } else {
                CHECK(store.writes() == 0u);       // nullptr, or the flag is off
                CHECK(store.resident_bytes() == 0u);
            }

            // --- the field evaporates ---
            danger.fill(0.0f);
            for (int t = 0; t < kCold; ++t) {
                ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg, memPtr);
                now += static_cast<double>(kSimDt);
            }
            for (int i = 0; i < kBodies; ++i) {
                if (reg.get<AiBrain>(bodies[i]).currentIntent == IntentFlee)
                    ++fleeing[arm];
                traces[arm] += store.live_traces(ids[static_cast<std::size_t>(i)], now);
            }
        }

        std::fprintf(stdout,
                     "[utilai] danger field went to ZERO after %d hot ticks; %d "
                     "bodies still fleeing: no store = %u, store+memory OFF = %u, "
                     "store+memory ON = %u (live traces %u / %u / %u)\n",
                     kHot, kBodies, fleeing[0], fleeing[1], fleeing[2], traces[0],
                     traces[1], traces[2]);

        CHECK(fleeing[0] == 0u);
        CHECK(fleeing[1] == fleeing[0]);   // the flag really is the switch
        // With the trace, threat pressure is kMemThreatWeight -> flee 48.6 against
        // a next-best 33.3, a 12.8-point margin the jitter cannot close either.
        CHECK(fleeing[2] == static_cast<std::uint32_t>(kBodies));
        CHECK(traces[0] == 0u);
        CHECK(traces[1] == 0u);
        CHECK(traces[2] == static_cast<std::uint32_t>(kBodies));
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
                float a[kIntentCount];
                score_intents(cold, needs, a);
                const std::uint8_t pc = select_intent_raw(a);
                if (pc == IntentCombat) ++combatCold[s];
                if (pc == IntentFlee) ++fleeCold2[s];

                // The same body, having been hurt by somebody it can still name.
                mem.forget(id);
                CHECK(mem.remember(id, MemFoe, (id + 100000u) & kNpcIdMask, 1.0f, 0.0));
                const MemoryRecall r = ai_recall(mem, id, 0, 0, 0, 0.0);
                CHECK(r.foe == id + 100000u);
                CHECK(std::fabs(r.grudge - 1.0f) < 1e-6f);
                CHECK(r.threat == 0.0f);   // a grudge is not a place

                Perception warm = arena(id, sides[s]);
                apply_recall(r, warm.faction, warm);
                // The signed split, asserted directly on the coefficients so the
                // distribution below has a mechanism behind it and not a guess.
                const FactionTraits& tr = faction_traits(warm.faction);
                CHECK(std::fabs(warm.localScore[IntentCombat] -
                                kMemAffordanceCap * tr.risk) < 1e-4f);
                CHECK(std::fabs(warm.localScore[IntentFlee] -
                                kMemAffordanceCap * (1.0f - tr.risk)) < 1e-4f);
                float b[kIntentCount];
                score_intents(warm, needs, b);
                const std::uint8_t pw = select_intent_raw(b);
                if (pw == IntentCombat) ++combatWarm[s];
                if (pw == IntentFlee) ++fleeWarm[s];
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
        constexpr int kGroup = 8;
        constexpr int kTicks = 200;

        MacroGrid grid;
        Field<float> danger(0.0f);
        for (int x = 64; x < kMacroDim; ++x)
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    danger.at(x, y, z) = static_cast<float>((x - 63) * 4);

        ZoneNav zn;
        zone_fixture::arm_zones_plus_x(zn);

        Registry reg;
        NpcPool pool;
        pool.init();
        AiMemory mem;

        std::vector<Entity> groupA, groupB, groupC, all;
        for (int i = 0; i < kGroup; ++i) {
            NpcId a = 0, b = 0, c = 0;
            groupA.push_back(make_body(reg, pool, 20 + i, 30, 1, Faction::Citizens, a));
            groupB.push_back(make_body(reg, pool, 70 + i, 30, 1, Faction::Citizens, b));
            groupC.push_back(make_body(reg, pool, 20 + i, 44, 1, Faction::Citizens, c));
            // Group C remembers something 8 cells to the +x — inside the 12-cell
            // recall radius, so it both scares them and gives them a bearing.
            CHECK(ai_remember_cell(mem, c, MemDanger, 28 + i, 44, 1, 1.0f, 0.0));
        }
        for (Entity e : groupA) all.push_back(e);
        for (Entity e : groupB) all.push_back(e);
        for (Entity e : groupC) all.push_back(e);

        // The arena really is what the three groups need it to be.
        const vec3 gA = diffusion_gradient(danger, grid, 20, 30, 1);
        const vec3 gB = diffusion_gradient(danger, grid, 70, 30, 1);
        const vec3 gC = diffusion_gradient(danger, grid, 20, 44, 1);
        CHECK(gA.x * gA.x + gA.y * gA.y <= kMinFleeGrad2);   // no live direction
        CHECK(gB.x * gB.x + gB.y * gB.y > kMinFleeGrad2);    // a live direction
        CHECK(gC.x * gC.x + gC.y * gC.y <= kMinFleeGrad2);   // no live direction

        CHECK(wander_init(reg, kLayer) ==
              static_cast<std::uint32_t>(3 * kGroup));
        CHECK(ai_init(reg, kLayer) == static_cast<std::uint32_t>(3 * kGroup));

        AiConfig cfg;
        cfg.enabled = true;   // hysteresis ON: this is the shipping config

        arm_sentinels(reg, all);
        const AiTick t1 = ai_step(reg, pool, &danger, grid, kLayer, 0.0, kSimDt,
                                  cfg, &mem, nullptr, nullptr, nullptr, 1);
        CHECK(t1.considered == static_cast<std::uint32_t>(3 * kGroup));
        CHECK(t1.aiOwned + t1.wanderOwned == t1.considered);
        CHECK(t1.wanderOwned == static_cast<std::uint32_t>(kGroup));     // A
        CHECK(t1.aiOwned == static_cast<std::uint32_t>(2 * kGroup));     // B + C
        CHECK(t1.memoryFled == static_cast<std::uint32_t>(kGroup));      // C only
        for (Entity e : groupA) CHECK(!reg.all_of<Steer>(e));
        for (Entity e : groupB) CHECK(claim_rank(reg, e, 1) == SteerRank::Flee);
        for (Entity e : groupC) CHECK(claim_rank(reg, e, 1) == SteerRank::Flee);
        for (Entity e : groupC)
            CHECK(reg.get<Steer>(e).target.kind == TargetKind::Dir);
        // Пока ведение не позвано, не написано НИ ОДНО тело.
        std::uint32_t beforeGuide = 0;
        for (Entity e : all)
            if (!is_sentinel(reg.get<Velocity>(e))) ++beforeGuide;
        CHECK(beforeGuide == 0u);
        // Group C runs in -x, away from the cell it remembers, at flee pace —
        // и пишет это ЕДИНСТВЕННЫЙ писатель.
        const GuideTick g1 = guide_step(reg, zn, kLayer, 1, nullptr, nullptr);
        CHECK(g1.led == static_cast<std::uint32_t>(2 * kGroup));   // B + C
        CHECK(g1.held == 0u);
        CHECK(g1.byRank[rank_slot(SteerRank::Flee)] ==
              static_cast<std::uint32_t>(2 * kGroup));
        CHECK(g1.foreign == 0u);
        CHECK(g1.unresolved == 0u);
        for (Entity e : groupC) {
            const Velocity& v = reg.get<Velocity>(e);
            CHECK(v.v.x < 0.0f);
            CHECK(std::fabs(v.v.y) < 1e-4f);
            CHECK(v.v.z == 0.0f);   // z is gravity's, never the writer's
            CHECK(std::fabs(std::sqrt(v.v.x * v.v.x + v.v.y * v.v.y) - kFleeSpeed) <
                  1e-3f);
        }
        for (Entity e : groupA) CHECK(is_sentinel(reg.get<Velocity>(e)));
        std::fprintf(stdout,
                     "[utilai] one tick, 3 groups x %d: заявок нет у %u, бегство "
                     "заявило %u (из них %u по ЗАПОМНЕННОЙ клетке при плоском "
                     "живом поле), ведение написало %u, group C |v| = %.2f m/s "
                     "in -x\n",
                     kGroup, t1.wanderOwned, t1.aiOwned, t1.memoryFled, g1.led,
                     static_cast<double>(kFleeSpeed));

        {
            Registry reg2;
            NpcPool pool2;
            pool2.init();
            std::vector<Entity> cOnly;
            for (int i = 0; i < kGroup; ++i) {
                NpcId c = 0;
                cOnly.push_back(
                    make_body(reg2, pool2, 20 + i, 44, 1, Faction::Citizens, c));
            }
            CHECK(ai_init(reg2, kLayer) == static_cast<std::uint32_t>(kGroup));
            arm_sentinels(reg2, cOnly);
            const AiTick t0 =
                ai_step(reg2, pool2, &danger, grid, kLayer, 0.0, kSimDt, cfg,
                        nullptr, nullptr, nullptr, nullptr, 1);
            CHECK(t0.aiOwned == 0u);
            CHECK(t0.wanderOwned == static_cast<std::uint32_t>(kGroup));
            CHECK(t0.memoryFled == 0u);
            CHECK(t0.recalled == 0u);
            for (Entity e : cOnly) CHECK(!reg2.all_of<Steer>(e));
            const GuideTick g0 = guide_step(reg2, zn, kLayer, 1, nullptr, nullptr);
            CHECK(g0.led + g0.held == 0u);
            for (Entity e : cOnly) CHECK(is_sentinel(reg2.get<Velocity>(e)));
        }

        std::uint32_t selfWriters = 0, wroteNoClaim = 0, claimedNotLed = 0;
        std::uint32_t ledMismatch = 0, movedTotal = 0, ledTotal = 0, heldTotal = 0;
        std::uint32_t byRank[kSteerRankCount] = {};
        double now = 0.0;
        for (int t = 0; t < kTicks; ++t) {
            const std::uint64_t tk = static_cast<std::uint64_t>(t);
            arm_sentinels(reg, all);
            const AiTick tick =
                ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg, &mem,
                        nullptr, nullptr, nullptr, tk);
            CHECK(tick.aiOwned + tick.wanderOwned == tick.considered);
            ai_patrol_step(reg, zn, kLayer, nullptr, tk);
            wander_step(reg, grid, pool, zn, kLayer, tk);
            for (Entity e : all)
                if (!is_sentinel(reg.get<Velocity>(e))) ++selfWriters;
            const GuideTick g = guide_step(reg, zn, kLayer, tk, nullptr, nullptr);
            std::uint32_t moved = 0;
            for (Entity e : all) {
                const bool w = !is_sentinel(reg.get<Velocity>(e));
                const bool c = claimed(reg, e, tk);
                if (w) ++moved;
                if (w && !c) ++wroteNoClaim;
                if (!w && c) ++claimedNotLed;
            }
            if (moved != g.led + g.held) ++ledMismatch;
            movedTotal += moved;
            ledTotal += g.led;
            heldTotal += g.held;
            for (std::size_t r = 0; r < kSteerRankCount; ++r)
                byRank[r] += g.byRank[r];
            now += static_cast<double>(kSimDt);
        }
        std::fprintf(stdout,
                     "[utilai] память ВКЛ, %d тиков x %d тел: заявители написали "
                     "скорость %u раз (обязан ноль), ведение написало %u тел "
                     "(бегство %u, прогулка %u)\n",
                     kTicks, 3 * kGroup, selfWriters, movedTotal,
                     byRank[rank_slot(SteerRank::Flee)],
                     byRank[rank_slot(SteerRank::Walk)]);
        CHECK(selfWriters == 0);
        CHECK(wroteNoClaim == 0);
        CHECK(claimedNotLed == 0);
        CHECK(ledMismatch == 0);
        CHECK(movedTotal == ledTotal + heldTotal);
        CHECK(byRank[rank_slot(SteerRank::Flee)] > 0);
        CHECK(byRank[rank_slot(SteerRank::Walk)] > 0);

        const std::uint64_t kOffTick = static_cast<std::uint64_t>(kTicks) + 1;
        std::uint32_t fleeingBefore = 0;
        for (Entity e : all)
            if (claim_rank(reg, e, static_cast<std::uint64_t>(kTicks) - 1) ==
                SteerRank::Flee)
                ++fleeingBefore;
        CHECK(fleeingBefore == static_cast<std::uint32_t>(2 * kGroup));
        AiConfig off;
        CHECK(!off.enabled);
        std::uint32_t pickedUp = 0, ledAfter = 0;
        for (std::uint64_t t = 0; t < kWanderPeriod; ++t) {
            const std::uint64_t tk = kOffTick + t;
            arm_sentinels(reg, all);
            const AiTick dead = ai_step(reg, pool, &danger, grid, kLayer, now,
                                        kSimDt, off, &mem, nullptr, nullptr,
                                        nullptr, tk);
            CHECK(dead.considered == 0u);
            wander_step(reg, grid, pool, zn, kLayer, tk);
            guide_step(reg, zn, kLayer, tk, nullptr, nullptr);
            for (Entity e : all) {
                if (claim_rank(reg, e, tk) == SteerRank::Walk) ++pickedUp;
                if (!is_sentinel(reg.get<Velocity>(e))) ++ledAfter;
            }
            now += static_cast<double>(kSimDt);
        }
        CHECK(pickedUp == static_cast<std::uint32_t>(3 * kGroup));
        CHECK(ledAfter == static_cast<std::uint32_t>(3 * kGroup));
    }

    {
        const Needs needs = needs_roll(0xFADEu);
        AiMemory mem;
        CHECK(ai_remember_cell(mem, 21u, MemDanger, 33, 33, 1, 1.0f, 0.0));

        auto picks_flee = [&](double at) {
            const MemoryRecall r = ai_recall(mem, 21u, 33, 33, 1, at);
            Perception p = calm_citizen(21u);
            apply_recall(r, p.faction, p);
            float s[kIntentCount];
            score_intents(p, needs, s);
            return select_intent_raw(s) == IntentFlee;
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
                     revertAt, static_cast<double>(mem_ttl_sec(MemDanger)),
                     mem.live_traces(21u, 0.0), mem.live_traces(21u, 900.0));
    }

    {
        MacroGrid grid;
        std::uint32_t digest[2] = {0, 0};
        std::vector<std::uint32_t> intents[2];
        std::vector<float> vx[2];
        std::vector<std::uint32_t> traces[2];

        for (int run = 0; run < 2; ++run) {
            Field<float> danger(0.0f);
            for (int x = 0; x < kMacroDim; ++x)
                for (int y = 0; y < kMacroDim; ++y)
                    for (int z = 0; z < kMacroDim; ++z)
                        danger.at(x, y, z) = static_cast<float>(x);

            Registry reg;
            NpcPool pool;
            pool.init();
            AiMemory mem;
            std::vector<Entity> bodies;
            std::vector<NpcId> ids;
            for (int i = 0; i < 16; ++i) {
                NpcId id = 0;
                bodies.push_back(make_body(reg, pool, 60 + i, 50, 1,
                                           static_cast<Faction>(i % 5), id));
                ids.push_back(id);
            }
            ai_init(reg, kLayer);

            AiConfig cfg;
            cfg.enabled = true;
            ZoneNav zn;
            double now = 0.0;
            std::uint32_t recalls = 0, replans = 0;
            for (int t = 0; t < 600; ++t) {   // ~4.8 s: several full re-plan cycles
                // Damage one body on a fixed schedule so RECORDER 1 (the HP-drop
                // path) is exercised too, not just the danger sampler.
                if (t == 100 || t == 300) {
                    std::int16_t& hp = pool.hp(ids[3]);
                    hp = static_cast<std::int16_t>(hp - 25);
                }
                const std::uint64_t tk = static_cast<std::uint64_t>(t);
                const AiTick tick =
                    ai_step(reg, pool, &danger, grid, kLayer, now, kSimDt, cfg,
                            &mem, nullptr, nullptr, nullptr, tk);
                guide_step(reg, zn, kLayer, tk, nullptr, nullptr);
                recalls += tick.recalled;
                replans += tick.replanned;
                now += static_cast<double>(kSimDt);
            }
            std::uint32_t h = 2166136261u;
            std::uint32_t steered = 0;
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                const AiBrain& b = reg.get<AiBrain>(bodies[i]);
                intents[run].push_back(b.currentIntent);
                const float x = reg.get<Velocity>(bodies[i]).v.x;
                if (x != 0.0f) ++steered;
                vx[run].push_back(x);
                traces[run].push_back(mem.live_traces(ids[i], now));
                h = digest_memory(mem, ids[i], h);
                fold_u32(h, b.currentIntent);
                fold_u32(h, b.decisions);
            }
            digest[run] = h;
            CHECK(steered > 0u);   // сверка скоростей НЕПУСТА

            if (run == 0) {
                // The HP-drop recorder really fired, so the digest covers it.
                CHECK(reg.get<AiBrain>(bodies[3]).lastHp == 50);
                CHECK(mem.live_traces(ids[3], now) >= 1u);
                // Cost, as a measured figure rather than a claim: recalls happen on
                // a re-plan or while fleeing, never unconditionally per tick.
                std::fprintf(stdout,
                             "[utilai] cost over 600 ticks x 16 bodies: %u re-plans, "
                             "%u recalls (%.2f recalls per body per tick vs %d ticks "
                             "of unconditional scanning that were avoided)\n",
                             replans, recalls,
                             static_cast<double>(recalls) / (600.0 * 16.0), 600);
                CHECK(recalls >= replans);      // every re-plan recalls...
                CHECK(recalls <= 600u * 16u);   // ...and nothing recalls twice a tick
            }
        }
        CHECK(digest[0] == digest[1]);
        for (std::size_t i = 0; i < intents[0].size(); ++i) {
            CHECK(intents[0][i] == intents[1][i]);
            CHECK(vx[0][i] == vx[1][i]);
            CHECK(traces[0][i] == traces[1][i]);
        }
        std::fprintf(stdout,
                     "[utilai] determinism: FNV-1a over every memory row + intent + "
                     "decision count, two independent runs = 0x%08x / 0x%08x\n",
                     digest[0], digest[1]);
    }

    {
        MacroGrid grid;
        Field<float> danger(0.0f);   // flat zero: only memory can cause a flee
        Registry reg;
        NpcPool pool;
        pool.init();
        AiMemory mem;
        NpcId id = 0;
        Entity e = make_body(reg, pool, 55, 55, 1, Faction::Citizens, id);
        CHECK(ai_remember_cell(mem, id, MemDanger, 55, 55, 1, 1.0f, 0.0));
        CHECK(ai_init(reg, kLayer) == 1u);

        AiConfig cfg;
        cfg.enabled = true;
        ai_step(reg, pool, &danger, grid, kLayer, 0.0, kSimDt, cfg, &mem);
        CHECK(reg.get<AiBrain>(e).currentIntent == IntentFlee);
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
        CHECK(reg.get<AiBrain>(e).currentIntent == kIntentNone);
        CHECK(digest_memory(mem, id) == before);    // ...but the memory is intact

        // And it still decides the same way on the other side of the ride.
        const AiTick after = ai_step(reg, pool, &danger, grid, kLayer,
                                     static_cast<double>(kSimDt), kSimDt, cfg, &mem);
        CHECK(after.recalled == 1u);
        CHECK(reg.get<AiBrain>(e).currentIntent == IntentFlee);
        std::fprintf(stdout,
                     "[utilai] body destroyed and rebuilt (the elevator path): brain "
                     "decisions %u -> 0, memory digest 0x%08x -> 0x%08x, intent "
                     "still '%s'\n",
                     decisionsBefore, before, digest_memory(mem, id),
                     kIntentName[reg.get<AiBrain>(e).currentIntent]);
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        NpcId id = 0;
        Entity e = make_body(reg, pool, 32, 32, 1, Faction::Citizens, id);
        CHECK(ai_init(reg, kLayer) == 1u);
        AiBrain& brain = reg.get<AiBrain>(e);
        brain.currentIntent = IntentPatrol;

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

        reg.emplace<CameraTag>(e, CameraTag{});
        brain.currentIntent = IntentPatrol;
        vel.v = vec3{0.0f, 7.0f, 0.0f};
        const PatrolTick t8 = ai_patrol_step(reg, zn, kLayer, nullptr, 9);
        CHECK(vel.v.y == 7.0f);      // ввод человека не тронут
        CHECK(t8.considered == 0u);  // тело человека в знаменатель не входит
        CHECK(claim_rank(reg, e, 9) == SteerRank::None); // и заявки на него нет
        reg.remove<CameraTag>(e);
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
        Field<float> danger(0.0f);
        const FactionRelations base = kBaseFactionMatrix;

        // 16a: Armed Liquidator sees a hostile Wild within kFeudRadius -> IntentCombat.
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
            ai_step(reg, pool, &danger, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(liq).currentIntent == IntentCombat);
        }

        // 16b: Unarmed Citizen with hostile Wild nearby stays unarmed and flees (not IntentCombat).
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
            ai_step(reg, pool, &danger, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(cit).currentIntent == IntentFlee);
            CHECK(reg.get<AiBrain>(cit).currentIntent != IntentCombat);
        }

        // 16c: Strict Equipped decision: gun in bag but empty Equipped -> armed == false -> not IntentCombat.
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
            ai_step(reg, pool, &danger, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(liq).currentIntent != IntentCombat);

            // Equipping the melee weapon in handL flips p.armed -> IntentCombat.
            Equipped& eq = reg.get<Equipped>(liq);
            pool.inventory(liqId).slots[1] = ItemSlot{anyMelee, 1};
            CHECK(equip_item(pool.inventory(liqId), eq, 1));
            ai_step(reg, pool, &danger, grid, kLayer, 1.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 2);
            CHECK(reg.get<AiBrain>(liq).currentIntent == IntentCombat);
        }

        // 16d: End-to-end IntentCombat <-> faction_feud_step: non-combat AiBrain suppresses feud;
        // IntentCombat allows feud to land hits.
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

            // Find an active fight-licence window for `liq`.
            const std::uint32_t key = static_cast<std::uint32_t>(entt::to_integral(liq));
            std::uint64_t open = 0;
            bool prev = npc_seeks_fight(key, 0);
            for (std::uint64_t t = 1; t < kFeudEpochTicks * 4096u; ++t) {
                const bool cur = npc_seeks_fight(key, t);
                if (cur && !prev) { open = t; break; }
                prev = cur;
            }
            CHECK(open != 0u);

            // With AiBrain committed to IntentWork, liq refuses to brawl (and wld is also
            // suppressed when set to IntentWork).
            reg.get<AiBrain>(liq).currentIntent = IntentWork;
            reg.get<AiBrain>(wld).currentIntent = IntentWork;
            std::uint32_t suppressedHits = 0;
            for (std::uint64_t t = open; t < open + 200u; ++t)
                suppressedHits += faction_feud_step(reg, pool, base, kLayer, t);
            CHECK(suppressedHits == 0u);
            CHECK(pool.hp(wldId) == 100);

            // Now run ai_step: liq perceives wld (Senses) and picks IntentCombat.
            reg.emplace<Senses>(liq, Senses{wld, 1.0f, 1u, 0u, 1u});
            AiConfig cfg;
            cfg.enabled = true;
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;
            ai_step(reg, pool, &danger, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, open);
            CHECK(reg.get<AiBrain>(liq).currentIntent == IntentCombat);
            std::uint32_t combatHits = 0;
            for (std::uint64_t t = open; t < open + 400u; ++t)
                combatHits += faction_feud_step(reg, pool, base, kLayer, t);
            CHECK(combatHits > 0u);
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
        Field<float> danger(0.0f);
        // 17a: Unarmed Liquidator vs unarmed Wild at 4 m -> IntentPatrol (equal odds).
        // Arming Wild flips hostilePower > allyPower * 1.25f -> strongerHostile -> IntentFlee.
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

            ai_step(reg, pool, &danger, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(liq).currentIntent == IntentPatrol);

            // Armed foe against unarmed self -> strongerHostile -> IntentFlee.
            pool.inventory(wldId).slots[0] = ItemSlot{anyGun, 1};
            pool.inventory(wldId).slots[1] = ItemSlot{ranged_for_item(anyGun)->ammo, 5};
            ai_step(reg, pool, &danger, grid, kLayer, 1.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 2);
            CHECK(reg.get<AiBrain>(liq).currentIntent == IntentFlee);

            // Wounded melee self vs healthy gun foe -> strongerHostile -> IntentFlee.
            pool.hp(liqId) = 60;
            pool.inventory(liqId).slots[0] = ItemSlot{anyMelee, 1};
            reg.get<Senses>(liq) = Senses{wld, 4.0f, 1u, 0u, 2u};
            ai_step(reg, pool, &danger, grid, kLayer, 2.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 3);
            CHECK(reg.get<AiBrain>(liq).currentIntent == IntentFlee);

            // Dead Senses::foe is ignored safely without treating corpse as stronger hostile.
            reg.emplace<Dead>(wld, Dead{liq, 0});
            pool.hp(liqId) = 100;
            reg.get<Senses>(liq).visible = 0u;
            reg.get<Senses>(liq).foeDist = -1.0f;
            ai_step(reg, pool, &danger, grid, kLayer, 3.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 4);
            CHECK(reg.get<AiBrain>(liq).currentIntent == IntentPatrol);
        }

        // 17c: Senses::heardSev -> Perception::gunfire (a loud noise alone).
        {
            danger.fill(0.0f);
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

            // Loud gunshot heard alone (no visible foe, flat danger=0) triggers
            // IntentFlee via Perception::gunfire -> threat_max_pressure(0.75 * 1.0).
            reg.emplace<Senses>(cit, Senses{entt::null, -1.0f, 0u, kNoiseSeverityMax, 1u});
            AiConfig cfg;
            cfg.enabled = true;
            cfg.hysteresis = false;
            cfg.memory = false;
            cfg.rethinkBaseSec = 0.0f;
            cfg.rethinkSpreadSec = 0.0f;
            ai_step(reg, pool, &danger, grid, kLayer, 0.0, kSimDt, cfg, nullptr,
                    nullptr, nullptr, nullptr, 1);
            CHECK(reg.get<AiBrain>(cit).currentIntent == IntentFlee);

        }
    }
}
