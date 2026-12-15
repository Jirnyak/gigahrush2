#include "game/floors/metro/metro.h"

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

struct MetMats {
    CellType asphalt;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType glass;
    CellType neon_tube;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType rubber;
    CellType rubber_floor;
    CellType rust;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
    CellType wood;
};

const MetMats& met_mats() {
    static const MetMats m{
        material_row("asphalt"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("glass"),
        material_row("neon_tube"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile"),
        material_row("wood")};
    return m;
}

inline constexpr int kMetDimG = kMacroDim;
inline constexpr int kMetTierCount = 2;
inline constexpr int kMetTierWalkZ[kMetTierCount] = {3, 13};
inline constexpr int kMetRoomH = 3;
inline constexpr int kMetVaultCeilZ = 25;
inline constexpr int kMetRoofTopZ = 28;
inline constexpr int kMetLiftHalf = 6;
inline constexpr int kMetTowerHalf = 4;

inline constexpr std::uint64_t kMetAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kMetGrateBars = 0xFF81A58181A581FFull;
inline constexpr std::uint64_t kMetWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kMetWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kMetEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kMetEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kMetEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kMetEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kMetMidY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kMetFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kMetConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kMetRailPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kMetRailPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kMetRailPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kMetRailPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kMetTrackRailsY = 0x00FF00000000FF00ull;
inline constexpr std::uint64_t kMetContactRailS = 0x000000000000FF00ull;
inline constexpr std::uint64_t kMetContactRailN = 0x00FF000000000000ull;
inline constexpr std::uint64_t kMetSleepersX = 0x6666666666666666ull;
inline constexpr std::uint64_t kMetChandelierX = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kMetChandelierY = 0x1818181818181818ull;

inline constexpr int kMetStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline std::uint8_t met_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask met_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kMetWallX34 : kMetWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool met_is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int met_tower_half(int nx, int ny) {
    return met_is_lift_tower(nx, ny) ? kMetLiftHalf : kMetTowerHalf;
}

enum : std::uint8_t {
    kMetRoleStationHall = 0,
    kMetRoleDutyHermetic = 1,
    kMetRolePumpWorkshop = 2,
    kMetRoleSanitaryPost = 3,
    kMetRoleShiftBuffet = 4,
    kMetRoleCrewDorm = 5,
    kMetRoleCivilShelter = 6,
};

struct MetBayPlan {
    bool isTrackTunnel = false;
    std::uint8_t annexRole[kMetTierCount] = {};
};

struct MetPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kMetTierCount] = {};
    MetBayPlan bays[kLatticeDim][kLatticeDim];
};

void met_build_plan(MetPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0x4E7A014Eu);
    if (p.salt == 0u) p.salt = 0x4E7A014Eu;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = met_is_lift_tower(nx, ny);
            for (int t = 0; t < kMetTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kMetRoleStationHall;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 31 + nx * 19 + t * 53) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kMetRoleDutyHermetic
                        : (slot == 1 ? kMetRolePumpWorkshop
                                     : kMetRoleSanitaryPost);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kMetRoleCivilShelter
                        : (slot == 1 ? kMetRoleShiftBuffet
                                     : kMetRoleCrewDorm);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            MetBayPlan& bp = p.bays[by][bx];
            bp.isTrackTunnel = ((bx + by) & 1) == 0;
            for (int t = 0; t < kMetTierCount; ++t) {
                bp.annexRole[t] = bp.isTrackTunnel ? kMetRoleDutyHermetic
                                                   : kMetRoleCivilShelter;
            }
        }
    }
}

void met_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kMetWallX34 : kMetWallY34;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, mat);
}

void met_stamp_window_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, int axis, CellType frameMat) {
    const std::uint64_t pat = axis == 0 ? kMetWallX34 : kMetWallY34;
    for (int wz = 0; wz < 6; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, met_mats().glass);
    for (int wz = 6; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, frameMat);
}

void met_stamp_catwalk_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kMetAllBits : kMetGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kMetAllBits
        : (kMetGrateBars & (kMetEdgeY0 | kMetEdgeY7 | kMetMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, met_mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits, met_mats().tread);
}

void met_stamp_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                    int walkZ, std::uint64_t edgeBits,
                    std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, met_mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, met_mats().rust);
    put_bits(g, sm, x, y, walkZ, 2, postBits, met_mats().rust);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, met_mats().tin);
}

void met_stamp_chandelier_cell(MacroGrid& g, SubField<CellType>& sm, int x,
                               int y, int z, int axis, bool mount) {
    const std::uint64_t pat = axis == 0 ? kMetChandelierX : kMetChandelierY;
    put_bits(g, sm, x, y, z, 2, pat, met_mats().neon_tube);
    put_bits(g, sm, x, y, z, 3, pat, met_mats().tin);
    if (mount) {
        for (int wz = 4; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kMetConduit2x2,
                     met_mats().pipe_metal);
    }
}

void met_stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kMetFixture4x4, met_mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kMetConduit2x2,
                     met_mats().pipe_metal);
    }
}

void met_stamp_pylon(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                     int zBot, int zTop) {
    const CellType terr = met_mats().terrazzo;
    const CellType wtile = met_mats().white_ceramic_tile;
    const CellType ctile = met_mats().ceramic_tile;
    const CellType neon = met_mats().neon_tube;
    for (int z = zBot; z < zTop; ++z) {
        if (z == 3 || z == 13) {
            put_cell(g, sm, x, y, z, terr);
        } else if (z == 7 || z == 18) {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, kMetAllBits, ctile);
        } else {
            put_cell(g, sm, x, y, z, wtile);
        }
    }
    (void)neon;
}

