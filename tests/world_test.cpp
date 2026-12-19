#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/math.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "world/destruct.h"
#include "world/level_stack.h"
#include "world/los.h"
#include "world/macro_grid.h"
#include "world/medium.h"
#include "world/floor_awaken.h"
#include "world/matter_stamp.h"
#include "world/subfield.h"
#include "world/world.h"

using namespace giga;

namespace {
int g_fails = 0;
int g_checks = 0;
}

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_fails;                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,       \
                         #cond);                                               \
        }                                                                      \
    } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

#include "suite_destruct.inl"
#include "suite_clearance.inl"
#include "suite_ragdoll_bubble.inl"

static void test_put_atom_verb() {
    World w;
    const std::size_t ci = macro_index(5, 5, 5);
    const SubMask& m = w.grid().masks()[ci];
    auto mat_at = [&](int sx, int sy, int sz) {
        const CellType* pg =
            w.subfields().get_or_create<CellType>(kSubMaterialName).page(ci);
        return pg ? pg[sub_bit(sx, sy, sz)] : w.grid().cell(5, 5, 5);
    };
    put_atom(w, 5, 5, 5, 1, 2, 3, material_row("concrete"));           // твердь
    CHECK(m.test(sub_bit(1, 2, 3)));
    CHECK(mat_at(1, 2, 3) == material_row("concrete"));
    put_atom(w, 5, 5, 5, 1, 2, 4, material_row("acid"));               // жидкость
    CHECK(!m.test(sub_bit(1, 2, 4)));
    CHECK(mat_at(1, 2, 4) == material_row("acid"));
    CHECK(mat_at(1, 2, 3) == material_row("concrete"));                // твердь не тронута
    put_atom(w, 5, 5, 5, 1, 2, 3, material_row("acid"));               // жидкость ПОВЕРХ тверди
    CHECK(!m.test(sub_bit(1, 2, 3)));                       // бит снят
    CHECK(mat_at(1, 2, 3) == material_row("acid"));
    put_atom(w, 5, 5, 5, 1, 2, 4, kCellAir);               // воздух пустит
    CHECK(!m.test(sub_bit(1, 2, 4)));
    CHECK(mat_at(1, 2, 4) == kCellAir);
    // Агрегат среды — обход рождения: кислота одним атомом.
    (void)floor_awaken(w);
    CHECK(medium_level_field(w).data()[ci] == 1u);
    std::printf("[put_atom] твердь — бит, жидкость поверх тверди — бит снят, "
                "агрегат после обхода рождения %u\n",
                static_cast<unsigned>(medium_level_field(w).data()[ci]));
}

