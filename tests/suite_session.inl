#include "game/programs/dice.h"
#include "game/session.h"

namespace session_detail {

struct ActorPair {
    NpcId id = kInvalidNpc;
    Entity body = entt::null;
};

inline void give_rubles(NpcPool& pool, NpcId id, std::uint16_t amount) {
    const ItemId rub = money_unit();
    if (rub != kInvalidItem && amount > 0) (void)inventory_give(pool.inventory(id), rub, amount);
}

inline ActorPair make_actor(Registry& reg, NpcPool& pool, std::uint16_t cash, bool withCamera) {
    const NpcId id = pool.spawn();
    give_rubles(pool, id, cash);
    const Entity body = withCamera ? embody_as_player(reg, pool, id, 0) : embody(reg, pool, id, 0);
    return ActorPair{id, body};
}

}

static void session_npc_vs_npc_conserves_money() {
    using namespace session_detail;
    Registry reg;
    NpcPool pool;
    pool.init();

    const ActorPair a = make_actor(reg, pool, 200, false);
    const ActorPair b = make_actor(reg, pool, 200, false);
    CHECK(a.body != entt::null && b.body != entt::null);
    CHECK(!reg.all_of<Controller>(a.body) && !reg.all_of<Controller>(b.body));

    const std::int64_t totalBefore =
        inventory_money(pool.inventory(a.id)) + inventory_money(pool.inventory(b.id));
    CHECK(totalBefore == 400);

    int bad = 0;
    int wins0 = 0;
    int wins1 = 0;
    int draws = 0;
    for (std::uint32_t seed = 101; seed < 133; ++seed) {
        pool.inventory(a.id).clear();
        pool.inventory(b.id).clear();
        give_rubles(pool, a.id, 200);
        give_rubles(pool, b.id, 200);

        const SessionSeat seats[2] = {
            SessionSeat{a.body, SeatControl::Ai},
            SessionSeat{b.body, SeatControl::Ai},
        };
        const SessionStart st =
            session_open(reg, pool, 0, seats, 2, seed, 1000, kSessionDefaultTimeoutTicks, 0);
        CHECK_LOOP(bad, reg.valid(st.session));
        CHECK_LOOP(bad, st.said == static_cast<std::uint8_t>(DiceStartSaid::Ready));
        CHECK_LOOP(bad, session_live(reg, st.session));

        std::int32_t stake = 0;
        CHECK_LOOP(bad, session_slot(reg, st.session, 0, "stake", 5, stake));
        CHECK_LOOP(bad, stake == 20);

        std::uint64_t tick = 1000;
        for (int guard = 0; guard < 32 && session_live(reg, st.session); ++guard) {
            tick += 5;
            const SessionActResult r = session_ai_turn(reg, pool, st.session, tick);
            CHECK_LOOP(bad, r.status != SessionActStatus::Rejected &&
                                r.status != SessionActStatus::Aborted);
        }
        CHECK_LOOP(bad, !session_live(reg, st.session));
        CHECK_LOOP(bad, session_end_reason(reg, st.session) == SessionEndReason::Normal);

        const std::int64_t cashA = inventory_money(pool.inventory(a.id));
        const std::int64_t cashB = inventory_money(pool.inventory(b.id));
        CHECK_LOOP(bad, cashA + cashB == totalBefore);

        const std::uint8_t win = session_winner(reg, st.session);
        const std::int32_t paid = session_paid(reg, st.session);
        if (win == 0) {
            ++wins0;
            CHECK_LOOP(bad, paid == stake && cashA == 200 + stake && cashB == 200 - stake);
        } else if (win == 1) {
            ++wins1;
            CHECK_LOOP(bad, paid == stake && cashA == 200 - stake && cashB == 200 + stake);
        } else {
            ++draws;
            CHECK_LOOP(bad, win == kNoSeat && paid == 0 && cashA == 200 && cashB == 200);
        }

        const SessionActResult postAct = session_act(
            reg, pool, st.session, 0, static_cast<std::uint8_t>(DiceMove::Leave), tick + 1);
        CHECK_LOOP(bad, postAct.status == SessionActStatus::Rejected);
        CHECK_LOOP(bad, inventory_money(pool.inventory(a.id)) == cashA &&
                            inventory_money(pool.inventory(b.id)) == cashB);
        session_end(reg, st.session);
    }
    CHECK(bad == 0);
    CHECK(wins0 > 0 && wins1 > 0);
    CHECK(wins0 + wins1 + draws == 32);

    pool.inventory(a.id).clear();
    pool.inventory(b.id).clear();
    give_rubles(pool, a.id, 200);
    give_rubles(pool, b.id, 200);
    const SessionSeat seatsDet[2] = {
        SessionSeat{a.body, SeatControl::Ai},
        SessionSeat{b.body, SeatControl::Ai},
    };
    const SessionStart d1 = session_open(reg, pool, 0, seatsDet, 2, 7777u, 10, 0, 0);
    for (int g = 0; g < 32 && session_live(reg, d1.session); ++g)
        (void)session_ai_turn(reg, pool, d1.session, 11);
    std::int32_t s1A = 0;
    std::int32_t s1B = 0;
    (void)session_slot(reg, d1.session, 0, "my", 2, s1A);
    (void)session_slot(reg, d1.session, 1, "my", 2, s1B);
    const std::uint8_t w1 = session_winner(reg, d1.session);
    const std::int32_t p1 = session_paid(reg, d1.session);
    session_end(reg, d1.session);

    pool.inventory(a.id).clear();
    pool.inventory(b.id).clear();
    give_rubles(pool, a.id, 200);
    give_rubles(pool, b.id, 200);
    const SessionStart d2 = session_open(reg, pool, 0, seatsDet, 2, 7777u, 10, 0, 0);
    for (int g = 0; g < 32 && session_live(reg, d2.session); ++g)
        (void)session_ai_turn(reg, pool, d2.session, 11);
    std::int32_t s2A = 0;
    std::int32_t s2B = 0;
    (void)session_slot(reg, d2.session, 0, "my", 2, s2A);
    (void)session_slot(reg, d2.session, 1, "my", 2, s2B);
    CHECK(s1A == s2A && s1B == s2B);
    CHECK(w1 == session_winner(reg, d2.session) && p1 == session_paid(reg, d2.session));
    session_end(reg, d2.session);
}

