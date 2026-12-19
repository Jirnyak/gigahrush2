#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/rpg.h"
#include "world/gravity.h"

namespace {

static void test_knockback_all_gravity_regimes() {
    const giga::GravityRegime regimes[] = {
        giga::GravityRegime::NegZ, giga::GravityRegime::PosZ,
        giga::GravityRegime::NegY, giga::GravityRegime::PosY,
        giga::GravityRegime::NegX, giga::GravityRegime::PosX,
    };

    for (giga::GravityRegime r : regimes) {
        giga::CellStep d = giga::regime_down(r);
        const giga::vec3 gVec{
            static_cast<float>(d.x) * 9.81f,
            static_cast<float>(d.y) * 9.81f,
            static_cast<float>(d.z) * 9.81f
        };

        giga::GravityField gf;
        gf.regime = r;
        gf.global = gVec;

        giga::Registry reg;
        giga::game::NpcPool pool;
        pool.init();

        // Source at (10, 10, 10), Target at (12, 13, 15) — arbitrary non-axis-aligned vector
        giga::Entity src = reg.create();
        reg.emplace<giga::Transform>(src, giga::vec3{10.0f, 10.0f, 10.0f}, giga::LayerId{0});

        giga::Entity tgt = reg.create();
        reg.emplace<giga::Transform>(tgt, giga::vec3{12.0f, 13.0f, 15.0f}, giga::LayerId{0});
        reg.emplace<giga::Velocity>(tgt, giga::vec3{0.0f, 0.0f, 0.0f});

        const giga::game::NpcId id = pool.spawn();
        pool.hp(id) = 100;
        giga::game::RpgStats rs;
        for (std::uint8_t& a : rs.attr) a = 0;
        rs.psi = giga::game::max_psi(rs);
        pool.rpg(id) = rs;
        reg.emplace<giga::game::NpcRef>(tgt, id);

        // Apply physical damage with gravity field
        giga::game::apply_damage(reg, pool, tgt, 20, giga::game::DamageChannel::Kinetic,
                                 src, nullptr, nullptr, &gf);

        const giga::Velocity& v = reg.get<giga::Velocity>(tgt);
        // Knockback velocity must be non-zero (hit applied)
        const float speedSq = v.v.x * v.v.x + v.v.y * v.v.y + v.v.z * v.v.z;
        CHECK(speedSq > 0.001f);

        // The dot product with the gravity vector must be strictly zero (perpendicular).
        const float dotWithG = v.v.x * gVec.x + v.v.y * gVec.y + v.v.z * gVec.z;
        CHECK(std::fabs(dotWithG) < 1e-4f);

        // Under NegZ/PosZ: vertical component v.z must be 0
        if (r == giga::GravityRegime::NegZ || r == giga::GravityRegime::PosZ) {
            CHECK(std::fabs(v.v.z) < 1e-5f);
        }
        // Under NegX/PosX: lateral component v.x must be 0
        if (r == giga::GravityRegime::NegX || r == giga::GravityRegime::PosX) {
            CHECK(std::fabs(v.v.x) < 1e-5f);
        }
        // Under NegY/PosY: lateral component v.y must be 0
        if (r == giga::GravityRegime::NegY || r == giga::GravityRegime::PosY) {
            CHECK(std::fabs(v.v.y) < 1e-5f);
        }
    }
}

static void test_gravity_regimes_all() {
    test_knockback_all_gravity_regimes();
}

} // namespace
