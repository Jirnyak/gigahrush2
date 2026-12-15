#include "game/floors/infirmary/infirmary.h"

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

#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga::game {

namespace {

struct InfMats {
    CellType blood;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType glass;
    CellType lino;
    CellType painted_concrete;
    CellType parquet;
    CellType pipe_metal;
    CellType plaster;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
};

const InfMats& inf_mats() {
    static const InfMats m{
        material_row("blood"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("glass"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("parquet"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kInfDim = kMacroDim;
inline constexpr int kInfTierCount = 2;
inline constexpr int kInfTierWalkZ[kInfTierCount] = {3, 11};
inline constexpr int kInfRoomH = 3;
inline constexpr int kInfVaultCeilZ = 22;
inline constexpr int kInfRoofTopZ = 25;
inline constexpr int kInfLiftHalf = 6;
inline constexpr int kInfTowerHalf = 4;

inline constexpr std::uint64_t kInfAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kInfWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kInfWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kInfEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kInfEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kInfEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kInfEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kInfFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kInfPier6x6 = 0x007E7E7E7E7E7E00ull;
inline constexpr std::uint64_t kInfConduit2x2 = 0x0000001818000000ull;

inline constexpr int kInfStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline std::uint8_t inf_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask inf_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kInfWallX34 : kInfWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool inf_is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int inf_tower_half(int nx, int ny) {
    return inf_is_lift_tower(nx, ny) ? kInfLiftHalf : kInfTowerHalf;
}

enum : std::uint8_t {
    kInfRoleLiftReception = 0,
    kInfRoleOperatingTheater = 1,
    kInfRoleQuarantineWard = 2,
    kInfRoleSanitaryDecontam = 3,
    kInfRoleMedicalLab = 4,
    kInfRoleHospitalCanteen = 5,
    kInfRoleDutyQuarters = 6,
};

struct InfBayPlan {
    bool isQuarantineGallery = false;
    std::uint8_t annexRole[kInfTierCount] = {};
};

struct InfPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kInfTierCount] = {};
    InfBayPlan bays[kLatticeDim][kLatticeDim];
};

void inf_build_plan(InfPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0x1DF14A10u);
    if (p.salt == 0u) p.salt = 0x1DF14A10u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = inf_is_lift_tower(nx, ny);
            for (int t = 0; t < kInfTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kInfRoleLiftReception;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 31 + nx * 19 + t * 43) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kInfRoleOperatingTheater
                        : (slot == 1 ? kInfRoleQuarantineWard
                                     : kInfRoleSanitaryDecontam);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kInfRoleMedicalLab
                        : (slot == 1 ? kInfRoleHospitalCanteen
                                     : kInfRoleDutyQuarters);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            InfBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0x41B29C31u ^
                static_cast<std::uint32_t>((by * 23 + bx * 13) * 0x85EBCA6Bu));
            bp.isQuarantineGallery = ((bx + by) & 1) == 0;
            for (int t = 0; t < kInfTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u
                        ? kInfRoleOperatingTheater
                        : kInfRoleSanitaryDecontam;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u
                        ? kInfRoleMedicalLab
                        : kInfRoleDutyQuarters;
                }
            }
        }
    }
}

void inf_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kInfWallX34 : kInfWallY34;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, mat);
}

void inf_stamp_dado_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType lowMat, CellType highMat) {
    const std::uint64_t pat = axis == 0 ? kInfWallX34 : kInfWallY34;
    for (int wz = 0; wz < 5; ++wz) put_bits(g, sm, x, y, z, wz, pat, lowMat);
    for (int wz = 5; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, highMat);
}

void inf_stamp_glass_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int z, int axis, bool withTopTransom,
                          CellType frameMat) {
    const std::uint64_t pat = axis == 0 ? kInfWallX34 : kInfWallY34;
    const int glassTop = withTopTransom ? 6 : kSubDim;
    for (int wz = 0; wz < glassTop; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, inf_mats().glass);
    for (int wz = glassTop; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, frameMat);
}

void inf_stamp_sill_glass_wall(MacroGrid& g, SubField<CellType>& sm, int x,
                               int y, int z, int axis, CellType lowMat,
                               CellType sillMat) {
    const std::uint64_t pat = axis == 0 ? kInfWallX34 : kInfWallY34;
    for (int wz = 0; wz < 2; ++wz) put_bits(g, sm, x, y, z, wz, pat, lowMat);
    put_bits(g, sm, x, y, z, 2, pat, sillMat);
    for (int wz = 3; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, inf_mats().glass);
}

void inf_stamp_mezzanine_deck(MacroGrid& g, SubField<CellType>& sm, int x,
                              int y, int walkZ) {
    const int fz = walkZ - 1;
    put_bits(g, sm, x, y, fz, 5, kInfAllBits, inf_mats().concrete);
    put_bits(g, sm, x, y, fz, 6, kInfAllBits, inf_mats().white_ceramic_tile);
    put_bits(g, sm, x, y, fz, 7, kInfAllBits, inf_mats().terrazzo);
}

void inf_stamp_glass_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int walkZ, std::uint64_t edgeBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, inf_mats().white_ceramic_tile);
    put_bits(g, sm, x, y, walkZ, 1, edgeBits, inf_mats().glass);
    put_bits(g, sm, x, y, walkZ, 2, edgeBits, inf_mats().glass);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, inf_mats().tin);
}

