#include "game/floors/substation/substation.h"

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

inline constexpr std::uint32_t kSubMaxLights = 256u;
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

struct SubLightState {
    std::uint32_t used = 0u;
};

Entity sub_place_light(const FloorPlaceCtx& ctx, SubLightState& st, int cx,
                       int cy, int cz, std::uint8_t face, PropId prop,
                       LightId lid, float dropM, std::uint8_t) {
    if (st.used >= kSubMaxLights || lid == kNoLight) return entt::null;
    const Entity e = place_prop_hanging(ctx.reg, ctx.world, ctx.layer, cx, cy,
                                        cz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ++st.used;
    return e;
}

Entity sub_place_stand(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                       std::uint8_t backFace, PropId id) {
    return place_prop_standing(ctx.reg, ctx.world, ctx.layer, cx, cy, floorZ,
                               kFacePosZ, backFace, id);
}

template <typename K>
Entity sub_place_crate(const FloorPlaceCtx& ctx, int cx, int cy, int floorZ,
                       std::uint8_t backFace, PropId id, K ckind,
                       std::uint32_t salt) {
    const Entity e = sub_place_stand(ctx, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(
        ctx.reg, e, ckind, ctx.number,
        hash3(ctx.seed, salt, static_cast<std::uint32_t>(cx * 131 + cy)));
    return e;
}

Entity sub_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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

void sub_place_hubs_and_shelters(const FloorPlaceCtx& ctx, SubLightState& st,
                                 std::uint32_t& placed) {
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lSodium = light_row("sodium_depot_lamp");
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

        if (sub_place_light(ctx, st, hx + 4, hy, 26, kFaceNegZ,
                            PropId::FloodLamp, (hub & 1) == 0 ? lRed : lCyan,
                            1.2f, static_cast<std::uint8_t>(hub & 3)) !=
            entt::null)
            ++placed;

        if (sub_place_light(ctx, st, hx - 4, hy + 4, 26, kFaceNegZ,
                            PropId::FloodLamp, lSodium, 1.4f,
                            static_cast<std::uint8_t>((hub + 1) & 3)) !=
            entt::null)
            ++placed;

        const Entity term =
            sub_place_stand(ctx, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (st.used < kSubMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
                ++st.used;
            }
            ++placed;
        }

        if (sub_place_stand(ctx, hx - 4, hy - 4, 2, 1u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;

        const Entity fnt = sub_place_stand(ctx, hx + 5, hy + 4, 2, 0u,
                                           PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }

        const Entity bn =
            sub_place_stand(ctx, hx - 5, hy + 4, 2, 1u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }

        if (sub_place_wall_prop(ctx, hx, hy - 1, 4, 2u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;

        const int shX = (hub == 0 || hub == 2) ? (hx - 9) : (hx + 9);
        const int shY = hy;
        if (sub_place_crate(ctx, shX, shY, 2, 0u, PropId::SupplyCrate,
                            container_row("shelter_reserve"),
                            110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (sub_place_crate(ctx, shX + 1, shY, 2, 0u, PropId::WoodBox,
                            container_row("substation_relay_rack"),
                            120u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, shX, shY, 7, kFaceNegZ, PropId::BareBulb,
                            lEmerg, 0.25f, static_cast<std::uint8_t>(hub & 3)) !=
            entt::null)
            ++placed;
    }
}

void sub_place_cathedral_machinery(const FloorPlaceCtx& ctx, SubLightState& st,
                                   std::uint32_t& placed) {
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lWeld = light_row("welding_floodlight");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lDuty = light_row("duty_lantern");

    static constexpr int kBankCoords[8][2] = {
        {12, 38}, {44, 38}, {76, 38}, {108, 38},
        {12, 58}, {44, 58}, {76, 58}, {108, 58},
    };
    for (int i = 0; i < 8; ++i) {
        const int bx = kBankCoords[i][0];
        const int by = kBankCoords[i][1];
        const std::uint8_t ph = static_cast<std::uint8_t>(i & 3);

        if (sub_place_stand(ctx, bx + 6, by, 2, 0u, PropId::PowerTransformer) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, bx - 6, by + 1, 2, 1u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, bx - 6, by - 2, 2, 1u, PropId::FuelBarrel) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, bx + 6, by + 2, 2, 0u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;

        if (sub_place_wall_prop(ctx, bx + 2, by, 5, 1u,
                                (i & 1) == 0 ? PropId::SignDanger6000v
                                             : PropId::SignHighVoltage) !=
            entt::null)
            ++placed;

        if (sub_place_light(ctx, st, bx, by, 44, kFaceNegZ, PropId::FloodLamp,
                            (i & 1) == 0 ? lSodium : lWeld, 1.8f, ph) !=
            entt::null)
            ++placed;

        if (sub_place_light(ctx, st, bx, 48, 14, kFaceNegZ, PropId::BareBulb,
                            (i & 1) == 0 ? lDuty : lUv, 0.35f, ph) != entt::null)
            ++placed;

        if (sub_place_crate(ctx, bx + 7, by - 2, 2, 0u, PropId::SupplyCrate,
                            (i & 1) == 0 ? container_row("substation_hv_locker")
                                         : container_row("substation_cable_drum"),
                            300u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
    }

    for (int x = 8; x < kMacroDim; x += 16) {
        const std::uint8_t ph = static_cast<std::uint8_t>((x >> 4) & 3);
        if (sub_place_light(ctx, st, x, 30, 26, kFaceNegZ, PropId::BareBulb,
                            lSodium, 0.6f, ph) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, x, 66, 26, kFaceNegZ, PropId::BareBulb,
                            lSodium, 0.6f, ph) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, x, 48, 44, kFaceNegZ, PropId::FloodLamp,
                            lWeld, 1.5f, ph) != entt::null)
            ++placed;
    }
    for (int y = 8; y < kMacroDim; y += 20) {
        if (y >= 28 && y <= 68) continue;
        const std::uint8_t ph = static_cast<std::uint8_t>((y / 20) & 3);
        if (sub_place_light(ctx, st, 48, y, 44, kFaceNegZ, PropId::FloodLamp,
                            lSodium, 1.4f, ph) != entt::null)
            ++placed;
    }
}

void sub_place_relay_wings_and_secrets(const FloorPlaceCtx& ctx,
                                       SubLightState& st,
                                       std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lRed = light_row("emergency_red_plafon");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iFountain = interact_row("drinking_fountain");

    const Entity lathe = sub_place_stand(ctx, 102, 14, 2, 3u, PropId::Lathe);
    if (lathe != entt::null) {
        attach_prop_interact(ctx.reg, lathe, iLathe);
        ++placed;
    }
    const Entity wb = sub_place_stand(ctx, 106, 14, 2, 3u, PropId::Workbench);
    if (wb != entt::null) {
        attach_prop_interact(ctx.reg, wb, iWb);
        ++placed;
    }
    if (sub_place_crate(ctx, 110, 14, 2, 3u, PropId::SupplyCrate,
                        container_row("workshop_cabinet"), 401u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 106, 15, 9, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f, 0u) != entt::null)
        ++placed;

    const Entity tp = sub_place_stand(ctx, 10, 104, 2, 1u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = sub_place_stand(ctx, 12, 104, 2, 1u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    const Entity df =
        sub_place_stand(ctx, 14, 104, 2, 1u, PropId::DrinkingFountain);
    if (df != entt::null) {
        attach_prop_interact(ctx.reg, df, iFountain);
        ++placed;
    }
    if (sub_place_crate(ctx, 14, 110, 2, 0u, PropId::WoodBox,
                        container_row("substation_relay_rack"), 402u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 13, 107, 9, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f, 1u) != entt::null)
        ++placed;

    if (sub_place_stand(ctx, 82, 106, 2, 0u, PropId::PowerTransformer) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 84, 112, 2, 0u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 403u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 82, 107, 9, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f, 2u) != entt::null)
        ++placed;

    if (sub_place_crate(ctx, 61, 48, 0, 0u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 9101u) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, 61, 49, 0, 0u, PropId::WoodBox,
                        container_row("safe"), 9102u) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 60, 48, 2, kFaceNegZ, PropId::BareBulb, lRed,
                        0.15f, 3u) != entt::null)
        ++placed;

    static constexpr int kS2Origins[3][2] = {
        {96, 96}, {96, 108}, {34, 104},
    };
    const std::uint32_t s2Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0x5B52u) % 3u;
    const int sx = kS2Origins[s2Ix][0];
    const int sy = kS2Origins[s2Ix][1];

    if (sub_place_stand(ctx, sx - 2, sy + 5, 2, 0u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, sx - 2, sy + 6, 2, 0u, PropId::AcidCanister) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, 22, 20, 2, 0u, PropId::CableDrum) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 21, 20, 2, 0u, PropId::FuelBarrel) != entt::null)
        ++placed;

    if (sub_place_crate(ctx, sx + 5, sy + 5, 2, 0u, PropId::SupplyCrate,
                        container_row("substation_relay_rack"), 9201u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, sx + 6, sy + 5, 2, 0u, PropId::WoodBox,
                        container_row("substation_cable_drum"), 9202u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, sx + 7, sy + 5, 2, 0u, PropId::SupplyCrate,
                        container_row("safe"), 9203u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, sx + 5, sy + 6, 8, kFaceNegZ, PropId::BareBulb,
                        lUv, 0.30f, 2u) != entt::null)
        ++placed;
}

}

std::uint32_t substation_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    SubLightState st;
    std::uint32_t placed = 0u;
    sub_place_hubs_and_shelters(ctx, st, placed);
    sub_place_cathedral_machinery(ctx, st, placed);
    sub_place_relay_wings_and_secrets(ctx, st, placed);
    return placed;
}

}
