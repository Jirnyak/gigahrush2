#include "sim/presence.h"
#include "sim/rigid.h"

namespace ragdoll_bubble_test {

struct ChainScene {
    static constexpr int kSeg = 4;
    LevelStack stack;
    Registry reg;
    LayerId layer = 0;
    float floorTop = 0.0f;
    Entity seg[kSeg]{};
    Entity link[kSeg - 1]{};
};

inline void build_chain_scene(ChainScene& s, float cx, float cy) {
    s.layer = s.stack.push_layer();
    World& w = s.stack.layer(s.layer);
    // Пол шире цепи во все стороны: тело, уехавшее за край, падало бы вечно и
    // пин «уснуло на полу» ловил бы геометрию сцены, а не закон.
    const int gx = static_cast<int>(cx / kCellSize);
    const int gy = static_cast<int>(cy / kCellSize);
    for (int y = gy - 6; y <= gy + 6; ++y)
        for (int x = gx - 6; x <= gx + 6; ++x)
            w.grid().fill_cell(wrap_macro(x), wrap_macro(y), 4, 1);
    s.floorTop = 5.0f * kCellSize;

    const float radius = 0.15f;
    const float mass = 7800.0f * (4.0f / 3.0f) * 3.14159265f * radius *
                       radius * radius;
    Entity prev = entt::null;
    for (int i = 0; i < ChainScene::kSeg; ++i) {
        RigidBody rb;
        rb.radius = radius;
        rb.invMass = 1.0f / mass;
        rb.invInertia = 1.0f / (0.4f * mass * radius * radius);
        rb.restitution = 0.35f;
        rb.friction = 0.6f;
        const Entity e = s.reg.create();
        s.reg.emplace<Transform>(
            e, Transform{vec3{cx + 0.5f * static_cast<float>(i) * kCellSize,
                              cy + 0.03f * static_cast<float>(i),
                              s.floorTop + 0.6f},
                         s.layer});
        s.reg.emplace<Velocity>(e);
        s.reg.emplace<RigidBody>(e, rb);
        s.seg[i] = e;
        if (i > 0) {
            const Entity le = s.reg.create();
            JointLink jl;
            jl.a = e;
            jl.b = prev;
            jl.restLen = 3.0f * radius;
            jl.rope = true;
            s.reg.emplace<JointLink>(le, jl);
            s.link[i - 1] = le;
        }
        prev = e;
    }
}

inline std::uint64_t bubble_digest(const Registry& reg, float posQuantum,
                                   float* maxPosOut, const Registry* ref) {
    std::uint64_t h = 1469598103934665603ull;
    auto fold = [&h](std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (i * 8)) & 0xFFull;
            h *= 1099511628211ull;
        }
    };
    auto q = [posQuantum](float v) {
        return static_cast<std::int64_t>(std::floor(v / posQuantum + 0.5f));
    };
    auto view = reg.view<const Transform, const RigidBody>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        const RigidBody& rb = view.get<const RigidBody>(e);
        fold(static_cast<std::uint64_t>(static_cast<std::uint32_t>(e)));
        fold(static_cast<std::uint64_t>(q(tr.pos.x)));
        fold(static_cast<std::uint64_t>(q(tr.pos.y)));
        fold(static_cast<std::uint64_t>(q(tr.pos.z)));
        fold(static_cast<std::uint64_t>(
            static_cast<std::int64_t>(std::floor(rb.q.x * 1000.0f + 0.5f))));
        fold(static_cast<std::uint64_t>(
            static_cast<std::int64_t>(std::floor(rb.q.y * 1000.0f + 0.5f))));
        fold(static_cast<std::uint64_t>(
            static_cast<std::int64_t>(std::floor(rb.q.z * 1000.0f + 0.5f))));
        fold(static_cast<std::uint64_t>(
            static_cast<std::int64_t>(std::floor(rb.q.w * 1000.0f + 0.5f))));
        if (maxPosOut && ref && ref->valid(e) && ref->all_of<Transform>(e)) {
            const vec3 d = wrap_delta3(ref->get<const Transform>(e).pos,
                                       tr.pos, kWorldExtent);
            const float dist = length(d);
            if (dist > *maxPosOut) *maxPosOut = dist;
        }
    }
    return h;
}

