#include <algorithm>

#include "game/body_pose.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/npc_pool.h"
#include "game/save.h"
#include "world/level_stack.h"

namespace saveload_test {

static void corpse_keeps_its_height_across_a_revisit() {
    LevelStack deathStack;
    deathStack.push_layer();
    giga::Registry reg;
    giga::game::NpcPool pool;
    pool.init();
    giga::game::EventBus bus;
    bus.init();
    const giga::game::NpcId id = pool.spawn();
    pool.hp(id) = 10;
    const giga::Entity body = giga::game::embody(reg, pool, id, 0);
    const giga::vec3 living = reg.get<giga::AABB>(body).half;
    giga::game::apply_damage(reg, pool, body, 50,
                             giga::game::DamageChannel::Kinetic, entt::null);
    CHECK(giga::game::finalize_deaths(reg, deathStack, pool, bus, 7u) == 1u);

    // Рост трупа — размах его частей по вертикали сразу после сборки (до
    // физики): от низа самой низкой части до верха самой высокой.
    auto corpse_span = [](giga::Registry& r) {
        giga::Entity root = entt::null;
        for (auto e : r.view<const giga::game::Corpse>()) root = e;
        float lo = 1e9f, hi = -1e9f;
        auto take = [&](giga::Entity e) {
            const float z = r.get<const giga::Transform>(e).pos.z;
            const float h = r.get<const giga::AABB>(e).half.z;
            lo = std::min(lo, z - h);
            hi = std::max(hi, z + h);
        };
        take(root);
        for (auto e : r.view<const giga::game::BodySegment,
                             const giga::Transform, const giga::AABB>())
            if (r.get<const giga::game::BodySegment>(e).root == root) take(e);
        return hi - lo;
    };
    const float spanDeath = corpse_span(reg);
    CHECK(spanDeath > 1.5f * living.z); // тело, а не таз
    CHECK(reg.view<const giga::game::Corpse>().size() == 1u);
    for (auto e : reg.view<const giga::game::Corpse>()) {
        const giga::vec3 bh = reg.get<const giga::game::Corpse>(e).bodyHalf;
        CHECK(bh.x == living.x && bh.y == living.y && bh.z == living.z);
    }

    // Уход с этажа и возвращение: запись несёт силуэт ЖИВОГО...
    giga::game::FloorEntityState ents;
    giga::game::gather_floor_entities(reg, 0, 0, ents);
    CHECK(ents.corpses.size() == 1u);
    if (ents.corpses.empty()) return;
    const giga::vec3 rh = ents.corpses[0].half;
    CHECK(rh.x == living.x && rh.y == living.y && rh.z == living.z);

    // ...и пересборка даёт труп того же роста, бит-в-бит (та же сборка из
    // той же записи силуэта, позиция корня та же).
    CHECK(giga::game::spawn_corpse_records(
              reg, 0, 0, ents.corpses.data(), ents.corpses.size(),
              giga::steer_frame_of(&deathStack.layer(0).gravity())) == 1u);
    const float spanRevisit = corpse_span(reg);
    CHECK(spanRevisit == spanDeath);

    // Второй круг — неподвижная точка: запись после пересборки та же.
    giga::game::FloorEntityState again;
    giga::game::gather_floor_entities(reg, 0, 0, again);
    CHECK(again.corpses.size() == 1u);
    if (!again.corpses.empty()) {
        const giga::vec3 ah = again.corpses[0].half;
        CHECK(ah.x == rh.x && ah.y == rh.y && ah.z == rh.z);
    }
}

} // namespace saveload_test

static void test_saveload_all() {
    saveload_test::corpse_keeps_its_height_across_a_revisit();
}
