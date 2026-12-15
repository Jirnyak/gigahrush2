#include "game/floors/reactor/reactor.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga::game {

namespace {

struct ReaMats {
    CellType acid;
    CellType ceramic;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType glass;
    CellType neon_tube;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType rubber_floor;
    CellType rust;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
};

const ReaMats& rea_mats() {
    static const ReaMats m{
        material_row("acid"),
        material_row("ceramic"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("glass"),
        material_row("neon_tube"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kReaDimG = kMacroDim;
inline constexpr int kReaTierCount = 2;
inline constexpr int kReaTierWalkZ[kReaTierCount] = {3, 14};
inline constexpr int kReaRoomH = 3;
inline constexpr int kReaVaultCeilZ = 26;
inline constexpr int kReaRoofTopZ = 29;
inline constexpr int kReaLiftHalf = 5;
inline constexpr int kReaTowerHalf = 4;

inline constexpr std::uint64_t kReaAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kReaGrateBars = 0xFF81A58181A581FFull;
inline constexpr std::uint64_t kReaWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kReaWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kReaEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kReaEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kReaEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kReaEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kReaMidY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kReaFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kReaConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kReaRailPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kReaRailPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kReaRailPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kReaRailPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kReaBusX = 0x000000FF000000FFull;
inline constexpr std::uint64_t kReaBusY = 0x2424242424242424ull;

inline constexpr int kReaStepH2[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline constexpr int kReaStepH3[32] = {
    0, 1, 1, 2, 3, 4, 4, 5,
    6, 7, 7, 8, 9, 10, 10, 11,
    12, 13, 13, 14, 15, 16, 16, 17,
    18, 19, 19, 20, 21, 22, 22, 23,
};

inline std::uint8_t rea_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask rea_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kReaWallX34 : kReaWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool rea_is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int rea_tower_half(int nx, int ny) {
    return rea_is_lift_tower(nx, ny) ? kReaLiftHalf : kReaTowerHalf;
}

enum : std::uint8_t {
    kReaRoleControlBridge = 0,
    kReaRoleBioLab = 1,
    kReaRoleDecontam = 2,
    kReaRoleDataVault = 3,
    kReaRoleCanteen = 4,
    kReaRoleStaffQuarters = 5,
    kReaRoleEquipStore = 6,
};

struct ReaBayPlan {
    bool isReactorWell = false;
    std::uint8_t labNorthRole[kReaTierCount] = {};
    std::uint8_t labSouthRole[kReaTierCount] = {};
};

struct ReaPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kReaTierCount] = {};
    ReaBayPlan bays[kLatticeDim][kLatticeDim];
};

void rea_build_plan(ReaPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0x5EAC7015u);
    if (p.salt == 0u) p.salt = 0x5EAC7015u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = rea_is_lift_tower(nx, ny);
            for (int t = 0; t < kReaTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kReaRoleControlBridge;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 37 + nx * 23 + t * 59) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kReaRoleBioLab
                        : (slot == 1 ? kReaRoleDecontam : kReaRoleEquipStore);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kReaRoleDataVault
                        : (slot == 1 ? kReaRoleCanteen : kReaRoleStaffQuarters);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            ReaBayPlan& bp = p.bays[by][bx];
            bp.isReactorWell = ((bx + by) & 1) == 0;
            for (int t = 0; t < kReaTierCount; ++t) {
                bp.labNorthRole[t] = kReaRoleEquipStore;
                bp.labSouthRole[t] =
                    t == 0 ? kReaRoleDataVault : kReaRoleCanteen;
            }
        }
    }
}

void rea_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kReaWallX34 : kReaWallY34;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, mat);
}

void rea_stamp_window_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, int axis, CellType frameMat) {
    const std::uint64_t pat = axis == 0 ? kReaWallX34 : kReaWallY34;
    for (int wz = 0; wz < 6; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, rea_mats().glass);
    for (int wz = 6; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, frameMat);
}

void rea_stamp_catwalk_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kReaAllBits : kReaGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kReaAllBits
        : (kReaGrateBars & (kReaEdgeY0 | kReaEdgeY7 | kReaMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, rea_mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits, rea_mats().tread);
}

void rea_stamp_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                    int walkZ, std::uint64_t edgeBits,
                    std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, rea_mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, rea_mats().rust);
    put_bits(g, sm, x, y, walkZ, 2, postBits, rea_mats().rust);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, rea_mats().tin);
}

void rea_stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kReaFixture4x4, rea_mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kReaConduit2x2,
                     rea_mats().pipe_metal);
    }
}

void rea_stamp_busbar_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, int axis, bool insulator, bool cerAccent) {
    const std::uint64_t pat = axis == 0 ? kReaBusX : kReaBusY;
    const CellType mat = insulator ? rea_mats().ceramic : rea_mats().pipe_metal;
    put_bits(g, sm, x, y, z, 3, pat, mat);
    put_bits(g, sm, x, y, z, 4, pat, mat);
    if (cerAccent) {
        put_bits(g, sm, x, y, z, 5, kReaConduit2x2, rea_mats().ceramic);
    }
}

void rea_pour_coolant_cell(World& world, int x, int y, int z, CellType mat) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    if (!world.grid().mask(wx, wy, wz).empty()) return;
    for (int b = 0; b < kSubVoxels; ++b)
        put_atom(world, wx, wy, wz, b & 7, (b >> 3) & 7, b >> 6, mat);
}

