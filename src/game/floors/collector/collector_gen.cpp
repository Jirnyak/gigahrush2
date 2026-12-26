#include "game/floors/collector/collector.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/lattice.h"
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
#include <vector>

namespace giga::game {

namespace {

struct CollectorMats {
    CellType acid;
    CellType asbestos_slate;
    CellType asphalt;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType door_steel;
    CellType fuel;
    CellType glass;
    CellType lino;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType plastic;
    CellType rubber;
    CellType rubber_floor;
    CellType rubble;
    CellType rust;
    CellType slab_tan;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
};

const CollectorMats& mats() {
    static const CollectorMats m{
        material_row("acid"),
        material_row("asbestos_slate"),
        material_row("asphalt"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("door_steel"),
        material_row("fuel"),
        material_row("glass"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("plastic"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("rubble"),
        material_row("rust"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr int kTierCount = 2;
inline constexpr int kTierWalkZ[kTierCount] = {3, 13};
inline constexpr int kRoomH = 3;
inline constexpr int kVaultTopZ = 27;
inline constexpr int kLiftHalf = 4;

inline constexpr int kMainAxis[2] = {48, 112};
inline constexpr int kLiftAxis[2] = {16, 80};
inline constexpr int kMainHalfW = 6;
inline constexpr int kRotundaR = 10;
inline constexpr int kDrawSpanY = 72;

inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kGrateBars = 0xFF81A58181A581FFull;
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kPipeBandLo = 0x0000000000000303ull;
inline constexpr std::uint64_t kPipeBandHi = 0xC0C0000000000000ull;
inline constexpr std::uint64_t kFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kDiagMain = 0xC0E070381C0E0703ull;
inline constexpr std::uint64_t kDiagAnti = 0x03070E1C3870E0C0ull;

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

struct SuspendedVat {
    int cx;
    int cy;
    bool baseAcid;
};

inline constexpr SuspendedVat kSuspendedVats[8] = {
    {48,  30, true},
    {48,  66, false},
    {112, 30, false},
    {112, 66, true},
    {30,  48, false},
    {66,  48, true},
    {94, 112, true},
    {30, 112, false},
};

struct AcidDeadEnd {
    int cx;
    int cy;
};

inline constexpr AcidDeadEnd kAcidDeadEnds[4] = {
    {38,  38},
    {122, 38},
    {38,  122},
    {122, 122},
};

struct S1Alcove {
    int cx;
    int cy;
    int openDirX;
};

inline constexpr S1Alcove kS1Alcoves[4] = {
    {22, 28, -1},
    {86, 92, -1},
    {22, 92, -1},
    {86, 28, -1},
};

struct S2Shortcut {
    int cx;
    int cy;
    int axis;
};

inline constexpr S2Shortcut kS2Candidates[4] = {
    {32, 16, 0},
    {96, 80, 0},
    {16, 32, 1},
    {80, 96, 1},
};

struct CanalBridge {
    int cx;
    int cy;
    int spanAxis;
};

inline constexpr CanalBridge kRotundaBridges[4] = {
    {48, 32, 0},
    {48, 64, 0},
    {32, 48, 1},
    {64, 48, 1},
};

struct SideChamber {
    int cx;
    int cy;
    int doorDirX;
    int doorDirY;
    std::uint8_t role;
};

enum : std::uint8_t {
    kRoleLiftCaisson = 0,
    kRoleHermeticAirlock = 1,
    kRoleSluiceDispatch = 2,
    kRolePumpStation = 3,
    kRolePlumberWorkshop = 4,
    kRoleFilterStation = 5,
};

inline constexpr SideChamber kSideChambers[8] = {
    {36,  57,  0, -1, kRolePumpStation},
    {60,  39,  0, +1, kRolePlumberWorkshop},
    {100, 57,  0, -1, kRoleSluiceDispatch},
    {124, 39,  0, +1, kRoleFilterStation},
    {36, 121,  0, -1, kRoleHermeticAirlock},
    {60, 103,  0, +1, kRolePlumberWorkshop},
    {100,121,  0, -1, kRolePumpStation},
    {124,103,  0, +1, kRoleSluiceDispatch},
};

struct CollectorPlan {
    std::uint32_t salt = 0;
    int qTheme[4] = {0, 1, 2, 3};
    int s1Pick[2] = {0, 1};
    int s2Pick[2] = {0, 1};
    int crackedVat = 0;
    std::uint8_t vatFlipMask = 0;
    std::uint8_t sumpFuelMask = 0;
    std::uint8_t rotDiagMask = 0;
    int driftFlood = 0;
    int collapsedBridge = 0;
    bool driftWater = false;
    bool driftDeep = false;
};

CollectorPlan build_collector_plan(std::uint32_t seed, int number) {
    CollectorPlan p{};
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0xC011EC70u);
    if (p.salt == 0u) p.salt = 0xC011EC70u;
    for (int i = 3; i > 0; --i) {
        const int j = static_cast<int>(
            hash_u32(p.salt ^ static_cast<std::uint32_t>(i * 73)) %
            static_cast<std::uint32_t>(i + 1));
        std::swap(p.qTheme[i], p.qTheme[j]);
    }
    const int p0 = static_cast<int>(p.salt & 3u);
    const int p1 = (p0 + 1 + static_cast<int>((p.salt >> 2) % 3u)) & 3;
    p.s2Pick[0] = p0;
    p.s2Pick[1] = p1;
    p.s1Pick[0] = static_cast<int>((p.salt >> 4) & 3u);
    p.s1Pick[1] = (p.s1Pick[0] + 1 + static_cast<int>((p.salt >> 6) % 3u)) & 3;
    p.crackedVat = static_cast<int>((p.salt >> 5) & 7u);
    p.vatFlipMask = static_cast<std::uint8_t>((p.salt >> 8) & 0xFFu);
    p.sumpFuelMask = static_cast<std::uint8_t>((p.salt >> 16) & 0x0Fu);
    p.rotDiagMask = static_cast<std::uint8_t>((p.salt >> 20) & 0x0Fu);
    p.driftFlood = static_cast<int>((p.salt >> 24) & 3u);
    p.collapsedBridge = static_cast<int>((p.salt >> 27) & 3u);
    p.driftWater = ((p.salt >> 30) & 1u) != 0u;
    p.driftDeep = ((p.salt >> 31) & 1u) != 0u;
    return p;
}

bool vat_is_acid(const CollectorPlan& plan, int idx) {
    return kSuspendedVats[idx].baseAcid ^ (((plan.vatFlipMask >> idx) & 1u) != 0u);
}

int min_dist_to_axes(int c, const int (&axes)[2], int& outSigned) {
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

int main_vault_ceil_z(int dist) {
    if (dist > kMainHalfW) return 0;
    return 24 - (dist * dist) / 4;
}

int rotunda_ceil_z(int x, int y) {
    int best = 0;
    for (int ay : kMainAxis) {
        for (int ax : kMainAxis) {
            const int dx = wrap_delta(ax, x, kDim);
            const int dy = wrap_delta(ay, y, kDim);
            const int d2 = dx * dx + dy * dy;
            if (d2 <= kRotundaR * kRotundaR) {
                const int cz = 25 - (d2 * 9) / (kRotundaR * kRotundaR);
                if (cz > best) best = cz;
            }
        }
    }
    return best;
}

bool in_lift_caisson(int x, int y, int z) {
    if (z < 3 || z > 18) return false;
    int sx = 0, sy = 0;
    const int dx = min_dist_to_axes(x, kLiftAxis, sx);
    const int dy = min_dist_to_axes(y, kLiftAxis, sy);
    return dx <= kLiftHalf && dy <= kLiftHalf;
}

bool in_lift_gallery(int x, int y, int z) {
    if (z < 3 || z > 18) return false;
    int sx = 0, sy = 0;
    const int dx = min_dist_to_axes(x, kLiftAxis, sx);
    const int dy = min_dist_to_axes(y, kLiftAxis, sy);
    if (dx <= 2 && z <= (17 - dx)) return true;
    if (dy <= 2 && z <= (17 - dy)) return true;
    return false;
}

bool in_side_chamber_box(int x, int y, int z) {
    for (const SideChamber& sc : kSideChambers) {
        const int dx = std::abs(wrap_delta(sc.cx, x, kDim));
        const int dy = std::abs(wrap_delta(sc.cy, y, kDim));
        if (dx <= 3 && dy <= 3 && ((z >= 3 && z <= 6) || (z >= 13 && z <= 16)))
            return true;
    }
    return false;
}

bool in_acid_dead_end(int x, int y, int z) {
    if (z < 1 || z > 11) return false;
    for (const AcidDeadEnd& ad : kAcidDeadEnds) {
        const int dx = std::abs(wrap_delta(ad.cx, x, kDim));
        const int dy = std::abs(wrap_delta(ad.cy, y, kDim));
        if (dx <= 3 && dy <= 3 && z <= 10 - (dx + dy) / 3) return true;
    }
    return false;
}

bool in_canal_channel(int x, int y) {
    int smx = 0, smy = 0;
    const int dmx = min_dist_to_axes(x, kMainAxis, smx);
    const int dmy = min_dist_to_axes(y, kMainAxis, smy);
    if (dmx <= 3 || dmy <= 3) return true;
    for (int ay : kMainAxis) {
        for (int ax : kMainAxis) {
            const int dx = wrap_delta(ax, x, kDim);
            const int dy = wrap_delta(ay, y, kDim);
            const int d2 = dx * dx + dy * dy;
            if (d2 <= 64 && d2 >= 9) return true;
        }
    }
    return false;
}

bool is_bridge_over_canal(int x, int y) {
    int smx = 0, smy = 0;
    const int dmx = min_dist_to_axes(x, kMainAxis, smx);
    const int dmy = min_dist_to_axes(y, kMainAxis, smy);
    if (dmx <= 3 && ((y & 15) == 0 || (y & 15) == 1)) return true;
    if (dmy <= 3 && ((x & 15) == 0 || (x & 15) == 1)) return true;
    return false;
}

bool in_s1_alcove(const CollectorPlan& plan, int x, int y, int z) {
    if (z < 3 || z > 5) return false;
    for (int si = 0; si < 2; ++si) {
        const S1Alcove& al = kS1Alcoves[plan.s1Pick[si]];
        const int dx = wrap_delta(al.cx, x, kDim);
        const int dy = wrap_delta(al.cy, y, kDim);
        if (dx >= -3 && dx <= 1 && dy >= -1 && dy <= 1) return true;
    }
    return false;
}

bool in_collector_void(const CollectorPlan& plan, int x, int y, int z) {
    if (z <= 0 || z >= kVaultTopZ - 1) return false;

    if (in_lift_caisson(x, y, z)) return true;
    if (in_lift_gallery(x, y, z)) return true;
    if (in_side_chamber_box(x, y, z)) return true;
    if (in_acid_dead_end(x, y, z)) return true;
    if (in_s1_alcove(plan, x, y, z)) return true;

    int smx = 0, smy = 0;
    const int dmx = min_dist_to_axes(x, kMainAxis, smx);
    const int dmy = min_dist_to_axes(y, kMainAxis, smy);
    const int vaultX = main_vault_ceil_z(dmx);
    const int vaultY = main_vault_ceil_z(dmy);
    const int rotZ = rotunda_ceil_z(x, y);
    const int ceilZ = std::max(std::max(vaultX, vaultY), rotZ);
    if (ceilZ > 0 && z < ceilZ) {
        if (z <= 2) {
            if (in_canal_channel(x, y) && !is_bridge_over_canal(x, y))
                return true;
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

void stamp_catwalk(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                   int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kAllBits : kGrateBars;
    put_bits(g, sm, x, y, fz, 6,
             solidDeck ? kAllBits : (kGrateBars & (kEdgeY0 | kEdgeY7)),
             mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits, mats().tread);
}

void stamp_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y, int walkZ,
                std::uint64_t edgeBits) {
    for (int sz = 0; sz < 4; ++sz)
        put_bits(g, sm, x, y, walkZ, sz, edgeBits, mats().pipe_metal);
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
                       const CollectorPlan& plan) {
    for (int z = 0; z < kVaultTopZ; ++z) {
        for (int y = 0; y < kDim; ++y) {
            for (int x = 0; x < kDim; ++x) {
                if (in_collector_void(plan, x, y, z)) continue;
                const int qid = ((x >= 64) ? 1 : 0) + ((y >= 64) ? 2 : 0);
                const int theme = plan.qTheme[qid];
                CellType mat = mats().concrete;
                if (z == 0) {
                    mat = in_canal_channel(x, y) ? mats().asphalt : mats().concrete;
                } else if (z <= 2) {
                    mat = mats().dirty_concrete;
                } else if (z >= 18) {
                    const bool rib = ((x & 3) == 0) || ((y & 3) == 0);
                    mat = rib ? mats().rust : mats().brick;
                } else {
                    const bool course = ((z & 3) == 0);
                    const bool pilaster = ((x & 7) == 0) && ((y & 7) == 0);
                    if (pilaster) {
                        mat = mats().rust;
                    } else if (theme == 0) {
                        mat = course ? mats().dirty_concrete : mats().brick;
                    } else if (theme == 1) {
                        mat = course ? mats().asphalt : mats().dirty_concrete;
                    } else if (theme == 2) {
                        mat = course ? mats().tin : mats().rust;
                    } else {
                        mat = course ? mats().painted_concrete : mats().concrete;
                    }
                }
                put_cell(g, sm, x, y, z, mat);
                if (z == 2 && in_collector_void(plan, x, y, 3)) {
                    int smx = 0, smy = 0;
                    const int dmx = min_dist_to_axes(x, kMainAxis, smx);
                    const int dmy = min_dist_to_axes(y, kMainAxis, smy);
                    const bool stealthEdge = (dmx == 5 || dmy == 5);
                    const CellType topMat = is_bridge_over_canal(x, y)
                        ? mats().tread
                        : (stealthEdge ? mats().rubber_floor
                                       : mats().dirty_concrete);
                    put_bits(g, sm, x, y, 2, 7, kAllBits, topMat);
                }
            }
        }
    }
    for (const AcidDeadEnd& ad : kAcidDeadEnds) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                const int x = ad.cx + dx;
                const int y = ad.cy + dy;
                if (std::abs(dx) <= 3 && std::abs(dy) <= 3) {
                    put_bits(g, sm, x, y, 0, 7, kAllBits, mats().asphalt);
                } else {
                    put_cell(g, sm, x, y, 1, mats().asphalt);
                    put_cell(g, sm, x, y, 2, mats().asphalt);
                }
            }
        }
    }
}

void stamp_ramp_y(MacroGrid& g, SubField<CellType>& sm, int x0, int yStart,
                  int dirY, CellType stepMat, CellType baseMat) {
    for (int dx = 0; dx < 2; ++dx) {
        for (int c = 0; c < 2; ++c) {
            const int y = yStart + c * dirY;
            for (int s = 0; s < kSubDim; ++s) {
                const int sy = dirY > 0 ? s : (7 - s);
                const int h = c * 8 + s;
                const std::uint64_t row = std::uint64_t{0xFF} << (sy * kSubDim);
                for (int th = 0; th <= h; ++th) {
                    put_bits(g, sm, x0 + dx, y, 1 + (th >> 3), th & 7, row,
                             th == h ? stepMat : baseMat);
                }
            }
        }
    }
}

void stamp_ramp_y(MacroGrid& g, SubField<CellType>& sm, int x0, int yStart,
                  int dirY) {
    stamp_ramp_y(g, sm, x0, yStart, dirY, mats().tread, mats().dirty_concrete);
}

void stamp_ramp_x(MacroGrid& g, SubField<CellType>& sm, int xStart, int y0,
                  int dirX, CellType stepMat, CellType baseMat) {
    for (int dy = 0; dy < 2; ++dy) {
        for (int c = 0; c < 2; ++c) {
            const int x = xStart + c * dirX;
            for (int s = 0; s < kSubDim; ++s) {
                const int sx = dirX > 0 ? s : (7 - s);
                const int h = c * 8 + s;
                std::uint64_t col = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy)
                    col |= std::uint64_t{1} << (sy * kSubDim + sx);
                for (int th = 0; th <= h; ++th) {
                    put_bits(g, sm, x, y0 + dy, 1 + (th >> 3), th & 7, col,
                             th == h ? stepMat : baseMat);
                }
            }
        }
    }
}

void stamp_ramp_x(MacroGrid& g, SubField<CellType>& sm, int xStart, int y0,
                  int dirX) {
    stamp_ramp_x(g, sm, xStart, y0, dirX, mats().tread, mats().dirty_concrete);
}

void stamp_canal_ring_stairs(MacroGrid& g, SubField<CellType>& sm) {
    for (int iy : kMainAxis) {
        for (int ix : kMainAxis) {
            for (int qx : {-1, 1}) {
                for (int qy : {-1, 1}) {
                    stamp_ramp_y(g, sm, ix + qx * 5, iy + qy * 4, qy);
                    put_cell(g, sm, ix + qx * 6, iy + qy * 5, 2, mats().tread);
                    put_cell(g, sm, ix + qx * 5, iy + qy * 6, 2, mats().tread);
                }
            }
        }
    }
}

void stamp_collapsed_bridge(MacroGrid& g, SubField<CellType>& sm,
                            const CollectorPlan& plan) {
    const CanalBridge& b = kRotundaBridges[plan.collapsedBridge];
    for (int d = -3; d <= 3; ++d) {
        for (int r = 0; r < 2; ++r) {
            const int x = b.spanAxis == 0 ? b.cx + d : b.cx + r;
            const int y = b.spanAxis == 0 ? b.cy + r : b.cy + d;
            const bool chunk =
                (spatial_hash(x, y, plan.salt, 0xB11Du) & 3u) == 0u;
            put_cell(g, sm, x, y, 3, mats().dirty_concrete);
            put_bits(g, sm, x, y, 4, 0, kAllBits,
                     chunk ? mats().rust : mats().dirty_concrete);
            if (chunk)
                put_bits(g, sm, x, y, 4, 1, kEdgeY0 | kEdgeY7, mats().rust);
        }
    }
}

void stamp_acid_bypass_screen(MacroGrid& g, SubField<CellType>& sm) {
    const AcidDeadEnd& ad = kAcidDeadEnds[0];
    for (int dy = -2; dy <= 2; ++dy) {
        if (dy == 0) continue;
        for (int z = 3; z <= 5; ++z)
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, ad.cx + 3, ad.cy + dy, z, wz,
                         0x0808080808080808ull, mats().rust);
    }
}

void stamp_canal_exit_ramps_and_cover(MacroGrid& g, SubField<CellType>& sm) {
    for (int ay : kMainAxis) {
        for (int rx : {6, 20, 26, 70, 84, 90}) {
            stamp_ramp_y(g, sm, rx, ay - 2, -1);
            stamp_ramp_y(g, sm, rx + 4, ay + 2, +1);
        }
        for (int x = 0; x < kDim; ++x) {
            put_bits(g, sm, x, ay - 4, 3, 0, kEdgeY7, mats().dirty_concrete);
            put_bits(g, sm, x, ay + 4, 3, 0, kEdgeY0, mats().dirty_concrete);
            if ((x & 3) == 0) {
                put_bits(g, sm, x, ay - 5, 4, 5, kEdgeY0, mats().pipe_metal);
                put_bits(g, sm, x, ay + 5, 4, 5, kEdgeY7, mats().pipe_metal);
            }
        }
        for (int x = 12; x < kDim; x += 24) {
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, x, ay - 4, 3, wz, kEdgeY7, mats().dirty_concrete);
                put_bits(g, sm, x + 1, ay - 4, 3, wz, kEdgeY7, mats().dirty_concrete);
                put_bits(g, sm, x + 8, ay + 4, 3, wz, kEdgeY0, mats().dirty_concrete);
                put_bits(g, sm, x + 9, ay + 4, 3, wz, kEdgeY0, mats().dirty_concrete);
            }
        }
    }
    for (int ax : kMainAxis) {
        for (int ry : {6, 20, 26, 70, 84, 90}) {
            stamp_ramp_x(g, sm, ax - 2, ry, -1);
            stamp_ramp_x(g, sm, ax + 2, ry + 4, +1);
        }
        for (int y = 0; y < kDim; ++y) {
            put_bits(g, sm, ax - 4, y, 3, 0, kEdgeX7, mats().dirty_concrete);
            put_bits(g, sm, ax + 4, y, 3, 0, kEdgeX0, mats().dirty_concrete);
        }
    }
    for (const AcidDeadEnd& ad : kAcidDeadEnds) {
        stamp_ramp_x(g, sm, ad.cx + 1, ad.cy - 1, +1, mats().plastic,
                     mats().asphalt);
        stamp_ramp_y(g, sm, ad.cx - 1, ad.cy + 1, +1, mats().plastic,
                     mats().asphalt);
    }
}

void stamp_diagonal_rotunda_bridges_and_struts(MacroGrid& g,
                                               SubField<CellType>& sm,
                                               const CollectorPlan& plan) {
    const int wz1 = kTierWalkZ[1];
    int ri = 0;
    for (int ay : kMainAxis) {
        for (int ax : kMainAxis) {
            const bool swapDir = ((plan.rotDiagMask >> ri) & 1u) != 0u;
            const int sgn = swapDir ? -1 : 1;
            for (int d = -7; d <= 7; ++d) {
                if (std::abs(d) <= 1) continue;
                const int bx = ax + d;
                const int by = ay + d * sgn;
                const std::uint64_t dMask = sgn > 0 ? kDiagMain : kDiagAnti;
                put_bits(g, sm, bx, by, wz1 - 1, 6, dMask, mats().rust);
                put_bits(g, sm, bx, by, wz1 - 1, 7, dMask, mats().tread);
                put_bits(g, sm, bx + 1, by, wz1 - 1, 7, dMask, mats().tread);
                put_bits(g, sm, bx, by + sgn, wz1 - 1, 7, dMask, mats().tread);
            }
            for (int k = 0; k < 6; ++k) {
                const int z = 5 + k;
                const int r = 7 - k / 2;
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const int s = (k * kSubDim + wz) & 7;
                    const std::uint64_t dot =
                        std::uint64_t{3} << (s * kSubDim + (s < 7 ? s : 6));
                    put_bits(g, sm, ax + r, ay + r, z, wz, dot, mats().pipe_metal);
                    put_bits(g, sm, ax - r, ay - r, z, wz, dot, mats().pipe_metal);
                    put_bits(g, sm, ax + r, ay - r, z, wz, dot, mats().rust);
                    put_bits(g, sm, ax - r, ay + r, z, wz, dot, mats().rust);
                }
            }
            ++ri;
        }
    }
}

const CellType* hub_accents() {
    static const CellType a[4] = {
        mats().ceramic_tile,
        mats().lino,
        mats().door_steel,
        mats().painted_concrete,
    };
    return a;
}

void stamp_lift_caissons(MacroGrid& g, SubField<CellType>& sm) {
    const int hw = kLiftHalf;
    const int inW = hw - 1;
    const CellType* hubAccent = hub_accents();
    for (int ay : kLiftAxis) {
        for (int ax : kLiftAxis) {
            const int hubIdx = (ay >= 64 ? 2 : 0) + (ax >= 64 ? 1 : 0);
            const CellType accent = hubAccent[hubIdx & 3];
            for (int t = 0; t < kTierCount; ++t) {
                const int wz0 = kTierWalkZ[t];
                const int fz = wz0 - 1;
                const int ceilZ = wz0 + kRoomH;
                for (int dy = -inW; dy <= inW; ++dy) {
                    for (int dx = -inW; dx <= inW; ++dx) {
                        if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                            dy >= -kFastShaftR && dy <= kFastShaftR) {
                            continue;
                        }
                        if (t == 1)
                            put_cell(g, sm, ax + dx, ay + dy, fz, mats().dirty_concrete);
                        put_bits(g, sm, ax + dx, ay + dy, fz, 7, kAllBits, mats().tread);
                        put_cell(g, sm, ax + dx, ay + dy, ceilZ, mats().concrete);
                    }
                }
                for (int sy : {-hw, hw}) {
                    for (int sx : {-hw, hw}) {
                        for (int z = fz; z <= ceilZ; ++z)
                            put_cell(g, sm, ax + sx, ay + sy, z,
                                     (z >= wz0 && z <= wz0 + 2)
                                         ? accent
                                         : ((z & 3) == 0 ? mats().rust : mats().dirty_concrete));
                    }
                }
                for (int d = -inW; d <= inW; ++d) {
                    put_cell(g, sm, ax + hw, ay + d, fz, mats().dirty_concrete);
                    put_cell(g, sm, ax - hw, ay + d, fz, mats().dirty_concrete);
                    put_cell(g, sm, ax + d, ay + hw, fz, mats().dirty_concrete);
                    put_cell(g, sm, ax + d, ay - hw, fz, mats().dirty_concrete);
                    for (int z = wz0; z <= ceilZ; ++z) {
                        const bool isDoor = (d == 0) && (z == wz0 || z == wz0 + 1);
                        const bool isLintel = (d == 0) && (z == wz0 + 2);
                        const CellType wMat = z == ceilZ
                            ? mats().concrete
                            : (isLintel ? mats().door_hermetic
                                        : (z == wz0 + 1 && (d == -2 || d == 2)
                                               ? mats().glass
                                               : mats().dirty_concrete));
                        if (!isDoor) {
                            stamp_thin_wall(g, sm, ax + hw, ay + d, z, 0, wMat);
                            stamp_thin_wall(g, sm, ax - hw, ay + d, z, 0, wMat);
                            stamp_thin_wall(g, sm, ax + d, ay + hw, z, 1, wMat);
                            stamp_thin_wall(g, sm, ax + d, ay - hw, z, 1, wMat);
                        }
                    }
                }
            }
            for (int d = hw + 1; d <= hw + 7; ++d) {
                put_bits(g, sm, ax + d, ay, 2, 7, kWallY34, accent);
                put_bits(g, sm, ax - d, ay, 2, 7, kWallY34, accent);
                put_bits(g, sm, ax, ay + d, 2, 7, kWallX34, accent);
                put_bits(g, sm, ax, ay - d, 2, 7, kWallX34, accent);
            }
        }
    }
}

void stamp_side_chambers(MacroGrid& g, SubField<CellType>& sm) {
    for (const SideChamber& sc : kSideChambers) {
        const bool herm =
            (sc.role == kRoleHermeticAirlock || sc.role == kRoleSluiceDispatch);
        for (int t = 0; t < kTierCount; ++t) {
            const int wz0 = kTierWalkZ[t];
            const int fz = wz0 - 1;
            const int ceilZ = wz0 + kRoomH;
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    const bool rim = (std::abs(dx) == 3 || std::abs(dy) == 3);
                    if (t == 1 || rim || herm)
                        put_cell(g, sm, sc.cx + dx, sc.cy + dy, fz,
                                 mats().dirty_concrete);
                    if (!rim) {
                        put_bits(g, sm, sc.cx + dx, sc.cy + dy, fz, 7, kAllBits,
                                 herm ? mats().terrazzo : mats().slab_tan);
                    }
                    put_cell(g, sm, sc.cx + dx, sc.cy + dy, ceilZ,
                             mats().concrete);
                }
            }
            for (int sy : {-3, 3}) {
                for (int sx : {-3, 3}) {
                    for (int z = wz0; z < ceilZ; ++z) {
                        put_cell(g, sm, sc.cx + sx, sc.cy + sy, z,
                                 mats().dirty_concrete);
                    }
                }
            }
            for (int z = wz0; z < ceilZ; ++z) {
                for (int d = -2; d <= 2; ++d) {
                    auto side = [&](int wx, int wy, int axis, bool doorSide) {
                        if (doorSide && d == 0 && (z == wz0 || z == wz0 + 1)) return;
                        const CellType mat =
                            (doorSide && d == 0 && z == wz0 + 2
                                 ? (herm ? mats().door_hermetic : mats().tin)
                                 : (z == wz0 + 1 && (d == -1 || d == 1)
                                        ? mats().glass
                                        : mats().brick));
                        stamp_thin_wall(g, sm, wx, wy, z, axis, mat);
                    };
                    side(sc.cx + 3, sc.cy + d, 0, sc.doorDirX > 0);
                    side(sc.cx - 3, sc.cy + d, 0, sc.doorDirX < 0);
                    side(sc.cx + d, sc.cy + 3, 1, sc.doorDirY > 0);
                    side(sc.cx + d, sc.cy - 3, 1, sc.doorDirY < 0);
                }
            }
        }
    }
}

