// Engine-core unit tests. No test framework dependency: a tiny CHECK macro that
// tracks failures and reports at the end. Links only giga_core (no SDL/Vulkan),
// so it runs headless in CI.
#include <cstdio>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

#include "core/jobs.h"
#include "core/math.h"
#include "core/tick.h"   // kSimDt / kSimHz — never a bare 1/120 ([core/tick.h])
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "render/stereo_layout.h"
#include "sim/camera.h"
#include "sim/diffusion.h"
#include "sim/drag.h"
#include "sim/physics.h"
#include "sim/presence.h" // пузырь вокруг наблюдателя — ОДИН на дерево (§23)
#include "sim/rigid.h"
#include "world/destruct.h"
#include "world/field.h"
#include "world/level_stack.h"
#include "world/los.h"
#include "world/macro_grid.h"
#include "world/medium.h"
#include "world/floor_awaken.h"   // floor_awaken — обход рождения (агрегаты сред)
#include "world/matter_stamp.h"  // put_bits / pour_level — глаголы материи генератора // агрегаты S16.4 — тест плавучести
#include "world/stain.h"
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

#include "suite_props.inl"
#include "suite_destruct.inl"
#include "suite_surface.inl"
#include "suite_clearance.inl"
#include "suite_presence.inl"
#include "suite_ragdoll_bubble.inl"
static void test_wrap() {
    CHECK(wrapi(0, 128) == 0);
    CHECK(wrapi(128, 128) == 0);
    CHECK(wrapi(-1, 128) == 127);
    CHECK(wrapi(129, 128) == 1);
    CHECK(wrap_delta(0, 127, 128) == -1); // shortest path wraps backward
    CHECK(wrap_delta(127, 0, 128) == 1);
    CHECK(wrap_delta(0, 10, 128) == 10);

    // Vector forms (audit wave 2): the level call sites actually need, added
    // so "toroidal distance between two entities" is one call, not three
    // hand-written lines with an axis to forget. Points 2 m apart across all
    // three seams at once — the case every hand-rolled triple got wrong on
    // exactly one axis.
    const float p = 256.0f;
    const vec3 a{255.0f, 255.0f, 255.0f};
    const vec3 b{1.0f, 1.0f, 1.0f};
    const vec3 d = wrap_delta3(a, b, p);
    CHECK(d.x == 2.0f && d.y == 2.0f && d.z == 2.0f);
    CHECK(wrap_dist2(a, b, p) == 12.0f);           // 3 * 2^2, not 3 * 254^2
    CHECK(wrap_dist2(b, a, p) == 12.0f);           // symmetric
    const vec3 w = wrap_pos(vec3{-1.0f, 256.0f, 300.0f}, p);
    CHECK(w.x == 255.0f && w.y == 0.0f && w.z == 44.0f);

    // wrapf stays in [0, size): fmod(-1e-9, 256) + 256 rounds to exactly
    // 256.0f, the same point as 0 on the torus. One step further below zero
    // is representable under 256 and must stay there, not snap to 0.
    CHECK(wrapf(-1e-9f, p) == 0.0f);
    const float justUnder = wrapf(-2e-5f, p);
    CHECK(justUnder > 255.9f && justUnder < p);
}

// The minimal-image rule the renderer draws by. This is a *contract test*: the
// same expression is reimplemented in shaders/cube.vert (GLSL cannot include
// core/wrap.h), and it is what keeps the toroidal wrap seam out of view. If the
// two drift apart, geometry pops across the seam and the world stops reading as
// endless — easy to introduce, hard to notice.
static void test_nearest_image() {
    const float p = 256.0f;

    for (int ai = 0; ai < 256; ai += 7) {
        for (int ci = -600; ci <= 600; ci += 37) {
            const float a = static_cast<float>(ai);   // absolute, in [0, p)
            const float c = static_cast<float>(ci);   // reference (camera)
            const float got = nearest_image(a, c, p);

            // Reference: shift by whole periods until within [-p/2, p/2] of c.
            // This is the branch-based formulation the branchless one replaced.
            float want = a;
            while (want - c > p * 0.5f) want -= p;
            while (c - want > p * 0.5f) want += p;

            // Asserted as a property, not as equality with one arbitrary
            // tie-break. At an exact half-period tie the two images are
            // equidistant and both are correct minimal images; the branchless and
            // branch-based forms resolve it in opposite directions. That is
            // unobservable — fog is fully black at exactly p/2 — so pinning
            // equality there would be testing an accident, not the contract.
            const bool tie = std::fabs(std::fabs(got - c) - p * 0.5f) < 1e-3f;
            if (!tie) CHECK_NEAR(got, want, 1e-3f);

            CHECK(std::fabs(got - c) <= p * 0.5f + 1e-3f);
            // Congruence: (got - a) must be a whole number of periods.
            const float k = (got - a) / p;
            CHECK_NEAR(k, std::round(k), 1e-4f);
        }
    }

    // The seam cases: a cell at the origin, seen from just inside the far edge,
    // must render *ahead* of the camera rather than a whole period behind it.
    CHECK(nearest_image(0.0f, 250.0f, p) > 250.0f);
    CHECK(nearest_image(254.0f, 2.0f, p) < 2.0f);
}

static void test_submask() {
    SubMask m;
    CHECK(m.empty());
    CHECK(!m.full());
    m.set(sub_bit(1, 2, 3));
    CHECK(!m.empty());
    CHECK(m.test(sub_bit(1, 2, 3)));
    CHECK(!m.test(sub_bit(0, 0, 0)));
    m.clear(sub_bit(1, 2, 3));
    CHECK(m.empty());
    m.set_all();
    CHECK(m.full());
    CHECK(!m.empty());

    SubMask a, b;
    a.set(sub_bit(4, 4, 4));
    CHECK(!a.intersects(b));
    b.set(sub_bit(4, 4, 4));
    CHECK(a.intersects(b));
}

static void test_grid_toroidal() {
    MacroGrid g;
    g.set_cell(0, 0, 0, 7);
    // Wrap: cell(-128, ...) maps back to cell 0.
    CHECK(g.cell(kMacroDim, 0, 0) == 7);
    CHECK(g.cell(-kMacroDim, 0, 0) == 7);
    g.fill_cell(5, 6, 7, 3);
    CHECK(g.cell(5, 6, 7) == 3);
    CHECK(g.mask(5, 6, 7).full());
    g.clear_cell(5, 6, 7);
    CHECK(g.cell(5, 6, 7) == kCellAir);
    CHECK(g.mask(5, 6, 7).empty());
}

static void test_fields() {
    FieldRegistry fr;
    CHECK(!fr.exists("temperature"));
    auto& t = fr.get_or_create<float>("temperature", 20.0f);
    CHECK(fr.exists("temperature"));
    CHECK_NEAR(t.at(1, 2, 3), 20.0f, 1e-6f);
    t.at(1, 2, 3) = 55.5f;
    CHECK_NEAR(t.at(1, 2, 3), 55.5f, 1e-6f);
    // Same name returns the same field.
    auto& t2 = fr.get_or_create<float>("temperature");
    CHECK_NEAR(t2.at(1, 2, 3), 55.5f, 1e-6f);
    // Toroidal wrap on field access.
    CHECK_NEAR(t.at(1 + kMacroDim, 2, 3), 55.5f, 1e-6f);
    // Wrong-type lookup is safe (returns nullptr, no reinterpret).
    CHECK(fr.find<int>("temperature") == nullptr);
    CHECK(fr.find<float>("temperature") != nullptr);
    CHECK(fr.count() == 1);

    // A second, differently-typed field coexists.
    auto& count = fr.get_or_create<int>("population", 0);
    count.at(0, 0, 0) = 42;
    CHECK(count.at(0, 0, 0) == 42);
    CHECK(fr.count() == 2);
}

static void test_level_stack() {
    LevelStack s;
    CHECK(s.size() == 0);
    LayerId a = s.push_layer();
    LayerId b = s.push_layer();
    CHECK(s.size() == 2);
    CHECK(a == 0 && b == 1);
    CHECK(s.above(a) == b);
    CHECK(s.below(b) == a);
    CHECK(s.above(b) == kInvalidLayer); // top of stack
    CHECK(s.below(a) == kInvalidLayer); // bottom of stack
    CHECK(s.valid(a) && !s.valid(99));
}

static void test_aabb_overlap() {
    World w;
    // Fill one macro cell solid at (10,10,10). Its world span is
    // [10, 11) * kCellSize on each axis.
    w.grid().fill_cell(10, 10, 10, 1);
    float c = 10.5f * kCellSize; // center of that cell
    CHECK(aabb_overlaps_solid(w, vec3{c, c, c}, vec3{0.1f, 0.1f, 0.1f}));
    // Far away in empty space: no overlap.
    CHECK(!aabb_overlaps_solid(w, vec3{50.5f * kCellSize, 50.5f * kCellSize,
                                       50.5f * kCellSize},
                               vec3{0.1f, 0.1f, 0.1f}));
}

static void test_physics_lands_on_floor() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    // Solid floor slab at z-cell 4 across a patch.
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, 1);

    Registry reg;
    Entity e = reg.create();
    Transform tr;
    tr.pos = vec3{10.5f * kCellSize, 10.5f * kCellSize, 10.0f * kCellSize};
    tr.layer = g;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{{0.2f, 0.2f, 0.4f}});
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});

    // Simulate 3 seconds; the entity should fall and rest on the slab top. Both the
    // step and the tick count come from kSimHz, so this stays 3 real seconds if the
    // rate moves again — 360 ticks of a hardcoded 1/120 was 2.88 s at the shipping
    // 125 Hz, i.e. a shorter fall than the comment claimed.
    for (int i = 0; i < 3 * kSimHz; ++i) physics_step(reg, stack, kSimDt);

    auto& out = reg.get<Transform>(e);
    float floorTop = 5.0f * kCellSize; // top surface of z-cell 4
    // Feet should rest just above the floor: center = floorTop + half.z.
    CHECK(out.pos.z >= floorTop);
    CHECK(out.pos.z <= floorTop + 0.45f);
    CHECK(reg.get<GravityAffected>(e).grounded);
    // Did not fall through.
    CHECK(!aabb_overlaps_solid(w, out.pos, vec3{0.2f, 0.2f, 0.4f}));
}