bool rea_in_coolant_trench(const ReaPlan& plan, int x, int y) {
    const int bx = lattice_axis_of(x);
    const int by = lattice_axis_of(y);
    const int ox = lattice_coord(bx);
    const int oy = lattice_coord(by);
    int u = wrap_delta(ox, x, kReaDimG);
    int v = wrap_delta(oy, y, kReaDimG);
    int qbx = bx;
    int qby = by;
    if (u < 0) {
        u += kLatticeSpacing;
        qbx = (bx + kLatticeDim - 1) & (kLatticeDim - 1);
    }
    if (v < 0) {
        v += kLatticeSpacing;
        qby = (by + kLatticeDim - 1) & (kLatticeDim - 1);
    }
    if (!plan.bays[qby][qbx].isReactorWell) return false;
    if (u < 11 || u > 20 || v < 11 || v > 20) return false;
    if (u >= 13 && u <= 18 && v >= 13 && v <= 18) return false;
    if (u == 15 || u == 16 || v == 15 || v == 16) return false;
    const int du = u < 16 ? (15 - u) : (u - 16);
    const int dv = v < 16 ? (15 - v) : (v - 16);
    return (du + dv) <= 6;
}

void rea_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm,
                           const ReaPlan& plan) {
    const CellType conc = rea_mats().concrete;
    const CellType rub = rea_mats().rubber_floor;
    const CellType wtile = rea_mats().white_ceramic_tile;
    const CellType ctile = rea_mats().ceramic_tile;

    for (int z = 0; z <= 1; ++z) {
        for (int y = 0; y < kReaDimG; ++y)
            for (int x = 0; x < kReaDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }
    for (int y = 0; y < kReaDimG; ++y) {
        for (int x = 0; x < kReaDimG; ++x) {
            if (rea_in_coolant_trench(plan, x, y)) {
                for (int wz = 0; wz <= 3; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kReaAllBits, conc);
                put_bits(g, sm, x, y, 2, 4, kReaAllBits, ctile);
            } else {
                const bool gridLine = ((x & 7) == 0) || ((y & 7) == 0);
                for (int wz = 0; wz < 7; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kReaAllBits, conc);
                put_bits(g, sm, x, y, 2, 7, kReaAllBits,
                         gridLine ? wtile : rub);
            }
        }
    }
    for (int z = kReaVaultCeilZ; z <= kReaRoofTopZ; ++z) {
        for (int y = 0; y < kReaDimG; ++y)
            for (int x = 0; x < kReaDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }
}

void rea_stamp_dome_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType conc = rea_mats().concrete;
    const CellType pconc = rea_mats().painted_concrete;
    const CellType tin = rea_mats().tin;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            for (int v = 6; v <= 26; ++v) {
                const int dv = v - 16;
                for (int u = 6; u <= 26; ++u) {
                    const int du = u - 16;
                    const int r2 = du * du + dv * dv;
                    const int domeZ = r2 >= 100 ? 22 : (r2 >= 52 ? 23 : (r2 >= 20 ? 24 : 25));
                    const bool isRib = (du == 0 || dv == 0 || du == dv || du == -dv);
                    const int lowZ = isRib && domeZ > 22 ? (domeZ - 1) : domeZ;
                    for (int z = lowZ; z < kReaVaultCeilZ; ++z) {
                        const CellType mat =
                            (isRib && z == lowZ) ? tin : pconc;
                        put_cell(g, sm, ox + u, oy + v, z, mat);
                    }
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int u0 = rea_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           rea_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const bool isRib = (u == 10 || u == 16 || u == 22);
                for (int dy = -2; dy <= 2; ++dy) {
                    const int ady = dy < 0 ? -dy : dy;
                    const int lowZ = ady == 2 ? 23 : (isRib ? 24 : 25);
                    for (int z = lowZ; z < kReaVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + u, cy + dy, z,
                                 (isRib && z == lowZ) ? tin : conc);
                    }
                }
            }
            const int v0 = rea_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           rea_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const bool isRib = (v == 10 || v == 16 || v == 22);
                for (int dx = -2; dx <= 2; ++dx) {
                    const int adx = dx < 0 ? -dx : dx;
                    const int lowZ = adx == 2 ? 23 : (isRib ? 24 : 25);
                    for (int z = lowZ; z < kReaVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + dx, cy + v, z,
                                 (isRib && z == lowZ) ? tin : conc);
                    }
                }
            }
        }
    }
}

