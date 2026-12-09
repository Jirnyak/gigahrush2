#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/body_pose_step.h"
#include "game/encumbrance.h"
#include "game/player_command.h"
#include "game/verb_table.h"
#include "sim/camera.h"
#include "sim/controller.h"
#include "sim/physics.h"

namespace controller_pose_test {

inline bool vec3_exact(const vec3& a, const vec3& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

inline vec3 make_axis_pos(const GravityFrame& f, int ta, int tb, float hAbove) {
    float p[3] = {0.0f, 0.0f, 0.0f};
    p[f.tanA] = (static_cast<float>(ta) + 0.5f) * kCellSize;
    p[f.tanB] = (static_cast<float>(tb) + 0.5f) * kCellSize;
    const float faceCoord = (f.upSign > 0 ? 11.0f : 10.0f) * kCellSize;
    p[f.axis] = faceCoord + static_cast<float>(f.upSign) * hAbove;
    return vec3{p[0], p[1], p[2]};
}

}

static void test_m2_controller_camera_agnostic_6axis() {
    const GravityRegime regimes[6] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ};

    int bad = 0;
    for (GravityRegime r : regimes) {
        const GravityFrame f = regime_frame(r);
        const vec3 up = regime_up(r);
        const CellStep d = regime_down(r);

        GravityField gf;
        gf.regime = r;
        gf.global = vec3{static_cast<float>(d.x) * 9.81f,
                         static_cast<float>(d.y) * 9.81f,
                         static_cast<float>(d.z) * 9.81f};

        LevelStack stack;
        const LayerId layer = stack.push_layer();
        World& w = stack.layer(layer);
        w.gravity() = gf;
        for (int ta = 6; ta <= 16; ++ta) {
            for (int tb = 6; tb <= 16; ++tb) {
                int c[3] = {0, 0, 0};
                c[f.axis] = 10;
                c[f.tanA] = ta;
                c[f.tanB] = tb;
                w.grid().fill_cell(c[0], c[1], c[2], kMatConcrete);
            }
        }

        const vec3 startPos = controller_pose_test::make_axis_pos(f, 10, 10, 1.0f);
        auto spawn_body = [&](Registry& reg, bool withCam) -> Entity {
            const Entity e = reg.create();
            reg.emplace<Transform>(e, Transform{startPos, layer});
            reg.emplace<Velocity>(e);
            reg.emplace<AABB>(e, AABB{vec3{0.25f, 0.25f, 0.25f}});
            reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
            reg.emplace<Jump>(e, Jump{5.0f, false});
            reg.emplace<Climb>(e, Climb{});
            reg.emplace<Controller>(e, Controller{kWalkSpeedMps, vec3{0, 0, 0}, false, false});
            if (withCam) {
                reg.emplace<CameraTag>(e, CameraTag{0.0f, 0.0f, 1.2f, vec3{0.0f, 0.0f, 0.7f}});
            }
            return e;
        };

        Registry regNoCam;
        Registry regWithCam;
        const Entity eNoCam = spawn_body(regNoCam, false);
        const Entity eWithCam = spawn_body(regWithCam, true);

        for (int t = 0; t < 80; ++t) {
            physics_step(regNoCam, stack, kSimDt);
            physics_step(regWithCam, stack, kSimDt);
        }
        CHECK_LOOP(bad, regNoCam.get<GravityAffected>(eNoCam).grounded);
        CHECK_LOOP(bad, regWithCam.get<GravityAffected>(eWithCam).grounded);
        CHECK_LOOP(bad, controller_pose_test::vec3_exact(
                            regNoCam.get<Transform>(eNoCam).pos,
                            regWithCam.get<Transform>(eWithCam).pos));

        const vec3 landedPos = regNoCam.get<Transform>(eNoCam).pos;

        PlayerCommand walkCmd{};
        walkCmd.wishDir = vec3{1.0f, 0.4f, 0.0f};
        walkCmd.yaw = 0.73f;
        walkCmd.pitch = 0.45f;
        for (int t = 0; t < 40; ++t) {
            apply_player_command(regNoCam, eNoCam, walkCmd, kSimDt);
            apply_player_command(regWithCam, eWithCam, walkCmd, kSimDt);
            controller_step(regNoCam, kSimDt, &gf);
            controller_step(regWithCam, kSimDt, &gf);
            CHECK_LOOP(bad, controller_pose_test::vec3_exact(
                                regNoCam.get<Velocity>(eNoCam).v,
                                regWithCam.get<Velocity>(eWithCam).v));
            CHECK_LOOP(bad, regNoCam.get<Climb>(eNoCam).drive ==
                                regWithCam.get<Climb>(eWithCam).drive);
            physics_step(regNoCam, stack, kSimDt);
            physics_step(regWithCam, stack, kSimDt);
        }
        const vec3 walkedDelta = wrap_delta3(
            landedPos, regNoCam.get<Transform>(eNoCam).pos, kWorldExtent);
        CHECK_LOOP(bad, length(walkedDelta) > 0.5f);
        CHECK_LOOP(bad, std::fabs(dot(walkedDelta, up)) < 0.05f);
        CHECK_LOOP(bad, controller_pose_test::vec3_exact(
                            regNoCam.get<Transform>(eNoCam).pos,
                            regWithCam.get<Transform>(eWithCam).pos));

        PlayerCommand jumpCmd = walkCmd;
        jumpCmd.buttons = bit(Button::Run) | bit(Button::Jump);
        regNoCam.get<Controller>(eNoCam).moveSpeed = kRunSpeedMps;
        regWithCam.get<Controller>(eWithCam).moveSpeed = kRunSpeedMps;
        apply_player_command(regNoCam, eNoCam, jumpCmd, kSimDt);
        apply_player_command(regWithCam, eWithCam, jumpCmd, kSimDt);
        controller_step(regNoCam, kSimDt, &gf);
        controller_step(regWithCam, kSimDt, &gf);
        physics_step(regNoCam, stack, kSimDt);
        physics_step(regWithCam, stack, kSimDt);
        CHECK_LOOP(bad, !regNoCam.get<GravityAffected>(eNoCam).grounded);
        CHECK_LOOP(bad, dot(regNoCam.get<Velocity>(eNoCam).v, up) > 3.0f);
        CHECK_LOOP(bad, controller_pose_test::vec3_exact(
                            regNoCam.get<Transform>(eNoCam).pos,
                            regWithCam.get<Transform>(eWithCam).pos));
        CHECK_LOOP(bad, controller_pose_test::vec3_exact(
                            regNoCam.get<Velocity>(eNoCam).v,
                            regWithCam.get<Velocity>(eWithCam).v));

        PlayerCommand runAirCmd = walkCmd;
        runAirCmd.buttons = bit(Button::Run);
        for (int t = 0; t < 15; ++t) {
            apply_player_command(regNoCam, eNoCam, runAirCmd, kSimDt);
            apply_player_command(regWithCam, eWithCam, runAirCmd, kSimDt);
            controller_step(regNoCam, kSimDt, &gf);
            controller_step(regWithCam, kSimDt, &gf);
            physics_step(regNoCam, stack, kSimDt);
            physics_step(regWithCam, stack, kSimDt);
        }
        CHECK_LOOP(bad, controller_pose_test::vec3_exact(
                            regNoCam.get<Transform>(eNoCam).pos,
                            regWithCam.get<Transform>(eWithCam).pos));

        PlayerCommand flyCmd{};
        flyCmd.buttons = bit(Button::FlyToggle);
        flyCmd.wishDir = vec3{0.5f, -0.3f, 0.8f};
        flyCmd.yaw = 1.1f;
        flyCmd.pitch = 0.35f;
        for (int t = 0; t < 20; ++t) {
            if (t == 1) flyCmd.buttons = 0u;
            apply_player_command(regNoCam, eNoCam, flyCmd, kSimDt);
            apply_player_command(regWithCam, eWithCam, flyCmd, kSimDt);
            controller_step(regNoCam, kSimDt, &gf);
            controller_step(regWithCam, kSimDt, &gf);
            physics_step(regNoCam, stack, kSimDt);
            physics_step(regWithCam, stack, kSimDt);
        }
        CHECK_LOOP(bad, regNoCam.get<Controller>(eNoCam).fly);
        CHECK_LOOP(bad, regNoCam.get<Climb>(eNoCam).drive == 0.0f);
        CHECK_LOOP(bad, dot(regNoCam.get<Velocity>(eNoCam).v, up) > 0.5f);
        CHECK_LOOP(bad, controller_pose_test::vec3_exact(
                            regNoCam.get<Transform>(eNoCam).pos,
                            regWithCam.get<Transform>(eWithCam).pos));
        CHECK_LOOP(bad, controller_pose_test::vec3_exact(
                            regNoCam.get<Velocity>(eNoCam).v,
                            regWithCam.get<Velocity>(eWithCam).v));

        const StereoCameraMatrices sc =
            compute_stereo_camera(regWithCam, 1.5f, kDefaultIpd, f);
        CHECK_LOOP(bad, sc.valid && sc.left.valid && sc.right.valid);
        const vec3 ipdVec = wrap_delta3(sc.left.eye, sc.right.eye, kWorldExtent);
        CHECK_LOOP(bad, std::fabs(length(ipdVec) - kDefaultIpd) < 1e-4f);
    }
    CHECK(bad == 0);

