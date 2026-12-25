#include "game/floors/depot/depot.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/lattice.h"
#include "world/material_props.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

namespace giga::game {

namespace {

struct DepotMats {
    CellType acid;
    CellType asphalt;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType door_steel;
    CellType factory_wall;
    CellType fuel;
    CellType glass;
    CellType lino;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType rubber_floor;
    CellType rust;
    CellType shop_shutter;
    CellType slab_tan;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType wood;
};

const DepotMats& mats() {
    static const DepotMats m{
        material_row("acid"),
        material_row("asphalt"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("door_steel"),
        material_row("factory_wall"),
        material_row("fuel"),
        material_row("glass"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("shop_shutter"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("wood")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr int kTierCount = 2;
inline constexpr int kTierWalkZ[kTierCount] = {3, 13};
inline constexpr int kCrownWalkZ = 20;
inline constexpr int kRoomH = 3;
inline constexpr int kVaultTopZ = 28;
inline constexpr int kLiftHalf = 4;

inline constexpr int kLiftX[2] = {16, 80};
inline constexpr int kSpineY[2] = {16, 80};
inline constexpr int kNaveCenterY[2] = {48, 112};
inline constexpr int kNaveHalfW = 27;
inline constexpr int kTrackY[6] = {33, 48, 63, 97, 112, 127};
inline constexpr int kCraneX[4] = {31, 64, 95, 0};

inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kThinBracket = 0x0000001800000000ull;
inline constexpr std::uint64_t kCargoBlock = 0x007E7E7E7E7E7E00ull;
inline constexpr std::uint64_t kRailPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kRailPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kRailPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kRailPostsX7 = 0x8000008080000080ull;

inline constexpr int kStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline std::uint8_t w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

enum : std::uint8_t {
    kRoleLiftBunker = 0,
    kRoleRepairDock = 1,
    kRoleFuelPumpRoom = 2,
    kRoleDispatchBunker = 3,
    kRoleToolShop = 4,
};

struct RepairDock {
    int cx;
    int cy;
    int doorDirY;
    std::uint8_t roleLow;
    std::uint8_t roleHigh;
};

inline constexpr RepairDock kRepairDocks[8] = {
    { 38, 16, +1, kRoleRepairDock,   kRoleDispatchBunker},
    { 56, 16, -1, kRoleFuelPumpRoom, kRoleToolShop},
    {102, 16, +1, kRoleRepairDock,   kRoleDispatchBunker},
    {120, 16, -1, kRoleFuelPumpRoom, kRoleToolShop},
    { 38, 80, +1, kRoleFuelPumpRoom, kRoleToolShop},
    { 56, 80, -1, kRoleRepairDock,   kRoleDispatchBunker},
    {102, 80, +1, kRoleFuelPumpRoom, kRoleToolShop},
    {120, 80, -1, kRoleRepairDock,   kRoleDispatchBunker},
};

struct RailcarSpec {
    int x0;
    int len;
    int trackY;
    bool tilted;
};

inline constexpr RailcarSpec kRailcars[12] = {
    {  6, 12,  33, false},
    { 68, 14,  33, true},
    { 38, 13,  48, true},
    {100, 12,  48, false},
    { 10, 12,  63, true},
    { 72, 13,  63, false},
    { 38, 13,  97, false},
    {100, 14,  97, true},
    {  8, 12, 112, true},
    { 70, 13, 112, false},
    { 36, 14, 127, true},
    {102, 12, 127, false},
};

struct SecretNiche {
    int cx;
    int cy;
    int openDirY;
};

inline constexpr SecretNiche kS1Candidates[4] = {
    { 47, 16, +1},
    {111, 80, -1},
    { 47, 80, -1},
    {111, 16, +1},
};

inline constexpr int kS2Candidates[4][2] = {
    { 63, 16},
    {127, 80},
    { 63, 80},
    {127, 16},
};

struct DepotPlan {
    std::uint32_t salt = 0;
    int qTheme[4] = {0, 1, 2, 3};
    int s1Pick[2] = {0, 1};
    int s2Pick[2] = {0, 1};
    std::uint8_t acidPitMask = 0;
    std::uint16_t tiltFlipMask = 0;
    int droppedLoadMask = 0;
    std::uint32_t railVar = 0;
};

DepotPlan build_depot_plan(std::uint32_t seed, int number) {
    DepotPlan p{};
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0xDE907202u);
    if (p.salt == 0u) p.salt = 0xDE907202u;
    for (int i = 3; i > 0; --i) {
        const int j = static_cast<int>(
            hash_u32(p.salt ^ static_cast<std::uint32_t>(i * 89)) %
            static_cast<std::uint32_t>(i + 1));
        std::swap(p.qTheme[i], p.qTheme[j]);
    }
    p.s1Pick[0] = static_cast<int>(p.salt & 3u);
    p.s1Pick[1] = (p.s1Pick[0] + 1 + static_cast<int>((p.salt >> 2) % 3u)) & 3;
    p.s2Pick[0] = static_cast<int>((p.salt >> 4) & 3u);
    p.s2Pick[1] = (p.s2Pick[0] + 1 + static_cast<int>((p.salt >> 6) % 3u)) & 3;
    p.acidPitMask = static_cast<std::uint8_t>((p.salt >> 8) & 0x3Fu);
    p.tiltFlipMask = static_cast<std::uint16_t>((p.salt >> 14) & 0x0FFFu);
    p.droppedLoadMask = static_cast<int>((p.salt >> 26) & 0x3Fu);
    p.railVar = hash_u32(p.salt ^ 0x5A17C93Bu);
    return p;
}

int min_dist_to_pair(int c, const int (&axes)[2], int& outSigned) {
    const int d0 = wrap_delta(axes[0], c, kDim);
    const int d1 = wrap_delta(axes[1], c, kDim);
    const int a0 = std::abs(d0);
    const int a1 = std::abs(d1);
    if (a0 <= a1) {
        outSigned = d0;
        return a0;
    }
    outSigned = d1;
    return a1;
}

bool is_track_pit(int x, int y) {
    for (int ty : kTrackY) {
        if (wrap_macro(y) == wrap_macro(ty)) {
            const int xm = wrap_macro(x) & 15;
            return xm != 0 && xm != 1;
        }
    }
    return false;
}

bool is_track_bridge(int x, int y) {
    for (int ty : kTrackY) {
        if (wrap_macro(y) == wrap_macro(ty)) {
            const int xm = wrap_macro(x) & 15;
            return xm == 0 || xm == 1;
        }
    }
    return false;
}

bool is_track_curb(int y) {
    const int wy = wrap_macro(y);
    for (int ty : kTrackY) {
        if (std::abs(wrap_delta(ty, wy, kDim)) == 1) return true;
    }
    return false;
}

int nave_vault_ceil_z(int y) {
    int sy = 0;
    const int dy = min_dist_to_pair(y, kNaveCenterY, sy);
    if (dy > kNaveHalfW) return 0;
    const int drop = (dy * dy * 10) / (kNaveHalfW * kNaveHalfW);
    return 26 - drop;
}

bool in_lift_bunker(int x, int y, int z) {
    if (z < 3 || z > 23) return false;
    int sx = 0, sy = 0;
    const int dx = min_dist_to_pair(x, kLiftX, sx);
    const int dy = min_dist_to_pair(y, kSpineY, sy);
    return dx <= kLiftHalf && dy <= kLiftHalf;
}

bool in_spine_passage(const DepotPlan& plan, int x, int y, int z) {
    if (z < 3 || z > 22) return false;
    int sy = 0;
    const int dy = min_dist_to_pair(y, kSpineY, sy);
    if (dy > 5) return false;
    int sx = 0;
    const int dx = min_dist_to_pair(x, kLiftX, sx);
    if (dx <= 14 && dy <= 4 && z <= 22) return true;
    for (int cx : kCraneX) {
        if (std::abs(wrap_delta(cx, x, kDim)) <= 1 && z >= 12 && z <= 18)
            return true;
    }
    for (const RepairDock& rd : kRepairDocks) {
        if (std::abs(wrap_delta(rd.cx, x, kDim)) <= 4 &&
            std::abs(wrap_delta(rd.cy, y, kDim)) <= 4 && z <= 17)
            return true;
    }
    for (int si = 0; si < 2; ++si) {
        const SecretNiche& sn = kS1Candidates[plan.s1Pick[si]];
        const int dySn = wrap_delta(sn.cy, y, kDim);
        const bool inDepth = sn.openDirY > 0 ? (dySn >= -1 && dySn <= 4)
                                             : (dySn >= -4 && dySn <= 1);
        if (std::abs(wrap_delta(sn.cx, x, kDim)) <= 1 && inDepth &&
            z >= 3 && z <= 5)
            return true;
    }
    for (int vi = 0; vi < 2; ++vi) {
        const int* sv = kS2Candidates[plan.s2Pick[vi]];
        if (std::abs(wrap_delta(sv[0], x, kDim)) <= 2 &&
            std::abs(wrap_delta(sv[1], y, kDim)) <= 4 && z >= 3 &&
            z <= 6)
            return true;
    }
    return false;
}

bool in_depot_void(const DepotPlan& plan, int x, int y, int z) {
    if (z <= 0 || z >= kVaultTopZ - 1) return false;
    if (in_lift_bunker(x, y, z)) return true;
    if (in_spine_passage(plan, x, y, z)) return true;

    const int ceilZ = nave_vault_ceil_z(y);
    if (ceilZ > 0 && z < ceilZ) {
        if (z <= 2) {
            if (is_track_pit(x, y)) return true;
            return false;
        }
        return true;
    }
    return false;
}

void stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void stamp_gantry_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                       int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kAllBits : kGrateBars;
    put_bits(g, sm, x, y, fz, 6,
             solidDeck ? kAllBits : (kGrateBars & (kEdgeY0 | kEdgeY7)),
             mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits, mats().tread);
}

void stamp_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y, int walkZ,
                std::uint64_t edgeBits, std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, mats().rust);
    put_bits(g, sm, x, y, walkZ, 2, postBits, mats().rust);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, mats().tin);
}

void stamp_pendant(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                   int lampZ, int topZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampZ, wz, kFixture4x4, mats().tin);
    for (int z = lampZ + 1; z < topZ; ++z)
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kConduit2x2, mats().pipe_metal);
}