void rea_stamp_control_bridge(MacroGrid& g, SubField<CellType>& sm, int cx,
                              int cy) {
    const int hw = kReaLiftHalf;
    const int inW = hw - 1;
    const CellType conc = rea_mats().concrete;
    const CellType pconc = rea_mats().painted_concrete;
    const CellType rub = rea_mats().rubber_floor;
    const CellType wtile = rea_mats().white_ceramic_tile;
    const CellType tread = rea_mats().tread;
    const CellType tin = rea_mats().tin;
    const CellType glass = rea_mats().glass;
    const CellType pipe = rea_mats().pipe_metal;
    const CellType neon = rea_mats().neon_tube;

    for (int z = 2; z < kReaVaultCeilZ; ++z) {
        for (int sy : {-hw, hw}) {
            for (int sx : {-hw, hw}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? tin : conc);
            }
        }
    }

    for (int t = 0; t < kReaTierCount; ++t) {
        const int wz0 = kReaTierWalkZ[t];
        const int fz = wz0 - 1;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                    dy >= -kFastShaftR && dy <= kFastShaftR) {
                    continue;
                }
                const bool edgeTrim =
                    (dx == -inW || dx == inW || dy == -inW || dy == inW);
                const bool innerBand = (dx == -2 || dx == 2 || dy == -2 || dy == 2);
                const CellType topMat =
                    edgeTrim ? tread : (innerBand ? wtile : rub);
                if (t == 1) {
                    for (int wz = 0; wz < 6; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kReaAllBits,
                                 conc);
                    put_bits(g, sm, cx + dx, cy + dy, fz, 6, kReaAllBits, tin);
                    put_bits(g, sm, cx + dx, cy + dy, fz, 7, kReaAllBits,
                             topMat);
                } else {
                    put_bits(g, sm, cx + dx, cy + dy, fz, 7, kReaAllBits,
                             topMat);
                }
            }
        }

        for (int d = -1; d <= 1; ++d) {
            if (t == 1) {
                rea_stamp_catwalk_cell(g, sm, cx + hw, cy + d, wz0, true);
                rea_stamp_catwalk_cell(g, sm, cx - hw, cy + d, wz0, true);
                rea_stamp_catwalk_cell(g, sm, cx + d, cy + hw, wz0, true);
                rea_stamp_catwalk_cell(g, sm, cx + d, cy - hw, wz0, true);
            } else {
                put_bits(g, sm, cx + hw, cy + d, fz, 7, kReaAllBits, tread);
                put_bits(g, sm, cx - hw, cy + d, fz, 7, kReaAllBits, tread);
                put_bits(g, sm, cx + d, cy + hw, fz, 7, kReaAllBits, tread);
                put_bits(g, sm, cx + d, cy - hw, fz, 7, kReaAllBits, tread);
            }
        }

        for (int d = -inW; d <= inW; ++d) {
            auto stamp_side = [&](int wx, int wy, int axis) {
                if (d == 0) {
                    if (t == 1) {
                        put_cell(g, sm, wx, wy, fz, conc);
                    }
                    rea_stamp_thin_wall(g, sm, wx, wy, wz0 + 2, axis,
                                        rea_mats().door_hermetic);
                    return;
                }
                const std::uint64_t pat = axis == 0 ? kReaWallX34 : kReaWallY34;
                if (t == 1) {
                    put_cell(g, sm, wx, wy, fz, conc);
                }
                for (int wz = 0; wz < 4; ++wz)
                    put_bits(g, sm, wx, wy, wz0, wz, pat, pconc);
                put_bits(g, sm, wx, wy, wz0, 4, pat, tin);
                for (int wz = 5; wz < kSubDim; ++wz)
                    put_bits(g, sm, wx, wy, wz0, wz, pat, glass);
                rea_stamp_thin_wall(g, sm, wx, wy, wz0 + 1, axis, glass);
                rea_stamp_window_wall(g, sm, wx, wy, wz0 + 2, axis, tin);
            };
            stamp_side(cx + hw, cy + d, 0);
            stamp_side(cx - hw, cy + d, 0);
            stamp_side(cx + d, cy + hw, 1);
            stamp_side(cx + d, cy - hw, 1);
            const int transomLo = wz0 + 3;
            const int transomHi = (t == 0 ? 8 : 19);
            for (int tz = transomLo; tz <= transomHi; ++tz) {
                rea_stamp_thin_wall(g, sm, cx + hw, cy + d, tz, 0, glass);
                rea_stamp_thin_wall(g, sm, cx - hw, cy + d, tz, 0, glass);
                rea_stamp_thin_wall(g, sm, cx + d, cy + hw, tz, 1, glass);
                rea_stamp_thin_wall(g, sm, cx + d, cy - hw, tz, 1, glass);
            }
        }

        const int beamZ = t == 0 ? 9 : 20;
        for (int d = -inW; d <= inW; ++d) {
            const CellType bMat = ((d & 1) == 0 ? pipe : tin);
            put_cell(g, sm, cx + hw, cy + d, beamZ, bMat);
            put_cell(g, sm, cx - hw, cy + d, beamZ, bMat);
            put_cell(g, sm, cx + d, cy + hw, beamZ, bMat);
            put_cell(g, sm, cx + d, cy - hw, beamZ, bMat);
        }
        (void)neon;
        if (t == 1) {
            rea_stamp_pendant_boom(g, sm, cx + 3, cy + 3, 20, kReaVaultCeilZ);
            rea_stamp_pendant_boom(g, sm, cx - 3, cy - 3, 20, kReaVaultCeilZ);
            rea_stamp_pendant_boom(g, sm, cx + 3, cy - 3, 20, kReaVaultCeilZ);
            rea_stamp_pendant_boom(g, sm, cx - 3, cy + 3, 20, kReaVaultCeilZ);
        }
    }
}