static void session_seat_symmetry_and_player_seat1() {
    using namespace session_detail;
    Registry reg;
    NpcPool pool;
    pool.init();

    const ActorPair npc0 = make_actor(reg, pool, 250, false);
    const ActorPair plr1 = make_actor(reg, pool, 150, true);
    CHECK(reg.all_of<Controller>(plr1.body) && !reg.all_of<Controller>(npc0.body));

    std::uint32_t handoffSeed = 0;
    for (std::uint32_t s = 1; s < 200; ++s) {
        pool.inventory(npc0.id).clear();
        pool.inventory(plr1.id).clear();
        give_rubles(pool, npc0.id, 250);
        give_rubles(pool, plr1.id, 150);
        const SessionSeat seats[2] = {
            SessionSeat{npc0.body, SeatControl::Ai},
            SessionSeat{plr1.body, SeatControl::External},
        };
        const SessionStart st = session_open(reg, pool, 0, seats, 2, s, 50, 0, 0);
        for (int g = 0; g < 16 && session_live(reg, st.session) &&
                        session_active_seat(reg, st.session) == 0;
             ++g) {
            (void)session_ai_turn(reg, pool, st.session, 51 + static_cast<std::uint64_t>(g));
        }
        const bool ok = session_live(reg, st.session) && session_active_seat(reg, st.session) == 1;
        session_end(reg, st.session);
        if (ok) {
            handoffSeed = s;
            break;
        }
    }
    CHECK(handoffSeed != 0);

    pool.inventory(npc0.id).clear();
    pool.inventory(plr1.id).clear();
    give_rubles(pool, npc0.id, 250);
    give_rubles(pool, plr1.id, 150);
    const std::int64_t totalBefore = 400;

    const SessionSeat seats[2] = {
        SessionSeat{npc0.body, SeatControl::Ai},
        SessionSeat{plr1.body, SeatControl::External},
    };
    const SessionStart st = session_open(reg, pool, 0, seats, 2, handoffSeed, 100, 0, 0);
    CHECK(session_seat_of(reg, st.session, npc0.body) == 0);
    CHECK(session_seat_of(reg, st.session, plr1.body) == 1);
    CHECK(session_active_seat(reg, st.session) == 0);

    const SessionActResult wrongTurn = session_act(
        reg, pool, st.session, 1, static_cast<std::uint8_t>(DiceMove::Roll), 101);
    CHECK(wrongTurn.status == SessionActStatus::Rejected);

    std::uint64_t tick = 102;
    for (int g = 0; g < 16 && session_live(reg, st.session) &&
                    session_active_seat(reg, st.session) == 0;
         ++g) {
        (void)session_ai_turn(reg, pool, st.session, tick++);
    }
    CHECK(session_live(reg, st.session) && session_active_seat(reg, st.session) == 1);

    const SessionActResult aiSkip = session_ai_turn(reg, pool, st.session, tick++);
    CHECK(aiSkip.status == SessionActStatus::Rejected);

    std::int32_t myBefore = -1;
    std::int32_t theirScore = -1;
    (void)session_slot(reg, st.session, 1, "my", 2, myBefore);
    (void)session_slot(reg, st.session, 1, "their", 5, theirScore);
    CHECK(myBefore == 0 && theirScore > 0);

    const SessionActResult r1 = session_act(
        reg, pool, st.session, 1, static_cast<std::uint8_t>(DiceMove::Roll), tick++);
    CHECK(r1.status == SessionActStatus::TurnContinues && session_live(reg, st.session));
    const SessionActResult h1 = session_act(
        reg, pool, st.session, 1, static_cast<std::uint8_t>(DiceMove::Hold), tick++);
    CHECK(h1.status == SessionActStatus::Finished);
    CHECK(!session_live(reg, st.session));
    CHECK(inventory_money(pool.inventory(npc0.id)) + inventory_money(pool.inventory(plr1.id)) ==
          totalBefore);
    session_end(reg, st.session);

    const ActorPair swapA = make_actor(reg, pool, 300, false);
    const ActorPair swapB = make_actor(reg, pool, 180, false);
    const SessionSeat orderAB[2] = {
        SessionSeat{swapA.body, SeatControl::Ai},
        SessionSeat{swapB.body, SeatControl::Ai},
    };
    const SessionStart m1 = session_open(reg, pool, 0, orderAB, 2, 424242u, 10, 0, 0);
    std::int32_t stake1 = 0;
    (void)session_slot(reg, m1.session, 0, "stake", 5, stake1);
    for (int g = 0; g < 32 && session_live(reg, m1.session); ++g)
        (void)session_ai_turn(reg, pool, m1.session, 11);
    std::int32_t scoreA1 = 0;
    std::int32_t scoreB1 = 0;
    (void)session_slot(reg, m1.session, 0, "my", 2, scoreA1);
    (void)session_slot(reg, m1.session, 1, "my", 2, scoreB1);
    const std::int64_t cashA1 = inventory_money(pool.inventory(swapA.id));
    const std::int64_t cashB1 = inventory_money(pool.inventory(swapB.id));
    const std::int32_t paid1 = session_paid(reg, m1.session);
    session_end(reg, m1.session);

    pool.inventory(swapA.id).clear();
    pool.inventory(swapB.id).clear();
    give_rubles(pool, swapA.id, 300);
    give_rubles(pool, swapB.id, 180);
    const SessionSeat orderBA[2] = {
        SessionSeat{swapB.body, SeatControl::Ai},
        SessionSeat{swapA.body, SeatControl::Ai},
    };
    const SessionStart m2 = session_open(reg, pool, 0, orderBA, 2, 424242u, 10, 0, 1);
    std::int32_t stake2 = 0;
    (void)session_slot(reg, m2.session, 0, "stake", 5, stake2);
    for (int g = 0; g < 32 && session_live(reg, m2.session); ++g)
        (void)session_ai_turn(reg, pool, m2.session, 11);
    std::int32_t scoreB2 = 0;
    std::int32_t scoreA2 = 0;
    (void)session_slot(reg, m2.session, 0, "my", 2, scoreB2);
    (void)session_slot(reg, m2.session, 1, "my", 2, scoreA2);
    CHECK(stake1 == stake2 && stake1 == 18);
    CHECK(scoreA1 == scoreA2 && scoreB1 == scoreB2);
    CHECK(cashA1 == inventory_money(pool.inventory(swapA.id)) &&
          cashB1 == inventory_money(pool.inventory(swapB.id)));
    CHECK(paid1 == session_paid(reg, m2.session));
    session_end(reg, m2.session);
}