void stamp_upper_catwalks_and_pipes(MacroGrid& g, SubField<CellType>& sm) {
    const int wz1 = kTierWalkZ[1];
    for (int ay : kMainAxis) {
        for (int x = 0; x < kDim; ++x) {
            stamp_catwalk(g, sm, x, ay - 4, wz1, (x & 3) == 0);
            stamp_catwalk(g, sm, x, ay + 4, wz1, (x & 3) == 0);
            if ((x & 7) != 0) {
                stamp_rail(g, sm, x, ay - 4, wz1, kEdgeY7);
                stamp_rail(g, sm, x, ay + 4, wz1, kEdgeY0);
            }
            for (int wz = 2; wz <= 5; ++wz) {
                put_bits(g, sm, x, ay - 5, 7, wz, kPipeBandLo, mats().pipe_metal);
                put_bits(g, sm, x, ay + 5, 7, wz, kPipeBandHi, mats().pipe_metal);
                put_bits(g, sm, x, ay - 5, 16, wz, kPipeBandLo, mats().pipe_metal);
                put_bits(g, sm, x, ay + 5, 16, wz, kPipeBandHi, mats().pipe_metal);
            }
            if ((x & 15) == 8) {
                stamp_pendant(g, sm, x, ay, 8, 12);
                stamp_pendant(g, sm, x, ay, 19, 24);
            }
        }
    }
    for (int ax : kMainAxis) {
        for (int y = 0; y < kDim; ++y) {
            stamp_catwalk(g, sm, ax - 4, y, wz1, (y & 3) == 0);
            stamp_catwalk(g, sm, ax + 4, y, wz1, (y & 3) == 0);
            if ((y & 7) != 0) {
                stamp_rail(g, sm, ax - 4, y, wz1, kEdgeX7);
                stamp_rail(g, sm, ax + 4, y, wz1, kEdgeX0);
            }
            for (int wz = 2; wz <= 5; ++wz) {
                put_bits(g, sm, ax - 5, y, 7, wz, kEdgeX0, mats().pipe_metal);
                put_bits(g, sm, ax + 5, y, 7, wz, kEdgeX7, mats().pipe_metal);
            }
            if ((y & 15) == 8) {
                stamp_pendant(g, sm, ax, y, 8, 12);
                stamp_pendant(g, sm, ax, y, 19, 24);
            }
        }
    }

    for (int ay : kLiftAxis) {
        for (int x = 0; x < kDim; ++x) {
            int sx = 0;
            if (min_dist_to_axes(x, kLiftAxis, sx) <= kLiftHalf) continue;
            const bool inStairWell = (sx >= 6 && sx <= 11);
            if (inStairWell) {
                stamp_catwalk(g, sm, x, ay - 2, wz1, true);
                stamp_rail(g, sm, x, ay - 2, wz1, kEdgeY7);
                continue;
            }
            stamp_catwalk(g, sm, x, ay, wz1, true);
            stamp_catwalk(g, sm, x, ay + 1, wz1, (x & 3) == 0);
            stamp_rail(g, sm, x, ay, wz1, kEdgeY0);
            stamp_rail(g, sm, x, ay + 1, wz1, kEdgeY7);
            if (sx == 5 || sx == 12) {
                stamp_catwalk(g, sm, x, ay - 1, wz1, true);
                stamp_catwalk(g, sm, x, ay - 2, wz1, true);
            }
        }
    }
    for (int ax : kLiftAxis) {
        for (int y = 0; y < kDim; ++y) {
            int sy = 0;
            if (min_dist_to_axes(y, kLiftAxis, sy) <= kLiftHalf) continue;
            stamp_catwalk(g, sm, ax, y, wz1, true);
            stamp_catwalk(g, sm, ax + 1, y, wz1, (y & 3) == 0);
            stamp_rail(g, sm, ax, y, wz1, kEdgeX0);
            stamp_rail(g, sm, ax + 1, y, wz1, kEdgeX7);
        }
    }

    for (int ay : kMainAxis) {
        for (int ax : kMainAxis) {
            for (int z = 1; z <= 22; ++z) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        put_cell(g, sm, ax + dx, ay + dy, z,
                                 (z & 3) == 0 ? mats().pipe_metal : mats().dirty_concrete);
                    }
                }
            }
            for (int d = -4; d <= 4; ++d) {
                stamp_catwalk(g, sm, ax + d, ay - 2, wz1, true);
                stamp_catwalk(g, sm, ax + d, ay + 2, wz1, true);
                stamp_catwalk(g, sm, ax - 2, ay + d, wz1, true);
                stamp_catwalk(g, sm, ax + 2, ay + d, wz1, true);
            }
        }
    }
}

