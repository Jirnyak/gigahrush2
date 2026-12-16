#include "game/floors/conduit/conduit.h"

#include <array>
#include <cstdint>
#include <vector>

#include "core/rng.h"
#include "core/math.h"
#include "core/wrap.h"
#include "world/materials.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr std::uint32_t kCnMaxLights = 280u;
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

struct CnLightBudget {
    std::uint32_t used = 0u;
};

Entity cn_place_light(const FloorPlaceCtx& ctx, CnLightBudget& budget, int cx,
                      int cy, int cz, std::uint8_t face, PropId prop,
                      LightId lid, float dropM) {
    if (budget.used >= kCnMaxLights || lid == kNoLight) return entt::null;
    const Entity e = place_prop_hanging(ctx.reg, ctx.world, ctx.layer, cx, cy,
                                        cz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ++budget.used;
    return e;
}

Entity cn_place_stand(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                      std::uint8_t backFace, PropId id) {
    return place_prop_standing(ctx.reg, ctx.world, ctx.layer, cx, cy, floorZ,
                               kFacePosZ, backFace, id);
}

template <typename K>
Entity cn_place_crate(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                      std::uint8_t backFace, PropId id, K ckind,
                      std::uint32_t salt) {
    const Entity e = cn_place_stand(ctx, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(
        ctx.reg, e, ckind, ctx.number,
        hash3(ctx.seed, salt, static_cast<std::uint32_t>(cx * 131 + cy)));
    return e;
}

Entity cn_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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
    else if (axis == 1) pos.y += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    else pos.z += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    const float yaw = (axis == 0) ? 1.5707963f : 0.0f;
    return spawn_prop_from_id(ctx.reg, ctx.world, pos, anc, id, ctx.layer, yaw,
                              0u, true);
}

void cn_place_hubs_and_aquariums(const FloorPlaceCtx& ctx,
                                 CnLightBudget& budget,
                                 std::uint32_t& placed) {
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");
    const InteractId iLab = interact_row("lab_bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (cn_place_light(ctx, budget, hx + 4, hy, 29, kFaceNegZ,
                           PropId::FloodLamp, (hub & 1) == 0 ? lRed : lCyan,
                           1.4f) != entt::null)
            ++placed;

        const Entity term =
            cn_place_stand(ctx, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (budget.used < kCnMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++budget.used;
            }
            ++placed;
        }

        const Entity fnt = cn_place_stand(ctx, hx + 5, hy + 4, 2, 0u,
                                          PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }

        if (cn_place_wall_prop(ctx, hx, hy - 1, 4, 2u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, hx + 4, hy - 2, 2, 3u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, hx - 4, hy - 3, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, hx - 4, hy + 3, 2, 1u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, hx + 5, hy - 4, 2, 0u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, hx - 4, hy + 5, 2, 1u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (cn_place_wall_prop(ctx, hx - 7, hy + 2, 4, 1u,
                               PropId::SignDanger6000v) != entt::null)
            ++placed;

        const int shX = hx - 9;
        const int shY = hy;
        if (cn_place_crate(ctx, shX, shY, 2, 0u, PropId::SupplyCrate,
                           container_row("shelter_reserve"),
                           100u + static_cast<std::uint32_t>(hub)) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, shX + 1, shY, 2, 0u, PropId::WoodBox,
                           container_row("conduit_caisson_stash"),
                           110u + static_cast<std::uint32_t>(hub)) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, shX, shY, 7, kFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;

        const Entity bnch =
            cn_place_stand(ctx, hx - 3, hy + 4, 2, 0u, PropId::Bench);
        if (bnch != entt::null) {
            attach_prop_interact(ctx.reg, bnch, iBench);
            ++placed;
        }
        if (cn_place_crate(ctx, hx - 5, hy - 2, 2, 1u, PropId::SupplyCrate,
                           container_row("conduit_airlock_cache"),
                           120u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;

        for (int arm = 0; arm < 4; ++arm) {
            for (int k = 1; k <= 2; ++k) {
                const int nx =
                    hx + (arm == 0 ? 10 * k : (arm == 1 ? -10 * k : 0));
                const int ny =
                    hy + (arm == 2 ? 10 * k : (arm == 3 ? -10 * k : 0));
                if (nx < 2 || nx > 125 || ny < 2 || ny > 125) continue;
                const LightId lNav = arm == 0 ? lRed
                                             : (arm == 1 ? lCyan
                                                         : (arm == 2 ? lEmerg
                                                                     : lCage));
                if (cn_place_light(ctx, budget, nx, ny, 28, kFaceNegZ,
                                   PropId::FloodLamp, lNav, 1.0f) != entt::null)
                    ++placed;
            }
        }
    }

    static constexpr int kAquaOrigin[4][2] = {
        {28, 10}, {92, 10}, {28, 74}, {92, 74},
    };
    for (int i = 0; i < 4; ++i) {
        const int ox = kAquaOrigin[i][0];
        const int oy = kAquaOrigin[i][1];

        if (cn_place_light(ctx, budget, ox + 7, oy + 6, 10, kFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.35f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, ox + 7, oy + 6, 18, kFaceNegZ,
                           PropId::BareBulb, lUv, 0.35f) != entt::null)
            ++placed;

        if (cn_place_light(ctx, budget, ox + 3, oy + 14, 12, kFaceNegZ,
                           PropId::BareBulb, lCage, 0.30f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, ox + 11, oy + 14, 12, kFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.30f) != entt::null)
            ++placed;

        if (cn_place_wall_prop(ctx, ox, oy + 12, 4, 0u, PropId::SignBiohazard) !=
            entt::null)
            ++placed;

        if (cn_place_stand(ctx, ox + 2, oy + 15, 2, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 12, oy + 15, 2, 2u,
                           PropId::ToxicCanister) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 7, oy + 15, 2, 2u, PropId::GasCylinder) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 4, oy + 15, 2, 2u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 9, oy + 15, 2, 2u, PropId::AcidCanister) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 1, oy + 15, 2, 2u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 13, oy + 15, 2, 2u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (cn_place_crate(ctx, ox + 5, oy + 15, 2, 2u, PropId::MedicineCabinet,
                           container_row("med_cabinet"),
                           220u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, ox + 3, oy + 15, 2, 2u, PropId::SupplyCrate,
                           container_row("nii_locker"),
                           230u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        const Entity lab =
            cn_place_stand(ctx, ox + 6, oy + 15, 2, 2u, PropId::LabBench);
        if (lab != entt::null) {
            attach_prop_interact(ctx.reg, lab, iLab);
            ++placed;
        }
        if (cn_place_stand(ctx, ox + 8, oy + 15, 2, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 10, oy + 15, 2, 2u, PropId::Autoclave) !=
            entt::null)
            ++placed;
    }
}

void cn_place_labyrinth_and_secret_s2(const FloorPlaceCtx& ctx,
                                      CnLightBudget& budget,
                                      std::uint32_t& placed) {
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lTerm = light_row("terminal");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iBench = interact_row("bench");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");

    for (int x = 10; x < kMacroDim; x += 20) {
        if (cn_place_light(ctx, budget, x, 25, 12, kFaceNegZ, PropId::BareBulb,
                           lCage, 0.30f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, x, 89, 12, kFaceNegZ, PropId::BareBulb,
                           lCage, 0.30f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, x, 25, 20, kFaceNegZ, PropId::BareBulb,
                           lSodium, 0.35f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, x, 89, 20, kFaceNegZ, PropId::BareBulb,
                           lSodium, 0.35f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, x, 50, 29, kFaceNegZ, PropId::FloodLamp,
                           lSodium, 1.2f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, x, 114, 29, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 1.2f) != entt::null)
            ++placed;
    }

    static constexpr int kPumpPosts[8][2] = {
        {26, 23}, {40, 23}, {90, 23}, {104, 23},
        {26, 87}, {40, 87}, {90, 87}, {104, 87},
    };
    for (int i = 0; i < 8; ++i) {
        const int px = kPumpPosts[i][0];
        const int py = kPumpPosts[i][1];
        if (cn_place_stand(ctx, px, py, 2, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, px + 1, py, 2, 2u, PropId::GasCylinder) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, px + 2, py, 2, 2u, PropId::AcidCanister) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, px + 3, py, 2, 2u, PropId::ElectricalShield) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, px, py + 3, 2, 3u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, px + 2, py + 3, 2, 3u,
                           (i & 1) == 0 ? PropId::SignDanger6000v
                                        : PropId::SignHighVoltage) !=
            entt::null)
            ++placed;
        if (cn_place_crate(
                ctx, px + 3, py + 3, 2, 3u,
                (i & 1) == 0 ? PropId::WoodBox : PropId::SupplyCrate,
                (i % 3) == 0 ? container_row("plumber_closet")
                             : ((i % 3) == 1
                                    ? container_row("switchboard_box")
                                    : container_row("conduit_caisson_stash")),
                310u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, px + 1, py + 1, 12, kFaceNegZ,
                           PropId::BareBulb, lCage, 0.30f) != entt::null)
            ++placed;
    }

    static constexpr int kAirlockCols[4] = {24, 44, 88, 108};
    static constexpr int kAirlockRows[2] = {23, 87};
    for (int ay : kAirlockRows) {
        for (int ax : kAirlockCols) {
            if (cn_place_light(ctx, budget, ax, ay + 1, 12, kFaceNegZ,
                               PropId::BareBulb, lEmerg, 0.30f) != entt::null)
                ++placed;
        }
    }

    static constexpr int kOvbPosts[2][2] = {{36, 56}, {100, 56}};
    for (int pi = 0; pi < 2; ++pi) {
        const int ox = kOvbPosts[pi][0];
        const int oy = kOvbPosts[pi][1];
        const Entity tbl =
            cn_place_stand(ctx, ox, oy, 2, 2u, PropId::KitchenTable);
        if (tbl != entt::null) {
            attach_prop_interact(ctx.reg, tbl, iTable);
            ++placed;
        }
        if (cn_place_stand(ctx, ox - 1, oy, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 1, oy, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox - 2, oy + 2, 2, 3u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 2, oy + 2, 2, 3u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 2, oy - 2, 2, 2u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        const Entity term =
            cn_place_stand(ctx, ox - 2, oy - 2, 2, 2u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (budget.used < kCnMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++budget.used;
            }
            ++placed;
        }
        const Entity bed =
            cn_place_stand(ctx, ox + 4, oy, 2, 1u, PropId::BedCot);
        if (bed != entt::null) {
            attach_prop_interact(ctx.reg, bed, iBed);
            ++placed;
        }
        if (cn_place_crate(ctx, ox - 4, oy - 1, 2, 0u, PropId::SupplyCrate,
                           pi == 0 ? container_row("military_locker")
                                   : container_row("guard_locker"),
                           410u + static_cast<std::uint32_t>(pi)) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, ox - 4, oy + 1, 2, 0u, PropId::WoodBox,
                           container_row("conduit_caisson_stash"),
                           420u + static_cast<std::uint32_t>(pi)) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, ox + 4, oy + 2, 2, 3u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, ox, oy, 12, kFaceNegZ, PropId::BareBulb,
                           lDuty, 0.35f) != entt::null)
            ++placed;
    }

    static constexpr int kWorkshops[2][2] = {{30, 40}, {30, 115}};
    for (int wi = 0; wi < 2; ++wi) {
        const int wx = kWorkshops[wi][0];
        const int wy = kWorkshops[wi][1];
        const Entity lathe = cn_place_stand(ctx, wx, wy, 2, 0u, PropId::Lathe);
        if (lathe != entt::null) {
            attach_prop_interact(ctx.reg, lathe, iLathe);
            ++placed;
        }
        const Entity wb =
            cn_place_stand(ctx, wx + 2, wy, 2, 0u, PropId::Workbench);
        if (wb != entt::null) {
            attach_prop_interact(ctx.reg, wb, iWb);
            ++placed;
        }
        if (cn_place_stand(ctx, wx + 4, wy, 2, 0u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, wx, wy + 2, 2, 2u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, wx + 2, wy + 2, 2, 2u, PropId::FuelBarrel) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, wx + 4, wy + 2, 2, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, wx - 2, wy + 1, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (cn_place_crate(ctx, wx - 2, wy, 2, 1u, PropId::SupplyCrate,
                           container_row("workshop_cabinet"),
                           450u + static_cast<std::uint32_t>(wi)) != entt::null)
            ++placed;
        const Entity term =
            cn_place_stand(ctx, wx - 2, wy - 2, 2, 2u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (budget.used < kCnMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++budget.used;
            }
            ++placed;
        }
    }

    static constexpr int kSanBlocks[2][2] = {{94, 102}, {92, 115}};
    for (int si = 0; si < 2; ++si) {
        const int sx0 = kSanBlocks[si][0];
        const int sy0 = kSanBlocks[si][1];
        const Entity tp =
            cn_place_stand(ctx, sx0, sy0, 2, 0u, PropId::ToiletPan);
        if (tp != entt::null) {
            attach_prop_interact(ctx.reg, tp, iToilet);
            ++placed;
        }
        const Entity sk =
            cn_place_stand(ctx, sx0 + 2, sy0, 2, 0u, PropId::Sink);
        if (sk != entt::null) {
            attach_prop_interact(ctx.reg, sk, iSink);
            ++placed;
        }
        const Entity bn =
            cn_place_stand(ctx, sx0 + 4, sy0, 2, 0u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        const Entity df = cn_place_stand(ctx, sx0 + 4, sy0 + 2, 2, 2u,
                                         PropId::DrinkingFountain);
        if (df != entt::null) {
            attach_prop_interact(ctx.reg, df, iFountain);
            ++placed;
        }
        if (cn_place_stand(ctx, sx0, sy0 + 2, 2, 2u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (cn_place_crate(ctx, sx0 + 2, sy0 + 2, 2, 2u,
                           PropId::MedicineCabinet,
                           container_row("med_cabinet"),
                           480u + static_cast<std::uint32_t>(si)) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, sx0 - 2, sy0 + 1, 2, 1u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, sx0 - 2, sy0, 2, 1u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, sx0 + 6, sy0, 2, 0u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, sx0 + 6, sy0 + 2, 2, 2u,
                           PropId::SignQuarantine) != entt::null)
            ++placed;
    }

    static constexpr int kDeckSpots[8][2] = {
        {28, 25}, {40, 25}, {92, 25}, {104, 25},
        {28, 89}, {40, 89}, {92, 89}, {104, 89},
    };
    const int deckFloorZs[2] = {12, 20};
    for (int di = 0; di < 2; ++di) {
        const int fz = deckFloorZs[di];
        for (int i = 0; i < 8; ++i) {
            const int dx = kDeckSpots[i][0];
            const int dy = kDeckSpots[i][1];
            if (cn_place_stand(ctx, dx, dy - 1, fz, 2u,
                               (i & 1) == 0 ? PropId::ToxicCanister
                                            : PropId::GasCylinder) !=
                entt::null)
                ++placed;
            if ((i & 3) == 0) {
                if (cn_place_stand(ctx, dx + 1, dy - 1, fz, 2u,
                                   PropId::AcidBarrel) != entt::null)
                    ++placed;
            }
            if (i == 0) {
                if (cn_place_stand(ctx, dx - 1, dy, fz, 2u,
                                   PropId::SignBiohazard) != entt::null)
                    ++placed;
            }
            if (cn_place_stand(ctx, dx + 2, dy, fz, 0u,
                               (di == 0) ? PropId::CableDrum
                                         : PropId::WaterValve) != entt::null)
                ++placed;
            if ((i & 1) == 0) {
                if (cn_place_crate(
                        ctx, dx + 3, dy, fz, 0u, PropId::WoodBox,
                        (di == 0) ? container_row("conduit_liquidator_drop")
                                  : container_row("technical_closet"),
                        510u + static_cast<std::uint32_t>(di * 16 + i)) !=
                    entt::null)
                    ++placed;
            } else {
                if (cn_place_stand(ctx, dx + 3, dy, fz, 0u,
                                   PropId::MetalChair) != entt::null)
                    ++placed;
            }
        }
    }

    const std::uint32_t bh =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0xC1D1u);
    static constexpr int kSeedBlock[4][2] = {
        {46, 58}, {110, 58}, {46, 118}, {110, 118},
    };
    const int sbIdx = static_cast<int>((bh >> 11) & 3u);
    const int sbx = kSeedBlock[sbIdx][0];
    const int sby = kSeedBlock[sbIdx][1];
    if (cn_place_stand(ctx, sbx - 1, sby - 2, 2, 2u, PropId::AcidCanister) !=
        entt::null)
        ++placed;
    if (cn_place_stand(ctx, sbx + 1, sby - 2, 2, 2u, PropId::SignDanger6000v) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, sbx, sby + 3, 2, 3u, PropId::WoodBox,
                       container_row("conduit_liquidator_drop"), 590u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, sbx - 2, sby + 3, 2, 3u, PropId::SupplyCrate,
                       container_row("conduit_caisson_stash"), 911u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, 61, 20, 2, 0u, PropId::SupplyCrate,
                       container_row("conduit_caisson_stash"), 910u) !=
        entt::null)
        ++placed;

    static constexpr int kS2Origins[3][2] = {
        {56, 52}, {56, 36}, {56, 112},
    };
    const std::uint32_t s2Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0xC152u) % 3u;
    const int sx = kS2Origins[s2Ix][0];
    const int sy = kS2Origins[s2Ix][1];

    if (cn_place_stand(ctx, sx + 5, sy - 3, 2, 3u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (cn_place_stand(ctx, sx + 7, sy - 3, 2, 3u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;

    if (cn_place_crate(ctx, sx + 6, sy + 6, 2, 0u, PropId::SupplyCrate,
                       container_row("conduit_airlock_cache"), 9301u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, sx + 7, sy + 6, 2, 0u, PropId::WoodBox,
                       container_row("conduit_liquidator_drop"), 9302u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, sx + 5, sy + 6, 2, 0u, PropId::SupplyCrate,
                       container_row("conduit_caisson_stash"), 9303u) !=
        entt::null)
        ++placed;
    if (cn_place_light(ctx, budget, sx + 6, sy + 6, 8, kFaceNegZ,
                       PropId::BareBulb, lEmerg, 0.30f) != entt::null)
        ++placed;

    static constexpr int kLootSpots[6][2] = {
        {30, 36}, {94, 36}, {30, 100}, {94, 100}, {54, 100}, {116, 100},
    };
    for (int i = 0; i < 6; ++i) {
        if (cn_place_crate(ctx, kLootSpots[i][0], kLootSpots[i][1], 2, 0u,
                           (i & 1) == 0 ? PropId::SupplyCrate : PropId::WoodBox,
                           (i % 3) == 0
                               ? container_row("conduit_caisson_stash")
                               : container_row("conduit_liquidator_drop"),
                           600u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
    }
}

void cn_place_drain(const FloorPlaceCtx& ctx, CnLightBudget& budget,
                    std::uint32_t& placed) {
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iWb = interact_row("workbench");

    for (int x = 28; x <= 108; x += 16) {
        if (cn_place_light(ctx, budget, x, 64, 2, kFaceNegZ, PropId::BareBulb,
                           lEmerg, 0.25f) != entt::null)
            ++placed;
    }

    static constexpr int kDrainPosts[2][2] = {{40, 64}, {84, 64}};
    for (int i = 0; i < 2; ++i) {
        const int px = kDrainPosts[i][0];
        const int py = kDrainPosts[i][1];
        if (cn_place_stand(ctx, px, py - 1, 0, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, px + 1, py - 1, 0, 2u, PropId::GasCylinder) !=
            entt::null)
            ++placed;
        const Entity wb =
            cn_place_stand(ctx, px, py + 1, 0, 3u, PropId::Workbench);
        if (wb != entt::null) {
            attach_prop_interact(ctx.reg, wb, iWb);
            ++placed;
        }
        if (cn_place_crate(ctx, px + 1, py + 1, 0, 3u, PropId::WoodBox,
                           container_row("conduit_caisson_stash"),
                           700u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
    }
}

}

std::uint32_t conduit_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    CnLightBudget budget;
    std::uint32_t placed = 0u;
    cn_place_hubs_and_aquariums(ctx, budget, placed);
    cn_place_labyrinth_and_secret_s2(ctx, budget, placed);
    cn_place_drain(ctx, budget, placed);
    return placed;
}

}
