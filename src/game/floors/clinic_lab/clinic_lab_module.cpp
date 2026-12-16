#include "game/floors/clinic_lab/clinic_lab.h"

#include <array>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "world/materials.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr std::uint32_t kLabMaxLights = 300u;
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

struct LabLightState {
    std::uint32_t used = 0u;
};

Entity lab_place_light(const FloorPlaceCtx& ctx, LabLightState& st, int cx,
                       int cy, int cz, std::uint8_t face, PropId prop,
                       LightId lid, float dropM) {
    if (st.used >= kLabMaxLights || lid == kNoLight) return entt::null;
    const Entity e = place_prop_hanging(ctx.reg, ctx.world, ctx.layer, cx, cy,
                                        cz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ++st.used;
    return e;
}

Entity lab_place_stand(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                       std::uint8_t backFace, PropId id) {
    return place_prop_standing(ctx.reg, ctx.world, ctx.layer, cx, cy, floorZ,
                               kFacePosZ, backFace, id);
}

template <typename K>
Entity lab_place_crate(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                       std::uint8_t backFace, PropId id, K ckind,
                       std::uint32_t salt) {
    const Entity e = lab_place_stand(ctx, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(
        ctx.reg, e, ckind, ctx.number,
        hash3(ctx.seed, salt, static_cast<std::uint32_t>(cx * 131 + cy)));
    return e;
}

Entity lab_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                           int wallCz, std::uint8_t face, PropId id) {
    const SurfaceFace sf =
        surface_face_at(ctx.world, wallCx, wallCy, wallCz, face);
    if (sf.columns == 0u) return entt::null;
    const SubVoxelAnchor anc = anchor_from_surface(sf);
    vec3 pos{static_cast<float>(sf.cx) * kCellSize +
                 (static_cast<float>(anc.subX) + 0.5f) * kVoxelSize,
             static_cast<float>(sf.cy) * kCellSize +
                 (static_cast<float>(anc.subY) + 0.5f) * kVoxelSize,
             static_cast<float>(sf.cz) * kCellSize +
                 (static_cast<float>(anc.subZ) + 0.5f) * kVoxelSize};
    const int axis = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    if (axis == 0) pos.x += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    else if (axis == 1)
        pos.y += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    else pos.z += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    const float yaw = (axis == 0) ? 1.5707963f : 0.0f;
    return spawn_prop_from_id(ctx.reg, ctx.world, pos, anc, id, ctx.layer, yaw,
                              0u, true);
}

void lab_place_foyers(const FloorPlaceCtx& ctx, LabLightState& st,
                      std::uint32_t& placed) {
    const LightId beacons[2] = {light_row("lift_beacon_red"),
                                light_row("lift_beacon_cyan")};
    const LightId companions[4] = {light_row("drl_fluorescent"),
                                   light_row("quartz_uv_lamp"),
                                   light_row("sodium_depot_lamp"),
                                   light_row("bunker_cage_lamp")};
    const LightId lTerm = light_row("terminal");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (lab_place_light(ctx, st, hx + 4, hy, 8, kFaceNegZ,
                            PropId::FloodLamp, beacons[hub & 1], 0.35f) !=
            entt::null)
            ++placed;
        if (lab_place_light(ctx, st, hx - 4, hy, 8, kFaceNegZ, PropId::BareBulb,
                            companions[hub & 3], 0.30f) != entt::null)
            ++placed;

        const Entity term = lab_place_stand(ctx, hx + 4, hy - 3, 2, 3u,
                                            PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (st.used < kLabMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++st.used;
            }
            ++placed;
        }

        if (lab_place_stand(ctx, hx - 4, hy + 2, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, hx - 4, hy - 2, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, hx + 5, hy + 2, 2, 0u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, hx - 5, hy - 4, 2, 1u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        const Entity bn =
            lab_place_stand(ctx, hx - 5, hy + 4, 2, 1u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        if (lab_place_wall_prop(ctx, hx, hy - 4, 4, 2u,
                                PropId::SignLiftShaft) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, hx + 5, hy - 2, 4, 3u,
                                PropId::SignQuarantine) != entt::null)
            ++placed;

        if (lab_place_crate(ctx, hx + 2, hy + 4, 2, 0u, PropId::SupplyCrate,
                            container_row("nii_locker"),
                            110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (lab_place_light(ctx, st, hx + 2, hy + 4, 8, kFaceNegZ,
                            PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;
    }
}

void lab_place_cameras(const FloorPlaceCtx& ctx, LabLightState& st,
                       std::uint32_t& placed) {
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lRed = light_row("emergency_red_plafon");
    const InteractId iToilet = interact_row("toilet_pan");

    const int breach = clinic_lab_breach_camera(ctx.number, ctx.seed);
    for (int cam = 0; cam < 4; ++cam) {
        const ClinicCamera& c = kClinicCameras[cam];
        const bool isBreach = (cam == breach);

        if (lab_place_stand(ctx, c.cx, c.cy - 2, 2, 1u,
                            PropId::HospitalGurney) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, c.cx + 3, c.cy + 3, 2, 0u, PropId::Bucket) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, c.cx - 4, c.cy + 3, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, c.cx - kClinicCameraHalf + 1, c.cy - 2, 4,
                                0u,
                                isBreach ? PropId::SignBiohazard
                                         : PropId::SignQuarantine) !=
            entt::null)
            ++placed;
        if (isBreach) {
            const Entity tp =
                lab_place_stand(ctx, c.cx - 3, c.cy - 4, 2, 2u, PropId::ToiletPan);
            if (tp != entt::null) {
                attach_prop_interact(ctx.reg, tp, iToilet);
                ++placed;
            }
            if (lab_place_light(ctx, st, c.cx, c.cy, 9, kFaceNegZ,
                                PropId::BareBulb, lRed, 0.3f) != entt::null)
                ++placed;
            if (lab_place_light(ctx, st, c.cx - 3, c.cy + 2, 9, kFaceNegZ,
                                PropId::BareBulb, lRed, 0.3f) != entt::null)
                ++placed;
            if (lab_place_stand(ctx, c.cx + 2, c.cy - 4, 2, 0u,
                                PropId::BloodBlob) != entt::null)
                ++placed;
        } else {
            if (lab_place_light(ctx, st, c.cx, c.cy, 9, kFaceNegZ,
                                PropId::BareBulb, lUv, 0.35f) != entt::null)
                ++placed;
            if (lab_place_stand(ctx, c.cx - 3, c.cy + 4, 2, 1u,
                                PropId::ReagentSack) != entt::null)
                ++placed;
        }
    }
}

void lab_place_labs_and_wings(const FloorPlaceCtx& ctx, LabLightState& st,
                              std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lTerm = light_row("terminal");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iSink = interact_row("sink");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");
    const InteractId iFountain = interact_row("drinking_fountain");

    const int labOrigins[2][2] = {{6, 36}, {107, 75}};
    for (int li = 0; li < 2; ++li) {
        const int lx = labOrigins[li][0];
        const int ly = labOrigins[li][1];

        const Entity b1 = lab_place_stand(ctx, lx + 2, ly + 2, 2, 3u,
                                          PropId::LabBench);
        if (b1 != entt::null) {
            attach_prop_interact(ctx.reg, b1, iLab);
            ++placed;
        }
        const Entity b2 = lab_place_stand(ctx, lx + 6, ly + 2, 2, 3u,
                                          PropId::LabBench);
        if (b2 != entt::null) {
            attach_prop_interact(ctx.reg, b2, iLab);
            ++placed;
        }
        if (lab_place_stand(ctx, lx + 10, ly + 2, 2, 3u, PropId::Autoclave) !=
            entt::null)
            ++placed;
        const Entity term =
            lab_place_stand(ctx, lx + 12, ly + 10, 2, 2u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (st.used < kLabMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++st.used;
            }
            ++placed;
        }
        if (lab_place_stand(ctx, lx + 2, ly + 10, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, lx + 13, ly + 5, 2, 0u, PropId::Radiator) !=
            entt::null)
            ++placed;
        const Entity sk = lab_place_stand(ctx, lx + 6, ly + 11, 2, 1u,
                                          PropId::Sink);
        if (sk != entt::null) {
            attach_prop_interact(ctx.reg, sk, iSink);
            ++placed;
        }
        if (lab_place_crate(ctx, lx + 13, ly + 11, 2, 0u,
                            PropId::MedicineCabinet,
                            container_row("med_cabinet"),
                            210u + static_cast<std::uint32_t>(li)) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, lx + 4, ly + 6, 2, 2u, PropId::ReagentSack) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, lx + 8, ly + 6, 2, 0u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, lx + 7, ly - 1, 4, 2u,
                                PropId::SignBiohazard) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, lx + 3, ly - 1, 4, 2u,
                                PropId::NoticeBoard) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, lx + 11, ly - 1, 4, 2u,
                                PropId::WaterValve) != entt::null)
            ++placed;
        if (lab_place_light(ctx, st, lx + 7, ly + 6, 8, kFaceNegZ,
                            PropId::BareBulb, lDrl, 0.35f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, st, lx + 2, ly + 2, 8, kFaceNegZ,
                            PropId::BareBulb, lUv, 0.3f) != entt::null)
            ++placed;
        if (li == 0) {
            if (lab_place_crate(ctx, lx + 1, ly + 12, 2, 0u, PropId::WoodBox,
                                container_row("workshop_cabinet"), 215u) !=
                entt::null)
                ++placed;
        }
    }

    const Entity og1 =
        lab_place_stand(ctx, 59, 11, 2, 3u, PropId::HospitalGurney);
    if (og1 != entt::null) ++placed;
    const Entity og2 =
        lab_place_stand(ctx, 66, 11, 2, 3u, PropId::HospitalGurney);
    if (og2 != entt::null) ++placed;
    if (lab_place_stand(ctx, 62, 9, 2, 3u, PropId::Autoclave) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, 70, 9, 2, 0u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 220u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, 56, 9, 2, 0u, PropId::WoodBox,
                        container_row("infirmary_triage_tray"), 221u) !=
        entt::null)
        ++placed;
    const Entity oTerm = lab_place_stand(ctx, 72, 17, 2, 2u, PropId::Terminal);
    if (oTerm != entt::null) {
        attach_prop_interact(ctx.reg, oTerm, iTerm);
        ++placed;
    }
    if (lab_place_stand(ctx, 56, 17, 2, 2u, PropId::MetalChair) != entt::null)
        ++placed;
    const Entity oSink = lab_place_stand(ctx, 70, 17, 2, 2u, PropId::Sink);
    if (oSink != entt::null) {
        attach_prop_interact(ctx.reg, oSink, iSink);
        ++placed;
    }
    if (lab_place_light(ctx, st, 63, 13, 8, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.4f) != entt::null)
        ++placed;
    if (lab_place_light(ctx, st, 60, 10, 8, kFaceNegZ, PropId::BareBulb, lUv,
                        0.3f) != entt::null)
        ++placed;

    const Entity slBench = lab_place_stand(ctx, 9, 10, 2, 0u, PropId::Bench);
    if (slBench != entt::null) {
        attach_prop_interact(ctx.reg, slBench, iBench);
        ++placed;
    }
    if (lab_place_crate(ctx, 12, 12, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_pharma_safe"), 230u) !=
        entt::null)
        ++placed;
    if (lab_place_light(ctx, st, 11, 11, 8, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.2f) != entt::null)
        ++placed;

    const Entity pTable =
        lab_place_stand(ctx, 11, 112, 2, 2u, PropId::KitchenTable);
    if (pTable != entt::null) {
        attach_prop_interact(ctx.reg, pTable, iTable);
        ++placed;
    }
    const Entity pBench = lab_place_stand(ctx, 16, 112, 2, 2u, PropId::Bench);
    if (pBench != entt::null) {
        attach_prop_interact(ctx.reg, pBench, iBench);
        ++placed;
    }
    const Entity pTerm = lab_place_stand(ctx, 18, 118, 2, 1u, PropId::Terminal);
    if (pTerm != entt::null) {
        attach_prop_interact(ctx.reg, pTerm, iTerm);
        ++placed;
    }
    if (lab_place_stand(ctx, 9, 117, 2, 1u, PropId::MetalChair) != entt::null)
        ++placed;
    if (lab_place_stand(ctx, 13, 118, 2, 1u, PropId::WaterBarrel) != entt::null)
        ++placed;
    const Entity pFnt =
        lab_place_stand(ctx, 10, 114, 2, 1u, PropId::DrinkingFountain);
    if (pFnt != entt::null) {
        attach_prop_interact(ctx.reg, pFnt, iFountain);
        ++placed;
    }
    if (lab_place_crate(ctx, 18, 111, 2, 0u, PropId::SupplyCrate,
                        container_row("military_locker"), 231u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, 14, 110, 2, 0u, PropId::WoodBox,
                        container_row("kitchen_cupboard"), 232u) != entt::null)
        ++placed;
    if (lab_place_light(ctx, st, 14, 114, 8, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f) != entt::null)
        ++placed;
}

