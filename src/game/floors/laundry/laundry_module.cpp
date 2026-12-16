#include "game/floors/laundry/laundry.h"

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

inline constexpr std::uint32_t kLdMaxLights = 280u;
inline constexpr std::uint8_t kLdFacePosZ = 4u;
inline constexpr std::uint8_t kLdFaceNegZ = 5u;
inline constexpr int kLdDeckSlabZ = 12;
inline constexpr int kLdLoftSlabZ = 20;

struct LdLightBudget {
    std::uint32_t used = 0u;
};

Entity ld_place_light(const FloorPlaceCtx& ctx, LdLightBudget& budget, int cx,
                      int cy, int cz, std::uint8_t face, PropId prop,
                      LightId lid, float dropM) {
    if (budget.used >= kLdMaxLights || lid == kNoLight) return entt::null;
    const Entity e = place_prop_hanging(ctx.reg, ctx.world, ctx.layer, cx, cy,
                                        cz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ++budget.used;
    return e;
}

Entity ld_place_stand(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                      std::uint8_t backFace, PropId id) {
    return place_prop_standing(ctx.reg, ctx.world, ctx.layer, cx, cy, floorZ,
                               kLdFacePosZ, backFace, id);
}

template <typename K>
Entity ld_place_crate(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                      std::uint8_t backFace, PropId id, K ckind,
                      std::uint32_t salt) {
    const Entity e = ld_place_stand(ctx, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(
        ctx.reg, e, ckind, ctx.number,
        hash3(ctx.seed, salt, static_cast<std::uint32_t>(cx * 131 + cy)));
    return e;
}

Entity ld_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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
    if (axis == 0)
        pos.x += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    else if (axis == 1)
        pos.y += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    else pos.z += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    const float yaw = (axis == 0) ? 1.5707963f : 0.0f;
    return spawn_prop_from_id(ctx.reg, ctx.world, pos, anc, id, ctx.layer, yaw,
                              0u, true);
}

template <typename K>
Entity ld_place_wall_crate(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                           int wallCz, std::uint8_t face, PropId id, K ckind,
                           std::uint32_t salt) {
    const Entity e = ld_place_wall_prop(ctx, wallCx, wallCy, wallCz, face, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind, ctx.number,
                 hash3(ctx.seed, salt,
                       static_cast<std::uint32_t>(wallCx * 131 + wallCy)));
    return e;
}

struct LdRectM {
    int x0, y0, x1, y1;
};

inline constexpr LdRectM kLdHallsM[4] = {
    {24, 24, 39, 39},
    {88, 24, 103, 39},
    {24, 88, 39, 103},
    {88, 88, 103, 103},
};

inline constexpr LdRectM kLdS1CandsM[3] = {
    {54, 20, 59, 27},
    {54, 96, 59, 103},
    {108, 44, 113, 51},
};

LdRectM ld_pick_s1_m(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x1A51u) % 3u;
    return kLdS1CandsM[ix];
}

int ld_pick_collapsed_m(int number, std::uint32_t seed) {
    return static_cast<int>(
        hash3(static_cast<std::uint32_t>(number), seed, 0x1A11u) % 4u);
}

void ld_place_hubs(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                   std::uint32_t& placed) {
    const LightId lBeacons[kFastHubsPerFloor] = {
        light_row("lift_beacon_red"), light_row("lift_beacon_cyan"),
        light_row("sodium_depot_lamp"), light_row("drl_fluorescent"),
    };
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (ld_place_light(ctx, budget, hx + 3, hy - 4, 6, kLdFaceNegZ,
                           PropId::FloodLamp, lBeacons[hub], 0.4f) !=
            entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, hx - 1, hy - 4, 6, kLdFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.3f) != entt::null)
            ++placed;

        const Entity term = ld_place_stand(ctx, hx - 3, hy - 4, 2, 2u,
                                           PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (budget.used < kLdMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++budget.used;
            }
            ++placed;
        }

        const Entity fnt = ld_place_stand(ctx, hx - 1, hy - 4, 2, 2u,
                                          PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }

        if (ld_place_stand(ctx, hx, hy - 4, 2, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, hx + 1, hy - 4, 2, 2u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, hx + 2, hy - 4, 2, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, hx + 3, hy - 4, 2, 2u, PropId::SupplyCrate,
                           container_row("room_stash"),
                           100u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, hx + 4, hy - 4, 2, 2u, PropId::WoodBox,
                           container_row("shelter_reserve"),
                           110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;

        if (ld_place_wall_prop(ctx, hx - 2, hy - 5, 4, 2u,
                               PropId::SignLiftShaft) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, hx, hy - 5, 4, 2u,
                               PropId::NoticeBoard) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, hx + 2, hy - 5, 4, 2u,
                               PropId::ElectricalShield) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, hx + 4, hy - 5, 4, 2u,
                               PropId::SignDanger6000v) != entt::null)
            ++placed;
    }
}