void met_pour_trough_water(World& world, int x, int y, int z, int szMin,
                           int szMax, CellType waterMat) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    for (int sz = szMin; sz <= szMax; ++sz) {
        for (int sy = 0; sy < kSubDim; ++sy) {
            for (int sx = 0; sx < kSubDim; ++sx) {
                const int b = (sz << 6) | (sy << 3) | sx;
                if (world.grid().mask(wx, wy, wz).test(b)) continue;
                put_atom(world, wx, wy, wz, sx, sy, sz, waterMat);
            }
        }
    }
}

void met_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm,
                           const MetPlan& plan) {
    const CellType conc = met_mats().concrete;
    const CellType terr = met_mats().terrazzo;
    const CellType dconc = met_mats().dirty_concrete;
    const CellType asphalt = met_mats().asphalt;

    for (int z = 0; z <= 1; ++z) {
        for (int y = 0; y < kMetDimG; ++y)
            for (int x = 0; x < kMetDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }
    for (int y = 0; y < kMetDimG; ++y) {
        const int by = lattice_axis_of(wrap_macro(y - kLatticeHalf));
        const int v = wrap_macro(y - lattice_coord(by));
        for (int x = 0; x < kMetDimG; ++x) {
            const int bx = lattice_axis_of(wrap_macro(x - kLatticeHalf));
            const int u = wrap_macro(x - lattice_coord(bx));
            const bool inTrough = plan.bays[by][bx].isTrackTunnel &&
                                  u >= 10 && u <= 22 && v >= 10 && v <= 17;
            if (inTrough) {
                for (int wz = 0; wz <= 2; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kMetAllBits, conc);
                put_bits(g, sm, x, y, 2, 3, kMetAllBits, asphalt);
                continue;
            }
            const bool seam = ((x & 7) == 0) || ((y & 7) == 0);
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kMetAllBits, conc);
            put_bits(g, sm, x, y, 2, 7, kMetAllBits, seam ? dconc : terr);
        }
    }
    for (int z = kMetVaultCeilZ; z <= kMetRoofTopZ; ++z) {
        for (int y = 0; y < kMetDimG; ++y)
            for (int x = 0; x < kMetDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }
}

void met_stamp_metro_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType conc = met_mats().concrete;
    const CellType wtile = met_mats().white_ceramic_tile;
    const CellType ctile = met_mats().ceramic_tile;
    const CellType dconc = met_mats().dirty_concrete;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            for (int v = 6; v <= 26; ++v) {
                const int dv = v - 16;
                const int adv = dv < 0 ? -dv : dv;
                const int archZ = adv >= 9 ? 21 : (adv >= 6 ? 22 : (adv >= 3 ? 23 : 24));
                for (int u = 6; u <= 26; ++u) {
                    const bool isArchRib =
                        (u == 8 || u == 12 || u == 16 || u == 20 || u == 24);
                    const int lowZ = isArchRib ? (archZ - 1) : archZ;
                    for (int z = lowZ; z < kMetVaultCeilZ; ++z) {
                        const CellType mat =
                            (isArchRib && z == lowZ) ? ctile : dconc;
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
            const int u0 = met_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           met_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const bool isRib = (u == 11 || u == 16 || u == 21);
                for (int dy = -3; dy <= 3; ++dy) {
                    const int ady = dy < 0 ? -dy : dy;
                    const int lowZ = ady == 3 ? 21 : (ady == 2 ? 22 : (isRib ? 23 : 24));
                    for (int z = lowZ; z < kMetVaultCeilZ; ++z) {
                        const CellType mat = (isRib && z == lowZ) ? wtile : conc;
                        put_cell(g, sm, cx + u, cy + dy, z, mat);
                    }
                }
            }
            const int v0 = met_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           met_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const bool isRib = (v == 11 || v == 16 || v == 21);
                for (int dx = -3; dx <= 3; ++dx) {
                    const int adx = dx < 0 ? -dx : dx;
                    const int lowZ = adx == 3 ? 21 : (adx == 2 ? 22 : (isRib ? 23 : 24));
                    for (int z = lowZ; z < kMetVaultCeilZ; ++z) {
                        const CellType mat = (isRib && z == lowZ) ? wtile : conc;
                        put_cell(g, sm, cx + dx, cy + v, z, mat);
                    }
                }
            }
        }
    }
}