static void test_no_observer_no_bubble() {
    presence_reset(); // центров ноль
    ChainScene s;
    build_chain_scene(s, 20.0f * kCellSize, 20.0f * kCellSize);
    // 8 секунд: падение ~0.35 с, оседание, порог сна 0.26 с с контактом, порог
    // застывания — те же 32 тика тишины. Времени хватает обоим с запасом.
    for (int i = 0; i < 8 * kSimHz; ++i)
        rigid_body_step(s.reg, s.stack, kSimDt);
    CHECK(presence_center_count() == 0);
    for (int i = 0; i < ChainScene::kSeg; ++i) {
        const RigidBody& rb = s.reg.get<RigidBody>(s.seg[i]);
        CHECK(!rb.suspended); // НИЧЕГО не застыло — смотреть некому
        CHECK(rb.asleep);     // штатный сон при этом работает как до F1
    }
    const RigidStats* rs = s.reg.ctx().find<RigidStats>();
    CHECK(rs != nullptr);
    if (rs) {
        CHECK(rs->suspended == 0);
        CHECK(rs->chains == 0); // решатель даже не строил бины корней
    }
}

static void test_suspend_freezes_pose_bit_exact() {
    presence_reset();
    ChainScene s;
    // Цепь в 100 м от наблюдателя: это БОЛЬШЕ полного радиуса 64 м, поэтому
    // наружу её выносит УРОВЕНЬ, а не ранг — пин не зависит от N.
    build_chain_scene(s, 20.0f * kCellSize, 20.0f * kCellSize);
    const vec3 centre{20.0f * kCellSize + 100.0f, 20.0f * kCellSize,
                      s.floorTop + 1.6f};
    presence_set_centers(&centre, 1);
    CHECK(presence_center_count() == 1);
    CHECK(wrap_dist(centre, s.reg.get<Transform>(s.seg[0]).pos,
                    kWorldExtent) > kPresenceFullRadius);

    // Оседание + стаж тишины. 8 с с запасом: 32 тика = 0.26 с.
    for (int i = 0; i < 8 * kSimHz; ++i)
        rigid_body_step(s.reg, s.stack, kSimDt);

    std::uint32_t nSusp = 0;
    for (int i = 0; i < ChainScene::kSeg; ++i)
        if (s.reg.get<RigidBody>(s.seg[i]).suspended) ++nSusp;
    CHECK(nSusp == ChainScene::kSeg); // ВСЯ цепь, посегментно и разом

    vec3 pos0[ChainScene::kSeg];
    quat rot0[ChainScene::kSeg];
    for (int i = 0; i < ChainScene::kSeg; ++i) {
        pos0[i] = s.reg.get<Transform>(s.seg[i]).pos;
        rot0[i] = s.reg.get<RigidBody>(s.seg[i]).q;
    }

    const RigidStats* before = s.reg.ctx().find<RigidStats>();
    const std::uint32_t linksSolvedBefore =
        before ? before->linksSolved : 0xFFFFFFFFu;

    // Ещё 10 секунд мира без наблюдателя рядом.
    for (int i = 0; i < 10 * kSimHz; ++i)
        rigid_body_step(s.reg, s.stack, kSimDt);

    for (int i = 0; i < ChainScene::kSeg; ++i) {
        const Transform& tr = s.reg.get<Transform>(s.seg[i]);
        const RigidBody& rb = s.reg.get<RigidBody>(s.seg[i]);
        CHECK(rb.suspended);
        CHECK(tr.pos.x == pos0[i].x);
        CHECK(tr.pos.y == pos0[i].y);
        CHECK(tr.pos.z == pos0[i].z);
        CHECK(rb.q.x == rot0[i].x);
        CHECK(rb.q.y == rot0[i].y);
        CHECK(rb.q.z == rot0[i].z);
        CHECK(rb.q.w == rot0[i].w);
        CHECK(s.reg.valid(s.seg[i]));
        CHECK((s.reg.all_of<RigidBody, Transform, Velocity>(s.seg[i])));
    }
    for (int i = 0; i < ChainScene::kSeg - 1; ++i) {
        CHECK(s.reg.valid(s.link[i]));
        CHECK(s.reg.all_of<JointLink>(s.link[i]));
    }
    const RigidStats* after = s.reg.ctx().find<RigidStats>();
    CHECK(after != nullptr);
    if (after) {
        CHECK(after->linksSolved == 0);
        CHECK(after->suspended == ChainScene::kSeg);
        CHECK(after->chainsInBubble == 0);
        CHECK(after->chains == 1); // одна цепь из четырёх тел
    }
    CHECK(linksSolvedBefore != 0xFFFFFFFFu); // прибор вообще писался
}