// АТОМ ПО ИНДЕКСУ = МАТЕРИАЛ СТРОКИ — общий глагол материи (S16.1: маска —
// производная от материала). Твёрдое ставит бит, жидкость и газ — нет (и
// снимают его с твёрдого атома), воздух пустит атом. Вызывающий твёрдость не
// выбирает: её решает столбец `phase` строки.
static void test_put_atom_verb() {
    World w;
    const std::size_t ci = macro_index(5, 5, 5);
    const SubMask& m = w.grid().masks()[ci];
    auto mat_at = [&](int sx, int sy, int sz) {
        const CellType* pg =
            w.subfields().get_or_create<CellType>(kSubMaterialName).page(ci);
        return pg ? pg[sub_bit(sx, sy, sz)] : w.grid().cell(5, 5, 5);
    };
    put_atom(w, 5, 5, 5, 1, 2, 3, kMatConcrete);           // твердь
    CHECK(m.test(sub_bit(1, 2, 3)));
    CHECK(mat_at(1, 2, 3) == kMatConcrete);
    put_atom(w, 5, 5, 5, 1, 2, 4, kMatAcid);               // жидкость
    CHECK(!m.test(sub_bit(1, 2, 4)));
    CHECK(mat_at(1, 2, 4) == kMatAcid);
    CHECK(mat_at(1, 2, 3) == kMatConcrete);                // твердь не тронута
    put_atom(w, 5, 5, 5, 1, 2, 3, kMatAcid);               // жидкость ПОВЕРХ тверди
    CHECK(!m.test(sub_bit(1, 2, 3)));                       // бит снят
    CHECK(mat_at(1, 2, 3) == kMatAcid);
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

// ВЫТАЛКИВАНИЕ ИЗ ТВЕРДИ (владелец 2026-12-01: «если рядом есть свободный
// субвоксель — выталкивать через связность; нету — прям жёстко застрял»; O(1):
// шесть точек коробки тела, по атому каждая).
// Три случая: вросло в пол — вверх за тик; вросло в стену сбоку — вбок, атом за тик;
// замуровано в монолит — стоит, скорость погашена (не копит падение).
static void test_unstick_from_solid() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) w.grid().fill_cell(x, y, 4, 1);   // пол
    for (int z = 5; z <= 8; ++z) w.grid().fill_cell(12, 10, z, 1);      // стена
    for (int z = 4; z <= 8; ++z)                                         // монолит
        for (int y = 2; y <= 4; ++y)
            for (int x = 2; x <= 4; ++x) w.grid().fill_cell(x, y, z, 1);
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
    CHECK(std::fabs(sp.z - (floorTop + half.z - 0.2f + kVoxelSize)) < 1e-4f); // вверх на атом
    CHECK(std::fabs(sp.x - 10.5f * kCellSize) < 1e-6f);   // не вбок
    // Стена: выскальзывает на атом за тик, ПРОЧЬ от стены (−x), за два тика.
    CHECK(aabb_overlaps_solid(w, reg.get<Transform>(side).pos, half));
    physics_step(reg, stack, kSimDt);
    const vec3 wp = reg.get<Transform>(side).pos;
    CHECK(!aabb_overlaps_solid(w, wp, half));
    CHECK(std::fabs(wp.x - (sideAt.x - 2.0f * kVoxelSize)) < 1e-4f);
    const Transform& dt = reg.get<Transform>(deep);
    CHECK(dt.pos.x == deepAt.x && dt.pos.y == deepAt.y && dt.pos.z == deepAt.z);
    CHECK(reg.get<Velocity>(deep).v.z == 0.0f);          // не копит падение
    std::printf("[unstick] пол: z %.3f -> %.3f; стена: x %.3f -> %.3f; монолит — стоит\n",
                static_cast<double>(floorTop + half.z - 0.2f), static_cast<double>(sp.z),
                static_cast<double>(sideAt.x), static_cast<double>(wp.x));
}

// ПЛАВУЧЕСТЬ (CANON S16.4, инкремент 4): тело читает агрегат СВОЕЙ клетки —
// один член силы, толчок против гравитации фрейма x погружённость.
// kBuoyancy = 1000/985 (человек с воздухом в лёгких) — в полной воде тело
// ВСПЛЫВАЕТ медленно, а не тонет; вязкость гасит скорость. Рядом в сухой
// клетке — падает как падало (test_physics_lands_on_floor выше).
static void test_buoyancy() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    // Клетка (10,10,10) целиком «под водой» по агрегату — заполняем поле
    // напрямую (в игре его пересчитывает обратный шов автомата).
    medium_level_field(w).data()[macro_index(10, 10, 10)] = kSubVoxels;

    Registry reg;
    Entity e = reg.create();
    Transform tr;
    tr.pos = vec3{10.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
    tr.layer = g;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{{0.2f, 0.2f, 0.4f}});
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});

    for (int i = 0; i < kSimHz; ++i) physics_step(reg, stack, kSimDt);
    // Секунда в воде: тело не утонуло (плавучесть чуть положительная) и не
    // разогналось (вязкость): скорость около нуля, всплытие ползучее.
    CHECK(reg.get<Transform>(e).pos.z >= tr.pos.z - 0.05f);
    CHECK(std::fabs(reg.get<Velocity>(e).v.z) < 0.2f);
}

// Рагдолл-ядро ([markoaudit/plans/ragdoll.md] инкремент 1): шар на импульсном
// твердотеле брошен вбок над плитой — падает, отскакивает (restitution),
// РАСКРУЧИВАЕТСЯ трением через точку контакта (качение возникает из физики,
// не из косметики), оседает на своём радиусе и засыпает; спящего будит только
// внешняя запись Velocity.
static void test_rigid_ball_settles_and_sleeps() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, 1);

    Registry reg;
    Entity e = reg.create();
    Transform tr;
    // 1.15 м над плитой (верх z-клетки 4 = 10 м): удар ~4.8 м/с, пара
    // отскоков — и в качение; высокий сброс держал бы фазу отскоков дольше
    // самого теста.
    tr.pos = vec3{10.5f * kCellSize, 10.5f * kCellSize, 5.75f * kCellSize};
    tr.layer = g;
    reg.emplace<Transform>(e, tr);
    // Вбок медленно (1 м/с): качение тормозит только трение качения, и его
    // эффективное замедление с поправкой на инерцию сферы Crr·g/(1+2/5) ≈
    // 0.21 м/с² — метр в секунду выкатывается почти пять секунд.
    reg.emplace<Velocity>(e, Velocity{vec3{1.0f, 0.0f, 0.0f}});

    // Те же выводы, что у spawn_ball: сталь, сфера.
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
        b.q.x * b.q.x + b.q.y * b.q.y + b.q.z * b.q.z + b.q.w * b.q.w;
    CHECK(std::fabs(qn - 1.0f) < 1e-3f);
    // Пробуждение: внешняя запись скорости (взрыв/толчок пишут Velocity).
    reg.get<Velocity>(e).v = vec3{2.0f, 0.0f, 0.0f};
    rigid_body_step(reg, stack, kSimDt);
    CHECK(!reg.get<RigidBody>(e).asleep);
}

// Инкремент 2 ([markoaudit/plans/ragdoll.md]): форма из контактных сфер.
// Бокс (солвер видит 14 сфер: 8 углов + 6 граней) сброшен с подкруткой —
// кувыркается, гасится трением (у бокса Кулон останавливает, качения нет),
// ложится ПЛАШМЯ на свою полувысоту и засыпает.
static void test_rigid_box_lies_flat() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, 1);

    Registry reg;
    Entity e = reg.create();
    Transform tr;
    tr.pos = vec3{10.5f * kCellSize, 10.5f * kCellSize, 5.75f * kCellSize};
    tr.layer = g;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{vec3{1.5f, 0.0f, 0.0f}});

    // Дерево (паркет 700 кг/м³), ящик 1.1×1.1×0.9 — как spawn_box.
    const vec3 half{0.55f, 0.55f, 0.45f};
    const float dx = 1.1f, dy = 1.1f, dz = 0.9f;
    const float mass = 700.0f * dx * dy * dz;
    ContactForm formSpheres;
    const float bound = form_from_box(half, formSpheres);
    CHECK(formSpheres.count == 14);

    RigidBody rb;
    rb.radius = bound;
    rb.invMass = 1.0f / mass;
    rb.invInertia = 18.0f / (mass * (dx * dx + dy * dy + dz * dz));
    rb.restitution = 0.09f;
    rb.friction = 0.9f;
    rb.w = vec3{0.0f, -3.0f, 0.0f}; // кувырок вперёд по X
    reg.emplace<RigidBody>(e, rb);
    reg.emplace<ContactForm>(e, formSpheres);

    for (int i = 0; i < 10 * kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);

    const auto& out = reg.get<Transform>(e);
    const auto& b = reg.get<RigidBody>(e);
    const float floorTop = 5.0f * kCellSize;
    CHECK(b.asleep);
    // Плашмя = центр на одной из ПОЛУВЫСОТ бокса (0.45 или 0.55 — на какую
    // грань лёг кувырок), а не на радиусе ограничивающей сферы (0.9).
    const float rest = out.pos.z - floorTop;
    CHECK(rest > 0.40f);
    CHECK(rest < 0.60f);
    const float qn =
        b.q.x * b.q.x + b.q.y * b.q.y + b.q.z * b.q.z + b.q.w * b.q.w;
    CHECK(std::fabs(qn - 1.0f) < 1e-3f);
}