void met_stamp_station_platform_hall(MacroGrid& g, SubField<CellType>& sm,
                                     int cx, int cy) {
    const int hw = kMetLiftHalf;
    const int inW = hw - 1;
    const CellType conc = met_mats().concrete;
    const CellType terr = met_mats().terrazzo;
    const CellType wtile = met_mats().white_ceramic_tile;
    const CellType ctile = met_mats().ceramic_tile;
    const CellType tread = met_mats().tread;
    const CellType rust = met_mats().rust;

    for (int sy : {-hw, hw}) {
        for (int sx : {-hw, hw}) {
            met_stamp_pylon(g, sm, cx + sx, cy + sy, 2, kMetVaultCeilZ);
        }
    }
    for (int p : {-3, 3}) {
        met_stamp_pylon(g, sm, cx + hw, cy + p, 2, kMetVaultCeilZ);
        met_stamp_pylon(g, sm, cx - hw, cy + p, 2, kMetVaultCeilZ);
        met_stamp_pylon(g, sm, cx + p, cy + hw, 2, kMetVaultCeilZ);
        met_stamp_pylon(g, sm, cx + p, cy - hw, 2, kMetVaultCeilZ);
    }

    for (int t = 0; t < kMetTierCount; ++t) {
        const int wz0 = kMetTierWalkZ[t];
        const int fz = wz0 - 1;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                    dy >= -kFastShaftR && dy <= kFastShaftR) {
                    continue;
                }
                const int adx = dx < 0 ? -dx : dx;
                const int ady = dy < 0 ? -dy : dy;
                const bool outerBand = (adx == inW || ady == inW);
                const bool innerBand = (adx == 2 || ady == 2);
                const CellType topMat =
                    outerBand ? ctile : (innerBand ? wtile : terr);
                if (t == 1) {
                    for (int wz = 0; wz < 6; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kMetAllBits,
                                 conc);
                    put_bits(g, sm, cx + dx, cy + dy, fz, 6, kMetAllBits, rust);
                    put_bits(g, sm, cx + dx, cy + dy, fz, 7, kMetAllBits,
                             outerBand ? tread : topMat);
                } else {
                    put_bits(g, sm, cx + dx, cy + dy, fz, 7, kMetAllBits,
                             topMat);
                }
            }
        }

        for (int d = -inW; d <= inW; ++d) {
            if (d == -3 || d == 3) continue;
            if (t == 1) {
                met_stamp_catwalk_cell(g, sm, cx + hw, cy + d, wz0, true);
                met_stamp_catwalk_cell(g, sm, cx - hw, cy + d, wz0, true);
                met_stamp_catwalk_cell(g, sm, cx + d, cy + hw, wz0, true);
                met_stamp_catwalk_cell(g, sm, cx + d, cy - hw, wz0, true);
            } else {
                const CellType thr = (d >= -2 && d <= 2) ? terr : ctile;
                put_bits(g, sm, cx + hw, cy + d, fz, 7, kMetAllBits, thr);
                put_bits(g, sm, cx - hw, cy + d, fz, 7, kMetAllBits, thr);
                put_bits(g, sm, cx + d, cy + hw, fz, 7, kMetAllBits, thr);
                put_bits(g, sm, cx + d, cy - hw, fz, 7, kMetAllBits, thr);
            }
        }

        for (int d : {-5, -4, 4, 5}) {
            met_stamp_rail(g, sm, cx + inW, cy + d, wz0, kMetEdgeX7,
                           kMetRailPostsX7);
            met_stamp_rail(g, sm, cx - inW, cy + d, wz0, kMetEdgeX0,
                           kMetRailPostsX0);
            met_stamp_rail(g, sm, cx + d, cy + inW, wz0, kMetEdgeY7,
                           kMetRailPostsY7);
            met_stamp_rail(g, sm, cx + d, cy - inW, wz0, kMetEdgeY0,
                           kMetRailPostsY0);
        }

        const int archZ = t == 0 ? 8 : 20;
        for (int d = -inW; d <= inW; ++d) {
            const int ad = d < 0 ? -d : d;
            const CellType archMat = ad == 2 ? wtile : ctile;
            put_cell(g, sm, cx + hw, cy + d, archZ, archMat);
            put_cell(g, sm, cx - hw, cy + d, archZ, archMat);
            put_cell(g, sm, cx + d, cy + hw, archZ, archMat);
            put_cell(g, sm, cx + d, cy - hw, archZ, archMat);
            if (ad >= 4) {
                put_cell(g, sm, cx + hw, cy + d, archZ - 1, wtile);
                put_cell(g, sm, cx - hw, cy + d, archZ - 1, wtile);
                put_cell(g, sm, cx + d, cy + hw, archZ - 1, wtile);
                put_cell(g, sm, cx + d, cy - hw, archZ - 1, wtile);
            }
        }

        if (t == 0) {
            for (int d : {-2, 2}) {
                met_stamp_chandelier_cell(g, sm, cx + d, cy + 3, 9, 0, true);
                met_stamp_chandelier_cell(g, sm, cx + d, cy - 3, 9, 0, true);
            }
        } else {
            met_stamp_pendant_boom(g, sm, cx + 3, cy + 3, 20, kMetVaultCeilZ);
            met_stamp_pendant_boom(g, sm, cx - 3, cy - 3, 20, kMetVaultCeilZ);
            met_stamp_pendant_boom(g, sm, cx + 3, cy - 3, 20, kMetVaultCeilZ);
            met_stamp_pendant_boom(g, sm, cx - 3, cy + 3, 20, kMetVaultCeilZ);
        }
    }
}