static void test_bubble_commutation_bounded() {
    constexpr int kSettleTicks = 8 * kSimHz;   // оседание + стаж тишины
    constexpr int kWindowTicks = 4 * kSimHz;   // окно сравнения, 500 тиков
    // ГРАНИЦА РАСХОЖДЕНИЯ ВЫВЕДЕНА: kSleepV × kSimDt × kWindowTicks =
    // 0.05 м/с × 0.008 с × 500 = 0.2 м.
    const float kBound = 0.05f * (1.0f / static_cast<float>(kSimHz)) *
                         static_cast<float>(kWindowTicks);
    constexpr float kDigestQuantum = 0.25f;

    ChainScene inf, real_;
    std::uint64_t dig[2] = {0, 0};
    float maxDelta = 0.0f;

    const vec3 centre{20.0f * kCellSize + 100.0f, 20.0f * kCellSize,
                      5.0f * kCellSize + 1.6f};
    {
        presence_reset();
        presence_set_centers(&centre, 1);
        presence_force_infinite(true);
        build_chain_scene(inf, 20.0f * kCellSize, 20.0f * kCellSize);
        for (int i = 0; i < kSettleTicks + kWindowTicks; ++i)
            rigid_body_step(inf.reg, inf.stack, kSimDt);
        for (int i = 0; i < ChainScene::kSeg; ++i)
            CHECK(!inf.reg.get<RigidBody>(inf.seg[i]).suspended);
        presence_force_infinite(false);
        dig[0] = bubble_digest(inf.reg, kDigestQuantum, nullptr, nullptr);
    }

    // Прогон Б — НАСТОЯЩИЙ радиус: цепь в 100 м, то есть за пределами 64 м.
    {
        presence_reset();
        presence_set_centers(&centre, 1);
        build_chain_scene(real_, 20.0f * kCellSize, 20.0f * kCellSize);
        for (int i = 0; i < kSettleTicks; ++i)
            rigid_body_step(real_.reg, real_.stack, kSimDt);
        std::uint32_t nSusp = 0;
        for (int i = 0; i < ChainScene::kSeg; ++i)
            if (real_.reg.get<RigidBody>(real_.seg[i]).suspended) ++nSusp;
        CHECK(nSusp == ChainScene::kSeg); // тест ДОШЁЛ туда, куда думал
        for (int i = 0; i < kWindowTicks; ++i)
            rigid_body_step(real_.reg, real_.stack, kSimDt);
        dig[1] = bubble_digest(real_.reg, kDigestQuantum, &maxDelta, &inf.reg);
    }

    std::printf("[bubble] коммутация: ∞ %016llx vs R=%.0f м %016llx (квант "
                "%.2f м) | макс расхождение %.6f м при границе %.6f м "
                "(kSleepV × dt × %d тиков)%s\n",
                static_cast<unsigned long long>(dig[0]),
                static_cast<double>(kPresenceFullRadius),
                static_cast<unsigned long long>(dig[1]),
                static_cast<double>(kDigestQuantum),
                static_cast<double>(maxDelta), static_cast<double>(kBound),
                static_cast<int>(kWindowTicks),
                dig[0] == dig[1] ? "" : "  [дайджесты разошлись — смотри "
                                        "расхождение в метрах, не в хеше]");

    CHECK(maxDelta <= kBound);
    for (int i = 0; i < ChainScene::kSeg; ++i) {
        CHECK(inf.reg.get<RigidBody>(inf.seg[i]).asleep);
        CHECK(!inf.reg.get<RigidBody>(inf.seg[i]).suspended);
        CHECK(real_.reg.get<RigidBody>(real_.seg[i]).suspended);
    }
}

