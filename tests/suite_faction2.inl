#include <chrono>

#include "game/ai.h"
#include "game/equip.h"
#include "game/faction_relations.h"
#include "game/room.h"
#include "game/witness.h"
#include "world/materials.h"
#include "world/world.h"

namespace faction2 {

// The rows, spelled once.
constexpr std::uint8_t kCit = static_cast<std::uint8_t>(Faction::Citizens);
constexpr std::uint8_t kLiq = static_cast<std::uint8_t>(Faction::Liquidators);
constexpr std::uint8_t kCul = static_cast<std::uint8_t>(Faction::Cultists);
constexpr std::uint8_t kWld = static_cast<std::uint8_t>(Faction::Wild);
constexpr std::uint8_t kPly = kFactionOwn; // «Свои» — фракция игрока (Ш3)

constexpr LayerId kLayer = 3;

constexpr float kUnarmedReach =
    0.5f * kCellSize + kMeleeReachSlack;

// Put a record on the floor at `pos` with a faction, a health pool, and a body.
Entity make_body(Registry& reg, NpcPool& pool, Faction f, const vec3& pos,
                 std::int16_t hp, NpcId& outId) {
    const NpcId id = pool.spawn();
    pool.faction(id) = static_cast<std::uint16_t>(f);
    pool.hp(id) = hp;
    pool.max_hp(id) = hp;
    Entity e = embody(reg, pool, id, kLayer);
    reg.get<Transform>(e).pos = pos;
    outId = id;
    return e;
}

std::uint64_t first_licensed_window(std::uint32_t key) {
    bool prev = npc_seeks_fight(key, 0);
    for (std::uint64_t t = 1; t < kFeudEpochTicks * 4096u; ++t) {
        const bool now = npc_seeks_fight(key, t);
        if (now && !prev) return t;
        prev = now;
    }
    return 0;   // caller CHECKs this
}

std::uint64_t first_quiet_span(std::uint32_t key, std::uint64_t span) {
    for (std::uint64_t t = 0; t < kFeudEpochTicks * 4096u; t += span) {
        bool all = true;
        for (std::uint64_t k = 0; k <= span && all; ++k)
            if (npc_seeks_fight(key, t + k)) all = false;
        if (all) return t + 1;
    }
    return 0;
}

} // namespace faction2

