#include "game/floors/bazaar/bazaar.h"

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

inline constexpr int kBazTierCount = 5;
inline constexpr int kBazTierWalkZ[kBazTierCount] = {3, 8, 13, 18, 23};
inline constexpr std::uint32_t kBazMaxLights = 228u;
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

struct BazLightBudget {
    std::uint32_t used = 0u;
};

Entity baz_place_light(const FloorPlaceCtx& ctx, BazLightBudget& budget, int cx,
                       int cy, int cz, std::uint8_t face, PropId prop,
                       LightId lid, float dropM) {
    if (budget.used >= kBazMaxLights || lid == kNoLight) return entt::null;
    const Entity e = place_prop_hanging(ctx.reg, ctx.world, ctx.layer, cx, cy,
                                        cz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ++budget.used;
    return e;
}

Entity baz_place_stand(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                       std::uint8_t backFace, PropId id) {
    return place_prop_standing(ctx.reg, ctx.world, ctx.layer, cx, cy, floorZ,
                               kFacePosZ, backFace, id);
}

template <typename K>
Entity baz_place_crate(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                       std::uint8_t backFace, PropId id, K ckind,
                       std::uint32_t salt) {
    const Entity e = baz_place_stand(ctx, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(
        ctx.reg, e, ckind, ctx.number,
        hash3(ctx.seed, salt, static_cast<std::uint32_t>(cx * 131 + cy)));
    return e;
}

Entity baz_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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

void baz_place_hub_plazas(const FloorPlaceCtx& ctx, BazLightBudget& budget,
                          std::uint32_t& placed) {
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lBulb = light_row("bare_bulb");
    const LightId lFlat = light_row("flat_bulb");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iCash = interact_row("cash_desk");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");
    const InteractId iTable = interact_row("kitchen_table");

    const LightId quadMain[4] = {lBulb, lDrl, lDuty, lSodium};
    const LightId quadFill[4] = {lDuty, lSodium, lFlat, lBulb};

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (baz_place_light(ctx, budget, hx + 4, hy, 31, kFaceNegZ,
                            PropId::FloodLamp, (hub & 1) == 0 ? lRed : lCyan,
                            1.4f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, hx - 4, hy + 4, 31, kFaceNegZ,
                            PropId::BareBulb, quadMain[hub], 1.8f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, hx + 4, hy - 4, 31, kFaceNegZ,
                            PropId::BareBulb, quadFill[hub], 1.8f) != entt::null)
            ++placed;

        const Entity desk =
            baz_place_stand(ctx, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (desk != entt::null) {
            attach_prop_interact(ctx.reg, desk, iCash);
            if (budget.used < kBazMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, desk, lTerm);
                ++budget.used;
            }
            ++placed;
        }

        const Entity tbl =
            baz_place_stand(ctx, hx - 4, hy - 4, 2, 1u, PropId::KitchenTable);
        if (tbl != entt::null) {
            attach_prop_interact(ctx.reg, tbl, iTable);
            ++placed;
        }
        const Entity bn =
            baz_place_stand(ctx, hx + 5, hy + 4, 2, 0u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        const Entity fnt = baz_place_stand(ctx, hx - 5, hy + 4, 2, 1u,
                                           PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }

        if (baz_place_stand(ctx, hx + 5, hy - 5, 2, 0u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (baz_place_wall_prop(ctx, hx, hy - 1, 4, 2u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;

        const int shX = (hub == 3) ? hx : (hx - 9);
        const int shY = (hub == 3) ? (hy - 9) : hy;
        if (baz_place_crate(ctx, shX, shY, 2, 0u, PropId::SupplyCrate,
                            container_row("shelter_reserve"),
                            100u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (baz_place_crate(ctx, shX + 1, shY, 2, 0u, PropId::WoodBox,
                            container_row("contraband_stash"),
                            110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, shX, shY, 7, kFaceNegZ,
                            PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;
    }
}

void baz_place_shanghai_wells_and_garlands(const FloorPlaceCtx& ctx,
                                           BazLightBudget& budget,
                                           std::uint32_t& placed) {
    const LightId lBulb = light_row("bare_bulb");
    const LightId lFlat = light_row("flat_bulb");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lTerm = light_row("terminal");
    const InteractId iCash = interact_row("cash_desk");
    const InteractId iBench = interact_row("bench");
    const InteractId iTable = interact_row("kitchen_table");

    struct WellDef {
        int ox0, oy0, ox1, oy1, px0, py0, px1, py1;
    };
    static constexpr WellDef kWells[2] = {
        {26, 26, 66, 66, 38, 38, 54, 54},
        {86, 86, 122, 122, 96, 96, 112, 112},
    };

    for (int wi = 0; wi < 2; ++wi) {
        const WellDef& w = kWells[wi];
        const int midX = (w.px0 + w.px1) / 2;
        const int midY = (w.py0 + w.py1) / 2;

        if (baz_place_light(ctx, budget, midX, midY, 31, kFaceNegZ,
                            PropId::FloodLamp, lSodium, 1.2f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, w.px0 + 2, w.py0 + 2, 31, kFaceNegZ,
                            PropId::FloodLamp, lDuty, 1.4f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, w.px1 - 2, w.py1 - 2, 31, kFaceNegZ,
                            PropId::FloodLamp, lDuty, 1.4f) != entt::null)
            ++placed;

        for (int ti = 0; ti < kBazTierCount; ++ti) {
            const int floorZ = kBazTierWalkZ[ti] - 1;
            const int ceilZ =
                (ti + 1 < kBazTierCount) ? (kBazTierWalkZ[ti + 1] - 1) : 31;

            const int bulbXs[3] = {w.ox0 + 6, midX, w.ox1 - 6};
            const int bulbYs[3] = {w.oy0 + 6, midY, w.oy1 - 6};
            for (int bx : bulbXs) {
                if (baz_place_light(ctx, budget, bx, w.oy0 + 5, ceilZ, kFaceNegZ,
                                    PropId::BareBulb,
                                    ((ti & 1) == 0) ? lBulb : lFlat, 0.45f) !=
                    entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, bx, w.oy1 - 5, ceilZ, kFaceNegZ,
                                    PropId::BareBulb,
                                    ((ti & 1) == 0) ? lFlat : lBulb, 0.45f) !=
                    entt::null)
                    ++placed;
            }
            for (int by : bulbYs) {
                if (by == w.oy0 + 6 || by == w.oy1 - 6) continue;
                if (baz_place_light(ctx, budget, w.ox0 + 5, by, ceilZ, kFaceNegZ,
                                    PropId::BareBulb, lBulb, 0.45f) !=
                    entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, w.ox1 - 5, by, ceilZ, kFaceNegZ,
                                    PropId::BareBulb, lBulb, 0.45f) !=
                    entt::null)
                    ++placed;
            }

            if (ti >= 1) {
                const int wireZ = kBazTierWalkZ[ti] + 2;
                if (baz_place_light(ctx, budget, midX - 2, midY, wireZ,
                                    kFaceNegZ, PropId::BareBulb, lBulb,
                                    0.35f) != entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, midX + 2, midY, wireZ,
                                    kFaceNegZ, PropId::BareBulb, lDuty,
                                    0.35f) != entt::null)
                    ++placed;
            }

            if (baz_place_crate(
                    ctx, w.ox0 + 7, w.oy0 + 6, floorZ, 2u, PropId::WoodBox,
                    (ti & 1) == 0 ? container_row("public_box")
                                  : container_row("contraband_stash"),
                    300u + static_cast<std::uint32_t>(wi * 16 + ti)) !=
                entt::null)
                ++placed;
            if (baz_place_crate(
                    ctx, w.ox1 - 7, w.oy1 - 6, floorZ, 3u, PropId::SupplyCrate,
                    (ti & 1) == 0 ? container_row("room_stash")
                                  : container_row("public_box"),
                    350u + static_cast<std::uint32_t>(wi * 16 + ti)) !=
                entt::null)
                ++placed;

            if (ti == 0 || ti == 2) {
                const Entity cd = baz_place_stand(ctx, midX, w.oy0 + 5, floorZ,
                                                  2u, PropId::Terminal);
                if (cd != entt::null) {
                    attach_prop_interact(ctx.reg, cd, iCash);
                    if (budget.used < kBazMaxLights && lTerm != kNoLight) {
                        attach_prop_light(ctx.reg, cd, lTerm);
                        ++budget.used;
                    }
                    ++placed;
                }
                const Entity bn = baz_place_stand(ctx, midX + 3, w.oy0 + 5,
                                                  floorZ, 2u, PropId::Bench);
                if (bn != entt::null) {
                    attach_prop_interact(ctx.reg, bn, iBench);
                    ++placed;
                }
                const Entity tb = baz_place_stand(
                    ctx, midX - 3, w.oy1 - 5, floorZ, 3u, PropId::KitchenTable);
                if (tb != entt::null) {
                    attach_prop_interact(ctx.reg, tb, iTable);
                    ++placed;
                }
            }
        }
    }
}

void baz_place_workshops_service_and_s1(const FloorPlaceCtx& ctx,
                                        BazLightBudget& budget,
                                        std::uint32_t& placed) {
    const LightId lBulb = light_row("bare_bulb");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lDrl = light_row("drl_fluorescent");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iFountain = interact_row("drinking_fountain");

    const Entity latheA = baz_place_stand(ctx, 68, 79, 2, 0u, PropId::Lathe);
    if (latheA != entt::null) {
        attach_prop_interact(ctx.reg, latheA, iLathe);
        ++placed;
    }
    const Entity wbA = baz_place_stand(ctx, 70, 79, 2, 0u, PropId::Workbench);
    if (wbA != entt::null) {
        attach_prop_interact(ctx.reg, wbA, iWb);
        ++placed;
    }
    if (baz_place_crate(ctx, 72, 79, 2, 0u, PropId::SupplyCrate,
                        container_row("workshop_cabinet"), 501u) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, 68, 82, 2, 0u, PropId::CableDrum) != entt::null)
        ++placed;
    if (baz_place_light(ctx, budget, 69, 79, 7, kFaceNegZ, PropId::BareBulb,
                        lDrl, 0.30f) != entt::null)
        ++placed;

    const Entity latheB = baz_place_stand(ctx, 100, 23, 2, 0u, PropId::Lathe);
    if (latheB != entt::null) {
        attach_prop_interact(ctx.reg, latheB, iLathe);
        ++placed;
    }
    const Entity wbB = baz_place_stand(ctx, 103, 23, 2, 0u, PropId::Workbench);
    if (wbB != entt::null) {
        attach_prop_interact(ctx.reg, wbB, iWb);
        ++placed;
    }
    if (baz_place_crate(ctx, 105, 23, 2, 0u, PropId::WoodBox,
                        container_row("workshop_cabinet"), 502u) != entt::null)
        ++placed;
    if (baz_place_light(ctx, budget, 102, 24, 7, kFaceNegZ, PropId::BareBulb,
                        lDrl, 0.30f) != entt::null)
        ++placed;

    const Entity tp = baz_place_stand(ctx, 40, 92, 2, 2u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = baz_place_stand(ctx, 42, 92, 2, 2u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    const Entity df =
        baz_place_stand(ctx, 44, 92, 2, 2u, PropId::DrinkingFountain);
    if (df != entt::null) {
        attach_prop_interact(ctx.reg, df, iFountain);
        ++placed;
    }

    static constexpr int kAlleyLights[8][2] = {
        {16, 36}, {16, 56}, {16, 102}, {80, 36},
        {80, 56}, {46, 16}, {46, 80},  {108, 16},
    };
    for (int i = 0; i < 8; ++i) {
        if (baz_place_light(ctx, budget, kAlleyLights[i][0], kAlleyLights[i][1],
                            6, kFaceNegZ, PropId::BareBulb,
                            (i & 1) == 0 ? lBulb : lDuty, 0.30f) != entt::null)
            ++placed;
    }

    if (baz_place_stand(ctx, 101, 91, 2, 2u, PropId::CableDrum) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, 102, 91, 2, 2u, PropId::FuelBarrel) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, 100, 91, 2, 2u, PropId::WoodBox,
                        container_row("public_box"), 9599u) != entt::null)
        ++placed;
    static constexpr int kS1Origins[3][2] = {
        {28, 56}, {113, 88}, {57, 28},
    };
    const std::uint32_t s1Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0xB451u) % 3u;
    const int sx = kS1Origins[s1Ix][0];
    const int sy = kS1Origins[s1Ix][1];

    if (baz_place_crate(ctx, sx - 1, sy + 2, 2, 0u, PropId::WoodBox,
                        container_row("room_stash"), 9600u) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, sx - 1, sy + 3, 2, 0u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;

    if (baz_place_crate(ctx, sx + 4, sy + 3, 2, 0u, PropId::SupplyCrate,
                        container_row("bazaar_lockbox"), 9601u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, sx + 5, sy + 3, 2, 0u, PropId::WoodBox,
                        container_row("contraband_stash"), 9602u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, sx + 4, sy + 4, 2, 0u, PropId::SupplyCrate,
                        container_row("safe"), 9603u) != entt::null)
        ++placed;
    if (baz_place_light(ctx, budget, sx + 2, sy + 3, 6, kFaceNegZ,
                        PropId::BareBulb, lDuty, 0.25f) != entt::null)
        ++placed;
}

}

std::uint32_t bazaar_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    BazLightBudget budget;
    std::uint32_t placed = 0u;
    baz_place_hub_plazas(ctx, budget, placed);
    baz_place_shanghai_wells_and_garlands(ctx, budget, placed);
    baz_place_workshops_service_and_s1(ctx, budget, placed);
    return placed;
}

}
