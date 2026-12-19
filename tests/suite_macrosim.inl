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

    { // ---- 7. set_floors_from() reads the live registry ----
        FloorRegistry reg;
        reg.assign(-50, static_cast<ModuleId>(0));
        reg.assign(-14, static_cast<ModuleId>(1));
        reg.assign(0, static_cast<ModuleId>(2));
        MacroSim sim;
        sim.init();
        CHECK(sim.floor_count() == 0u);     // init() clears the destination set
        sim.set_floors_from(reg);
        CHECK(sim.floor_count() == 3u);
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
        FactionRelations rel = kBaseFactionMatrix;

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
        rel = kBaseFactionMatrix;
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