void stamp_stairs_to_upper(MacroGrid& g, SubField<CellType>& sm) {
    static constexpr int kStairPos[4][2] = {
        {22, 15},
        {86, 15},
        {22, 79},
        {86, 79},
    };
    for (const auto& sp : kStairPos) {
        const int x0 = sp[0];
        const int y0 = sp[1];
        for (int f = 0; f < 5; ++f) {
            const int wz = kTierWalkZ[0] + 2 * f;
            const bool goPosX = (f & 1) == 0;
            const int landX = goPosX ? x0 : (x0 + 6);
            for (int dy = 0; dy < 3; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kAllBits,
                             mats().dirty_concrete);
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kAllBits,
                             mats().tread);
                }
            }
            const int laneY = goPosX ? y0 : (y0 + 2);
            for (int t = 0; t < 32; ++t) {
                const int topH = wz * kSubDim + kStepH[t];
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
                             colMask, th == topH ? mats().tread : mats().dirty_concrete);
                }
            }
        }
        const int topZ = kTierWalkZ[1];
        for (int dy = 0; dy < 3; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 6, kAllBits,
                         mats().rust);
                put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 7, kAllBits,
                         mats().tread);
            }
        }
    }
}

bool co_on_main_axis(int c) {
    return c == kMainAxis[0] || c == kMainAxis[1];
}
void stamp_vat_drip_tray(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                         bool isAcid, bool cracked) {
    const CellType trayMat = isAcid ? mats().asphalt : mats().rust;
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            const bool edge = (dx == -2 || dx == 2 || dy == -2 || dy == 2);
            const CellType mat = (cracked || edge) ? trayMat : mats().glass;
            put_bits(g, sm, cx + dx, cy + dy, 11, 7, kAllBits, mat);
        }
    }
}