void inf_stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kInfFixture4x4, inf_mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kInfConduit2x2,
                     inf_mats().pipe_metal);
    }
}

void inf_pour_liquid_layers(World& world, int x, int y, int z, int szLo,
                            int szHi, CellType mat) {
    for (int sz = szLo; sz <= szHi; ++sz) {
        for (int sy = 0; sy < kSubDim; ++sy) {
            for (int sx = 0; sx < kSubDim; ++sx) {
                put_atom(world, x, y, z, sx, sy, sz, mat);
            }
        }
    }
}

bool inf_in_decontam_basin(const InfPlan& plan, int x, int y) {
    const int bx = lattice_axis_of(x);
    const int by = lattice_axis_of(y);
    const int ox = lattice_coord(bx);
    const int oy = lattice_coord(by);
    int u = wrap_delta(ox, x, kInfDim);
    int v = wrap_delta(oy, y, kInfDim);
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
    if (plan.bays[qby][qbx].isQuarantineGallery) return false;
    return (u >= 19 && u <= 21) && (v >= 9 && v <= 10);
}

void inf_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm,
                           const InfPlan& plan) {
    const CellType conc = inf_mats().concrete;
    const CellType tile = inf_mats().white_ceramic_tile;
    const CellType ter = inf_mats().terrazzo;
    const CellType turq = inf_mats().ceramic_tile;

    for (int z = 0; z <= 1; ++z) {
        for (int y = 0; y < kInfDim; ++y)
            for (int x = 0; x < kInfDim; ++x) put_cell(g, sm, x, y, z, conc);
    }
    for (int y = 0; y < kInfDim; ++y) {
        for (int x = 0; x < kInfDim; ++x) {
            if (inf_in_decontam_basin(plan, x, y)) {
                for (int wz = 0; wz <= 4; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kInfAllBits, conc);
                put_bits(g, sm, x, y, 2, 5, kInfAllBits, turq);
            } else {
                const bool seam = ((x & 3) == 0) || ((y & 3) == 0);
                for (int wz = 0; wz < 7; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kInfAllBits, conc);
                put_bits(g, sm, x, y, 2, 7, kInfAllBits, seam ? ter : tile);
            }
        }
    }
    for (int z = kInfVaultCeilZ; z <= kInfRoofTopZ; ++z) {
        for (int y = 0; y < kInfDim; ++y)
            for (int x = 0; x < kInfDim; ++x) put_cell(g, sm, x, y, z, conc);
    }
}

void inf_stamp_clinical_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType tile = inf_mats().white_ceramic_tile;
    const CellType rib = inf_mats().painted_concrete;
    const CellType turq = inf_mats().ceramic_tile;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            for (int v = 7; v <= 25; ++v) {
                const bool isRib =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int u = 7; u <= 25; ++u) {
                    const int du = u - 16;
                    const int adu = du < 0 ? -du : du;
                    const int botZ = adu >= 8 ? 19 : (adu >= 5 ? 20 : 21);
                    const int lowZ = isRib ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kInfVaultCeilZ; ++z) {
                        const CellType mat =
                            (isRib && z == lowZ) ? rib : tile;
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
            const int u0 = inf_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           inf_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const bool isRib = (u == 10 || u == 16 || u == 22);
                for (int dy = -1; dy <= 2; ++dy) {
                    const int lowZ = (dy == -1 || dy == 2) ? 19 : (isRib ? 20 : 21);
                    for (int z = lowZ; z < kInfVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + u, cy + dy, z,
                                 (isRib && z == lowZ) ? turq : tile);
                    }
                }
            }
            const int v0 = inf_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           inf_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const bool isRib = (v == 10 || v == 16 || v == 22);
                for (int dx = -1; dx <= 2; ++dx) {
                    const int lowZ = (dx == -1 || dx == 2) ? 19 : (isRib ? 20 : 21);
                    for (int z = lowZ; z < kInfVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + dx, cy + v, z,
                                 (isRib && z == lowZ) ? turq : tile);
                    }
                }
            }
        }
    }
}