void stamp_solid_shell(MacroGrid& g, SubField<CellType>& sm,
                       const DepotPlan& plan) {
    for (int z = 0; z < kVaultTopZ; ++z) {
        for (int y = 0; y < kDim; ++y) {
            for (int x = 0; x < kDim; ++x) {
                if (in_depot_void(plan, x, y, z)) continue;
                const int qid = ((x >= 64) ? 1 : 0) + ((y >= 64) ? 2 : 0);
                const int theme = plan.qTheme[qid];
                CellType mat = mats().concrete;
                if (z == 0) {
                    mat = mats().concrete;
                } else if (z <= 2) {
                    mat = mats().dirty_concrete;
                } else if (z >= 17) {
                    const bool rib = ((x & 3) == 0);
                    mat = rib ? mats().painted_concrete : mats().brick;
                } else {
                    const bool band = ((z & 3) == 0) || ((x & 15) == 0);
                    if (theme == 0)
                        mat = band ? mats().dirty_concrete : mats().brick;
                    else if (theme == 1)
                        mat = band ? mats().rust : mats().asphalt;
                    else if (theme == 2)
                        mat = band ? mats().painted_concrete : mats().concrete;
                    else
                        mat = band ? mats().tin : mats().dirty_concrete;
                }
                put_cell(g, sm, x, y, z, mat);
                if (z == 2 && in_depot_void(plan, x, y, 3)) {
                    int sy = 0;
                    const int dySpine = min_dist_to_pair(y, kSpineY, sy);
                    const bool stealthFlank = (dySpine >= 5 && dySpine <= 7);
                    CellType topMat = mats().asphalt;
                    if (is_track_bridge(x, y) || is_track_curb(y)) {
                        topMat = mats().tread;
                    } else if (stealthFlank) {
                        topMat = mats().rubber_floor;
                    } else if (((x & 7) == 0) || ((y & 7) == 0)) {
                        topMat = mats().dirty_concrete;
                    }
                    put_bits(g, sm, x, y, 2, 7, kAllBits, topMat);
                }
            }
        }
    }

    for (int ti = 0; ti < 6; ++ti) {
        const int ty = kTrackY[ti];
        const bool acidPocket = ((plan.acidPitMask >> ti) & 1u) != 0u;
        for (int x = 0; x < kDim; ++x) {
            const int xm = x & 31;
            const bool inAcid = acidPocket && xm >= 20 && xm <= 28 &&
                                is_track_pit(x, ty);
            if (inAcid) {
                put_bits(g, sm, x, ty, 0, 7, kAllBits, mats().asphalt);
                put_cell(g, sm, x, ty - 1, 1, mats().asphalt);
                put_cell(g, sm, x, ty + 1, 1, mats().asphalt);
                put_cell(g, sm, x, ty - 1, 2, mats().asphalt);
                put_cell(g, sm, x, ty + 1, 2, mats().asphalt);
            } else if (acidPocket && (xm == 19 || xm == 29) &&
                       is_track_pit(x, ty)) {
                put_cell(g, sm, x, ty, 1, mats().asphalt);
                for (int wz = 0; wz <= 5; ++wz)
                    put_bits(g, sm, x, ty, 2, wz, kAllBits, mats().asphalt);
            }
            put_bits(g, sm, x, ty - 1, 3, 0, kEdgeY7, mats().pipe_metal);
            put_bits(g, sm, x, ty + 1, 3, 0, kEdgeY0, mats().pipe_metal);
            if (!inAcid && (x & 3) == 2 && is_track_pit(x, ty)) {
                put_bits(g, sm, x, ty, 2, 6, kWallX34, mats().rust);
            }
            if (!inAcid && (x & 3) == 0) {
                for (int sy = -1; sy <= 1; ++sy)
                    put_bits(g, sm, x, ty + sy, 2, 0, kAllBits, mats().wood);
            }
            if ((x & 7) == 5) {
                put_bits(g, sm, x, ty - 1, 3, 0, kEdgeY0, mats().dirty_concrete);
                put_bits(g, sm, x, ty + 1, 3, 0, kEdgeY7, mats().dirty_concrete);
            }
            if ((x & 31) == 16) {
                for (int z = 3; z <= 4; ++z) {
                    stamp_thin_wall(g, sm, x, ty - 2, z, 1, mats().brick);
                    stamp_thin_wall(g, sm, x, ty + 2, z, 1, mats().brick);
                }
            }
            if ((x & 31) == 12) {
                for (int wz = 0; wz < 4; ++wz) {
                    put_bits(g, sm, x, ty - 3, 3, wz, kEdgeY7, mats().dirty_concrete);
                    put_bits(g, sm, x + 1, ty - 3, 3, wz, kEdgeY7, mats().dirty_concrete);
                }
            }
        }
        for (int rx : {18, 26, 82, 90}) {
            for (int c = 0; c < 2; ++c) {
                const int x = rx + c;
                for (int sx = 0; sx < kSubDim; ++sx) {
                    const int h = c * 8 + sx;
                    std::uint64_t col = 0ull;
                    for (int sy = 0; sy < kSubDim; ++sy)
                        col |= std::uint64_t{1} << (sy * kSubDim + sx);
                    for (int th = 0; th <= h; ++th) {
                        put_bits(g, sm, x, ty, 1 + (th >> 3), th & 7, col,
                                 th == h ? mats().tread : mats().dirty_concrete);
                    }
                }
            }
        }
    }
}