static void session_leave_midgame_symmetric_and_no_dupe() {
    using namespace session_detail;
    Registry reg;
    NpcPool pool;
    pool.init();

    const ActorPair a = make_actor(reg, pool, 120, false);
    const ActorPair b = make_actor(reg, pool, 120, false);
    const SessionSeat seats[2] = {
        SessionSeat{a.body, SeatControl::External},
        SessionSeat{b.body, SeatControl::External},
    };

    const SessionStart s1 = session_open(reg, pool, 0, seats, 2, 55u, 10, 0, 0);
    const SessionActResult lv1 = session_act(
        reg, pool, s1.session, 1, static_cast<std::uint8_t>(DiceMove::Leave), 12);
    CHECK(lv1.status == SessionActStatus::Finished);
    CHECK(lv1.winner == 0 && lv1.paid == 12);
    CHECK(!session_live(reg, s1.session));
    CHECK(session_end_reason(reg, s1.session) == SessionEndReason::Leave);
    CHECK(inventory_money(pool.inventory(a.id)) == 132 &&
          inventory_money(pool.inventory(b.id)) == 108);

    const std::uint8_t dupLeave = session_leave(reg, pool, s1.session, 1);
    CHECK(dupLeave == kProgramNoSaid);
    CHECK(inventory_money(pool.inventory(a.id)) == 132 &&
          inventory_money(pool.inventory(b.id)) == 108);
    session_end(reg, s1.session);

    pool.inventory(a.id).clear();
    pool.inventory(b.id).clear();
    give_rubles(pool, a.id, 120);
    give_rubles(pool, b.id, 120);
    const SessionStart s2 = session_open(reg, pool, 0, seats, 2, 56u, 10, 0, 1);
    const std::uint8_t lv0 = session_leave(reg, pool, s2.session, 0);
    CHECK(lv0 == static_cast<std::uint8_t>(DiceLeaveSaid::Lost));
    CHECK(!session_live(reg, s2.session) && session_winner(reg, s2.session) == 1);
    CHECK(inventory_money(pool.inventory(a.id)) == 108 &&
          inventory_money(pool.inventory(b.id)) == 132);
    session_end(reg, s2.session);
}