    Controller tinyCtl{5.0f, vec3{kWishMinLen * 0.5f, 0.0f, 0.0f}, false, false, 0.4f, 0.0f};
    const GravityFrame negZ = regime_frame(GravityRegime::NegZ);
    const vec3 deadVel = controller_wish_velocity(tinyCtl, negZ);
    CHECK(deadVel.x == 0.0f && deadVel.y == 0.0f && deadVel.z == 0.0f);
    Velocity vPreserve{vec3{3.0f, -2.0f, 4.5f}};
    Climb cl{100.0f, 50.0f, 9.0f};
    apply_controller_velocity(vPreserve, tinyCtl, negZ, &cl);
    CHECK(vPreserve.v.x == 0.0f && vPreserve.v.y == 0.0f && vPreserve.v.z == 4.5f);
    CHECK(cl.drive == 0.0f);
}

static void test_verb_poses_all_21_and_fulfil() {
    CHECK(kVerbCount >= 21u);
    CHECK(kVerbFulfil < kVerbCount);

    const GravityFrame gf = regime_frame(GravityRegime::NegZ);
    const BodyScale scale = body_scale(gf, vec3{0.35f, 0.35f, 0.90f});
    const BodyFrame frame = body_frame(gf, vec3{1.0f, 0.0f, 0.0f});
    const vec3 rootPos{10.0f, 10.0f, 10.0f};
    const FormDef& fd = form_def(FormId::Humanoid);

    PartPose rest[kMaxFormSegs];
    const std::uint16_t restN =
        form_rest_pose(FormId::Humanoid, scale, frame, rootPos, rest);
    CHECK(restN == fd.count);

    int bad = 0;
    for (std::size_t vi = 0; vi < kVerbCount; ++vi) {
        const VerbId v = static_cast<VerbId>(vi);
        PartPose pose[kMaxFormSegs];
        const std::uint16_t n = form_verb_pose(
            FormId::Humanoid, scale, frame, rootPos, GaitState{}, v, 500u, pose);
        CHECK_LOOP(bad, n == fd.count);
        for (std::uint16_t i = 0; i < n; ++i) {
            CHECK_LOOP(bad, std::isfinite(pose[i].pos.x) &&
                                std::isfinite(pose[i].pos.y) &&
                                std::isfinite(pose[i].pos.z));
            const float qLen = std::sqrt(
                pose[i].q.x * pose[i].q.x + pose[i].q.y * pose[i].q.y +
                pose[i].q.z * pose[i].q.z + pose[i].q.w * pose[i].q.w);
            CHECK_LOOP(bad, std::fabs(qLen - 1.0f) < 1e-4f);
            if (i > 0) {
                const PartJoint pj = form_part_joint(FormId::Humanoid, scale, i);
                const std::uint8_t par = kFormSegs[fd.first + i].parent;
                const vec3 a = pose[i].pos + quat_rotate(pose[i].q, pj.inPart);
                const vec3 b = pose[par].pos + quat_rotate(pose[par].q, pj.inParent);
                CHECK_LOOP(bad, length(a - b) < 1e-4f);
            }
        }
    }
    CHECK(bad == 0);

    const ActionPoseDef& fulfilDef = verb_pose_def(kVerbFulfil);
    CHECK(fulfilDef.armPitch != 0.0f);
    PartPose fulfilPose[kMaxFormSegs];
    const std::uint16_t fulfilN = form_verb_pose(
        FormId::Humanoid, scale, frame, rootPos, GaitState{}, kVerbFulfil, 500u,
        fulfilPose);
    CHECK(fulfilN == fd.count);
    float maxDisp = 0.0f;
    for (std::uint16_t i = 0; i < fulfilN; ++i)
        maxDisp = std::max(maxDisp, length(fulfilPose[i].pos - rest[i].pos));
    CHECK(maxDisp > 0.05f);

    const ActionPoseDef& oob = verb_pose_def(static_cast<VerbId>(kVerbCount));
    CHECK(oob.armPitch == 0.0f && oob.torsoPitch == 0.0f && oob.headPitch == 0.0f);
}