void ld_place_halls(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                    std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");

    const int collapsed = ld_pick_collapsed_m(ctx.number, ctx.seed);

    for (int hi = 0; hi < 4; ++hi) {
        if (hi == collapsed) continue;
        const LdRectM& r = kLdHallsM[hi];
        const bool westSide = (hi == 0 || hi == 2);
        const int wx = westSide ? r.x0 : r.x1;
        const std::uint8_t wb = westSide ? 0u : 1u;

        if (ld_place_stand(ctx, wx, r.y0 + 4, 2, wb, PropId::BoilerUnit) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, wx, r.y0 + 6, 2, wb, PropId::Autoclave) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, wx, r.y0 + 8, 2, wb, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, wx, r.y0 + 10, 2, wb, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, wx, r.y0 + 12, 2, wb, PropId::Bucket) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, wx, r.y0 + 13, 2, wb, PropId::ReagentSack) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, wx, r.y1 - 2, 2, wb,
                           PropId::VacuumCleaner) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, wx + (westSide ? 2 : -2), r.y0, 2, 2u,
                           PropId::WetRag) != entt::null)
            ++placed;

        const Entity tbl =
            ld_place_stand(ctx, westSide ? r.x1 : r.x0, r.y0 + 6,
                           2, westSide ? 1u : 0u, PropId::KitchenTable);
        if (tbl != entt::null) {
            attach_prop_interact(ctx.reg, tbl, iTable);
            ++placed;
        }
        if (ld_place_stand(ctx, westSide ? r.x1 : r.x0, r.y0 + 8,
                           2, westSide ? 1u : 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;

        const Entity bench =
            ld_place_stand(ctx, westSide ? r.x1 : r.x0, r.y1 - 4,
                           2, westSide ? 1u : 0u, PropId::Bench);
        if (bench != entt::null) {
            attach_prop_interact(ctx.reg, bench, iBench);
            ++placed;
        }

        if (ld_place_crate(ctx, westSide ? r.x1 : r.x0, r.y0 + 10,
                           2, westSide ? 1u : 0u, PropId::WoodBox,
                           (hi == 2) ? container_row("public_box")
                                     : container_row("kitchen_cupboard"),
                           200u + static_cast<std::uint32_t>(hi)) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, westSide ? (r.x0 + 2) : (r.x1 - 2), r.y1,
                           2, 3u, PropId::SupplyCrate,
                           container_row("tenant_pantry"),
                           210u + static_cast<std::uint32_t>(hi)) !=
            entt::null)
            ++placed;

        if (ld_place_light(ctx, budget, r.x0 + 7, r.y0 + 7, 8, kLdFaceNegZ,
                           PropId::FloodLamp, lDrl, 0.35f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, r.x1 - 7, r.y1 - 7, 8, kLdFaceNegZ,
                           PropId::FloodLamp, lDrl, 0.35f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, r.x0 + 7, r.y1 - 7, 8, kLdFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.3f) != entt::null)
            ++placed;
    }

    if (ld_place_light(ctx, budget, 64, 64, kLdDeckSlabZ, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 62, 20, kLdDeckSlabZ, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 62, 108, kLdDeckSlabZ, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
}

void ld_place_showers(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                      std::uint32_t& placed) {
    const LightId lUv = light_row("quartz_uv_lamp");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iBench = interact_row("bench");

    for (int wi = 0; wi < 2; ++wi) {
        const int propY = (wi == 0) ? 10 : 117;
        const int wallY = (wi == 0) ? 9 : 118;
        const int lightY = (wi == 0) ? 13 : 114;
        const std::uint8_t backFace = (wi == 0) ? 2u : 3u;

        const Entity tp =
            ld_place_stand(ctx, 53, propY, 2, backFace, PropId::ToiletPan);
        if (tp != entt::null) {
            attach_prop_interact(ctx.reg, tp, iToilet);
            ++placed;
        }
        const Entity sk = ld_place_stand(ctx, 56, propY, 2, backFace,
                                         PropId::Sink);
        if (sk != entt::null) {
            attach_prop_interact(ctx.reg, sk, iSink);
            ++placed;
        }
        const Entity bn =
            ld_place_stand(ctx, 59, propY, 2, backFace, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        if (ld_place_stand(ctx, 66, propY, 2, backFace, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, 71, propY, 2, backFace, PropId::WaterBarrel) !=
            entt::null)
            ++placed;

        if (ld_place_wall_crate(ctx, 63, wallY, 4, backFace,
                                PropId::MedicineCabinet,
                                container_row("med_cabinet"),
                                300u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, 68, wallY, 4, backFace,
                               PropId::NoticeBoard) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, 74, wallY, 4, backFace,
                               PropId::SignQuarantine) != entt::null)
            ++placed;

        if (ld_place_light(ctx, budget, 55, lightY, 8,
                           kLdFaceNegZ, PropId::BareBulb, lUv, 0.3f) !=
            entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, 70, lightY, 8,
                           kLdFaceNegZ, PropId::BareBulb, lUv, 0.3f) !=
            entt::null)
            ++placed;
    }
}