void inf_stamp_lift_reception(MacroGrid& g, SubField<CellType>& sm, int cx,
                              int cy) {
    const int hw = kInfLiftHalf;
    const int inW = hw - 1;
    const CellType conc = inf_mats().concrete;
    const CellType tile = inf_mats().white_ceramic_tile;
    const CellType turq = inf_mats().ceramic_tile;
    const CellType ter = inf_mats().terrazzo;
    const CellType herm = inf_mats().door_hermetic;

    for (int t = 0; t < kInfTierCount; ++t) {
        const int wz0 = kInfTierWalkZ[t];
        const int fz = wz0 - 1;
        const int ceilZ = wz0 + kInfRoomH;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                    dy >= -kFastShaftR && dy <= kFastShaftR) {
                    continue;
                }
                if (t == 1) {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kInfAllBits,
                                 conc);
                }
                const bool sterileCross =
                    (dx >= -2 && dx <= 2) || (dy >= -2 && dy <= 2);
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kInfAllBits,
                         sterileCross ? tile : ter);

                put_bits(g, sm, cx + dx, cy + dy, ceilZ, 0, kInfAllBits, tile);
                for (int wz = 1; wz < kSubDim; ++wz)
                    put_bits(g, sm, cx + dx, cy + dy, ceilZ, wz, kInfAllBits,
                             conc);
            }
        }

        for (int sy : {-inW, inW}) {
            for (int sx : {-inW, inW}) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, cx + sx, cy + sy, wz0, wz,
                             kInfConduit2x2, turq);
                    put_bits(g, sm, cx + sx, cy + sy, wz0 + 1, wz,
                             kInfConduit2x2, tile);
                    put_bits(g, sm, cx + sx, cy + sy, wz0 + 2, wz,
                             kInfConduit2x2, tile);
                }
            }
        }

        put_bits(g, sm, cx + hw, cy, fz, 6, kInfAllBits, conc);
        put_bits(g, sm, cx + hw, cy, fz, 7, kInfAllBits, turq);
        put_bits(g, sm, cx - hw, cy, fz, 6, kInfAllBits, conc);
        put_bits(g, sm, cx - hw, cy, fz, 7, kInfAllBits, turq);
        put_bits(g, sm, cx, cy + hw, fz, 6, kInfAllBits, conc);
        put_bits(g, sm, cx, cy + hw, fz, 7, kInfAllBits, turq);
        put_bits(g, sm, cx, cy - hw, fz, 6, kInfAllBits, conc);
        put_bits(g, sm, cx, cy - hw, fz, 7, kInfAllBits, turq);

        for (int z = wz0; z <= ceilZ; ++z) {
            const bool isFloorLevel = (z == wz0);
            const bool isMidLevel = (z == wz0 + 1);
            const bool isTopLevel = (z == wz0 + 2);
            const bool isDoorZ = isFloorLevel || isMidLevel;
            const bool isCeilSlab = (z == ceilZ);

            for (int d = -inW; d <= inW; ++d) {
                const bool isGlassSpan =
                    (d >= -4 && d <= -1) || (d >= 1 && d <= 4);

                auto stamp_side = [&](int wx, int wy, int axis) {
                    if (isCeilSlab) {
                        inf_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                    } else if (d == 0 && isDoorZ) {
                        return;
                    } else if (d == 0 && isTopLevel) {
                        inf_stamp_thin_wall(g, sm, wx, wy, z, axis, herm);
                    } else if (isGlassSpan && isFloorLevel) {
                        const std::uint64_t pat =
                            axis == 0 ? kInfWallX34 : kInfWallY34;
                        put_bits(g, sm, wx, wy, z, 0, pat, turq);
                        for (int wz = 1; wz < kSubDim; ++wz)
                            put_bits(g, sm, wx, wy, z, wz, pat,
                                     inf_mats().glass);
                    } else if (isGlassSpan && isMidLevel) {
                        inf_stamp_glass_wall(g, sm, wx, wy, z, axis, false,
                                             tile);
                    } else if (isGlassSpan && isTopLevel) {
                        inf_stamp_glass_wall(g, sm, wx, wy, z, axis, true,
                                             tile);
                    } else if (isFloorLevel) {
                        inf_stamp_dado_wall(g, sm, wx, wy, z, axis, turq, tile);
                    } else {
                        inf_stamp_thin_wall(g, sm, wx, wy, z, axis, tile);
                    }
                };

                stamp_side(cx + hw, cy + d, 0);
                stamp_side(cx - hw, cy + d, 0);
                stamp_side(cx + d, cy + hw, 1);
                stamp_side(cx + d, cy - hw, 1);
            }
        }
    }

    for (int z = 2; z < kInfVaultCeilZ; ++z) {
        for (int sy : {-hw, hw}) {
            for (int sx : {-hw, hw}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? turq : conc);
            }
        }
        if (z >= 7 && z <= 9) {
            for (int d = -inW; d <= inW; ++d) {
                const CellType fascia = (z == 8) ? turq : tile;
                inf_stamp_thin_wall(g, sm, cx + hw, cy + d, z, 0, fascia);
                inf_stamp_thin_wall(g, sm, cx - hw, cy + d, z, 0, fascia);
                inf_stamp_thin_wall(g, sm, cx + d, cy + hw, z, 1, fascia);
                inf_stamp_thin_wall(g, sm, cx + d, cy - hw, z, 1, fascia);
            }
        }
        if (z >= 15) {
            for (int d = -inW; d <= inW; ++d) {
                const CellType fascia = (z == 16) ? turq : inf_mats().painted_concrete;
                inf_stamp_thin_wall(g, sm, cx + hw, cy + d, z, 0, fascia);
                inf_stamp_thin_wall(g, sm, cx - hw, cy + d, z, 0, fascia);
                inf_stamp_thin_wall(g, sm, cx + d, cy + hw, z, 1, fascia);
                inf_stamp_thin_wall(g, sm, cx + d, cy - hw, z, 1, fascia);
            }
        }
    }
}