void rea_stamp_lab_tower(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                         int halfW, bool eastDoor, bool westDoor,
                         bool northDoor, bool southDoor,
                         const std::uint8_t (&roles)[kReaTierCount]) {
    const int inW = halfW - 1;
    const CellType conc = rea_mats().concrete;
    const CellType pconc = rea_mats().painted_concrete;
    const CellType wtile = rea_mats().white_ceramic_tile;
    const CellType ctile = rea_mats().ceramic_tile;
    const CellType tin = rea_mats().tin;

    for (int t = 0; t < kReaTierCount; ++t) {
        const int wz0 = kReaTierWalkZ[t];
        const int fz = wz0 - 1;
        const int ceilZ = wz0 + kReaRoomH;
        const std::uint8_t role = roles[t];

        CellType flMat = rea_mats().rubber_floor;
        if (role == kReaRoleBioLab)
            flMat = wtile;
        else if (role == kReaRoleDecontam)
            flMat = ctile;
        else if (role == kReaRoleCanteen || role == kReaRoleStaffQuarters)
            flMat = rea_mats().dirty_concrete;
        else if (role == kReaRoleEquipStore)
            flMat = rea_mats().dirty_concrete;

        CellType wallSkin = pconc;
        if (role == kReaRoleBioLab)
            wallSkin = wtile;
        else if (role == kReaRoleDecontam)
            wallSkin = ctile;
        else if (role == kReaRoleCanteen || role == kReaRoleStaffQuarters)
            wallSkin = pconc;
        else if (role == kReaRoleEquipStore)
            wallSkin = tin;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (t == 1) {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kReaAllBits,
                                 conc);
                }
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kReaAllBits, flMat);
                put_cell(g, sm, cx + dx, cy + dy, ceilZ, conc);
            }
        }

        const CellType thrMat = t == 0 ? rea_mats().rubber_floor
                                       : rea_mats().tread;
        if (eastDoor) {
            put_bits(g, sm, cx + halfW, cy, fz, 6, kReaAllBits, conc);
            put_bits(g, sm, cx + halfW, cy, fz, 7, kReaAllBits, thrMat);
        }
        if (westDoor) {
            put_bits(g, sm, cx - halfW, cy, fz, 6, kReaAllBits, conc);
            put_bits(g, sm, cx - halfW, cy, fz, 7, kReaAllBits, thrMat);
        }
        if (northDoor) {
            put_bits(g, sm, cx, cy + halfW, fz, 6, kReaAllBits, conc);
            put_bits(g, sm, cx, cy + halfW, fz, 7, kReaAllBits, thrMat);
        }
        if (southDoor) {
            put_bits(g, sm, cx, cy - halfW, fz, 6, kReaAllBits, conc);
            put_bits(g, sm, cx, cy - halfW, fz, 7, kReaAllBits, thrMat);
        }

        for (int z = wz0; z <= ceilZ; ++z) {
            const bool isDoorZ = (z == wz0 || z == wz0 + 1);
            const bool isWinZ = (z == wz0 + 1);
            const bool isLintelZ = (z == wz0 + 2);
            const bool isCeilSlab = (z == ceilZ);

            for (int d = -inW; d <= inW; ++d) {
                const bool isRibbonWin =
                    isWinZ && (d == -2 || d == -1 || d == 1 || d == 2);
                auto stamp_side = [&](int wx, int wy, int axis, bool hasDoor) {
                    if (isCeilSlab) {
                        rea_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                    } else if (hasDoor && d == 0 && isDoorZ) {
                        return;
                    } else if (hasDoor && d == 0 && isLintelZ) {
                        rea_stamp_thin_wall(g, sm, wx, wy, z, axis,
                                            rea_mats().door_hermetic);
                    } else if (isRibbonWin) {
                        rea_stamp_window_wall(g, sm, wx, wy, z, axis, pconc);
                    } else {
                        rea_stamp_thin_wall(g, sm, wx, wy, z, axis, wallSkin);
                    }
                };
                stamp_side(cx + halfW, cy + d, 0, eastDoor);
                stamp_side(cx - halfW, cy + d, 0, westDoor);
                stamp_side(cx + d, cy + halfW, 1, northDoor);
                stamp_side(cx + d, cy - halfW, 1, southDoor);
            }
        }
    }

    for (int z = 2; z < kReaVaultCeilZ; ++z) {
        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? tin : conc);
            }
        }
        if ((z >= 7 && z <= 13) || z >= 18) {
            const CellType band = (z & 3) == 0 ? tin : pconc;
            for (int d = -inW; d <= inW; ++d) {
                rea_stamp_thin_wall(g, sm, cx + halfW, cy + d, z, 0, band);
                rea_stamp_thin_wall(g, sm, cx - halfW, cy + d, z, 0, band);
                rea_stamp_thin_wall(g, sm, cx + d, cy + halfW, z, 1, band);
                rea_stamp_thin_wall(g, sm, cx + d, cy - halfW, z, 1, band);
            }
        }
    }
}

void rea_stamp_arteries(MacroGrid& g, SubField<CellType>& sm) {
    const int wz1 = kReaTierWalkZ[1];
    const CellType rub = rea_mats().rubber_floor;
    const CellType tread = rea_mats().tread;
    const CellType wtile = rea_mats().white_ceramic_tile;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int u0 = rea_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           rea_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 1, 2, 7, kReaAllBits, tread);
                put_bits(g, sm, x, cy, 2, 7, kReaAllBits, wtile);
                put_bits(g, sm, x, cy + 1, 2, 7, kReaAllBits, rub);
                put_bits(g, sm, x, cy + 2, 2, 7, kReaAllBits, tread);

                const bool branchOpen = (u == 15 || u == 16);
                const bool beamSlot = (u == 10 || u == 16 || u == 22);
                const bool solidDeck = (u == u0 || u == u1 || beamSlot);
                rea_stamp_catwalk_cell(g, sm, x, cy, wz1, solidDeck);
                rea_stamp_catwalk_cell(g, sm, x, cy + 1, wz1, solidDeck);
                if (!branchOpen) {
                    rea_stamp_rail(g, sm, x, cy, wz1, kReaEdgeY0,
                                   kReaRailPostsY0);
                    rea_stamp_rail(g, sm, x, cy + 1, wz1, kReaEdgeY7,
                                   kReaRailPostsY7);
                }
                rea_stamp_busbar_cell(g, sm, x, cy, 9, 0, beamSlot, u == 16);
                rea_stamp_busbar_cell(g, sm, x, cy + 1, 21, 0, beamSlot,
                                      u == 16);
                if (beamSlot) {
                    rea_stamp_pendant_boom(g, sm, x, cy, 7, 13);
                    rea_stamp_pendant_boom(g, sm, x, cy + 1, 19, 24);
                }
            }

            const int v0 = rea_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           rea_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 1, y, 2, 7, kReaAllBits, tread);
                put_bits(g, sm, cx, y, 2, 7, kReaAllBits, wtile);
                put_bits(g, sm, cx + 1, y, 2, 7, kReaAllBits, rub);
                put_bits(g, sm, cx + 2, y, 2, 7, kReaAllBits, tread);

                const bool sideOpen = (v == 15 || v == 16);
                const bool beamSlot = (v == 10 || v == 16 || v == 22);
                const bool solidDeck = (v == v0 || v == v1 || beamSlot);
                rea_stamp_catwalk_cell(g, sm, cx, y, wz1, solidDeck);
                rea_stamp_catwalk_cell(g, sm, cx + 1, y, wz1, solidDeck);
                if (!sideOpen) {
                    rea_stamp_rail(g, sm, cx, y, wz1, kReaEdgeX0,
                                   kReaRailPostsX0);
                    rea_stamp_rail(g, sm, cx + 1, y, wz1, kReaEdgeX7,
                                   kReaRailPostsX7);
                }
                rea_stamp_busbar_cell(g, sm, cx, y, 9, 1, beamSlot, v == 16);
                rea_stamp_busbar_cell(g, sm, cx + 1, y, 21, 1, beamSlot,
                                      v == 16);
                if (beamSlot) {
                    rea_stamp_pendant_boom(g, sm, cx, y, 7, 13);
                    rea_stamp_pendant_boom(g, sm, cx + 1, y, 19, 24);
                }
            }
        }
    }
}