void met_stamp_service_tower(MacroGrid& g, SubField<CellType>& sm, int cx,
                             int cy, int halfW, bool eastDoor, bool westDoor,
                             bool northDoor, bool southDoor,
                             const std::uint8_t (&roles)[kMetTierCount]) {
    const int inW = halfW - 1;
    const CellType conc = met_mats().concrete;
    const CellType dconc = met_mats().dirty_concrete;
    const CellType pconc = met_mats().painted_concrete;
    const CellType wtile = met_mats().white_ceramic_tile;
    const CellType ctile = met_mats().ceramic_tile;
    const CellType terr = met_mats().terrazzo;

    for (int t = 0; t < kMetTierCount; ++t) {
        const int wz0 = kMetTierWalkZ[t];
        const int fz = wz0 - 1;
        const int ceilZ = wz0 + kMetRoomH;
        const std::uint8_t role = roles[t];

        CellType flMat = terr;
        if (role == kMetRolePumpWorkshop)
            flMat = dconc;
        else if (role == kMetRoleSanitaryPost)
            flMat = ctile;
        else if (role == kMetRoleShiftBuffet || role == kMetRoleCrewDorm)
            flMat = met_mats().terrazzo;
        else if (role == kMetRoleDutyHermetic || role == kMetRoleCivilShelter)
            flMat = met_mats().rubber_floor;

        CellType wallSkin = wtile;
        if (role == kMetRolePumpWorkshop)
            wallSkin = met_mats().tin;
        else if (role == kMetRoleSanitaryPost)
            wallSkin = ctile;
        else if (role == kMetRoleShiftBuffet || role == kMetRoleCrewDorm)
            wallSkin = pconc;
        else if (role == kMetRoleDutyHermetic || role == kMetRoleCivilShelter)
            wallSkin = pconc;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (t == 1) {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kMetAllBits,
                                 conc);
                }
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kMetAllBits, flMat);
                put_cell(g, sm, cx + dx, cy + dy, ceilZ, conc);
            }
        }

        const CellType thrMat = t == 0 ? terr : met_mats().tread;
        if (eastDoor) {
            put_bits(g, sm, cx + halfW, cy, fz, 6, kMetAllBits, conc);
            put_bits(g, sm, cx + halfW, cy, fz, 7, kMetAllBits, thrMat);
        }
        if (westDoor) {
            put_bits(g, sm, cx - halfW, cy, fz, 6, kMetAllBits, conc);
            put_bits(g, sm, cx - halfW, cy, fz, 7, kMetAllBits, thrMat);
        }
        if (northDoor) {
            put_bits(g, sm, cx, cy + halfW, fz, 6, kMetAllBits, conc);
            put_bits(g, sm, cx, cy + halfW, fz, 7, kMetAllBits, thrMat);
        }
        if (southDoor) {
            put_bits(g, sm, cx, cy - halfW, fz, 6, kMetAllBits, conc);
            put_bits(g, sm, cx, cy - halfW, fz, 7, kMetAllBits, thrMat);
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
                        met_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                    } else if (hasDoor && d == 0 && isDoorZ) {
                        return;
                    } else if (hasDoor && d == 0 && isLintelZ) {
                        met_stamp_thin_wall(g, sm, wx, wy, z, axis,
                                            met_mats().door_hermetic);
                    } else if (isRibbonWin) {
                        met_stamp_window_wall(g, sm, wx, wy, z, axis, pconc);
                    } else {
                        met_stamp_thin_wall(g, sm, wx, wy, z, axis, wallSkin);
                    }
                };
                stamp_side(cx + halfW, cy + d, 0, eastDoor);
                stamp_side(cx - halfW, cy + d, 0, westDoor);
                stamp_side(cx + d, cy + halfW, 1, northDoor);
                stamp_side(cx + d, cy - halfW, 1, southDoor);
            }
        }
    }

    for (int z = 2; z < kMetVaultCeilZ; ++z) {
        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? ctile : conc);
            }
        }
        if ((z >= 7 && z <= 11) || z >= 17) {
            const CellType band = (z & 3) == 0 ? ctile : wtile;
            for (int d = -inW; d <= inW; ++d) {
                met_stamp_thin_wall(g, sm, cx + halfW, cy + d, z, 0, band);
                met_stamp_thin_wall(g, sm, cx - halfW, cy + d, z, 0, band);
                met_stamp_thin_wall(g, sm, cx + d, cy + halfW, z, 1, band);
                met_stamp_thin_wall(g, sm, cx + d, cy - halfW, z, 1, band);
            }
        }
    }
}

void met_stamp_station_arteries(MacroGrid& g, SubField<CellType>& sm) {
    const int wz1 = kMetTierWalkZ[1];
    const CellType terr = met_mats().terrazzo;
    const CellType wtile = met_mats().white_ceramic_tile;
    const CellType ctile = met_mats().ceramic_tile;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int u0 = met_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           met_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 2, 2, 7, kMetAllBits, ctile);
                put_bits(g, sm, x, cy - 1, 2, 7, kMetAllBits, wtile);
                put_bits(g, sm, x, cy, 2, 7, kMetAllBits, terr);
                put_bits(g, sm, x, cy + 1, 2, 7, kMetAllBits, terr);
                put_bits(g, sm, x, cy + 2, 2, 7, kMetAllBits, ctile);

                const bool branchOpen = (u == 15 || u == 16);
                const bool ribSlot = (u == 11 || u == 16 || u == 21);
                const bool solidDeck = (u == u0 || u == u1 || ribSlot);
                met_stamp_catwalk_cell(g, sm, x, cy, wz1, solidDeck);
                met_stamp_catwalk_cell(g, sm, x, cy + 1, wz1, solidDeck);
                if (!branchOpen) {
                    met_stamp_rail(g, sm, x, cy, wz1, kMetEdgeY0,
                                   kMetRailPostsY0);
                    met_stamp_rail(g, sm, x, cy + 1, wz1, kMetEdgeY7,
                                   kMetRailPostsY7);
                }
                if (ribSlot) {
                    met_stamp_pendant_boom(g, sm, x, cy, 7, 12);
                    met_stamp_pendant_boom(g, sm, x, cy + 1, 18, 24);
                }
            }

            const int v0 = met_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           met_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 2, y, 2, 7, kMetAllBits, ctile);
                put_bits(g, sm, cx - 1, y, 2, 7, kMetAllBits, wtile);
                put_bits(g, sm, cx, y, 2, 7, kMetAllBits, terr);
                put_bits(g, sm, cx + 1, y, 2, 7, kMetAllBits, terr);
                put_bits(g, sm, cx + 2, y, 2, 7, kMetAllBits, ctile);

                const bool sideOpen = (v == 15 || v == 16);
                const bool ribSlot = (v == 11 || v == 16 || v == 21);
                const bool solidDeck = (v == v0 || v == v1 || ribSlot);
                met_stamp_catwalk_cell(g, sm, cx, y, wz1, solidDeck);
                met_stamp_catwalk_cell(g, sm, cx + 1, y, wz1, solidDeck);
                if (!sideOpen) {
                    met_stamp_rail(g, sm, cx, y, wz1, kMetEdgeX0,
                                   kMetRailPostsX0);
                    met_stamp_rail(g, sm, cx + 1, y, wz1, kMetEdgeX7,
                                   kMetRailPostsX7);
                }
                if (ribSlot) {
                    met_stamp_pendant_boom(g, sm, cx, y, 7, 12);
                    met_stamp_pendant_boom(g, sm, cx + 1, y, 18, 24);
                }
            }
        }
    }
}