void inf_stamp_ward_tower(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                          int halfW, bool eastDoor, bool westDoor,
                          bool northDoor, bool southDoor,
                          const std::uint8_t (&roles)[kInfTierCount]) {
    const int inW = halfW - 1;
    const CellType conc = inf_mats().concrete;
    const CellType tile = inf_mats().white_ceramic_tile;
    const CellType turq = inf_mats().ceramic_tile;
    const CellType herm = inf_mats().door_hermetic;

    for (int t = 0; t < kInfTierCount; ++t) {
        const int wz0 = kInfTierWalkZ[t];
        const int fz = wz0 - 1;
        const int ceilZ = wz0 + kInfRoomH;
        const std::uint8_t role = roles[t];
        const bool isHerm =
            (role == kInfRoleOperatingTheater || role == kInfRoleMedicalLab);

        CellType flMat = tile;
        if (role == kInfRoleOperatingTheater || role == kInfRoleMedicalLab)
            flMat = inf_mats().terrazzo;
        else if (role == kInfRoleSanitaryDecontam)
            flMat = turq;
        else if (role == kInfRoleQuarantineWard ||
                 role == kInfRoleHospitalCanteen)
            flMat = inf_mats().lino;
        else if (role == kInfRoleDutyQuarters)
            flMat = inf_mats().parquet;

        CellType upperSkin = tile;
        if (role == kInfRoleQuarantineWard || role == kInfRoleHospitalCanteen ||
            role == kInfRoleDutyQuarters)
            upperSkin = inf_mats().plaster;
        else if (role == kInfRoleSanitaryDecontam)
            upperSkin = turq;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (t == 1) {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kInfAllBits,
                                 conc);
                }
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kInfAllBits, flMat);
                put_bits(g, sm, cx + dx, cy + dy, ceilZ, 0, kInfAllBits, tile);
                for (int wz = 1; wz < kSubDim; ++wz)
                    put_bits(g, sm, cx + dx, cy + dy, ceilZ, wz, kInfAllBits,
                             conc);
            }
        }

        if (eastDoor) {
            put_bits(g, sm, cx + halfW, cy, fz, 6, kInfAllBits, conc);
            put_bits(g, sm, cx + halfW, cy, fz, 7, kInfAllBits, inf_mats().terrazzo);
        }
        if (westDoor) {
            put_bits(g, sm, cx - halfW, cy, fz, 6, kInfAllBits, conc);
            put_bits(g, sm, cx - halfW, cy, fz, 7, kInfAllBits, inf_mats().terrazzo);
        }
        if (northDoor) {
            put_bits(g, sm, cx, cy + halfW, fz, 6, kInfAllBits, conc);
            put_bits(g, sm, cx, cy + halfW, fz, 7, kInfAllBits, inf_mats().terrazzo);
        }
        if (southDoor) {
            put_bits(g, sm, cx, cy - halfW, fz, 6, kInfAllBits, conc);
            put_bits(g, sm, cx, cy - halfW, fz, 7, kInfAllBits, inf_mats().terrazzo);
        }

        for (int z = wz0; z <= ceilZ; ++z) {
            const bool isDoorZ = (z == wz0 || z == wz0 + 1);
            const bool isWinZ = (z == wz0 + 1);
            const bool isLintelZ = (z == wz0 + 2);
            const bool isCeilSlab = (z == ceilZ);

            for (int d = -inW; d <= inW; ++d) {
                const bool isWinSpan =
                    (d == -2 || d == -1 || d == 1 || d == 2);
                const bool isRibbonWin = isWinZ && isWinSpan;

                auto stamp_side = [&](int wx, int wy, int axis, bool hasDoor) {
                    if (isCeilSlab) {
                        inf_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                    } else if (hasDoor && d == 0 && isDoorZ) {
                        return;
                    } else if (hasDoor && d == 0 && isLintelZ && isHerm) {
                        inf_stamp_thin_wall(g, sm, wx, wy, z, axis, herm);
                    } else if (isRibbonWin) {
                        inf_stamp_glass_wall(g, sm, wx, wy, z, axis, true,
                                             tile);
                    } else if (z == wz0 && isWinSpan) {
                        inf_stamp_sill_glass_wall(g, sm, wx, wy, z, axis, turq,
                                                  upperSkin);
                    } else if (z == wz0) {
                        inf_stamp_dado_wall(g, sm, wx, wy, z, axis, turq,
                                            upperSkin);
                    } else {
                        inf_stamp_thin_wall(g, sm, wx, wy, z, axis, upperSkin);
                    }
                };

                stamp_side(cx + halfW, cy + d, 0, eastDoor);
                stamp_side(cx - halfW, cy + d, 0, westDoor);
                stamp_side(cx + d, cy + halfW, 1, northDoor);
                stamp_side(cx + d, cy - halfW, 1, southDoor);
            }
        }
    }

    for (int z = 2; z < kInfVaultCeilZ; ++z) {
        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? tile : conc);
            }
        }
        if ((z >= 7 && z <= 9) || z >= 15) {
            const CellType band = (z & 3) == 0 ? turq : inf_mats().painted_concrete;
            for (int d = -inW; d <= inW; ++d) {
                inf_stamp_thin_wall(g, sm, cx + halfW, cy + d, z, 0, band);
                inf_stamp_thin_wall(g, sm, cx - halfW, cy + d, z, 0, band);
                inf_stamp_thin_wall(g, sm, cx + d, cy + halfW, z, 1, band);
                inf_stamp_thin_wall(g, sm, cx + d, cy - halfW, z, 1, band);
            }
        }
    }
}

