#include "core/tick.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/event_bus.h"

namespace eventsweb {

// The one authored web row, and the row index the whole web half depends on.
constexpr std::size_t kWebRow = static_cast<std::size_t>(MobKind::Paupsina);
inline std::span<const EffectId> web_fx() {
    return act_effects(mob_act(kMobTable[kWebRow], ActDelivery::Projectile));
}

Entity place_mob(Registry& reg, LayerId layer, MobKind kind, const vec3& at,
                 float metres, Entity foe) {
    Entity e = reg.create();
    Transform t;
    t.pos = vec3{at.x + metres, at.y, at.z};
    t.layer = layer;
    reg.emplace<Transform>(e, t);
    reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(kind), 1, 500, 500});
    reg.emplace<Senses>(e, Senses{.foe = foe});
    reg.emplace<Acting>(e, Acting{});
    return e;
}

// Run attack passes until something is in flight, or give up. Returns the shot.
Entity fire_once(Registry& reg, const MacroGrid& grid, NpcPool& pool, EventBus& bus,
                 LayerId layer, int maxPasses) {
    for (int i = 0; i < maxPasses; ++i) {
        mob_attack_step(reg, grid, pool, bus, layer, static_cast<std::uint64_t>(i));
        for (auto e : reg.view<const Projectile>()) return e;
    }
    return entt::null;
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
        for (std::size_t i = 0; i < kMobKindCount; ++i) {
            if (static_cast<ProjType>(kMobTable[i].projType) == ProjType::Web)
                ++webRows;
            if (kMobTable[i].dmg == 0) ++zeroDmg;
        }
        CHECK(webRows >= 1);
        CHECK(zeroDmg >= 1);
        CHECK(static_cast<ProjType>(kMobTable[kWebRow].projType) == ProjType::Web);
        CHECK(kMobTable[kWebRow].dmg == 0);
        CHECK(kMobTable[kWebRow].shotRangeMm > 0);
        CHECK(has_flag(kMobTable[kWebRow].aiFlags, AiFlag::Ranged));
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
        pool.rpg(pid) = neutral_rpg();
        Entity player = embody_as_player(reg, pool, pid, layer);
        const vec3 ppos = reg.get<Transform>(player).pos;
        const float base = kRunSpeedMps;

        place_mob(reg, layer, MobKind::Paupsina, ppos, 10.0f, player);
        Entity shot = fire_once(reg, stack.layer(layer).grid(), pool, bus, layer, 400);
        CHECK(shot != entt::null);
        if (shot != entt::null) {
            const Projectile& p = reg.get<const Projectile>(shot);
            CHECK(p.proj == static_cast<std::uint8_t>(ProjType::Web));
            CHECK(p.dmg == 0);        // control, not damage
            const Renderable& rr = reg.get<const Renderable>(shot);
            CHECK(!(rr.color.x == 1.00f && rr.color.y == 0.95f));
            CHECK(p.action == mob_act(kMobTable[kWebRow], ActDelivery::Projectile));
            CHECK(!act_effects(p.action).empty());
        }

        const std::int16_t hp0 = pool.hp(pid);
        bool webbed = false;
        std::uint64_t hitTick = 0;
        for (int i = 0; i < 400 && !webbed; ++i) {
            hitTick = 600u + static_cast<std::uint64_t>(i);
            projectile_step(reg, pool, bus, stack, layer, kSimDt, hitTick);
            webbed = body_quantity(reg, player, Quantity::Speed, hitTick) < 1.0f;
        }
        CHECK(webbed);
        CHECK(locked_now<MoveLock>(reg, player, hitTick));
        CHECK(pool.hp(pid) == hp0);           // a web does not chew health

        const float slowed =
            base * body_quantity(reg, player, Quantity::Speed, hitTick);
        const float spitter =
            static_cast<float>(kMobTable[kWebRow].speedMmps) * 0.001f;
        CHECK(base > spitter);
        CHECK(slowed < spitter);

        std::uint64_t end = 0;
        for (const EffectId id : web_fx())
            if (effect_until(reg.get<const EffectSlots>(player), id) > end)
                end = effect_until(reg.get<const EffectSlots>(player), id);
        CHECK(body_quantity(reg, player, Quantity::Speed, end - 1) < 1.0f);
        CHECK(body_quantity(reg, player, Quantity::Speed, end) == 1.0f);
        CHECK(!locked_now<MoveLock>(reg, player, end));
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
        pool.rpg(pid) = neutral_rpg();
        Entity player = embody_as_player(reg, pool, pid, layer);
        const vec3 ppos = reg.get<Transform>(player).pos;
        const float base = kRunSpeedMps;

        // An Eye: ranged, Bullet, 12 m is inside its band — the same geometry
        // test_ranged_windup_and_deadzone already proves connects.
        CHECK(static_cast<ProjType>(
                  kMobTable[static_cast<std::size_t>(MobKind::Eye)].projType) ==
              ProjType::Bullet);
        place_mob(reg, layer, MobKind::Eye, ppos, 12.0f, player);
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
        CHECK(!reg.all_of<EffectSlots>(player));    // and it did NOT slow
        CHECK(body_quantity(reg, player, Quantity::Speed, 1000u) == 1.0f);
        (void)base;
    }

    {
        NpcPool pool;
        pool.init();
        Registry reg;
        LevelStack stack;
        LayerId layer = stack.push_layer();

        NpcId pid = pool.spawn();
        pool.hp(pid) = 100;
        pool.rpg(pid) = neutral_rpg();
        Entity me = embody_as_player(reg, pool, pid, layer);
        const std::span<const EffectId> web = web_fx();
        EffectId slowRow = kNoEffect;
        for (const EffectId id : web)
            if (kEffectTable[id].op == EffectOp::Pct) slowRow = id;
        CHECK(slowRow != kNoEffect);

        CHECK(!effect_apply(reg, entt::null, slowRow, 10u));
        CHECK(!effect_apply(reg, me, static_cast<EffectId>(kEffectCount), 10u));
        CHECK(!reg.all_of<EffectSlots>(me));

        CHECK(effect_apply(reg, me, slowRow, 10u));
        const float once = body_quantity(reg, me, Quantity::Speed, 10u);
        CHECK(once < 1.0f);
        const std::uint64_t until = effect_until(reg.get<const EffectSlots>(me), slowRow);
        CHECK(effect_apply(reg, me, slowRow, 5u));
        CHECK(body_quantity(reg, me, Quantity::Speed, 10u) == once);
        CHECK(effect_until(reg.get<const EffectSlots>(me), slowRow) == until);

        Entity mob = place_mob(reg, layer, MobKind::Paupsina, vec3{0, 0, 0}, 4.0f, me);
        for (const EffectId id : web) CHECK(effect_apply(reg, mob, id, 10u));
        CHECK(body_quantity(reg, mob, Quantity::Speed, 10u) == once);
        CHECK(locked_now<MoveLock>(reg, mob, 10u));

        NpcId rid = pool.spawn();
        pool.hp(rid) = 100;
        pool.rpg(rid) = neutral_rpg();
        Entity res = embody(reg, pool, rid, layer);
        CHECK(!reg.all_of<Controller>(res));
        CHECK(!reg.all_of<MobRef>(res));
        for (const EffectId id : web) CHECK(effect_apply(reg, res, id, 10u));
        CHECK(body_quantity(reg, res, Quantity::Speed, 10u) == once);
        CHECK(locked_now<MoveLock>(reg, res, 10u));
    }
}
