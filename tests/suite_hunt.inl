#include "core/tick.h"
#include "game/hunt.h"
#include "game/settle.h"

constexpr std::uint32_t kHuntScenarioHeads = 593;

static void test_hunt_all() {
    const float dt = kSimDt;

    std::uint8_t weakKind = 0;
    for (std::size_t k = 0; k < kMobKindCount; ++k)
        if (kMobTable[k].dmg > 0 && kMobTable[k].meleeReachMm > 0) {
            weakKind = static_cast<std::uint8_t>(k);
            break;
        }
    CHECK(kMobTable[weakKind].dmg > 0);
    const std::int16_t kFrailHp = 30;

    {
        std::uint32_t licensed = 0;
        for (std::uint32_t id = 1; id <= 6000u; ++id)
            if (mob_hunts_npcs(id, 500u)) ++licensed;
        // 6000/kHuntShare is the expectation. A hash is not a shuffle, so this is a
        // band — but one tight enough that a gate stuck open or shut fails it.
        const std::uint32_t want = 6000u / kHuntShare;
        CHECK(licensed > want / 2u);
        CHECK(licensed < want * 2u);

        std::uint32_t probe = 0;
        std::uint64_t start = 0;
        for (std::uint32_t id = 1; id < 400u && probe == 0; ++id) {
            bool prev = mob_hunts_npcs(id, 0);
            for (std::uint64_t t = 1; t < kHuntEpochTicks * 64u; ++t) {
                const bool now = mob_hunts_npcs(id, t);
                if (now && !prev) { probe = id; start = t; break; }
                prev = now;
            }
        }
        CHECK(probe != 0);
        std::uint64_t run = 0;
        while (run < kHuntEpochTicks * 16u && mob_hunts_npcs(probe, start + run))
            ++run;
        // Whole windows, never a fragment: the licence is a function of the epoch
        // alone, so a run beginning on a boundary can only be a multiple of one.
        CHECK(run % kHuntEpochTicks == 0u);
        CHECK(run >= kHuntEpochTicks);              // covers the 13.8 s time-to-kill
        CHECK(run < kHuntEpochTicks * 16u);         // and it really does expire
    }

    {
        LevelStack stack;
        LayerId layer = stack.push_layer();
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        bus.set_logging(true);

        const NpcId victimId = pool.spawn();
        pool.hp(victimId) = kFrailHp;
        pool.max_hp(victimId) = kFrailHp;
        pool.faction(victimId) = static_cast<std::uint16_t>(Faction::Citizens);
        const std::uint32_t aliveBefore = pool.alive();

        Entity body = reg.create();
        Transform bt;
        bt.pos = vec3{40.0f, 40.0f, 4.0f};
        bt.layer = layer;
        reg.emplace<Transform>(body, bt);
        reg.emplace<NpcRef>(body, NpcRef{victimId});

        Entity mob = reg.create();
        reg.emplace<Transform>(mob, bt);            // same cell: unmissable
        reg.emplace<MobRef>(mob, MobRef{weakKind, 1, 100, 100});
        reg.emplace<Acting>(mob, Acting{});

        // Entity ids come from the registry, so the licensed and unlicensed ticks are
        // FOUND rather than chosen.
        const std::uint32_t mobKey =
            static_cast<std::uint32_t>(entt::to_integral(mob));
        std::uint64_t hunting = 0;
        while (hunting < kHuntEpochTicks * 4096u && !mob_hunts_npcs(mobKey, hunting))
            ++hunting;
        std::uint64_t quiet = 0;
        while (quiet < kHuntEpochTicks * 4096u && mob_hunts_npcs(mobKey, quiet))
            ++quiet;
        CHECK(mob_hunts_npcs(mobKey, hunting));
        CHECK(!mob_hunts_npcs(mobKey, quiet));

        for (int i = 0; i < 600; ++i)
            mob_attack_step(reg, stack.layer(layer).grid(), pool, bus, layer, dt,
                            quiet);
        CHECK(pool.hp(victimId) == kFrailHp);

        // Licensed: the fight runs, and it finishes inside one window.
        std::uint32_t swings = 0;
        std::uint64_t t = hunting;
        while (t < hunting + kHuntEpochTicks && pool.hp(victimId) > 0) {
            swings += mob_attack_step(reg, stack.layer(layer).grid(), pool, bus,
                                      layer, dt, t);
            ++t;
        }
        CHECK(swings > 0);                          // monsters DO kill residents
        CHECK(pool.hp(victimId) == 0);
        CHECK(t < hunting + kHuntEpochTicks);

        CHECK(reg.valid(body));
        CHECK(reg.all_of<Dead>(body));
        CHECK(pool.alive(victimId));
        CHECK(pool.alive() == aliveBefore);

        const std::size_t logBefore = bus.log().size();
        CHECK(finalize_deaths(reg, stack, pool, bus, t) == 1);
        // ...and only now. NpcPool::kill was reached, the slot was NOT reclaimed, and
        // exactly one NpcDied names the victim and the killer.
        CHECK(reg.all_of<Corpse>(body));
        CHECK(!pool.alive(victimId));
        CHECK(pool.valid(victimId));                // an id stays valid forever
        CHECK(pool.alive() == aliveBefore - 1u);
        std::uint32_t died = 0;
        for (std::size_t i = logBefore; i < bus.log().size(); ++i) {
            if (bus.log()[i].type != EventType::NpcDied) continue;
            ++died;
            CHECK(bus.log()[i].a == victimId);
            CHECK(bus.log()[i].b == 0xFFu);         // a body, not a mob kind
            CHECK(bus.log()[i].c ==
                  static_cast<std::uint32_t>(entt::to_integral(mob)));
        }
        CHECK(died == 1);
    }

    {
        LevelStack stack;
        LayerId layer = stack.push_layer();

        auto damage_taken = [&](Faction f) -> std::int16_t {
            Registry reg;
            NpcPool pool;
            pool.init();
            EventBus bus;
            bus.init();
            const NpcId id = pool.spawn();
            pool.hp(id) = 30000;              // unkillable on purpose: this measures
            pool.max_hp(id) = 30000;          // damage taken, not survival
            pool.faction(id) = static_cast<std::uint16_t>(f);

            Entity b = reg.create();
            Transform bt;
            bt.pos = vec3{60.0f, 60.0f, 4.0f};
            bt.layer = layer;
            reg.emplace<Transform>(b, bt);
            reg.emplace<NpcRef>(b, NpcRef{id});

            Entity mob = reg.create();
            reg.emplace<Transform>(mob, bt);
            reg.emplace<MobRef>(mob, MobRef{weakKind, 1, 100, 100});
            reg.emplace<Acting>(mob, Acting{});

            const std::uint32_t key =
                static_cast<std::uint32_t>(entt::to_integral(mob));
            std::uint64_t t0 = 0;
            while (t0 < kHuntEpochTicks * 4096u && !mob_hunts_npcs(key, t0)) ++t0;
            for (std::uint64_t t = t0; t < t0 + kHuntEpochTicks; ++t)
                mob_attack_step(reg, stack.layer(layer).grid(), pool, bus, layer, dt,
                                t);
            return static_cast<std::int16_t>(30000 - pool.hp(id));
        };

        CHECK(damage_taken(Faction::Citizens) > 0);
        CHECK(damage_taken(Faction::Cultists) == 0);   // the one society left alone
        CHECK(damage_taken(Faction::Liquidators) > 0);
        CHECK(damage_taken(Faction::Scientists) > 0);
        CHECK(damage_taken(Faction::Wild) > 0);        // -60 is past the -50 boundary

        {
            Registry reg;
            NpcPool pool;
            pool.init();
            const NpcId cul = pool.spawn();
            pool.hp(cul) = 100;
            pool.max_hp(cul) = 100;
            pool.faction(cul) = static_cast<std::uint16_t>(Faction::Cultists);
            Entity b = reg.create();
            Transform bt;
            bt.pos = vec3{60.0f, 60.0f, 4.0f};
            bt.layer = layer;
            reg.emplace<Transform>(b, bt);
            reg.emplace<NpcRef>(b, NpcRef{cul});

            CHECK(nearest_prey(reg, pool, layer, bt.pos, kHuntRadius).e ==
                  entt::null);
            pool.faction(cul) = static_cast<std::uint16_t>(Faction::Citizens);
            CHECK(nearest_prey(reg, pool, layer, bt.pos, kHuntRadius).e == b);
            // The radius is real, not decorative.
            const vec3 away{bt.pos.x + kHuntRadius + 1.0f, bt.pos.y, bt.pos.z};
            CHECK(nearest_prey(reg, pool, layer, away, kHuntRadius).e == entt::null);
            // And a body already scheduled to die is not worth a window.
            reg.emplace<Dead>(b, Dead{entt::null, 0});
            CHECK(nearest_prey(reg, pool, layer, bt.pos, kHuntRadius).e ==
                  entt::null);
        }
    }

    // ---- 4. The player is still attacked normally, and still outranks the crowd
    {
        LevelStack stack;
        LayerId layer = stack.push_layer();
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();

        const NpcId me = pool.spawn();
        pool.hp(me) = 30000;
        pool.max_hp(me) = 30000;
        pool.faction(me) = static_cast<std::uint16_t>(Faction::Citizens);
        pool.set_player(me, true);
        const NpcId local = pool.spawn();
        pool.hp(local) = 30000;
        pool.max_hp(local) = 30000;
        pool.faction(local) = static_cast<std::uint16_t>(Faction::Citizens);

        Transform at;
        at.pos = vec3{80.0f, 80.0f, 4.0f};
        at.layer = layer;

        Entity player = reg.create();
        reg.emplace<Transform>(player, at);
        reg.emplace<NpcRef>(player, NpcRef{me});
        reg.emplace<CameraTag>(player, CameraTag{});

        Entity neighbour = reg.create();
        reg.emplace<Transform>(neighbour, at);       // the same cell as the player
        reg.emplace<NpcRef>(neighbour, NpcRef{local});

        Entity mob = reg.create();
        reg.emplace<Transform>(mob, at);
        reg.emplace<MobRef>(mob, MobRef{weakKind, 1, 100, 100});
        reg.emplace<Acting>(mob, Acting{});

        const std::uint32_t key = static_cast<std::uint32_t>(entt::to_integral(mob));
        std::uint64_t quiet = 0;
        while (quiet < kHuntEpochTicks * 4096u && mob_hunts_npcs(key, quiet)) ++quiet;
        std::uint64_t hunting = 0;
        while (hunting < kHuntEpochTicks * 4096u && !mob_hunts_npcs(key, hunting))
            ++hunting;

        for (int i = 0; i < 600; ++i)
            mob_attack_step(reg, stack.layer(layer).grid(), pool, bus, layer, dt,
                            quiet);
        CHECK(pool.hp(me) < 30000);
        CHECK(pool.hp(local) == 30000);

        // Licensed, with both bodies in the same cell: the player STILL wins, because
        // it is inside kHuntRadius ([hunt.h] rule 1).
        const std::int16_t playerBefore = pool.hp(me);
        const std::int16_t neighbourBefore = pool.hp(local);
        for (int i = 0; i < 600; ++i)
            mob_attack_step(reg, stack.layer(layer).grid(), pool, bus, layer, dt,
                            hunting);
        CHECK(pool.hp(me) < playerBefore);
        CHECK(pool.hp(local) == neighbourBefore);
    }

    {
        LevelStack stack;
        LayerId layer = stack.push_layer();
        FloorSpec spec = floor_spec(FloorKind::Padic);
        spec.population = 420;
        spec.factionMix[0] = 7; spec.factionMix[1] = 1; spec.factionMix[2] = 1;
        spec.factionMix[3] = 0; spec.factionMix[4] = 1;
        spec.hostility = 0.05f;
        spec.minAge = 1;
        spec.maxAge = 90;
        generate_floor(stack.layer(layer), 15, spec, 4242u);

        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();

        CHECK(seed_floor_from_spec(pool, 15, spec, 77u) != kInvalidNpc);
        // Комнаты геометрии (15, строка стенда, 4242u) в reg.ctx — и толпа, и
        // паки селятся по одним и тем же объявленным зонам.
        FloorRooms& huntRooms = reg.ctx().emplace<FloorRooms>();
        rooms_declare(huntRooms, 15, spec, 4242u);
        std::uint32_t residents = 0, exempt = 0;
        {
            // Шов воплощения — общий со стримером ([game/settle.h]).
            Settlement settle;
            settle_begin(settle, stack.layer(layer), huntRooms);
            for (NpcId id = 0; id < pool.count(); ++id) {
                if (!pool.alive(id)) continue;
                CHECK(embody_settled(reg, pool, id, layer, settle, 4242u) !=
                      entt::null);
                ++residents;
                if (!mob_hostile_to(pool, id)) ++exempt;
            }
        }
        const std::uint32_t mobs = spawn_floor_mobs(
            reg, stack.layer(layer), 15, danger_for_hostility(spec.hostility),
            layer, 31u, /*tick=*/0, kHuntScenarioHeads);

        ClearanceField huntOracle;
        huntOracle.build(stack.layer(layer).grid());
        ZoneNav huntZones;
        bake_zone_nav(reg.ctx().get<FloorRooms>(), huntOracle, kBodyClearanceSub,
                      stack.layer(layer).gravity().regime, huntZones);
        CHECK(huntZones.built());
        wander_init(reg, layer);

        // The scenario is pinned. If the floor stops being 420-vs-600 the survivor
        // number stops meaning what it says.
        CHECK(residents == 420);
        CHECK(exempt > 20u && exempt < 80u);   // the {7,1,1,0,1} mix, ~1 in 10 Cultist
        CHECK(mobs > 500u && mobs < 700u);

        const std::uint64_t kMinute = 60u * static_cast<std::uint64_t>(kSimHz);
        const std::uint64_t kTenMinutes = 10u * kMinute;
        const std::uint32_t startAlive = pool.alive();
        std::uint32_t deaths = 0;
        std::uint64_t guideLed = 0;
        std::uint32_t guideBogus = 0, guideUnresolved = 0;
        std::vector<Entity> walkers;
        std::vector<vec3> walkStart;
        for (auto e : reg.view<const WanderTarget, const Transform>()) {
            if (reg.get<const Transform>(e).layer != layer) continue;
            walkers.push_back(e);
            walkStart.push_back(reg.get<const Transform>(e).pos);
        }
        CHECK(!walkers.empty());
        std::uint32_t perMinute[10] = {};
        std::uint64_t hunterSum = 0;
        std::uint32_t hunterSamples = 0;
        std::uint32_t peakHunters = 0;

        for (std::uint64_t t = 0; t < kTenMinutes; ++t) {
            wander_step(reg, stack.layer(layer).grid(), pool, huntZones, layer, t);
            const GuideTick g = guide_step(reg, huntZones, layer, t, nullptr, nullptr);
            guideLed += g.led;
            guideBogus += g.bogus;
            guideUnresolved += g.unresolved;
            physics_step(reg, stack, dt);
            mob_attack_step(reg, stack.layer(layer).grid(), pool, bus, layer, dt, t);
            projectile_step(reg, pool, bus, stack, layer, dt, t);
            const std::uint32_t d = finalize_deaths(reg, stack, pool, bus, t);
            deaths += d;
            perMinute[static_cast<std::size_t>(t / kMinute)] += d;
            bus.clear();

            if (t % (5u * static_cast<std::uint64_t>(kSimHz)) == 0u) {
                std::uint32_t h = 0;
                for (auto m : reg.view<const MobRef>())
                    if (mob_hunts_npcs(
                            static_cast<std::uint32_t>(entt::to_integral(m)), t))
                        ++h;
                hunterSum += h;
                ++hunterSamples;
                if (h > peakHunters) peakHunters = h;
            }
        }

        const std::uint32_t survivors = pool.alive();
        const double meanHunters =
            static_cast<double>(hunterSum) /
            static_cast<double>(hunterSamples ? hunterSamples : 1u);
        std::printf("  hunt: 10 min, floor 15, %u residents (%u Cultist-exempt) vs "
                    "%u monsters L3 -> %u survivors, %u dead (%.1f%%)\n",
                    residents, exempt, mobs, survivors, deaths,
                    100.0 * static_cast<double>(deaths) /
                        static_cast<double>(residents));
        std::printf("  hunt: deaths per minute:");
        for (int m = 0; m < 10; ++m)
            std::printf(" %u", perMinute[static_cast<std::size_t>(m)]);
        std::printf("\n  hunt: licensed hunters mean %.1f peak %u of %u (1 in %u); "
                    "prey pair-tests/tick ~%.0f\n",
                    meanHunters, peakHunters, mobs, kHuntShare,
                    meanHunters * static_cast<double>(survivors));

        std::size_t walkSeen = 0, walkMoved = 0;
        float walkMax = 0.0f;
        for (std::size_t i = 0; i < walkers.size(); ++i) {
            if (!reg.valid(walkers[i]) || !reg.all_of<Transform>(walkers[i]))
                continue;
            ++walkSeen;
            const vec3& p = reg.get<const Transform>(walkers[i]).pos;
            const float dx = wrap_delta_f(walkStart[i].x, p.x, kWorldExtent);
            const float dy = wrap_delta_f(walkStart[i].y, p.y, kWorldExtent);
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d > 1.0f) ++walkMoved;
            if (d > walkMax) walkMax = d;
        }
        std::printf("  hunt: ведение — %llu записей скорости за прогон; "
                    "сдвинулось %zu из %zu тел, дальше всех %.1f м\n",
                    static_cast<unsigned long long>(guideLed), walkMoved,
                    walkSeen, static_cast<double>(walkMax));
        CHECK(guideBogus == 0u);
        CHECK(guideUnresolved == 0u);
        CHECK(guideLed > 0u);
        CHECK(walkSeen > 0u);
        CHECK(walkMoved > 0u);
        CHECK(walkMax > 4.0f);

        CHECK(deaths >= startAlive - survivors);
        CHECK(pool.count() == residents);       // and no slot was ever reclaimed

        CHECK(deaths >= 1u);                    // corpses really are produced
        CHECK(survivors >= 380u);               // the crowd survives the spread
        CHECK(survivors <= 420u);
        CHECK(survivors * 2u > residents);
        std::uint32_t firstHalf = 0, secondHalf = 0;
        for (int m = 0; m < 5; ++m) firstHalf += perMinute[static_cast<std::size_t>(m)];
        for (int m = 5; m < 10; ++m) secondHalf += perMinute[static_cast<std::size_t>(m)];
        CHECK(secondHalf < firstHalf * 3u + 20u);
    }
}
