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

inline constexpr std::uint32_t kCnMaxLights = 248u;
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
    }
}

void cn_place_labyrinth_and_secret_s2(const FloorPlaceCtx& ctx,
                                      CnLightBudget& budget,
                                      std::uint32_t& placed) {
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iBench = interact_row("bench");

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

    const Entity lathe = cn_place_stand(ctx, 30, 40, 2, 0u, PropId::Lathe);
    if (lathe != entt::null) {
        attach_prop_interact(ctx.reg, lathe, iLathe);
        ++placed;
    }
    const Entity wb = cn_place_stand(ctx, 32, 40, 2, 0u, PropId::Workbench);
    if (wb != entt::null) {
        attach_prop_interact(ctx.reg, wb, iWb);
        ++placed;
    }
    const Entity tp = cn_place_stand(ctx, 94, 102, 2, 0u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = cn_place_stand(ctx, 96, 102, 2, 0u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    const Entity bn = cn_place_stand(ctx, 98, 102, 2, 0u, PropId::Bench);
    if (bn != entt::null) {
        attach_prop_interact(ctx.reg, bn, iBench);
        ++placed;
    }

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

}

std::uint32_t conduit_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    CnLightBudget budget;
    std::uint32_t placed = 0u;
    cn_place_hubs_and_aquariums(ctx, budget, placed);
    cn_place_labyrinth_and_secret_s2(ctx, budget, placed);
    return placed;
}

}