void stamp_vat_service_spur(MacroGrid& g, SubField<CellType>& sm, int cx,
                            int cy) {
    const bool alongY = co_on_main_axis(cx);
    int line = 0;
    int best = 1 << 30;
    for (int ay : kMainAxis) {
        for (int cand : {ay - 4, ay + 4}) {
            const int d = std::abs(cand - cy);
            if (d < best) {
                best = d;
                line = cand;
            }
        }
    }
    if (alongY) {
        const int dir = line > cy ? 1 : -1;
        for (int y = cy + dir * 3; y != line - dir; y += dir) {
            for (int dx = 0; dx < 2; ++dx) {
                stamp_catwalk(g, sm, cx + dx, y, 13, (y & 3) == 0);
                if (dx == 0) stamp_rail(g, sm, cx, y, 13, kEdgeX0);
                else stamp_rail(g, sm, cx + 1, y, 13, kEdgeX7);
            }
        }
    } else {
        int lineX = 0;
        int bestX = 1 << 30;
        for (int ax : kMainAxis) {
            for (int cand : {ax - 4, ax + 4}) {
                const int d = std::abs(cand - cx);
                if (d < bestX) {
                    bestX = d;
                    lineX = cand;
                }
            }
        }
        const int dir = lineX > cx ? 1 : -1;
        for (int x = cx + dir * 3; x != lineX - dir; x += dir) {
            for (int dy = 0; dy < 2; ++dy) {
                stamp_catwalk(g, sm, x, cy + dy, 13, (x & 3) == 0);
                if (dy == 0) stamp_rail(g, sm, x, cy, 13, kEdgeY7);
                else stamp_rail(g, sm, x, cy + 1, 13, kEdgeY0);
            }
        }
    }
}