static void test_suspended_owes_the_world() {
    {
        presence_reset();
        ChainScene s;
        build_chain_scene(s, 20.0f * kCellSize, 20.0f * kCellSize);
        const vec3 centre{20.0f * kCellSize + 100.0f, 20.0f * kCellSize,
                          s.floorTop + 1.6f};
        presence_set_centers(&centre, 1);
        for (int i = 0; i < 8 * kSimHz; ++i)
            rigid_body_step(s.reg, s.stack, kSimDt);
        CHECK(s.reg.get<RigidBody>(s.seg[0]).suspended);
        const Transform& tr = s.reg.get<Transform>(s.seg[0]);
        const std::uint32_t cell = static_cast<std::uint32_t>(macro_index(
            wrap_macro(cell_coord(tr.pos.x)), wrap_macro(cell_coord(tr.pos.y)),
            wrap_macro(cell_coord(tr.pos.z))));
        const std::uint32_t woken =
            rigid_wake_dirty_cells(s.reg, s.layer, &cell, 1);
        CHECK(woken >= 1);
        CHECK(!s.reg.get<RigidBody>(s.seg[0]).suspended);
        CHECK(!s.reg.get<RigidBody>(s.seg[0]).asleep);
        CHECK(s.reg.get<RigidBody>(s.seg[0]).quietTicks == 0);
    }

    {
        presence_reset();
        ChainScene s;
        build_chain_scene(s, 20.0f * kCellSize, 20.0f * kCellSize);
        const vec3 centre{20.0f * kCellSize + 100.0f, 20.0f * kCellSize,
                          s.floorTop + 1.6f};
        presence_set_centers(&centre, 1);
        for (int i = 0; i < 8 * kSimHz; ++i)
            rigid_body_step(s.reg, s.stack, kSimDt);
        CHECK(s.reg.get<RigidBody>(s.seg[0]).suspended);
        const vec3 corpse = s.reg.get<Transform>(s.seg[0]).pos;
        const Entity ag = s.reg.create();
        s.reg.emplace<Transform>(
            ag, Transform{vec3{corpse.x - 0.4f, corpse.y, corpse.z + 0.5f},
                          s.layer});
        s.reg.emplace<Velocity>(ag, Velocity{vec3{1.5f, 0.0f, 0.0f}});
        s.reg.emplace<AABB>(ag, AABB{vec3{0.4f, 0.4f, 0.9f}});
        s.reg.emplace<GravityAffected>(ag);
        bool unsuspended = false;
        for (int i = 0; i < 16 && !unsuspended; ++i) {
            rigid_body_step(s.reg, s.stack, kSimDt);
            for (int k = 0; k < ChainScene::kSeg; ++k)
                if (!s.reg.get<RigidBody>(s.seg[k]).suspended)
                    unsuspended = true;
        }
        CHECK(unsuspended); // ходячий ДОСТАЛ застывшее тело
        for (int i = 0; i < 8; ++i)
            rigid_body_step(s.reg, s.stack, kSimDt);
        std::uint32_t stillSusp = 0;
        for (int k = 0; k < ChainScene::kSeg; ++k)
            if (s.reg.get<RigidBody>(s.seg[k]).suspended) ++stillSusp;
        CHECK(stillSusp == 0);
        const RigidStats* rs = s.reg.ctx().find<RigidStats>();
        CHECK(rs != nullptr);
        if (rs) CHECK(rs->agents >= 1); // агент вообще попал в набор
    }

    // (в) ЗАПИСЬ СКОРОСТИ ИЗВНЕ. Взрыв в другом конце этажа — событие МИРА.
    {
        presence_reset();
        ChainScene s;
        build_chain_scene(s, 20.0f * kCellSize, 20.0f * kCellSize);
        const vec3 centre{20.0f * kCellSize + 100.0f, 20.0f * kCellSize,
                          s.floorTop + 1.6f};
        presence_set_centers(&centre, 1);
        for (int i = 0; i < 8 * kSimHz; ++i)
            rigid_body_step(s.reg, s.stack, kSimDt);
        CHECK(s.reg.get<RigidBody>(s.seg[2]).suspended);
        // Порог — kWakeV = 2 × kSleepV = 0.1 м/с; берём заметно выше, как
        // взрыв, а не как шум записи.
        s.reg.get<Velocity>(s.seg[2]).v = vec3{3.0f, 0.0f, 1.0f};
        rigid_body_step(s.reg, s.stack, kSimDt);
        CHECK(!s.reg.get<RigidBody>(s.seg[2]).suspended);
        const RigidStats* rs = s.reg.ctx().find<RigidStats>();
        CHECK(rs != nullptr);
        if (rs) CHECK(rs->unsuspExtern >= 1);
    }
}