static void test_gait_odometer_and_encumbrance_camera_agnostic() {
    CHECK(step_stride_scale(0.0f) == 1.0f);
    CHECK(step_stride_scale(1.0f) < 1.0f);
    CHECK(step_stride_scale(100.0f) == kStepOverloadMinFrac);
    CHECK(std::fabs(step_stride_m(1.8f, 0.0f) - kStepStrideOfHeight * 1.8f) < 1e-6f);
    CHECK(step_stride_m(1.8f, 1.0f) < step_stride_m(1.8f, 0.0f));

    LevelStack stack;
    const LayerId layer = stack.push_layer();
    World& w = stack.layer(layer);
    w.gravity().regime = GravityRegime::NegY;
    w.gravity().global = vec3{0.0f, -9.81f, 0.0f};

    auto count_and_db = [](const NoiseField& field, std::uint32_t tok, float& maxDb) {
        int n = 0;
        maxDb = -1000.0f;
        for (const Noise& s : field.slot) {
            if (s.id != 0 &&
                s.source == static_cast<std::uint8_t>(NoiseSource::Footstep) &&
                s.actor == tok) {
                ++n;
                if (s.levelDb > maxDb) maxDb = s.levelDb;
            }
        }
        return n;
    };

    NpcPool poolA;
    NpcPool poolB;
    poolA.init();
    poolB.init();
    seed_floor_population(poolA, 0, 2, 17u);
    seed_floor_population(poolB, 0, 2, 17u);
    const NpcId id0 = 0;
    poolA.height_mm(id0) = 1800;
    poolB.height_mm(id0) = 1800;
    poolA.inventory(id0).clear();
    poolB.inventory(id0).clear();
    poolA.rpg(id0) = RpgStats{};
    poolB.rpg(id0) = RpgStats{};

    Registry regA;
    Registry regB;
    const Entity bodyA = embody(regA, poolA, id0, layer);
    const Entity bodyB = embody(regB, poolB, id0, layer);
    CHECK(bodyA != entt::null && bodyB != entt::null);
    regB.emplace<CameraTag>(bodyB);

    regA.get<AABB>(bodyA).half = vec3{0.35f, 0.90f, 0.35f};
    regB.get<AABB>(bodyB).half = vec3{0.35f, 0.90f, 0.35f};
    regA.get<GravityAffected>(bodyA).grounded = true;
    regB.get<GravityAffected>(bodyB).grounded = true;
    regA.get<Velocity>(bodyA).v = vec3{2.0f, 0.0f, 0.0f};
    regB.get<Velocity>(bodyB).v = vec3{2.0f, 0.0f, 0.0f};

    NoiseField nfA;
    NoiseField nfB;
    const std::uint32_t tokA =
        noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(bodyA)));
    const std::uint32_t tokB =
        noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(bodyB)));

    std::uint32_t footstepsA = 0;
    std::uint32_t footstepsB = 0;
    for (std::uint64_t t = 0; t < 128; ++t) {
        gait_step(regA, stack, layer, kSimDt);
        gait_step(regB, stack, layer, kSimDt);
        footstepsA += encumbrance_step(
            regA, poolA, layer, kSimDt, t, &nfA, &w.gravity()).footsteps;
        footstepsB += encumbrance_step(
            regB, poolB, layer, kSimDt, t, &nfB, &w.gravity()).footsteps;
    }

    const Gait& gA = regA.get<Gait>(bodyA);
    const Gait& gB = regB.get<Gait>(bodyB);
    CHECK(gA.driven == 1u && gB.driven == 1u);
    CHECK(gA.metres == gB.metres);
    CHECK(gA.strideScale == 1.0f && gB.strideScale == 1.0f);
    CHECK(gA.stepCount >= 4u && gA.stepCount == gB.stepCount);
    CHECK(footstepsA >= 4u && footstepsA == footstepsB);

    float dbA = 0.0f, dbB = 0.0f;
    const int nA = count_and_db(nfA, tokA, dbA);
    const int nB = count_and_db(nfB, tokB, dbB);
    CHECK(nA >= 4 && nA == nB);
    CHECK(dbA == dbB);

    noise_clear(nfA);
    const float mBeforeVert = gA.metres;
    const std::uint32_t sBeforeVert = gA.stepCount;
    regA.get<Velocity>(bodyA).v = vec3{0.0f, -5.0f, 0.0f};
    for (std::uint64_t t = 128; t < 192; ++t) {
        gait_step(regA, stack, layer, kSimDt);
        encumbrance_step(regA, poolA, layer, kSimDt, t, &nfA, &w.gravity());
    }
    CHECK(regA.get<Gait>(bodyA).metres == mBeforeVert);
    CHECK(regA.get<Gait>(bodyA).stepCount == sBeforeVert);
    CHECK(nfA.live() == 0);

    std::uint32_t heaviest = 0;
    ItemId heavyId = kInvalidItem;
    for (const ItemId i : item_rows()) {
        if (item_def(i).massG > heaviest) {
            heaviest = item_def(i).massG;
            heavyId = i;
        }
    }
    CHECK(heavyId != kInvalidItem && heaviest > 0u);
    const std::uint32_t capG = carry_capacity_g(RpgStats{});
    const std::uint32_t needUnits = (capG * 2u) / heaviest + 1u;
    std::uint32_t remaining = needUnits;
    for (std::size_t s = 0; s < kInvSlots && remaining > 0u; ++s) {
        const std::uint16_t put = static_cast<std::uint16_t>(
            std::min<std::uint32_t>(remaining, 250u));
        poolB.inventory(id0).slots[s] = ItemSlot{heavyId, put};
        remaining -= put;
    }

    regA.get<Gait>(bodyA) = Gait{};
    regB.get<Gait>(bodyB) = Gait{};
    regA.get<Velocity>(bodyA).v = vec3{2.0f, 0.0f, 0.0f};
    regB.get<Velocity>(bodyB).v = vec3{2.0f, 0.0f, 0.0f};
    noise_clear(nfA);
    noise_clear(nfB);
    for (std::uint64_t t = 200; t < 360; ++t) {
        gait_step(regA, stack, layer, kSimDt);
        gait_step(regB, stack, layer, kSimDt);
        encumbrance_step(regA, poolA, layer, kSimDt, t, &nfA, &w.gravity());
        encumbrance_step(regB, poolB, layer, kSimDt, t, &nfB, &w.gravity());
    }
    CHECK(regA.get<Gait>(bodyA).strideScale == 1.0f);
    CHECK(regB.get<Gait>(bodyB).strideScale < 1.0f);
    CHECK(regB.get<Gait>(bodyB).stepCount > regA.get<Gait>(bodyA).stepCount);

    float lightDb = 0.0f, heavyDb = 0.0f;
    const int lightN = count_and_db(nfA, tokA, lightDb);
    const int heavyN = count_and_db(nfB, tokB, heavyDb);
    CHECK(lightN >= 1 && heavyN > lightN);
    CHECK(heavyDb > lightDb);

    regA.get<Gait>(bodyA).metres = 0.25f;
    regB.get<Gait>(bodyB).metres = 0.25f;
    regA.get<Transform>(bodyA).pos = vec3{10.0f, 10.0f, 10.0f};
    regB.get<Transform>(bodyB).pos = vec3{10.0f, 10.0f, 10.0f};
    regA.emplace_or_replace<Look>(bodyA, Look{vec3{1.0f, 0.0f, 0.0f}});
    regB.emplace_or_replace<Look>(bodyB, Look{vec3{1.0f, 0.0f, 0.0f}});
    body_parts_step(regA, stack, layer, 360u);
    body_parts_step(regB, stack, layer, 360u);
    const BodyParts& bpA = regA.get<BodyParts>(bodyA);
    const BodyParts& bpB = regB.get<BodyParts>(bodyB);
    CHECK(bpA.count == bpB.count && bpA.count > 0u);
    float maxPartDiff = 0.0f;
    for (std::uint8_t i = 0; i < bpA.count; ++i)
        maxPartDiff = std::max(maxPartDiff, length(bpA.part[i].pos - bpB.part[i].pos));
    CHECK(maxPartDiff > 1e-3f);
}

static void test_controller_pose_all() {
    test_m2_controller_camera_agnostic_6axis();
    test_verb_poses_all_21_and_fulfil();
    test_gait_odometer_and_encumbrance_camera_agnostic();
    std::printf("[controller_pose] M2+verb21+I3b+noCam OK\n");
}