void lab_place_gallery_and_secrets(const FloorPlaceCtx& ctx, LabLightState& st,
                                   std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");

    for (int y = 30; y <= 97; y += 12) {
        if (lab_place_light(ctx, st, 25, y, 12, kFaceNegZ, PropId::BareBulb,
                            lDrl, 0.35f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, st, 102, y, 12, kFaceNegZ, PropId::BareBulb,
                            lDrl, 0.35f) != entt::null)
            ++placed;
    }
    for (int x = 32; x <= 95; x += 12) {
        if (lab_place_light(ctx, st, x, 25, 12, kFaceNegZ, PropId::BareBulb,
                            lDrl, 0.35f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, st, x, 102, 12, kFaceNegZ, PropId::BareBulb,
                            lDrl, 0.35f) != entt::null)
            ++placed;
    }

    const Entity gTerm = lab_place_stand(ctx, 25, 34, 8, 0u, PropId::Terminal);
    if (gTerm != entt::null) {
        attach_prop_interact(ctx.reg, gTerm, iTerm);
        ++placed;
    }
    const Entity gBench = lab_place_stand(ctx, 102, 92, 8, 2u, PropId::Bench);
    if (gBench != entt::null) {
        attach_prop_interact(ctx.reg, gBench, iBench);
        ++placed;
    }
    if (lab_place_crate(ctx, 25, 92, 8, 0u, PropId::SupplyCrate,
                        container_row("public_box"), 310u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, 102, 34, 8, 0u, PropId::WoodBox,
                        container_row("public_box"), 311u) != entt::null)
        ++placed;

    const Entity aTerm = lab_place_stand(ctx, 34, 43, 8, 0u, PropId::Terminal);
    if (aTerm != entt::null) {
        attach_prop_interact(ctx.reg, aTerm, iTerm);
        ++placed;
    }
    if (lab_place_crate(ctx, 30, 43, 8, 0u, PropId::WoodBox,
                        container_row("room_stash"), 312u) != entt::null)
        ++placed;
    if (lab_place_stand(ctx, 36, 45, 8, 2u, PropId::MetalChair) != entt::null)
        ++placed;
    if (lab_place_light(ctx, st, 33, 43, 16, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f) != entt::null)
        ++placed;

    if (lab_place_crate(ctx, 107, 61, 8, 0u, PropId::SupplyCrate,
                        container_row("safe"), 320u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, 109, 63, 8, 0u, PropId::MedicineCabinet,
                        container_row("infirmary_pharma_safe"), 321u) !=
        entt::null)
        ++placed;
    if (lab_place_light(ctx, st, 108, 62, 13, kFaceNegZ, PropId::BareBulb,
                        lDuty, 0.2f) != entt::null)
        ++placed;

    for (int i = 0; i < 4; ++i) {
        const ClinicCamera& c = kClinicCameras[i];
        if (lab_place_light(ctx, st, c.cx, c.cy + kClinicCameraHalf - 2, 16,
                            kFaceNegZ, PropId::BareBulb, lUv, 0.25f) !=
            entt::null)
            ++placed;
    }

    const int hatchLights[2][2] = {{36, 36}, {94, 94}};
    for (const auto& h : hatchLights) {
        if (lab_place_light(ctx, st, h[0], h[1], 2, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.15f) != entt::null)
            ++placed;
    }
    if (lab_place_light(ctx, st, 60, 48, 2, kFaceNegZ, PropId::BareBulb,
                        lEmerg, 0.15f) != entt::null)
        ++placed;
}