static void test_revive_is_instant_suspend_is_not() {
    presence_reset();
    ChainScene s;
    build_chain_scene(s, 20.0f * kCellSize, 20.0f * kCellSize);
    const vec3 far_{20.0f * kCellSize + 100.0f, 20.0f * kCellSize,
                    s.floorTop + 1.6f};
    const vec3 near_{20.0f * kCellSize + 2.0f, 20.0f * kCellSize,
                     s.floorTop + 1.6f};
    presence_set_centers(&far_, 1);
    for (int i = 0; i < 8 * kSimHz; ++i)
        rigid_body_step(s.reg, s.stack, kSimDt);
    CHECK(s.reg.get<RigidBody>(s.seg[0]).suspended);
    CHECK(s.reg.get<RigidBody>(s.seg[0]).quietTicks >= 32);

    // Наблюдатель подошёл — ОДИН тик, и вся цепь в решателе.
    presence_set_centers(&near_, 1);
    rigid_body_step(s.reg, s.stack, kSimDt);
    for (int i = 0; i < ChainScene::kSeg; ++i) {
        CHECK(!s.reg.get<RigidBody>(s.seg[i]).suspended);
        CHECK(s.reg.get<RigidBody>(s.seg[i]).quietTicks < 32);
    }
    const RigidStats* rs = s.reg.ctx().find<RigidStats>();
    CHECK(rs != nullptr);
    if (rs) {
        CHECK(rs->unsuspBubble >= static_cast<std::uint32_t>(ChainScene::kSeg));
        CHECK(rs->chainsInBubble == 1);
        CHECK(rs->suspended == 0);
    }

    presence_set_centers(&far_, 1);
    rigid_body_step(s.reg, s.stack, kSimDt);
    CHECK(!s.reg.get<RigidBody>(s.seg[0]).suspended);
    for (int i = 0; i < 2 * kSimHz; ++i)
        rigid_body_step(s.reg, s.stack, kSimDt);
    CHECK(s.reg.get<RigidBody>(s.seg[0]).suspended);
    presence_reset();
}