void rea_stamp_active_core_column(MacroGrid& g, SubField<CellType>& sm, int ox,
                                  int oy) {
    const CellType conc = rea_mats().concrete;
    const CellType tin = rea_mats().tin;
    const CellType cer = rea_mats().ceramic;
    const CellType pipe = rea_mats().pipe_metal;
    const CellType neon = rea_mats().neon_tube;
    const CellType glass = rea_mats().glass;

    for (int z = 3; z <= 22; ++z) {
        const bool ringZ = (z == 3 || z == 6 || z == 14 || z == 22);
        const bool coolantZ = (z == 4 || z == 5 || z == 15 || z == 16);
        for (int dv = 0; dv < 6; ++dv) {
            const int v = 13 + dv;
            for (int du = 0; du < 6; ++du) {
                const int u = 13 + du;
                const int x = ox + u;
                const int y = oy + v;
                const bool corner = (du == 0 || du == 5) && (dv == 0 || dv == 5);
                if (corner) {
                    if (z == 3 || z == 14 || z == 22) {
                        put_cell(g, sm, x, y, z, pipe);
                    } else {
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, kReaConduit2x2, pipe);
                    }
                    continue;
                }
                const bool fuelSlot =
                    ((du == 1 && dv == 2) || (du == 4 && dv == 3) ||
                     (du == 2 && dv == 4) || (du == 3 && dv == 1));
                if (fuelSlot && coolantZ) {
                    continue;
                }
                if (fuelSlot && (z == 3 || z == 13 || z == 14)) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kReaFixture4x4, cer);
                    continue;
                }
                const bool glassWin =
                    ((du == 0 && dv == 2) || (du == 5 && dv == 3)) && coolantZ;
                if (glassWin) {
                    put_cell(g, sm, x, y, z, glass);
                    continue;
                }
                const bool centerRod = (du == 2 || du == 3) &&
                                       (dv == 2 || dv == 3);
                if (centerRod) {
                    const CellType rodMat =
                        (z == 4 || z == 15) ? neon : ((z & 1) == 0 ? tin : cer);
                    put_cell(g, sm, x, y, z, rodMat);
                    continue;
                }
                const bool outerEdge = (du == 0 || du == 5 || dv == 0 || dv == 5);
                if (ringZ && outerEdge) {
                    put_cell(g, sm, x, y, z, tin);
                } else if (z == 3 || z == 14 || z == 22) {
                    put_cell(g, sm, x, y, z, conc);
                } else if (outerEdge) {
                    put_cell(g, sm, x, y, z, (z & 1) == 0 ? conc : cer);
                } else {
                    put_cell(g, sm, x, y, z, (z & 1) == 0 ? conc : pipe);
                }
            }
        }
    }
}

void rea_stamp_reactor_well_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy) {
    const CellType conc = rea_mats().concrete;
    const CellType rub = rea_mats().rubber_floor;
    const CellType wtile = rea_mats().white_ceramic_tile;
    const CellType tread = rea_mats().tread;
    const CellType tin = rea_mats().tin;

    for (int v = 6; v <= 26; ++v) {
        for (int u = 6; u <= 26; ++u) {
            if (u >= 11 && u <= 20 && v >= 11 && v <= 20) {
                if (u >= 13 && u <= 18 && v >= 13 && v <= 18) continue;
                const bool crossBridge = (u == 15 || u == 16 || v == 15 || v == 16);
                const int du = u < 16 ? (15 - u) : (u - 16);
                const int dv = v < 16 ? (15 - v) : (v - 16);
                if (!crossBridge && (du + dv) <= 6) continue;
                put_bits(g, sm, ox + u, oy + v, 2, 7, kReaAllBits,
                         crossBridge ? tread : wtile);
                continue;
            }
            const bool cross = (u == 15 || u == 16 || v == 15 || v == 16);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kReaAllBits,
                     cross ? wtile : rub);
        }
    }

    for (const auto& p : std::array<std::array<int, 2>, 4>{{
             {9, 13}, {22, 18}, {9, 18}, {22, 13}}}) {
        put_cell(g, sm, ox + p[0], oy + p[1], 3, conc);
        put_cell(g, sm, ox + p[0], oy + p[1], 4, tin);
    }

    rea_stamp_active_core_column(g, sm, ox, oy);

    const int wz1 = kReaTierWalkZ[1];
    for (int v = 10; v <= 21; ++v) {
        for (int u = 10; u <= 21; ++u) {
            if (u >= 13 && u <= 18 && v >= 13 && v <= 18) continue;
            const bool outerN = (v == 21);
            const bool outerS = (v == 10);
            const bool outerE = (u == 21);
            const bool outerW = (u == 10);
            const bool innerEdge =
                (u == 12 || u == 19) && (v >= 12 && v <= 19) ||
                (v == 12 || v == 19) && (u >= 12 && u <= 19);
            rea_stamp_catwalk_cell(g, sm, ox + u, oy + v, wz1, true);
            const bool bridgeOpenX = (v == 15 || v == 16);
            const bool bridgeOpenY = (u == 15 || u == 16);
            if (outerS && !bridgeOpenY)
                rea_stamp_rail(g, sm, ox + u, oy + v, wz1, kReaEdgeY0,
                               kReaRailPostsY0);
            if (outerN && !bridgeOpenY)
                rea_stamp_rail(g, sm, ox + u, oy + v, wz1, kReaEdgeY7,
                               kReaRailPostsY7);
            if (outerW && !bridgeOpenX)
                rea_stamp_rail(g, sm, ox + u, oy + v, wz1, kReaEdgeX0,
                               kReaRailPostsX0);
            if (outerE && !bridgeOpenX)
                rea_stamp_rail(g, sm, ox + u, oy + v, wz1, kReaEdgeX7,
                               kReaRailPostsX7);
            if (innerEdge) {
                if (u == 12 && v >= 13 && v <= 18)
                    rea_stamp_rail(g, sm, ox + u, oy + v, wz1, kReaEdgeX7,
                                   kReaRailPostsX7);
                if (u == 19 && v >= 13 && v <= 18)
                    rea_stamp_rail(g, sm, ox + u, oy + v, wz1, kReaEdgeX0,
                                   kReaRailPostsX0);
                if (v == 12 && u >= 13 && u <= 18)
                    rea_stamp_rail(g, sm, ox + u, oy + v, wz1, kReaEdgeY7,
                                   kReaRailPostsY7);
                if (v == 19 && u >= 13 && u <= 18)
                    rea_stamp_rail(g, sm, ox + u, oy + v, wz1, kReaEdgeY0,
                                   kReaRailPostsY0);
            }
        }
    }

    for (int u = 2; u <= 9; ++u) {
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz1, u >= 8);
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz1, u >= 8);
        rea_stamp_rail(g, sm, ox + u, oy + 15, wz1, kReaEdgeY0,
                       kReaRailPostsY0);
        rea_stamp_rail(g, sm, ox + u, oy + 16, wz1, kReaEdgeY7,
                       kReaRailPostsY7);
    }
    for (int u = 22; u <= 30; ++u) {
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz1, u <= 23);
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz1, u <= 23);
        rea_stamp_rail(g, sm, ox + u, oy + 15, wz1, kReaEdgeY0,
                       kReaRailPostsY0);
        rea_stamp_rail(g, sm, ox + u, oy + 16, wz1, kReaEdgeY7,
                       kReaRailPostsY7);
    }
    for (int v = 2; v <= 9; ++v) {
        rea_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz1, v >= 8);
        rea_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz1, v >= 8);
        rea_stamp_rail(g, sm, ox + 15, oy + v, wz1, kReaEdgeX0,
                       kReaRailPostsX0);
        rea_stamp_rail(g, sm, ox + 16, oy + v, wz1, kReaEdgeX7,
                       kReaRailPostsX7);
    }
    for (int v = 22; v <= 30; ++v) {
        rea_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz1, v <= 23);
        rea_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz1, v <= 23);
        rea_stamp_rail(g, sm, ox + 15, oy + v, wz1, kReaEdgeX0,
                       kReaRailPostsX0);
        rea_stamp_rail(g, sm, ox + 16, oy + v, wz1, kReaEdgeX7,
                       kReaRailPostsX7);
    }

    for (int p : {10, 21}) {
        rea_stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 13);
        rea_stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 13);
        rea_stamp_pendant_boom(g, sm, ox + p, oy + 16, 20, 24);
        rea_stamp_pendant_boom(g, sm, ox + 16, oy + p, 20, 24);
    }
}