void met_stamp_subway_car(MacroGrid& g, SubField<CellType>& sm, int ox,
                          int oy) {
    const CellType pconc = met_mats().painted_concrete;
    const CellType tin = met_mats().tin;
    const CellType glass = met_mats().glass;
    const CellType rub = met_mats().rubber_floor;
    const CellType tread = met_mats().tread;
    const CellType rust = met_mats().rust;
    const CellType neon = met_mats().neon_tube;

    for (int u = 10; u <= 22; ++u) {
        const bool doorSlot = (u == 12 || u == 16 || u == 20);
        const bool endCap = (u == 10 || u == 22);
        for (int v = 11; v <= 14; ++v) {
            const int x = ox + u;
            const int y = oy + v;
            const bool sideWall = (v == 11 || v == 14);
            put_bits(g, sm, x, y, 3, 0, kMetAllBits, rust);
            put_bits(g, sm, x, y, 3, 1, kMetAllBits,
                     (sideWall && doorSlot) ? tread : rub);
            if (endCap) {
                const int endAxis = 0;
                if (v == 12 || v == 13) {
                    met_stamp_thin_wall(g, sm, x, y, 3, endAxis, pconc);
                    met_stamp_window_wall(g, sm, x, y, 4, endAxis, tin);
                } else {
                    met_stamp_thin_wall(g, sm, x, y, 3, endAxis, pconc);
                    met_stamp_thin_wall(g, sm, x, y, 4, endAxis, pconc);
                }
            } else if (sideWall && !doorSlot) {
                met_stamp_thin_wall(g, sm, x, y, 3, 1, pconc);
                met_stamp_window_wall(g, sm, x, y, 4, 1, tin);
            }
            if (sideWall) {
                put_bits(g, sm, x, y, 5, 0, kMetAllBits, tin);
                put_bits(g, sm, x, y, 5, 1, kMetAllBits, tin);
            } else {
                put_bits(g, sm, x, y, 5, 2, kMetAllBits, tin);
                put_bits(g, sm, x, y, 5, 3, kMetAllBits, tin);
                if (u == 16) {
                    put_bits(g, sm, x, y, 5, 1, kMetChandelierX, neon);
                }
            }
        }
    }
    met_stamp_thin_wall(g, sm, ox + 10, oy + 12, 5, 0, glass);
    met_stamp_thin_wall(g, sm, ox + 22, oy + 13, 5, 0, glass);
}