void inf_stamp_arteries(MacroGrid& g, SubField<CellType>& sm) {
    const int wz1 = kInfTierWalkZ[1];
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int u0 = inf_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           inf_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 1, 2, 7, kInfAllBits,
                         inf_mats().white_ceramic_tile);
                put_bits(g, sm, x, cy, 2, 7, kInfAllBits, inf_mats().terrazzo);
                put_bits(g, sm, x, cy + 1, 2, 7, kInfAllBits,
                         inf_mats().terrazzo);
                put_bits(g, sm, x, cy + 2, 2, 7, kInfAllBits,
                         inf_mats().white_ceramic_tile);

                inf_stamp_mezzanine_deck(g, sm, x, cy, wz1);
                inf_stamp_mezzanine_deck(g, sm, x, cy + 1, wz1);
                const bool branchOpen = (u == 15 || u == 16);
                if (!branchOpen) {
                    inf_stamp_glass_rail(g, sm, x, cy, wz1, kInfEdgeY0);
                    inf_stamp_glass_rail(g, sm, x, cy + 1, wz1, kInfEdgeY7);
                }
                if (u == 10 || u == 16 || u == 22) {
                    inf_stamp_pendant_boom(g, sm, x, cy, 7, 10);
                    inf_stamp_pendant_boom(g, sm, x, cy + 1, 16, 20);
                }
            }

            const int v0 = inf_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           inf_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 1, y, 2, 7, kInfAllBits,
                         inf_mats().white_ceramic_tile);
                put_bits(g, sm, cx, y, 2, 7, kInfAllBits, inf_mats().terrazzo);
                put_bits(g, sm, cx + 1, y, 2, 7, kInfAllBits,
                         inf_mats().terrazzo);
                put_bits(g, sm, cx + 2, y, 2, 7, kInfAllBits,
                         inf_mats().white_ceramic_tile);

                inf_stamp_mezzanine_deck(g, sm, cx, y, wz1);
                inf_stamp_mezzanine_deck(g, sm, cx + 1, y, wz1);
                const bool sideOpen = (v == 15 || v == 16);
                if (!sideOpen) {
                    inf_stamp_glass_rail(g, sm, cx, y, wz1, kInfEdgeX0);
                    inf_stamp_glass_rail(g, sm, cx + 1, y, wz1, kInfEdgeX7);
                }
                if (v == 10 || v == 16 || v == 22) {
                    inf_stamp_pendant_boom(g, sm, cx, y, 7, 10);
                    inf_stamp_pendant_boom(g, sm, cx + 1, y, 16, 20);
                }
            }
        }
    }
}

void inf_stamp_isolation_box(MacroGrid& g, SubField<CellType>& sm, int ox,
                             int oy, int cu, int cv, bool doorEast) {
    const CellType conc = inf_mats().concrete;
    const CellType tile = inf_mats().white_ceramic_tile;
    const CellType turq = inf_mats().ceramic_tile;
    const CellType lino = inf_mats().lino;
    const CellType herm = inf_mats().door_hermetic;

    for (int dv = -1; dv <= 1; ++dv) {
        for (int du = -1; du <= 1; ++du) {
            put_bits(g, sm, ox + cu + du, oy + cv + dv, 2, 7, kInfAllBits,
                     lino);
            put_bits(g, sm, ox + cu + du, oy + cv + dv, 6, 0, kInfAllBits,
                     tile);
            for (int wz = 1; wz < kSubDim; ++wz)
                put_bits(g, sm, ox + cu + du, oy + cv + dv, 6, wz, kInfAllBits,
                         conc);
        }
    }

    for (int sy : {-2, 2}) {
        for (int sx : {-2, 2}) {
            for (int z = 3; z <= 6; ++z)
                put_cell(g, sm, ox + cu + sx, oy + cv + sy, z,
                         z == 3 ? turq : tile);
        }
    }

    for (int z = 3; z <= 6; ++z) {
        for (int d = -1; d <= 1; ++d) {
            auto side = [&](int wx, int wy, int axis, bool isDoorSide) {
                if (z == 6) {
                    inf_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                } else if (isDoorSide && d == 0 && (z == 3 || z == 4)) {
                    return;
                } else if (isDoorSide && d == 0 && z == 5) {
                    inf_stamp_thin_wall(g, sm, wx, wy, z, axis, herm);
                } else if (z == 3 && d != 0) {
                    inf_stamp_sill_glass_wall(g, sm, wx, wy, z, axis, turq,
                                              tile);
                } else if (z == 3) {
                    inf_stamp_dado_wall(g, sm, wx, wy, z, axis, turq, tile);
                } else if (z == 4) {
                    inf_stamp_glass_wall(g, sm, wx, wy, z, axis, false, tile);
                } else {
                    inf_stamp_glass_wall(g, sm, wx, wy, z, axis, true, tile);
                }
            };
            side(ox + cu + 2, oy + cv + d, 0, doorEast);
            side(ox + cu - 2, oy + cv + d, 0, !doorEast);
            side(ox + cu + d, oy + cv + 2, 1, false);
            side(ox + cu + d, oy + cv - 2, 1, false);
        }
    }
}