void stamp_rotunda_lift_marking(MacroGrid& g, SubField<CellType>& sm) {
    const int ix = kMainAxis[0];
    const int iy = kMainAxis[0];
    const CellType* hubAccent = hub_accents();
    for (int qy : {-1, 1}) {
        for (int qx : {-1, 1}) {
            const int ax = qx < 0 ? kLiftAxis[0] : kLiftAxis[1];
            const int ay = qy < 0 ? kLiftAxis[0] : kLiftAxis[1];
            const int hubIdx = (ay >= 64 ? 2 : 0) + (ax >= 64 ? 1 : 0);
            const CellType accent = hubAccent[hubIdx & 3];
            const int px = ix + qx * 7;
            const int py = iy + qy * 5;
            for (int z = 3; z <= 10; ++z)
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, px, py, z, wz, kConduit2x2, accent);
            put_cell(g, sm, px, py, 2, accent);
        }
    }
}

void stamp_rotunda_arches_gutters_streaks(World& world, MacroGrid& g,
                                          SubField<CellType>& sm,
                                          const CollectorPlan& plan) {
    const int ix = kMainAxis[0];
    const int iy = kMainAxis[0];
    for (int arm = 0; arm < 4; ++arm) {
        const int sxDir = arm == 0 ? 1 : (arm == 1 ? -1 : 0);
        const int syDir = arm == 2 ? 1 : (arm == 3 ? -1 : 0);
        for (int d = -4; d <= 4; ++d) {
            const int cx = ix + (sxDir != 0 ? sxDir * 8 : d);
            const int cy = iy + (syDir != 0 ? syDir * 8 : d);
            for (int u2 = 0; u2 < kSubDim; ++u2) {
                const int u = u2 < 4 ? u2 : (7 - u2);
                for (int band = 3; band <= 4; ++band) {
                    const int su = sxDir != 0 ? u2 : band;
                    const int sv = sxDir != 0 ? band : u2;
                    put_atom(world, cx, cy, 4, su, sv, u * u,
                             mats().dirty_concrete);
                    if (u < 3)
                        put_atom(world, cx, cy, 4, su, sv, u * u + 1,
                                 mats().dirty_concrete);
                }
            }
        }
    }
    for (int c = 0; c < kDim; ++c) {
        for (int ay : kMainAxis) {
            for (int side : {-4, 4}) {
                const int b = ay + side;
                const int face = side < 0 ? b + 1 : b - 1;
                if (in_collector_void(plan, c, b, 1) ||
                    !in_canal_channel(c, face) ||
                    is_bridge_over_canal(c, face))
                    continue;
                if ((spatial_hash(c, b, 0, 0xC011u) & 3u) < 2u) {
                    const int su = static_cast<int>(
                        spatial_hash(c, b, 1, 0xC012u) & 7u);
                    for (int k = 0; k < 3; ++k)
                        put_atom(world, c, b, 1, su, side < 0 ? 7 : 0, 13 + k,
                                 mats().rust);
                }
                if ((spatial_hash(c, b, 2, 0xC013u) & 3u) < 2u) {
                    for (int su = 0; su < kSubDim; ++su) {
                        put_atom(world, c, b, 2, su, side < 0 ? 7 : 0, 7,
                                 mats().tread);
                        put_atom(world, c, b, 2, su, side < 0 ? 4 : 3, 7,
                                 mats().tread);
                    }
                }
            }
        }
    }
}

void stamp_suspended_vats(MacroGrid& g, SubField<CellType>& sm,
                          const CollectorPlan& plan) {
    for (int vi = 0; vi < 8; ++vi) {
        const SuspendedVat& v = kSuspendedVats[vi];
        const bool isAcid = vat_is_acid(plan, vi);
        const bool cracked = (vi == plan.crackedVat);
        const CellType frameMat = isAcid ? mats().asphalt : mats().dirty_concrete;
        const CellType panelMat = isAcid ? mats().glass : mats().rust;
        for (int dv = -2; dv <= 2; ++dv) {
            for (int du = -2; du <= 2; ++du) {
                const int x = v.cx + du;
                const int y = v.cy + dv;
                const bool edge = (du == -2 || du == 2 || dv == -2 || dv == 2);
                const bool corner = (du == -2 || du == 2) && (dv == -2 || dv == 2);
                if (edge) {
                    put_cell(g, sm, x, y, 12, frameMat);
                } else {
                    if (du == 0 && dv == 0) {
                        if (!cracked) {
                            put_bits(g, sm, x, y, 12, 6, kAllBits,
                                     mats().glass);
                            put_bits(g, sm, x, y, 12, 7, kAllBits,
                                     isAcid ? mats().plastic : mats().glass);
                        }
                    } else {
                        put_bits(g, sm, x, y, 12, 6, kAllBits, mats().glass);
                        put_bits(g, sm, x, y, 12, 7, kAllBits,
                                 isAcid ? mats().plastic : mats().glass);
                    }
                }
                for (int z = 13; z <= 15; ++z) {
                    if (corner) {
                        put_cell(g, sm, x, y, z, frameMat);
                    } else if (du == -2 || du == 2) {
                        stamp_thin_wall(g, sm, x, y, z, 0,
                                        z == 13 ? panelMat : mats().glass);
                    } else if (dv == -2 || dv == 2) {
                        stamp_thin_wall(g, sm, x, y, z, 1,
                                        z == 13 ? panelMat : mats().glass);
                    }
                }
            }
        }
        for (int s : {-2, 2}) {
            for (int z = 16; z <= 22; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, v.cx + s, v.cy + s, z, wz, kConduit2x2,
                             mats().pipe_metal);
                    put_bits(g, sm, v.cx + s, v.cy - s, z, wz, kConduit2x2,
                             mats().pipe_metal);
                }
            }
        }
        stamp_vat_drip_tray(g, sm, v.cx, v.cy, isAcid, cracked);
        stamp_vat_service_spur(g, sm, v.cx, v.cy);
    }
}

