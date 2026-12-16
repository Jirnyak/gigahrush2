#include "game/floors/cantina/cantina.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline constexpr int kCaMainX = 40;
inline constexpr int kCaMainY = 40;
inline constexpr int kCaKitchenX = 88;
inline constexpr int kCaKitchenY = 40;
inline constexpr int kCaCellarX = 40;
inline constexpr int kCaCellarY = 88;
inline constexpr int kCaColdX = 114;
inline constexpr int kCaColdY = 46;
inline constexpr std::uint32_t kCaMaxLights = 300u;

inline std::uint32_t ca_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool ca_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void ca_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool ca_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool ca_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up = grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

bool ca_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    if (!grid.mask(cx + 1, cy, cz).empty() &&
        !grid.mask(cx - 1, cy, cz).empty())
        return true;
    if (!grid.mask(cx, cy + 1, cz).empty() &&
        !grid.mask(cx, cy - 1, cz).empty())
        return true;
    return false;
}

enum CaCrateKind : std::uint8_t {
    kCaCrateNone = 0,
    kCaCrateKitchen = 1,
    kCaCratePantry = 2,
    kCaCratePublic = 3,
    kCaCrateSafe = 4,
    kCaCrateShelter = 5,
    kCaCratePlumber = 6,
};

void ca_attach_crate_kind(Registry& reg, Entity e, CaCrateKind kind, int number,
                          std::uint32_t seed) {
    if (kind == kCaCrateNone || e == entt::null) return;
    switch (kind) {
        case kCaCrateKitchen:
            (void)attach_crate(reg, e, container_row("kitchen_cupboard"), number,
                               seed);
            break;
        case kCaCratePantry:
            (void)attach_crate(reg, e, container_row("tenant_pantry"), number,
                               seed);
            break;
        case kCaCratePublic:
            (void)attach_crate(reg, e, container_row("public_box"), number, seed);
            break;
        case kCaCrateSafe:
            (void)attach_crate(reg, e, container_row("safe"), number, seed);
            break;
        case kCaCrateShelter:
            (void)attach_crate(reg, e, container_row("shelter_reserve"), number,
                               seed);
            break;
        case kCaCratePlumber:
            (void)attach_crate(reg, e, container_row("plumber_closet"), number,
                               seed);
            break;
        default:
            break;
    }
}

Entity ca_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM,
                             CaCrateKind crateKind, int number,
                             std::uint32_t seed) {
    const MacroGrid& grid = world.grid();
    if (ca_cell_empty(grid, ca_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 32) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!ca_cell_empty(grid, ca_ci(rx, ry, rz))) return entt::null;
    const float recess =
        static_cast<float>(dir > 0 ? kSubDim - 1 - sf.layer : sf.layer) *
        kVoxelSize;
    const float slide = 0.5f * kCellSize - (0.5f * depthM + 0.02f);
    vec3 pos{
        (static_cast<float>(rx) + 0.5f) * kCellSize,
        (static_cast<float>(ry) + 0.5f) * kCellSize,
        (static_cast<float>(rz) + 0.5f) * kCellSize + heightShiftM,
    };
    if (ax == 0) pos.x += static_cast<float>(-dir) * (slide + recess);
    else if (ax == 1) pos.y += static_cast<float>(-dir) * (slide + recess);
    else pos.z += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw = ax == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                              : (dir > 0 ? 0.0f : kPi);
    const Entity e = spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf),
                                        pid, layer, yaw);
    ca_attach_crate_kind(reg, e, crateKind, number, seed);
    return e;
}

bool ca_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       std::uint32_t& lightCount,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    if (lightCount >= kCaMaxLights) return false;
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (ca_cell_empty(grid, ca_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = ca_ci(airX, airY, airZ);
    if (ca_bit_get(occupied, ci)) return false;
    if (!ca_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 12) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    ca_bit_set(occupied, ci);
    ++lightCount;
    return true;
}

constexpr float ca_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::KitchenStove: return 0.450f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::Sink: return 0.425f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::MetalChair: return 0.391f;
        case PropId::BoilerUnit: return 0.775f;
        case PropId::Autoclave: return 0.731f;
        default: return 0.400f;
    }
}