void stamp_lift_bunkers(MacroGrid& g, SubField<CellType>& sm) {
    const int hw = kLiftHalf;
    const int inW = hw - 1;
    const CellType hubAccent[4] = {
        mats().ceramic_tile,
        mats().lino,
        mats().door_steel,
        mats().brick,
    };
    for (int ay : kSpineY) {
        for (int ax : kLiftX) {
            const int hubIdx = (ay >= 64 ? 2 : 0) + (ax >= 64 ? 1 : 0);
            const CellType accent = hubAccent[hubIdx & 3];
            for (int t = 0; t < kTierCount; ++t) {
                const int wz0 = kTierWalkZ[t];
                const int fz = wz0 - 1;
                const int ceilZ = wz0 + kRoomH;
                for (int dy = -inW; dy <= inW; ++dy) {
                    for (int dx = -inW; dx <= inW; ++dx) {
                        if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                            dy >= -kFastShaftR && dy <= kFastShaftR)
                            continue;
                        if (t == 1)
                            put_cell(g, sm, ax + dx, ay + dy, fz, mats().concrete);
                        put_bits(g, sm, ax + dx, ay + dy, fz, 7, kAllBits,
                                 mats().terrazzo);
                        put_cell(g, sm, ax + dx, ay + dy, ceilZ, mats().concrete);
                    }
                }
                for (int sy : {-hw, hw}) {
                    for (int sx : {-hw, hw}) {
                        for (int z = fz; z <= ceilZ; ++z)
                            put_cell(g, sm, ax + sx, ay + sy, z,
                                     (z >= wz0 && z <= wz0 + 2)
                                         ? accent
                                         : ((z & 3) == 0 ? mats().rust : mats().concrete));
                    }
                }
                for (int d = -inW; d <= inW; ++d) {
                    put_cell(g, sm, ax + hw, ay + d, fz, mats().concrete);
                    put_cell(g, sm, ax - hw, ay + d, fz, mats().concrete);
                    put_cell(g, sm, ax + d, ay + hw, fz, mats().concrete);
                    put_cell(g, sm, ax + d, ay - hw, fz, mats().concrete);
                    for (int z = wz0; z <= ceilZ; ++z) {
                        const bool isDoor = (d == 0) && (z == wz0 || z == wz0 + 1);
                        const bool isLintel = (d == 0) && (z == wz0 + 2);
                        const CellType wMat = z == ceilZ
                            ? mats().concrete
                            : (isLintel ? mats().door_hermetic
                                        : (z == wz0 + 1 && (d == -2 || d == 2)
                                               ? mats().glass
                                               : mats().brick));
                        if (!isDoor) {
                            stamp_thin_wall(g, sm, ax + hw, ay + d, z, 0, wMat);
                            stamp_thin_wall(g, sm, ax - hw, ay + d, z, 0, wMat);
                            stamp_thin_wall(g, sm, ax + d, ay + hw, z, 1, wMat);
                            stamp_thin_wall(g, sm, ax + d, ay - hw, z, 1, wMat);
                        }
                    }
                }
            }
            for (int d = hw + 1; d <= hw + 12; ++d) {
                put_bits(g, sm, ax + d, ay, 2, 7, kWallY34, accent);
                put_bits(g, sm, ax - d, ay, 2, 7, kWallY34, accent);
                put_bits(g, sm, ax, ay + d, 2, 7, kWallX34, accent);
                put_bits(g, sm, ax, ay - d, 2, 7, kWallX34, accent);
            }
            for (int ny : kNaveCenterY) {
                for (int dyA = -4; dyA <= 4; ++dyA) {
                    put_cell(g, sm, ax - 5, ny + dyA, kVaultTopZ - 2, accent);
                    put_cell(g, sm, ax + 5, ny + dyA, kVaultTopZ - 2, accent);
                }
            }
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                        dy >= -kFastShaftR && dy <= kFastShaftR)
                        continue;
                    stamp_gantry_cell(g, sm, ax + dx, ay + dy, kCrownWalkZ, true);
                }
            }
        }
    }
}