void stamp_s1_alcoves(MacroGrid& g, SubField<CellType>& sm,
                      const CollectorPlan& plan) {
    for (int si = 0; si < 2; ++si) {
        const S1Alcove& al = kS1Alcoves[plan.s1Pick[si]];
        const int frontX = al.cx - 3;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int z = 3; z <= 5; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const bool slit = (z == 4 && dy == 0 && (wz == 3 || wz == 4));
                    const bool vent = (z == 5 && dy == 0 && (wz == 2 || wz == 3));
                    put_bits(g, sm, frontX, al.cy + dy, z, wz, kWallX34,
                             vent ? mats().tread
                                  : (slit ? mats().glass : mats().plaster));
                }
            }
        }
        put_bits(g, sm, frontX - 1, al.cy - 1, 3, 0, kConduit2x2,
                 mats().rubble);
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, frontX - 1, al.cy + 1, 3, wz, kPipeBandLo,
                     mats().pipe_metal);
    }
}

void stamp_s2_shortcuts(MacroGrid& g, SubField<CellType>& sm,
                        const CollectorPlan& plan) {
    for (int pi = 0; pi < 2; ++pi) {
        const S2Shortcut& s2 = kS2Candidates[plan.s2Pick[pi]];
        for (int off = -2; off <= 2; ++off) {
            for (int d = -2; d <= 2; ++d) {
                const int fx = s2.axis == 0 ? (s2.cx + off) : (s2.cx + d);
                const int fy = s2.axis == 0 ? (s2.cy + d) : (s2.cy + off);
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, fx, fy, 2, wz, kAllBits, mats().asphalt);
            }
        }
        for (int z = 3; z <= 11; ++z) {
            for (int d = -2; d <= 2; ++d) {
                const int x = s2.axis == 0 ? s2.cx : (s2.cx + d);
                const int y = s2.axis == 0 ? (s2.cy + d) : s2.cy;
                if (z == 4 && d == 0) {
                    const std::uint64_t pat = s2.axis == 0 ? kWallX34 : kWallY34;
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        put_bits(g, sm, x, y, z, wz, pat,
                                 (wz == 2 || wz == 3) ? mats().glass : mats().rust);
                    }
                    continue;
                }
                const CellType mat = z <= 5
                    ? ((d == 0 || d == -1) ? mats().rust : mats().tin)
                    : mats().dirty_concrete;
                stamp_thin_wall(g, sm, x, y, z, s2.axis, mat);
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
        case kRoleLiftCaisson:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 10;
            break;
        case kRoleHermeticAirlock:
            decl[kVerbShelter] = 16;
            decl[kVerbStore] = 12;
            break;
        case kRoleSluiceDispatch:
            decl[kVerbShelter] = 14;
            decl[kVerbSocial] = 12;
            decl[kVerbStore] = 12;
            break;
        case kRolePumpStation:
            decl[kVerbDrink] = 16;
            decl[kVerbToilet] = 18;
            break;
        case kRolePlumberWorkshop:
            decl[kVerbStore] = 22;
            break;
        default:
            decl[kVerbDrink] = 16;
            decl[kVerbStore] = 14;
            break;
    }
}

bool role_is_hermetic(std::uint8_t role) {
    return role == kRoleLiftCaisson || role == kRoleHermeticAirlock ||
           role == kRoleSluiceDispatch;
}

}

void collector_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kCollectorGravity;
}

void collector_apply_rules(World& world, int number, std::uint32_t seed) {
    const CollectorPlan plan = build_collector_plan(seed, number);
    const CellType cWater = mats().water;
    const CellType cAcid = mats().acid;
    const CellType cFuel = mats().fuel;

    for (int y = 0; y < kDim; ++y) {
        for (int x = 0; x < kDim; ++x) {
            if (in_canal_channel(x, y) && !is_bridge_over_canal(x, y)) {
                fill_liquid_layers(world, x, y, 1, 0, 7, cWater);
                fill_liquid_layers(world, x, y, 2, 0, 4, cWater);
            }
        }
    }

    for (int ai = 0; ai < 4; ++ai) {
        const AcidDeadEnd& ad = kAcidDeadEnds[ai];
        const bool chosen = (ai == plan.driftFlood);
        const CellType sMat = chosen
            ? (plan.driftWater ? cWater : cAcid)
            : (((plan.sumpFuelMask >> ai) & 1u) != 0u ? cFuel : cAcid);
        const int pad = chosen && !plan.driftDeep ? 3 : 2;
        for (int dy = -pad; dy <= pad; ++dy) {
            for (int dx = -pad; dx <= pad; ++dx) {
                fill_liquid_layers(world, ad.cx + dx, ad.cy + dy, 1, 0, 6, sMat);
                if (chosen && plan.driftDeep) {
                    fill_liquid_layers(world, ad.cx + dx, ad.cy + dy, 1, 7, 7,
                                       sMat);
                    fill_liquid_layers(world, ad.cx + dx, ad.cy + dy, 2, 0, 7,
                                       sMat);
                }
            }
        }
    }

    for (int vi = 0; vi < 8; ++vi) {
        const SuspendedVat& v = kSuspendedVats[vi];
        const CellType vMat = vat_is_acid(plan, vi) ? cAcid : cFuel;
        for (int z = 13; z <= 14; ++z) {
            for (int dv = -1; dv <= 1; ++dv) {
                for (int du = -1; du <= 1; ++du) {
                    fill_liquid_layers(world, v.cx + du, v.cy + dv, z, 0, 7, vMat);
                }
            }
        }
        if (vi == plan.crackedVat) {
            if (vMat == cAcid) {
                for (int dv = -1; dv <= 1; ++dv)
                    for (int du = -1; du <= 1; ++du)
                        fill_liquid_layers(world, v.cx + du, v.cy + dv, 12, 0,
                                           1, cAcid);
            } else {
                for (int dv = -2; dv <= 2; ++dv)
                    for (int du = -2; du <= 2; ++du)
                        fill_liquid_layers(world, v.cx + du, v.cy + dv, 2, 5, 6,
                                           vMat);
            }
        }
    }
}

void generate_collector_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    for (int z = 0; z < kDim; ++z)
        for (int y = 0; y < kDim; ++y)
            for (int x = 0; x < kDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const CollectorPlan plan = build_collector_plan(seed, number);
    sm.reserve_pages(240000);
    stamp_solid_shell(g, sm, plan);
    stamp_collapsed_bridge(g, sm, plan);
    stamp_canal_exit_ramps_and_cover(g, sm);
    stamp_canal_ring_stairs(g, sm);
    stamp_lift_caissons(g, sm);
    stamp_side_chambers(g, sm);
    stamp_upper_catwalks_and_pipes(g, sm);
    stamp_diagonal_rotunda_bridges_and_struts(g, sm, plan);
    stamp_stairs_to_upper(g, sm);
    stamp_suspended_vats(g, sm, plan);
    stamp_s1_alcoves(g, sm, plan);
    stamp_s2_shortcuts(g, sm, plan);
    stamp_rotunda_lift_marking(g, sm);
    stamp_rotunda_arches_gutters_streaks(world, g, sm, plan);
    stamp_acid_bypass_screen(g, sm);
}

