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

static void session_legacy_compat_and_second_program() {
    using namespace session_detail;
    Registry reg;
    NpcPool pool;
    pool.init();

    const ActorPair a = make_actor(reg, pool, 160, false);
    const ActorPair b = make_actor(reg, pool, 160, false);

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
}

static void test_session_all() {
    session_legacy_compat_and_second_program();
}