void lab_place_s2(const FloorPlaceCtx& ctx, LabLightState& st,
                  std::uint32_t& placed) {
    const LightId lDuty = light_row("duty_lantern");
    const ClinicRect s2 = clinic_lab_s2(ctx.number, ctx.seed);
    const int midY = (s2.y0 + s2.y1) / 2;

    if (lab_place_crate(ctx, s2.x0 + 2, midY - 1, 2, 0u, PropId::SupplyCrate,
                        container_row("safe"), 330u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, s2.x1 - 2, midY - 1, 2, 0u, PropId::WoodBox,
                        container_row("military_locker"), 331u) != entt::null)
        ++placed;
    if (lab_place_stand(ctx, s2.x0 + 2, s2.y1 - 2, 2, 1u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (lab_place_light(ctx, st, s2.x0 + 4, midY + 1, 8, kFaceNegZ,
                        PropId::BareBulb, lDuty, 0.25f) != entt::null)
        ++placed;
}

}

std::uint32_t clinic_lab_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 14u) return 0u;
    LabLightState st;
    std::uint32_t placed = 0u;
    lab_place_foyers(ctx, st, placed);
    lab_place_cameras(ctx, st, placed);
    lab_place_labs_and_wings(ctx, st, placed);
    lab_place_gallery_and_secrets(ctx, st, placed);
    lab_place_s2(ctx, st, placed);
    return placed;
}

}
