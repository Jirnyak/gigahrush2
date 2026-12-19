#include <limits>

#include "world/matter_stamp.h"

namespace {

static void isotropy_set_regime(World& w, GravityRegime r,
                                vec3 customVec = vec3{-9.81f, 0.4f, -0.3f}) {
    const CellStep d = regime_down(r);
    w.gravity().regime = r;
    w.gravity().global =
        r == GravityRegime::Custom
            ? customVec
            : vec3{static_cast<float>(d.x) * 9.81f,
                   static_cast<float>(d.y) * 9.81f,
                   static_cast<float>(d.z) * 9.81f};
}

static void isotropy_frame_cell(const GravityFrame& f, int a, int b, int h,
                                int out[3]) {
    out[f.tanA] = wrap_macro(a);
    out[f.tanB] = wrap_macro(b);
    out[f.axis] = wrap_macro(h);
}

static void test_isotropy_surface_and_floor_standable_six_axes() {
    const GravityRegime regimes[6] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ,
    };

    for (GravityRegime r : regimes) {
        World w;
        isotropy_set_regime(w, r);
        const GravityFrame f = steer_frame_of(&w.gravity());

        const int s[3] = {30, 30, 30};
        w.grid().fill_cell(s[0], s[1], s[2], material_row("concrete"));

        const std::uint8_t upFace = anchor_face_pack(f.axis, f.upSign);
        const SurfaceFace sf = surface_face_at(w, s[0], s[1], s[2], upFace);
        CHECK(sf.columns == 64);
        CHECK(sf.layer == static_cast<std::uint8_t>(f.upSign > 0 ? kSubDim - 1 : 0));

        int stand[3] = {s[0], s[1], s[2]};
        stand[f.axis] = wrap_macro(stand[f.axis] + f.upSign);
        int under[3] = {s[0], s[1], s[2]};
        under[f.axis] = wrap_macro(under[f.axis] - f.upSign);

        CHECK(floor_standable(w, stand[0], stand[1], stand[2]));
        CHECK(!floor_standable(w, under[0], under[1], under[2]));
        CHECK(!floor_standable(w, 60, 60, 60));
    }

    {
        World wc;
        isotropy_set_regime(wc, GravityRegime::Custom, vec3{-9.0f, 1.2f, -2.0f});
        wc.grid().fill_cell(40, 40, 40, material_row("concrete"));
        CHECK(floor_standable(wc, 41, 40, 40));
        CHECK(!floor_standable(wc, 39, 40, 40));
        CHECK(!floor_standable(wc, 40, 40, 41));
        CHECK(!floor_standable(wc, 60, 60, 60));
    }
}