static void test_unstick_from_solid() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) put_cell(w.grid(), w.get_or_create_sub_material(), x, y, 4, 1);   // пол
    for (int z = 5; z <= 8; ++z) put_cell(w.grid(), w.get_or_create_sub_material(), 12, 10, z, 1);      // стена
    for (int z = 4; z <= 8; ++z)                                         // монолит
        for (int y = 2; y <= 4; ++y)
            for (int x = 2; x <= 4; ++x) put_cell(w.grid(), w.get_or_create_sub_material(), x, y, z, 1);
    const vec3 half{0.2f, 0.2f, 0.4f};
    auto body = [&](Registry& r, vec3 p) {
        const Entity e = r.create();
        Transform tr;
        tr.pos = p;
        tr.layer = g;
        r.emplace<Transform>(e, tr);
        r.emplace<Velocity>(e);
        r.emplace<AABB>(e, AABB{half});
        r.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
        return e;
    };
    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    // 1. Вросло в пол на 0.2 м.
    const Entity sunk = body(reg, vec3{10.5f * kCellSize, 10.5f * kCellSize,
                                       floorTop + half.z - 0.2f});
    // 2. Вросло в стену x = 12 (её грань на 24 м) на 0.3 м сбоку, над полом.
    const Entity side = body(reg, vec3{12.0f * kCellSize - half.x + 0.3f,
                                       10.5f * kCellSize, floorTop + half.z + 0.6f});
    // 3. Внутри монолита.
    const vec3 deepAt{3.5f * kCellSize, 3.5f * kCellSize, 6.5f * kCellSize};
    const Entity deep = body(reg, deepAt);
    reg.get<Velocity>(deep).v = vec3{0.0f, 0.0f, -5.0f};
    CHECK(aabb_overlaps_solid(w, reg.get<Transform>(sunk).pos, half));
    CHECK(aabb_overlaps_solid(w, reg.get<Transform>(side).pos, half));
    CHECK(aabb_overlaps_solid(w, deepAt, half));
    const vec3 sideAt = reg.get<Transform>(side).pos;

    physics_step(reg, stack, kSimDt);

    const vec3 sp = reg.get<Transform>(sunk).pos;
    CHECK(!aabb_overlaps_solid(w, sp, half));             // за один тик
    CHECK(std::fabs(sp.z - (floorTop + half.z + kContactSkin)) < 1e-4f); // вверх ровно на глубину
    CHECK(std::fabs(sp.x - 10.5f * kCellSize) < 1e-6f);   // не вбок
    // Стена: не дальше атома за тик, ПРОЧЬ от стены (−x), за два тика.
    CHECK(aabb_overlaps_solid(w, reg.get<Transform>(side).pos, half));
    physics_step(reg, stack, kSimDt);
    const vec3 wp = reg.get<Transform>(side).pos;
    CHECK(!aabb_overlaps_solid(w, wp, half));
    CHECK(std::fabs(wp.x - (sideAt.x - 0.3f - kContactSkin)) < 1e-4f);
    const Transform& dt = reg.get<Transform>(deep);
    CHECK(dt.pos.x == deepAt.x && dt.pos.y == deepAt.y && dt.pos.z == deepAt.z);
    CHECK(reg.get<Velocity>(deep).v.z == 0.0f);          // не копит падение
    std::printf("[unstick] пол: z %.3f -> %.3f; стена: x %.3f -> %.3f; монолит — стоит\n",
                static_cast<double>(floorTop + half.z - 0.2f), static_cast<double>(sp.z),
                static_cast<double>(sideAt.x), static_cast<double>(wp.x));
}

static void test_rigid_ball_settles_and_sleeps() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            put_cell(w.grid(), w.get_or_create_sub_material(), x, y, 4, 1);

    Registry reg;
    Entity e = reg.create();
    Transform tr;
    tr.pos = vec3{10.5f * kCellSize, 10.5f * kCellSize, 5.75f * kCellSize};
    tr.layer = g;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{vec3{1.0f, 0.0f, 0.0f}});

    // Сталь 7800 кг/м³, сфера r = 0.35 м: масса — объём × плотность.
    RigidBody rb;
    rb.radius = 0.35f;
    const float mass = 7800.0f * (4.0f / 3.0f) * 3.14159265f *
                       rb.radius * rb.radius * rb.radius;
    rb.invMass = 1.0f / mass;
    rb.invInertia = 1.0f / (0.4f * mass * rb.radius * rb.radius);
    rb.restitution = 0.35f;
    rb.friction = 0.6f;
    reg.emplace<RigidBody>(e, rb);

    bool spun = false;
    for (int i = 0; i < 10 * kSimHz; ++i) {
        rigid_body_step(reg, stack, kSimDt);
        const auto& b = reg.get<RigidBody>(e);
        if (dot(b.w, b.w) > 0.01f) spun = true;
    }

    const auto& out = reg.get<Transform>(e);
    const auto& b = reg.get<RigidBody>(e);
    const float floorTop = 5.0f * kCellSize;
    CHECK(spun);     // трение Кулона раскрутило качение
    CHECK(b.asleep); // тихое тело с контактом заснуло
    // Лежит на своём радиусе над плитой (позиционное выталкивание, не тонет).
    CHECK(out.pos.z >= floorTop + rb.radius - 0.02f);
    CHECK(out.pos.z <= floorTop + rb.radius + 0.05f);
    // Кватернион остался единичным — интегратор не разъехался (NaN-страховка).
    const float qn =
        out.q.x * out.q.x + out.q.y * out.q.y + out.q.z * out.q.z + out.q.w * out.q.w;
    CHECK(std::fabs(qn - 1.0f) < 1e-3f);
    // Пробуждение: внешняя запись скорости (взрыв/толчок пишут Velocity).
    reg.get<Velocity>(e).v = vec3{2.0f, 0.0f, 0.0f};
    rigid_body_step(reg, stack, kSimDt);
    CHECK(!reg.get<RigidBody>(e).asleep);
}