static void session_death_and_destroy_midgame_no_hang_no_leak() {
    using namespace session_detail;
    Registry reg;
    NpcPool pool;
    pool.init();

    const ActorPair a = make_actor(reg, pool, 150, false);
    const ActorPair b = make_actor(reg, pool, 150, false);
    const SessionSeat seatsA[2] = {
        SessionSeat{a.body, SeatControl::External},
        SessionSeat{b.body, SeatControl::External},
    };
    const SessionStart stA = session_open(reg, pool, 0, seatsA, 2, 901u, 10, 0, 0);
    (void)session_act(reg, pool, stA.session, 0, static_cast<std::uint8_t>(DiceMove::Roll), 11);
    pool.kill(a.id);

    const SessionActResult polled = session_poll(reg, pool, stA.session, 12);
    CHECK(polled.status == SessionActStatus::Aborted);
    CHECK(!session_live(reg, stA.session));
    CHECK(session_end_reason(reg, stA.session) == SessionEndReason::SeatDead);
    CHECK(session_winner(reg, stA.session) == kNoSeat && session_paid(reg, stA.session) == 0);
    CHECK(inventory_money(pool.inventory(a.id)) + inventory_money(pool.inventory(b.id)) == 300);
    session_end(reg, stA.session);

    const ActorPair c = make_actor(reg, pool, 150, false);
    const ActorPair d = make_actor(reg, pool, 150, false);
    const SessionSeat seatsB[2] = {
        SessionSeat{c.body, SeatControl::External},
        SessionSeat{d.body, SeatControl::External},
    };
    const SessionStart stB = session_open(reg, pool, 0, seatsB, 2, 902u, 10, 0, 0);
    reg.destroy(d.body);

    const std::uint8_t lv = session_leave(reg, pool, stB.session, 0);
    CHECK(lv == kProgramNoSaid);
    CHECK(!session_live(reg, stB.session));
    CHECK(session_end_reason(reg, stB.session) == SessionEndReason::SeatDead);
    CHECK(session_paid(reg, stB.session) == 0);
    CHECK(inventory_money(pool.inventory(c.id)) + inventory_money(pool.inventory(d.id)) == 300);
    session_end(reg, stB.session);
}