static void test_isotropy_guarded_matter_write_and_settle() {
    World w;
    CHECK(materialize_sub_page(w, kMacroCells) == nullptr);
    CHECK(!settle_sub_page(w, kMacroCells));

    {
        const std::size_t ci = macro_index(12, 13, 14);
        CellType* pg = materialize_sub_page(w, ci);
        CHECK(pg != nullptr);
        for (int b = 0; b < kSubVoxels; ++b) pg[b] = material_row("concrete");
        w.grid().mask(12, 13, 14).set_all();
        CHECK(settle_sub_page(w, ci));
        CHECK(w.grid().cell(12, 13, 14) == material_row("concrete"));
        const SubField<CellType>* sf =
            w.subfields().find<CellType>(kSubMaterialName);
        CHECK(sf != nullptr && !sf->paged(ci));
        CHECK(sub_material_at(w, 12, 13, 14, 7, 7, 7) == material_row("concrete"));
    }

    {
        std::vector<std::uint32_t> dirty;
        CHECK(write_matter_bits(w, 5, 5, 5, -1, 1ull, material_row("concrete"), &dirty) == 0u);
        CHECK(write_matter_bits(w, 5, 5, 5, kSubDim, 1ull, material_row("concrete"), &dirty) == 0u);
        CHECK(write_matter_bits(w, 5, 5, 5, 0, 1ull, kCellAir, &dirty) == 0u);
        CHECK(write_matter_bits(w, 5, 5, 5, 0, 1ull, material_row("water"), &dirty) == 0u);
        CHECK(write_matter_bits(w, 5, 5, 5, 0, 1ull, kMatCount, &dirty) == 0u);
        CHECK(dirty.empty());

        const std::uint32_t wrapped =
            write_matter_bits(w, -1, kMacroDim, -1, 2, 0x0Full, material_row("concrete"), &dirty);
        CHECK(wrapped == 4u);
        CHECK(dirty.size() == 1u);
        CHECK(dirty[0] == static_cast<std::uint32_t>(macro_index(127, 0, 127)));
        CHECK(w.grid().mask(127, 0, 127).words[2] == 0x0Full);
        CHECK(sub_material_at(w, 127, 0, 127, 0, 0, 2) == material_row("concrete"));
        CHECK(sub_material_at(w, 127, 0, 127, 7, 7, 7) == kCellAir);

        const std::uint32_t mixed =
            write_matter_bits(w, 127, 0, 127, 2, 0xF0ull, material_row("plaster"), &dirty);
        CHECK(mixed == 4u);
        CHECK(sub_material_at(w, 127, 0, 127, 0, 0, 2) == material_row("concrete"));
        CHECK(sub_material_at(w, 127, 0, 127, 4, 0, 2) == material_row("plaster"));
    }

    {
        const std::size_t sci = macro_index(20, 20, 20);
        MaskGroup mg;
        SubMask halfShield{};
        halfShield.words[0] = 0x00000000FFFFFFFFull;
        mg.cells.push_back(MaskCell{static_cast<std::uint32_t>(sci), halfShield});
        w.masks().groups.push_back(mg);
        w.masks().rebuild_shield_cache();

        std::vector<std::uint32_t> dirty;
        const std::uint32_t n =
            write_matter_bits(w, 20, 20, 20, 0, ~std::uint64_t{0}, material_row("concrete"),
                              &dirty);
        CHECK(n == 32u);
        CHECK(dirty.size() == 1u);
        CHECK(dirty[0] == static_cast<std::uint32_t>(sci));
        CHECK((w.grid().mask(20, 20, 20).words[0] & 0x00000000FFFFFFFFull) == 0ull);
        CHECK((w.grid().mask(20, 20, 20).words[0] >> 32) == 0xFFFFFFFFull);

        dirty.clear();
        CHECK(write_matter_bits(w, 20, 20, 20, 0, 0x00000000FFFFFFFFull,
                                material_row("concrete"), &dirty) == 0u);
        CHECK(dirty.empty());

        put_atom(w, 20, 20, 20, 0, 0, 0, material_row("concrete"));
        CHECK(!w.grid().mask(20, 20, 20).test(sub_bit(0, 0, 0)));

        put_atom(w, 15, 16, -1, 1, 2, 3, material_row("concrete"));
        CHECK(w.grid().mask(15, 16, 127).test(sub_bit(1, 2, 3)));
        CHECK(sub_material_at(w, 15, 16, 127, 1, 2, 3) == material_row("concrete"));
    }
}

static void test_isotropy_rigid_six_axes() {
    const GravityRegime regimes[6] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ,
    };

    for (GravityRegime r : regimes) {
        LevelStack stack;
        const LayerId layer = stack.push_layer();
        World& w = stack.layer(layer);
        isotropy_set_regime(w, r);
        const GravityFrame f = steer_frame_of(&w.gravity());
        const vec3 up = w.gravity().up_vector();

        for (int tb = 18; tb <= 22; ++tb) {
            for (int ta = 18; ta <= 22; ++ta) {
                int c[3];
                isotropy_frame_cell(f, ta, tb, 20, c);
                w.grid().fill_cell(c[0], c[1], c[2], material_row("concrete"));
            }
        }

        float refArr[3] = {0.0f, 0.0f, 0.0f};
        refArr[f.tanA] = 20.5f * kCellSize;
        refArr[f.tanB] = 20.5f * kCellSize;
        refArr[f.axis] = (f.upSign > 0 ? 21.0f : 20.0f) * kCellSize;
        const vec3 slabRef{refArr[0], refArr[1], refArr[2]};

        Registry reg;
        const Entity ball = reg.create();
        reg.emplace<Transform>(ball, Transform{slabRef + up * 1.2f, layer});
        reg.emplace<Velocity>(ball);
        rigid_attach_sphere(reg, ball, 0.25f, 8.0f, 0.25f, 0.6f);

        for (int t = 0; t < 3 * kSimHz; ++t)
            rigid_body_step(reg, stack, kSimDt);

        CHECK(reg.get<RigidBody>(ball).asleep);
        const float hAbove = dot(
            wrap_delta3(slabRef, reg.get<Transform>(ball).pos, kWorldExtent),
            up);
        CHECK(hAbove > 0.20f && hAbove < 0.30f);
    }
}