void met_stamp_track_tunnel_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy) {
    const CellType conc = met_mats().concrete;
    const CellType dconc = met_mats().dirty_concrete;
    const CellType pconc = met_mats().painted_concrete;
    const CellType terr = met_mats().terrazzo;
    const CellType wtile = met_mats().white_ceramic_tile;
    const CellType ctile = met_mats().ceramic_tile;
    const CellType pipe = met_mats().pipe_metal;
    const CellType rubber = met_mats().rubber;
    const CellType rust = met_mats().rust;
    const CellType tin = met_mats().tin;
    const CellType wood = met_mats().wood;
    const CellType herm = met_mats().door_hermetic;

    for (int v = 7; v <= 25; ++v) {
        for (int u = 7; u <= 25; ++u) {
            const bool inTrough = (v >= 10 && v <= 17 && u >= 10 && u <= 22);
            if (inTrough) {
                const bool isRailRow =
                    (v == 11 || v == 14 || v == 15 || v == 17);
                if (isRailRow) {
                    put_bits(g, sm, ox + u, oy + v, 2, 4, kMetSleepersX, wood);
                    put_bits(g, sm, ox + u, oy + v, 2, 5, kMetTrackRailsY,
                             (u & 1) == 0 ? pipe : rust);
                }
                if (v == 10) {
                    put_bits(g, sm, ox + u, oy + v, 2, 4, kMetContactRailN,
                             rubber);
                    put_bits(g, sm, ox + u, oy + v, 2, 5, kMetContactRailN,
                             rust);
                } else if (v == 16) {
                    put_bits(g, sm, ox + u, oy + v, 2, 4, kMetContactRailS,
                             rubber);
                    put_bits(g, sm, ox + u, oy + v, 2, 5, kMetContactRailS,
                             rust);
                }
            } else {
                const bool platformEdge = (v == 9 || v == 18);
                const bool walkwayCross =
                    (u == 8 || u == 9 || u == 23 || u == 24);
                const CellType topMat = platformEdge
                    ? ctile
                    : (walkwayCross ? wtile : terr);
                put_bits(g, sm, ox + u, oy + v, 2, 7, kMetAllBits, topMat);
            }
        }
    }

    for (int u : {9, 15, 23}) {
        met_stamp_pylon(g, sm, ox + u, oy + 8, 2, 12);
        met_stamp_pylon(g, sm, ox + u, oy + 19, 2, 12);
    }

    for (int u = 10; u <= 22; ++u) {
        const bool isRib = (u == 10 || u == 14 || u == 18 || u == 22);
        const CellType archMat = isRib ? conc : dconc;
        if (isRib) {
            for (int z = 3; z <= 6; ++z) {
                put_cell(g, sm, ox + u, oy + 9, z, archMat);
                put_cell(g, sm, ox + u, oy + 18, z, archMat);
            }
        }
        put_cell(g, sm, ox + u, oy + 9, 7, archMat);
        put_cell(g, sm, ox + u, oy + 18, 7, archMat);
        put_cell(g, sm, ox + u, oy + 10, 8, archMat);
        put_cell(g, sm, ox + u, oy + 17, 8, archMat);
        if (u != 15 && u != 16) {
            put_cell(g, sm, ox + u, oy + 11, 9, archMat);
            put_cell(g, sm, ox + u, oy + 16, 9, archMat);
            for (int v = 12; v <= 15; ++v)
                put_cell(g, sm, ox + u, oy + v, 10, archMat);
        }
    }

    for (int v = 10; v <= 17; ++v) {
        for (int z = 3; z <= 8; ++z) {
            const bool frame =
                (v == 10 || v == 17 || z == 3 || z == 8);
            const bool innerGate = (v >= 12 && v <= 15 && z >= 4 && z <= 6);
            const CellType gMat =
                innerGate ? herm : (frame ? conc : rust);
            met_stamp_thin_wall(g, sm, ox + 25, oy + v, z, 0, gMat);
        }
    }

    for (int u = 10; u <= 13; ++u) {
        for (int v = 20; v <= 22; ++v) {
            const bool wall = (u == 10 || u == 13 || v == 20 || v == 22);
            const bool door = (v == 20 && (u == 11 || u == 12));
            put_cell(g, sm, ox + u, oy + v, 5, tin);
            if (!wall || door) continue;
            const int axis = (u == 10 || u == 13) ? 0 : 1;
            met_stamp_thin_wall(g, sm, ox + u, oy + v, 3, axis, pconc);
            met_stamp_window_wall(g, sm, ox + u, oy + v, 4, axis, tin);
        }
    }

    met_stamp_subway_car(g, sm, ox, oy);

    const int wz1 = kMetTierWalkZ[1];
    for (int v = 15; v <= 16; ++v) {
        for (int u = 15; u <= 16; ++u)
            met_stamp_catwalk_cell(g, sm, ox + u, oy + v, wz1, true);
    }
    for (int u = 2; u <= 14; ++u) {
        met_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz1, u >= 13);
        met_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz1, u >= 13);
        met_stamp_rail(g, sm, ox + u, oy + 15, wz1, kMetEdgeY0,
                       kMetRailPostsY0);
        met_stamp_rail(g, sm, ox + u, oy + 16, wz1, kMetEdgeY7,
                       kMetRailPostsY7);
    }
    for (int u = 17; u <= 30; ++u) {
        met_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz1, u <= 23);
        met_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz1, u <= 23);
        met_stamp_rail(g, sm, ox + u, oy + 15, wz1, kMetEdgeY0,
                       kMetRailPostsY0);
        if (u < 21 || u > 23)
            met_stamp_rail(g, sm, ox + u, oy + 16, wz1, kMetEdgeY7,
                           kMetRailPostsY7);
    }
    for (int v = 2; v <= 14; ++v) {
        met_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz1, v >= 13);
        met_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz1, v >= 13);
        met_stamp_rail(g, sm, ox + 15, oy + v, wz1, kMetEdgeX0,
                       kMetRailPostsX0);
        met_stamp_rail(g, sm, ox + 16, oy + v, wz1, kMetEdgeX7,
                       kMetRailPostsX7);
    }
    for (int v = 17; v <= 30; ++v) {
        met_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz1, v <= 19);
        met_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz1, v <= 19);
        met_stamp_rail(g, sm, ox + 15, oy + v, wz1, kMetEdgeX0,
                       kMetRailPostsX0);
        met_stamp_rail(g, sm, ox + 16, oy + v, wz1, kMetEdgeX7,
                       kMetRailPostsX7);
    }
    for (int v = 17; v <= 18; ++v) {
        for (int u = 21; u <= 23; ++u)
            met_stamp_catwalk_cell(g, sm, ox + u, oy + v, wz1, true);
    }

    for (int p : {11, 21}) {
        met_stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 12);
        met_stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 12);
        met_stamp_pendant_boom(g, sm, ox + p, oy + 16, 19, 23);
        met_stamp_pendant_boom(g, sm, ox + 16, oy + p, 19, 23);
    }
}