void rea_stamp_lab_stair_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                             int oy) {
    const CellType conc = rea_mats().concrete;
    const CellType dconc = rea_mats().dirty_concrete;
    const CellType rub = rea_mats().rubber_floor;
    const CellType wtile = rea_mats().white_ceramic_tile;
    const CellType tread = rea_mats().tread;
    const CellType tin = rea_mats().tin;
    const CellType pconc = rea_mats().painted_concrete;

    for (int v = 6; v <= 26; ++v) {
        for (int u = 6; u <= 26; ++u) {
            const bool aisle = (u == 15 || u == 16 || v == 15 || v == 16);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kReaAllBits,
                     aisle ? wtile : rub);
        }
    }

    for (int u = 8; u <= 11; ++u) {
        rea_stamp_thin_wall(g, sm, ox + u, oy + 20, 3, 1, pconc);
        rea_stamp_thin_wall(g, sm, ox + u, oy + 20, 4, 1, tin);
        rea_stamp_thin_wall(g, sm, ox + u, oy + 24, 3, 1, pconc);
        rea_stamp_thin_wall(g, sm, ox + u, oy + 24, 4, 1, tin);
    }

    const int x0 = ox + 6;
    const int y0 = oy + 13;
    for (int z = 2; z <= 13; ++z) {
        put_cell(g, sm, x0, y0 - 1, z, (z & 3) == 0 ? tin : conc);
        put_cell(g, sm, x0, y0 + 4, z, (z & 3) == 0 ? tin : conc);
        put_cell(g, sm, x0 + 7, y0 - 1, z, (z & 3) == 0 ? tin : conc);
        put_cell(g, sm, x0 + 7, y0 + 4, z, (z & 3) == 0 ? tin : conc);
    }

    for (int f = 0; f < 5; ++f) {
        const int wz = kReaTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        if (f > 0) {
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kReaAllBits,
                             dconc);
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kReaAllBits,
                             tread);
                }
            }
        }

        const int laneY = goPosX ? y0 : (y0 + 2);
        const int* stepH = (f == 4) ? kReaStepH3 : kReaStepH2;
        for (int t = 0; t < 32; ++t) {
            const int topH = wz * kSubDim + stepH[t];
            const int cs = t >> 3;
            const int inC = t & 7;
            const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
            const int sx = goPosX ? inC : (7 - inC);
            std::uint64_t colMask = 0ull;
            for (int sy = 0; sy < kSubDim; ++sy)
                colMask |= std::uint64_t{1} << (sy * kSubDim + sx);

            for (int row = 0; row < 2; ++row) {
                for (int th = topH - 1; th <= topH; ++th) {
                    const CellType mat = th == topH ? tread : dconc;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kReaTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 6, kReaAllBits,
                     dconc);
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 7, kReaAllBits,
                     tread);
        }
    }
    rea_stamp_catwalk_cell(g, sm, ox + 14, oy + 15, topZ, true);
    rea_stamp_catwalk_cell(g, sm, ox + 14, oy + 16, topZ, true);

    for (int v = 2; v <= 30; ++v) {
        rea_stamp_catwalk_cell(g, sm, ox + 15, oy + v, topZ,
                               v == 15 || v == 16 || v == 18 || v == 19);
        rea_stamp_catwalk_cell(g, sm, ox + 16, oy + v, topZ,
                               v == 15 || v == 16 || v == 18 || v == 19);
        const bool westOpen = (v == 15 || v == 16 || v == 18 || v == 19);
        const bool eastOpen = (v == 15 || v == 16);
        if (!westOpen)
            rea_stamp_rail(g, sm, ox + 15, oy + v, topZ, kReaEdgeX0,
                           kReaRailPostsX0);
        if (!eastOpen)
            rea_stamp_rail(g, sm, ox + 16, oy + v, topZ, kReaEdgeX7,
                           kReaRailPostsX7);
    }
    for (int u = 17; u <= 30; ++u) {
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 15, topZ, u == 22);
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 16, topZ, u == 22);
        if (u < 21 || u > 23)
            rea_stamp_rail(g, sm, ox + u, oy + 15, topZ, kReaEdgeY0,
                           kReaRailPostsY0);
        if (u < 21 || u > 23)
            rea_stamp_rail(g, sm, ox + u, oy + 16, topZ, kReaEdgeY7,
                           kReaRailPostsY7);
    }
    for (int u = 2; u <= 14; ++u) {
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 18, topZ, u <= 5);
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, u <= 5);
        if (u > 5)
            rea_stamp_rail(g, sm, ox + u, oy + 18, topZ, kReaEdgeY0,
                           kReaRailPostsY0);
        rea_stamp_rail(g, sm, ox + u, oy + 19, topZ, kReaEdgeY7,
                       kReaRailPostsY7);
    }
    for (int v = 15; v <= 17; ++v) {
        for (int u = 2; u <= 5; ++u)
            rea_stamp_catwalk_cell(g, sm, ox + u, oy + v, topZ, true);
    }
    for (int u = 21; u <= 23; ++u) {
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 13, topZ, true);
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 14, topZ, true);
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 17, topZ, true);
        rea_stamp_catwalk_cell(g, sm, ox + u, oy + 18, topZ, true);
    }

    rea_stamp_pendant_boom(g, sm, ox + 16, oy + 10, 19, 24);
    rea_stamp_pendant_boom(g, sm, ox + 16, oy + 22, 19, 24);
    rea_stamp_pendant_boom(g, sm, ox + 18, oy + 15, 7, 13);
}