void inf_stamp_quarantine_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                              int oy) {
    for (int v = 7; v <= 25; ++v) {
        for (int u = 7; u <= 25; ++u) {
            const bool cross = (u >= 14 && u <= 18) || (v >= 14 && v <= 18);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kInfAllBits,
                     cross ? inf_mats().terrazzo
                           : inf_mats().white_ceramic_tile);
        }
    }

    inf_stamp_isolation_box(g, sm, ox, oy, 10, 10, true);
    inf_stamp_isolation_box(g, sm, ox, oy, 22, 10, false);
    inf_stamp_isolation_box(g, sm, ox, oy, 10, 22, true);
    inf_stamp_isolation_box(g, sm, ox, oy, 22, 22, false);

    for (int z = 3; z <= 5; ++z) {
        put_cell(g, sm, ox + 16, oy + 16, z,
                 z == 3 ? inf_mats().ceramic_tile
                        : inf_mats().white_ceramic_tile);
    }

    const int wz1 = kInfTierWalkZ[1];
    for (int v = 15; v <= 16; ++v) {
        for (int u = 15; u <= 16; ++u)
            inf_stamp_mezzanine_deck(g, sm, ox + u, oy + v, wz1);
    }
    for (int u = 2; u <= 14; ++u) {
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, wz1);
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, wz1);
        inf_stamp_glass_rail(g, sm, ox + u, oy + 15, wz1, kInfEdgeY0);
        inf_stamp_glass_rail(g, sm, ox + u, oy + 16, wz1, kInfEdgeY7);
    }
    for (int u = 17; u <= 31; ++u) {
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, wz1);
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, wz1);
        inf_stamp_glass_rail(g, sm, ox + u, oy + 15, wz1, kInfEdgeY0);
        inf_stamp_glass_rail(g, sm, ox + u, oy + 16, wz1, kInfEdgeY7);
    }
    for (int v = 2; v <= 14; ++v) {
        inf_stamp_mezzanine_deck(g, sm, ox + 15, oy + v, wz1);
        inf_stamp_mezzanine_deck(g, sm, ox + 16, oy + v, wz1);
        inf_stamp_glass_rail(g, sm, ox + 15, oy + v, wz1, kInfEdgeX0);
        inf_stamp_glass_rail(g, sm, ox + 16, oy + v, wz1, kInfEdgeX7);
    }
    for (int v = 17; v <= 31; ++v) {
        inf_stamp_mezzanine_deck(g, sm, ox + 15, oy + v, wz1);
        inf_stamp_mezzanine_deck(g, sm, ox + 16, oy + v, wz1);
        inf_stamp_glass_rail(g, sm, ox + 15, oy + v, wz1, kInfEdgeX0);
        inf_stamp_glass_rail(g, sm, ox + 16, oy + v, wz1, kInfEdgeX7);
    }

    for (int p : {10, 22}) {
        inf_stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 10);
        inf_stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 10);
        inf_stamp_pendant_boom(g, sm, ox + p, oy + 16, 16, 20);
        inf_stamp_pendant_boom(g, sm, ox + 16, oy + p, 16, 20);
    }
}

void inf_stamp_surgical_stair_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                  int oy) {
    const CellType conc = inf_mats().concrete;
    const CellType tile = inf_mats().white_ceramic_tile;
    const CellType turq = inf_mats().ceramic_tile;
    const CellType ter = inf_mats().terrazzo;

    for (int v = 7; v <= 25; ++v) {
        for (int u = 7; u <= 25; ++u) {
            if ((u >= 19 && u <= 21) && (v >= 9 && v <= 10)) continue;
            const bool curb = ((u == 18 || u == 22) && (v >= 8 && v <= 11)) ||
                              ((v == 8 || v == 11) && (u >= 18 && u <= 22));
            put_bits(g, sm, ox + u, oy + v, 2, 7, kInfAllBits,
                     curb ? turq : ter);
        }
    }

    for (int u : {18, 22}) {
        for (int v : {8, 11}) {
            for (int z = 3; z <= 13; ++z)
                put_cell(g, sm, ox + u, oy + v, z, (z & 3) == 0 ? turq : tile);
        }
    }
    for (int v = 8; v <= 11; ++v) {
        for (int u = 18; u <= 22; ++u) {
            const bool edge = (u == 18 || u == 22 || v == 8 || v == 11);
            const bool corner = (u == 18 || u == 22) && (v == 8 || v == 11);
            put_cell(g, sm, ox + u, oy + v, 10, edge ? conc : tile);
            put_cell(g, sm, ox + u, oy + v, 13, tile);
            for (int z = 11; z <= 12; ++z) {
                if (corner) {
                    put_cell(g, sm, ox + u, oy + v, z, tile);
                } else if (u == 18 || u == 22) {
                    inf_stamp_thin_wall(g, sm, ox + u, oy + v, z, 0,
                                        inf_mats().glass);
                } else if (v == 8 || v == 11) {
                    inf_stamp_thin_wall(g, sm, ox + u, oy + v, z, 1,
                                        inf_mats().glass);
                }
            }
        }
    }

    const int x0 = ox + 7;
    const int y0 = oy + 14;
    for (int z = 3; z <= 10; ++z) {
        put_cell(g, sm, x0 - 1, y0, z, tile);
        put_cell(g, sm, x0 - 1, y0 + 3, z, tile);
    }
    for (int z = 3; z <= 8; ++z) {
        put_cell(g, sm, x0 + 7, y0 - 1, z, tile);
        put_cell(g, sm, x0 + 7, y0 + 4, z, tile);
    }

    for (int f = 0; f < 4; ++f) {
        const int wz = kInfTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        if (f > 0) {
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kInfAllBits,
                             conc);
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kInfAllBits,
                             ter);
                }
            }
        }

        const int laneY = goPosX ? y0 : (y0 + 2);
        for (int t = 0; t < 32; ++t) {
            const int topH = wz * kSubDim + kInfStepH[t];
            const int cs = t >> 3;
            const int inC = t & 7;
            const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
            const int sx = goPosX ? inC : (7 - inC);
            std::uint64_t colMask = 0ull;
            for (int sy = 0; sy < kSubDim; ++sy)
                colMask |= std::uint64_t{1} << (sy * kSubDim + sx);

            for (int row = 0; row < 2; ++row) {
                for (int th = topH - 1; th <= topH; ++th) {
                    const CellType mat = th == topH ? ter : conc;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kInfTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 5, kInfAllBits, conc);
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 6, kInfAllBits, tile);
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 7, kInfAllBits, ter);
        }
    }

    for (int u = 2; u <= 6; ++u) {
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, topZ);
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, topZ);
        inf_stamp_glass_rail(g, sm, ox + u, oy + 15, topZ, kInfEdgeY0);
        inf_stamp_glass_rail(g, sm, ox + u, oy + 16, topZ, kInfEdgeY7);
    }
    for (int u = 7; u <= 14; ++u) {
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 18, topZ);
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 19, topZ);
        if (u > 8) inf_stamp_glass_rail(g, sm, ox + u, oy + 18, topZ, kInfEdgeY0);
        inf_stamp_glass_rail(g, sm, ox + u, oy + 19, topZ, kInfEdgeY7);
    }
    for (int v = 2; v <= 31; ++v) {
        inf_stamp_mezzanine_deck(g, sm, ox + 15, oy + v, topZ);
        inf_stamp_mezzanine_deck(g, sm, ox + 16, oy + v, topZ);
        const bool westOpen = (v == 18 || v == 19);
        const bool eastOpen = (v == 15 || v == 16 || v == 18);
        if (!westOpen)
            inf_stamp_glass_rail(g, sm, ox + 15, oy + v, topZ, kInfEdgeX0);
        if (!eastOpen)
            inf_stamp_glass_rail(g, sm, ox + 16, oy + v, topZ, kInfEdgeX7);
    }
    for (int u = 17; u <= 31; ++u) {
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, topZ);
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, topZ);
        inf_stamp_glass_rail(g, sm, ox + u, oy + 15, topZ, kInfEdgeY0);
        if (u < 21 || u > 23)
            inf_stamp_glass_rail(g, sm, ox + u, oy + 16, topZ, kInfEdgeY7);
    }
    for (int u = 17; u <= 23; ++u) {
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 18, topZ);
        if (u < 21 || u > 23)
            inf_stamp_glass_rail(g, sm, ox + u, oy + 18, topZ, kInfEdgeY0);
    }
    for (int u = 21; u <= 23; ++u) {
        inf_stamp_mezzanine_deck(g, sm, ox + u, oy + 17, topZ);
    }

    inf_stamp_pendant_boom(g, sm, ox + 16, oy + 10, 16, 20);
    inf_stamp_pendant_boom(g, sm, ox + 16, oy + 22, 16, 20);
    inf_stamp_pendant_boom(g, sm, ox + 20, oy + 15, 7, 10);
}