static void session_timeout_forfeits_active_seat() {
    using namespace session_detail;
    Registry reg;
    NpcPool pool;
    pool.init();

    const ActorPair a = make_actor(reg, pool, 100, false);
    const ActorPair b = make_actor(reg, pool, 100, false);
    const SessionSeat seats[2] = {
        SessionSeat{a.body, SeatControl::External},
        SessionSeat{b.body, SeatControl::External},
    };
    const SessionStart st = session_open(reg, pool, 0, seats, 2, 333u, 1000, 250, 1);
    CHECK(session_active_seat(reg, st.session) == 1);

    const SessionActResult before = session_poll(reg, pool, st.session, 1249);
    CHECK(before.status == SessionActStatus::TurnContinues && session_live(reg, st.session));

    const SessionActResult after = session_poll(reg, pool, st.session, 1250);
    CHECK(after.status == SessionActStatus::Aborted);
    CHECK(!session_live(reg, st.session));
    CHECK(session_end_reason(reg, st.session) == SessionEndReason::Timeout);
    CHECK(after.winner == 0 && after.paid == 10);
    CHECK(inventory_money(pool.inventory(a.id)) == 110 &&
          inventory_money(pool.inventory(b.id)) == 90);

    const SessionActResult again = session_poll(reg, pool, st.session, 2000);
    CHECK(again.status == SessionActStatus::Rejected &&
          inventory_money(pool.inventory(a.id)) == 110);
    session_end(reg, st.session);
}

static void session_legacy_compat_and_second_program() {
    using namespace session_detail;
    Registry reg;
    NpcPool pool;
    pool.init();

    const ActorPair a = make_actor(reg, pool, 160, false);
    const ActorPair b = make_actor(reg, pool, 160, false);

    const SessionSeat dupSeats[2] = {
        SessionSeat{a.body, SeatControl::Ai},
        SessionSeat{a.body, SeatControl::Ai},
    };
    const SessionStart dup = session_open(reg, pool, 0, dupSeats, 2, 11u, 0, 0, 0);
    CHECK(dup.session == entt::null);

    const Entity legacyBodies[2] = {a.body, b.body};
    const SessionStart leg = session_start(reg, pool, 0, legacyBodies, 2, 404u);
    CHECK(reg.valid(leg.session) && session_live(reg, leg.session));
    const std::uint8_t rSaid =
        session_move(reg, pool, leg.session, 0, static_cast<std::uint8_t>(DiceMove::Roll));
    CHECK(rSaid == static_cast<std::uint8_t>(DiceRollSaid::Rolled) &&
          session_live(reg, leg.session));
    const std::uint8_t hSaid =
        session_move(reg, pool, leg.session, 0, static_cast<std::uint8_t>(DiceMove::Hold));
    CHECK(hSaid < static_cast<std::uint8_t>(DiceHoldSaid::Count));
    CHECK(!session_live(reg, leg.session));
    CHECK(inventory_money(pool.inventory(a.id)) + inventory_money(pool.inventory(b.id)) == 320);
    session_end(reg, leg.session);

    CHECK(kProgramCount >= 2);
    pool.inventory(a.id).clear();
    pool.inventory(b.id).clear();
    give_rubles(pool, a.id, 160);
    give_rubles(pool, b.id, 160);
    const SessionSeat seats31[2] = {
        SessionSeat{a.body, SeatControl::Ai},
        SessionSeat{b.body, SeatControl::Ai},
    };
    const SessionStart st31 = session_open(reg, pool, 1, seats31, 2, 808u, 0, 0, 0);
    std::int32_t stake31 = 0;
    CHECK(reg.valid(st31.session) && session_slot(reg, st31.session, 0, "stake", 5, stake31));
    CHECK(stake31 == 20);
    for (int g = 0; g < 40 && session_live(reg, st31.session); ++g)
        (void)session_ai_turn(reg, pool, st31.session, static_cast<std::uint64_t>(g));
    CHECK(!session_live(reg, st31.session) &&
          inventory_money(pool.inventory(a.id)) + inventory_money(pool.inventory(b.id)) == 320);
    session_end(reg, st31.session);
}

static void test_session_all() {
    session_npc_vs_npc_conserves_money();
    session_seat_symmetry_and_player_seat1();
    session_leave_midgame_symmetric_and_no_dupe();
    session_death_and_destroy_midgame_no_hang_no_leak();
    session_timeout_forfeits_active_seat();
    session_legacy_compat_and_second_program();
}