void rea_pour_coolant_loops(World& world, const ReaPlan& plan) {
    const CellType cWater = rea_mats().water;
    const CellType cAcid = rea_mats().acid;
    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (!plan.bays[by][bx].isReactorWell) continue;
            for (int z : {4, 5, 15, 16}) {
                rea_pour_coolant_cell(world, ox + 14, oy + 15, z, cWater);
                rea_pour_coolant_cell(world, ox + 17, oy + 16, z, cWater);
                rea_pour_coolant_cell(world, ox + 15, oy + 17, z, cWater);
                rea_pour_coolant_cell(world, ox + 16, oy + 14, z, cWater);
            }
            for (int v = 11; v <= 20; ++v) {
                for (int u = 11; u <= 20; ++u) {
                    if (!rea_in_coolant_trench(plan, ox + u, oy + v)) continue;
                    const bool acidPocket =
                        (u == 13 && v == 12) || (u == 18 && v == 12) ||
                        (u == 13 && v == 19) || (u == 18 && v == 19);
                    const CellType cMat = acidPocket ? cAcid : cWater;
                    for (int sz = 5; sz <= 7; ++sz) {
                        for (int sy = 0; sy < kSubDim; ++sy) {
                            for (int sx = 0; sx < kSubDim; ++sx) {
                                put_atom(world, ox + u, oy + v, 2, sx, sy, sz,
                                         cMat);
                            }
                        }
                    }
                }
            }
        }
    }
}

void rea_paint_stains(World& world, const ReaPlan& plan) {
    const StainRGB grimeStain = stain_of(rea_mats().dirty_concrete, 55);
    std::vector<std::uint32_t> dirty;
    dirty.reserve(32);
    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (!plan.bays[by][bx].isReactorWell) continue;
            const std::uint32_t baySeed = hash_u32(
                plan.salt ^ static_cast<std::uint32_t>(by * 19 + bx * 29));
            const vec3 moatOrigin{
                (static_cast<float>(ox + 12) + 0.5f) * kCellSize,
                (static_cast<float>(oy + 12) + 0.5f) * kCellSize,
                3.0f * kCellSize};
            (void)stain_splat(world, moatOrigin, vec3{0.0f, 0.0f, -0.7f},
                              3.6f, 10, grimeStain, baySeed ^ 0x5EA0u, dirty);
        }
    }
}

void rea_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kReaRoleControlBridge:
            decl[kVerbStore] = 18;
            decl[kVerbDrink] = 12;
            decl[kVerbSocial] = 12;
            break;
        case kReaRoleBioLab:
            decl[kVerbShelter] = 20;
            decl[kVerbStore] = 18;
            decl[kVerbDrink] = 10;
            break;
        case kReaRoleDecontam:
            decl[kVerbDrink] = 20;
            decl[kVerbToilet] = 20;
            break;
        case kReaRoleDataVault:
            decl[kVerbShelter] = 22;
            decl[kVerbStore] = 20;
            decl[kVerbSocial] = 10;
            break;
        case kReaRoleCanteen:
            decl[kVerbEat] = 18;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 12;
            break;
        case kReaRoleStaffQuarters:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 12;
            break;
        case kReaRoleEquipStore:
            decl[kVerbStore] = 22;
            decl[kVerbSocial] = 8;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool rea_role_hermetic(std::uint8_t role) {
    return role == kReaRoleControlBridge || role == kReaRoleBioLab ||
           role == kReaRoleDataVault;
}

}