// Инкремент 3 ([markoaudit/plans/ragdoll.md] §8): связи — линк-СУЩНОСТИ.
// Цепь из 4 шаров на мировом якоре (JointLink с b=null) висит связно над
// полом; разрубание (destroy линка подвеса + пробуждение) роняет её на пол,
// и звенья остаются связанными между собой.
static void test_rigid_chain_hangs_and_cuts() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, 1);

    Registry reg;
    const float floorTop = 5.0f * kCellSize; // 10 м
    const vec3 anchor{10.5f * kCellSize, 10.5f * kCellSize, floorTop + 3.0f};
    constexpr int kN = 4;
    const float radius = 0.15f;
    const float restLen = 3.0f * radius; // шаг цепи — как в spawn_chain
    const float mass =
        7800.0f * (4.0f / 3.0f) * 3.14159265f * radius * radius * radius;

    Entity balls[kN];
    Entity worldLink = entt::null;
    Entity prev = entt::null;
    for (int i = 0; i < kN; ++i) {
        RigidBody rb;
        rb.radius = radius;
        rb.invMass = 1.0f / mass;
        rb.invInertia = 1.0f / (0.4f * mass * radius * radius);
        rb.restitution = 0.35f;
        rb.friction = 0.6f;
        Entity ball = reg.create();
        // 2 см сдвига на звено: идеально вертикальная цепь после разруба
        // складывается в устойчивую БАШНЮ из шаров (вырожденная симметрия,
        // с шар-шар контактом это честно) — асимметрия её валит, как в жизни.
        reg.emplace<Transform>(
            ball, Transform{anchor - vec3{-0.02f * static_cast<float>(i), 0.0f,
                                          restLen * static_cast<float>(i + 1)},
                            g});
        reg.emplace<Velocity>(ball);
        reg.emplace<RigidBody>(ball, rb);
        balls[i] = ball;

        Entity link = reg.create();
        JointLink jl;
        jl.a = ball;
        if (i == 0) {
            jl.b = entt::null;
            jl.anchorB = anchor;
            worldLink = link;
        } else {
            jl.b = prev;
        }
        jl.restLen = restLen;
        // Верёвочные звенья — как у spawn_chain по умолчанию: жёсткое звено
        // толкает, и разрубленная цепь стояла бы колонной (честная физика
        // стержней), а не падала.
        jl.rope = true;
        reg.emplace<JointLink>(link, jl);
        prev = ball;
    }

    for (int i = 0; i < 6 * kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);

    auto linkDist = [&](int i, int j) {
        const vec3 d = reg.get<Transform>(balls[i]).pos -
                       reg.get<Transform>(balls[j]).pos;
        return length(d);
    };
    bool connected = true;
    for (int i = 1; i < kN; ++i)
        if (linkDist(i, i - 1) > restLen * 1.35f) connected = false;
    CHECK(connected);
    // Висит: нижний шар заметно выше пола (подвес 3 м − цепь 1.8 м).
    CHECK(reg.get<Transform>(balls[kN - 1]).pos.z > floorTop + 0.5f);

    // РАЗРУБ подвеса: destroy линк-сущности + пробуждение (как cut_link).
    for (int i = 0; i < kN; ++i) {
        auto& rb = reg.get<RigidBody>(balls[i]);
        rb.asleep = false;
        rb.sleepTicks = 0;
    }
    reg.destroy(worldLink);

    for (int i = 0; i < 4 * kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);

    bool onFloor = true;
    for (int i = 0; i < kN; ++i) {
        const float z = reg.get<Transform>(balls[i]).pos.z;
        if (z > floorTop + 0.5f) onFloor = false;
    }
    CHECK(onFloor);
    bool stillConnected = true;
    for (int i = 1; i < kN; ++i)
        if (linkDist(i, i - 1) > restLen * 1.5f) stillConnected = false;
    CHECK(stillConnected);
}

// ШАРНИР «ТОЧКА В ТОЧКУ» С РЫЧАГОМ (CANON S28, ревью плана тел 2026-11-25).
// Сустав тела из частей — связь нулевой длины между точками якорей, и якорь
// НЕ в центре тела: момент идёт через плечо. До этого теста ветку рычага
// (`quat_rotate(q, anchorA)` + угловой импульс) не проходил никто — все
// живые связи цеплялись центрами. Маятник: рука-бокс висит концом на мировой
// точке и стартует горизонтально. Мерим то, что видно глазу: конец руки не
// отходит от точки подвеса, длина рычага держится, и рука проходит низ.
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
        const RigidBody& rb = reg.get<RigidBody>(arm);
        const vec3 end = t.pos + quat_rotate(rb.q, jl.anchorA);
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
                        quat_rotate(r2.get<RigidBody>(arm2).q, j2.anchorA);
        const vec3 pb = r2.get<Transform>(torso).pos +
                        quat_rotate(r2.get<RigidBody>(torso).q, j2.anchorB);
        const float gap = length(wrap_delta3(pa, pb, kWorldExtent));
        if (i >= 10) maxGap2 = std::fmax(maxGap2, gap);
    }
    std::printf("[sustav] рывок 6 м/с поперёк: зазор сустава после 10 тиков "
                "макс %.4f м\n",
                maxGap2);
    // Первый тик одинаков у любой формы (интегрирование раньше связей:
    // v·h = 19 мм), разница — в установившемся. Замер 2026-11-25: точка
    // тремя осями 3.9 мм, связь расстояния нулевой длины (прежний путь)
    // 8.2 мм — она держит одно направление d/|d| за подшаг, а у совпавших
    // точек направления нет вовсе. Порог между ними; мутация «ветки точки
    // нет» — красная, маятник выше её не различает (оба 1.4 мм).
    CHECK(maxGap2 < 0.006f);
}

// СТИКЦИЯ (§64): линк-цепь, УПАВШАЯ на пол, обязана ДОСТИЧЬ сна. До
// демпфера трения покоя это было невозможно по построению: суставы
// впрыскивают микро-энергию 16 раз за тик, стока в контакте не было —
// осевшая цепь (труп = та же механика: 4 тела + 3 линка) дрожала выше
// порога сна вечно (noisy 1241/1335 в игре, rigid 15.8 мс/кадр навсегда
// после обрушения). Мутация «kStictionRate = 0» роняет ровно CHECK-и
// сна — гейт закрывает класс, а не симптом.
static void test_rigid_chain_sleeps_on_floor() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, 1);

    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    constexpr int kN = 4;
    const float radius = 0.15f;
    const float restLen = 3.0f * radius;
    const float mass =
        7800.0f * (4.0f / 3.0f) * 3.14159265f * radius * radius * radius;

    Entity balls[kN];
    Entity prev = entt::null;
    for (int i = 0; i < kN; ++i) {
        RigidBody rb;
        rb.radius = radius;
        rb.invMass = 1.0f / mass;
        rb.invInertia = 1.0f / (0.4f * mass * radius * radius);
        rb.restitution = 0.35f;
        rb.friction = 0.6f;
        Entity ball = reg.create();
        // Лежит горизонтально чуть над полом, лёгкий сдвиг по y — падение
        // несимметрично, как настоящий труп.
        reg.emplace<Transform>(
            ball,
            Transform{vec3{(8.0f + 0.5f * static_cast<float>(i)) * kCellSize,
                           10.0f * kCellSize +
                               0.03f * static_cast<float>(i),
                           floorTop + 0.6f},
                      g});
        reg.emplace<Velocity>(ball);
        reg.emplace<RigidBody>(ball, rb);
        balls[i] = ball;
        if (i > 0) {
            Entity link = reg.create();
            JointLink jl;
            jl.a = ball;
            jl.b = prev;
            jl.restLen = restLen;
            jl.rope = true;
            reg.emplace<JointLink>(link, jl);
        }
        prev = ball;
    }

    // 8 секунд: падение ~0.35 с + оседание; сон обязан наступить с большим
    // запасом (порог сна — 0.26 с тишины с контактом).
    for (int i = 0; i < 8 * kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);

    for (int i = 0; i < kN; ++i) {
        const auto& rb = reg.get<RigidBody>(balls[i]);
        CHECK(rb.asleep); // цепь ДОСТИГЛА тишины — §64 закрыт по классу
        const float z = reg.get<Transform>(balls[i]).pos.z;
        CHECK(z < floorTop + 0.5f); // уснула НА полу, а не зависнув
    }
}

// Инкремент 4 ([markoaudit/plans/ragdoll.md]): шар-шар через клеточный
// биннинг. Падающий шар БУДИТ спящего касанием (куча оживает), пара
// разрешается импульсом (не проходят друг сквозь друга): идеально соосная
// пара встаёт стопкой 2r, и стопка засыпает (touchedTick от пары — опора).
static void test_rigid_ball_ball_wakes_and_stacks() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, 1);

    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    const float radius = 0.35f;
    const float mass =
        7800.0f * (4.0f / 3.0f) * 3.14159265f * radius * radius * radius;
    auto make_ball = [&](vec3 pos) {
        RigidBody rb;
        rb.radius = radius;
        rb.invMass = 1.0f / mass;
        rb.invInertia = 1.0f / (0.4f * mass * radius * radius);
        rb.restitution = 0.2f;
        rb.friction = 0.6f;
        Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{pos, g});
        reg.emplace<Velocity>(e);
        reg.emplace<RigidBody>(e, rb);
        return e;
    };

    const float cx = 10.5f * kCellSize, cy = 10.5f * kCellSize;
    Entity bottom = make_ball(vec3{cx, cy, floorTop + radius + 0.1f});
    for (int i = 0; i < 3 * kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);
    CHECK(reg.get<RigidBody>(bottom).asleep);

    // Второй шар точно сверху, с небольшой высоты: 0.6 м зазора — падение
    // ~44 тика, к 60-му контакт гарантирован.
    Entity top = make_ball(vec3{cx, cy, floorTop + 3.0f * radius + 0.6f});
    for (int i = 0; i < 60; ++i) rigid_body_step(reg, stack, kSimDt);
    // Касание разбудило спящего.
    CHECK(!reg.get<RigidBody>(bottom).asleep);

    for (int i = 0; i < 6 * kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);
    const float zBot = reg.get<Transform>(bottom).pos.z;
    const float zTop = reg.get<Transform>(top).pos.z;
    // Не прошли друг сквозь друга: либо стопка 2r, либо скатился рядом на
    // радиус — в обоих случаях верхний НЕ внутри нижнего.
    const vec3 d = reg.get<Transform>(top).pos - reg.get<Transform>(bottom).pos;
    CHECK(length(d) > 1.8f * radius);
    CHECK(zBot < floorTop + radius + 0.05f); // нижний остался на полу
    CHECK(zTop > zBot - 0.05f);              // верхний не провалился под него
    CHECK(reg.get<RigidBody>(bottom).asleep); // стопка/пара уснула
    CHECK(reg.get<RigidBody>(top).asleep);
}