void stamp_repair_docks(MacroGrid& g, SubField<CellType>& sm,
                        const DepotPlan& plan) {
    for (const RepairDock& rd : kRepairDocks) {
        bool breach = false;
        for (int vi = 0; vi < 2; ++vi) {
            const int* sv = kS2Candidates[plan.s2Pick[vi]];
            if (sv[1] == rd.cy && sv[0] == rd.cx + 7) breach = true;
        }
        for (int t = 0; t < kTierCount; ++t) {
            const int wz0 = kTierWalkZ[t];
            const int fz = wz0 - 1;
            const int ceilZ = wz0 + kRoomH;
            const std::uint8_t role = t == 0 ? rd.roleLow : rd.roleHigh;
            const bool herm = (role == kRoleDispatchBunker);
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    if (t == 1)
                        put_cell(g, sm, rd.cx + dx, rd.cy + dy, fz,
                                 mats().dirty_concrete);
                    put_bits(g, sm, rd.cx + dx, rd.cy + dy, fz, 7, kAllBits,
                             herm ? mats().terrazzo : mats().slab_tan);
                    put_cell(g, sm, rd.cx + dx, rd.cy + dy, ceilZ,
                             mats().concrete);
                }
            }
            if (t == 1) {
                for (int d = -3; d <= 3; ++d) {
                    put_cell(g, sm, rd.cx + 4, rd.cy + d, fz,
                             mats().dirty_concrete);
                    put_cell(g, sm, rd.cx - 4, rd.cy + d, fz,
                             mats().dirty_concrete);
                    put_cell(g, sm, rd.cx + d, rd.cy + 4, fz,
                             mats().dirty_concrete);
                    put_cell(g, sm, rd.cx + d, rd.cy - 4, fz,
                             mats().dirty_concrete);
                }
            }
            for (int sy : {-4, 4}) {
                for (int sx : {-4, 4}) {
                    for (int z = fz; z <= ceilZ; ++z) {
                        const CellType colMat = (z >= wz0 && z <= wz0 + 2)
                            ? (herm ? mats().dirty_concrete : mats().brick)
                            : ((z & 3) == 0 ? mats().rust : mats().concrete);
                        put_cell(g, sm, rd.cx + sx, rd.cy + sy, z, colMat);
                    }
                }
            }
            for (int z = wz0; z <= ceilZ; ++z) {
                for (int d = -3; d <= 3; ++d) {
                    auto side = [&](int wx, int wy, int axis, bool doorSide,
                                    bool breachWall) {
                        if (doorSide && d == 0 && (z == wz0 || z == wz0 + 1))
                            return;
                        const bool rearBypass =
                            (!doorSide && !herm && t == 0 && !breachWall &&
                             d == 0 && (z == wz0 || z == wz0 + 1) &&
                             (wy == rd.cy + 4 || wy == rd.cy - 4));
                        if (rearBypass) {
                            const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
                            for (int wz = 0; wz < kSubDim; ++wz) {
                                const bool ventLip = (z == wz0 + 1 && wz >= 5);
                                const bool slit = (z == wz0 + 1 && (wz == 2 || wz == 3));
                                put_bits(g, sm, wx, wy, z, wz, pat,
                                         slit ? mats().glass
                                              : (ventLip ? mats().tin : mats().plaster));
                            }
                            return;
                        }
                        const CellType mat = z == ceilZ
                            ? mats().concrete
                            : (breachWall
                                   ? mats().rust
                                   : (doorSide && d == 0 && z == wz0 + 2
                                          ? (herm ? mats().door_hermetic
                                                  : mats().shop_shutter)
                                          : (z == wz0 + 1 && (d == -2 || d == 2)
                                                 ? mats().glass
                                                 : mats().brick)));
                        stamp_thin_wall(g, sm, wx, wy, z, axis, mat);
                    };
                    side(rd.cx + 4, rd.cy + d, 0, false,
                         breach && d >= -2 && d <= 2 && z <= 6);
                    side(rd.cx - 4, rd.cy + d, 0, false, false);
                    side(rd.cx + d, rd.cy + 4, 1, rd.doorDirY > 0, false);
                    side(rd.cx + d, rd.cy - 4, 1, rd.doorDirY < 0, false);
                }
            }
        }
    }
}

void stamp_switchback(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                      int walkLo, int flights, int deckZ, int deckX0,
                      CellType landMat) {
    for (int f = 0; f < flights; ++f) {
        const int wz = walkLo + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);
        for (int dy = 0; dy < 3; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kAllBits,
                         landMat);
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kAllBits,
                         mats().tread);
            }
        }
        const int laneY = goPosX ? y0 : (y0 + 2);
        for (int t = 0; t < 32; ++t) {
            const int topH = wz * kSubDim + kStepH[t];
            if (topH >= kCrownWalkZ * kSubDim) continue;
            const int cs = t >> 3;
            const int inC = t & 7;
            const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
            const int sx = goPosX ? inC : (7 - inC);
            std::uint64_t colMask = 0ull;
            for (int sy = 0; sy < kSubDim; ++sy)
                colMask |= std::uint64_t{1} << (sy * kSubDim + sx);
            for (int th = topH - 2; th <= topH; ++th) {
                if (th < 2 * kSubDim) continue;
                put_bits(g, sm, fx, laneY, wrap_macro(th >> 3), th & 7,
                         colMask,
                         th == topH ? mats().tread : mats().rust);
            }
        }
    }
    for (int dy = 0; dy < 3; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, deckX0 + dx, y0 + dy, deckZ, 6, kAllBits,
                     mats().rust);
            put_bits(g, sm, deckX0 + dx, y0 + dy, deckZ, 7, kAllBits,
                     mats().tread);
        }
    }
}