void ld_place_service(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                      std::uint32_t& placed) {
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lDuty = light_row("duty_lantern");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");

    const Entity tp = ld_place_stand(ctx, 13, 26, 2, 0u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = ld_place_stand(ctx, 13, 28, 2, 0u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    if (ld_place_stand(ctx, 17, 30, 2, 3u, PropId::Radiator) != entt::null)
        ++placed;
    if (ld_place_wall_crate(ctx, 15, 24, 4, 2u, PropId::MedicineCabinet,
                            container_row("med_cabinet"), 320u) != entt::null)
        ++placed;
    if (ld_place_crate(ctx, 17, 25, 2, 2u, PropId::SupplyCrate,
                       container_row("hydro_sanitary_lock"), 321u) !=
        entt::null)
        ++placed;
    if (ld_place_wall_prop(ctx, 13, 24, 4, 2u, PropId::SignQuarantine) !=
        entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 16, 28, 8, kLdFaceNegZ, PropId::BareBulb,
                       lEmerg, 0.3f) != entt::null)
        ++placed;

    const InteractId iTable = interact_row("kitchen_table");
    const Entity tbl = ld_place_stand(ctx, 76, 74, 2, 1u, PropId::KitchenTable);
    if (tbl != entt::null) {
        attach_prop_interact(ctx.reg, tbl, iTable);
        ++placed;
    }
    if (ld_place_stand(ctx, 76, 72, 2, 1u, PropId::MetalChair) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, 76, 73, 2, 1u, PropId::MetalChair) != entt::null)
        ++placed;
    const Entity term = ld_place_stand(ctx, 70, 72, 2, 0u, PropId::Terminal);
    if (term != entt::null) {
        attach_prop_interact(ctx.reg, term, interact_row("terminal"));
        ++placed;
    }
    if (ld_place_stand(ctx, 75, 76, 2, 3u, PropId::Radiator) != entt::null)
        ++placed;
    if (ld_place_wall_prop(ctx, 73, 69, 4, 2u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, 72, 76, 2, 3u, PropId::SupplyCrate,
                       container_row("guard_locker"), 330u) != entt::null)
        ++placed;
    if (ld_place_crate(ctx, 71, 70, 2, 2u, PropId::WoodBox,
                       container_row("technical_closet"), 331u) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 74, 74, 8, kLdFaceNegZ, PropId::BareBulb,
                       lDuty, 0.3f) != entt::null)
        ++placed;
}

void ld_place_deck(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                   std::uint32_t& placed) {
    const LightId lCage = light_row("bunker_cage_lamp");
    const InteractId iBench = interact_row("bench");

    const int collapsed = ld_pick_collapsed_m(ctx.number, ctx.seed);
    for (int hi = 0; hi < 4; ++hi) {
        if (hi == collapsed) continue;
        const LdRectM& r = kLdHallsM[hi];
        const Entity bn =
            ld_place_stand(ctx, r.x0 + 6, r.y0 + 3, kLdDeckSlabZ, 2u,
                           PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        if (ld_place_crate(ctx, r.x0 + 4, r.y0 + 3, kLdDeckSlabZ, 2u,
                           PropId::WoodBox, container_row("public_box"),
                           400u + static_cast<std::uint32_t>(hi)) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, r.x0 + 3, r.y0 + 3, kLdDeckSlabZ, 0u,
                           PropId::Bucket) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, r.x0 + 8, r.y1 - 3, 16, kLdFaceNegZ,
                           PropId::BareBulb, lCage, 0.3f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, r.x0 + 8, r.y0 + 3, 16, kLdFaceNegZ,
                           PropId::BareBulb, lCage, 0.3f) != entt::null)
            ++placed;
    }

    if (ld_place_crate(ctx, 62, 61, kLdDeckSlabZ, 2u, PropId::WoodBox,
                       container_row("boiler_box"), 410u) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, 65, 66, kLdDeckSlabZ, 3u, PropId::CableDrum) !=
        entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 40, 16, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 90, 16, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
}