void met_stamp_escalator_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                             int oy) {
    const CellType conc = met_mats().concrete;
    const CellType dconc = met_mats().dirty_concrete;
    const CellType terr = met_mats().terrazzo;
    const CellType tread = met_mats().tread;
    const CellType rust = met_mats().rust;
    const CellType tin = met_mats().tin;
    const CellType pipe = met_mats().pipe_metal;
    const CellType rubber = met_mats().rubber;

    for (int v = 7; v <= 25; ++v) {
        for (int u = 7; u <= 25; ++u) {
            const bool aisle = (u == 15 || u == 16 || v == 15 || v == 16);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kMetAllBits,
                     aisle ? terr : dconc);
        }
    }

    for (int u = 18; u <= 23; ++u) {
        for (int v = 8; v <= 11; ++v) {
            const bool drum = (u == 19 || u == 20 || u == 22) && (v == 9 || v == 10);
            if (!drum) continue;
            put_cell(g, sm, ox + u, oy + v, 3, conc);
            put_cell(g, sm, ox + u, oy + v, 4, tin);
            put_cell(g, sm, ox + u, oy + v, 5, pipe);
            for (int z = 6; z <= 11; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, ox + u, oy + v, z, wz, kMetFixture4x4,
                             (z & 1) == 0 ? rust : pipe);
            }
        }
    }

    const int x0 = ox + 7;
    const int y0 = oy + 13;
    for (int z = 2; z <= 12; ++z) {
        put_cell(g, sm, x0, y0 - 1, z, (z & 3) == 0 ? rust : conc);
        put_cell(g, sm, x0, y0 + 4, z, (z & 3) == 0 ? rust : conc);
        put_cell(g, sm, x0 + 7, y0 - 1, z, (z & 3) == 0 ? rust : conc);
        put_cell(g, sm, x0 + 7, y0 + 4, z, (z & 3) == 0 ? rust : conc);
    }

    for (int f = 0; f < 5; ++f) {
        const int wz = kMetTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        if (f > 0) {
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kMetAllBits,
                             dconc);
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kMetAllBits,
                             tread);
                }
            }
        }

        const int laneY = goPosX ? y0 : (y0 + 2);
        for (int t = 0; t < 32; ++t) {
            const int topH = wz * kSubDim + kMetStepH[t];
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
            const int railH = topH + 3;
            const std::uint64_t railEdge =
                goPosX ? (std::uint64_t{1} << sx)
                       : (std::uint64_t{1} << (7 * kSubDim + sx));
            put_bits(g, sm, fx, goPosX ? laneY : (laneY + 1),
                     wrap_macro(railH >> 3), railH & 7, railEdge, rubber);
        }
    }

    const int topZ = kMetTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 6, kMetAllBits,
                     dconc);
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 7, kMetAllBits,
                     tread);
        }
    }

    for (int v = 2; v <= 30; ++v) {
        met_stamp_catwalk_cell(g, sm, ox + 15, oy + v, topZ,
                               v == 15 || v == 16 || v == 18 || v == 19);
        met_stamp_catwalk_cell(g, sm, ox + 16, oy + v, topZ,
                               v == 15 || v == 16 || v == 18 || v == 19);
        const bool westOpen = (v >= 13 && v <= 16) || v == 18 || v == 19;
        const bool eastOpen = (v == 15 || v == 16 || v == 18);
        if (!westOpen)
            met_stamp_rail(g, sm, ox + 15, oy + v, topZ, kMetEdgeX0,
                           kMetRailPostsX0);
        if (!eastOpen)
            met_stamp_rail(g, sm, ox + 16, oy + v, topZ, kMetEdgeX7,
                           kMetRailPostsX7);
    }
    for (int u = 17; u <= 30; ++u) {
        met_stamp_catwalk_cell(g, sm, ox + u, oy + 15, topZ, u == 22);
        met_stamp_catwalk_cell(g, sm, ox + u, oy + 16, topZ, u == 22);
        met_stamp_rail(g, sm, ox + u, oy + 15, topZ, kMetEdgeY0,
                       kMetRailPostsY0);
        if (u < 21 || u > 23)
            met_stamp_rail(g, sm, ox + u, oy + 16, topZ, kMetEdgeY7,
                           kMetRailPostsY7);
    }
    for (int u = 2; u <= 14; ++u) {
        met_stamp_catwalk_cell(g, sm, ox + u, oy + 18, topZ, u <= 6);
        met_stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, u <= 6);
        if (u > 6)
            met_stamp_rail(g, sm, ox + u, oy + 18, topZ, kMetEdgeY0,
                           kMetRailPostsY0);
        met_stamp_rail(g, sm, ox + u, oy + 19, topZ, kMetEdgeY7,
                       kMetRailPostsY7);
    }
    for (int v = 15; v <= 17; ++v) {
        for (int u = 2; u <= 6; ++u)
            met_stamp_catwalk_cell(g, sm, ox + u, oy + v, topZ, true);
    }
    for (int v = 17; v <= 18; ++v) {
        for (int u = 21; u <= 23; ++u)
            met_stamp_catwalk_cell(g, sm, ox + u, oy + v, topZ, true);
    }

    met_stamp_pendant_boom(g, sm, ox + 16, oy + 10, 18, 23);
    met_stamp_pendant_boom(g, sm, ox + 16, oy + 22, 18, 23);
    met_stamp_pendant_boom(g, sm, ox + 18, oy + 15, 7, 12);
}

void met_pour_track_flooding(World& world, const MetPlan& plan) {
    const CellType cWater = met_mats().water;
    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (!plan.bays[by][bx].isTrackTunnel) continue;
            for (int u = 11; u <= 21; u += 2) {
                met_pour_trough_water(world, ox + u, oy + 16, 2, 4, 5, cWater);
                met_pour_trough_water(world, ox + u, oy + 15, 2, 4, 4, cWater);
                met_pour_trough_water(world, ox + u, oy + 17, 2, 4, 4, cWater);
            }
        }
    }
}

void met_paint_stains(World& world, const MetPlan& plan) {
    const StainRGB rustStain = stain_of(met_mats().rust, 70);
    std::vector<std::uint32_t> dirty;
    dirty.reserve(32);
    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (!plan.bays[by][bx].isTrackTunnel) continue;
            const std::uint32_t baySeed = hash_u32(
                plan.salt ^ static_cast<std::uint32_t>(by * 23 + bx * 13));
            const vec3 gateOrigin{
                (static_cast<float>(ox + 25) + 0.2f) * kCellSize,
                (static_cast<float>(oy + 13) + 0.5f) * kCellSize,
                4.0f * kCellSize};
            (void)stain_splat(world, gateOrigin, vec3{-0.5f, 0.0f, -0.5f},
                              3.2f, 10, rustStain, baySeed ^ 0x4E7A0u, dirty);
        }
    }
}