void stamp_overhead_cranes_and_shafts(MacroGrid& g, SubField<CellType>& sm,
                                      const DepotPlan& plan) {
    const int wz1 = kTierWalkZ[1];

    for (int ci = 0; ci < 4; ++ci) {
        const int cx = kCraneX[ci];
        for (int y = 0; y < kDim; ++y) {
            int sy = 0;
            if (min_dist_to_pair(y, kSpineY, sy) <= 4) {
                stamp_gantry_cell(g, sm, cx, y, wz1, true);
                continue;
            }
            stamp_gantry_cell(g, sm, cx - 1, y, wz1, (y & 3) == 0);
            stamp_gantry_cell(g, sm, cx, y, wz1, true);
            stamp_gantry_cell(g, sm, cx + 1, y, wz1, (y & 3) == 0);
            int syw = 0;
            const int dyNave = min_dist_to_pair(y, kNaveCenterY, syw);
            const bool walkGap = (dyNave >= 9) && (dyNave <= 11);
            if ((y & 7) != 0 && !walkGap) {
                stamp_rail(g, sm, cx - 1, y, wz1, kEdgeX0, kRailPostsX0);
                stamp_rail(g, sm, cx + 1, y, wz1, kEdgeX7, kRailPostsX7);
            }
            put_bits(g, sm, cx - 1, y, 16, 0, kAllBits, mats().rust);
            put_bits(g, sm, cx + 1, y, 16, 0, kAllBits, mats().rust);
            if ((y & 7) == 0) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, cx - 1, y, 14, wz, kConduit2x2, mats().rust);
                    put_bits(g, sm, cx - 1, y, 15, wz, kConduit2x2, mats().rust);
                    put_bits(g, sm, cx + 1, y, 14, wz, kConduit2x2, mats().rust);
                    put_bits(g, sm, cx + 1, y, 15, wz, kConduit2x2, mats().rust);
                }
            }
        }

        for (int ny : kNaveCenterY) {
            for (int wy : {ny - 10, ny + 10}) {
                for (int z = 3; z < wz1; ++z) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        put_bits(g, sm, cx - 1, wy, z, wz, kConduit2x2,
                                 mats().rust);
                        put_bits(g, sm, cx + 1, wy, z, wz, kConduit2x2,
                                 mats().rust);
                    }
                }
            }
        }

        for (int ti = 0; ti < 6; ++ti) {
            const int ty = kTrackY[ti];
            const bool dropped =
                (ci == 0 || ci == 2) && (((plan.droppedLoadMask >> ti) & 1) != 0);
            if (dropped) {
                for (int wz = 0; wz < 4; ++wz) {
                    put_bits(g, sm, cx, ty - 2, 3, wz, kCargoBlock, mats().rust);
                }
                continue;
            }
            for (int z = 11; z <= 12; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, cx, ty, z, wz, kThinBracket, mats().rust);
            }
        }
    }

    for (int ny : kNaveCenterY) {
        for (int wy : {ny - 10, ny + 10}) {
            for (int x = 0; x < kDim; ++x)
                stamp_gantry_cell(g, sm, x, wy, wz1, (x & 7) == 0);
        }
        for (int x = 0; x < kDim; ++x) {
            const bool hatch = ((x & 15) == 8);
            if (hatch) {
                put_bits(g, sm, x, ny, kCrownWalkZ - 1, 7, kAllBits, mats().tin);
            } else {
                stamp_gantry_cell(g, sm, x, ny, kCrownWalkZ, (x & 3) == 0);
            }
            stamp_gantry_cell(g, sm, x, ny - 1, kCrownWalkZ, (x & 7) == 0);
            stamp_gantry_cell(g, sm, x, ny + 1, kCrownWalkZ, (x & 7) == 0);
            if ((x & 7) != 0) {
                stamp_rail(g, sm, x, ny - 1, kCrownWalkZ, kEdgeY0, kRailPostsY0);
                stamp_rail(g, sm, x, ny + 1, kCrownWalkZ, kEdgeY7, kRailPostsY7);
            }
            if ((x & 15) == 0) {
                stamp_pendant(g, sm, x, ny - 10, 17, 22);
                stamp_pendant(g, sm, x, ny + 10, 17, 22);
            }
            if ((x & 15) == 4) {
                stamp_pendant(g, sm, x, ny, 8, 12);
            }
        }
    }

    for (int ny : kNaveCenterY) {
        for (int ci = 0; ci < 4; ++ci) {
            stamp_switchback(g, sm, kCraneX[ci] + 3, ny - 13, kTierWalkZ[0], 5,
                             kTierWalkZ[1] - 1, kCraneX[ci] + 9,
                             mats().dirty_concrete);
        }
    }

    for (int ax : kLiftX) {
        for (int y = 0; y < kDim; ++y) {
            int sy = 0;
            if (min_dist_to_pair(y, kSpineY, sy) <= kLiftHalf) continue;
            stamp_gantry_cell(g, sm, ax, y, wz1, true);
            stamp_gantry_cell(g, sm, ax, y, kCrownWalkZ, true);
            stamp_rail(g, sm, ax, y, wz1, kEdgeX0 | kEdgeX7,
                       kRailPostsX0 | kRailPostsX7);
            stamp_rail(g, sm, ax, y, kCrownWalkZ, kEdgeX0 | kEdgeX7,
                       kRailPostsX0 | kRailPostsX7);
        }
    }

    for (int ay : kSpineY) {
        for (int x = 0; x < kDim; ++x) {
            int sx = 0;
            const int dx = min_dist_to_pair(x, kLiftX, sx);
            if (dx <= kLiftHalf || dx > 14) continue;
            const bool inStair = (sx >= 6 && sx <= 11);
            if (!inStair) {
                stamp_gantry_cell(g, sm, x, ay, wz1, true);
                stamp_gantry_cell(g, sm, x, ay + 1, wz1, true);
            } else {
                stamp_gantry_cell(g, sm, x, ay - 2, wz1, true);
            }
        }
    }
}

void stamp_sanitary_blocks(MacroGrid& g, SubField<CellType>& sm) {
    for (int ny : kNaveCenterY) {
        const int y0 = ny - 8;
        for (int z = 3; z <= 5; ++z) {
            for (int d = 0; d < 5; ++d) {
                const int x = 50 + d;
                if (!(d == 2 && z <= 4))
                    stamp_thin_wall(g, sm, x, y0, z, 1, mats().brick);
                stamp_thin_wall(g, sm, x, y0 + 4, z, 1, mats().brick);
            }
            for (int d = 1; d < 4; ++d) {
                stamp_thin_wall(g, sm, 50, y0 + d, z, 0, mats().brick);
                stamp_thin_wall(g, sm, 54, y0 + d, z, 0, mats().brick);
            }
        }
        for (int dy2 = 0; dy2 < 5; ++dy2)
            for (int dx2 = 0; dx2 < 5; ++dx2)
                put_cell(g, sm, 50 + dx2, y0 + dy2, 6, mats().concrete);
    }
}

void stamp_vertical_stairs(MacroGrid& g, SubField<CellType>& sm) {
    for (int ay : kSpineY) {
        for (int ax : kLiftX) {
            stamp_switchback(g, sm, ax + 6, ay - 1, kTierWalkZ[0], 5,
                             kTierWalkZ[1] - 1, ax + 12,
                             mats().dirty_concrete);
            stamp_switchback(g, sm, ax - 12, ay - 1, kTierWalkZ[1], 4,
                             kCrownWalkZ - 1, ax - 12, mats().rust);
        }
    }
}

void stamp_railcars(MacroGrid& g, SubField<CellType>& sm,
                    const DepotPlan& plan) {
    int skipped = 0;
    for (int ri = 0; ri < 12; ++ri) {
        const RailcarSpec& rc = kRailcars[ri];
        if (skipped < 4 &&
            (hash_u32(plan.railVar ^
                      (0x51u * static_cast<std::uint32_t>(ri))) & 1u) != 0u) {
            ++skipped;
            continue;
        }
        const int lenShift =
            static_cast<int>(hash_u32(plan.railVar ^
                                      (0x9Du * static_cast<std::uint32_t>(ri))) %
                             3u) - 1;
        const int len = rc.len + 2 * lenShift;
        const bool isTilted =
            rc.tilted ^ (((plan.tiltFlipMask >> ri) & 1u) != 0u);
        const int y0 = rc.trackY - 1;
        const int y1 = rc.trackY + 1;
        for (int du = 0; du < len; ++du) {
            const int x = rc.x0 + du;
            const bool endWall = (du == 0 || du == len - 1);
            const bool sideDoor = (du == len / 2 || du == len / 2 - 1);
            const int tiltShift = (isTilted && du >= len / 2) ? 1 : 0;

            for (int y = y0; y <= y1; ++y) {
                put_bits(g, sm, x, y, 3, 2 + tiltShift, kAllBits, mats().rust);
                put_bits(g, sm, x, y, 3, 3 + tiltShift, kAllBits, mats().tread);
                put_bits(g, sm, x, y, 6, 4 + tiltShift, kAllBits, mats().tin);
                put_bits(g, sm, x, y, 6, 5 + tiltShift, kAllBits, mats().tread);
            }

            if (endWall) {
                for (int z = 4; z <= 5; ++z) {
                    stamp_thin_wall(g, sm, x, y0, z, 0, mats().factory_wall);
                    stamp_thin_wall(g, sm, x, y1, z, 0, mats().factory_wall);
                }
            } else {
                for (int z = 4; z <= 5; ++z) {
                    if (!sideDoor) {
                        const CellType smat = (z == 5 && (du & 1) == 0)
                            ? mats().glass
                            : mats().factory_wall;
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            put_bits(g, sm, x, y0, z, wz, kEdgeY0, smat);
                            put_bits(g, sm, x, y1, z, wz, kEdgeY7, smat);
                        }
                    } else if (z == 5) {
                        for (int wz = 5; wz < kSubDim; ++wz) {
                            put_bits(g, sm, x, y0, z, wz, kEdgeY0,
                                     mats().shop_shutter);
                            put_bits(g, sm, x, y1, z, wz, kEdgeY7,
                                     mats().shop_shutter);
                        }
                    }
                }
            }
        }
    }
}