void inf_pour_fluids(World& world, const InfPlan& plan) {
    const CellType cWater = inf_mats().water;
    const CellType cBlood = inf_mats().blood;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isQuarantineGallery) continue;

            for (int v = 9; v <= 10; ++v) {
                for (int u = 19; u <= 21; ++u) {
                    inf_pour_liquid_layers(world, ox + u, oy + v, 2, 6, 7,
                                           cWater);
                }
            }
            for (int v = 9; v <= 10; ++v) {
                inf_pour_liquid_layers(world, ox + 20, oy + v, 11, 0, 5,
                                       cBlood);
            }
        }
    }
}

void inf_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kInfRoleLiftReception:
            decl[kVerbShelter] = 20;
            decl[kVerbStore] = 14;
            decl[kVerbDrink] = 12;
            decl[kVerbSleep] = 12;
            decl[kVerbSocial] = 10;
            break;
        case kInfRoleOperatingTheater:
            decl[kVerbShelter] = 16;
            decl[kVerbStore] = 18;
            decl[kVerbDrink] = 10;
            break;
        case kInfRoleQuarantineWard:
            decl[kVerbSleep] = 22;
            decl[kVerbDrink] = 12;
            decl[kVerbStore] = 10;
            break;
        case kInfRoleSanitaryDecontam:
            decl[kVerbDrink] = 18;
            decl[kVerbToilet] = 20;
            break;
        case kInfRoleMedicalLab:
            decl[kVerbShelter] = 14;
            decl[kVerbStore] = 18;
            decl[kVerbSocial] = 10;
            break;
        case kInfRoleHospitalCanteen:
            decl[kVerbEat] = 18;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 12;
            break;
        case kInfRoleDutyQuarters:
            decl[kVerbSleep] = 20;
            decl[kVerbSocial] = 12;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool inf_role_hermetic(std::uint8_t role) {
    return role == kInfRoleLiftReception || role == kInfRoleOperatingTheater ||
           role == kInfRoleMedicalLab;
}

}

void infirmary_declare_rules(World& world, int, const FloorSpec&,
                             std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kInfirmaryGravity;
}

void infirmary_apply_rules(World& world, int number, const FloorSpec&,
                           std::uint32_t seed) {
    InfPlan plan;
    inf_build_plan(plan, seed, number);
    inf_pour_fluids(world, plan);
}

