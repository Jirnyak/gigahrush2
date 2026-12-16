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

        const FoeMasks foes = foe_masks(base);
        // Wild is at exactly -50 with everyone, and the boundary is inclusive.
        CHECK(bodies_foes(foes, pool, wld, cit));
        CHECK(bodies_foes(foes, pool, wld, cul));
        // The civil bloc walks past each other.
        CHECK(!bodies_foes(foes, pool, cit, liq));
        // The cultists' police-only grudge, ported from the reference.
        CHECK(bodies_foes(foes, pool, cul, liq));
        CHECK(!bodies_foes(foes, pool, cul, cit));

        CHECK(!bodies_foes(foes, pool, cit, cit));
        CHECK(!bodies_foes(foes, pool, kInvalidNpc, wld));
        CHECK(!bodies_foes(foes, pool, pool.count() + 7u, wld));

        pool.set_player(cul, true);
        CHECK(rel_row(pool, cul) == kCul);
        CHECK(body_row(pool, cul) == kCul);
        CHECK(bodies_foes(foes, pool, cul, liq));    // полиция видит культиста
        CHECK(!mob_hostile_to(pool, cul));              // still ignored by monsters
        pool.set_player(cul, false);
        CHECK(bodies_foes(foes, pool, cul, liq));    // флаг ничего не менял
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
        CHECK(!bodies_foes(foe_masks(rel), pool, pid, bystander));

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
            CHECK(static_cast<std::int8_t>(static_cast<std::int32_t>(last.c)) == 35);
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
            // крик в голом воздухе слышен через весь тор: вне восприятия его держит бетон
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    w.grid().fill_cell(35, y, z, material_row("concrete"));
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
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    w.grid().clear_cell(35, y, z);
        }

        {
            for (int y = 0; y < kMacroDim; ++y)
                for (int z = 0; z < kMacroDim; ++z)
                    w.grid().fill_cell(15, y, z, material_row("concrete"));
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
            const vec3 deed1{40.0f, 40.0f, 68.0f};   // 64 м от кольца и за бетонной плитой
            for (int x = 0; x < kMacroDim; ++x)
                for (int y = 0; y < kMacroDim; ++y)
                    w.grid().fill_cell(x, y, 18, material_row("concrete"));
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
            for (int x = 0; x < kMacroDim; ++x)
                for (int y = 0; y < kMacroDim; ++y)
                    w.grid().clear_cell(x, y, 18);
        }

        {
            const vec3 wit2{28.0f, 41.0f, 132.0f};   // клетка x=14
            const vec3 deed2{21.0f, 41.0f, 133.0f};  // центр клетки x=10
            for (int y = 19; y <= 21; ++y)           // заслон 3x3 клетки на луче
                for (int z = 65; z <= 67; ++z)
                    w.grid().fill_cell(12, y, z, material_row("concrete"));
            ClearanceField clear;
            clear.build(w.grid());
            SoundField sf;
            bake_sound_field(rooms, clear, w.grid(), nullptr, 0, sf);
            CHECK(sf.built());
            NpcId ear = 0;
            make_body(reg, pool, Faction::Citizens, wit2, 100, ear);
            NpcId victim = 0;
            Entity v = make_body(reg, pool, Faction::Citizens, deed2, 100,
                                 victim);
            reg.destroy(v);
            pool.kill(victim);
            deed_publish(bus, kVerbKill, actor, victim, deed2, 41u);
            const WitnessTick wt = witness_step(reg, pool, rel, bus, rooms, chron, w,
                                                kLayer, 0, 41u, &sf);
            CHECK(wt.witnessed == 1);
            CHECK(wt.changes == 1);
            bus.clear();
        }
    }

    {
        CHECK(static_cast<std::int8_t>(static_cast<std::int32_t>(pack_relation(std::int8_t{-128}))) == -128);
        CHECK(static_cast<std::int8_t>(static_cast<std::int32_t>(pack_relation(kHostileRelation))) == kHostileRelation);
        CHECK(static_cast<std::int8_t>(static_cast<std::int32_t>(pack_relation(std::int8_t{127}))) == 127);

        EventBus bus;
        bus.init();
        CHECK(bus.cycle_count(EventType::Deed) == 0);

        const std::uint32_t deep = static_cast<std::uint32_t>(-50);
        CHECK(bus.publish(EventType::Deed, deep, 7u, 1234u, 8u));
        CHECK(bus.publish(EventType::RelationChanged, 1234u, 0u, deep, 8u));
        CHECK(bus.publish(EventType::NpcDied, 900u, 40u, deep, 8u));
        CHECK(bus.size() == 3);
        CHECK(static_cast<std::int32_t>(bus.events()[0].a) == -50);
        CHECK(bus.events()[0].b == 7u);               // the LayerId, NOT the label
        CHECK(bus.events()[0].c == 1234u);
        CHECK(bus.events()[2].a == 900u && bus.events()[2].b == 40u);

        CHECK(bus.cycle_count(EventType::Deed) == 1);
        CHECK(bus.cycle_count(EventType::ItemTransferred) == 0);
        bus.clear();
        CHECK(bus.cycle_count(EventType::Deed) == 0);
        CHECK(bus.size() == 0);

        bool allFit = true;
        for (std::size_t i = 0; i < EventBus::kCapacity; ++i)
            if (!bus.publish(EventType::ItemTransferred, 1u, 2u, 3u)) allFit = false;
        CHECK(allFit);
        CHECK(bus.dropped() == 0);
        CHECK(!bus.publish(EventType::ItemTransferred, 1u, 2u, 3u));
        CHECK(!bus.publish(EventType::ItemTransferred, 1u, 2u, 3u));
        CHECK(bus.dropped() == 2);
        CHECK(bus.cycle_count(EventType::ItemTransferred) == EventBus::kCapacity);
        bus.clear();
        CHECK(bus.dropped() == 2);                    // since-init, on purpose
    }

    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        World w;
        FloorRooms rooms;
        Chronicle chron;
        FactionRelations rel = kBaseFactionMatrix;
        rel.at(kPly, kCit) = 50;
        rel.at(kCit, kPly) = 50;

        const vec3 home{40.0f, 40.0f, 10.0f};
        NpcId defId = 0;
        Entity def = make_body(reg, pool, Faction::Own, home, 100, defId);
        NpcId witId = 0;
        make_body(reg, pool, Faction::Citizens, vec3{home.x + 2.0f, home.y, home.z}, 100, witId);

        {
            NpcId aggId = 0;
            Entity agg = make_body(reg, pool, Faction::Citizens, home, 100, aggId);
            const NpcHandle aggH = npc_handle(aggId, reg.get<NpcRef>(agg).gen);
            const DamageResult hit1 = apply_damage(
                reg, pool, def, 10, DamageChannel::Kinetic, agg,
                nullptr, nullptr, nullptr, 0u, nullptr, 10u);
            CHECK(hit1.applied == 10);
            const Offence* defOff = reg.try_get<const Offence>(def);
            CHECK(defOff != nullptr && defOff->whoHandle == aggH && !defOff->retaliatory);

            const DamageResult kill1 = apply_damage(
                reg, pool, agg, 200, DamageChannel::Kinetic, def,
                nullptr, nullptr, nullptr, 0u, nullptr, 11u);
            CHECK(kill1.lethal);
            pool.kill(aggId);
            deed_publish(bus, kVerbKill, def, aggH, home, 11u);
            const std::int8_t before = rel.at(kPly, kCit);
            const WitnessTick wt = witness_step(
                reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 11u);
            CHECK(wt.witnessed == 1);
            CHECK(wt.changes == 0);
            CHECK(rel.at(kPly, kCit) == before);
            bus.clear();
        }

        {
            NpcId vicId = 0;
            Entity vic = make_body(reg, pool, Faction::Citizens, home, 100, vicId);
            const NpcHandle vicH = npc_handle(vicId, reg.get<NpcRef>(vic).gen);
            (void)apply_damage(reg, pool, vic, 10, DamageChannel::Kinetic, def,
                               nullptr, nullptr, nullptr, 0u, nullptr, 20u);
            (void)apply_damage(reg, pool, def, 10, DamageChannel::Kinetic, vic,
                               nullptr, nullptr, nullptr, 0u, nullptr, 21u);
            const Offence* aggOff = reg.try_get<const Offence>(def);
            CHECK(aggOff != nullptr && aggOff->whoHandle == vicH && aggOff->retaliatory);

            pool.kill(vicId);
            deed_publish(bus, kVerbKill, def, vicH, home, 22u);
            const std::int8_t before = rel.at(kPly, kCit);
            const WitnessTick wt = witness_step(
                reg, pool, rel, bus, rooms, chron, w, kLayer, 0, 22u);
            CHECK(wt.changes == 1);
            CHECK(rel.at(kPly, kCit) < before);
            bus.clear();
        }

        {
            LevelStack stack;
            const LayerId dropLayer = stack.push_layer();
            ItemId vest = kInvalidItem;
            for (std::uint32_t i = 1; i <= kItemCount; ++i) {
                const ItemId id = item_of_row(i);
                if (item_def(id).equipRole == FormRole::Rigid) {
                    vest = id;
                    break;
                }
            }
            CHECK(item_valid(vest));
            const NpcId nid = pool.spawn();
            pool.hp(nid) = 100;
            pool.max_hp(nid) = 100;
            const Entity body = embody(reg, pool, nid, dropLayer);
            reg.get<Transform>(body).pos = vec3{20.0f, 20.0f, 10.0f};
            Inventory& inv = pool.inventory(nid);
            Equipped& eq = reg.get_or_emplace<Equipped>(body);
            inv.slots[0] = ItemSlot{vest, 1u, kChargeNew};
            CHECK(equip_item(inv, eq, 0));
            reg.emplace<Dead>(body, Dead{kWorldActor, 0});
            const std::uint32_t dropped = drop_dead_hands(reg, pool, stack, dropLayer);
            CHECK(dropped == 1u);
            bool sawVest = false;
            for (auto pe : reg.view<const Pickup>())
                if (reg.get<const Pickup>(pe).item == vest) sawVest = true;
            CHECK(sawVest && equip_cell(eq, kTorsoSlot) == kEquipNone);
        }
    }
}