// Инкремент 5 ([markoaudit/plans/ragdoll.md]): проп ↔ агент. S3: RagdollRoll
// «задевает игрока, может убить»; S7: игрок = NPC. Быстрый шар в стоящего
// агента — Impact на обоих (в закон урона E=mv²/2) и отскок; идущий агент
// в спящий шар — шар просыпается и откатывается.
static void test_rigid_prop_hits_agent_and_agent_kicks() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, 1);

    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    const float radius = 0.35f;
    const float mass =
        7800.0f * (4.0f / 3.0f) * 3.14159265f * radius * radius * radius;

    // Агент — тело игрока/NPC: AABB 0.4×0.4×0.9, стоит на плите.
    Entity agent = reg.create();
    reg.emplace<Transform>(
        agent, Transform{vec3{12.0f * kCellSize, 10.5f * kCellSize,
                              floorTop + 0.9f},
                         g});
    reg.emplace<Velocity>(agent);
    reg.emplace<AABB>(agent, AABB{vec3{0.4f, 0.4f, 0.9f}});
    reg.emplace<GravityAffected>(agent);

    // Стальной шар летит в него на 10 м/с.
    Entity ball = reg.create();
    RigidBody rb;
    rb.radius = radius;
    rb.invMass = 1.0f / mass;
    rb.invInertia = 1.0f / (0.4f * mass * radius * radius);
    rb.restitution = 0.35f;
    rb.friction = 0.6f;
    reg.emplace<Transform>(
        ball, Transform{vec3{12.0f * kCellSize - 3.0f, 10.5f * kCellSize,
                             floorTop + 0.9f},
                        g});
    reg.emplace<Velocity>(ball, Velocity{vec3{10.0f, 0.0f, 0.0f}});
    reg.emplace<RigidBody>(ball, rb);

    for (int i = 0; i < kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);
    // Удар случился: Impact на агенте (урон посчитает impact_damage_step) и
    // шар не пролетел сквозь — его X левее агента.
    CHECK(reg.all_of<Impact>(agent));
    CHECK(reg.get<Impact>(agent).speed > 4.0f);
    CHECK(reg.get<Transform>(ball).pos.x <
          reg.get<Transform>(agent).pos.x);

    // Агент идёт в СПЯЩИЙ шар — тот просыпается и сдвигается.
    Registry reg2;
    Entity ball2 = reg2.create();
    RigidBody rb2 = rb;
    reg2.emplace<Transform>(
        ball2, Transform{vec3{10.5f * kCellSize, 10.5f * kCellSize,
                              floorTop + radius + 0.05f},
                         g});
    reg2.emplace<Velocity>(ball2);
    reg2.emplace<RigidBody>(ball2, rb2);
    for (int i = 0; i < 3 * kSimHz; ++i) rigid_body_step(reg2, stack, kSimDt);
    CHECK(reg2.get<RigidBody>(ball2).asleep);

    Entity walker = reg2.create();
    reg2.emplace<Transform>(
        walker, Transform{vec3{10.5f * kCellSize - 1.0f, 10.5f * kCellSize,
                               floorTop + 0.9f},
                          g});
    // Контроллерная скорость ходьбы, пишется каждый тик — как в игре.
    reg2.emplace<Velocity>(walker, Velocity{vec3{1.5f, 0.0f, 0.0f}});
    reg2.emplace<AABB>(walker, AABB{vec3{0.4f, 0.4f, 0.9f}});
    reg2.emplace<GravityAffected>(walker);
    const float ballX0 = reg2.get<Transform>(ball2).pos.x;
    for (int i = 0; i < kSimHz; ++i) {
        // Шаг агента двигает его сам (в игре — physics_step).
        reg2.get<Transform>(walker).pos.x += 1.5f * kSimDt;
        reg2.get<Velocity>(walker).v = vec3{1.5f, 0.0f, 0.0f};
        rigid_body_step(reg2, stack, kSimDt);
    }
    CHECK(!reg2.get<RigidBody>(ball2).asleep);
    CHECK(reg2.get<Transform>(ball2).pos.x > ballX0 + 0.1f);
}

// Инкремент 7 ([markoaudit/plans/ragdoll.md]): МАТЕРИАЛЬНАЯ ПАРА — отскок
// свойство пары, не тела. Один и тот же стальной шар: на бетоне (256) звенит,
// на щебне (24) глохнет — без ветки по виду поверхности.
static void test_rigid_material_pair_bounce() {
    auto rebound_apex = [](std::uint8_t mat) -> float {
        LevelStack stack;
        LayerId g = stack.push_layer();
        World& w = stack.layer(g);
        for (int y = 0; y < 20; ++y)
            for (int x = 0; x < 20; ++x)
                w.grid().fill_cell(x, y, 4, mat);

        Registry reg;
        const float floorTop = 5.0f * kCellSize;
        const float radius = 0.35f;
        const float mass =
            7800.0f * (4.0f / 3.0f) * 3.14159265f * radius * radius * radius;
        RigidBody rb;
        rb.radius = radius;
        rb.invMass = 1.0f / mass;
        rb.invInertia = 1.0f / (0.4f * mass * radius * radius);
        rb.restitution = 0.35f; // сталь — свойство ТЕЛА, поверхность решит пара
        rb.friction = 0.6f;
        Entity e = reg.create();
        // 0.8 м свободного падения: удар ~3.96 м/с — выше порога отскока.
        reg.emplace<Transform>(
            e, Transform{vec3{10.5f * kCellSize, 10.5f * kCellSize,
                              floorTop + radius + 0.8f},
                         g});
        reg.emplace<Velocity>(e);
        reg.emplace<RigidBody>(e, rb);

        bool contacted = false;
        float apex = 0.0f;
        for (int i = 0; i < 2 * kSimHz; ++i) {
            rigid_body_step(reg, stack, kSimDt);
            const float z = reg.get<Transform>(e).pos.z;
            if (!contacted && z < floorTop + radius + 0.02f) contacted = true;
            if (contacted)
                apex = std::max(apex, z - (floorTop + radius));
        }
        return apex;
    };

    // КОНСТАНТАМИ, не сырыми id: перенумерация словаря (снос extract,
    // 2026-11-08) сдвинула хвост на единицу и голое 15 стало НЕ щебнем —
    // ровно класс мины, от которого существуют kMat*-имена.
    const float onConcrete = rebound_apex(kMatConcrete); // hardness 256
    const float onRubble = rebound_apex(kMatRubble);     // щебень, hardness 24
    CHECK(onConcrete > 0.03f);                // на бетоне реально отскочил
    CHECK(onConcrete > onRubble + 0.05f);     // на щебне заметно глуше
}

// Трение воздуха ([sim/drag.h]): падение в пустой шахте тора КАПИТСЯ на
// терминальной скорости, а не разгоняется вечно. Полоса 50-60 м/с — приёмка
// владельца для тела 70 кг; она же и есть проводка-детектор: без трения 20 с
// свободного падения дают 196 м/с, и полоса рушится.
static void test_air_drag_terminal_velocity() {
    // Замкнутая форма шага: v' = v/(1 + q*|v|*h), точное решение dv/dt=-q|v|v.
    {
        vec3 v{100.0f, 0.0f, 0.0f};
        air_drag_step(v, 0.01f, 0.5f);
        CHECK_NEAR(v.x, 100.0f / (1.0f + 0.01f * 100.0f * 0.5f), 1e-3f);
        CHECK(v.y == 0.0f && v.z == 0.0f); // трение не выдумывает направлений
    }

    LevelStack stack;
    LayerId g = stack.push_layer(); // весь слой — воздух: шахта, wrap без дна
    Registry reg;
    Entity e = reg.create();
    Transform tr;
    tr.pos = vec3{64.0f, 64.0f, 64.0f};
    tr.layer = g;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e);  // дефолтное тело 0.8 x 0.8 x 1.8
    reg.emplace<Mass>(e);  // дефолтные 70 кг
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});

    for (int i = 0; i < 20 * kSimHz; ++i) physics_step(reg, stack, kSimDt);
    const float v20 = length(reg.get<Velocity>(e).v);
    CHECK(v20 > 50.0f);
    CHECK(v20 < 60.0f);

    // Ещё 20 с: кап, а не замедленный разгон.
    for (int i = 0; i < 20 * kSimHz; ++i) physics_step(reg, stack, kSimDt);
    const float v40 = length(reg.get<Velocity>(e).v);
    CHECK(std::fabs(v40 - v20) < 0.2f);
    // Неподвижная точка пары «гравитация, затем трение» — АНАЛИТИЧЕСКИЙ
    // терминал sqrt(g/q), точно при любом шаге (см. [sim/drag.h] почему).
    const float q = drag_q(AABB{}.half, Mass{}.kg);
    CHECK_NEAR(v40, std::sqrt(9.81f / q), 0.1f);
}