void reactor_declare_rules(World& world, int, const FloorSpec&, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kReactorGravity;
}

void reactor_apply_rules(World& world, int number, const FloorSpec&,
                         std::uint32_t seed) {
    ReaPlan plan;
    rea_build_plan(plan, seed, number);
    rea_pour_coolant_loops(world, plan);
    rea_paint_stains(world, plan);
}

void generate_reactor_floor(World& world, int number, const FloorSpec&,
                            std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kReaDimG; ++z)
        for (int y = 0; y < kReaDimG; ++y)
            for (int x = 0; x < kReaDimG; ++x) g.clear_cell(x, y, z);

    ReaPlan plan;
    rea_build_plan(plan, seed, number);

    sm.reserve_pages(240000);
    rea_stamp_base_strata(g, sm, plan);
    rea_stamp_dome_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            if (rea_is_lift_tower(nx, ny)) {
                rea_stamp_control_bridge(g, sm, cx, cy);
            } else {
                rea_stamp_lab_tower(g, sm, cx, cy, kReaTowerHalf, true, true,
                                    true, true, plan.towerRole[ny][nx]);
            }
        }
    }

    rea_stamp_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const ReaBayPlan& bp = plan.bays[by][bx];
            if (bp.isReactorWell) {
                rea_stamp_reactor_well_bay(g, sm, ox, oy);
            } else {
                rea_stamp_lab_stair_bay(g, sm, ox, oy);
                rea_stamp_lab_tower(g, sm, ox + 22, oy + 22, 3, false, false,
                                    false, true, bp.labNorthRole);
                rea_stamp_lab_tower(g, sm, ox + 22, oy + 9, 3, false, false,
                                    true, false, bp.labSouthRole);
            }
        }
    }
}

std::uint32_t reactor_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out) {
    ReaPlan plan;
    rea_build_plan(plan, seed, number);

    const SubMask leafX = rea_wall_section(0);
    const SubMask leafY = rea_wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int hw = rea_tower_half(nx, ny);
            for (int t = 0; t < kReaTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kReaTierWalkZ[t]);
                out.push_back(Doorway{rea_w8(cx + hw), rea_w8(cy),
                                      cz, 2u, 0u, leafX});
                out.push_back(Doorway{rea_w8(cx - hw), rea_w8(cy),
                                      cz, 2u, 0u, leafX});
                out.push_back(Doorway{rea_w8(cx), rea_w8(cy + hw),
                                      cz, 2u, 1u, leafY});
                out.push_back(Doorway{rea_w8(cx), rea_w8(cy - hw),
                                      cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isReactorWell) continue;
            for (int t = 0; t < kReaTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kReaTierWalkZ[t]);
                out.push_back(Doorway{rea_w8(ox + 22), rea_w8(oy + 19), cz, 2u,
                                      1u, leafY});
                out.push_back(Doorway{rea_w8(ox + 22), rea_w8(oy + 12), cz, 2u,
                                      1u, leafY});
                n += 2u;
            }
        }
    }
    return n;
}

std::uint32_t reactor_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec) {
    ReaPlan plan;
    rea_build_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = rea_is_lift_tower(nx, ny);
            for (int t = 0; t < kReaTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                rea_fill_declared(role, decl);
                const std::uint16_t tag =
                    rea_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kReaTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{rea_w8(cx - 4), rea_w8(cy - 4), z0, 9u, 3u,
                                kReaRoomH},
                        RoomBox{rea_w8(cx - 4), rea_w8(cy + 2), z0, 9u, 3u,
                                kReaRoomH},
                        RoomBox{rea_w8(cx - 4), rea_w8(cy - 1), z0, 3u, 3u,
                                kReaRoomH},
                        RoomBox{rea_w8(cx + 2), rea_w8(cy - 1), z0, 3u, 3u,
                                kReaRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{rea_w8(cx - 3), rea_w8(cy - 3), z0, 7u,
                                      7u, kReaRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const ReaBayPlan& bp = plan.bays[by][bx];
            if (bp.isReactorWell) {
                static constexpr int kWellGalleries[4][4] = {
                    {6, 8, 3, 17},
                    {24, 8, 3, 17},
                    {11, 6, 10, 4},
                    {11, 22, 10, 4},
                };
                for (int gi = 0; gi < 4; ++gi) {
                    const std::uint8_t role =
                        (gi & 1) == 0 ? kReaRoleEquipStore : kReaRoleCanteen;
                    rea_fill_declared(role, decl);
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, 0u);
                    const RoomBox box{
                        rea_w8(ox + kWellGalleries[gi][0]),
                        rea_w8(oy + kWellGalleries[gi][1]),
                        static_cast<std::uint8_t>(kReaTierWalkZ[0]),
                        static_cast<std::uint8_t>(kWellGalleries[gi][2]),
                        static_cast<std::uint8_t>(kWellGalleries[gi][3]),
                        kReaRoomH};
                    if (room_declare(out, &box, 1, 0u, owner, decl) != kNoRoom)
                        ++n;
                }
                continue;
            }
            for (int t = 0; t < kReaTierCount; ++t) {
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kReaTierWalkZ[t]);
                {
                    const std::uint8_t role = bp.labNorthRole[t];
                    rea_fill_declared(role, decl);
                    const std::uint16_t tag =
                        rea_role_hermetic(role) ? kRoomTagHermetic : 0u;
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, tag);
                    const RoomBox box{rea_w8(ox + 20), rea_w8(oy + 20), z0, 5u,
                                      5u, kReaRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
                {
                    const std::uint8_t role = bp.labSouthRole[t];
                    rea_fill_declared(role, decl);
                    const std::uint16_t tag =
                        rea_role_hermetic(role) ? kRoomTagHermetic : 0u;
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, tag);
                    const RoomBox box{rea_w8(ox + 20), rea_w8(oy + 7), z0, 5u,
                                      5u, kReaRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            }
        }
    }
    return n;
}

}