void stamp_secrets(MacroGrid& g, SubField<CellType>& sm,
                   const DepotPlan& plan) {
    for (int si = 0; si < 2; ++si) {
        const SecretNiche& sn = kS1Candidates[plan.s1Pick[si]];
        const int frontY = sn.cy + sn.openDirY * 4;
        const std::uint64_t faceBits = sn.openDirY > 0 ? kEdgeY7 : kEdgeY0;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int z = 3; z <= 5; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const bool eyeSlit = (z == 4 && dx == 0 && (wz == 2 || wz == 3));
                    const bool ventGlass = (z == 5 && dx == 0 && wz == 5);
                    const bool ventBar = (z == 5 && dx == 0 && wz >= 6);
                    const CellType mat = (eyeSlit || ventGlass)
                        ? mats().glass
                        : (ventBar ? mats().tread
                                   : (dx == 0 ? mats().plaster
                                              : mats().brick));
                    put_bits(g, sm, sn.cx + dx, frontY, z, wz, faceBits, mat);
                }
            }
        }
        for (int wz = 0; wz < 3; ++wz) {
            put_bits(g, sm, sn.cx - 1, frontY + sn.openDirY, 3, wz,
                     0x0000000000000003ull, mats().pipe_metal);
        }
    }

    for (int vi = 0; vi < 2; ++vi) {
        const int cx = kS2Candidates[plan.s2Pick[vi]][0];
        const int cy = kS2Candidates[plan.s2Pick[vi]][1];
        for (int s : {-4, 4}) {
            for (int dx = -2; dx <= 2; ++dx) {
                for (int z = 3; z <= 5; ++z) {
                    const CellType mat = z <= 4
                        ? ((dx == 0) ? mats().rust : mats().tin)
                        : mats().dirty_concrete;
                    stamp_thin_wall(g, sm, cx + dx, cy + s, z, 1, mat);
                }
            }
        }
    }
}

void fill_liquid_layers(World& world, int x, int y, int z, int szLo, int szHi,
                        CellType mat) {
    const SubMask& m =
        world.grid().mask(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    for (int sz = szLo; sz <= szHi; ++sz)
        for (int i = 0; i < 64; ++i)
            if (((m.words[sz] >> i) & 1ull) == 0ull)
                put_atom(world, x, y, z, i & 7, i >> 3, sz, mat);
}

void fill_declared_for_role(std::uint8_t role,
                            std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kRoleLiftBunker:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 12;
            break;
        case kRoleDispatchBunker:
            decl[kVerbShelter] = 16;
            decl[kVerbSocial] = 12;
            decl[kVerbStore] = 14;
            break;
        case kRoleRepairDock:
            decl[kVerbStore] = 22;
            decl[kVerbDrink] = 10;
            break;
        case kRoleFuelPumpRoom:
            decl[kVerbStore] = 18;
            break;
        default:
            decl[kVerbStore] = 16;
            decl[kVerbDrink] = 12;
            break;
    }
}

bool role_is_hermetic(std::uint8_t role) {
    return role == kRoleLiftBunker || role == kRoleDispatchBunker;
}

template <class DpRoomFn>
void dp_room_plan(int number, std::uint32_t seed, DpRoomFn&& room) {
    std::int16_t decl[kVerbCount] = {};

    for (int ay : kSpineY) {
        for (int ax : kLiftX) {
            for (int t = 0; t < kTierCount; ++t) {
                fill_declared_for_role(kRoleLiftBunker, decl);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kTierWalkZ[t]);
                const RoomBox ring[4] = {
                    RoomBox{w8(ax - 3), w8(ay - 3), z0, 7u, 2u, kRoomH},
                    RoomBox{w8(ax - 3), w8(ay + 2), z0, 7u, 2u, kRoomH},
                    RoomBox{w8(ax - 3), w8(ay - 1), z0, 2u, 3u, kRoomH},
                    RoomBox{w8(ax + 2), w8(ay - 1), z0, 2u, 3u, kRoomH},
                };
                room(ring, 4, kRoomTagHermetic, decl);
            }
        }
    }

    for (const RepairDock& rd : kRepairDocks) {
        for (int t = 0; t < kTierCount; ++t) {
            const std::uint8_t role = t == 0 ? rd.roleLow : rd.roleHigh;
            fill_declared_for_role(role, decl);
            const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[t]);
            const RoomBox box{w8(rd.cx - 3), w8(rd.cy - 3), z0, 7u, 7u, kRoomH};
            room(&box, 1, role_is_hermetic(role) ? kRoomTagHermetic : 0u, decl);
        }
    }

    const DepotPlan plan = build_depot_plan(seed, number);

    for (int ny : kNaveCenterY) {
        for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
        decl[kVerbToilet] = 20;
        const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[0]);
        const RoomBox sanBox{w8(51), w8(ny - 7), z0, 3u, 3u,
                             kRoomH};
        room(&sanBox, 1, 0u, decl);
    }

    for (int ty : kTrackY) {
        for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
        decl[kVerbStore] = 8;
        const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[0]);
        const RoomBox pitBox{0u, w8(ty - 1), z0, kMacroDim, 3u,
                             kRoomH};
        room(&pitBox, 1, 0u, decl);
    }

    for (int ny : kNaveCenterY) {
        for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
        decl[kVerbStore] = 10;
        decl[kVerbDrink] = 8;
        decl[kVerbSocial] = 10;
        const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[0]);
        const RoomBox naveBoxes[4] = {
            RoomBox{0u, w8(ny - 13), z0, 50u, 11u, kRoomH},
            RoomBox{55u, w8(ny - 13), z0, 73u, 11u, kRoomH},
            RoomBox{50u, w8(ny - 13), z0, 5u, 5u, kRoomH},
            RoomBox{0u, w8(ny + 3), z0, kMacroDim, 11u, kRoomH},
        };
        room(naveBoxes, 4, 0u, decl);
    }

    for (int si = 0; si < 2; ++si) {
        const SecretNiche& sn = kS1Candidates[plan.s1Pick[si]];
        for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
        decl[kVerbStore] = 24;
        const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[0]);
        const RoomBox s1Box{w8(sn.cx - 1),
                            w8(sn.openDirY > 0 ? sn.cy - 1 : sn.cy - 4),
                            z0, 3u, 6u, kRoomH};
        room(&s1Box, 1, 0u, decl);
    }

    for (int vi = 0; vi < 2; ++vi) {
        const int* sv = kS2Candidates[plan.s2Pick[vi]];
        for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
        decl[kVerbStore] = 20;
        const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[0]);
        const RoomBox s2Box{w8(sv[0] - 2), w8(sv[1] - 4), z0, 5u, 9u,
                            kRoomH};
        room(&s2Box, 1, 0u, decl);
    }
}