// The manifest's smooth step: one 0.25 m sub-voxel atom is walkable without a
// jump; two atoms are a wall. Exercised through the real physics_step.
static void test_step_up_one_atom() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, 1);
    // A one-atom ridge across the walker's path at x-cell 12: the TOP sub-voxel
    // layer of the (otherwise air) cells at z-cell 5... use the bottom layer.
    for (int y = 0; y < 20; ++y) {
        SubMask& m = w.grid().mask(12, y, 5);
        for (int sy = 0; sy < kSubDim; ++sy)
            for (int sx = 0; sx < kSubDim; ++sx)
                m.set(sub_bit(sx, sy, 0)); // one 0.25 m slab on the floor
        w.grid().set_cell(12, y, 5, 1);
    }
    // A two-atom ridge further along, at x-cell 15: must stay a wall.
    for (int y = 0; y < 20; ++y) {
        SubMask& m = w.grid().mask(15, y, 5);
        for (int sz = 0; sz < 2; ++sz)
            for (int sy = 0; sy < kSubDim; ++sy)
                for (int sx = 0; sx < kSubDim; ++sx)
                    m.set(sub_bit(sx, sy, sz));
        w.grid().set_cell(15, y, 5, 1);
    }

    Registry reg;
    Entity e = reg.create();
    Transform tr;
    tr.pos = vec3{10.5f * kCellSize, 10.5f * kCellSize, 5.0f * kCellSize + 0.5f};
    tr.layer = g;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{{0.2f, 0.2f, 0.4f}});
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});

    // Settle onto the floor first (grounded gates the step).
    for (int i = 0; i < kSimHz; ++i) physics_step(reg, stack, kSimDt);
    CHECK(reg.get<GravityAffected>(e).grounded);
    const float floorZ = reg.get<Transform>(e).pos.z;

    // Walk +x for 3 s: the one-atom ridge at cell 12 must be crossed smoothly.
    for (int i = 0; i < 3 * kSimHz; ++i) {
        reg.get<Velocity>(e).v.x = 2.0f;
        physics_step(reg, stack, kSimDt);
    }
    const vec3 stopped = reg.get<Transform>(e).pos;
    CHECK(stopped.x > 13.0f * kCellSize);          // crossed the one-atom ridge
    CHECK(stopped.x < 15.0f * kCellSize);          // held by the two-atom wall
    CHECK(stopped.z >= floorZ - 0.01f);            // never sank into the floor
    CHECK(reg.get<GravityAffected>(e).grounded);
    CHECK(!aabb_overlaps_solid(w, stopped, vec3{0.2f, 0.2f, 0.4f}));
}

