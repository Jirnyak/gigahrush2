#include "core/tick.h"
#include "game/combat.h"
#include "game/event_bus.h"
#include "game/hunt.h"

namespace eventsweb {

// The one authored web row, and the row index the whole web half depends on.
constexpr std::size_t kWebRow = static_cast<std::size_t>(MobKind::Paupsina);

Entity place_mob(Registry& reg, LayerId layer, MobKind kind, const vec3& at,
                 float metres) {
    Entity e = reg.create();
    Transform t;
    t.pos = vec3{at.x + metres, at.y, at.z};
    t.layer = layer;
    reg.emplace<Transform>(e, t);
    reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(kind), 1, 500, 500});
    reg.emplace<Acting>(e, Acting{});
    return e;
}

// Run attack passes until something is in flight, or give up. Returns the shot.
Entity fire_once(Registry& reg, const MacroGrid& grid, NpcPool& pool, EventBus& bus,
                 LayerId layer, int maxPasses) {
    for (int i = 0; i < maxPasses; ++i) {
        mob_attack_step(reg, grid, pool, bus, layer, kSimDt,
                        static_cast<std::uint64_t>(i));
        for (auto e : reg.view<const Projectile>()) return e;
    }
    return entt::null;
}

float flat_speed(Registry& reg, Entity e) {
    const Velocity& v = reg.get<const Velocity>(e);
    return std::sqrt(v.v.x * v.v.x + v.v.y * v.v.y);
}

} // namespace eventsweb


static void test_prop_detached_event() {
    EventBus bus;
    bus.init();

    CHECK(bus.publish(EventType::PropDetached, 10u, 20u, 30u, /*tick=*/42u));
    CHECK(bus.cycle_count(EventType::PropDetached) == 1u);
    CHECK(bus.events()[0].a == 10u && bus.events()[0].b == 20u &&
          bus.events()[0].c == 30u);
    CHECK(bus.events()[0].tick == 42u);
}

