#include "core/math.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "sim/rigid.h"
#include "world/level_stack.h"
#include "world/materials.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

static float corpse_joint_gap(const Registry& reg, const JointLink& jl) {
    const vec3 pa = reg.get<Transform>(jl.a).pos +
                    quat_rotate(reg.get<Transform>(jl.a).q, jl.anchorA);
    const vec3 pb = reg.get<Transform>(jl.b).pos +
                    quat_rotate(reg.get<Transform>(jl.b).q, jl.anchorB);
    return length(wrap_delta3(pa, pb, kWorldExtent)) - jl.restLen;
}

static void test_corpse_pile_reaches_sleep() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    constexpr int kCorpses = 16;
    constexpr int kSide = 4; // 4×4
    constexpr float kStep = 1.5f; // м, меньше габарита лежащего трупа
    // Пол шире решётки: крайний труп, упавший мимо, мерил бы свободное
    // падение вместо сна (поймано прогоном стенда — maxV 38 м/с).
    for (int y = 0; y < 14; ++y)
        for (int x = 0; x < 14; ++x)
            put_cell(w.grid(), w.get_or_create_sub_material(), x, y, 4, material_row("concrete"));

    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    const vec3 half{0.4f, 0.4f, 0.9f};
    for (int i = 0; i < kCorpses; ++i) {
        const int ix = i % kSide, iy = i / kSide;
        Entity root = reg.create();
        reg.emplace<Transform>(
            root, Transform{vec3{6.0f * kCellSize + float(ix) * kStep,
                                 6.0f * kCellSize + float(iy) * kStep,
                                 floorTop + 0.9f + float(i % 3) * 0.05f},
                            g});
        // Мёртвый падает не из стойки: остаток шага. Без него куча
        // складывается идеально симметрично — стенд стал бы удобнее игры.
        reg.emplace<Velocity>(
            root, Velocity{vec3{0.3f * float((i % 5) - 2),
                                0.3f * float((i % 3) - 1), 0.0f}});
        reg.emplace<AABB>(root, AABB{half});
        reg.emplace<Renderable>(root, Renderable{vec3{0.3f, 0.25f, 0.25f}});
        game::spawn_form_segments(reg, root, game::FormId::Humanoid, half,
                                  70.0f, game::kFleshRestitution,
                                  game::kFleshFriction,
                                  steer_frame_of(&w.gravity()),
                                  vec3{1.0f, 0.0f, 0.0f});
    }

    Entity agent = reg.create();
    reg.emplace<Transform>(
        agent, Transform{vec3{2.0f * kCellSize, 2.0f * kCellSize,
                              floorTop + 0.9f},
                         g});
    reg.emplace<Velocity>(agent, Velocity{vec3{1.0f, 0.0f, 0.0f}});
    reg.emplace<AABB>(agent, AABB{vec3{0.4f, 0.4f, 0.9f}});
    reg.emplace<GravityAffected>(agent);

    const std::uint32_t parts = game::form_def(game::FormId::Humanoid).count;
    const std::uint32_t expectBodies = parts * kCorpses;
    for (int i = 0; i < 20 * kSimHz; ++i) {
        rigid_body_step(reg, stack, kSimDt);
        std::uint32_t asleepNow = 0;
        for (auto e : reg.view<RigidBody>())
            if (reg.get<RigidBody>(e).asleep) ++asleepNow;
        if (asleepNow == expectBodies) break;
    }

    std::uint32_t bodies = 0, asleep = 0;
    for (auto e : reg.view<RigidBody>()) {
        ++bodies;
        if (reg.get<RigidBody>(e).asleep) ++asleep;
    }
    float maxAbsC = 0.0f;
    std::uint32_t linkCount = 0;
    for (auto le : reg.view<JointLink>()) {
        const JointLink& jl = reg.get<JointLink>(le);
        ++linkCount;
        if (jl.a == entt::null || jl.b == entt::null) continue;
        maxAbsC = std::max(maxAbsC, std::fabs(corpse_joint_gap(reg, jl)));
    }
    if (asleep != bodies)
        std::printf("[§64] куча НЕ уснула: спит %u из %u, суставов %u, "
                    "максимальная ошибка сустава %.5f м\n",
                    asleep, bodies, linkCount,
                    static_cast<double>(maxAbsC));
    CHECK(bodies == expectBodies);       // 16 трупов × части формы
    CHECK(linkCount == (parts - 1u) * kCorpses); // сустав на каждую не-корневую часть
    CHECK(asleep == bodies);

    rigid_body_step(reg, stack, kSimDt);
    const RigidStats& rs = reg.ctx().get<RigidStats>();
    if (rs.linksSolved != 0u)
        std::printf("[§64] спящая куча решает суставы: %u решений при %u "
                    "спящих телах\n", rs.linksSolved, asleep);
    CHECK(rs.linksSolved == 0u);
}

void test_props_game_all() {
    test_corpse_pile_reaches_sleep();
}
