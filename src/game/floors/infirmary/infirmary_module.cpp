#include "game/floors/infirmary/infirmary.h"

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

inline constexpr int kInfTierCount = 4;
inline constexpr int kInfTierWalkZ[kInfTierCount] = {3, 11, 19, 27};
inline constexpr std::uint32_t kInfMaxLights = 256u;
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

struct InfLightBudget {
    std::uint32_t used = 0u;
};

Entity inf_place_light(const FloorPlaceCtx& ctx, InfLightBudget& budget, int cx,
                       int cy, int cz, std::uint8_t face, PropId prop,
                       LightId lid, float dropM) {
    if (budget.used >= kInfMaxLights || lid == kNoLight) return entt::null;
    const Entity e = place_prop_hanging(ctx.reg, ctx.world, ctx.layer, cx, cy,
                                        cz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ++budget.used;
    return e;
}

Entity inf_place_stand(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                       std::uint8_t backFace, PropId id) {
    return place_prop_standing(ctx.reg, ctx.world, ctx.layer, cx, cy, floorZ,
                               kFacePosZ, backFace, id);
}

template <typename K>
Entity inf_place_crate(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                       std::uint8_t backFace, PropId id, K ckind,
                       std::uint32_t salt) {
    const Entity e = inf_place_stand(ctx, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(
        ctx.reg, e, ckind, ctx.number,
        hash3(ctx.seed, salt, static_cast<std::uint32_t>(cx * 131 + cy)));
    return e;
}

Entity inf_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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

void inf_place_receptions_and_hubs(const FloorPlaceCtx& ctx,
                                   InfLightBudget& budget,
                                   std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");

    const LightId quadA[4] = {lDrl, lUv, lEmerg, lUv};
    const LightId quadB[4] = {lDrl, lDrl, lDrl, lSodium};

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (inf_place_light(ctx, budget, hx + 4, hy, 10, kFaceNegZ,
                            PropId::BareBulb, (hub & 1) == 0 ? lCyan : lRed,
                            0.30f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, budget, hx - 4, hy + 4, 10, kFaceNegZ,
                            PropId::FloodLamp, quadA[hub], 0.30f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, budget, hx + 4, hy - 4, 10, kFaceNegZ,
                            PropId::FloodLamp, quadB[hub], 0.30f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, budget, hx + 8, hy, 10, kFaceNegZ,
                            PropId::BareBulb, lUv, 0.35f) != entt::null)
            ++placed;

        const Entity term =
            inf_place_stand(ctx, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (budget.used < kInfMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++budget.used;
            }
            ++placed;
        }

        if (inf_place_stand(ctx, hx + 3, hy + 4, 2, 2u,
                            PropId::HospitalGurney) != entt::null)
            ++placed;
        if (inf_place_crate(ctx, hx - 4, hy - 3, 2, 1u, PropId::MedicineCabinet,
                            container_row("infirmary_triage_tray"),
                            100u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;

        const Entity fnt = inf_place_stand(ctx, hx - 4, hy + 4, 2, 1u,
                                           PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }
        const Entity bn =
            inf_place_stand(ctx, hx + 5, hy + 4, 2, 0u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }

        if (inf_place_wall_prop(ctx, hx, hy - 1, 4, 2u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;

        const int shX = hx - 9;
        const int shY = hy;
        if (inf_place_crate(ctx, shX, shY, 2, 0u, PropId::SupplyCrate,
                            container_row("shelter_reserve"),
                            110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (inf_place_crate(ctx, shX + 1, shY, 2, 0u, PropId::MedicineCabinet,
                            container_row("med_cabinet"),
                            120u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (inf_place_light(ctx, budget, shX, shY, 7, kFaceNegZ,
                            PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;

        if (hub == 2) {
            const Entity tp =
                inf_place_stand(ctx, hx - 4, hy + 6, 2, 1u, PropId::ToiletPan);
            if (tp != entt::null) {
                attach_prop_interact(ctx.reg, tp, iToilet);
                ++placed;
            }
            const Entity sk =
                inf_place_stand(ctx, hx - 3, hy + 6, 2, 1u, PropId::Sink);
            if (sk != entt::null) {
                attach_prop_interact(ctx.reg, sk, iSink);
                ++placed;
            }
        }
    }
}

void inf_place_vertical_atriums_and_boxes(const FloorPlaceCtx& ctx,
                                          InfLightBudget& budget,
                                          std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iLab = interact_row("lab_bench");

    struct AtriumBoxDef {
        int x0, y0, wellX0, wellY0, wellX1, wellY1;
    };
    static constexpr AtriumBoxDef kAtriums[2] = {
        {24, 24, 34, 34, 54, 54},
        {88, 24, 96, 34, 114, 54},
    };

    for (int ai = 0; ai < 2; ++ai) {
        const AtriumBoxDef& a = kAtriums[ai];
        const int midX = (a.wellX0 + a.wellX1) / 2;
        const int midY = (a.wellY0 + a.wellY1) / 2;

        if (inf_place_light(ctx, budget, midX - 4, midY - 4, 33, kFaceNegZ,
                            PropId::FloodLamp, lDrl, 1.0f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, budget, midX + 4, midY + 4, 33, kFaceNegZ,
                            PropId::FloodLamp, lUv, 1.0f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, budget, midX, midY, 33, kFaceNegZ,
                            PropId::FloodLamp, lDrl, 1.5f) != entt::null)
            ++placed;

        if (inf_place_stand(ctx, midX - 3, midY + 2, 2, 0u,
                            PropId::HospitalGurney) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, midX + 3, midY - 2, 2, 1u,
                            PropId::HospitalGurney) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, midX, midY + 5, 2, 2u, PropId::Autoclave) !=
            entt::null)
            ++placed;
        const Entity lb =
            inf_place_stand(ctx, midX - 5, midY - 5, 2, 3u, PropId::LabBench);
        if (lb != entt::null) {
            attach_prop_interact(ctx.reg, lb, iLab);
            ++placed;
        }
        if (inf_place_crate(ctx, midX + 5, midY + 5, 2, 0u, PropId::SupplyCrate,
                            container_row("infirmary_quarantine_bin"),
                            300u + static_cast<std::uint32_t>(ai)) != entt::null)
            ++placed;

        for (int ti = 0; ti < kInfTierCount; ++ti) {
            const int floorZ = kInfTierWalkZ[ti] - 1;
            const int ceilZ =
                (ti + 1 < kInfTierCount) ? (kInfTierWalkZ[ti + 1] - 1) : 33;
            const int sideXs[2] = {a.x0 + 2, a.wellX1 + 7};

            for (int side = 0; side < 2; ++side) {
                const int bx = sideXs[side];
                for (int bi = 0; bi < 4; ++bi) {
                    const int by = a.y0 + 5 + bi * 8;
                    const Entity bed = inf_place_stand(
                        ctx, bx, by, floorZ, side == 0 ? 1u : 0u, PropId::BedCot);
                    if (bed != entt::null) {
                        attach_prop_interact(ctx.reg, bed, iBed);
                        ++placed;
                    }
                    if (((bi + ti) & 1) == 0) {
                        if (inf_place_light(ctx, budget, bx + (side == 0 ? 5 : -5),
                                            by, ceilZ, kFaceNegZ,
                                            PropId::BareBulb,
                                            ((bi + side) & 1) == 0 ? lUv : lDrl,
                                            0.30f) != entt::null)
                            ++placed;
                    }
                    if (bi == 1 && ti < 2) {
                        if (inf_place_crate(
                                ctx, bx + 1, by + 1, floorZ, 0u,
                                PropId::MedicineCabinet,
                                container_row("infirmary_triage_tray"),
                                400u + static_cast<std::uint32_t>(ai * 32 + ti * 8 +
                                                                  side * 4 + bi)) !=
                            entt::null)
                            ++placed;
                    }
                }
            }

            if (inf_place_light(ctx, budget, midX, a.wellY0 - 3, ceilZ,
                                kFaceNegZ, PropId::BareBulb, lEmerg, 0.30f) !=
                entt::null)
                ++placed;
        }
    }
}

void inf_place_surgical_and_secrets(const FloorPlaceCtx& ctx,
                                    InfLightBudget& budget,
                                    std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iWb = interact_row("workbench");

    for (int sx = 32; sx <= 52; sx += 10) {
        if (inf_place_light(ctx, budget, sx, 102, 18, kFaceNegZ,
                            PropId::FloodLamp, lUv, 0.8f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, budget, sx, 94, 10, kFaceNegZ,
                            PropId::BareBulb, lDrl, 0.30f) != entt::null)
            ++placed;
    }

    if (inf_place_stand(ctx, 42, 103, 2, 0u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, 48, 103, 2, 0u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, 36, 108, 2, 2u, PropId::Autoclave) != entt::null)
        ++placed;
    const Entity lb = inf_place_stand(ctx, 38, 108, 2, 2u, PropId::LabBench);
    if (lb != entt::null) {
        attach_prop_interact(ctx.reg, lb, iLab);
        ++placed;
    }
    const Entity wb = inf_place_stand(ctx, 96, 102, 2, 0u, PropId::Workbench);
    if (wb != entt::null) {
        attach_prop_interact(ctx.reg, wb, iWb);
        ++placed;
    }

    if (inf_place_crate(ctx, 52, 108, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_quarantine_bin"), 501u) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, 98, 106, 2, 0u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 502u) != entt::null)
        ++placed;

    if (inf_place_wall_prop(ctx, 24, 98, 4, 0u,
                            PropId::SignInfirmaryQuarantine) != entt::null)
        ++placed;
    if (inf_place_wall_prop(ctx, 60, 98, 4, 1u, PropId::SignQuarantine) !=
        entt::null)
        ++placed;

    if (inf_place_stand(ctx, 32, 44, 2, 1u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, 32, 43, 2, 1u, PropId::MedicineCabinet,
                        container_row("infirmary_triage_tray"), 9498u) != entt::null)
        ++placed;
    static constexpr int kVaultOrigins[3][2] = {
        {66, 96}, {52, 6}, {114, 96},
    };
    const std::uint32_t vIx =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0x1251u) % 3u;
    const int vx = kVaultOrigins[vIx][0];
    const int vy = kVaultOrigins[vIx][1];

    if (inf_place_crate(ctx, vx - 1, vy + 4, 2, 0u, PropId::WoodBox,
                        container_row("infirmary_quarantine_bin"), 9499u) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, vx + 4, vy - 3, 2, 3u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;

    if (inf_place_crate(ctx, vx + 5, vy + 5, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_pharma_safe"), 9501u) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, vx + 6, vy + 5, 2, 0u, PropId::MedicineCabinet,
                        container_row("infirmary_triage_tray"), 9502u) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, vx + 5, vy + 6, 2, 0u, PropId::WoodBox,
                        container_row("infirmary_quarantine_bin"), 9503u) !=
        entt::null)
        ++placed;
    if (inf_place_light(ctx, budget, vx + 2, vy + 4, 7, kFaceNegZ,
                        PropId::BareBulb, lUv, 0.30f) != entt::null)
        ++placed;
    if (inf_place_light(ctx, budget, vx + 5, vy + 2, 7, kFaceNegZ,
                        PropId::BareBulb, lEmerg, 0.30f) != entt::null)
        ++placed;
}

}

std::uint32_t infirmary_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    InfLightBudget budget;
    std::uint32_t placed = 0u;
    inf_place_receptions_and_hubs(ctx, budget, placed);
    inf_place_vertical_atriums_and_boxes(ctx, budget, placed);
    inf_place_surgical_and_secrets(ctx, budget, placed);
    return placed;
}

}
