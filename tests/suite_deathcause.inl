#include <cstddef>
#include <cstdint>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/event_bus.h"
#include "game/impact.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/npc_pool.h"

static void test_deathcause_all() {
    LevelStack deathStack;
    deathStack.push_layer();
    using namespace giga;
    using namespace giga::game;

    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();

    const auto resident = [&](const vec3& at) {
        const NpcId id = pool.spawn();
        pool.hp(id) = 0;
        pool.max_hp(id) = 100;
        const Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{at, 0});
        reg.emplace<NpcRef>(e, NpcRef{id});
        return e;
    };
    const auto mob = [&](const vec3& at) {
        const Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{at, 0});
        const std::int16_t hp =
            static_cast<std::int16_t>(mob_def(MobKind::Zombie).hp);
        reg.emplace<MobRef>(
            e, MobRef{static_cast<std::uint8_t>(MobKind::Zombie), 1, hp, hp});
        return e;
    };
    const std::uint8_t kinetic =
        static_cast<std::uint8_t>(DamageChannel::Kinetic);
    const std::uint8_t attrition = static_cast<std::uint8_t>(kAttritionChannel);

    const Entity monster = mob(vec3{10, 10, 10});
    const Entity human = resident(vec3{12, 10, 10});
    reg.emplace<Controller>(human);
    const Entity brawler = resident(vec3{14, 10, 10});
    const Entity gone = reg.create();   // убийца, которого уже нет
    reg.destroy(gone);

    const Entity vNeeds = resident(vec3{20, 10, 10});
    const Entity vFall = resident(vec3{22, 10, 10});
    const Entity vMob = resident(vec3{24, 10, 10});
    const Entity vHuman = resident(vec3{26, 10, 10});
    const Entity vFeud = resident(vec3{28, 10, 10});
    const Entity vGone = resident(vec3{30, 10, 10});
    const Entity vSelf = resident(vec3{32, 10, 10});

    CHECK(death_cause(reg, vNeeds, Dead{entt::null, attrition}) ==
          DeathCause::Attrition);
    CHECK(death_cause(reg, vFall, Dead{kWorldActor, kinetic}) == DeathCause::World);
    CHECK(death_cause(reg, vSelf, Dead{vSelf, kinetic}) == DeathCause::Resident);
    CHECK(death_cause(reg, vMob, Dead{monster, kinetic}) == DeathCause::Monster);
    CHECK(death_cause(reg, vHuman, Dead{human, kinetic}) == DeathCause::Human);
    CHECK(death_cause(reg, vFeud, Dead{brawler, kinetic}) ==
          DeathCause::Resident);
    CHECK(death_cause(reg, vGone, Dead{gone, kinetic}) == DeathCause::Unknown);
    // ЧЕЛОВЕК СТАРШЕ ЖИТЕЛЯ: носитель камеры тоже несёт тождество жителя, и
    // переставленные проверки записали бы каждое убийство игрока на вражду.
    CHECK(reg.all_of<NpcRef>(human));
    // Строки таблицы — на своих местах (имя ищется индексом причины).
    for (std::size_t i = 0; i < kDeathCauseCount; ++i) {
        CHECK(kDeathCauseRows[i].cause == static_cast<DeathCause>(i));
        CHECK(kDeathCauseRows[i].name != nullptr);
    }

    reg.emplace<Dead>(vNeeds, Dead{entt::null, attrition});
    reg.emplace<Dead>(vFall, Dead{kWorldActor, kinetic});
    reg.emplace<Dead>(vMob, Dead{monster, kinetic});
    reg.emplace<Dead>(vFeud, Dead{brawler, kinetic});
    reg.emplace<Dead>(monster, Dead{human, kinetic});

    DeathCauses causes{};
    const std::uint32_t finalized =
        finalize_deaths(reg, deathStack, pool, bus, 7u, nullptr, &causes);
    CHECK(finalized == 5u);
    const auto at = [](DeathCause c) { return static_cast<std::size_t>(c); };
    CHECK(causes.resident[at(DeathCause::Attrition)] == 1u);
    CHECK(causes.resident[at(DeathCause::World)] == 1u);
    CHECK(causes.resident[at(DeathCause::Monster)] == 1u);   // пред-проход
    CHECK(causes.resident[at(DeathCause::Resident)] == 1u);
    CHECK(causes.resident[at(DeathCause::Human)] == 0u);
    CHECK(causes.resident[at(DeathCause::Unknown)] == 0u);
    CHECK(causes.mob[at(DeathCause::Human)] == 1u);          // монстр — свой счёт
    std::uint32_t mobTotal = 0, resTotal = 0;
    for (std::size_t i = 0; i < kDeathCauseCount; ++i) {
        mobTotal += causes.mob[i];
        resTotal += causes.resident[i];
    }
    CHECK(mobTotal == 1u);
    CHECK(resTotal == 4u);   // сумма счёта равна числу финализированных
    // Без счётчика дверь работает как прежде — параметр необязателен.
    CHECK(finalize_deaths(reg, deathStack, pool, bus, 8u) == 0u);
}

static void test_deathcause_world_actor() {
    using namespace giga;
    using namespace giga::game;
    LevelStack stack;
    stack.push_layer();
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();

    const NpcId id = pool.spawn();
    pool.hp(id) = 10;
    pool.max_hp(id) = 100;
    const Entity body = reg.create();
    reg.emplace<Transform>(body, Transform{vec3{10, 10, 10}, 0});
    reg.emplace<NpcRef>(body, NpcRef{id});
    reg.emplace<Mass>(body, Mass{70.0f});
    // 70 кг на 6.5 + 4 м/с: 0.05 * 70 * 16 / 2 = 28 > 10 HP — смерть.
    reg.emplace<Impact>(body, Impact{kImpactFreeSpeed + 4.0f});

    CHECK(impact_damage_step(reg, pool, nullptr) == 1u);
    CHECK(reg.all_of<Dead>(body));
    const bool byWorld = reg.all_of<Dead>(body) &&
                         reg.get<const Dead>(body).killer == kWorldActor;
    CHECK(byWorld);

    DeathCauses causes{};
    CHECK(finalize_deaths(reg, stack, pool, bus, 1u, nullptr, &causes) == 1u);
    CHECK(causes.resident[static_cast<std::size_t>(DeathCause::World)] == 1u);
    std::uint32_t selfDeeds = 0;
    for (std::size_t i = 0; i < bus.size(); ++i) {
        const Event& ev = bus.events()[i];
        if (ev.type == EventType::Deed &&
            ev.a == static_cast<std::uint32_t>(entt::to_integral(body)))
            ++selfDeeds;
    }
    CHECK(selfDeeds == 0u);
    std::fprintf(stderr, "[мир] падение: убийца %s, причина «%s», деяний «убил сам "
                 "себя» %u\n", byWorld ? "МИР" : "НЕ МИР",
                 kDeathCauseRows[static_cast<std::size_t>(DeathCause::World)].name,
                 selfDeeds);
}