static void test_isotropy_rigid_nan_inf_and_dt() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    LevelStack stack;
    const LayerId layer = stack.push_layer();
    Registry reg;

    const Entity a = reg.create();
    reg.emplace<Transform>(a, Transform{vec3{10.0f, 10.0f, 10.0f}, layer});
    reg.emplace<Velocity>(a);
    rigid_attach_sphere(reg, a, nan, -5.0f, inf, nan);
    const RigidBody& rba = reg.get<RigidBody>(a);
    CHECK(std::isfinite(rba.radius) && rba.radius > 0.0f &&
          std::isfinite(rba.invMass) && rba.invMass > 0.0f &&
          std::isfinite(rba.invInertia) && rba.invInertia >= 0.0f &&
          rba.restitution >= 0.0f && rba.restitution <= 1.0f &&
          rba.friction >= 0.0f);

    const Entity b = reg.create();
    reg.emplace<Transform>(b, Transform{vec3{inf, nan, 10.0f}, layer});
    reg.emplace<Velocity>(b, Velocity{vec3{1e30f, -inf, 0.0f}});
    rigid_attach_box(reg, b, vec3{0.25f, 0.25f, 0.25f}, 5.0f, 0.2f, 0.5f);
    {
        RigidBody& rbb = reg.get<RigidBody>(b);
        rbb.w = vec3{1e30f, nan, 0.0f};
        reg.get<Transform>(b).q = quat{0.0f, 0.0f, 0.0f, 0.0f};
        rbb.invMass = -2.0f;
        rbb.invInertia = nan;
    }

    rigid_body_step(reg, stack, -1.0f);
    rigid_body_step(reg, stack, nan);
    rigid_body_step(reg, stack, inf);
    rigid_body_step(reg, stack, 1e12f);

    const RigidStats* rs = reg.ctx().find<RigidStats>();
    CHECK(rs != nullptr && rs->nonFinite >= 1u);
    const Transform& trb = reg.get<Transform>(b);
    const Velocity& velb = reg.get<Velocity>(b);
    const RigidBody& rbb = reg.get<RigidBody>(b);
    CHECK(std::isfinite(trb.pos.x) && std::isfinite(trb.pos.y) &&
          std::isfinite(trb.pos.z) && std::isfinite(velb.v.x) &&
          std::isfinite(velb.v.y) && std::isfinite(velb.v.z));
    CHECK(std::isfinite(rbb.w.x) && std::isfinite(rbb.w.y) &&
          std::isfinite(rbb.w.z) && std::isfinite(trb.q.x) &&
          std::isfinite(trb.q.y) && std::isfinite(trb.q.z) &&
          std::isfinite(trb.q.w));
    const float q2 = trb.q.x * trb.q.x + trb.q.y * trb.q.y +
                     trb.q.z * trb.q.z + trb.q.w * trb.q.w;
    CHECK(std::fabs(q2 - 1.0f) < 1e-3f);
    CHECK(std::isfinite(pair_restitution(inf, 0.5f)) &&
          pair_restitution(inf, 0.5f) <= 1.0f &&
          std::isfinite(pair_friction(nan, inf)));
    CHECK(std::isfinite(restitution_from_hardness(nan)) &&
          std::isfinite(friction_from_hardness(nan)));

    const Entity c = reg.create();
    const vec3 anchorPos{20.0f, 20.0f, 20.0f};
    reg.emplace<Transform>(c, Transform{anchorPos, layer});
    reg.emplace<Velocity>(c);
    RigidBody staticRb;
    staticRb.radius = 0.3f;
    staticRb.invMass = 0.0f;
    staticRb.invInertia = 0.0f;
    reg.emplace<RigidBody>(c, staticRb);
    reg.emplace<SelfIntegrating>(c);
    for (int i = 0; i < 10; ++i) rigid_body_step(reg, stack, kSimDt);
    CHECK(wrap_dist2(reg.get<Transform>(c).pos, anchorPos, kWorldExtent) < 1e-6f);
}