inline constexpr GravityFrame kDpFrame = regime_frame(kDepotGravity);
inline constexpr int kDpAtomDim = kMacroDim * kSubDim;
inline constexpr int kDpSupportPatch = 4;
inline constexpr int kDpSupportSolid = 12;
inline constexpr int kDpResidentWidth = 4;
inline constexpr int kDpResidentHeight = 8;
inline constexpr int kDpMobWidthMax = 8;
inline constexpr int kDpMobWidthMin = 4;
inline constexpr int kDpMobHeightMin = 4;
inline constexpr int kDpMobRiseCap = 16;
inline constexpr int kDpMobLiftClear = 8;
inline constexpr int kDpMobLattice = 2;
inline constexpr int kDpResidentSpacing = 5;
inline constexpr int kDpMobSpacing = 12;
inline constexpr int kDpMobLevels[3] = {kTierWalkZ[0], kTierWalkZ[1],
                                        kCrownWalkZ};
inline constexpr int kDpSpotOffsets[5][2] = {
    {4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2},
};

struct DpCell {
    std::uint8_t x, y, z;
};

struct DpSpot {
    Place at;
    std::uint16_t fit = 0;
};

struct DpView {
    const MacroGrid& g;
    const SubField<CellType>* mat;
};

std::size_t dp_atom_index(int a, int b, int h, int& bit) {
    int p[3];
    p[kDpFrame.tanA] = wrapi(a, kDpAtomDim);
    p[kDpFrame.tanB] = wrapi(b, kDpAtomDim);
    p[kDpFrame.axis] = wrapi(h, kDpAtomDim);
    bit = sub_bit(p[0] % kSubDim, p[1] % kSubDim, p[2] % kSubDim);
    return macro_index(p[0] / kSubDim, p[1] / kSubDim, p[2] / kSubDim);
}

bool dp_atom_solid(const DpView& v, int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = dp_atom_index(a, b, h, bit);
    return v.g.masks()[ci].test(bit);
}

bool dp_atom_clear(const DpView& v, int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = dp_atom_index(a, b, h, bit);
    const SubMask& m = v.g.masks()[ci];
    if (m.test(bit)) return false;
    if (v.mat != nullptr)
        if (const CellType* page = v.mat->page(ci)) return page[bit] == kCellAir;
    return !m.empty() || !material_is_medium(v.g.types()[ci]);
}

Place dp_spawn_place(int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = dp_atom_index(a, b, h, bit);
    return place_of_index(ci, bit);
}

bool dp_slab_free(const DpView& v, int a, int b, int h, int w) {
    for (int db = -w / 2; db <= w / 2; ++db)
        for (int da = -w / 2; da <= w / 2; ++da)
            if (!dp_atom_clear(v, a + da, b + db, h)) return false;
    return true;
}

int dp_rise(const DpView& v, int a, int b, int h, int w, int cap) {
    int k = 0;
    while (k < cap && dp_slab_free(v, a, b, h + k * kDpFrame.upSign, w)) ++k;
    return k;
}

bool dp_supported(const DpView& v, int a, int b, int h) {
    const int under = h - kDpFrame.upSign;
    for (int ob = -kDpSupportPatch / 2; ob < 0; ++ob)
        for (int oa = -kDpSupportPatch / 2; oa < 0; ++oa) {
            int solid = 0;
            for (int db = 0; db < kDpSupportPatch; ++db)
                for (int da = 0; da < kDpSupportPatch; ++da)
                    if (dp_atom_solid(v, a + oa + da, b + ob + db, under)) ++solid;
            if (solid < kDpSupportSolid) return false;
        }
    return true;
}

bool dp_foot(const DpView& v, int a, int b, int cellH, int& h) {
    const int h0 = cellH * kSubDim + (kDpFrame.upSign > 0 ? 0 : kSubDim - 1);
    for (int k = 0; k < kSubDim; ++k) {
        h = h0 + k * kDpFrame.upSign;
        if (dp_atom_clear(v, a, b, h) &&
            dp_atom_solid(v, a, b, h - kDpFrame.upSign))
            return true;
    }
    return false;
}

std::uint16_t dp_mob_fit(const DpView& v, int a, int b, int h) {
    std::uint16_t fit = 0;
    int area = 0;
    for (int w = kDpMobWidthMax; w >= kDpMobWidthMin; w -= 2) {
        const int r = dp_rise(v, a, b, h, w, kDpMobRiseCap);
        if (r >= kDpMobHeightMin && w * r > area) {
            area = w * r;
            fit = spawn_fit(w, r);
        }
        if (r == kDpMobRiseCap) break;
    }
    return fit;
}

bool dp_spot(const DpView& v, const DpCell& c, SpawnWho who, DpSpot& out) {
    for (const auto& o : kDpSpotOffsets) {
        const int a = c.x * kSubDim + o[0];
        const int b = c.y * kSubDim + o[1];
        int h = 0;
        if (!dp_foot(v, a, b, c.z, h) || !dp_supported(v, a, b, h)) continue;
        std::uint16_t fit = 0;
        if (who == SpawnWho::Mob) {
            fit = dp_mob_fit(v, a, b, h);
            if (fit == 0) continue;
        } else if (dp_rise(v, a, b, h, kDpResidentWidth, kDpResidentHeight) <
                   kDpResidentHeight) {
            continue;
        }
        out = DpSpot{dp_spawn_place(a, b, h), fit};
        return true;
    }
    return false;
}

int dp_dist2(const DpCell& p, const DpCell& q) {
    const int dx = wrap_delta(p.x, q.x, kDim);
    const int dy = wrap_delta(p.y, q.y, kDim);
    const int dz = wrap_delta(p.z, q.z, kDim);
    return dx * dx + dy * dy + dz * dz;
}