void generate_infirmary_floor(World& world, int number, const FloorSpec&,
                              std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kInfDim; ++z)
        for (int y = 0; y < kInfDim; ++y)
            for (int x = 0; x < kInfDim; ++x) g.clear_cell(x, y, z);

    InfPlan plan;
    inf_build_plan(plan, seed, number);

    sm.reserve_pages(240000);
    inf_stamp_base_strata(g, sm, plan);
    inf_stamp_clinical_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            if (inf_is_lift_tower(nx, ny)) {
                inf_stamp_lift_reception(g, sm, cx, cy);
            } else {
                inf_stamp_ward_tower(g, sm, cx, cy, kInfTowerHalf, true, true,
                                     true, true, plan.towerRole[ny][nx]);
            }
        }
    }

    inf_stamp_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const InfBayPlan& bp = plan.bays[by][bx];
            if (bp.isQuarantineGallery) {
                inf_stamp_quarantine_bay(g, sm, ox, oy);
            } else {
                inf_stamp_surgical_stair_bay(g, sm, ox, oy);
                inf_stamp_ward_tower(g, sm, ox + 22, oy + 22, 3, false, false,
                                     false, true, bp.annexRole);
            }
        }
    }
}

std::uint32_t infirmary_doorways(int number, std::uint32_t seed,
                                 std::vector<Doorway>& out) {
    InfPlan plan;
    inf_build_plan(plan, seed, number);

    const SubMask leafX = inf_wall_section(0);
    const SubMask leafY = inf_wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int hw = inf_tower_half(nx, ny);
            for (int t = 0; t < kInfTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kInfTierWalkZ[t]);
                out.push_back(
                    Doorway{inf_w8(cx + hw), inf_w8(cy), cz, 2u, 0u, leafX});
                out.push_back(
                    Doorway{inf_w8(cx - hw), inf_w8(cy), cz, 2u, 0u, leafX});
                out.push_back(
                    Doorway{inf_w8(cx), inf_w8(cy + hw), cz, 2u, 1u, leafY});
                out.push_back(
                    Doorway{inf_w8(cx), inf_w8(cy - hw), cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isQuarantineGallery) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kInfTierWalkZ[0]);
                out.push_back(
                    Doorway{inf_w8(ox + 12), inf_w8(oy + 10), cz, 2u, 0u,
                            leafX});
                out.push_back(
                    Doorway{inf_w8(ox + 20), inf_w8(oy + 10), cz, 2u, 0u,
                            leafX});
                out.push_back(
                    Doorway{inf_w8(ox + 12), inf_w8(oy + 22), cz, 2u, 0u,
                            leafX});
                out.push_back(
                    Doorway{inf_w8(ox + 20), inf_w8(oy + 22), cz, 2u, 0u,
                            leafX});
                n += 4u;
            } else {
                for (int t = 0; t < kInfTierCount; ++t) {
                    const std::uint8_t cz =
                        static_cast<std::uint8_t>(kInfTierWalkZ[t]);
                    out.push_back(
                        Doorway{inf_w8(ox + 22), inf_w8(oy + 19), cz, 2u, 1u,
                                leafY});
                    ++n;
                }
            }
        }
    }
    return n;
}

std::uint32_t infirmary_rooms(int number, std::uint32_t seed, FloorRooms& out,
                              const FloorSpec* spec) {
    InfPlan plan;
    inf_build_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = inf_is_lift_tower(nx, ny);
            for (int t = 0; t < kInfTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                inf_fill_declared(role, decl);
                const std::uint16_t tag =
                    inf_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kInfTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{inf_w8(cx - 5), inf_w8(cy - 5), z0, 11u, 4u,
                                kInfRoomH},
                        RoomBox{inf_w8(cx - 5), inf_w8(cy + 2), z0, 11u, 4u,
                                kInfRoomH},
                        RoomBox{inf_w8(cx - 5), inf_w8(cy - 1), z0, 4u, 3u,
                                kInfRoomH},
                        RoomBox{inf_w8(cx + 2), inf_w8(cy - 1), z0, 4u, 3u,
                                kInfRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{inf_w8(cx - 3), inf_w8(cy - 3), z0, 7u,
                                      7u, kInfRoomH};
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
            const InfBayPlan& bp = plan.bays[by][bx];
            if (bp.isQuarantineGallery) {
                static constexpr int kIsoCenters[4][2] = {
                    {10, 10}, {22, 10}, {10, 22}, {22, 22},
                };
                for (int bi = 0; bi < 4; ++bi) {
                    inf_fill_declared(kInfRoleQuarantineWard, decl);
                    const std::uint16_t tag =
                        (bi == 0 || bi == 3) ? kRoomTagHermetic : 0u;
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, tag);
                    const RoomBox box{
                        inf_w8(ox + kIsoCenters[bi][0] - 1),
                        inf_w8(oy + kIsoCenters[bi][1] - 1),
                        static_cast<std::uint8_t>(kInfTierWalkZ[0]), 3u, 3u,
                        kInfRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            } else {
                for (int t = 0; t < kInfTierCount; ++t) {
                    const std::uint8_t role = bp.annexRole[t];
                    inf_fill_declared(role, decl);
                    const std::uint16_t tag =
                        inf_role_hermetic(role) ? kRoomTagHermetic : 0u;
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, tag);
                    const std::uint8_t z0 =
                        static_cast<std::uint8_t>(kInfTierWalkZ[t]);
                    const RoomBox box{inf_w8(ox + 20), inf_w8(oy + 20), z0, 5u,
                                      5u, kInfRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            }
        }
    }
    return n;
}

}