static void test_isotropy_rigid_no_tunnel_and_torus_seam() {
    LevelStack stack;
    const LayerId layer = stack.push_layer();
    World& w = stack.layer(layer);
    w.gravity().regime = GravityRegime::Zero;
    w.gravity().global = vec3{0.0f, 0.0f, 0.0f};

    for (int cz = 19; cz <= 21; ++cz)
        for (int cy = 19; cy <= 21; ++cy)
            for (int sz = 0; sz < kSubDim; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    put_atom(w, 20, cy, cz, 0, sy, sz, material_row("concrete"));

    Registry reg;
    const Entity fast = reg.create();
    reg.emplace<Transform>(fast, Transform{vec3{39.5f, 41.0f, 41.0f}, layer});
    reg.emplace<Velocity>(fast, Velocity{vec3{140.0f, 0.0f, 0.0f}});
    rigid_attach_sphere(reg, fast, 0.08f, 0.5f, 0.6f, 0.3f);

    float maxX = 0.0f;
    for (int i = 0; i < 10; ++i) {
        rigid_body_step(reg, stack, kSimDt);
        const float px = reg.get<Transform>(fast).pos.x;
        if (px > maxX) maxX = px;
    }
    CHECK(maxX < 40.0f);
    CHECK(reg.get<Velocity>(fast).v.x < -10.0f);

    const Entity seamBall = reg.create();
    reg.emplace<Transform>(seamBall, Transform{vec3{255.8f, 10.0f, 10.0f}, layer});
    reg.emplace<Velocity>(seamBall, Velocity{vec3{20.0f, 0.0f, 0.0f}});
    rigid_attach_sphere(reg, seamBall, 0.25f, 5.0f, 0.3f, 0.4f);
    for (int i = 0; i < 4; ++i) rigid_body_step(reg, stack, kSimDt);
    const float sx = reg.get<Transform>(seamBall).pos.x;
    CHECK(sx > 0.05f && sx < 1.5f);
    CHECK(std::isfinite(sx) && std::isfinite(reg.get<Velocity>(seamBall).v.x));

    const Entity pA = reg.create();
    reg.emplace<Transform>(pA, Transform{vec3{255.90f, 80.0f, 80.0f}, layer});
    reg.emplace<Velocity>(pA, Velocity{vec3{4.0f, 0.0f, 0.0f}});
    rigid_attach_sphere(reg, pA, 0.30f, 5.0f, 0.8f, 0.2f);

    const Entity pB = reg.create();
    reg.emplace<Transform>(pB, Transform{vec3{0.10f, 80.0f, 80.0f}, layer});
    reg.emplace<Velocity>(pB, Velocity{vec3{-4.0f, 0.0f, 0.0f}});
    rigid_attach_sphere(reg, pB, 0.30f, 5.0f, 0.8f, 0.2f);

    for (int i = 0; i < 2; ++i) rigid_body_step(reg, stack, kSimDt);
    CHECK(reg.get<Velocity>(pA).v.x < 0.0f && reg.get<Velocity>(pB).v.x > 0.0f);
    CHECK(wrap_dist(reg.get<Transform>(pA).pos, reg.get<Transform>(pB).pos,
                    kWorldExtent) >= 0.55f);
}

static void test_isotropy_all() {
    test_isotropy_surface_and_floor_standable_six_axes();
    test_isotropy_guarded_matter_write_and_settle();
    test_isotropy_rigid_six_axes();
    test_isotropy_rigid_nan_inf_and_dt();
    test_isotropy_rigid_no_tunnel_and_torus_seam();
}

}