// ХОД ПРОТИВ ВЕСА (CANON S30, вторая редакция): подъём = своя скорость ×
// min(1, F/(m·|g|)), сила — у опоры, что держит вес. Ноги берут ступень (атом),
// хват — вис на стене. Мгновенной ступеньки у тела с законом нет.
// Три гравитации — закон изотропен: «вверх» берётся из вектора, не из буквы Z.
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
                w.grid().fill_cell(x, y, z, 1); // пол: верх на высоте 40 атомов
            }
        for (int sd = 0; sd < kSides; ++sd) {
            for (int h = 5; h < 5 + (sc.stairs ? 0 : sc.wallCells); ++h) {
                cell(f, 12, sd, h, x, y, z);
                w.grid().fill_cell(x, y, z, 1); // стена поперёк хода
            }
            if (sc.ceiling)
                for (int wk = 9; wk <= 12; ++wk) {
                    cell(f, wk, sd, 6, x, y, z);
                    w.grid().fill_cell(x, y, z, 1); // потолок: над стеной ходу нет
                }
        }
        if (sc.stairs) {
            // Восемь ступеней по атому с проступью в АТОМ (45°, самая крутая
            // лестница, какую держит сетка), с клетки 12; за ними площадка
            // высотой в клетку до конца пола.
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
        // Быстрое тело (6 м/с, подъём ногами 3 м/с) за краем ступени не
        // подлетает: подъём гаснет без баллистики. Площадка — 48 атомов (12 м),
        // центр стоящего тела — 12.91 м; подлёт был бы 3²/2g ≈ 0.46 м.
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

// The universal stain layer ([world/stain.h]): additive per-atom RGB on solid
// sub-voxels — blood + urine mix by channel addition, air holds no paint.
static void test_stain_layer() {
    World w;
    w.grid().fill_cell(10, 10, 10, 1);

    // Air holds no paint; zero adds paint nothing.
    CHECK(stain_paint(w, 10, 10, 10, kStainBlood) == UINT32_MAX);
    CHECK(stain_paint(w, 10 * kSubDim, 10 * kSubDim, 10 * kSubDim,
                      StainRGB{}) == UINT32_MAX);

    // Paint one solid atom twice: channels ADD with saturation.
    const int g = 10 * kSubDim; // the cell's first atom, global sub coords
    const std::uint32_t ci = stain_paint(w, g, g, g, kStainBlood);
    CHECK(ci == macro_index(10, 10, 10));
    CHECK(stain_paint(w, g, g, g, kStainUrine) == ci);
    const auto* f = w.subfields().find<StainRGB>(kStainFieldName);
    CHECK(f != nullptr);
    const StainRGB s = f->at(ci, 0, StainRGB{});
    CHECK(s.r == 255); // 150 + 140 saturates
    CHECK(s.g == 132); // 12 + 120: emergent mix, no substance branch anywhere
    CHECK(s.b == 35);

    // Splatter against a wall: deterministic, paints, reports dirty cells.
    World v;
    for (int z = 8; z < 12; ++z)
        for (int y = 8; y < 12; ++y)
            v.grid().fill_cell(10, y, z, 1);
    std::vector<std::uint32_t> dirty;
    const vec3 at{9.0f * kCellSize, 10.0f * kCellSize, 10.0f * kCellSize};
    const std::int32_t a = stain_splat(v, at, vec3{1, 0, 0}, 4.0f, 16,
                                       kStainBlood, 777u, dirty);
    CHECK(a > 0);
    CHECK(!dirty.empty());
    std::vector<std::uint32_t> dirty2;
    World u;
    for (int z = 8; z < 12; ++z)
        for (int y = 8; y < 12; ++y)
            u.grid().fill_cell(10, y, z, 1);
    CHECK(stain_splat(u, at, vec3{1, 0, 0}, 4.0f, 16, kStainBlood, 777u,
                      dirty2) == a); // same seed, same bytes
}

// (test_fluid_conserves_mass УМЕР с fluid.cpp — чистка 2026-08-24: воду
// двигает мир-автомат, масс-инвариант живёт в medium_test на настоящем
// SPIR-V.)

// The diffusion danger/scent field (increment D): a source spreads to its open
// neighbours, wraps across the torus seam, is blocked by walls (no flux), yields
// a flee gradient, steps deterministically, and decays toward zero without a
// source. It is stepped like fluid but is NOT mass-conserving (it evaporates).
static void test_diffusion() {
    auto total = [](const Field<float>& f) {
        double s = 0;
        for (float v : f.data()) s += v;
        return s;
    };

    // 1) One step spreads a central spike symmetrically to its 6 neighbours, and
    //    total mass drops (evaporation) but stays positive.
    {
        World w; // all air
        auto& f = w.fields().get_or_create<float>("danger", 0.0f);
        f.at(64, 64, 64) = 100.0f;
        const double before = total(f);
        diffusion_step(w);
        CHECK(f.at(64, 64, 64) < 100.0f);
        const float nb = f.at(65, 64, 64);
        CHECK(nb > 0.0f);
        CHECK(f.at(63, 64, 64) == nb); // symmetric on every face
        CHECK(f.at(64, 65, 64) == nb);
        CHECK(f.at(64, 63, 64) == nb);
        CHECK(f.at(64, 64, 65) == nb);
        CHECK(f.at(64, 64, 63) == nb);
        const double after = total(f);
        CHECK(after < before && after > 0.0);
    }

    // 2) Periodic on the torus: a spike at x=0 leaks across the seam to x=127.
    {
        World w;
        auto& f = w.fields().get_or_create<float>("danger", 0.0f);
        f.at(0, 10, 10) = 50.0f;
        diffusion_step(w);
        CHECK(f.at(127, 10, 10) > 0.0f); // wrapped -x neighbour received flux
    }

    // 3) Walls block flux (no-flux boundary): a fully-solid neighbour receives
    //    nothing and holds nothing, while the open neighbours still take their
    //    share.
    {
        World w;
        w.grid().fill_cell(65, 64, 64, 1); // wall the +x neighbour of the source
        auto& f = w.fields().get_or_create<float>("danger", 0.0f);
        f.at(64, 64, 64) = 100.0f;
        diffusion_step(w);
        CHECK(f.at(65, 64, 64) == 0.0f); // wall holds nothing
        CHECK(f.at(63, 64, 64) > 0.0f);  // the open -x side still receives
    }

    // 3б) ЛЕПЛЕНАЯ стена глушит поток (§60/К1-10): стенка в ОДИН субвоксель
    //     на грани (слой sx=7 соседа +x) — клетка на 7/8 воздух, прежний
    //     клеточный предикат её не видел, и запах тёк сквозь. Гранный гейт
    //     обязан держать: за стеной ноль, при этом сама клетка-стенка держит
    //     поле с открытой стороны (ёмкость и поток — разные вопросы).
    {
        World w;
        w.grid().set_cell(65, 64, 64, 1);
        for (int sy = 0; sy < kSubDim; ++sy)
            for (int sz = 0; sz < kSubDim; ++sz)
                w.grid().mask(65, 64, 64).set(sub_bit(7, sy, sz));
        auto& f = w.fields().get_or_create<float>("danger", 0.0f);
        f.at(64, 64, 64) = 100.0f;
        // РОВНО ДВА шага, и оба края вилки испытаны вживую: один шаг слеп
        // (запах ещё не дошёл до стенки — прошёл бы и клеточный гейт), а с
        // четырёх запах честно ОБТЕКАЕТ одиночную панель по открытым соседям
        // (кратчайший обход 64→y±1→…→66 = 4 шага — стена не герметик, и это
        // правильно). Утечка СКВОЗЬ гейт случилась бы на втором шаге.
        for (int s = 0; s < 2; ++s) diffusion_step(w);
        CHECK(f.at(65, 64, 64) > 0.0f);  // в клетку-стенку запах входит...
        CHECK(f.at(66, 64, 64) == 0.0f); // ...но сквозь слой sx=7 не выходит
        CHECK(f.at(63, 64, 64) > 0.0f);  // открытая сторона живёт
        // И градиент через глухую грань не смотрит: на дальней стороне
        // стены поле плоское — бежать «от запаха за стеной» не от чего.
        const vec3 g2 = diffusion_gradient(f, w.grid(), 66, 64, 64);
        CHECK(g2.x == 0.0f && g2.y == 0.0f && g2.z == 0.0f);
    }

    // 4) Flee gradient: after diffusing a spike, danger falls with distance, so at
    //    a cell on the +x side the gradient points back toward the source (-x) and
    //    an agent flees along -gradient (+x, away). Symmetric axes read ~0.
    {
        World w;
        auto& f = w.fields().get_or_create<float>("danger", 0.0f);
        f.at(64, 64, 64) = 100.0f;
        for (int s = 0; s < 8; ++s) diffusion_step(w);
        const vec3 grad = diffusion_gradient(f, w.grid(), 68, 64, 64);
        CHECK(grad.x < 0.0f);                       // danger increases toward -x
        CHECK(grad.y < 1e-6f && grad.y > -1e-6f);   // symmetric off-axis
        CHECK(grad.z < 1e-6f && grad.z > -1e-6f);
    }

    // 5) Deterministic: two identical seedings step bit-identically.
    {
        World a, b;
        auto seed = [](World& w) {
            auto& f = w.fields().get_or_create<float>("danger", 0.0f);
            f.at(64, 64, 64) = 100.0f;
            f.at(20, 30, 40) = 40.0f;
        };
        seed(a);
        seed(b);
        for (int s = 0; s < 16; ++s) { diffusion_step(a); diffusion_step(b); }
        const Field<float>* fa = a.fields().find<float>("danger");
        const Field<float>* fb = b.fields().find<float>("danger");
        CHECK(fa != nullptr && fb != nullptr);
        CHECK(fa->data().size() == fb->data().size());
        CHECK(std::memcmp(fa->data().data(), fb->data().data(),
                          fa->data().size() * sizeof(float)) == 0);
    }

    // 6) Stable + decaying: with no fresh source the total never grows and trends
    //    well below the initial mass (evaporation wins; no blow-up).
    {
        World w;
        auto& f = w.fields().get_or_create<float>("danger", 0.0f);
        f.at(64, 64, 64) = 10.0f;
        double prev = 1e30;
        for (int s = 0; s < 50; ++s) {
            diffusion_step(w);
            const double t = total(f);
            CHECK(t <= prev + 1e-3); // monotone non-increasing (stability + decay)
            prev = t;
        }
        CHECK(prev < 10.0); // decayed below where it started
    }
}

static void test_camera_component_is_movable() {
    Registry reg;
    // No camera yet.
    CameraMatrices none = compute_camera(reg, 1.0f);
    CHECK(!none.valid);

    Entity a = reg.create();
    reg.emplace<Transform>(a, Transform{vec3{1, 2, 3}, 0});
    reg.emplace<CameraTag>(a, CameraTag{});
    CameraMatrices m = compute_camera(reg, 1.777f);
    CHECK(m.valid);
    CHECK_NEAR(m.eye.x, 1.0f, 1e-4f);
}

// Стереопара ([sim/camera.h]) — ЗАГОТОВКА: к пассам не подключена (решение
// владельца 2026-09-12), но математика лежит под гейтом, иначе подключать
// будет нечего и придётся выводить заново. Проверяется то, в чём стерео и
// ломается: база разводится по ПРАВОМУ вектору взгляда, оси глаз ПАРАЛЛЕЛЬНЫ,
// расстояние между зрачками равно ровно IPD, и оба глаза — это всё ещё та же
// камера, что отдаёт compute_camera.
// Раскладка SBS-кадра ([render/stereo_layout.h]) — три места, где стерео
// ломается целочисленной арифметикой, и ни одно не видно иначе как глазами на
// живом кадре: полоса по шву, съехавший на пиксель свет у одного глаза,
// пропавший объект из-за чужого фрустума отбора.
static void test_stereo_frame_layout_tiles_exactly() {
    using namespace giga::gpu;

    // Один глаз — весь кадр: моно-путь обязан остаться нетронутым.
    ScreenRect mono = stereo_eye_rect(1920, 1080, 0, 1);
    CHECK(mono.x == 0 && mono.y == 0 && mono.w == 1920 && mono.h == 1080);

    // ЧЁТНАЯ ширина: половины равны и стыкуются без зазора и нахлёста.
    ScreenRect l = stereo_eye_rect(1920, 1080, 0, 2);
    ScreenRect r = stereo_eye_rect(1920, 1080, 1, 2);
    CHECK(l.x == 0 && l.w == 960);
    CHECK(r.x == 960 && r.w == 960);
    CHECK(l.x + l.w == r.x);          // без зазора
    CHECK(r.x + r.w == 1920);         // без недокрытия
    CHECK(l.h == 1080 && r.h == 1080);

    // НЕЧЁТНАЯ ширина — тот случай, ради которого проверка и написана.
    // Лишний столбец обязан достаться ровно одному глазу.
    for (int w = 1279; w <= 1285; w += 2) {
        ScreenRect a = stereo_eye_rect(w, 720, 0, 2);
        ScreenRect b = stereo_eye_rect(w, 720, 1, 2);
        CHECK(a.x == 0);
        CHECK(a.x + a.w == b.x);      // стык
        CHECK(b.x + b.w == w);        // покрытие
        CHECK(a.w > 0 && b.w > 0);    // ни один глаз не схлопнут
        CHECK(b.w - a.w == 1);        // лишний столбец — правому, и ровно один
    }

    // ПОЛУРЕЗНЫЙ СВЕТ. Цель размером (N+1)/2; прямоугольники глаз обязаны
    // замостить её так же точно, иначе у одного глаза свет съезжает.
    for (int w : {1920, 1921, 1280, 1281}) {
        const int hw = (w + 1) / 2;
        ScreenRect hl = half_res_rect(stereo_eye_rect(w, 1080, 0, 2));
        ScreenRect hr = half_res_rect(stereo_eye_rect(w, 1080, 1, 2));
        CHECK(hl.x == 0);
        CHECK(hl.x + hl.w == hr.x);
        CHECK(hr.x + hr.w == hw);
    }

    // И несущее свойство: фрагмент глаза попадает в прямоугольник СВОЕГО
    // глаза при отображении floor(x/2), которым его читает шейдер. Проверяются
    // КРАЯ (там и ломается) плюс редкая сетка внутри — перебор по каждому
    // пикселю дал бы тысячи проверок в пине и ничего сверх этого.
    for (int w : {1920, 1921}) {
        for (int eye = 0; eye < 2; ++eye) {
            ScreenRect full = stereo_eye_rect(w, 16, eye, 2);
            ScreenRect half = half_res_rect(full);
            const int last = full.x + full.w - 1;
            for (int x : {full.x, full.x + 1, last - 1, last,
                          full.x + full.w / 3, full.x + full.w / 2}) {
                const int hx = x / 2; // floor: x неотрицателен
                CHECK(hx >= half.x && hx < half.x + half.w);
            }
        }
    }

    // Моно-путь через half_res_rect — тот же полукадр, что и был.
    ScreenRect hmono = half_res_rect(ScreenRect{0, 0, 1920, 1080});
    CHECK(hmono.x == 0 && hmono.y == 0 && hmono.w == 960 && hmono.h == 540);
}

static void test_stereo_cull_frustum_covers_both_eyes() {
    using namespace giga::gpu;

    // Отбор без стерео ничего не отодвигает.
    CHECK(stereo_cull_pullback(0.0f, 1.6f) == 0.0f);

    // ВЫВОД d = ipd / (2·tg(fovX/2)), где projM0 = 1/tg(fovX/2).
    const float fovY = 1.2f;      // дефолт CameraTag ([ecs/components.h])
    const float aspect = 0.888f;  // полукадр 16:9
    const float projM0 = (1.0f / std::tan(fovY * 0.5f)) / aspect;
    const float ipd = 0.064f;
    const float d = stereo_cull_pullback(ipd, projM0);
    CHECK(d > 0.0f);

    // НЕСУЩЕЕ СВОЙСТВО, а не совпадение числа: на ЛЮБОЙ дистанции отодвинутый
    // фрустум обязан быть не уже, чем фрустум сдвинутого вбок глаза. Если
    // формулу подменят «на глаз выбранным» числом меньше нужного — здесь
    // покраснеет, и покраснеет первой же дистанцией.
    const float t = 1.0f / projM0; // tg(fovX/2)
    for (float z = 0.0f; z <= 200.0f; z += 6.25f) {
        const float pulled = (z + d) * t; // полуширина отодвинутого
        const float needed = z * t + ipd * 0.5f; // полуширина глаза
        CHECK(pulled >= needed - 1e-5f);
    }
    // И обратная полярность: НЕДОСТАТОЧНЫЙ отодвиг свойство нарушает —
    // значит проверка выше действительно что-то держит.
    const float tooSmall = d * 0.5f;
    CHECK((0.0f + tooSmall) * t < 0.0f * t + ipd * 0.5f);
}

static void test_stereo_camera_splits_by_ipd() {
    Registry reg;
    // Нет камеры — нет пары. Обратная полярность к «valid по умолчанию».
    CHECK(!compute_stereo_camera(reg, 1.0f).valid);

    Entity a = reg.create();
    reg.emplace<Transform>(a, Transform{vec3{10, 20, 30}, 0});
    CameraTag tag{};
    tag.yaw = 0.0f; // взгляд вдоль +X; правый вектор при верхе +Z — это -Y
    tag.pitch = 0.0f;
    reg.emplace<CameraTag>(a, tag);

    const float ipd = 0.064f;
    StereoCameraMatrices s = compute_stereo_camera(reg, 0.888f, ipd);
    CHECK(s.valid && s.left.valid && s.right.valid);

    // Зрачки разведены ровно на IPD — ни на половину, ни на две.
    const vec3 sep = s.right.eye - s.left.eye;
    CHECK_NEAR(length(sep), ipd, 1e-5f);

    // Разведены по ПРАВОМУ вектору: при взгляде вдоль +X и верхе +Z правый
    // глаз стоит ниже по Y. Перепутанный знак меняет глаза местами — картинка
    // «читается», но глубина выворачивается наизнанку, и заметить это можно
    // только шлемом на голове. Поэтому знак пинится здесь.
    CHECK_NEAR(sep.x, 0.0f, 1e-5f);
    CHECK(sep.y < 0.0f);
    CHECK_NEAR(sep.z, 0.0f, 1e-5f);

    // Центр пары — ровно монокулярный глаз: стерео не уводит голову вбок.
    CameraMatrices mono = compute_camera(reg, 0.888f);
    const vec3 mid = (s.left.eye + s.right.eye) * 0.5f;
    CHECK_NEAR(length(mid - mono.eye), 0.0f, 1e-5f);

    // Оси ПАРАЛЛЕЛЬНЫ (никакого toe-in) и совпадают с монокулярной.
    CHECK_NEAR(length(s.left.forward - s.right.forward), 0.0f, 1e-6f);
    CHECK_NEAR(length(s.left.forward - mono.forward), 0.0f, 1e-6f);

    // Нулевой IPD схлопывает пару в одну точку — монокуляр как предельный
    // случай, а не отдельная ветка кода.
    StereoCameraMatrices flat = compute_stereo_camera(reg, 0.888f, 0.0f);
    CHECK_NEAR(length(flat.right.eye - flat.left.eye), 0.0f, 1e-6f);

    // Взгляд В ЗЕНИТ: cross(fwd, up) вырождается, и наивная реализация
    // разводит глаза в NaN. Ось обязана найтись, база — остаться равной IPD.
    reg.get<CameraTag>(a).pitch = 1.5707963f;
    StereoCameraMatrices up = compute_stereo_camera(reg, 0.888f, ipd);
    CHECK(up.valid);
    const vec3 upSep = up.right.eye - up.left.eye;
    CHECK_NEAR(length(upSep), ipd, 1e-4f);
    CHECK(upSep.x == upSep.x); // NaN != NaN — ловит вырождение напрямую
}

// The bake-time job system (src/core/jobs.h). Its whole contract is that a
// parallel run over disjoint indices equals the serial run — deterministic, not
// merely "eventually the same".
static void test_parallel_for() {
    const int n = 10000;
    std::vector<int> a(n, -1);
    parallel_for(n, [&a](int i) { a[i] = i * i; });
    for (int i = 0; i < n; ++i) CHECK(a[i] == i * i);

    // Degenerate ranges are safe: n<=0 never calls the body, n==1 calls once.
    parallel_for(0, [](int) { CHECK(false); }); // body must never run
    int calls = 0, last = -1;
    parallel_for(1, [&](int i) { ++calls; last = i; });
    CHECK(calls == 1 && last == 0);

    // A forced single worker gives the identical result to the multi-thread run.
    std::vector<int> b(n, -1);
    parallel_for(n, [&b](int i) { b[i] = i * i; }, /*threads=*/1);
    CHECK(a == b);
}

// ЛЕПЛЕНАЯ СТЕНА (§60/К1-10, эпик occupancy) — ЗАКОН ПРОХОДИМОСТИ, А НЕ БЕЙК.
//
// Плоскость x=32 из стенок толщиной в ОДИН субвоксель (sx=3, середина младшей
// половины): ни одна клетка не полная, но переходы 31→32 глухие для любого
// габарита. Прежний поклеточный закон `!mask.full()` эту стену не видел вовсе и
// вёл толпу сквозь неё — ровно тот дефект, которым эпик occupancy и закрывался.
//
// ЭТОТ ПИН ПЕРЕЖИЛ РЕШЁТКУ. До 2026-10-12 он спрашивался ЧЕРЕЗ решёточный бейк
// (геодезия ребра обязана была дать 96 клеток обхода вместо 32 насквозь, и
// спуск по полю потока — 111 шагов). Бейк снесён (§88/F.2 шаг 3), а закон —
// нет: он живёт в `ClearanceField`, которым теперь пекутся зоны, и спрашивать
// его надо У НЕГО, а не у чужого потребителя. Проверка стала СИЛЬНЕЕ: бейк
// отвечал о геодезии, то есть мог бы случайно обойти стену по другой причине, а
// гранный клиренс отвечает о САМОЙ грани.
static void test_nav_subvoxel_wall() {
    MacroGrid g;
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y) {
            g.set_cell(32, y, z, kMatConcrete);
            SubMask& m = g.mask(32, y, z);
            for (int sz = 0; sz < kSubDim; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    m.set(sub_bit(3, sy, sz));
        }

    // Ни одна клетка стены НЕ ПОЛНАЯ — то есть прежний клеточный закон держал
    // бы её проходимой, и именно это делало стену невидимой для нава.
    CHECK(!g.mask(32, 16, 16).full());

    ClearanceField c;
    c.build(g);
    // Габарит — тело NPC (4 субвокселя; вывод у потребителя, [game/embody.h]).
    // Переход 31→32 СКВОЗЬ стену закрыт: клиренс грани меньше габарита.
    CHECK(c.at(31, 16, 16, 1) < 4);
    // А переход вдоль стены (31→31 по y) — открыт: стена глуха поперёк, не вдоль.
    CHECK(c.at(31, 16, 16, 3) >= 4);
}


// mat4_lookAt's basis, and the degenerate case that used to collapse it. The
// pre-guard code did `normalize(cross(f, up))` unconditionally: when f is
// parallel or anti-parallel to up the cross vanishes, normalize() returns
// {0,0,0} (math.h:29-32 substitutes no axis), and s, then u = cross(s,f), then
// the whole rotation basis went to zeros — a singular view matrix. Under a
// gravity-derived up, "looking along gravity" is the COMMON case, not an exotic
// one, so this is asserted as the property that actually broke: the three
// rotation rows must be unit-length and mutually perpendicular.
// CANON S28: многочастное тело раскладывается в СВОЁМ кадре (низ — из
// гравитации, перёд — из взгляда), а не по мировым осям. Поворот из трёх
// осей обязан вернуть эти оси — на всех четырёх ветвях Шеппарда (след > 0 и
// по ветви на каждую доминирующую диагональ), иначе часть тела ляжет не туда
// только при одной из шести гравитаций.
static void test_quat_from_basis() {
    auto check_frame = [](vec3 x, vec3 y, vec3 z) {
        const quat q = quat_from_basis(x, y, z);
        const vec3 rx = quat_rotate(q, vec3{1, 0, 0});
        const vec3 ry = quat_rotate(q, vec3{0, 1, 0});
        const vec3 rz = quat_rotate(q, vec3{0, 0, 1});
        CHECK_NEAR(length(rx - x), 0.0f, 1e-4f);
        CHECK_NEAR(length(ry - y), 0.0f, 1e-4f);
        CHECK_NEAR(length(rz - z), 0.0f, 1e-4f);
    };
    // Тождество — ветвь «след > 0».
    check_frame({1, 0, 0}, {0, 1, 0}, {0, 0, 1});
    // Пол-оборота вокруг каждой оси: след −1, доминирует одна диагональ —
    // по ветви на каждую.
    check_frame({1, 0, 0}, {0, -1, 0}, {0, 0, -1});
    check_frame({-1, 0, 0}, {0, 1, 0}, {0, 0, -1});
    check_frame({-1, 0, 0}, {0, -1, 0}, {0, 0, 1});
    // Шесть гравитаций: «верх» по каждой полуоси, перёд — по касательной.
    const vec3 ups[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                         {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const vec3& up : ups) {
        const vec3 ref = std::fabs(up.z) > 0.5f ? vec3{1, 0, 0}
                                                : vec3{0, 0, 1};
        // Взгляд под произвольным углом в касательной плоскости.
        for (int k = 0; k < 8; ++k) {
            const float a = 0.785398f * static_cast<float>(k) + 0.1f;
            const vec3 t1 = ref;
            const vec3 t2 = cross(up, ref);
            const vec3 fwd = t1 * std::cos(a) + t2 * std::sin(a);
            check_frame(fwd, cross(up, fwd), up);
        }
    }
}

static void test_mat4_lookAt() {
    // The rotation rows of the column-major view matrix: right (s), up (u) and
    // -forward. Read as rows because the matrix is stored column-major for GLSL.
    auto row_right = [](const mat4& m) { return vec3{m.m[0], m.m[4], m.m[8]}; };
    auto row_up    = [](const mat4& m) { return vec3{m.m[1], m.m[5], m.m[9]}; };
    auto row_back  = [](const mat4& m) { return vec3{m.m[2], m.m[6], m.m[10]}; };

    auto check_orthonormal = [&](const mat4& m) {
        const vec3 s = row_right(m), u = row_up(m), b = row_back(m);
        CHECK_NEAR(length(s), 1.0f, 1e-4f);   // all three zero before the guard
        CHECK_NEAR(length(u), 1.0f, 1e-4f);
        CHECK_NEAR(length(b), 1.0f, 1e-4f);
        CHECK_NEAR(dot(s, u), 0.0f, 1e-4f);   // mutually perpendicular
        CHECK_NEAR(dot(s, b), 0.0f, 1e-4f);
        CHECK_NEAR(dot(u, b), 0.0f, 1e-4f);
    };

    // THE REGRESSION CASES. Straight down and straight up the reference up axis:
    // cross(f, up) is exactly {0,0,0} both times, so the old code returned a
    // basis of zeros and length(s) == length(u) == 0 failed here.
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{0, 0, -1}, vec3{0, 0, 1}));
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{0, 0, 1}, vec3{0, 0, 1}));

    // Ordinary directions — well clear of the threshold, so the guard must not
    // change them. These passed before the fix and still have to.
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{1, 0, 0}, vec3{0, 0, 1}));
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{0, 1, 0}, vec3{0, 0, 1}));
    check_orthonormal(mat4_lookAt(vec3{1, 2, 3}, vec3{2, 3, 4}, vec3{0, 0, 1}));

    // Near-degenerate, and the reason the old defect was survivable in practice:
    // src/game/player_command.cpp clamps pitch to +-1.5533 rad (~89 deg), so a
    // real mouselook frame looking "straight up" is f ~ {0.0175, 0, 0.9998}.
    // |cross(f, up)| is then ~0.0175 — 3.06e-4 squared, still 306x the 1e-6
    // threshold — so this takes the ORDINARY path, not the fallback. It is the
    // boundary the clamp buys, pinned so that widening the clamp or the
    // threshold without re-reading this cannot go unnoticed.
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{0.0175f, 0, 0.9998f},
                                  vec3{0, 0, 1}));
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{0.0175f, 0, -0.9998f},
                                  vec3{0, 0, 1}));

    // Non-NegZ gravity regimes. The engine runs 8 of them and "up" is not always
    // Z, so the collapse was reachable on every axis, not just the Z one. Each of
    // these four is exactly parallel/anti-parallel and so hit the same zero basis.
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{1, 0, 0}, vec3{1, 0, 0}));
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{-1, 0, 0}, vec3{1, 0, 0}));
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{0, 1, 0}, vec3{0, 1, 0}));
    check_orthonormal(mat4_lookAt(vec3{0, 0, 0}, vec3{0, -1, 0}, vec3{0, 1, 0}));

    // NON-UNIT up — the case that pins WHICH quantity the guard measures. up is a
    // public parameter and is not required to be unit-length, so a guard written
    // against dot(f, up) would be reading a number scaled by |up| and compare it
    // to a threshold calibrated for 1.
    //
    // Orthonormality alone cannot catch that mistake: a wrongly-taken fallback
    // still returns an orthonormal basis, just a differently-rolled one. So the
    // discriminating assertion is that the guard did NOT fire — on the ordinary
    // path s = normalize(cross(f, up)) is perpendicular to up BY CONSTRUCTION,
    // whereas the fallback's s = normalize(cross(f, alt)) is not.
    auto check_up_respected = [&](const mat4& m, vec3 up) {
        CHECK_NEAR(dot(row_right(m), normalize(up)), 0.0f, 1e-4f);
    };
    const vec3 tallUp{0, 0, 10};
    const mat4 perp = mat4_lookAt(vec3{0, 0, 0}, vec3{1, 0, 0}, tallUp);
    check_orthonormal(perp);
    check_up_respected(perp, tallUp);
    const mat4 perpOff = mat4_lookAt(vec3{5, 5, 5}, vec3{6, 5, 5}, vec3{0, 0, 100});
    check_orthonormal(perpOff);
    check_up_respected(perpOff, vec3{0, 0, 100});
    // The one that actually separates |cross| from dot: f is 0.8 aligned with the
    // up AXIS, so dot(f, up) == 8 — far past any unit-calibrated threshold — while
    // |cross(f, up)| == 6 and the basis is perfectly well-conditioned. A dot-based
    // guard fires here and rolls the camera; the |cross| guard leaves it alone.
    const mat4 tilted = mat4_lookAt(vec3{0, 0, 0}, vec3{0.6f, 0, 0.8f}, tallUp);
    check_orthonormal(tilted);
    check_up_respected(tilted, tallUp);
}

