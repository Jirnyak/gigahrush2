#include "game/floors/hydroponics/hydroponics.h"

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

inline constexpr std::uint32_t kHpMaxLights = 264u;
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

struct HpLightBudget {
    std::uint32_t used = 0u;
};

Entity hp_place_light(const FloorPlaceCtx& ctx, HpLightBudget& budget, int cx,
                      int cy, int cz, std::uint8_t face, PropId prop,
                      LightId lid, float dropM) {
    if (budget.used >= kHpMaxLights || lid == kNoLight) return entt::null;
    const Entity e = place_prop_hanging(ctx.reg, ctx.world, ctx.layer, cx, cy,
                                        cz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ++budget.used;
    return e;
}

Entity hp_place_stand(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                      std::uint8_t backFace, PropId id) {
    return place_prop_standing(ctx.reg, ctx.world, ctx.layer, cx, cy, floorZ,
                               kFacePosZ, backFace, id);
}

template <typename K>
Entity hp_place_crate(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                      std::uint8_t backFace, PropId id, K ckind,
                      std::uint32_t salt) {
    const Entity e = hp_place_stand(ctx, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(
        ctx.reg, e, ckind, ctx.number,
        hash3(ctx.seed, salt, static_cast<std::uint32_t>(cx * 131 + cy)));
    return e;
}

Entity hp_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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

void hp_place_hubs_and_galleries(const FloorPlaceCtx& ctx,
                                 HpLightBudget& budget,
                                 std::uint32_t& placed) {
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (hp_place_light(ctx, budget, hx + 4, hy, 10, kFaceNegZ,
                           PropId::BareBulb, lCyan, 0.35f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, hx - 4, hy + 4, 10, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.40f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, hx + 4, hy - 4, 10, kFaceNegZ,
                           PropId::BareBulb, lDrl, 0.35f) != entt::null)
            ++placed;

        const Entity term =
            hp_place_stand(ctx, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (budget.used < kHpMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++budget.used;
            }
            ++placed;
        }

        const Entity fnt = hp_place_stand(ctx, hx - 4, hy - 4, 2, 1u,
                                          PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }
        const Entity bn =
            hp_place_stand(ctx, hx + 5, hy + 4, 2, 0u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }

        if (hp_place_wall_prop(ctx, hx, hy - 1, 4, 2u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;

        const int shX = hx - 9;
        const int shY = hy;
        if (hp_place_crate(ctx, shX, shY, 2, 0u, PropId::SupplyCrate,
                           container_row("shelter_reserve"),
                           100u + static_cast<std::uint32_t>(hub)) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, shX + 1, shY, 2, 0u, PropId::MedicineCabinet,
                           container_row("hydro_sanitary_lock"),
                           110u + static_cast<std::uint32_t>(hub)) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, shX, shY, 7, kFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;
    }
}

void hp_place_domes(const FloorPlaceCtx& ctx, HpLightBudget& budget,
                    std::uint32_t& placed) {
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lDuty = light_row("duty_lantern");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iWb = interact_row("workbench");

    struct DomeDef {
        int x0, y0, x1, y1, midX, midY, sumpX, sumpY;
    };
    static constexpr DomeDef kDomes[3] = {
        {22, 22, 64, 64, 43, 43, 44, 28},
        {86, 4, 124, 42, 105, 23, 106, 12},
        {86, 86, 124, 124, 105, 105, 106, 94},
    };

    for (int i = 0; i < 3; ++i) {
        const DomeDef& d = kDomes[i];

        for (int gy = -1; gy <= 1; ++gy) {
            for (int gx = -1; gx <= 1; ++gx) {
                const int lx = d.midX + gx * 10;
                const int ly = d.midY + gy * 10;
                const bool center = (gx == 0 && gy == 0);
                if (hp_place_light(ctx, budget, lx, ly, 20, kFaceNegZ,
                                   PropId::FloodLamp, center ? lDrl : lUv,
                                   0.9f) != entt::null)
                    ++placed;
            }
        }

        const int catX[3] = {d.midX - 12, d.midX, d.midX + 12};
        const int catY[3] = {d.midY - 12, d.midY, d.midY + 12};
        for (int cx : catX) {
            if (hp_place_light(ctx, budget, cx, d.midY, 10, kFaceNegZ,
                               PropId::BareBulb, lUv, 0.30f) != entt::null)
                ++placed;
        }
        for (int cy : catY) {
            if (cy == d.midY) continue;
            if (hp_place_light(ctx, budget, d.midX, cy, 10, kFaceNegZ,
                               PropId::BareBulb, lUv, 0.30f) != entt::null)
                ++placed;
        }

        if (hp_place_light(ctx, budget, d.x0 + 3, d.midY, 15, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.8f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, d.x1 - 3, d.midY, 15, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.8f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, d.midX, d.y0 + 3, 15, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.8f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, d.midX, d.y1 - 3, 15, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.8f) != entt::null)
            ++placed;

        if (hp_place_light(ctx, budget, d.midX + 2, d.midY + 2, 20, kFaceNegZ,
                           PropId::BareBulb, lDuty, 1.5f) != entt::null)
            ++placed;

        const Entity lb =
            hp_place_stand(ctx, d.midX - 1, d.midY - 1, 2, 3u, PropId::LabBench);
        if (lb != entt::null) {
            attach_prop_interact(ctx.reg, lb, iLab);
            ++placed;
        }
        const Entity wb =
            hp_place_stand(ctx, d.midX + 1, d.midY - 1, 2, 3u, PropId::Workbench);
        if (wb != entt::null) {
            attach_prop_interact(ctx.reg, wb, iWb);
            ++placed;
        }
        if (hp_place_stand(ctx, d.midX - 1, d.midY + 1, 2, 2u,
                           PropId::Autoclave) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, d.midX + 1, d.midY + 1, 2, 2u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;

        if (hp_place_crate(ctx, d.midX - 8, d.midY, 2, 1u, PropId::SupplyCrate,
                           container_row("hydro_seed_vault"),
                           300u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, d.midX + 8, d.midY, 2, 0u, PropId::WoodBox,
                           container_row("hydro_nii_bench"),
                           310u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, d.midX, d.midY + 8, 10, 0u, PropId::SupplyCrate,
                           container_row("hydro_seed_vault"),
                           320u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;

        if (hp_place_crate(ctx, d.sumpX, d.sumpY, 0, 0u, PropId::SupplyCrate,
                           container_row("hydro_nii_bench"),
                           330u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
    }
}

void hp_place_service_and_secret_s1(const FloorPlaceCtx& ctx,
                                    HpLightBudget& budget,
                                    std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iTable = interact_row("kitchen_table");

    for (int i = 16; i < kMacroDim; i += 24) {
        if (hp_place_light(ctx, budget, 16, i, 10, kFaceNegZ, PropId::BareBulb,
                           lDrl, 0.35f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, 80, i, 10, kFaceNegZ, PropId::BareBulb,
                           lDrl, 0.35f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, i, 80, 10, kFaceNegZ, PropId::BareBulb,
                           lSodium, 0.35f) != entt::null)
            ++placed;
    }

    const Entity tp = hp_place_stand(ctx, 30, 78, 2, 2u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = hp_place_stand(ctx, 32, 78, 2, 2u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    const Entity tbl = hp_place_stand(ctx, 50, 78, 2, 2u, PropId::KitchenTable);
    if (tbl != entt::null) {
        attach_prop_interact(ctx.reg, tbl, iTable);
        ++placed;
    }
    if (hp_place_crate(ctx, 94, 60, 2, 0u, PropId::MedicineCabinet,
                       container_row("hydro_sanitary_lock"), 401u) != entt::null)
        ++placed;

    if (hp_place_stand(ctx, 21, 43, 2, 0u, PropId::WaterBarrel) != entt::null)
        ++placed;
    if (hp_place_stand(ctx, 21, 44, 2, 0u, PropId::AcidBarrel) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, 21, 42, 2, 0u, PropId::MedicineCabinet,
                       container_row("hydro_sanitary_lock"), 402u) != entt::null)
        ++placed;
    static constexpr int kS1Origins[3][2] = {
        {54, 96}, {6, 54}, {96, 56},
    };
    const std::uint32_t s1Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0x9951u) % 3u;
    const int sx = kS1Origins[s1Ix][0];
    const int sy = kS1Origins[s1Ix][1];

    if (hp_place_stand(ctx, sx - 1, sy + 3, 2, 0u, PropId::ReagentSack) !=
        entt::null)
        ++placed;
    if (hp_place_crate(ctx, sx - 1, sy + 4, 2, 0u, PropId::WoodBox,
                       container_row("hydro_seed_vault"), 9400u) != entt::null)
        ++placed;

    if (hp_place_crate(ctx, sx + 4, sy + 4, 2, 0u, PropId::SupplyCrate,
                       container_row("safe"), 9401u) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, sx + 5, sy + 4, 2, 0u, PropId::WoodBox,
                       container_row("hydro_seed_vault"), 9402u) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, sx + 4, sy + 5, 2, 0u, PropId::SupplyCrate,
                       container_row("hydro_nii_bench"), 9403u) != entt::null)
        ++placed;
    if (hp_place_light(ctx, budget, sx + 2, sy + 4, 7, kFaceNegZ,
                       PropId::BareBulb, lUv, 0.30f) != entt::null)
        ++placed;
}

}

std::uint32_t hydroponics_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    HpLightBudget budget;
    std::uint32_t placed = 0u;
    hp_place_hubs_and_galleries(ctx, budget, placed);
    hp_place_domes(ctx, budget, placed);
    hp_place_service_and_secret_s1(ctx, budget, placed);
    return placed;
}

}