static void test_rigid_point_joint_holds_a_lever() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    Registry reg;
    const vec3 pivot{10.5f * kCellSize, 10.5f * kCellSize, 20.0f};
    const vec3 half{0.32f, 0.06f, 0.06f}; // рука 0.64 м, как у 7-частного тела
    Entity arm = reg.create();
    reg.emplace<Transform>(arm, Transform{pivot + vec3{half.x, 0.0f, 0.0f}, g});
    reg.emplace<Velocity>(arm);
    rigid_attach_box(reg, arm, half, 4.2f, 0.05f, 0.8f);
    Entity link = reg.create();
    JointLink jl;
    jl.a = arm;
    jl.b = entt::null;
    jl.anchorA = vec3{-half.x, 0.0f, 0.0f}; // конец руки — «плечо»
    jl.anchorB = pivot;
    jl.restLen = 0.0f;
    reg.emplace<JointLink>(link, jl);

    float maxGap = 0.0f, maxLeverErr = 0.0f;
    float minZ = pivot.z;
    for (int i = 0; i < 3 * kSimHz; ++i) {
        rigid_body_step(reg, stack, kSimDt);
        const Transform& t = reg.get<Transform>(arm);
        const vec3 end = t.pos + quat_rotate(t.q, jl.anchorA);
        maxGap = std::fmax(maxGap, length(wrap_delta3(end, pivot,
                                                      kWorldExtent)));
        const float lever =
            length(wrap_delta3(t.pos, pivot, kWorldExtent));
        maxLeverErr = std::fmax(maxLeverErr, std::fabs(lever - half.x));
        minZ = std::fmin(minZ, t.pos.z);
    }
    std::printf("[sustav] маятник 3 с: зазор сустава макс %.4f м, ошибка "
                "рычага макс %.4f м, низ центра %.3f м под подвесом\n",
                maxGap, maxLeverErr, pivot.z - minZ);
    CHECK(maxGap < 0.01f);        // сустав держит: ≤ 1 см на размахе
    CHECK(maxLeverErr < 0.01f);   // рука висит концом, а не центром
    CHECK(pivot.z - minZ > 0.9f * half.x); // прошла низ — момент через плечо

    // УДАР ПОПЕРЁК СУСТАВА: торс и рука сцеплены концами, руке дан рывок
    // поперёк линии сустава. Мерим зазор сустава всю секунду полёта.
    Registry r2;
    const vec3 c0{30.5f * kCellSize, 10.5f * kCellSize, 40.0f};
    const vec3 tHalf{0.11f, 0.19f, 0.25f};
    Entity torso = r2.create();
    r2.emplace<Transform>(torso, Transform{c0, g});
    r2.emplace<Velocity>(torso);
    rigid_attach_box(r2, torso, tHalf, 22.0f, 0.05f, 0.8f);
    const vec3 shoulder = c0 + vec3{0.0f, tHalf.y + 0.07f, tHalf.z - 0.04f};
    const vec3 aHalf{0.06f, 0.06f, 0.32f};
    Entity arm2 = r2.create();
    r2.emplace<Transform>(arm2, Transform{shoulder - vec3{0.0f, 0.0f, aHalf.z}, g});
    r2.emplace<Velocity>(arm2, Velocity{vec3{6.0f, 0.0f, 0.0f}});
    rigid_attach_box(r2, arm2, aHalf, 4.2f, 0.05f, 0.8f);
    Entity l2 = r2.create();
    JointLink j2;
    j2.a = arm2;
    j2.b = torso;
    j2.anchorA = vec3{0.0f, 0.0f, aHalf.z};
    j2.anchorB = shoulder - c0;
    j2.restLen = 0.0f;
    r2.emplace<JointLink>(l2, j2);
    float maxGap2 = 0.0f;
    for (int i = 0; i < kSimHz; ++i) {
        rigid_body_step(r2, stack, kSimDt);
        const vec3 pa = r2.get<Transform>(arm2).pos +
                        quat_rotate(r2.get<Transform>(arm2).q, j2.anchorA);
        const vec3 pb = r2.get<Transform>(torso).pos +
                        quat_rotate(r2.get<Transform>(torso).q, j2.anchorB);
        const float gap = length(wrap_delta3(pa, pb, kWorldExtent));
        if (i >= 10) maxGap2 = std::fmax(maxGap2, gap);
    }
    std::printf("[sustav] рывок 6 м/с поперёк: зазор сустава после 10 тиков "
                "макс %.4f м\n",
                maxGap2);
    CHECK(maxGap2 < 0.006f);
}