void ld_place_loft(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                   std::uint32_t& placed) {
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lSodium = light_row("sodium_depot_lamp");

    for (int si = 0; si < 2; ++si) {
        const int bx = (si == 0) ? 44 : 83;
        const std::uint8_t wb = (si == 0) ? 0u : 1u;
        if (ld_place_stand(ctx, bx, 62, kLdLoftSlabZ, wb, PropId::BoilerUnit) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, bx, 65, kLdLoftSlabZ, wb,
                           PropId::GasCylinder) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, (si == 0) ? 48 : 76, 57, 23, 2u,
                               PropId::SignBoilerSteam) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, (si == 0) ? 50 : 78, 64, 25,
                           kLdFaceNegZ, PropId::BareBulb, lCage, 0.3f) !=
            entt::null)
            ++placed;
    }

    if (ld_place_stand(ctx, 61, 64, kLdLoftSlabZ, 0u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (ld_place_stand(ctx, 61, 61, kLdLoftSlabZ, 0u, PropId::AcidCanister) !=
        entt::null)
        ++placed;
    if (ld_place_stand(ctx, 66, 66, kLdLoftSlabZ, 1u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (ld_place_stand(ctx, 54, 58, kLdLoftSlabZ, 2u, PropId::CableDrum) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, 55, 58, kLdLoftSlabZ, 2u, PropId::WoodBox,
                       container_row("switchboard_box"), 420u) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 58, 27, kLdFaceNegZ, PropId::FloodLamp,
                       lSodium, 1.2f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 70, 27, kLdFaceNegZ, PropId::FloodLamp,
                       lSodium, 1.2f) != entt::null)
        ++placed;
}

void ld_place_crawl_and_s1(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                           std::uint32_t& placed) {
    const LightId lDuty = light_row("duty_lantern");
    const LightId lEmerg = light_row("emergency_red_plafon");

    if (ld_place_stand(ctx, 38, 48, 2, 2u, PropId::CableDrum) != entt::null)
        ++placed;
    if (ld_place_crate(ctx, 39, 49, 2, 3u, PropId::WoodBox,
                       container_row("switchboard_box"), 430u) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, 40, 48, 2, 2u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 40, 48, 4, kLdFaceNegZ, PropId::BareBulb,
                       lDuty, 0.2f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 88, 48, 4, kLdFaceNegZ, PropId::BareBulb,
                       lDuty, 0.2f) != entt::null)
        ++placed;

    const LdRectM s1 = ld_pick_s1_m(ctx.number, ctx.seed);
    if (ld_place_stand(ctx, s1.x0 - 2, s1.y0 + 3, 2, 1u, PropId::Crowbar) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, s1.x0, s1.y0 + 3, 2, 0u, PropId::SupplyCrate,
                       container_row("room_stash"), 440u) != entt::null)
        ++placed;
    if (ld_place_crate(ctx, s1.x1, s1.y1 - 1, 2, 3u, PropId::WoodBox,
                       container_row("room_stash"), 441u) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, s1.x0 + 3, s1.y0 + 3, 8, kLdFaceNegZ,
                       PropId::BareBulb, lEmerg, 0.25f) != entt::null)
        ++placed;
}

}

std::uint32_t laundry_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    LdLightBudget budget;
    std::uint32_t placed = 0u;
    ld_place_hubs(ctx, budget, placed);
    ld_place_halls(ctx, budget, placed);
    ld_place_showers(ctx, budget, placed);
    ld_place_service(ctx, budget, placed);
    ld_place_deck(ctx, budget, placed);
    ld_place_loft(ctx, budget, placed);
    ld_place_crawl_and_s1(ctx, budget, placed);
    return placed;
}

}