// Line of sight — the first LOS primitive in the tree ([world/los.h]).
//
// Written against the four things that make a voxel raycast wrong rather than
// against "does it return true in a room": the endpoint cells, the toroidal seam,
// the axes, and the diagonal that clips a corner.
static void test_los() {
    // Клеточный los_clear/los_blockers СНЕСЁН (§60, 2026-08-26): свойства
    // (изотропия, шов, старт-в-материи) переезжают на ЖИВОЙ примитив —
    // sub_march / sub_thickness_cells; консумеры (осколки, звук) ходят ими.
    MacroGrid g;
    const float c = kCellSize;   // 2 m
    auto mid = [&](int cx, int cy, int cz) {
        return vec3{(cx + 0.5f) * c, (cy + 0.5f) * c, (cz + 0.5f) * c};
    };
    SubRayHit hit;

    // Открытый воздух чист в обе стороны; толщина материи нулевая.
    CHECK(!sub_march(g, mid(10, 10, 10), mid(20, 10, 10), hit));
    CHECK(!sub_march(g, mid(20, 10, 10), mid(10, 10, 10), hit));
    CHECK(sub_thickness_cells(g, mid(10, 10, 10), mid(20, 10, 10)) == 0);

    // ОДНА клетка стены блокирует — на каждой оси одним и тем же кодом
    // (изотропия: ни одна буква не особенная, [problems.md] §34); снятие
    // стены возвращает простреливаемость; толщина полной клетки пути == 1.
    for (int a = 0; a < 3; ++a) {
        MacroGrid w;
        int lo[3] = {10, 10, 10};
        int hi[3] = {10, 10, 10};
        int wall[3] = {10, 10, 10};
        lo[a] = 8;
        hi[a] = 12;
        wall[a] = 10;
        w.fill_cell(wall[0], wall[1], wall[2], kMatConcrete);
        const vec3 A = mid(lo[0], lo[1], lo[2]);
        const vec3 B = mid(hi[0], hi[1], hi[2]);
        CHECK(sub_march(w, A, B, hit));
        CHECK(sub_march(w, B, A, hit)); // symmetric
        CHECK(sub_thickness_cells(w, A, B) == 1);
        w.clear_cell(wall[0], wall[1], wall[2]);
        CHECK(!sub_march(w, A, B, hit));
    }

    // СТАРТ В МАТЕРИИ: пуля, рождённая в тверди, стопится ею (t=0, грани
    // входа нет) — противоположно правилу концов покойного los_clear, и
    // это НЕ случайность (см. шапку los.h): марш отвечает «первое
    // касание», не «что стоит между».
    {
        MacroGrid w;
        w.fill_cell(10, 10, 10, kMatConcrete);
        CHECK(sub_march(w, mid(10, 10, 10), mid(14, 10, 10), hit));
        CHECK(hit.t == 0.0f);
        CHECK(hit.axis == -1);
    }

    // ШОВ ТОРА: потребитель марширует к БЛИЖАЙШЕМУ образу (сегмент даётся
    // как есть — так ходит снарядный интегратор): стена на КОРОТКОМ пути
    // блокирует, на длинном — нет. Оси x и z одним кодом (z заворачивает,
    // [AGENTS.md]).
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
        // wrap_delta_f(a, b) = b - a обёрнутое (см. core/wrap.h).
        Bnear.x += wrap_delta_f(A.x, Bfar.x, kWorldExtent);
        Bnear.y += wrap_delta_f(A.y, Bfar.y, kWorldExtent);
        Bnear.z += wrap_delta_f(A.z, Bfar.z, kWorldExtent);
        MacroGrid w;
        CHECK(!sub_march(w, A, Bnear, hit));
        w.fill_cell(wall[0], wall[1], wall[2], kMatConcrete);
        CHECK(sub_march(w, A, Bnear, hit));
        MacroGrid w2;
        int far3[3] = {10, 10, 10};
        far3[a] = 64;
        w2.fill_cell(far3[0], far3[1], far3[2], kMatConcrete);
        CHECK(!sub_march(w2, A, Bnear, hit));
    }

    // ДИАГОНАЛЬ через угол: сегмент проходит ровно между двумя твёрдыми
    // клетками — реализация, шагающая по одной оси и не посещающая обе
    // граничные, проскользнула бы.
    {
        MacroGrid w;
        w.fill_cell(11, 10, 10, kMatConcrete);
        w.fill_cell(10, 11, 10, kMatConcrete);
        CHECK(sub_march(w, mid(10, 10, 10), mid(11, 11, 10), hit));
    }
    std::printf("[los] sub_march: 3 оси, старт-в-материи, шов, диагональ\n");
}