static void test_faction2_all() {
    using namespace faction2;

    {
        NpcPool pool;
        pool.init();
        const FactionRelations base = kBaseFactionMatrix;

        NpcId cit = pool.spawn();
        NpcId liq = pool.spawn();
        NpcId cul = pool.spawn();
        NpcId wld = pool.spawn();
        pool.faction(cit) = static_cast<std::uint16_t>(Faction::Citizens);
        pool.faction(liq) = static_cast<std::uint16_t>(Faction::Liquidators);
        pool.faction(cul) = static_cast<std::uint16_t>(Faction::Cultists);
        pool.faction(wld) = static_cast<std::uint16_t>(Faction::Wild);

        // Wild is at exactly -50 with everyone, and the boundary is inclusive.
        CHECK(bodies_hostile(base, pool, wld, cit));
        CHECK(bodies_hostile(base, pool, wld, cul));
        // The civil bloc walks past each other.
        CHECK(!bodies_hostile(base, pool, cit, liq));
        // The cultists' police-only grudge, ported from the reference.
        CHECK(bodies_hostile(base, pool, cul, liq));
        CHECK(!bodies_hostile(base, pool, cul, cit));

        CHECK(!bodies_hostile(base, pool, cit, cit));
        CHECK(!bodies_hostile(base, pool, kInvalidNpc, wld));
        CHECK(!bodies_hostile(base, pool, pool.count() + 7u, wld));

        pool.set_player(cul, true);
        CHECK(rel_row(pool, cul) == kCul);
        CHECK(body_row(pool, cul) == kCul);
        CHECK(bodies_hostile(base, pool, cul, liq));    // полиция видит культиста
        CHECK(!mob_hostile_to(pool, cul));              // still ignored by monsters
        pool.set_player(cul, false);
        CHECK(bodies_hostile(base, pool, cul, liq));    // флаг ничего не менял
    }

    {
        std::uint32_t licensed = 0;
        for (std::uint32_t id = 1; id <= 6000u; ++id)
            if (npc_seeks_fight(id, 500u)) ++licensed;
        // 6000/kFeudShare is the expectation. A hash is not a shuffle, so this is a
        // band — but one tight enough that a gate stuck open or shut fails it.
        const std::uint32_t want = 6000u / kFeudShare;
        CHECK(licensed > want / 2u);
        CHECK(licensed < want * 2u);

        const std::uint64_t start = first_licensed_window(4242u);
        CHECK(start != 0);
        std::uint64_t run = 0;
        while (run < kFeudEpochTicks * 16u && npc_seeks_fight(4242u, start + run))
            ++run;
        // Whole windows, never a fragment: the licence is a function of the epoch
        // alone, so a run beginning on a boundary can only be a multiple of one.
        CHECK(run % kFeudEpochTicks == 0u);
        CHECK(run >= kFeudEpochTicks);
        CHECK(run < kFeudEpochTicks * 16u);            // and it really does expire
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const FactionRelations base = kBaseFactionMatrix;

        NpcId wldId = 0, nearId = 0, farId = 0, friendId = 0, deadId = 0,
              awayId = 0;
        const vec3 home{40.0f, 40.0f, 4.0f};
        Entity wld = make_body(reg, pool, Faction::Wild, home, 100, wldId);
        Entity nearest = make_body(reg, pool, Faction::Citizens,
                                   vec3{home.x + 3.0f, home.y, home.z}, 100, nearId);
        make_body(reg, pool, Faction::Citizens,
                  vec3{home.x + 6.0f, home.y, home.z}, 100, farId);
        make_body(reg, pool, Faction::Wild,
                  vec3{home.x + 1.0f, home.y, home.z}, 100, friendId);
        Entity corpse = make_body(reg, pool, Faction::Citizens,
                                  vec3{home.x + 1.5f, home.y, home.z}, 100, deadId);
        Entity away = make_body(reg, pool, Faction::Citizens,
                                vec3{home.x + 0.5f, home.y, home.z}, 100, awayId);
        // Nearest of the lot, but on another floor.
        reg.get<Transform>(away).layer = kLayer + 1u;
        // Nearer than `nearest`, but already scheduled to die.
        reg.emplace<Dead>(corpse, Dead{wld, static_cast<std::uint8_t>(0)});

        FactionFoe foe = nearest_faction_foe(reg, pool, base, kLayer, wld, wldId,
                                             home, kFeudRadius);
        CHECK(foe.e == nearest);
        CHECK(foe.id == nearId);
        // A Wild body is not its own enemy, so the one at 1 m was rejected on the
        // predicate and not on distance.
        CHECK(foe.id != friendId);

        // The radius really bounds it: at 2 m the only bodies in range are the
        // corpse and the friend, and both are excluded.
        FactionFoe none = nearest_faction_foe(reg, pool, base, kLayer, wld, wldId,
                                              home, 2.0f);
        CHECK(none.e == entt::null);
        CHECK(none.id == kInvalidNpc);

        // With the nearest hostile removed, the next one over is taken — the query
        // is a nearest-of-many and not a first-match.
        reg.emplace<Dead>(nearest, Dead{wld, static_cast<std::uint8_t>(0)});
        FactionFoe second = nearest_faction_foe(reg, pool, base, kLayer, wld, wldId,
                                                home, kFeudRadius);
        CHECK(second.id == farId);
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const FactionRelations base = kBaseFactionMatrix;

        const vec3 home{40.0f, 40.0f, 4.0f};
        const NpcId plyId = pool.spawn();
        // Герой новой игры — «Свои» (старт делает его таким, [floor_stream.cpp]).
        pool.faction(plyId) = static_cast<std::uint16_t>(Faction::Own);
        pool.hp(plyId) = 100;
        pool.max_hp(plyId) = 100;
        Entity player = embody_as_player(reg, pool, plyId, kLayer);
        reg.get<Transform>(player).pos = home;
        CHECK(rel_row(pool, plyId) == kPly);
        // Wild sits at -50 with the PLAYER row, so this pair is hostile from tick 0
        // and needs no relation drift to get there.
        CHECK(base.hostile(kWld, kPly));

        NpcId wldId = 0;
        Entity wld = make_body(reg, pool, Faction::Wild,
                               vec3{home.x + 1.0f, home.y, home.z}, 100, wldId);
        const std::uint32_t key = static_cast<std::uint32_t>(entt::to_integral(wld));
        static_assert(1.0f < kUnarmedReach && 5.0f > kUnarmedReach,
                      "the two test distances must straddle the unarmed reach");

        const std::uint64_t quiet = first_quiet_span(key, kFeudPeriod * 4u);
        CHECK(quiet != 0);
        reg.get<Velocity>(wld).v = vec3{0, 0, 0};
        for (std::uint64_t t = quiet; t < quiet + kFeudPeriod * 4u; ++t)
            faction_feud_step(reg, pool, base, kLayer, t);
        CHECK(pool.hp(plyId) == 100);
        CHECK(reg.get<Velocity>(wld).v.x == 0.0f);

        const std::uint64_t open = first_licensed_window(key);
        CHECK(open != 0);
        reg.get<Transform>(wld).pos = vec3{home.x - 5.0f, home.y, home.z};
        const ZoneNav noNav;
        for (std::uint64_t t = open; t < open + kFeudPeriod * 2u; ++t) {
            faction_feud_step(reg, pool, base, kLayer, t);
            (void)guide_step(reg, noNav, kLayer, t, nullptr, nullptr);
        }
        CHECK(reg.get<Velocity>(wld).v.x > 0.0f);      // toward the player, not away
        CHECK(reg.get<Velocity>(wld).v.y == 0.0f);     // the player is straight ahead
        CHECK(pool.hp(plyId) == 100);                  // walking is not hitting

        reg.get<Transform>(wld).pos = vec3{home.x + 1.0f, home.y, home.z};
        std::uint32_t hits = 0;
        for (std::uint64_t t = open; t < open + 400u; ++t) {
            hits += faction_feud_step(reg, pool, base, kLayer, t);
            (void)guide_step(reg, noNav, kLayer, t, nullptr, nullptr);
        }
        CHECK(hits > 0);
        CHECK(pool.hp(plyId) < 100);
        // Standing and fighting, not shoving: in reach the velocity is zeroed, or a
        // brawler would push its victim out of the room it picked the fight in.
        CHECK(reg.get<Velocity>(wld).v.x == 0.0f);

        pool.hp(plyId) = 2;
        for (std::uint64_t t = open; t < open + 400u; ++t)
            faction_feud_step(reg, pool, base, kLayer, t);
        CHECK(pool.hp(plyId) == 0);
        CHECK(reg.all_of<Dead>(player));
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const FactionRelations base = kBaseFactionMatrix;

        const vec3 home{40.0f, 40.0f, 40.0f};
        const NpcId plyId = pool.spawn();
        // Герой новой игры — «Свои» (старт делает его таким, [floor_stream.cpp]).
        pool.faction(plyId) = static_cast<std::uint16_t>(Faction::Own);
        pool.hp(plyId) = 100;
        pool.max_hp(plyId) = 100;
        Entity player = embody_as_player(reg, pool, plyId, kLayer);
        reg.get<Transform>(player).pos = home;

        NpcId wldId = 0;
        // Parked 5 m in -y: under PosX gravity the y axis is TANGENT, so this
        // offset is walkable and the steer must come out +y.
        Entity wld = make_body(reg, pool, Faction::Wild,
                               vec3{home.x, home.y - 5.0f, home.z}, 100, wldId);
        const std::uint32_t key = static_cast<std::uint32_t>(entt::to_integral(wld));

        GravityField sideways;
        sideways.regime = GravityRegime::PosX;
        sideways.global = vec3{9.81f, 0.0f, 0.0f};

        const std::uint64_t open = first_licensed_window(key);
        CHECK(open != 0);
        // The sentinel: a walking feud must not touch the gravity axis — falling
        // belongs to physics under PosX exactly as v.z did under NegZ.
        reg.get<Velocity>(wld).v = vec3{0.125f, 0.0f, 0.0f};
        const ZoneNav noNav;
        for (std::uint64_t t = open; t < open + kFeudPeriod * 2u; ++t) {
            faction_feud_step(reg, pool, base, kLayer, t, &sideways);
            (void)guide_step(reg, noNav, kLayer, t, &sideways, nullptr);
        }
        CHECK(reg.get<Velocity>(wld).v.x == 0.125f); // gravity axis untouched
        CHECK(reg.get<Velocity>(wld).v.y > 0.0f);    // toward the player, in plane
        CHECK(reg.get<Velocity>(wld).v.z == 0.0f);   // player is straight ahead
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const FactionRelations base = kBaseFactionMatrix;

        const vec3 home{40.0f, 40.0f, 4.0f};
        const NpcId plyId = pool.spawn();
        // Герой новой игры — «Свои» (старт делает его таким, [floor_stream.cpp]).
        pool.faction(plyId) = static_cast<std::uint16_t>(Faction::Own);
        pool.hp(plyId) = 100;
        pool.max_hp(plyId) = 100;
        Entity player = embody_as_player(reg, pool, plyId, kLayer);
        reg.get<Transform>(player).pos = home;
        CHECK(base.hostile(kWld, kPly));

        NpcId wldId = 0;
        Entity wld = make_body(reg, pool, Faction::Wild,
                               vec3{home.x + 1.0f, home.y, home.z}, 100, wldId);
        const std::uint32_t key = static_cast<std::uint32_t>(entt::to_integral(wld));
        const std::uint64_t open = first_licensed_window(key);
        CHECK(open != 0);
        steer_pool_warm(reg);
        static_assert(SteerRank::Errand > SteerRank::Chase,
                      "драка уступает всему, что сильнее погони — иначе половина (a) судит не то");
        static_assert(SteerRank::Chase < SteerRank::Fight,
                      "погоня слабее боя — иначе контроль (b) судит не то");

        reg.get<Velocity>(wld).v = vec3{0.25f, 0.0f, 0.0f};
        std::uint32_t blockedHits = 0;
        std::uint32_t blockedClaims = 0;
        for (std::uint64_t t = open; t < open + 400u; ++t) {
            CHECK(steer_claim(reg, wld, t, SteerRank::Errand, target_hold()));
            blockedHits += faction_feud_step(reg, pool, base, kLayer, t);
            if (reg.get<Steer>(wld).rank != SteerRank::Errand) ++blockedClaims;
        }
        CHECK(blockedHits == 0u);
        CHECK(blockedClaims == 0u);  // и заявки поверх сильной не легло
        CHECK(pool.hp(plyId) == 100);
        CHECK(reg.get<Velocity>(wld).v.x == 0.25f);

        std::uint32_t freeHits = 0;
        std::uint32_t feudClaims = 0;
        for (std::uint64_t t = open; t < open + 400u; ++t) {
            CHECK(steer_claim(reg, wld, t, SteerRank::Chase, target_hold()));
            freeHits += faction_feud_step(reg, pool, base, kLayer, t);
            if (reg.get<Steer>(wld).rank == SteerRank::Fight) ++feudClaims;
            (void)guide_step(reg, ZoneNav{}, kLayer, t, nullptr, nullptr);
        }
        CHECK(freeHits > 0u);
        // Вражда ЗАЯВИЛА поверх слабой погони — ноль скорости ниже есть её
        // «стоит и бьёт», а не остаток заявки погони.
        CHECK(feudClaims > 0u);
        CHECK(pool.hp(plyId) < 100);
        CHECK(reg.get<Velocity>(wld).v.x == 0.0f);
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const FactionRelations base = kBaseFactionMatrix;

        NpcId wldId = 0, citId = 0, frailId = 0;
        const vec3 home{40.0f, 40.0f, 4.0f};
        Entity wld = make_body(reg, pool, Faction::Wild, home, 100, wldId);
        make_body(reg, pool, Faction::Citizens,
                  vec3{home.x + 1.0f, home.y, home.z}, 100, citId);
        const std::uint32_t key = static_cast<std::uint32_t>(entt::to_integral(wld));
        const std::uint64_t open = first_licensed_window(key);
        CHECK(open != 0);

        // One whole licence window: ~62 swings at the unarmed cadence, i.e. 186
        // damage offered against a 100 HP body.
        for (std::uint64_t t = open; t < open + kFeudEpochTicks; ++t)
            faction_feud_step(reg, pool, base, kLayer, t);
        CHECK(pool.hp(citId) == static_cast<std::int16_t>(100 * kFeudMinHpPct / 100));
        CHECK(pool.alive(citId));
        CHECK(!reg.all_of<Dead>(wld));      // and no corpse anywhere in the pair

        make_body(reg, pool, Faction::Citizens,
                  vec3{home.x - 0.5f, home.y, home.z}, 2, frailId);
        for (std::uint64_t t = open; t < open + kFeudEpochTicks; ++t)
            faction_feud_step(reg, pool, base, kLayer, t);
        CHECK(pool.hp(frailId) == 1);
        CHECK(pool.alive(frailId));
    }

    {
        Registry calm;
        NpcPool cpool;
        cpool.init();
        const FactionRelations base = kBaseFactionMatrix;
        const vec3 home{40.0f, 40.0f, 4.0f};
        NpcId a = 0, b = 0;
        make_body(calm, cpool, Faction::Citizens, home, 100, a);
        make_body(calm, cpool, Faction::Liquidators, home, 100, b);
        for (std::uint64_t t = 0; t < kFeudEpochTicks * 2u; ++t)
            faction_feud_step(calm, cpool, base, kLayer, t);
        CHECK(cpool.hp(a) == 100);
        CHECK(cpool.hp(b) == 100);
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        World w;              // голый воздух: зрение свидетеля ничем не заперто
        FloorRooms rooms;     // комнат нет: ни уместности, ни репутации места
        Chronicle chron;
        chron.init();

        FactionRelations rel{};
        rel.reset();
        CHECK(rel.at(kPly, kCit) == 50);

        const vec3 home{40.0f, 40.0f, 4.0f};
        const NpcId pid = pool.spawn();
        // Герой новой игры — «Свои» (Ш3): его деяния гнут строку «Своих».
        pool.faction(pid) = static_cast<std::uint16_t>(Faction::Own);
        pool.hp(pid) = 100;
        pool.max_hp(pid) = 100;
        Entity player = embody_as_player(reg, pool, pid, kLayer);
        reg.get<Transform>(player).pos = home;

        // Свидетель-горожанин в двух метрах: видит (sub_march чист).
        NpcId bystander = 0;
        make_body(reg, pool, Faction::Citizens,
                  vec3{home.x + 2.0f, home.y, home.z}, 100, bystander);
        CHECK(!bodies_hostile(rel, pool, pid, bystander));

        // ЗАМЕЧЕННОЕ убийство горожанина при горожанине: жертва из фракции
        // свидетеля → цена = rel_delta(kill) × victim_mult = −10 × 1.5 = −15.
        {
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, home, 100, victim);
            reg.destroy(v);                       // обе половины finalize_deaths
            pool.kill(victim);
            deed_publish(bus, kVerbKill, player, victim, home, 1u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 1u);
            CHECK(wt.deeds == 1);
            CHECK(wt.witnessed == 1);
            CHECK(wt.changes == 1);
            CHECK(rel.at(kPly, kCit) == 35);      // 50 − 15
            CHECK(bus.cycle_count(EventType::RelationChanged) == 1);
            const Event& last = bus.events()[bus.size() - 1];
            CHECK(last.type == EventType::RelationChanged);
            CHECK(last.a == kPly && last.b == kCit);
            CHECK(event_relation(last.c) == 35);
            CHECK(wt.filed == 1);
            CHECK(chron.live() == 1);
            CHECK(chron.nth(0)->kind == kVerbKill);
            CHECK(chron.nth(0)->subject == pid);
            CHECK(chron.nth(0)->object == victim);
            bus.clear();
        }

        {
            const std::int8_t before = rel.at(kPly, kCit);
            const std::uint32_t filedBefore = chron.live();
            deed_publish(bus, kVerbKill, player, kDeedNotPerson, home, 3u, 50u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 3u);
            CHECK(wt.deeds == 1);
            CHECK(wt.witnessed == 0);
            CHECK(wt.changes == 0);
            CHECK(rel.at(kPly, kCit) == before);
            CHECK(chron.live() == filedBefore);
            bus.clear();
        }

        {
            const std::int8_t before = rel.at(kPly, kCit);
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, home, 100, victim);
            reg.destroy(v);
            pool.kill(victim);
            deed_publish(bus, kVerbKill, player, victim,
                         vec3{home.x + 60.0f, home.y, home.z}, 2u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 2u);
            CHECK(wt.deeds == 1);
            CHECK(wt.witnessed == 0);
            CHECK(wt.changes == 0);
            CHECK(rel.at(kPly, kCit) == before);
            CHECK(wt.filed == 0);
            CHECK(chron.live() == 1);
            bus.clear();
        }

        {
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    w.grid().fill_cell(15, y, z, kMatConcrete);
            const std::int8_t before = rel.at(kPly, kCit);
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, home, 100, victim);
            reg.destroy(v);
            pool.kill(victim);
            // Деяние по ту сторону плоскости-клетки x=15 (деяние в клетке 10,
            // свидетель в клетке 21 — стена ровно между).
            const vec3 far{20.0f, home.y, home.z};
            deed_publish(bus, kVerbKill, player, victim, far, 3u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 3u);
            CHECK(wt.witnessed == 0);
            CHECK(rel.at(kPly, kCit) == before);
            bus.clear();
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    w.grid().clear_cell(15, y, z);
        }

        // Убийство МОНСТРОМ — не дипломатия (актор без NpcRef).
        {
            const std::int8_t before = rel.at(kPly, kCit);
            Entity mob = reg.create();
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, home, 100, victim);
            reg.destroy(v);
            pool.kill(victim);
            deed_publish(bus, kVerbKill, mob, victim, home, 4u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 4u);
            CHECK(wt.changes == 0);
            CHECK(rel.at(kPly, kCit) == before);
            bus.clear();
        }

        // Свидетель ИЗ ФРАКЦИИ АКТОРА дипломатию не двигает (свои — прест-
        // упление, не дипломатия); ТРЕТЬЯ фракция братоубийство судит.
        {
            // Актор-ликвидатор: строка — номер фракции записи (флаг носителя о
            // вражде не говорит), поэтому сменить строку — сменить фракцию.
            pool.faction(pid) = static_cast<std::uint16_t>(Faction::Liquidators);
            CHECK(rel_row(pool, pid) == kLiq);
            const std::int8_t before = rel.at(kLiq, kCit);
            NpcId sameRow = 0;
            Entity v = make_body(reg, pool, Faction::Liquidators, home, 100,
                                 sameRow);
            reg.destroy(v);
            pool.kill(sameRow);
            deed_publish(bus, kVerbKill, player, sameRow, home, 5u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 5u);
            // Горожанин-свидетель судит: жертва НЕ его фракции — базовая
            // цена −10 без множителя жертвы.
            CHECK(wt.changes == 1);
            CHECK(rel.at(kLiq, kCit) == before - 10);
            CHECK(rel.at(kLiq, kLiq) == 100); // диагональ не тронута
            pool.faction(pid) = static_cast<std::uint16_t>(Faction::Own);
            bus.clear();
        }

        {
            const std::uint32_t before = chron.live();
            NpcId hurt = 0;
            make_body(reg, pool, Faction::Citizens, home, 100, hurt);
            deed_publish(bus, kVerbStrike, player, hurt, home, /*штамп*/ 7u);
            const WitnessTick wt = witness_step(reg, pool, rel, bus, rooms,
                                                chron, w, kLayer, 0,
                                                /*дренаж*/ 50u);
            CHECK(wt.filed == 1);
            CHECK(chron.live() == before + 1u);
            const Fact* f = chron.nth(chron.live() - 1u);
            CHECK(f != nullptr);
            CHECK(f->kind == kVerbStrike);
            CHECK(f->tick == 7u);   // штамп деяния
            CHECK(f->tick != 50u);  // а НЕ момент дренажа
            bus.clear();
        }

    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        World w;              // воздух: каждый луч честно доходит до деяния
        FloorRooms rooms;
        Chronicle chron;
        chron.init();
        FactionRelations rel{};
        rel.reset();

        const vec3 deed0{40.0f, 40.0f, 4.0f};
        NpcId actorId = 0;
        Entity actor = make_body(reg, pool, Faction::Liquidators, deed0,
                                 100, actorId);

        // 600 горожан кольцом радиуса 18 м вокруг деяния, в горизонте z деяния.
        constexpr int kSweepBodies = 600;
        constexpr float kRingM = 18.0f;
        for (int i = 0; i < kSweepBodies; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) /
                            static_cast<float>(kSweepBodies);
            NpcId id = 0;
            make_body(reg, pool, Faction::Citizens,
                      vec3{deed0.x + kRingM * std::cos(a),
                           deed0.y + kRingM * std::sin(a), deed0.z},
                      100, id);
        }

        {
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, deed0, 100,
                                 victim);
            reg.destroy(v);
            pool.kill(victim);
            deed_publish(bus, kVerbKill, actor, victim, deed0, 1u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 1u);
            CHECK(wt.deeds == 1);
            CHECK(wt.witnessed == 1);
            CHECK(wt.changes == 1);
            bus.clear();
        }

        // Замер: тот же свип K раз (семантика прогона выше, счётчики уже не
        // проверяются — матрица дальше просто упирается в клامп).
        {
            constexpr int kReps = 32;
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, deed0, 100,
                                 victim);
            reg.destroy(v);
            pool.kill(victim);
            const auto t0 = std::chrono::steady_clock::now();
            for (int r = 0; r < kReps; ++r) {
                deed_publish(bus, kVerbKill, actor, victim, deed0,
                             2u + static_cast<std::uint64_t>(r));
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0,
                             2u + static_cast<std::uint64_t>(r));
                bus.clear();
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double usPerDeed =
                std::chrono::duration<double, std::micro>(t1 - t0).count() /
                kReps;
            std::fprintf(stderr,
                         "[witness-cost] %d тел в зрении, 1 деяние: %.1f us "
                         "(%.3f us/тело)\n",
                         kSweepBodies, usPerDeed,
                         usPerDeed / kSweepBodies);
        }

        {
            const vec3 deed1{40.0f, 40.0f, 68.0f};   // 64 м от кольца — вне всего
            NpcId ownEye = 0;
            make_body(reg, pool, Faction::Liquidators,
                      vec3{deed1.x + 2.0f, deed1.y, deed1.z}, 100, ownEye);
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, deed1, 100,
                                 victim);
            reg.destroy(v);
            pool.kill(victim);
            const std::int8_t before = rel.at(kLiq, kCit);
            deed_publish(bus, kVerbKill, actor, victim, deed1, 40u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 40u);
            CHECK(wt.witnessed == 1);
            CHECK(wt.changes == 0);
            CHECK(rel.at(kLiq, kCit) == before);
            bus.clear();
        }

        {
            const vec3 wit2{28.0f, 41.0f, 132.0f};   // клетка x=14
            const vec3 deed2{21.0f, 41.0f, 133.0f};  // центр клетки x=10
            for (int y = 19; y <= 21; ++y)           // заслон 3x3 клетки на луче
                for (int z = 65; z <= 67; ++z)
                    w.grid().fill_cell(12, y, z, kMatConcrete);
            NpcId ear = 0;
            make_body(reg, pool, Faction::Citizens, wit2, 100, ear);
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, deed2, 100,
                                 victim);
            reg.destroy(v);
            pool.kill(victim);
            deed_publish(bus, kVerbKill, actor, victim, deed2, 41u);
            const WitnessTick wt =
                witness_step(reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 41u);
            CHECK(wt.witnessed == 1);
            CHECK(wt.changes == 1);
            bus.clear();
        }
    }

    {
        CHECK(event_relation(pack_relation(std::int8_t{-128})) == -128);
        CHECK(event_relation(pack_relation(kHostileRelation)) == kHostileRelation);
        CHECK(event_relation(pack_relation(std::int8_t{127})) == 127);

        EventBus bus;
        bus.init();
        CHECK(bus.total_count(EventType::FloorEntered) == 0);

        const std::uint32_t deep = static_cast<std::uint32_t>(-50);
        CHECK(bus.publish(EventType::FloorEntered, deep, 7u, 1234u, 8u));
        CHECK(bus.publish(EventType::NpcMigrated, 1234u, 0u, deep, 8u));
        CHECK(bus.publish(EventType::NpcSpawned, 900u, 40u, deep, 8u));
        CHECK(bus.size() == 3);
        CHECK(static_cast<std::int32_t>(bus.events()[0].a) == -50);
        CHECK(bus.events()[0].b == 7u);               // the LayerId, NOT the label
        CHECK(bus.events()[0].c == 1234u);
        CHECK(bus.events()[2].a == 900u && bus.events()[2].b == 40u);

        CHECK(bus.cycle_count(EventType::FloorEntered) == 1);
        CHECK(bus.cycle_count(EventType::ItemTransferred) == 0);
        bus.clear();
        CHECK(bus.cycle_count(EventType::FloorEntered) == 0);
        CHECK(bus.total_count(EventType::FloorEntered) == 1);
        CHECK(bus.total_count(EventType::NpcMigrated) == 1);
        CHECK(bus.total_count(EventType::NpcSpawned) == 1);

        bool allFit = true;
        for (std::size_t i = 0; i < EventBus::kCapacity; ++i)
            if (!bus.publish(EventType::ItemTransferred, 1u, 2u, 3u)) allFit = false;
        CHECK(allFit);
        CHECK(bus.dropped() == 0);
        CHECK(!bus.publish(EventType::ItemTransferred, 1u, 2u, 3u));
        CHECK(!bus.publish(EventType::ItemTransferred, 1u, 2u, 3u));
        CHECK(bus.dropped() == 2);
        CHECK(bus.total_count(EventType::ItemTransferred) == EventBus::kCapacity);
        CHECK(bus.cycle_count(EventType::ItemTransferred) == EventBus::kCapacity);
        bus.clear();
        CHECK(bus.dropped() == 2);                    // since-init, on purpose
    }

    {
        ItemId strongMelee = kInvalidItem;
        std::uint16_t strongDmg = 0;
        for (const ItemId it : item_rows()) {
            const MeleeDef* md = melee_for_item(it);
            if (md && md->dmg > unarmed_melee().dmg && md->dmg > strongDmg) {
                strongDmg = md->dmg;
                strongMelee = it;
            }
        }
        CHECK(strongMelee != kInvalidItem);
        CHECK(strongDmg > unarmed_melee().dmg);

        Registry reg;
        NpcPool pool;
        pool.init();
        const FactionRelations base = kBaseFactionMatrix;
        const vec3 home{40.0f, 40.0f, 4.0f};

        NpcId liqId = 0, wldId = 0;
        Entity liq = make_body(reg, pool, Faction::Liquidators, home, 1000, liqId);
        // Wild stands 1 m away, holding an empty AiBrain (IntentWork -> won't swing back).
        Entity wld = make_body(reg, pool, Faction::Wild,
                               vec3{home.x + 1.0f, home.y, home.z}, 1000, wldId);
        reg.emplace<AiBrain>(wld).currentIntent = IntentWork;
        pool.inventory(liqId).slots[0] = ItemSlot{strongMelee, 1};

        const std::uint32_t key = static_cast<std::uint32_t>(entt::to_integral(liq));
        const std::uint64_t open = first_licensed_window(key);
        CHECK(open != 0u);

        // Equipped attached with empty hands -> falls back to unarmed damage, not strongDmg.
        Equipped& eq = reg.emplace<Equipped>(liq);
        for (std::uint64_t t = open; t < open + 400u; ++t) {
            const std::uint32_t h = faction_feud_step(reg, pool, base, kLayer, t);
            if (h > 0u) break;
        }
        CHECK(pool.hp(wldId) == static_cast<std::int16_t>(1000 - unarmed_melee().dmg));

        // Equip the strong melee weapon -> next swing deals strongDmg.
        pool.hp(wldId) = 1000;
        CHECK(equip_item(pool.inventory(liqId), eq, 0));
        for (std::uint64_t t = open + 400u; t < open + 800u; ++t) {
            const std::uint32_t h = faction_feud_step(reg, pool, base, kLayer, t);
            if (h > 0u) break;
        }
        CHECK(pool.hp(wldId) == static_cast<std::int16_t>(1000 - strongDmg));

        // тело с мозгом бьёт, только когда мозг выбрал IntentCombat; спящий мозг (None) — нет
        AiBrain& br = reg.emplace<AiBrain>(liq);
        CHECK(br.currentIntent == kIntentNone);
        pool.hp(wldId) = 1000;
        std::uint32_t dormantHits = 0;
        for (std::uint64_t t = open; t < open + 400u; ++t)
            dormantHits += faction_feud_step(reg, pool, base, kLayer, t);
        CHECK(dormantHits == 0u);
        CHECK(pool.hp(wldId) == 1000);

        br.currentIntent = IntentWork;
        pool.hp(wldId) = 1000;
        std::uint32_t workHits = 0;
        for (std::uint64_t t = open; t < open + 400u; ++t)
            workHits += faction_feud_step(reg, pool, base, kLayer, t);
        CHECK(workHits == 0u);
        CHECK(pool.hp(wldId) == 1000);

        br.currentIntent = IntentCombat;
        std::uint32_t combatHits = 0;
        for (std::uint64_t t = open; t < open + 400u; ++t)
            combatHits += faction_feud_step(reg, pool, base, kLayer, t);
        CHECK(combatHits > 0u);
        CHECK(pool.hp(wldId) < 1000);

        // Corpse / pool.alive==false is ignored by nearest_faction_foe even with NpcRef intact.
        pool.kill(wldId);
        reg.emplace<Corpse>(wld);
        const FactionFoe deadFoe = nearest_faction_foe(
            reg, pool, base, kLayer, liq, liqId, reg.get<Transform>(liq).pos,
            kFeudRadius);
        CHECK(deadFoe.e == entt::null);
    }
}