static void test_eventsweb_all() {
    LevelStack deathStack;
    deathStack.push_layer();
    test_prop_detached_event();
    using namespace eventsweb;

    {
        EventBus bus;
        bus.init();
        CHECK(!bus.logging());
        bus.set_logging(true);
        bus.publish(EventType::ItemTransferred, 1u, 2u, 3u, 1u);
        bus.clear();
        bus.publish(EventType::ItemTransferred, 4u, 5u, 6u, 2u);
        CHECK(bus.size() == 1);          // the ring lost the first
        CHECK(bus.log().size() == 2);    // the log did not
        bus.clear_log();
        CHECK(bus.log().empty());
    }

    {
        NpcPool pool;
        pool.init();
        Registry reg;
        EventBus bus;
        bus.init();

        Entity mob = reg.create();
        reg.emplace<Transform>(mob, Transform{vec3{4.0f, 4.0f, 4.0f}, LayerId{0}});
        reg.emplace<MobRef>(
            mob, MobRef{static_cast<std::uint8_t>(MobKind::Zombie), 1, 5, 5});
        const DamageResult r =
            apply_damage(reg, pool, mob, 99, DamageChannel::Kinetic, entt::null);
        CHECK(r.lethal);
        CHECK(finalize_deaths(reg, deathStack, pool, bus, 77u) == 1u);
        CHECK(bus.cycle_count(EventType::NpcDied) == 1);
        CHECK(bus.events()[0].b == static_cast<std::uint32_t>(MobKind::Zombie));
        CHECK(bus.events()[0].tick == 77u);
    }

    {
        std::size_t webRows = 0, zeroDmg = 0;
        std::size_t webIx = kMobKindCount;
        for (std::size_t i = 0; i < kMobKindCount; ++i) {
            if (static_cast<ProjType>(kMobTable[i].projType) == ProjType::Web) {
                ++webRows;
                webIx = i;
            }
            if (kMobTable[i].dmg == 0) ++zeroDmg;
        }
        CHECK(webRows == 1);
        CHECK(zeroDmg == 1);
        CHECK(webIx == kWebRow);
        CHECK(kMobTable[kWebRow].dmg == 0);
        CHECK(kMobTable[kWebRow].shotRangeMm > 0);
        CHECK(has_flag(kMobTable[kWebRow].aiFlags, AiFlag::Ranged));

        const float minR =
            static_cast<float>(kMobTable[kWebRow].minRangeMm) * 0.001f;  // СИ
        CHECK(minR > kHuntRadius);
    }

    {
        NpcPool pool;
        pool.init();
        Registry reg;
        EventBus bus;
        bus.init();
        LevelStack stack;
        LayerId layer = stack.push_layer();

        NpcId pid = pool.spawn();
        pool.hp(pid) = 30000;
        pool.max_hp(pid) = 30000;
        Entity player = embody_as_player(reg, pool, pid, layer);
        const vec3 ppos = reg.get<Transform>(player).pos;
        const float base = kRunSpeedMps;
        const float cap = base * kWebSlowScale;

        // 10 m: inside the 23 m shot range and outside the 6.8 m dead zone.
        place_mob(reg, layer, MobKind::Paupsina, ppos, 10.0f);
        Entity shot = fire_once(reg, stack.layer(layer).grid(), pool, bus, layer, 400);
        // Before the damage gate was fixed this was entt::null forever: dmg == 0
        // meant `mob_attack_step` never even looked at the kind.
        CHECK(shot != entt::null);
        if (shot != entt::null) {
            const Projectile& p = reg.get<const Projectile>(shot);
            CHECK(p.proj == static_cast<std::uint8_t>(ProjType::Web));
            CHECK(p.dmg == 0);        // control, not damage
            const Renderable& rr = reg.get<const Renderable>(shot);
            CHECK(!(rr.color.x == 1.00f && rr.color.y == 0.95f));
            CHECK(p.hitStatus == kMobHitStatus[static_cast<std::size_t>(MobKind::Paupsina)]);
            CHECK(p.hitStatus != kNoHitStatus);
        }

        // Fly it into the player. HP must NOT move (dmg 0) and the slow must land.
        const std::int16_t hp0 = pool.hp(pid);
        StatusSet ps{};
        bool webbed = false;
        for (int i = 0; i < 400 && !webbed; ++i) {
            projectile_step(reg, pool, bus, stack, layer, kSimDt,
                            600u + static_cast<std::uint64_t>(i), &ps, player);
            webbed = slow_scale(reg, player) < 1.0f;
        }
        CHECK(webbed);
        // ...и статус строки (`web`: корневое окно) лёг на носителя камеры.
        CHECK(status_any_active(ps));
        CHECK(status_is_rooted(ps));
        CHECK(pool.hp(pid) == hp0);           // a web does not chew health
        CHECK(std::fabs(slow_scale(reg, player) - kWebSlowScale) < 0.001f);
        CHECK(reg.get<const Slowed>(player).ttlMs == kWebSlowMs);
        CHECK(std::fabs(reg.get<const Slowed>(player).maxSpeed - cap) < 0.001f);

        // MEASURED: the same input velocity comes out at the cap.
        reg.get<Velocity>(player).v = vec3{base, 0.0f, 0.0f};
        CHECK(std::fabs(flat_speed(reg, player) - base) < 0.001f);
        CHECK(slow_step(reg, layer, kSimDt) == 1u);
        CHECK(std::fabs(flat_speed(reg, player) - cap) < 0.01f);
        const float spitter =
            static_cast<float>(kMobTable[kWebRow].speedMmps) * 0.001f;
        CHECK(base > spitter);
        CHECK(flat_speed(reg, player) < spitter);

        reg.get<Velocity>(player).v = vec3{base, 0.0f, 0.0f};
        for (int i = 0; i < 8; ++i) slow_step(reg, layer, kSimDt);
        CHECK(std::fabs(flat_speed(reg, player) - cap) < 0.01f);
        CHECK(flat_speed(reg, player) > base * 0.1f);   // a multiply would fail here

        // Vertical is untouched: a slow is not reduced gravity.
        reg.get<Velocity>(player).v = vec3{base, 0.0f, -9.0f};
        slow_step(reg, layer, kSimDt);
        CHECK(reg.get<const Velocity>(player).v.z == -9.0f);

        // A body already under the cap is left alone rather than dragged down.
        reg.get<Velocity>(player).v = vec3{cap * 0.5f, 0.0f, 0.0f};
        slow_step(reg, layer, kSimDt);
        CHECK(std::fabs(flat_speed(reg, player) - cap * 0.5f) < 0.001f);

        // Another layer enforces nothing — but the clock still runs, so two seconds
        // of web is two seconds of wall clock even if you ride an elevator.
        const std::uint16_t before = reg.get<const Slowed>(player).ttlMs;
        CHECK(slow_step(reg, static_cast<LayerId>(99), kSimDt) == 0u);
        CHECK(reg.get<const Slowed>(player).ttlMs < before);

        // And it ENDS. 2500 ms at the exact 8 ms step is 313 ticks; 400 is slack.
        for (int i = 0; i < 400; ++i) slow_step(reg, layer, kSimDt);
        CHECK(slow_scale(reg, player) == 1.0f);
        CHECK(slow_step(reg, layer, kSimDt) == 0u);
        CHECK(reg.all_of<Slowed>(player));
        reg.get<Velocity>(player).v = vec3{base, 0.0f, 0.0f};
        slow_step(reg, layer, kSimDt);
        CHECK(std::fabs(flat_speed(reg, player) - base) < 0.001f);   // free again
    }

    {
        NpcPool pool;
        pool.init();
        Registry reg;
        EventBus bus;
        bus.init();
        LevelStack stack;
        LayerId layer = stack.push_layer();

        NpcId pid = pool.spawn();
        pool.hp(pid) = 30000;
        pool.max_hp(pid) = 30000;
        Entity player = embody_as_player(reg, pool, pid, layer);
        const vec3 ppos = reg.get<Transform>(player).pos;
        const float base = kRunSpeedMps;

        // An Eye: ranged, Bullet, 12 m is inside its band — the same geometry
        // test_ranged_windup_and_deadzone already proves connects.
        CHECK(static_cast<ProjType>(
                  kMobTable[static_cast<std::size_t>(MobKind::Eye)].projType) ==
              ProjType::Bullet);
        place_mob(reg, layer, MobKind::Eye, ppos, 12.0f);
        Entity shot = fire_once(reg, stack.layer(layer).grid(), pool, bus, layer, 400);
        CHECK(shot != entt::null);
        if (shot != entt::null)
            CHECK(reg.get<const Projectile>(shot).proj ==
                  static_cast<std::uint8_t>(ProjType::Bullet));

        const std::int16_t hp0 = pool.hp(pid);
        for (int i = 0; i < 400 && pool.hp(pid) == hp0; ++i)
            projectile_step(reg, pool, bus, stack, layer, kSimDt,
                            600u + static_cast<std::uint64_t>(i));
        CHECK(pool.hp(pid) < hp0);                  // it connected, and it hurt
        CHECK(!reg.all_of<Slowed>(player));         // and it did NOT slow
        CHECK(slow_scale(reg, player) == 1.0f);
        reg.get<Velocity>(player).v = vec3{base, 0.0f, 0.0f};
        CHECK(slow_step(reg, layer, kSimDt) == 0u);
        CHECK(std::fabs(flat_speed(reg, player) - base) < 0.001f);
    }

    {
        NpcPool pool;
        pool.init();
        Registry reg;
        LevelStack stack;
        LayerId layer = stack.push_layer();

        NpcId pid = pool.spawn();
        pool.hp(pid) = 100;
        pool.max_hp(pid) = 100;
        Entity me = embody_as_player(reg, pool, pid, layer);
        const float base = kRunSpeedMps;

        // Not a slow.
        CHECK(!apply_slow(reg, me, 1.0f, kWebSlowMs));
        CHECK(!apply_slow(reg, me, 1.5f, kWebSlowMs));
        CHECK(!apply_slow(reg, me, kWebSlowScale, 0));
        CHECK(!apply_slow(reg, entt::null, kWebSlowScale, kWebSlowMs));
        CHECK(!reg.all_of<Slowed>(me));

        CHECK(apply_slow(reg, me, kWebSlowScale, kWebSlowMs));
        const float once = reg.get<const Slowed>(me).maxSpeed;
        CHECK(std::fabs(once - base * kWebSlowScale) < 0.001f);
        CHECK(apply_slow(reg, me, kWebSlowScale, kWebSlowMs));
        CHECK(reg.get<const Slowed>(me).maxSpeed == once);

        // A stronger cap wins; a shorter duration does not shorten the effect.
        CHECK(apply_slow(reg, me, 0.20f, 500));
        CHECK(reg.get<const Slowed>(me).maxSpeed < once);
        CHECK(reg.get<const Slowed>(me).ttlMs == kWebSlowMs);
        // And a weaker one does not undo it.
        CHECK(apply_slow(reg, me, 0.90f, 500));
        CHECK(std::fabs(reg.get<const Slowed>(me).maxSpeed - base * 0.20f) < 0.001f);

        // A monster's cap comes off its table row, not off a Controller it lacks.
        Entity mob = place_mob(reg, layer, MobKind::Paupsina, vec3{0, 0, 0}, 4.0f);
        reg.emplace<Velocity>(mob);
        CHECK(apply_slow(reg, mob, kWebSlowScale, kWebSlowMs));
        const float mobBase =
            static_cast<float>(kMobTable[kWebRow].speedMmps) * 0.001f;
        CHECK(std::fabs(reg.get<const Slowed>(mob).maxSpeed -
                        mobBase * kWebSlowScale) < 0.001f);
        CHECK(std::fabs(slow_scale(reg, mob) - kWebSlowScale) < 0.001f);

        // An IMMOBILE monster has no speed to take away, and is refused rather than
        // given a zero cap that would read as "slowed" forever on a HUD.
        Entity plant = place_mob(reg, layer, MobKind::Borshchevik, vec3{0, 0, 0}, 6.0f);
        reg.emplace<Velocity>(plant);
        CHECK(kMobTable[static_cast<std::size_t>(MobKind::Borshchevik)].speedMmps == 0);
        CHECK(!apply_slow(reg, plant, kWebSlowScale, kWebSlowMs));

        NpcId rid = pool.spawn();
        pool.hp(rid) = 100;
        pool.max_hp(rid) = 100;
        Entity res = embody(reg, pool, rid, layer);
        CHECK(!reg.all_of<Controller>(res));
        CHECK(!reg.all_of<MobRef>(res));
        CHECK(!apply_slow(reg, res, kWebSlowScale, kWebSlowMs));
        CHECK(slow_scale(reg, res) == 1.0f);
    }
}