int main() {
    test_wrap();
    test_los();
    test_nearest_image();
    test_mat4_lookAt();
    test_quat_from_basis();
    test_submask();
    test_grid_toroidal();
    test_fields();
    test_level_stack();
    test_aabb_overlap();
    test_physics_lands_on_floor();
    test_put_atom_verb();
    test_unstick_from_solid();
    test_buoyancy();
    test_rigid_ball_settles_and_sleeps();
    test_rigid_box_lies_flat();
    test_rigid_chain_hangs_and_cuts();
    test_rigid_chain_sleeps_on_floor();
    test_rigid_point_joint_holds_a_lever();
    test_rigid_ball_ball_wakes_and_stacks();
    test_rigid_prop_hits_agent_and_agent_kicks();
    test_rigid_material_pair_bounce();
    test_air_drag_terminal_velocity();
    test_diffusion();
    test_camera_component_is_movable();
    test_stereo_camera_splits_by_ipd();
    test_stereo_frame_layout_tiles_exactly();
    test_stereo_cull_frustum_covers_both_eyes();
    test_parallel_for();
    test_nav_subvoxel_wall();
    test_destruct_all();

    test_step_up_one_atom();
    test_climb_law();
    test_stain_layer();
    test_props_all();
    test_surface_all();
    test_clearance_all();
    // ПОРЯДОК ЗНАЧИМ: пузырь рагдоллов — ПЕРЕД сюитой присутствия, потому что
    // та зовёт presence_reset(), а решатель рагдоллов кэширует свой id. Кэш
    // теперь проверяется поколением таблицы ([sim/presence.h]
    // presence_generation), так что порядок — страховка, а не единственная
    // защита: обе половины держат это вместе.
    test_ragdoll_bubble_all();
    test_presence_all();
    std::printf("%d/%d checks passed\n", g_checks - g_fails, g_checks);
    if (g_fails) {
        std::printf("FAILED (%d)\n", g_fails);
        return 1;
    }
    std::printf("OK\n");
    return 0;
}