static void test_climb_law() {
    struct Frame {
        GravityRegime regime;
        vec3 g;
        int up, upSign, walk, side;
    };
    const Frame frames[] = {
        {GravityRegime::NegZ, {0, 0, -9.81f}, 2, +1, 0, 1},
        {GravityRegime::NegY, {0, -9.81f, 0}, 1, +1, 2, 0},
        {GravityRegime::PosX, {9.81f, 0, 0}, 0, -1, 1, 2},
    };
    constexpr int kSides = 60;   // ширина пола и стены поперёк хода, клеток
    constexpr float kKg = 70.0f; // масса тела сцены
    const float g0 = 9.81f;
    // Кадр сцены → клетка мира. Высота растёт ПРОТИВ гравитации: при знаке «−»
    // она идёт к меньшим координатам.
    auto cell = [](const Frame& f, int walk, int side, int h, int& x, int& y, int& z) {
        int c[3];
        c[f.walk] = walk;
        c[f.side] = side;
        c[f.up] = f.upSign > 0 ? h : 60 - h;
        x = c[0]; y = c[1]; z = c[2];
    };
    // Атом кадра → атом мира: высота H в атомах, при знаке «−» атом 487 − H
    // (верх клетки 60 − h совпадает с её «низом» по координате).
    auto atom = [](World& w, const Frame& f, int walkA, int sideA, int hA) {
        int c[3];
        c[f.walk] = walkA;
        c[f.side] = sideA;
        c[f.up] = f.upSign > 0 ? hA : 60 * kSubDim + kSubDim - 1 - hA;
        const int cx = c[0] / kSubDim, cy = c[1] / kSubDim, cz = c[2] / kSubDim;
        w.grid().mask(cx, cy, cz).set(
            sub_bit(c[0] % kSubDim, c[1] % kSubDim, c[2] % kSubDim));
        w.grid().set_cell(cx, cy, cz, 1);
    };
    auto metres = [](const Frame& f, float walk, float side, float h) {
        float c[3];
        c[f.walk] = walk * kCellSize;
        c[f.side] = side * kCellSize;
        c[f.up] = (f.upSign > 0 ? h : 61.0f - h) * kCellSize;
        return vec3{c[0], c[1], c[2]};
    };
    auto axis = [](const vec3& v, int comp) {
        return comp == 0 ? v.x : comp == 1 ? v.y : v.z;
    };
    struct Scene {
        float legs = 0.5f, grip = 0.15f; // доли веса пустого тела при 1g
        float drive = 1.35f;             // своя скорость замысла
        float kg = kKg, gScale = 1.0f;   // живые масса и тяжесть
        bool ceiling = false;            // плита над подходом и стеной
        int wallCells = 1;               // стена в клетках (0 — нет стены)
        bool stairs = false;             // лестница 8 ступеней по атому вместо стены
        bool askUp = false;              // шаг нава «вверх»
        float sideShare = 0.0f;          // доля хода поперёк (0 — в лоб)
        int seconds = 25;
    };
    struct Out {
        float walk = 0;     // где тело по ходу, клеток
        float maxRate = 0;  // наибольший подъём по отчёту физики
        float maxH = 0;     // наибольшая высота центра, м кадра
        int inSolid = 0;    // тиков в тверди — обязан быть ноль
        bool cleared = true;
    };
    auto run = [&](const Frame& f, const Scene& sc) {
        LevelStack stack;
        const LayerId l = stack.push_layer();
        World& w = stack.layer(l);
        w.gravity().global = f.g;
        w.gravity().regime = f.regime;
        int x = 0, y = 0, z = 0;
        for (int sd = 0; sd < kSides; ++sd)
            for (int wk = 0; wk < 30; ++wk) {
                cell(f, wk, sd, 4, x, y, z);
                put_cell(w.grid(), w.get_or_create_sub_material(), x, y, z, 1); // пол: верх на высоте 40 атомов
            }
        for (int sd = 0; sd < kSides; ++sd) {
            for (int h = 5; h < 5 + (sc.stairs ? 0 : sc.wallCells); ++h) {
                cell(f, 12, sd, h, x, y, z);
                put_cell(w.grid(), w.get_or_create_sub_material(), x, y, z, 1); // стена поперёк хода
            }
            if (sc.ceiling)
                for (int wk = 9; wk <= 12; ++wk) {
                    cell(f, wk, sd, 6, x, y, z);
                    put_cell(w.grid(), w.get_or_create_sub_material(), x, y, z, 1); // потолок: над стеной ходу нет
                }
        }
        if (sc.stairs) {
            const int start = 12 * kSubDim;
            for (int sa = 0; sa < kSides * kSubDim; ++sa)
                for (int wa = start; wa < 30 * kSubDim; ++wa) {
                    const int rise = std::min(8, wa - start + 1);
                    for (int ha = 0; ha < rise; ++ha) atom(w, f, wa, sa, 40 + ha);
                }
        }
        Registry reg;
        const Entity e = reg.create();
        Transform tr;
        tr.pos = metres(f, 10.5f, 10.5f, 5.5f);
        tr.layer = l;
        reg.emplace<Transform>(e, tr);
        reg.emplace<Velocity>(e);
        // Тело того же габарита, что житель: 0.8 × 0.8 × 1.8 м, длинная ось —
        // вдоль гравитации кадра.
        vec3 half{0.4f, 0.4f, 0.4f};
        (f.up == 0 ? half.x : f.up == 1 ? half.y : half.z) = 0.9f;
        reg.emplace<AABB>(e, AABB{half});
        reg.emplace<Mass>(e, Mass{sc.kg});
        reg.emplace<GravityAffected>(e, GravityAffected{sc.gScale, false});
        Climb c;
        c.legs = sc.legs * kKg * g0;
        c.grip = sc.grip * kKg * g0;
        reg.emplace<Climb>(e, c);
        for (int i = 0; i < kSimHz; ++i) physics_step(reg, stack, kSimDt);
        Out o;
        const float walkV = sc.drive * std::sqrt(1.0f - sc.sideShare * sc.sideShare);
        const float sideV = sc.drive * sc.sideShare;
        for (int i = 0; i < sc.seconds * kSimHz; ++i) {
            vec3 v = reg.get<Velocity>(e).v;
            // Ход к стене пишется и при шаге «вверх»: такой шаг нав отдаёт телу,
            // которое уже у стены, — сцена подводит его туда тем же ходом.
            (f.walk == 0 ? v.x : f.walk == 1 ? v.y : v.z) = walkV;
            (f.side == 0 ? v.x : f.side == 1 ? v.y : v.z) = sideV;
            reg.get<Velocity>(e).v = v;
            reg.get<Climb>(e).drive = sc.drive; // писатель ходьбы — рукой
            reg.get<Climb>(e).up = sc.askUp;
            physics_step(reg, stack, kSimDt);
            const vec3 p = reg.get<Transform>(e).pos;
            o.maxRate = std::max(o.maxRate, reg.get<Climb>(e).rate);
            const float hu = axis(p, f.up);
            o.maxH = std::max(o.maxH, f.upSign > 0 ? hu : 61.0f * kCellSize - hu);
            if (aabb_overlaps_solid(w, p, half)) ++o.inSolid;
        }
        o.cleared = reg.get<Climb>(e).drive == 0.0f && !reg.get<Climb>(e).up;
        o.walk = axis(reg.get<Transform>(e).pos, f.walk) / kCellSize;
        return o;
    };
    // Подъём по отчёту физики — ровно закон: drive · min(1, F/(m·|g|)).
    auto law = [&](float share, float drive, float kg, float gScale) {
        return drive * std::min(1.0f, share * kKg * g0 / (kg * g0 * gScale));
    };
    int inSolid = 0, notCleared = 0;
    auto note = [&](const Out& o) {
        inSolid += o.inSolid;
        notCleared += o.cleared ? 0 : 1;
        return o;
    };
    for (const Frame& f : frames) {
        // СТЕНА 2 м — вис на хвате: переходит, подъём ровно по закону.
        Out o = note(run(f, Scene{}));
        CHECK(o.walk > 13.5f);
        CHECK_NEAR(o.maxRate, law(0.15f, 1.35f, kKg, 1.0f), 1e-4f);
        // Ноль хвата — частный случай закона: стоит у стены, не поднимается.
        Scene sc;
        sc.grip = 0.0f;
        o = note(run(f, sc));
        CHECK(o.walk < 12.0f && o.maxRate == 0.0f);
        // Без замысла не поднимается и сильное тело.
        sc = Scene{};
        sc.drive = 0.0f;
        o = note(run(f, sc));
        CHECK(o.maxRate == 0.0f);
        // ВЕС ЖИВОЙ: вдвое тяжелее — вдвое медленнее...
        sc = Scene{};
        sc.kg = 2.0f * kKg;
        o = note(run(f, sc));
        CHECK_NEAR(o.maxRate, law(0.15f, 1.35f, 2.0f * kKg, 1.0f), 1e-4f);
        CHECK(o.walk > 13.5f);
        // ...а при слабой тяжести сила больше веса — подъём своей скоростью.
        sc = Scene{};
        sc.gScale = 0.1f;
        o = note(run(f, sc));
        CHECK_NEAR(o.maxRate, 1.35f, 1e-4f);
        // Потолок: края нет — не поднимается и в твердь не входит.
        sc = Scene{};
        sc.ceiling = true;
        o = note(run(f, sc));
        CHECK(o.walk < 12.0f && o.maxRate == 0.0f);
        // Стена выше двух ростов: по упору края нет...
        sc = Scene{};
        sc.wallCells = 4;
        o = note(run(f, sc));
        CHECK(o.walk < 12.0f && o.maxRate == 0.0f);
        // ...а по шагу нава «вверх» тело висит на хвате и поднимается.
        sc.askUp = true;
        o = note(run(f, sc));
        CHECK_NEAR(o.maxRate, law(0.15f, 1.35f, kKg, 1.0f), 1e-4f);
        CHECK(o.maxH > 13.5f); // выше верха плиты пола на полтора роста
        // СКОЛЬЖЕНИЕ вдоль стены (ход почти вдоль неё) — не лазанье.
        sc = Scene{};
        sc.sideShare = 0.94f;
        sc.seconds = 10;
        o = note(run(f, sc));
        CHECK(o.walk < 12.0f && o.maxRate == 0.0f);
        // ЛЕСТНИЦА — подъёмы ногами: проходит, подъём ровно по закону ног.
        sc = Scene{};
        sc.stairs = true;
        o = note(run(f, sc));
        CHECK(o.walk > 15.0f);
        CHECK_NEAR(o.maxRate, law(0.5f, 1.35f, kKg, 1.0f), 1e-4f);
        // Наискосок (45°) нога берёт ступень так же — по удару, не по упору.
        sc.sideShare = 0.7071f;
        o = note(run(f, sc));
        CHECK(o.walk > 15.0f);
        CHECK_NEAR(o.maxRate, law(0.5f, 1.35f, kKg, 1.0f), 1e-4f);
        // Без ног и без хвата ступенька непроходима: мгновенной ступеньки нет.
        sc = Scene{};
        sc.stairs = true;
        sc.legs = 0.0f;
        sc.grip = 0.0f;
        o = note(run(f, sc));
        CHECK(o.walk < 12.0f && o.maxRate == 0.0f);
        sc = Scene{};
        sc.stairs = true;
        sc.drive = 6.0f;
        sc.seconds = 8;
        o = note(run(f, sc));
        CHECK(o.walk > 15.0f);
        CHECK(o.maxH < 12.0f + 0.9f + 0.05f);
    }
    CHECK(inSolid == 0);
    CHECK(notCleared == 0); // замысел гасит физика после последнего подшага
}