std::uint32_t collector_doorways(int, std::uint32_t,
                                 std::vector<Doorway>& out) {
    const SubMask leafX = wall_section(0);
    const SubMask leafY = wall_section(1);
    std::uint32_t n = 0u;

    for (int ay : kLiftAxis) {
        for (int ax : kLiftAxis) {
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

    for (const SideChamber& sc : kSideChambers) {
        for (int t = 0; t < kTierCount; ++t) {
            const std::uint8_t cz = static_cast<std::uint8_t>(kTierWalkZ[t]);
            const int dx = sc.doorDirX * 3;
            const int dy = sc.doorDirY * 3;
            const std::uint8_t axis = sc.doorDirX != 0 ? 0u : 1u;
            out.push_back(Doorway{w8(sc.cx + dx), w8(sc.cy + dy), cz, 2u, axis,
                                  axis == 0u ? leafX : leafY});
            ++n;
        }
    }

    SubMask deck;
    deck.words[kSubDim - 1] = kAllBits;
    const std::uint32_t span = n;
    for (int row = 0; row < 2; ++row) {
        for (int dx = -3; dx <= 3; ++dx) {
            const std::uint8_t sx = w8(kMainAxis[0] + dx);
            const std::uint8_t sy = w8(kDrawSpanY + row);
            if (n == span)
                out.push_back(Doorway{sx, sy, 2u, 1u, 2u, deck, mats().tread});
            else
                out.push_back(Doorway{sx, sy, 2u, 1u, 2u, deck, mats().tread, span});
            ++n;
        }
    }
    return n;
}

namespace {

template <class Emit>
void cl_room_plan(int number, std::uint32_t seed, Emit&& emit) {
    std::int16_t decl[kVerbCount] = {};

    for (int ay : kLiftAxis) {
        for (int ax : kLiftAxis) {
            for (int t = 0; t < kTierCount; ++t) {
                fill_declared_for_role(kRoleLiftCaisson, decl);
                const std::uint16_t tag = kRoomTagHermetic;
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kTierWalkZ[t]);
                const RoomBox ring[4] = {
                    RoomBox{w8(ax - 3), w8(ay - 3), z0, 7u, 2u, kRoomH},
                    RoomBox{w8(ax - 3), w8(ay + 2), z0, 7u, 2u, kRoomH},
                    RoomBox{w8(ax - 3), w8(ay - 1), z0, 2u, 3u, kRoomH},
                    RoomBox{w8(ax + 2), w8(ay - 1), z0, 2u, 3u, kRoomH},
                };
                emit(ring, 4, tag, decl);
            }
        }
    }

    for (const SideChamber& sc : kSideChambers) {
        for (int t = 0; t < kTierCount; ++t) {
            fill_declared_for_role(sc.role, decl);
            const std::uint16_t tag =
                role_is_hermetic(sc.role) ? kRoomTagHermetic : 0u;
            const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[t]);
            const RoomBox box{w8(sc.cx - 2), w8(sc.cy - 2), z0, 5u, 5u, kRoomH};
            emit(&box, 1, tag, decl);
        }
    }

    const int ix = kMainAxis[0];
    const int iy = kMainAxis[0];

    std::int16_t rotDecl[kVerbCount] = {};
    rotDecl[kVerbSocial] = 20;
    rotDecl[kVerbStore] = 8;
    const RoomBox rotundaBox{w8(ix - 4), w8(iy - 4), 3, 12u, 12u, 6u};
    emit(&rotundaBox, 1, 0u, rotDecl);

    std::int16_t nodeDecl[kVerbCount] = {};
    nodeDecl[kVerbDrink] = 8;
    nodeDecl[kVerbStore] = 10;
    nodeDecl[kVerbSocial] = 6;
    const RoomBox nodeBoxes[4] = {
        {w8(ix - 3), w8(iy - 19), 3, 8u, 6u, kRoomH},
        {w8(ix - 3), w8(iy + 13), 3, 8u, 6u, kRoomH},
        {w8(ix - 19), w8(iy - 3), 3, 6u, 8u, kRoomH},
        {w8(ix + 13), w8(iy - 3), 3, 6u, 8u, kRoomH},
    };
    for (const RoomBox& nb : nodeBoxes) emit(&nb, 1, 0u, nodeDecl);

    std::int16_t bankDecl[kVerbCount] = {};
    bankDecl[kVerbShelter] = 12;
    bankDecl[kVerbSocial] = 8;
    const RoomBox bankBoxes[2] = {
        {w8(ix - 28), w8(iy - 8), 3, 14u, 3u, kRoomH},
        {w8(ix - 28), w8(iy + 6), 3, 13u, 3u, kRoomH},
    };
    for (const RoomBox& bb : bankBoxes) emit(&bb, 1, 0u, bankDecl);

    std::int16_t sumpDecl[kVerbCount] = {};
    sumpDecl[kVerbStore] = 12;
    const RoomBox sumpBoxes[4] = {
        {w8(kAcidDeadEnds[0].cx - 3), w8(kAcidDeadEnds[0].cy - 3), 3, 7u, 7u,
         kRoomH},
        {w8(kAcidDeadEnds[1].cx - 5), w8(kAcidDeadEnds[1].cy - 3), 3, 5u, 7u,
         kRoomH},
        {w8(kAcidDeadEnds[2].cx + 1), w8(kAcidDeadEnds[2].cy - 3), 3, 6u, 7u,
         kRoomH},
        {w8(kAcidDeadEnds[3].cx - 3), w8(kAcidDeadEnds[3].cy - 3), 3, 7u, 7u,
         kRoomH},
    };
    for (const RoomBox& sb : sumpBoxes) emit(&sb, 1, 0u, sumpDecl);

    const CollectorPlan plan = build_collector_plan(seed, number);
    for (int si = 0; si < 2; ++si) {
        const S1Alcove& al = kS1Alcoves[plan.s1Pick[si]];
        const RoomBox box{w8(al.cx - 2), w8(al.cy - 1), 3u, 4u, 3u, kRoomH};
        emit(&box, 1, 0u, sumpDecl);
    }
}

}

