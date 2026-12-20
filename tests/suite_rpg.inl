#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "game/combat.h"
#include "game/embody.h"
#include "game/embody_player.h"
#include "game/event_bus.h"
#include "game/floor_kind.h"
#include "game/npc_pool.h"
#include "game/population.h"
#include "game/rpg.h"
#include "game/xp.h"
#include "world/level_stack.h"

static void test_rpg_one_door_of_embodiment() {
    LevelStack deathStack;
    deathStack.push_layer();
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    Registry reg;
    const NpcId cand =
        seed_floor(pool, kFloorClaims[0], 91u);
    CHECK(cand != kInvalidNpc);
    if (cand == kInvalidNpc) return;

    std::vector<std::pair<NpcId, Entity>> bodies;
    std::uint32_t same = 0;
    for (NpcId id = 0; id < pool.count(); ++id) {
        if (!pool.alive(id)) continue;
        const Entity e = embody(reg, pool, id, 0);
        if (e == entt::null) continue;
        bodies.emplace_back(id, e);
        if (const RpgStats* rs = reg.try_get<const RpgStats>(e))
            if (std::memcmp(rs, &pool.rpg(id), sizeof(RpgStats)) == 0) ++same;
    }
    CHECK(bodies.size() >= 2u && same == bodies.size());
    if (bodies.size() < 2u) return;

    // Жертва набрала уровни, пока стояла: живой лист выше строки на 7.
    const auto [killerId, killer] = bodies[0];
    const auto [victimId, victim] = bodies[1];
    const std::uint8_t rowLevel = pool.rpg(victimId).level;
    const std::uint8_t liveLevel = static_cast<std::uint8_t>(rowLevel + 7);
    if (RpgStats* vs = reg.try_get<RpgStats>(victim)) vs->level = liveLevel;

    if (RpgStats* ks0 = reg.try_get<RpgStats>(killer)) {
        ks0->xp = xp_for_level(static_cast<std::uint8_t>(ks0->level + 1)) - 1u;
        pool.rpg(killerId) = *ks0;
    }
    const RpgStats before = pool.rpg(killerId);
    RpgStats expect = before;
    std::int16_t hp = pool.hp(killerId);
    (void)award_xp(expect, xp_for_npc_kill(liveLevel), &hp);
    reg.emplace<Dead>(victim, Dead{killer, 0});
    CHECK(finalize_deaths(reg, deathStack, pool, bus, 1) == 1u);
    // Опыт кладёт дверь деяний (verbs-xp О2), а не сама смерть.
    (void)deed_xp_step(reg, pool, bus);
    bus.clear();
    const RpgStats* ks = reg.try_get<const RpgStats>(killer);
    const bool credited =
        ks != nullptr && std::memcmp(ks, &expect, sizeof(RpgStats)) == 0;
    CHECK(credited);
    CHECK(expect.xp != before.xp ||
          expect.level != before.level);  // убийство что-то дало
    // Снять до свёртки: она уничтожит тело, указатель в хранилище умрёт.
    const unsigned killerXp = ks != nullptr ? static_cast<unsigned>(ks->xp) : 0u;
    const unsigned killerLv = ks != nullptr ? static_cast<unsigned>(ks->level) : 0u;

    // Свёртка → строка → новое тело того же жителя.
    fold_back(reg, pool, reg.get<NpcRef>(killer), killer);
    const bool folded =
        std::memcmp(&pool.rpg(killerId), &expect, sizeof(RpgStats)) == 0;
    CHECK(folded);
    const Entity again = embody(reg, pool, killerId, 0);
    const RpgStats* as = reg.try_get<const RpgStats>(again);
    const bool resumed =
        as != nullptr && std::memcmp(as, &expect, sizeof(RpgStats)) == 0;
    CHECK(resumed);
    std::fprintf(stderr,
                 "[rpg] дверь воплощения: тел %zu, лист = строке %u; житель-"
                 "убийца жертвы ур. %u (строка %u) — опыт %u, ур. %u; свёртка %s, "
                 "повторное воплощение %s\n",
                 bodies.size(), same, static_cast<unsigned>(liveLevel),
                 static_cast<unsigned>(rowLevel), killerXp, killerLv,
                 folded ? "в строке" : "ПОТЕРЯНА",
                 resumed ? "продолжает" : "С НУЛЯ");
}

static void test_rpg_sheet_rides_the_row_save() {
    NpcPool pool;
    pool.init();
    Registry reg;
    const NpcId cand =
        seed_floor(pool, kFloorClaims[0], 91u);
    CHECK(cand != kInvalidNpc);
    if (cand == kInvalidNpc) return;
    const Entity p = embody_as_player(reg, pool, cand, 0);
    const Entity npc = embody(reg, pool, cand == 0 ? 1u : 0u, 0);
    CHECK(reg.valid(p) && reg.valid(npc));
    if (!reg.valid(p) || !reg.valid(npc)) return;
    const NpcId npcId = reg.get<NpcRef>(npc).id;

    // Оба тела нажили своё, пока стоят: у игрока — уровни, у жителя — опыт.
    award_xp(reg.get<RpgStats>(p), 5000u);
    award_xp(reg.get<RpgStats>(npc), 40u);
    const RpgStats liveP = reg.get<RpgStats>(p);
    const RpgStats liveN = reg.get<RpgStats>(npc);
    const unsigned rowLvBefore = pool.rpg(cand).level;
    CHECK(liveP.level > rowLvBefore);
    CHECK(liveN.xp != pool.rpg(npcId).xp);

    sheets_to_rows(reg, pool);  // F5, прямо перед сейвом
    MacroSim sim;
    sim.init();
    FloorColumn floors{};
    std::vector<std::uint8_t> blob;
    sim.dump(pool, floors, blob);
    CHECK(reg.valid(p) && reg.valid(npc));  // F5 тел не сворачивает

    NpcPool back;
    back.init();
    CHECK(sim.raise(back, floors, blob.data(), blob.size()));
    Registry reg2;
    const Entity p2 = embody_as_player(reg2, back, cand, 0);
    const Entity n2 = embody(reg2, back, npcId, 0);
    const bool okP = reg2.valid(p2) &&
        std::memcmp(&reg2.get<RpgStats>(p2), &liveP, sizeof(RpgStats)) == 0;
    const bool okN = reg2.valid(n2) &&
        std::memcmp(&reg2.get<RpgStats>(n2), &liveN, sizeof(RpgStats)) == 0;
    CHECK(okP);
    CHECK(okN);
    std::fprintf(stderr,
                 "[rpg] сейв строкой: игрок ур. %u (строка была %u) — после F9 %s; "
                 "житель опыт %u — после F9 %s\n",
                 static_cast<unsigned>(liveP.level), rowLvBefore,
                 okP ? "тот же" : "ПОТЕРЯН", static_cast<unsigned>(liveN.xp),
                 okN ? "тот же" : "ПОТЕРЯН");
}

static void test_rpg_all() {
    test_rpg_one_door_of_embodiment();
    test_rpg_sheet_rides_the_row_save();
}
