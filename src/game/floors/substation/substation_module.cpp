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

inline constexpr std::uint32_t kSubMaxLights = 168u;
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
    const LightId lWeld = light_row("welding_floodlight");
    const LightId lDrl = light_row("drl_fluorescent");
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
                            PropId::FloodLamp,
                            (hub & 1) == 0 ? lRed : lCyan, 1.2f,
                            static_cast<std::uint8_t>(hub & 3)) !=
            entt::null)
            ++placed;

        if (sub_place_light(ctx, st, hx - 4, hy, 26, kFaceNegZ,
                            PropId::FloodLamp,
                            (hub & 1) == 0 ? lWeld : lDrl, 1.2f,
                            static_cast<std::uint8_t>((hub + 2) & 3)) !=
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
        if (sub_place_wall_prop(ctx, hx + 1, hy - 1, 4, 2u,
                                PropId::SignDanger6000v) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, hx + 4, hy - 2, 2, 3u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, hx - 4, hy + 2, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, hx + 5, hy - 4, 2, 0u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, hx - 4, hy - 2, 2, 1u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, hx + 5, hy + 2, 2, 0u,
                            PropId::SignHighVoltage) != entt::null)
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
        if (sub_place_stand(ctx, bx + 6, by - 3, 2, 0u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, bx - 6, by + 3, 2, 1u, PropId::FuelCanister) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, bx + 7, by + 2, 2, 0u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, bx - 7, by - 1, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, bx - 7, by + 2, 2, 1u,
                            (i & 1) == 0 ? PropId::SignHighVoltage
                                         : PropId::SignDanger6000v) !=
            entt::null)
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
        if (sub_place_crate(ctx, bx - 7, by - 3, 2, 1u, PropId::WoodBox,
                            container_row("switchboard_box"),
                            330u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
    }

    const int catFloorZs[2] = {14, 26};
    for (int ci = 0; ci < 2; ++ci) {
        const int fz = catFloorZs[ci];
        for (int x = 12; x < kMacroDim; x += 24) {
            if (sub_place_stand(ctx, x, 48, fz, 2u, PropId::CableDrum) !=
                entt::null)
                ++placed;
            if (sub_place_stand(ctx, x + 2, 48, fz, 2u,
                                (ci == 0) ? PropId::ElectricalShield
                                          : PropId::GasCylinder) != entt::null)
                ++placed;
            if (sub_place_crate(ctx, x + 4, 48, fz, 2u, PropId::WoodBox,
                                (ci == 0) ? container_row("substation_cable_drum")
                                          : container_row("switchboard_box"),
                                360u + static_cast<std::uint32_t>(ci * 16 + x)) !=
                entt::null)
                ++placed;
            if (sub_place_stand(ctx, x + 6, 48, fz, 2u, PropId::MetalChair) !=
                entt::null)
                ++placed;
        }
    }

    for (const SubTransformerBank& b : kSubBanks) {
        const int edgeY = (b.cy == 38) ? 30 : 66;
        if (sub_place_stand(ctx, b.cx - 5, edgeY, 14, 0u,
                            PropId::FuelBarrel) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, b.cx + 5, edgeY, 14, 2u,
                            PropId::GasCylinder) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, b.cx + 5, 48, 14, 2u,
                            PropId::FuelBarrel) != entt::null)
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
    const LightId lDuty = light_row("duty_lantern");
    const LightId lTerm = light_row("terminal");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");
    const InteractId iSofa = interact_row("sofa");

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
    if (sub_place_stand(ctx, 104, 16, 2, 3u, PropId::MetalChair) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 108, 16, 2, 3u, PropId::CableDrum) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 100, 12, 2, 2u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 112, 12, 2, 2u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, 112, 18, 2, 3u, PropId::NoticeBoard) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 100, 18, 2, 3u, PropId::WaterBarrel) != entt::null)
        ++placed;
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
    if (sub_place_stand(ctx, 10, 108, 2, 1u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 12, 108, 2, 1u, PropId::WaterValve) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 18, 108, 2, 1u, PropId::WaterBarrel) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 16, 104, 2, 0u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 409u) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 16, 112, 2, 0u, PropId::NoticeBoard) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 10, 112, 2, 1u, PropId::MetalChair) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, 14, 110, 2, 0u, PropId::WoodBox,
                        container_row("substation_relay_rack"), 402u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 13, 107, 9, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f, 1u) != entt::null)
        ++placed;

    if (sub_place_stand(ctx, 82, 106, 2, 0u, PropId::PowerTransformer) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, 79, 102, 2, 1u, PropId::PowerTransformer) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, 86, 104, 2, 0u, PropId::CableDrum) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 86, 108, 2, 0u, PropId::FuelBarrel) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 79, 112, 2, 1u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, 82, 114, 2, 3u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 86, 114, 2, 3u, PropId::SignHighVoltage) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 84, 112, 2, 0u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 403u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 82, 107, 9, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f, 2u) != entt::null)
        ++placed;

    static constexpr int kCells[4][2] = {
        {20, 44}, {64, 92}, {108, 24}, {12, 88},
    };
    for (int ci = 0; ci < 4; ++ci) {
        const int cx = kCells[ci][0];
        const int cy = kCells[ci][1];
        if (sub_place_stand(ctx, cx, cy, 2, 0u, PropId::PowerTransformer) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, cx + 2, cy, 2, 0u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if (sub_place_wall_prop(ctx, cx - 2, cy, 5, 1u,
                                PropId::SignHighVoltage) != entt::null)
            ++placed;
        if (sub_place_wall_prop(ctx, cx - 2, cy + 1, 5, 1u,
                                PropId::SignDanger6000v) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, cx - 2, cy + 2, 2, 1u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, cx - 2, cy - 2, 2, 1u, PropId::FuelBarrel) !=
            entt::null)
            ++placed;
        if (sub_place_crate(ctx, cx + 3, cy + 1, 2, 0u, PropId::WoodBox,
                            container_row("substation_cable_drum"),
                            404u + static_cast<std::uint32_t>(ci)) !=
            entt::null)
            ++placed;
        const bool inHighHall =
            (cy + 2 >= 28 && cy + 2 <= 68) || (cx >= 28 && cx <= 68);
        if (sub_place_light(ctx, st, cx, cy + 2, inHighHall ? 44 : 26,
                            kFaceNegZ, PropId::FloodLamp, lDrl, 1.4f,
                            static_cast<std::uint8_t>(ci + 3u)) != entt::null)
            ++placed;
    }

    for (int di = 0; di < 2; ++di) {
        const int tx = 44 + di * 6;
        const Entity dt =
            sub_place_stand(ctx, tx, 27, 14, 2u, PropId::Terminal);
        if (dt != entt::null) {
            attach_prop_interact(ctx.reg, dt, iTerm);
            if (st.used < kSubMaxLights && lTerm != kNoLight) {
                attach_prop_light(ctx.reg, dt, lTerm);
                ++st.used;
            }
            ++placed;
        }
        if (sub_place_stand(ctx, tx, 28, 14, 3u, PropId::MetalChair) !=
            entt::null)
            ++placed;
    }
    const Entity dTbl =
        sub_place_stand(ctx, 47, 27, 14, 2u, PropId::KitchenTable);
    if (dTbl != entt::null) {
        attach_prop_interact(ctx.reg, dTbl, iTable);
        ++placed;
    }
    if (sub_place_stand(ctx, 42, 26, 14, 2u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 54, 26, 14, 2u, PropId::NoticeBoard) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 52, 28, 14, 3u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 42, 28, 14, 1u, PropId::SupplyCrate,
                        container_row("substation_relay_rack"), 421u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 54, 28, 14, 0u, PropId::WoodBox,
                        container_row("substation_hv_locker"), 422u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 53, 29, 14, 2u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 423u) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, 46, 28, 14, 0u, PropId::MetalChair) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 49, 28, 14, 0u, PropId::MetalChair) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 43, 26, 14, 2u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 50, 26, 14, 2u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, 48, 29, 14, 3u, PropId::WaterValve) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 54, 27, 14, 0u, PropId::WoodBox,
                        container_row("switchboard_box"), 424u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 45, 27, 19, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.30f, 0u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 51, 27, 19, kFaceNegZ, PropId::BareBulb, lDuty,
                        0.30f, 1u) != entt::null)
        ++placed;

    static constexpr int kWingPosts[4][2] = {
        {38, 14}, {56, 14}, {38, 80}, {56, 80},
    };
    for (int wi = 0; wi < 4; ++wi) {
        const int wx = kWingPosts[wi][0];
        const int wy = kWingPosts[wi][1];
        const Entity wTbl =
            sub_place_stand(ctx, wx, wy, 2, 2u, PropId::KitchenTable);
        if (wTbl != entt::null) {
            attach_prop_interact(ctx.reg, wTbl, iTable);
            ++placed;
        }
        if (sub_place_stand(ctx, wx - 1, wy, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, wx + 1, wy, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        const Entity wSeat =
            sub_place_stand(ctx, wx + 3, wy + 2, 2, 3u,
                            (wi & 1) == 0 ? PropId::Bench : PropId::Sofa);
        if (wSeat != entt::null) {
            attach_prop_interact(ctx.reg, wSeat, (wi & 1) == 0 ? iBench : iSofa);
            ++placed;
        }
        if (sub_place_stand(ctx, wx - 3, wy + 2, 2, 3u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, wx, wy + 3, 2, 3u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, wx - 3, wy - 2, 2, 2u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if (sub_place_crate(
                ctx, wx + 3, wy - 2, 2, 2u,
                (wi & 1) == 0 ? PropId::SupplyCrate : PropId::WoodBox,
                (wi == 2) ? container_row("military_locker")
                          : ((wi & 1) == 0 ? container_row("guard_locker")
                                           : container_row("substation_relay_rack")),
                440u + static_cast<std::uint32_t>(wi)) != entt::null)
            ++placed;
    }

    for (int x = 38; x <= 54; x += 4) {
        if (sub_place_stand(ctx, x, 48, 0, 2u,
                            ((x & 4) == 0) ? PropId::CableDrum
                                           : PropId::ElectricalShield) !=
            entt::null)
            ++placed;
        if (sub_place_crate(ctx, x + 1, 49, 0, 3u, PropId::WoodBox,
                            ((x & 4) == 0)
                                ? container_row("substation_cable_drum")
                                : container_row("switchboard_box"),
                            9050u + static_cast<std::uint32_t>(x)) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, x, 48, 2, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.15f, static_cast<std::uint8_t>((x >> 2) & 3)) !=
            entt::null)
            ++placed;
    }
    for (int y = 30; y <= 42; y += 6) {
        if (sub_place_stand(ctx, 56, y, 0, 0u, PropId::CableDrum) != entt::null)
            ++placed;
        if (sub_place_crate(ctx, 57, y, 0, 0u, PropId::WoodBox,
                            container_row("substation_cable_drum"),
                            9080u + static_cast<std::uint32_t>(y)) != entt::null)
            ++placed;
    }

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

void sub_place_s3_arms(const FloorPlaceCtx& ctx, SubLightState& st,
                       std::uint32_t& placed) {
    const LightId lDuty = light_row("duty_lantern");
    const LightId lRed = light_row("emergency_red_plafon");

    for (int y = 10; y <= 22; y += 4) {
        if (sub_place_stand(ctx, 55, y, 0, 0u, PropId::CableDrum) != entt::null)
            ++placed;
        if (sub_place_crate(ctx, 57, y, 0, 0u, PropId::WoodBox,
                            container_row("substation_cable_drum"),
                            9300u + static_cast<std::uint32_t>(y)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, 56, y, 2, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.15f,
                            static_cast<std::uint8_t>((y >> 2) & 3)) !=
            entt::null)
            ++placed;
    }
    if (sub_place_stand(ctx, 56, 18, 0, 0u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;

    for (int y = 54; y <= 82; y += 4) {
        if (sub_place_stand(ctx, 45, y, 0, 1u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (sub_place_crate(ctx, 47, y, 0, 0u, PropId::WoodBox,
                            container_row("substation_cable_drum"),
                            9400u + static_cast<std::uint32_t>(y)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, 46, y, 2, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.15f,
                            static_cast<std::uint8_t>((y >> 2) & 3)) !=
            entt::null)
            ++placed;
    }
    if (sub_place_stand(ctx, 46, 70, 0, 0u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 46, 78, 2, kFaceNegZ, PropId::BareBulb, lRed,
                        0.15f, 3u) != entt::null)
        ++placed;
}

void sub_place_guard_post_and_s3_room(const FloorPlaceCtx& ctx,
                                      SubLightState& st,
                                      std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const InteractId iTable = interact_row("kitchen_table");

    const Entity gTbl =
        sub_place_stand(ctx, 31, 99, 2, 0u, PropId::KitchenTable);
    if (gTbl != entt::null) {
        attach_prop_interact(ctx.reg, gTbl, iTable);
        ++placed;
    }
    if (sub_place_stand(ctx, 29, 99, 2, 0u, PropId::MetalChair) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 33, 99, 2, 0u, PropId::MetalChair) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 29, 102, 2, 3u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, 35, 102, 2, 3u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, 36, 99, 2, 1u, PropId::SupplyCrate,
                        container_row("guard_locker"), 9501u) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, 36, 101, 2, 1u, PropId::SupplyCrate,
                        container_row("military_locker"), 9502u) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 32, 100, 44, kFaceNegZ, PropId::FloodLamp,
                        lDrl, 1.8f, 0u) != entt::null)
        ++placed;

    if (sub_place_stand(ctx, 60, 46, 0, 0u, PropId::CableDrum) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 62, 50, 0, 2u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 59, 48, 0, 0u, PropId::WoodBox,
                        container_row("safe"), 9510u) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, 59, 50, 0, 2u, PropId::CableDrum) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, 62, 47, 0, 0u, PropId::WoodBox,
                        container_row("substation_cable_drum"), 9511u) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 61, 50, 2, kFaceNegZ, PropId::BareBulb, lUv,
                        0.15f, 1u) != entt::null)
        ++placed;

    if (sub_place_crate(ctx, 43, 28, 2, 0u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 9520u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, 44, 28, 2, 0u, PropId::WoodBox,
                        container_row("safe"), 9521u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 43, 27, 8, kFaceNegZ, PropId::BareBulb,
                        light_row("emergency_red_plafon"), 0.25f, 2u) !=
        entt::null)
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
    sub_place_s3_arms(ctx, st, placed);
    sub_place_guard_post_and_s3_room(ctx, st, placed);
    return placed;
}

}
