#include "game/floors/cryo_vault/cryo_vault.h"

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

inline constexpr std::uint8_t kFacePosX = 0u;
inline constexpr std::uint8_t kFaceNegX = 1u;
inline constexpr std::uint8_t kFacePosY = 2u;
inline constexpr std::uint8_t kFaceNegY = 3u;
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

Entity cryo_place_stand(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                        std::uint8_t backFace, PropId id) {
    return place_prop_standing(ctx.reg, ctx.world, ctx.layer, cx, cy, floorZ,
                               kFacePosZ, backFace, id);
}

template <typename K>
Entity cryo_place_crate(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                        std::uint8_t backFace, PropId id, K ckind,
                        std::uint32_t salt) {
    const Entity e = cryo_place_stand(ctx, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(
        ctx.reg, e, ckind, ctx.number,
        hash3(ctx.seed, salt, static_cast<std::uint32_t>(cx * 131 + cy)));
    return e;
}

Entity cryo_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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

void cryo_place_foyers(const FloorPlaceCtx& ctx, std::uint32_t& placed) {
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        const Entity term = cryo_place_stand(ctx, hx + 4, hy - 3, 2, kFaceNegY,
                                             PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            ++placed;
        }
        if (cryo_place_stand(ctx, hx - 4, hy + 2, 2, kFaceNegX,
                             PropId::MetalChair) != entt::null)
            ++placed;
        if (cryo_place_stand(ctx, hx - 4, hy - 2, 2, kFaceNegX,
                             PropId::Radiator) != entt::null)
            ++placed;
        if (cryo_place_stand(ctx, hx + 5, hy + 2, 2, kFacePosX,
                             PropId::NoticeBoard) != entt::null)
            ++placed;
        const Entity bn = cryo_place_stand(ctx, hx - 5, hy + 4, 2, kFaceNegX,
                                           PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        if (cryo_place_wall_prop(ctx, hx, hy - 4, 4, kFacePosY,
                                 PropId::SignLiftShaft) != entt::null)
            ++placed;
        if (cryo_place_crate(ctx, hx + 2, hy + 4, 2, kFacePosX,
                             PropId::SupplyCrate,
                             container_row("guard_locker"),
                             110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
    }
}

void cryo_place_halls(const FloorPlaceCtx& ctx, std::uint32_t& placed) {
    const InteractId iToilet = interact_row("toilet_pan");

    for (int hall = 0; hall < 3; ++hall) {
        const CryoHall& h = kCryoHalls[hall];
        const int cx = (h.x0 + h.x1) / 2;
        const int cy = (h.y0 + h.y1) / 2;

        if (cryo_place_stand(ctx, cx, cy - 2, 2, kFaceNegY,
                             PropId::HospitalGurney) != entt::null)
            ++placed;
        if (cryo_place_stand(ctx, cx + 3, cy + 3, 2, kFacePosX,
                             PropId::Bucket) != entt::null)
            ++placed;
        if (cryo_place_stand(ctx, cx - 4, cy + 3, 2, kFaceNegX,
                             PropId::MetalChair) != entt::null)
            ++placed;
        if (cryo_place_wall_prop(ctx, h.x0 - 1, cy, 4, kFacePosX,
                                 PropId::SignBiohazard) != entt::null)
            ++placed;
        if (cryo_place_crate(ctx, cx - 3, cy - 3, 2, kFaceNegX,
                             PropId::SupplyCrate,
                             container_row("nii_locker"),
                             120u + static_cast<std::uint32_t>(hall)) !=
            entt::null)
            ++placed;
        if (hall == 0) {
            const Entity tp = cryo_place_stand(ctx, cx - 3, cy - 5, 2,
                                               kFaceNegY, PropId::ToiletPan);
            if (tp != entt::null) {
                attach_prop_interact(ctx.reg, tp, iToilet);
                ++placed;
            }
            if (cryo_place_crate(ctx, cx + 4, cy - 2, 2, kFacePosX,
                                 PropId::WoodBox, container_row("safe"),
                                 125u) != entt::null)
                ++placed;
        }
    }
}

void cryo_place_control(const FloorPlaceCtx& ctx, std::uint32_t& placed) {
    const InteractId iTerm = interact_row("terminal");

    const Entity term =
        cryo_place_stand(ctx, 63, 54, 2, kFaceNegY, PropId::Terminal);
    if (term != entt::null) {
        attach_prop_interact(ctx.reg, term, iTerm);
        ++placed;
    }
    if (cryo_place_stand(ctx, 67, 54, 2, kFaceNegY,
                         PropId::PowerTransformer) != entt::null)
        ++placed;
    if (cryo_place_stand(ctx, 58, 54, 2, kFaceNegY, PropId::Autoclave) !=
        entt::null)
        ++placed;
    if (cryo_place_stand(ctx, 70, 66, 2, kFacePosX, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (cryo_place_stand(ctx, 57, 70, 2, kFaceNegX, PropId::Radiator) !=
        entt::null)
        ++placed;
    if (cryo_place_stand(ctx, 68, 73, 2, kFacePosY, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (cryo_place_wall_prop(ctx, 63, 51, 4, kFacePosY,
                             PropId::SignDanger6000v) != entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 55, 62, 2, kFaceNegX, PropId::SupplyCrate,
                         container_row("switchboard_box"), 130u) != entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 72, 62, 2, kFacePosX, PropId::WoodBox,
                         container_row("technical_closet"), 131u) != entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 63, 70, 2, kFacePosY, PropId::SupplyCrate,
                         container_row("safe"), 132u) != entt::null)
        ++placed;
}

void cryo_place_wings(const FloorPlaceCtx& ctx, std::uint32_t& placed) {
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iSink = interact_row("sink");

    const Entity ab1 = cryo_place_stand(ctx, 85, 61, 2, kFaceNegY,
                                        PropId::SupplyCrate);
    if (ab1 != entt::null) {
        attach_crate(ctx.reg, ab1, container_row("military_locker"),
                     ctx.number, hash3(ctx.seed, 140u, 85061u));
        ++placed;
    }
    if (cryo_place_crate(ctx, 89, 61, 2, kFaceNegY, PropId::SupplyCrate,
                         container_row("military_locker"), 141u) != entt::null)
        ++placed;
    if (cryo_place_stand(ctx, 86, 65, 2, kFaceNegX, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (cryo_place_wall_prop(ctx, 87, 57, 4, kFacePosY,
                             PropId::SignHighVoltage) != entt::null)
        ++placed;

    const Entity lb1 = cryo_place_stand(ctx, 85, 81, 2, kFaceNegY,
                                        PropId::LabBench);
    if (lb1 != entt::null) {
        attach_prop_interact(ctx.reg, lb1, iLab);
        ++placed;
    }
    const Entity lb2 = cryo_place_stand(ctx, 90, 81, 2, kFaceNegY,
                                        PropId::LabBench);
    if (lb2 != entt::null) {
        attach_prop_interact(ctx.reg, lb2, iLab);
        ++placed;
    }
    if (cryo_place_stand(ctx, 93, 81, 2, kFaceNegY, PropId::Autoclave) !=
        entt::null)
        ++placed;
    const Entity lTerm =
        cryo_place_stand(ctx, 93, 86, 2, kFacePosX, PropId::Terminal);
    if (lTerm != entt::null) {
        attach_prop_interact(ctx.reg, lTerm, iTerm);
        ++placed;
    }
    const Entity lSink =
        cryo_place_stand(ctx, 84, 87, 2, kFaceNegX, PropId::Sink);
    if (lSink != entt::null) {
        attach_prop_interact(ctx.reg, lSink, iSink);
        ++placed;
    }
    if (cryo_place_stand(ctx, 88, 86, 2, kFaceNegY, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (cryo_place_stand(ctx, 84, 85, 2, kFaceNegX, PropId::ReagentSack) !=
        entt::null)
        ++placed;
    if (cryo_place_wall_prop(ctx, 88, 77, 4, kFacePosY,
                             PropId::SignBiohazard) != entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 93, 87, 2, kFacePosX, PropId::MedicineCabinet,
                         container_row("nii_locker"), 150u) != entt::null)
        ++placed;

    const Entity lb3 = cryo_place_stand(ctx, 59, 85, 2, kFaceNegY,
                                        PropId::LabBench);
    if (lb3 != entt::null) {
        attach_prop_interact(ctx.reg, lb3, iLab);
        ++placed;
    }
    if (cryo_place_stand(ctx, 64, 85, 2, kFaceNegY, PropId::Autoclave) !=
        entt::null)
        ++placed;
    if (cryo_place_stand(ctx, 57, 90, 2, kFaceNegX, PropId::Radiator) !=
        entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 65, 90, 2, kFacePosX, PropId::MedicineCabinet,
                         container_row("nii_locker"), 151u) != entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 57, 91, 2, kFaceNegX, PropId::WoodBox,
                         container_row("workshop_cabinet"), 152u) != entt::null)
        ++placed;

    const Entity sb = cryo_place_stand(ctx, 60, 36, 2, kFaceNegY,
                                       PropId::Bench);
    if (sb != entt::null) ++placed;
    const Entity sSink =
        cryo_place_stand(ctx, 62, 36, 2, kFaceNegY, PropId::Sink);
    if (sSink != entt::null) {
        attach_prop_interact(ctx.reg, sSink, iSink);
        ++placed;
    }
    const Entity sTp =
        cryo_place_stand(ctx, 58, 35, 2, kFaceNegX, PropId::ToiletPan);
    if (sTp != entt::null) {
        attach_prop_interact(ctx.reg, sTp, interact_row("toilet_pan"));
        ++placed;
    }
    if (cryo_place_crate(ctx, 63, 40, 2, kFacePosY, PropId::SupplyCrate,
                         container_row("plumber_closet"), 160u) != entt::null)
        ++placed;
}

void cryo_place_deck_and_secrets(const FloorPlaceCtx& ctx,
                                 std::uint32_t& placed) {
    const InteractId iTerm = interact_row("terminal");

    for (int y = 34; y <= 92; y += 14) {
        if (cryo_place_stand(ctx, 26, y, 8, kFacePosX, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (cryo_place_stand(ctx, 101, y + 6, 8, kFaceNegX,
                             PropId::CableDrum) != entt::null)
            ++placed;
    }

    const Entity dTerm =
        cryo_place_stand(ctx, 60, 21, 8, kFaceNegY, PropId::Terminal);
    if (dTerm != entt::null) {
        attach_prop_interact(ctx.reg, dTerm, iTerm);
        ++placed;
    }
    if (cryo_place_stand(ctx, 64, 21, 8, kFaceNegY, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 68, 22, 8, kFacePosX, PropId::SupplyCrate,
                         container_row("switchboard_box"), 170u) != entt::null)
        ++placed;

    if (cryo_place_crate(ctx, 62, 23, 8, kFacePosY, PropId::SupplyCrate,
                         container_row("safe"), 171u) != entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 65, 23, 8, kFacePosY, PropId::WoodBox,
                         container_row("reactor_core_safe"), 172u) !=
        entt::null)
        ++placed;

    const int s3i =
        static_cast<int>(hash3(static_cast<std::uint32_t>(ctx.number),
                               ctx.seed, 0x533u) % 3u);
    const CryoHall box = cryo_vault_s3_box(ctx.number, ctx.seed, s3i);
    if (cryo_place_stand(ctx, box.x0 - 1, box.y0, 2, kFacePosX,
                         PropId::GasCylinder) != entt::null)
        ++placed;

    if (cryo_place_crate(ctx, 113, 113, 2, kFacePosX, PropId::SupplyCrate,
                         container_row("safe"), 180u) != entt::null)
        ++placed;
    if (cryo_place_crate(ctx, 110, 114, 2, kFaceNegX, PropId::WoodBox,
                         container_row("military_locker"), 181u) != entt::null)
        ++placed;
    if (cryo_place_stand(ctx, 111, 111, 2, kFaceNegY, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
}

}  // namespace

std::uint32_t cryo_vault_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 14u) return 0u;
    std::uint32_t placed = 0u;
    cryo_place_foyers(ctx, placed);
    cryo_place_halls(ctx, placed);
    cryo_place_control(ctx, placed);
    cryo_place_wings(ctx, placed);
    cryo_place_deck_and_secrets(ctx, placed);
    return placed;
}

}