Entity ca_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         std::uint32_t& lightCount, int number,
                         std::uint32_t seed, int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid,
                         CaCrateKind crateKind) {
    if (lid != kNoLight && lightCount >= kCaMaxLights) lid = kNoLight;
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = ca_ci(airX, airY, airZ);
    if (ca_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!ca_cell_empty(grid, ci)) return entt::null;
    if (ca_cell_empty(grid, ca_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 16u) return entt::null;
    if (!ca_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (ca_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = place_prop_standing(reg, world, layer, fx, fy, fz, floorFace,
                                   backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + ca_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? 0.0f : kPi);
        e = spawn_prop_from_id(reg, world, pos, anchor_from_surface(sff), pid,
                               layer, yaw, 0u, true);
    }
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
        ++lightCount;
    }
    ca_attach_crate_kind(reg, e, crateKind, number, seed);
    ca_bit_set(occupied, ci);
    return e;
}

struct CaFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr CaFurnSpec kCaVerbFurn[] = {
    {PropId::Bench, interact_row("bench")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
};

}

std::uint32_t cantina_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xCA71D5u);
    std::uint32_t laySalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xCA716Au);
    if (laySalt == 0u) laySalt = 0xCA716Au;
    const int navRot = static_cast<int>((laySalt >> 12) & 3u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed = 0u;
    std::uint32_t lights = 0u;

    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lBulb = light_row("bare_bulb");
    const LightId lQuartz = light_row("quartz_uv_lamp");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iStove = interact_row("kitchen_stove");
    const InteractId iSink = interact_row("sink");
    const InteractId iCash = interact_row("cash_desk");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iToilet = interact_row("toilet_pan");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const std::uint32_t lh =
            spatial_hash(cx, cy, ctx.number, salt ^ 0xCA1Fu);

        const LightId navBeacon[4] = {
            light_row("lift_beacon_cyan"),
            light_row("sodium_depot_lamp"),
            light_row("lift_beacon_red"),
            light_row("duty_lantern"),
        };
        if (ca_try_hang_light(reg, world, layer, occupied, lights,
                              cx + 1, cy + 1, 5, anchor_face_pack(0, +1),
                              PropId::BareBulb,
                              navBeacon[(hub + navRot) & 3], 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights,
                              cx - 1, cy - 1, 5, anchor_face_pack(0, -1),
                              PropId::FloodLamp, lDrl, 0.18f, 0.0f))
            ++placed;

        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              lh ^ 0xCA01u, cx + 3, cy + 3, 2, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCratePublic) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              lh ^ 0xCA02u, cx - 3, cy + 3, 2, upFace,
                              anchor_face_pack(0, +1), PropId::WaterBarrel,
                              kNoInteract, kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              lh ^ 0xCA04u, cx + 4, cy - 3, 2, upFace,
                              anchor_face_pack(1, +1), PropId::KitchenTable,
                              iTable, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              lh ^ 0xCA05u, cx + 3, cy - 3, 2, upFace,
                              anchor_face_pack(0, +1), PropId::MetalChair,
                              kNoInteract, kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              lh ^ 0xCA06u, cx - 3, cy - 3, 2, upFace,
                              anchor_face_pack(1, +1), PropId::Bench,
                              interact_row("bench"), kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights, cx + 4,
                              cy + 4, 14, downFace, PropId::FloodLamp, lDrl,
                              0.20f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights, cx - 4,
                              cy - 4, 14, downFace, PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.20f, 0.0f))
            ++placed;

        if (ca_place_wall_fixture(reg, world, layer, cx + 1, cy, 4,
                                  anchor_face_pack(0, +1), PropId::SignLiftShaft,
                                  0.040f, 0.28f, kCaCrateNone, ctx.number,
                                  lh) != entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, cx - 1, cy, 4,
                                  anchor_face_pack(0, -1), PropId::NoticeBoard,
                                  0.060f, 0.30f, kCaCrateNone, ctx.number,
                                  lh ^ 0xCA03u) != entt::null)
            ++placed;
    }

    for (int t = -12; t <= 12; t += 6) {
        if (ca_try_hang_light(reg, world, layer, occupied, lights,
                              kCaMainX + t, kCaMainY - 8, 13, downFace,
                              PropId::FloodLamp, lDrl, 0.20f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights,
                              kCaMainX + t, kCaMainY + 8, 13, downFace,
                              PropId::FloodLamp, lDrl, 0.20f, 0.0f))
            ++placed;
    }
    for (int t = -3; t <= 3; t += 3) {
        if (ca_try_hang_light(reg, world, layer, occupied, lights,
                              kCaMainX + t * 5, kCaMainY, 13, downFace,
                              PropId::BareBulb,
                              t == 0 ? light_row("sodium_depot_lamp") : lBulb,
                              0.20f, 0.0f))
            ++placed;
    }

    static constexpr int kHallTables[9][2] = {
        {-12, -12}, {0, -12}, {12, -12},
        {-12,   0}, {0,   0}, {12,   0},
        {-12,  12}, {0,  12}, {12,  12},
    };
    for (const auto& ht : kHallTables) {
        const std::uint32_t th =
            hash_u32(salt ^ static_cast<std::uint32_t>(ht[0] * 31 + ht[1]));
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              th, kCaMainX + ht[0], kCaMainY + ht[1], 2, upFace,
                              anchor_face_pack(0, +1), PropId::KitchenTable,
                              iTable, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        for (int c = 0; c < 4; ++c) {
            static constexpr int kChairOff[4][2] = {
                {-2, 0}, {2, 0}, {0, -2}, {0, 2},
            };
            if (ca_try_stand_prop(reg, world, layer, occupied, lights,
                                  ctx.number, th + static_cast<std::uint32_t>(c),
                                  kCaMainX + ht[0] + kChairOff[c][0],
                                  kCaMainY + ht[1] + kChairOff[c][1], 2, upFace,
                                  anchor_face_pack(0, c < 2 ? -1 : +1),
                                  PropId::MetalChair, kNoInteract, kNoLight,
                                  kCaCrateNone) != entt::null)
                ++placed;
        }
    }

    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCA10u, kCaMainX + 4, kCaMainY - 20, 2, upFace,
                          anchor_face_pack(1, +1), PropId::DrinkingFountain,
                          iFountain, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_place_wall_fixture(reg, world, layer, kCaMainX - 8, kCaMainY - 22, 4,
                              anchor_face_pack(1, +1), PropId::NoticeBoard,
                              0.080f, 0.26f, kCaCrateNone, ctx.number,
                              salt ^ 0xCA11u) != entt::null)
        ++placed;
    if (ca_place_wall_fixture(reg, world, layer, kCaMainX + 8, kCaMainY + 22, 4,
                              anchor_face_pack(1, -1), PropId::NoticeBoard,
                              0.080f, 0.26f, kCaCrateNone, ctx.number,
                              salt ^ 0xCA12u) != entt::null)
        ++placed;
    for (int t = -16; t <= 16; t += 8) {
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCA20 + t),
                              kCaMainX + t, kCaMainY + 20, 2, upFace,
                              anchor_face_pack(1, -1), PropId::Radiator,
                              kNoInteract, kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;
    }

    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCA30u, kCaMainX + 26, kCaMainY - 4, 2, upFace,
                          anchor_face_pack(0, -1), PropId::Terminal, iCash,
                          lTerm, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCA31u, kCaMainX + 26, kCaMainY + 4, 2, upFace,
                          anchor_face_pack(0, -1), PropId::Terminal, iTerm,
                          lTerm, kCaCrateNone) != entt::null)
        ++placed;

    static constexpr int kKitchenRow[6][2] = {
        {-12, -12}, {-6, -12}, {0, -12}, {6, -12}, {12, -12}, {0, 0},
    };
    for (int k = 0; k < 6; ++k) {
        const int px = kCaKitchenX + kKitchenRow[k][0];
        const int py = kCaKitchenY + kKitchenRow[k][1];
        PropId pid = PropId::KitchenStove;
        InteractId iid = iStove;
        if (k == 3) {
            pid = PropId::BoilerUnit;
            iid = kNoInteract;
        } else if (k == 4) {
            pid = PropId::Autoclave;
            iid = kNoInteract;
        } else if (k == 5) {
            pid = PropId::Sink;
            iid = iSink;
        }
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCB00 + k),
                              px, py, 2, upFace, anchor_face_pack(0, +1), pid,
                              iid, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
    }
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCB10u, kCaKitchenX - 12, kCaKitchenY + 12, 2,
                          upFace, anchor_face_pack(0, -1), PropId::WaterBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCB11u, kCaKitchenX - 10, kCaKitchenY + 12, 2,
                          upFace, anchor_face_pack(0, -1), PropId::GasCylinder,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCB12u, kCaKitchenX + 12, kCaKitchenY + 12, 2,
                          upFace, anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateKitchen) !=
        entt::null)
        ++placed;
    for (int t = -8; t <= 8; t += 8) {
        if (ca_try_hang_light(reg, world, layer, occupied, lights,
                              kCaKitchenX + t, kCaKitchenY, 8, downFace,
                              PropId::FloodLamp, lDrl, 0.18f, 0.0f))
            ++placed;
    }

    static constexpr int kColdSpots[2][2] = {{kCaColdX, kCaColdY}, {99, 11}};
    for (int cs = 0; cs < 2; ++cs) {
        const int ccx = kColdSpots[cs][0];
        const int ccy = kColdSpots[cs][1];
        if (ca_try_hang_light(reg, world, layer, occupied, lights, ccx, ccy, 7,
                              downFace, PropId::FloodLamp, lQuartz, 0.16f,
                              0.0f))
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCC00 + cs),
                              ccx - 2, ccy - 2, 2, upFace,
                              anchor_face_pack(0, +1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCratePantry) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCC10 + cs),
                              ccx + 2, ccy + 2, 2, upFace,
                              anchor_face_pack(0, -1), PropId::WoodBox,
                              kNoInteract, kNoLight, kCaCrateKitchen) !=
            entt::null)
            ++placed;
    }

    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCD01u, 69, 105, 2, upFace,
                          anchor_face_pack(0, +1), PropId::KitchenTable, iTable,
                          kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCD02u, 67, 105, 2, upFace,
                          anchor_face_pack(0, +1), PropId::MetalChair,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCD03u, 71, 105, 2, upFace,
                          anchor_face_pack(0, +1), PropId::Terminal, iTerm,
                          lTerm, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCD04u, 69, 108, 2, upFace,
                          anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateSafe) != entt::null)
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, lights, 69, 105, 14,
                          downFace, PropId::BareBulb, lBulb, 0.16f, 0.0f))
        ++placed;

    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCE01u, 4, 60, 2, upFace,
                          anchor_face_pack(0, +1), PropId::ToiletPan, iToilet,
                          kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCE02u, 6, 60, 2, upFace,
                          anchor_face_pack(0, +1), PropId::Sink, iSink,
                          kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_place_wall_fixture(reg, world, layer, 18, 56, 4,
                              anchor_face_pack(0, -1), PropId::MedicineCabinet,
                              0.159f, 0.24f, kCaCratePlumber, ctx.number,
                              salt ^ 0xCE03u) != entt::null)
        ++placed;

    if (ca_try_hang_light(reg, world, layer, occupied, lights, kCaCellarX - 15,
                          kCaCellarY, 2, anchor_face_pack(0, +1),
                          PropId::BareBulb, lCage, 0.14f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, lights, kCaCellarX + 15,
                          kCaCellarY, 2, anchor_face_pack(0, -1),
                          PropId::BareBulb, lCage, 0.14f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, lights, kCaCellarX,
                          kCaCellarY - 15, 2, anchor_face_pack(1, +1),
                          PropId::BareBulb, lEmerg, 0.14f, 0.0f))
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCF01u, kCaCellarX - 13, kCaCellarY + 10, 0,
                          upFace, anchor_face_pack(0, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kCaCratePantry) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                          salt ^ 0xCF02u, kCaCellarX + 13, kCaCellarY - 10, 0,
                          upFace, anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCratePublic) !=
        entt::null)
        ++placed;

    {
        const LightId lSodium = light_row("sodium_depot_lamp");
        const LightId lDuty = light_row("duty_lantern");
        const InteractId iBench = interact_row("bench");
        static constexpr int kLowerTables[3] = {34, 38, 43};
        for (int ti = 0; ti < 3; ++ti) {
            const int tx = kLowerTables[ti];
            if (ca_try_stand_prop(reg, world, layer, occupied, lights,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(0xCF10 + ti),
                                  tx, 76, 0, upFace, anchor_face_pack(0, +1),
                                  PropId::KitchenTable, iTable, kNoLight,
                                  kCaCrateNone) != entt::null)
                ++placed;
            if (ca_try_stand_prop(reg, world, layer, occupied, lights,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(0xCF20 + ti),
                                  tx - 1, 76, 0, upFace,
                                  anchor_face_pack(0, +1), PropId::MetalChair,
                                  kNoInteract, kNoLight, kCaCrateNone) !=
                entt::null)
                ++placed;
            if (ca_try_stand_prop(reg, world, layer, occupied, lights,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(0xCF30 + ti),
                                  tx + 1, 76, 0, upFace,
                                  anchor_face_pack(0, -1), PropId::MetalChair,
                                  kNoInteract, kNoLight, kCaCrateNone) !=
                entt::null)
                ++placed;
        }
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF41u, 33, 74, 0, upFace,
                              anchor_face_pack(1, +1), PropId::DrinkingFountain,
                              iFountain, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF42u, 36, 74, 0, upFace,
                              anchor_face_pack(1, +1), PropId::Bench, iBench,
                              kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF43u, 39, 74, 0, upFace,
                              anchor_face_pack(1, +1), PropId::Radiator,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF44u, 41, 74, 0, upFace,
                              anchor_face_pack(1, +1), PropId::Bench, iBench,
                              kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF45u, 35, 78, 0, upFace,
                              anchor_face_pack(1, -1), PropId::Terminal, iCash,
                              lTerm, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF46u, 37, 80, 0, upFace,
                              anchor_face_pack(1, -1), PropId::KitchenStove,
                              iStove, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF47u, 41, 80, 0, upFace,
                              anchor_face_pack(1, -1), PropId::BoilerUnit,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF48u, 45, 78, 0, upFace,
                              anchor_face_pack(0, -1), PropId::WaterBarrel,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF49u, 47, 75, 0, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateKitchen) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, lights, ctx.number,
                              salt ^ 0xCF4Au, 48, 77, 0, upFace,
                              anchor_face_pack(0, -1), PropId::WoodBox,
                              kNoInteract, kNoLight, kCaCratePantry) !=
            entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, 35, 73, 2,
                                  anchor_face_pack(1, +1), PropId::NoticeBoard,
                                  0.080f, 0.24f, kCaCrateNone, ctx.number,
                                  salt ^ 0xCF50u) != entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, 38, 73, 2,
                                  anchor_face_pack(1, +1),
                                  PropId::ElectricalShield, 0.279f, 0.20f,
                                  kCaCrateNone, ctx.number,
                                  salt ^ 0xCF51u) != entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, 42, 73, 2,
                                  anchor_face_pack(1, +1), PropId::NoticeBoard,
                                  0.080f, 0.24f, kCaCrateNone, ctx.number,
                                  salt ^ 0xCF52u) != entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, 46, 73, 2,
                                  anchor_face_pack(1, +1),
                                  PropId::SignLiftShaft, 0.040f, 0.28f,
                                  kCaCrateNone, ctx.number,
                                  salt ^ 0xCF53u) != entt::null)
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights, 33, 76, 5,
                              downFace, PropId::FloodLamp, lSodium, 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights, 37, 76, 5,
                              downFace, PropId::BareBulb, lBulb, 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights, 40, 79, 5,
                              downFace, PropId::FloodLamp, lDrl, 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights, 44, 76, 5,
                              downFace, PropId::BareBulb, lBulb, 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, lights, 49, 76, 5,
                              downFace, PropId::FloodLamp, lDuty, 0.16f, 0.0f))
            ++placed;
    }

    for (int line : {16, 80}) {
        for (int d = 8; d <= 120; d += 24) {
            const LightId lid = ((d + line) & 7) == 0 ? lDrl : lBulb;
            if (ca_try_hang_light(reg, world, layer, occupied, lights, d, line,
                                  8, downFace, PropId::FloodLamp, lid, 0.16f,
                                  0.0f))
                ++placed;
            if (ca_try_hang_light(reg, world, layer, occupied, lights, line, d,
                                  8, downFace, PropId::FloodLamp, lid, 0.16f,
                                  kHalfPi))
                ++placed;
            if (ca_try_hang_light(reg, world, layer, occupied, lights, d, line,
                                  14, downFace, PropId::FloodLamp, lid, 0.16f,
                                  0.0f))
                ++placed;
            if (ca_try_stand_prop(reg, world, layer, occupied, lights,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(
                                             0xD400 + line * 4 + d / 8),
                                  d, line, 8, upFace, anchor_face_pack(1, +1),
                                  (d & 16) == 0 ? PropId::Bench
                                                : PropId::SupplyCrate,
                                  (d & 16) == 0 ? interact_row("bench")
                                                : kNoInteract,
                                  kNoLight,
                                  (d & 16) == 0 ? kCaCrateNone : kCaCratePublic) !=
                entt::null)
                ++placed;
        }
    }

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty() || rboxes.size() >= 4u) continue;
        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        StandSpot spots[kMaxStandSpots];
        const int nSpots = room_stand_spots(world, ctx.rooms, id,
                                            rh ^ 0x51ED270Bu, spots,
                                            kMaxStandSpots);
        int used = 0;
        for (const CaFurnSpec& fs : kCaVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (ca_try_stand_prop(reg, world, layer, occupied, lights,
                                      ctx.number, rh, sp.cx, sp.cy, sp.cz,
                                      sp.floorFace, sp.backFace, fs.prop,
                                      fs.interact, kNoLight, kCaCrateNone) !=
                    entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }
        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            const CaCrateKind ck = herm
                ? kCaCrateShelter
                : (decl[kVerbStore] >= 20 ? kCaCrateKitchen : kCaCratePublic);
            if (ca_try_stand_prop(reg, world, layer, occupied, lights,
                                  ctx.number, rh ^ 0xCA9999u, sp.cx, sp.cy,
                                  sp.cz, sp.floorFace, sp.backFace,
                                  PropId::SupplyCrate, kNoInteract, kNoLight,
                                  ck) != entt::null) {
                ++used;
                ++placed;
            }
        }
    }

    return placed;
}

}