static void test_los() {
    MacroGrid g;
    const float c = kCellSize;   // 2 m
    auto mid = [&](int cx, int cy, int cz) {
        return vec3{(cx + 0.5f) * c, (cy + 0.5f) * c, (cz + 0.5f) * c};
    };
    SubRayHit hit;

    // Открытый воздух чист в обе стороны.
    CHECK(!sub_march(g, mid(10, 10, 10), mid(20, 10, 10), hit));
    CHECK(!sub_march(g, mid(20, 10, 10), mid(10, 10, 10), hit));

    SubField<CellType> sm;
    for (int a = 0; a < 3; ++a) {
        MacroGrid w;
        int lo[3] = {10, 10, 10};
        int hi[3] = {10, 10, 10};
        int wall[3] = {10, 10, 10};
        lo[a] = 8;
        hi[a] = 12;
        wall[a] = 10;
        put_cell(w, sm, wall[0], wall[1], wall[2], material_row("concrete"));
        const vec3 A = mid(lo[0], lo[1], lo[2]);
        const vec3 B = mid(hi[0], hi[1], hi[2]);
        CHECK(sub_march(w, A, B, hit));
        CHECK(sub_march(w, B, A, hit)); // symmetric
        w.clear_cell(wall[0], wall[1], wall[2]);
        CHECK(!sub_march(w, A, B, hit));
    }

    {
        MacroGrid w;
        put_cell(w, sm, 10, 10, 10, material_row("concrete"));
        CHECK(sub_march(w, mid(10, 10, 10), mid(14, 10, 10), hit));
        CHECK(hit.t == 0.0f);
        CHECK(hit.axis == -1);
    }

    for (int a = 0; a < 3; a += 2) {
        int lo[3] = {10, 10, 10};
        lo[a] = 1;
        int hi[3] = {10, 10, 10};
        hi[a] = kMacroDim - 2;
        int wall[3] = {10, 10, 10};
        wall[a] = kMacroDim - 1;
        const vec3 A = mid(lo[0], lo[1], lo[2]);
        const vec3 Bfar = mid(hi[0], hi[1], hi[2]);
        vec3 Bnear = A; // ближайший образ B: короткая дорога через шов
        Bnear.x += wrap_delta_f(A.x, Bfar.x, kWorldExtent);
        Bnear.y += wrap_delta_f(A.y, Bfar.y, kWorldExtent);
        Bnear.z += wrap_delta_f(A.z, Bfar.z, kWorldExtent);
        MacroGrid w;
        CHECK(!sub_march(w, A, Bnear, hit));
        put_cell(w, sm, wall[0], wall[1], wall[2], material_row("concrete"));
        CHECK(sub_march(w, A, Bnear, hit));
        MacroGrid w2;
        int far3[3] = {10, 10, 10};
        far3[a] = 64;
        put_cell(w2, sm, far3[0], far3[1], far3[2], material_row("concrete"));
        CHECK(!sub_march(w2, A, Bnear, hit));
    }

    {
        MacroGrid w;
        put_cell(w, sm, 11, 10, 10, material_row("concrete"));
        put_cell(w, sm, 10, 11, 10, material_row("concrete"));
        CHECK(sub_march(w, mid(10, 10, 10), mid(11, 11, 10), hit));
    }
    std::printf("[los] sub_march: 3 оси, старт-в-материи, шов, диагональ\n");
}

int main() {
    test_los();
    test_put_atom_verb();
    test_unstick_from_solid();
    test_rigid_ball_settles_and_sleeps();
    test_rigid_point_joint_holds_a_lever();
    test_destruct_all();

    test_climb_law();
    test_clearance_all();
    test_ragdoll_bubble_all();
    std::printf("%d/%d checks passed\n", g_checks - g_fails, g_checks);
    if (g_fails) {
        std::printf("FAILED (%d)\n", g_fails);
        return 1;
    }
    std::printf("OK\n");
    return 0;
}