void met_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kMetRoleStationHall:
            decl[kVerbStore] = 16;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 16;
            break;
        case kMetRoleDutyHermetic:
            decl[kVerbShelter] = 22;
            decl[kVerbStore] = 16;
            decl[kVerbSocial] = 10;
            break;
        case kMetRolePumpWorkshop:
            decl[kVerbStore] = 20;
            decl[kVerbDrink] = 10;
            break;
        case kMetRoleSanitaryPost:
            decl[kVerbDrink] = 18;
            decl[kVerbToilet] = 20;
            break;
        case kMetRoleShiftBuffet:
            decl[kVerbEat] = 18;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 14;
            break;
        case kMetRoleCrewDorm:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 10;
            break;
        case kMetRoleCivilShelter:
            decl[kVerbShelter] = 24;
            decl[kVerbSleep] = 12;
            decl[kVerbStore] = 16;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool met_role_hermetic(std::uint8_t role) {
    return role == kMetRoleDutyHermetic || role == kMetRoleCivilShelter;
}

}

void metro_declare_rules(World& world, int, const FloorSpec&, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kMetroGravity;
}

void metro_apply_rules(World& world, int number, const FloorSpec&,
                       std::uint32_t seed) {
    MetPlan plan;
    met_build_plan(plan, seed, number);
    met_pour_track_flooding(world, plan);
    met_paint_stains(world, plan);
}

void generate_metro_floor(World& world, int number, const FloorSpec&,
                          std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kMetDimG; ++z)
        for (int y = 0; y < kMetDimG; ++y)
            for (int x = 0; x < kMetDimG; ++x) g.clear_cell(x, y, z);

    MetPlan plan;
    met_build_plan(plan, seed, number);

    sm.reserve_pages(240000);
    met_stamp_base_strata(g, sm, plan);
    met_stamp_metro_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            if (met_is_lift_tower(nx, ny)) {
                met_stamp_station_platform_hall(g, sm, cx, cy);
            } else {
                met_stamp_service_tower(g, sm, cx, cy, kMetTowerHalf, true,
                                        true, true, true,
                                        plan.towerRole[ny][nx]);
            }
        }
    }

    met_stamp_station_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const MetBayPlan& bp = plan.bays[by][bx];
            if (bp.isTrackTunnel) {
                met_stamp_track_tunnel_bay(g, sm, ox, oy);
            } else {
                met_stamp_escalator_bay(g, sm, ox, oy);
            }
            met_stamp_service_tower(g, sm, ox + 22, oy + 22, 3, false, false,
                                    false, true, bp.annexRole);
        }
    }
}

std::uint32_t metro_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out) {
    MetPlan plan;
    met_build_plan(plan, seed, number);

    const SubMask leafX = met_wall_section(0);
    const SubMask leafY = met_wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            if (met_is_lift_tower(nx, ny)) continue;
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kMetTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kMetTierWalkZ[t]);
                out.push_back(Doorway{met_w8(cx + kMetTowerHalf), met_w8(cy),
                                      cz, 2u, 0u, leafX});
                out.push_back(Doorway{met_w8(cx - kMetTowerHalf), met_w8(cy),
                                      cz, 2u, 0u, leafX});
                out.push_back(Doorway{met_w8(cx), met_w8(cy + kMetTowerHalf),
                                      cz, 2u, 1u, leafY});
                out.push_back(Doorway{met_w8(cx), met_w8(cy - kMetTowerHalf),
                                      cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            for (int t = 0; t < kMetTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kMetTierWalkZ[t]);
                out.push_back(Doorway{met_w8(ox + 22), met_w8(oy + 19), cz, 2u,
                                      1u, leafY});
                ++n;
            }
        }
    }
    return n;
}

std::uint32_t metro_rooms(int number, std::uint32_t seed, FloorRooms& out,
                          const FloorSpec* spec) {
    MetPlan plan;
    met_build_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = met_is_lift_tower(nx, ny);
            for (int t = 0; t < kMetTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                met_fill_declared(role, decl);
                const std::uint16_t tag =
                    met_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kMetTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{met_w8(cx - 5), met_w8(cy - 5), z0, 11u, 4u,
                                kMetRoomH},
                        RoomBox{met_w8(cx - 5), met_w8(cy + 2), z0, 11u, 4u,
                                kMetRoomH},
                        RoomBox{met_w8(cx - 5), met_w8(cy - 1), z0, 4u, 3u,
                                kMetRoomH},
                        RoomBox{met_w8(cx + 2), met_w8(cy - 1), z0, 4u, 3u,
                                kMetRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{met_w8(cx - 3), met_w8(cy - 3), z0, 7u,
                                      7u, kMetRoomH};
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
            const MetBayPlan& bp = plan.bays[by][bx];
            for (int t = 0; t < kMetTierCount; ++t) {
                const std::uint8_t role = bp.annexRole[t];
                met_fill_declared(role, decl);
                const std::uint16_t tag =
                    met_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kMetTierWalkZ[t]);
                const RoomBox box{met_w8(ox + 20), met_w8(oy + 20), z0, 5u, 5u,
                                  kMetRoomH};
                if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                    ++n;
            }
        }
    }
    return n;
}

}