static void test_debris_settled_bubble() {
    constexpr int kSettleTicks = 8 * kSimHz;
    constexpr int kWindowTicks = 4 * kSimHz;

    auto make_loose_scene = [](LevelStack& stack, Registry& reg, LayerId& layer,
                               float cx, float cy, float dropHeight,
                               std::vector<Entity>& outBodies) {
        layer = stack.push_layer();
        World& w = stack.layer(layer);
        const int gx = static_cast<int>(cx / kCellSize);
        const int gy = static_cast<int>(cy / kCellSize);
        for (int y = gy - 6; y <= gy + 6; ++y)
            for (int x = gx - 6; x <= gx + 6; ++x)
                w.grid().fill_cell(wrap_macro(x), wrap_macro(y), 4, 1);
        const float floorTop = 5.0f * kCellSize;

        for (int i = 0; i < 4; ++i) {
            const Entity e = reg.create();
            reg.emplace<Transform>(
                e, Transform{vec3{cx + static_cast<float>(i) * 1.2f, cy,
                                  floorTop + dropHeight},
                             layer});
            reg.emplace<Velocity>(e);
            if (i % 2 == 0) {
                rigid_attach_sphere(reg, e, 0.25f, 25.0f, 0.1f, 0.7f);
            } else {
                rigid_attach_box(reg, e, vec3{0.25f, 0.25f, 0.20f}, 30.0f, 0.1f,
                                 0.8f);
            }
            outBodies.push_back(e);
        }
        return floorTop;
    };

    const float bx = 20.0f * kCellSize;
    const float by = 20.0f * kCellSize;
    const vec3 farCentre{bx + 100.0f, by, 5.0f * kCellSize + 1.6f};
    const vec3 nearCentre{bx + 2.0f, by, 5.0f * kCellSize + 1.6f};

    // (а)+(б)+(г): летящий не замерзает, осевший замерзает, несомый не замерзает.
    {
        presence_reset();
        LevelStack stack;
        Registry reg;
        LayerId layer = 0;
        std::vector<Entity> bodies;
        make_loose_scene(stack, reg, layer, bx, by, 3.0f, bodies);
        presence_set_centers(&farCentre, 1);

        // В свободном полёте (10 тиков < kSuspendQuietTicks): не застыл никто.
        for (int t = 0; t < 10; ++t) rigid_body_step(reg, stack, kSimDt);
        for (Entity e : bodies) {
            const RigidBody& rb = reg.get<RigidBody>(e);
            CHECK(rb.chain == 0u);
            CHECK(rb.quietTicks < 32);
            CHECK(!rb.suspended);
        }

        // Осели и набрали тишину -> застыли, зарегистрировано >= 2 потребителей.
        for (int t = 0; t < kSettleTicks; ++t)
            rigid_body_step(reg, stack, kSimDt);
        CHECK(presence_consumer_count() >= 2u);
        vec3 pos0[4];
        quat rot0[4];
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const RigidBody& rb = reg.get<RigidBody>(bodies[i]);
            CHECK(rb.asleep);
            CHECK(rb.suspended);
            pos0[i] = reg.get<Transform>(bodies[i]).pos;
            rot0[i] = rb.q;
        }

        // Ещё 4 секунды вне пузыря — позы бит-в-бит.
        for (int t = 0; t < kWindowTicks; ++t)
            rigid_body_step(reg, stack, kSimDt);
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const Transform& tr = reg.get<Transform>(bodies[i]);
            const RigidBody& rb = reg.get<RigidBody>(bodies[i]);
            CHECK(rb.suspended);
            CHECK(tr.pos.x == pos0[i].x && tr.pos.y == pos0[i].y &&
                  tr.pos.z == pos0[i].z);
            CHECK(rb.q.x == rot0[i].x && rb.q.y == rot0[i].y &&
                  rb.q.z == rot0[i].z && rb.q.w == rot0[i].w);
        }

        // Несомое тело (CarriedBy) не застывает, даже далеко от наблюдателя.
        const Entity carrier = reg.create();
        reg.emplace<Transform>(carrier, Transform{vec3{bx, by, 15.0f}, layer});
        reg.emplace<CarriedBy>(bodies[0], CarriedBy{carrier, vec3{0, 0, 0}, 0});
        rigid_body_step(reg, stack, kSimDt);
        CHECK(!reg.get<RigidBody>(bodies[0]).suspended);
        CHECK(reg.get<RigidBody>(bodies[1]).suspended);
        reg.remove<CarriedBy>(bodies[0]);

        // Наблюдатель подошёл — застывшие ожили мгновенно.
        presence_set_centers(&nearCentre, 1);
        rigid_body_step(reg, stack, kSimDt);
        for (Entity e : bodies) {
            CHECK(!reg.get<RigidBody>(e).suspended);
            CHECK(reg.get<RigidBody>(e).quietTicks < 32);
        }

        // Повторно ушёл и осел, затем наблюдатель исчез (0 центров) -> оттаяли.
        presence_set_centers(&farCentre, 1);
        for (int t = 0; t < kSettleTicks; ++t)
            rigid_body_step(reg, stack, kSimDt);
        CHECK(reg.get<RigidBody>(bodies[1]).suspended);
        presence_set_centers(nullptr, 0);
        rigid_body_step(reg, stack, kSimDt);
        for (Entity e : bodies) CHECK(!reg.get<RigidBody>(e).suspended);
    }

    // (в) КЛАСС 1 КОММУТАЦИЯ БИТ-В-БИТ: R = ∞ vs R = 64 м.
    {
        LevelStack infStack, realStack;
        Registry infReg, realReg;
        LayerId infLayer = 0, realLayer = 0;
        std::vector<Entity> infBodies, realBodies;

        presence_reset();
        presence_set_centers(&farCentre, 1);
        presence_force_infinite(true);
        make_loose_scene(infStack, infReg, infLayer, bx, by, 0.6f, infBodies);
        for (int t = 0; t < kSettleTicks + kWindowTicks; ++t)
            rigid_body_step(infReg, infStack, kSimDt);
        for (Entity e : infBodies) {
            CHECK(infReg.get<RigidBody>(e).asleep);
            CHECK(!infReg.get<RigidBody>(e).suspended);
        }
        presence_force_infinite(false);
        const std::uint64_t digInf =
            bubble_digest(infReg, 0.001f, nullptr, nullptr);

        presence_reset();
        presence_set_centers(&farCentre, 1);
        make_loose_scene(realStack, realReg, realLayer, bx, by, 0.6f, realBodies);
        for (int t = 0; t < kSettleTicks; ++t)
            rigid_body_step(realReg, realStack, kSimDt);
        for (Entity e : realBodies)
            CHECK(realReg.get<RigidBody>(e).suspended);
        for (int t = 0; t < kWindowTicks; ++t)
            rigid_body_step(realReg, realStack, kSimDt);
        float maxDelta = 0.0f;
        const std::uint64_t digReal =
            bubble_digest(realReg, 0.001f, &maxDelta, &infReg);

        std::printf("[debris-bubble] класс 1 коммутация: ∞ %016llx vs R=%.0f м "
                    "%016llx | макс расхождение %.6f м\n",
                    static_cast<unsigned long long>(digInf),
                    static_cast<double>(kPresenceFullRadius),
                    static_cast<unsigned long long>(digReal),
                    static_cast<double>(maxDelta));
        CHECK(digInf == digReal);
        CHECK(maxDelta == 0.0f);
    }

    // (г) Несомое неподвижное тело (CarriedBy) вне пузыря 40 тиков НЕ копит
    //     quietTicks и после отпускания продолжает падение (!suspended).
    {
        presence_reset();
        LevelStack stack;
        Registry reg;
        LayerId layer = 0;
        std::vector<Entity> bodies;
        make_loose_scene(stack, reg, layer, bx, by, 4.0f, bodies);
        presence_set_centers(&farCentre, 1);

        const Entity carrier = reg.create();
        reg.emplace<Transform>(
            carrier, Transform{vec3{bx, by, 5.0f * kCellSize + 4.0f}, layer});
        const Entity held = bodies[0];
        reg.emplace<CarriedBy>(held, CarriedBy{carrier, vec3{0.0f, 0.0f, 0.0f}});

        for (int t = 0; t < 48; ++t) rigid_body_step(reg, stack, kSimDt);
        CHECK(!reg.get<RigidBody>(held).suspended);
        CHECK(reg.get<RigidBody>(held).quietTicks == 0);

        reg.remove<CarriedBy>(held);
        const float zBeforeDrop = reg.get<Transform>(held).pos.z;
        for (int t = 0; t < 24; ++t) rigid_body_step(reg, stack, kSimDt);
        CHECK(!reg.get<RigidBody>(held).suspended);
        CHECK(reg.get<Transform>(held).pos.z < zBeforeDrop - 0.05f);
    }

    presence_reset();
}

} // namespace ragdoll_bubble_test

static void test_ragdoll_bubble_all() {
    ragdoll_bubble_test::test_no_observer_no_bubble();
    ragdoll_bubble_test::test_suspend_freezes_pose_bit_exact();
    ragdoll_bubble_test::test_bubble_commutation_bounded();
    ragdoll_bubble_test::test_suspended_owes_the_world();
    ragdoll_bubble_test::test_revive_is_instant_suspend_is_not();
    ragdoll_bubble_test::test_debris_settled_bubble();
    std::printf("[ragdoll-bubble] нет наблюдателя — нет пузыря, поза бит-в-бит, "
                "коммутация в границе, долги карва/агента/взрыва, возврат "
                "мгновенный, дебрис F2 (класс 1)\n");
}