std::uint32_t collector_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t n = 0u;
    cl_room_plan(number, seed,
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

namespace {

inline constexpr int kClFootSubs[5][2] = {{4, 4}, {2, 2}, {6, 2}, {2, 6}, {6, 6}};
inline constexpr int kClMobLoZ = 1;
inline constexpr int kClMobBlock = 8;
inline constexpr int kClMobTries = 16;
inline constexpr int kClMobPerBlock = 3;
inline constexpr int kClLiftClear = 8;

void cl_shift(const int (&a)[3], const GravityFrame& gf, int up, int ta, int tb,
              int (&out)[3]) {
    out[0] = a[0];
    out[1] = a[1];
    out[2] = a[2];
    out[gf.axis] += gf.upSign * up;
    out[gf.tanA] += ta;
    out[gf.tanB] += tb;
}

bool cl_solid(const MacroGrid& g, const int (&a)[3]) {
    const int n = kMacroDim * kSubDim;
    const int x = wrapi(a[0], n);
    const int y = wrapi(a[1], n);
    const int z = wrapi(a[2], n);
    return g.mask(x / kSubDim, y / kSubDim, z / kSubDim)
        .test(sub_bit(x % kSubDim, y % kSubDim, z % kSubDim));
}

bool cl_slab_free(const MacroGrid& g, const GravityFrame& gf,
                  const int (&foot)[3], int up, int w) {
    for (int j = -w / 2; j <= w / 2; ++j)
        for (int i = -w / 2; i <= w / 2; ++i) {
            int p[3];
            cl_shift(foot, gf, up, i, j, p);
            if (cl_solid(g, p)) return false;
        }
    return true;
}

bool cl_foot_ok(const World& world, const GravityFrame& gf,
                const int (&foot)[3]) {
    const MacroGrid& g = world.grid();
    int p[3];
    cl_shift(foot, gf, -1, 0, 0, p);
    if (cl_solid(g, foot) || !cl_solid(g, p)) return false;
    int support = 0;
    for (int j = -2; j < 2; ++j)
        for (int i = -2; i < 2; ++i) {
            cl_shift(foot, gf, -1, i, j, p);
            if (cl_solid(g, p)) ++support;
        }
    if (support < 12) return false;
    const int n = kMacroDim * kSubDim;
    const int x = wrapi(foot[0], n);
    const int y = wrapi(foot[1], n);
    const int z = wrapi(foot[2], n);
    return sub_material_at(world, x / kSubDim, y / kSubDim, z / kSubDim,
                           x % kSubDim, y % kSubDim, z % kSubDim) == kCellAir;
}

bool cl_body_free(const MacroGrid& g, const GravityFrame& gf,
                  const int (&foot)[3]) {
    for (int k = 0; k < 8; ++k)
        if (!cl_slab_free(g, gf, foot, k, 4)) return false;
    return true;
}

std::uint16_t cl_free_box(const MacroGrid& g, const GravityFrame& gf,
                          const int (&foot)[3]) {
    std::uint16_t best = 0;
    int bestScore = 0;
    for (int w = 8; w >= 4; --w) {
        int h = 0;
        while (h < 16 && cl_slab_free(g, gf, foot, h, w)) ++h;
        if (h < 4) continue;
        const int score = std::min(2 * w, h);
        if (score > bestScore) {
            bestScore = score;
            best = spawn_fit(w, h);
        }
    }
    return best;
}

template <class Take>
void cl_column_feet(const World& world, const GravityFrame& gf, int ca, int cb,
                    int sa, int sb, int hLo, int hHi, Take&& take) {
    const MacroGrid& g = world.grid();
    for (int s = 0; s <= hHi - hLo; ++s) {
        const int h = gf.upSign > 0 ? hLo + s : hHi - s;
        int c[3];
        c[gf.tanA] = wrap_macro(ca);
        c[gf.tanB] = wrap_macro(cb);
        c[gf.axis] = wrap_macro(h);
        const SubMask& m = g.mask(c[0], c[1], c[2]);
        if (m.full()) continue;
        const int kEnd = m.empty() ? 1 : kSubDim;
        for (int k = 0; k < kEnd; ++k) {
            int foot[3];
            foot[gf.tanA] = c[gf.tanA] * kSubDim + sa;
            foot[gf.tanB] = c[gf.tanB] * kSubDim + sb;
            foot[gf.axis] =
                c[gf.axis] * kSubDim + (gf.upSign > 0 ? k : kSubDim - 1 - k);
            if (cl_foot_ok(world, gf, foot) && take(foot)) return;
        }
    }
}

bool cl_near_lift(int ca, int cb, int r) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0, hb = 0;
        fast_hub_cell(hub, ha, hb);
        const int da = wrap_delta(static_cast<int>(ha), ca, kMacroDim);
        const int db = wrap_delta(static_cast<int>(hb), cb, kMacroDim);
        if (std::abs(da) <= r && std::abs(db) <= r) return true;
    }
    return false;
}

bool cl_box_has(const RoomBox& b, const int (&c)[3]) {
    const int lo[3] = {b.x, b.y, b.z};
    const int size[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - lo[i], kMacroDim) >= size[i]) return false;
    return true;
}

bool cl_in_vat(int ca, int cb) {
    for (const SuspendedVat& v : kSuspendedVats)
        if (std::abs(wrap_delta(v.cx, ca, kDim)) <= 2 &&
            std::abs(wrap_delta(v.cy, cb, kDim)) <= 2)
            return true;
    return false;
}

std::uint32_t cl_box_points(const World& world, const GravityFrame& gf,
                            const RoomBox& b, std::uint32_t salt,
                            SpawnPoints& out) {
    const int lo[3] = {b.x, b.y, b.z};
    const int size[3] = {b.sx, b.sy, b.sz};
    const int na = size[gf.tanA];
    const int nb = size[gf.tanB];
    const int hLo = lo[gf.axis];
    const int hHi = lo[gf.axis] + size[gf.axis] - 1;
    std::uint32_t placed = 0;
    for (int bj = 0; bj < nb; bj += 2) {
        for (int bi = 0; bi < na; bi += 2) {
            const std::uint32_t h = hash3(salt, static_cast<std::uint32_t>(bi),
                                          static_cast<std::uint32_t>(bj));
            bool done = false;
            for (std::uint32_t t = 0; t < 4u && !done; ++t) {
                const std::uint32_t q = (h + t) & 3u;
                const int i = bi + static_cast<int>(q & 1u);
                const int j = bj + static_cast<int>(q >> 1);
                if (i >= na || j >= nb) continue;
                const int ca = lo[gf.tanA] + i;
                const int cb = lo[gf.tanB] + j;
                if (cl_near_lift(ca, cb, kFastShaftR)) continue;
                for (const auto& s : kClFootSubs) {
                    if (done) break;
                    cl_column_feet(world, gf, ca, cb, s[0], s[1], hLo, hHi,
                                   [&](const int (&foot)[3]) {
                                       if (!cl_body_free(world.grid(), gf, foot))
                                           return false;
                                       if (spawn_point(out,
                                                       place_of_atoms(foot[0], foot[1],
                                                                      foot[2]),
                                                       SpawnWho::Resident))
                                           ++placed;
                                       done = true;
                                       return true;
                                   });
                }
            }
        }
    }
    return placed;
}

std::uint32_t cl_mob_points(const World& world, const GravityFrame& gf,
                            const CollectorPlan& plan,
                            const std::vector<RoomBox>& rooms,
                            std::uint32_t salt, SpawnPoints& out) {
    const int blocks = kMacroDim / kClMobBlock;
    std::uint32_t placed = 0;
    for (int bj = 0; bj < blocks; ++bj) {
        for (int bi = 0; bi < blocks; ++bi) {
            int heights[kClMobPerBlock] = {};
            int got = 0;
            const std::uint32_t h0 = hash3(salt, static_cast<std::uint32_t>(bi),
                                           static_cast<std::uint32_t>(bj));
            for (std::uint32_t t = 0; t < kClMobTries && got < kClMobPerBlock; ++t) {
                const std::uint32_t h = hash_u32(h0 + t * 0x9E3779B9u);
                const int ca = bi * kClMobBlock + static_cast<int>(h & 7u);
                const int cb = bj * kClMobBlock + static_cast<int>((h >> 3) & 7u);
                if (cl_near_lift(ca, cb, kClLiftClear - 1)) continue;
                if (cl_in_vat(ca, cb)) continue;
                cl_column_feet(
                    world, gf, ca, cb, 4, 4, kClMobLoZ, kVaultTopZ,
                    [&](const int (&foot)[3]) {
                        const int fc[3] = {wrapi(foot[0] >> 3, kMacroDim),
                                           wrapi(foot[1] >> 3, kMacroDim),
                                           wrapi(foot[2] >> 3, kMacroDim)};
                        if (!in_collector_void(plan, fc[0], fc[1], fc[2])) return false;
                        for (const RoomBox& b : rooms)
                            if (cl_box_has(b, fc)) return false;
                        for (int q = 0; q < got; ++q)
                            if (std::abs(heights[q] - fc[gf.axis]) < 2) return false;
                        const std::uint16_t fit = cl_free_box(world.grid(), gf, foot);
                        if (fit == 0) return false;
                        if (spawn_point(out, place_of_atoms(foot[0], foot[1], foot[2]),
                                        SpawnWho::Mob, fit))
                            ++placed;
                        heights[got++] = fc[gf.axis];
                        return got >= kClMobPerBlock;
                    });
            }
        }
    }
    return placed;
}

}

std::uint32_t collector_points(const World& world, int number, std::uint32_t seed,
                               SpawnPoints& out) {
    const GravityFrame gf = regime_frame(kCollectorGravity);
    const CollectorPlan plan = build_collector_plan(seed, number);
    const std::uint32_t salt = hash_u32(plan.salt ^ 0x7015F00Du);
    std::vector<RoomBox> rooms;
    std::uint32_t residents = 0;
    std::uint32_t count = 0;
    std::uint32_t roomsWith = 0;
    cl_room_plan(number, seed,
                 [&](const RoomBox* boxes, int n, std::uint16_t,
                     const std::int16_t*) {
                     std::uint32_t placed = 0;
                     for (int i = 0; i < n; ++i) {
                         placed += cl_box_points(
                             world, gf, boxes[i],
                             hash3(salt, count, static_cast<std::uint32_t>(i)), out);
                         rooms.push_back(boxes[i]);
                     }
                     residents += placed;
                     ++count;
                     if (placed != 0) ++roomsWith;
                 });
    const std::uint32_t mobs = cl_mob_points(world, gf, plan, rooms, salt, out);
    std::printf("[collector] точки: жителей %u в %u комнатах из %u, мобов %u\n",
                residents, roomsWith, count, mobs);
    return residents + mobs;
}

}