std::uint32_t dp_spread(const DpView& v, const std::vector<DpCell>& cells,
                        int spacing, std::uint32_t start, SpawnWho who,
                        SpawnPoints& out) {
    const std::size_t n = cells.size();
    if (n == 0) return 0u;
    std::vector<int> d2(n, std::numeric_limits<int>::max());
    std::uint32_t placed = 0u;
    for (;;) {
        std::size_t best = n;
        int bestD = -1;
        for (std::size_t k = 0; k < n; ++k) {
            const std::size_t i = (start + k) % n;
            if (d2[i] > bestD) {
                bestD = d2[i];
                best = i;
            }
        }
        if (best == n || bestD < spacing * spacing) break;
        DpSpot s;
        if (!dp_spot(v, cells[best], who, s)) {
            d2[best] = -1;
            continue;
        }
        if (!spawn_point(out, s.at, who, s.fit)) break;
        ++placed;
        for (std::size_t i = 0; i < n; ++i)
            if (d2[i] > 0) d2[i] = std::min(d2[i], dp_dist2(cells[i], cells[best]));
        d2[best] = -1;
    }
    return placed;
}

std::size_t dp_room_bit(int x, int y, int z) {
    return macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
}

bool dp_near_lift(int x, int y) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ca = 0, cb = 0;
        fast_hub_cell(hub, ca, cb);
        if (std::abs(wrap_delta(ca, x, kDim)) < kDpMobLiftClear + kFastShaftR &&
            std::abs(wrap_delta(cb, y, kDim)) < kDpMobLiftClear + kFastShaftR)
            return true;
    }
    return false;
}

}

void depot_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kDepotGravity;
}

void depot_apply_rules(World& world, int number, std::uint32_t seed) {
    const DepotPlan plan = build_depot_plan(seed, number);
    const CellType cWater = mats().water;
    const CellType cFuel = mats().fuel;
    const CellType cAcid = mats().acid;

    for (int ti = 0; ti < 6; ++ti) {
        const int ty = kTrackY[ti];
        const bool acidPocket = ((plan.acidPitMask >> ti) & 1u) != 0u;
        for (int x = 0; x < kDim; ++x) {
            if (!is_track_pit(x, ty)) continue;
            const int xm = x & 31;
            if (acidPocket && (xm == 19 || xm == 29)) continue;
            if (acidPocket && xm >= 20 && xm <= 28) {
                fill_liquid_layers(world, x, ty, 1, 0, 7, cAcid);
                fill_liquid_layers(world, x, ty, 2, 0, 4, cAcid);
                continue;
            }
            fill_liquid_layers(world, x, ty, 1, 0, 7, cWater);
            fill_liquid_layers(world, x, ty, 2, 0, 2, cWater);
            fill_liquid_layers(world, x, ty, 2, 3, 4, cFuel);
        }
    }
}

void generate_depot_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    for (int z = 0; z < kDim; ++z)
        for (int y = 0; y < kDim; ++y)
            for (int x = 0; x < kDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const DepotPlan plan = build_depot_plan(seed, number);
    sm.reserve_pages(240000);
    stamp_solid_shell(g, sm, plan);
    stamp_lift_bunkers(g, sm);
    stamp_repair_docks(g, sm, plan);
    stamp_overhead_cranes_and_shafts(g, sm, plan);
    stamp_sanitary_blocks(g, sm);
    stamp_vertical_stairs(g, sm);
    stamp_railcars(g, sm, plan);
    stamp_secrets(g, sm, plan);
}

std::uint32_t depot_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    const SubMask leafX = wall_section(0);
    const SubMask leafY = wall_section(1);
    std::uint32_t n = 0u;

    for (int ay : kSpineY) {
        for (int ax : kLiftX) {
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kTierWalkZ[t]);
                out.push_back(Doorway{w8(ax + kLiftHalf), w8(ay), cz, 2u, 0u, leafX});
                out.push_back(Doorway{w8(ax - kLiftHalf), w8(ay), cz, 2u, 0u, leafX});
                out.push_back(Doorway{w8(ax), w8(ay + kLiftHalf), cz, 2u, 1u, leafY});
                out.push_back(Doorway{w8(ax), w8(ay - kLiftHalf), cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (const RepairDock& rd : kRepairDocks) {
        for (int t = 0; t < kTierCount; ++t) {
            const std::uint8_t cz = static_cast<std::uint8_t>(kTierWalkZ[t]);
            out.push_back(Doorway{w8(rd.cx), w8(rd.cy + rd.doorDirY * 4), cz,
                                  2u, 1u, leafY});
            ++n;
        }
    }
    return n;
}

std::uint32_t depot_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t n = 0u;
    dp_room_plan(number, seed,
                 [&](const RoomBox* boxes, int count, std::uint16_t tag,
                     const std::int16_t* decl) {
                     const std::uint16_t owner =
                         floor_room_owner(seed, number, n, tag);
                     if (room_declare(out, boxes, count, tag, owner, decl) !=
                         kNoRoom)
                         ++n;
                 });
    return n;
}

std::uint32_t depot_points(const World& world, int number, std::uint32_t seed,
                           SpawnPoints& out) {
    const DpView v{world.grid(),
                   world.subfields().find<CellType>(kSubMaterialName)};
    std::vector<std::uint64_t> roomCells(kMacroCells / 64u, 0u);
    std::vector<DpCell> cells;
    std::uint32_t residents = 0u;
    std::uint32_t room = 0u;
    dp_room_plan(number, seed,
                 [&](const RoomBox* boxes, int count, std::uint16_t,
                     const std::int16_t*) {
                     cells.clear();
                     for (int i = 0; i < count; ++i) {
                         const RoomBox& b = boxes[i];
                         for (int dy = 0; dy < b.sy; ++dy)
                             for (int dx = 0; dx < b.sx; ++dx) {
                                 cells.push_back(DpCell{w8(b.x + dx), w8(b.y + dy), b.z});
                                 for (int dz = 0; dz < b.sz; ++dz) {
                                     const std::size_t bit =
                                         dp_room_bit(b.x + dx, b.y + dy, b.z + dz);
                                     roomCells[bit / 64u] |= std::uint64_t{1} << (bit % 64u);
                                 }
                             }
                     }
                     residents += dp_spread(
                         v, cells, kDpResidentSpacing,
                         hash3(static_cast<std::uint32_t>(number), seed, room++),
                         SpawnWho::Resident, out);
                 });

    cells.clear();
    for (int z : kDpMobLevels)
        for (int y = 0; y < kDim; y += kDpMobLattice)
            for (int x = 0; x < kDim; x += kDpMobLattice) {
                const std::size_t bit = dp_room_bit(x, y, z);
                if (((roomCells[bit / 64u] >> (bit % 64u)) & 1u) != 0u) continue;
                if (dp_near_lift(x, y)) continue;
                int h = 0;
                if (!dp_foot(v, x * kSubDim + kSubDim / 2, y * kSubDim + kSubDim / 2,
                             z, h))
                    continue;
                cells.push_back(DpCell{w8(x), w8(y), w8(z)});
            }
    const std::uint32_t mobs = dp_spread(
        v, cells, kDpMobSpacing,
        hash3(static_cast<std::uint32_t>(number), seed, 0x6D6F62u),
        SpawnWho::Mob, out);
    std::printf("[depot] точки воплощения: жителей %u, мобов %u\n", residents,
                mobs);
    return residents + mobs;
}

}
