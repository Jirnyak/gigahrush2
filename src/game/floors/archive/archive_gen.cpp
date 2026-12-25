#include "game/floors/archive/archive.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr int kArDim = kMacroDim;
inline constexpr int kArTierCount = 4;
inline constexpr int kArTierWalkZ[kArTierCount] = {3, 11, 19, 27};
inline constexpr int kArVaultRoofZ = 36;
inline constexpr int kArCeilingCapZ = 39;

inline constexpr std::uint64_t kArAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t ar_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kArCableBox =
    ar_rect_mask(1, 1, 1, 6) | ar_rect_mask(6, 6, 1, 6);
inline constexpr std::uint64_t kArBookNiche =
    ar_rect_mask(1, 1, 2, 5) | ar_rect_mask(6, 6, 2, 5);
inline constexpr std::uint64_t kArAisleLane = ar_rect_mask(2, 5, 0, 7);

inline constexpr std::uint64_t kArPost4x4 = ar_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kArPost2x2 = ar_rect_mask(3, 4, 3, 4);
inline constexpr std::uint64_t kArWallW2 = ar_rect_mask(0, 1, 0, 7);
inline constexpr std::uint64_t kArWallE2 = ar_rect_mask(6, 7, 0, 7);
inline constexpr std::uint64_t kArWallS2 = ar_rect_mask(0, 7, 0, 1);
inline constexpr std::uint64_t kArWallN2 = ar_rect_mask(0, 7, 6, 7);
inline constexpr std::uint64_t kArWallW1 = ar_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kArGlassX = ar_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kArGlassY = ar_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kArRackX = ar_rect_mask(1, 6, 2, 5);
inline constexpr std::uint64_t kArRackY = ar_rect_mask(2, 5, 1, 6);
inline constexpr std::uint64_t kArRackFrameX =
    ar_rect_mask(1, 1, 2, 5) | ar_rect_mask(6, 6, 2, 5);
inline constexpr std::uint64_t kArRackFrameY =
    ar_rect_mask(2, 5, 1, 1) | ar_rect_mask(2, 5, 6, 6);
inline constexpr std::uint64_t kArPaperCoreX = ar_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kArPaperCoreY = ar_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kArTrayMask =
    ar_rect_mask(1, 6, 1, 1) | ar_rect_mask(1, 6, 6, 6) |
    ar_rect_mask(2, 5, 3, 4);
inline constexpr std::uint64_t kArVentMask =
    ar_rect_mask(0, 1, 1, 2) | ar_rect_mask(0, 1, 5, 6);

inline constexpr std::uint8_t kArStepH[32] = {
    0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,  6,  7,  7,
    8,  8,  9,  9,  10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15,
};

struct ArMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType slab_tan;
    CellType terrazzo;
    CellType rubber_floor;
    CellType rubber;
    CellType lino;
    CellType tread;
    CellType wood;
    CellType painted_wood;
    CellType wallpaper;
    CellType plaster;
    CellType tin;
    CellType pipe_metal;
    CellType plastic;
    CellType glass;
    CellType asphalt;
    CellType rust;
    CellType rubble;
    CellType rubble_wood;
    CellType water;
    CellType acid;
};

const ArMats& ar_mats() {
    static const ArMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("rubber_floor"),
        material_row("rubber"),
        material_row("lino"),
        material_row("tread"),
        material_row("wood"),
        material_row("painted_wood"),
        material_row("wallpaper"),
        material_row("plaster"),
        material_row("tin"),
        material_row("pipe_metal"),
        material_row("plastic"),
        material_row("glass"),
        material_row("asphalt"),
        material_row("rust"),
        material_row("rubble"),
        material_row("rubble_wood"),
        material_row("water"),
        material_row("acid"),
    };
    return m;
}

struct ArRect {
    int x0, y0, x1, y1;
};

inline bool ar_in_rect(int x, int y, const ArRect& r) {
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

inline constexpr ArRect kArAquaWest{24, 8, 54, 40};
inline constexpr ArRect kArAquaEast{88, 72, 118, 104};

inline constexpr ArRect kArSecretS1Cands[3] = {
    {62, 54, 67, 58},
    {100, 46, 105, 50},
    {22, 106, 27, 110},
};

inline ArRect ar_pick_s1(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0xA851u) % 3u;
    return kArSecretS1Cands[ix];
}
inline ArRect ar_pick_s2(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0xA851u) % 3u;
    return kArSecretS1Cands[(ix + 1u) % 3u];
}
inline constexpr ArRect kArSecretS3WestTray{28, 22, 44, 26};
inline constexpr ArRect kArSecretS3WestRoom{45, 20, 49, 28};
inline constexpr ArRect kArSecretS3EastTray{92, 86, 108, 90};
inline constexpr ArRect kArSecretS3EastRoom{109, 84, 113, 92};

inline constexpr ArRect kArCryoYards[4] = {
    {62, 62, 66, 66}, {100, 106, 104, 110},
    {20, 60, 24, 64}, {92, 20, 96, 24},
};

inline bool ar_in_cryo_yard(int x, int y) {
    for (const ArRect& r : kArCryoYards)
        if (ar_in_rect(x, y, r)) return true;
    return false;
}

struct ArStairTower {
    int x0;
    int y0;
};

inline constexpr ArStairTower kArStairs[8] = {
    {38, 52}, {64, 24}, {98, 40}, {26, 94},
    {62, 88}, {108, 18}, {50, 112}, {94, 116},
};

struct ArHubInfo {
    int cx;
    int cy;
    ArRect foyer;
    ArRect shelter;
    int doorX;
    int doorY;
    std::uint8_t doorAxis;
};

inline constexpr ArHubInfo kArHubs[4] = {
    {16, 16, {10, 10, 22, 22}, {4, 12, 9, 20}, 9, 16, 0u},
    {80, 16, {74, 10, 86, 22}, {87, 12, 92, 20}, 87, 16, 0u},
    {16, 80, {10, 74, 22, 86}, {4, 76, 9, 84}, 9, 80, 0u},
    {80, 80, {74, 74, 86, 86}, {76, 87, 84, 92}, 80, 87, 1u},
};

inline bool ar_in_any_hub_foyer(int x, int y) {
    for (const ArHubInfo& h : kArHubs)
        if (ar_in_rect(x, y, h.foyer)) return true;
    return false;
}

inline bool ar_in_any_shelter(int x, int y) {
    for (const ArHubInfo& h : kArHubs)
        if (ar_in_rect(x, y, h.shelter)) return true;
    return false;
}

inline bool ar_in_any_lift_shaft(int x, int y) {
    for (const ArHubInfo& h : kArHubs) {
        if (x >= h.cx - kFastShaftR && x <= h.cx + kFastShaftR &&
            y >= h.cy - kFastShaftR && y <= h.cy + kFastShaftR)
            return true;
    }
    return false;
}

inline bool ar_in_stair_footprint(int x, int y) {
    for (const ArStairTower& st : kArStairs) {
        if (x >= st.x0 - 1 && x <= st.x0 + 8 && y >= st.y0 - 1 &&
            y <= st.y0 + 5)
            return true;
    }
    return false;
}

inline bool ar_in_stair_well(int x, int y) {
    for (const ArStairTower& st : kArStairs) {
        if (x >= st.x0 && x <= st.x0 + 7 && y >= st.y0 && y <= st.y0 + 3)
            return true;
    }
    return false;
}

inline bool ar_in_s3_subfloor(int x, int y) {
    return ar_in_rect(x, y, kArSecretS3WestTray) ||
           ar_in_rect(x, y, kArSecretS3WestRoom) ||
           ar_in_rect(x, y, kArSecretS3EastTray) ||
           ar_in_rect(x, y, kArSecretS3EastRoom);
}

inline bool ar_is_s3_hatch(int x, int y) {
    return (x == 29 && y == 24) || (x == 48 && y == 21) ||
           (x == 93 && y == 88) || (x == 112 && y == 85);
}

inline bool ar_is_main_aisle(int x, int y) {
    if (x == 16 || x == 17 || x == 80 || x == 81) return true;
    if (y == 16 || y == 17 || y == 80 || y == 81) return true;
    if (x == 58 || x == 59 || y == 46 || y == 47) return true;
    if (x == 122 || x == 123 || y == 110 || y == 111) return true;
    return false;
}

struct ArBarricade {
    int x;
    int y;
    int len;
    bool alongX;
};

inline constexpr ArBarricade kArBarricades[3][3] = {
    {
        {30, 50, 6, true}, {70, 84, 5, false}, {100, 60, 6, true},
    },
    {
        {30, 50, 6, true}, {44, 96, 5, true}, {100, 60, 6, true},
    },
    {
        {36, 28, 5, false}, {86, 56, 6, true}, {58, 100, 5, false},
    },
};

void ar_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const ArMats& m = ar_mats();
    for (int y = 0; y < kArDim; ++y) {
        for (int x = 0; x < kArDim; ++x) {
            put_cell(g, sm, x, y, 0, m.concrete);

            const bool subCavity = ar_in_s3_subfloor(x, y);
            if (!subCavity) {
                put_cell(g, sm, x, y, 1, m.dirty_concrete);
            } else {
                if ((x == 30 && y == 24) || (x == 48 && y == 22) ||
                    (x == 94 && y == 88) || (x == 112 && y == 86)) {
                    for (int wz = 0; wz <= 3; ++wz)
                        put_bits(g, sm, x, y, 1, wz, ar_rect_mask(0, 3, 1, 6),
                                 m.tread);
                    for (int wz = 0; wz <= 7; ++wz)
                        put_bits(g, sm, x, y, 1, wz, ar_rect_mask(0, 1, 1, 6),
                                 m.tread);
                }
                if (y == 22 || y == 26 || y == 86 || y == 90) {
                    put_bits(g, sm, x, y, 1, 1, kArTrayMask, m.pipe_metal);
                    put_bits(g, sm, x, y, 1, 2, ar_rect_mask(1, 6, 3, 4),
                             m.rubber);
                }
            }

            if (ar_is_s3_hatch(x, y)) {
                put_bits(g, sm, x, y, 2, 7, kArAllBits, m.lino);
                continue;
            }

            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kArAllBits, m.concrete);

            CellType surf = m.slab_tan;
            if (ar_in_rect(x, y, kArAquaWest) ||
                ar_in_rect(x, y, kArAquaEast)) {
                const bool tray = ((x & 3) == 0 || (y & 3) == 0);
                surf = tray ? m.tread : m.rubber_floor;
            } else if (ar_in_any_hub_foyer(x, y)) {
                surf = ((x + y) & 1) == 0 ? m.terrazzo : m.slab_tan;
            } else if (ar_in_any_shelter(x, y)) {
                surf = m.dirty_concrete;
            } else if (ar_in_rect(x, y, kArSecretS1Cands[0]) ||
                       ar_in_rect(x, y, kArSecretS1Cands[1]) ||
                       ar_in_rect(x, y, kArSecretS1Cands[2])) {
                surf = m.wood;
            } else if (ar_is_main_aisle(x, y)) {
                surf = m.terrazzo;
            } else {
                surf = ((x ^ y) & 1) == 0 ? m.slab_tan : m.dirty_concrete;
            }
            put_bits(g, sm, x, y, 2, 7, kArAllBits, surf);
        }
    }
}

void ar_stamp_upper_slabs_and_vault(MacroGrid& g, SubField<CellType>& sm) {
    const ArMats& m = ar_mats();
    for (int ti = 1; ti < kArTierCount; ++ti) {
        const int slabZ = kArTierWalkZ[ti] - 1;
        for (int y = 0; y < kArDim; ++y) {
            for (int x = 0; x < kArDim; ++x) {
                if (ar_in_any_lift_shaft(x, y)) continue;
                if (ar_in_stair_well(x, y)) continue;
                if (ti == 1) {
                    const bool openWest =
                        (x >= kArAquaWest.x0 + 3 && x <= kArAquaWest.x1 - 3 &&
                         y >= kArAquaWest.y0 + 3 && y <= kArAquaWest.y1 - 3);
                    const bool openEast =
                        (x >= kArAquaEast.x0 + 3 && x <= kArAquaEast.x1 - 3 &&
                         y >= kArAquaEast.y0 + 3 && y <= kArAquaEast.y1 - 3);
                    if (openWest || openEast) continue;
                    const bool foyerOpen =
                        (x >= 13 && x <= 19 && y >= 13 && y <= 19) ||
                        (x >= 77 && x <= 83 && y >= 13 && y <= 19) ||
                        (x >= 13 && x <= 19 && y >= 77 && y <= 83) ||
                        (x >= 77 && x <= 83 && y >= 77 && y <= 83);
                    if (foyerOpen) continue;
                }
                put_bits(g, sm, x, y, slabZ, 5, kArAllBits, m.concrete);
                put_bits(g, sm, x, y, slabZ, 6, kArAllBits, m.dirty_concrete);
                const bool catwalk =
                    (ti == 1 && (ar_in_rect(x, y, kArAquaWest) ||
                                 ar_in_rect(x, y, kArAquaEast))) ||
                    ar_is_main_aisle(x, y);
                put_bits(g, sm, x, y, slabZ, 7, kArAllBits,
                         catwalk ? m.tread : m.slab_tan);
            }
        }
    }

    for (int y = 0; y < kArDim; ++y) {
        for (int x = 0; x < kArDim; ++x) {
            const bool rib = ((x & 7) == 0 || (y & 7) == 0);
            if (rib) {
                put_cell(g, sm, x, y, kArVaultRoofZ - 1, m.concrete);
                put_cell(g, sm, x, y, kArVaultRoofZ, m.dirty_concrete);
            } else {
                put_bits(g, sm, x, y, kArVaultRoofZ, 4, kArAllBits,
                         m.dirty_concrete);
                put_bits(g, sm, x, y, kArVaultRoofZ, 5, kArAllBits, m.concrete);
                put_bits(g, sm, x, y, kArVaultRoofZ, 6, kArAllBits, m.concrete);
                put_bits(g, sm, x, y, kArVaultRoofZ, 7, kArAllBits, m.concrete);
            }
            for (int z = kArVaultRoofZ + 1; z <= kArCeilingCapZ; ++z)
                put_cell(g, sm, x, y, z, m.concrete);
        }
    }
}

void ar_stamp_aquarium(MacroGrid& g, SubField<CellType>& sm, const ArRect& r) {
    const ArMats& m = ar_mats();

    for (int y = r.y0; y <= r.y1; ++y) {
        for (int x = r.x0; x <= r.x1; ++x) {
            const bool onW = (x == r.x0);
            const bool onE = (x == r.x1);
            const bool onS = (y == r.y0);
            const bool onN = (y == r.y1);
            if (!onW && !onE && !onS && !onN) continue;

            const int midX = (r.x0 + r.x1) / 2;
            const int midY = (r.y0 + r.y1) / 2;
            const bool doorWE = (onW || onE) && (y == midY);
            const bool doorSN = (onS || onN) && (x == midX);
            const bool corner = (onW || onE) && (onS || onN);
            const bool mullion =
                corner || ((onW || onE) && ((y - r.y0) % 4 == 0)) ||
                ((onS || onN) && ((x - r.x0) % 4 == 0));

            for (int z = 3; z <= 17; ++z) {
                const bool atWalk = (z == 3 || z == 4 || z == 11 || z == 12);
                if (atWalk && (doorWE || doorSN)) continue;
                if (mullion) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kArPost4x4,
                                 (z == 10 || z == 17) ? m.tin : m.concrete);
                } else if (z == 3 || z == 11) {
                    const std::uint64_t wallM =
                        (onW || onE) ? kArGlassX : kArGlassY;
                    for (int wz = 0; wz < 3; ++wz)
                        put_bits(g, sm, x, y, z, wz, wallM, m.painted_concrete);
                    for (int wz = 3; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, wallM, m.glass);
                } else {
                    const std::uint64_t wallM =
                        (onW || onE) ? kArGlassX : kArGlassY;
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, wallM, m.glass);
                }
            }
        }
    }

    for (int y = r.y0 + 2; y <= r.y1 - 2; ++y) {
        for (int x = r.x0 + 2; x <= r.x1 - 2; ++x) {
            const bool railEdge =
                (x == r.x0 + 2 || x == r.x1 - 2 || y == r.y0 + 2 ||
                 y == r.y1 - 2);
            if (!railEdge) continue;
            const std::uint64_t rm =
                (x == r.x0 + 2 || x == r.x1 - 2) ? kArGlassX : kArGlassY;
            for (int wz = 0; wz < 4; ++wz) {
                const bool tinRail = (wz == 2) && (((x + y) & 3) == 0);
                put_bits(g, sm, x, y, 11, wz, rm,
                         wz == 3 ? m.tin
                                 : (tinRail ? m.pipe_metal : m.glass));
            }
        }
    }

    for (int row = 0; row < 3; ++row) {
        const int my = r.y0 + 7 + row * 8;
        for (int col = 0; col < 3; ++col) {
            const int mx = r.x0 + 7 + col * 8;
            if (mx >= r.x0 + 4 && mx <= r.x1 - 5 && my >= r.y0 + 4 &&
                my <= r.y1 - 5) {
                for (int dy = 0; dy <= 1; ++dy) {
                    for (int dx = 0; dx <= 2; ++dx) {
                        const int cx = mx + dx;
                        const int cy = my + dy;
                        if (ar_is_s3_hatch(cx, cy)) continue;
                        for (int z = 3; z <= 8; ++z) {
                            CellType mat = m.tin;
                            if (z == 3) mat = m.painted_concrete;
                            else if (z == 5 || z == 6) mat = m.plastic;
                            else if (z == 8) mat = m.pipe_metal;
                            put_cell(g, sm, cx, cy, z, mat);
                        }
                        put_bits(g, sm, cx, cy, 6, 4,
                                 dy == 0 ? kArWallS2 : kArWallN2, m.tin);
                        for (int z = 9; z <= 16; ++z) {
                            if (dx == 1 && dy == 0) {
                                for (int wz = 0; wz < kSubDim; ++wz)
                                    put_bits(g, sm, cx, cy, z, wz, kArPost2x2,
                                             m.pipe_metal);
                            }
                        }
                    }
                }
            }
        }
    }

    static constexpr int kAcidCellOff[2][2] = {{12, 11}, {20, 19}};
    for (int ci = 0; ci < 2; ++ci) {
        const int ax = r.x0 + kAcidCellOff[ci][0];
        const int ay = r.y0 + kAcidCellOff[ci][1];
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                put_bits(g, sm, ax + dx, ay + dy, 2, 7, kArAllBits, m.asphalt);
            }
        }
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                put_cell(g, sm, ax + dx, ay + dy, 2, m.asphalt);
            }
        }
        const int rim[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
        const std::uint64_t rimMask[4] = {kArWallE2, kArWallW2, kArWallN2,
                                          kArWallS2};
        for (int ri = 0; ri < 4; ++ri) {
            const int rx = ax + rim[ri][0];
            const int ry = ay + rim[ri][1];
            put_bits(g, sm, rx, ry, 3, 0, rimMask[ri], m.rubber);
            for (int wz = 1; wz < kSubDim; ++wz)
                put_bits(g, sm, rx, ry, 3, wz, rimMask[ri], m.glass);
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, rx, ry, 4, wz, rimMask[ri], m.glass);
            put_bits(g, sm, rx, ry, 4, 7, rimMask[ri], m.rubber);
            put_bits(g, sm, rx, ry, 5, 0, rimMask[ri], m.rubber);
            put_bits(g, sm, rx, ry, 5, 1, rimMask[ri], m.rubber);
        }
        for (int sy : {-1, 1}) {
            for (int sx : {-1, 1}) {
                for (int z = 3; z <= 5; ++z) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        if (z == 5 && wz > 1) break;
                        put_bits(g, sm, ax + sx, ay + sy, z, wz, kArPost2x2,
                                 m.rubber);
                    }
                }
            }
        }
        put_bits(g, sm, ax, ay, 5, 0, kArAllBits, m.glass);
        put_bits(g, sm, ax, ay, 5, 1,
                 kArWallW2 | kArWallE2 | kArWallS2 | kArWallN2, m.rubber);
    }

    const int troughY = r.y0 + 5;
    for (int x = r.x0 + 10; x <= r.x0 + 20; ++x) {
        put_bits(g, sm, x, troughY - 1, 3, 0, kArWallN2, m.asphalt);
        put_bits(g, sm, x, troughY - 1, 3, 1, kArWallN2, m.plastic);
        put_bits(g, sm, x, troughY + 1, 3, 0, kArWallS2, m.asphalt);
        put_bits(g, sm, x, troughY + 1, 3, 1, kArWallS2, m.plastic);
        put_bits(g, sm, x, troughY, 2, 7, kArAllBits, m.asphalt);
    }
    put_bits(g, sm, r.x0 + 9, troughY, 3, 0, kArWallE2, m.asphalt);
    put_bits(g, sm, r.x0 + 9, troughY, 3, 1, kArWallE2, m.plastic);
    put_bits(g, sm, r.x0 + 21, troughY, 3, 0, kArWallW2, m.asphalt);
    put_bits(g, sm, r.x0 + 21, troughY, 3, 1, kArWallW2, m.plastic);
}

void ar_stamp_hub_foyers_and_shelters(MacroGrid& g, SubField<CellType>& sm) {
    const ArMats& m = ar_mats();
    for (const ArHubInfo& h : kArHubs) {
        for (int z = 3; z <= 9; ++z) {
            const int x0 = h.foyer.x0;
            const int x1 = h.foyer.x1;
            const int y0 = h.foyer.y0;
            const int y1 = h.foyer.y1;
            for (int p = 0; p < 4; ++p) {
                const int px = (p & 1) == 0 ? x0 : x1;
                const int py = (p & 2) == 0 ? y0 : y1;
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const bool trimBand = (z == 6) && (wz == 3 || wz == 4);
                    put_bits(g, sm, px, py, z, wz, kArPost4x4,
                             trimBand ? m.tin : m.concrete);
                }
            }
        }

        const int deskX = h.cx + 4;
        const int deskY = h.cy - 4;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, deskX + dx, deskY, 3, wz, ar_rect_mask(0, 7, 2, 5),
                         wz == 3 ? m.wood : m.painted_wood);
        }

        const ArRect& sh = h.shelter;
        for (int y = sh.y0; y <= sh.y1; ++y) {
            for (int x = sh.x0; x <= sh.x1; ++x) {
                const bool border = (x == sh.x0 || x == sh.x1 || y == sh.y0 ||
                                     y == sh.y1);
                if (!border) continue;
                const bool isDoor = (x == h.doorX && y == h.doorY);
                for (int z = 3; z <= 6; ++z) {
                    if (isDoor && (z == 3 || z == 4)) continue;
                    put_cell(g, sm, x, y, z, m.concrete);
                }
            }
        }
        for (int y = sh.y0; y <= sh.y1; ++y) {
            for (int x = sh.x0; x <= sh.x1; ++x)
                put_cell(g, sm, x, y, 7, m.concrete);
        }
    }
}

void ar_stamp_secret_s1(MacroGrid& g, SubField<CellType>& sm,
                        const ArRect& s) {
    const ArMats& m = ar_mats();

    for (int y = s.y0 - 1; y <= s.y1 + 1; ++y) {
        for (int x = s.x0 - 1; x <= s.x1 + 1; ++x) {
            const bool outer =
                (x == s.x0 - 1 || x == s.x1 + 1 || y == s.y0 - 1 ||
                 y == s.y1 + 1);
            if (!outer) continue;
            const bool falseWall =
                (x == s.x0 - 1 && (y == s.y0 + 1 || y == s.y0 + 2));
            for (int z = 3; z <= 6; ++z) {
                if (falseWall && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        if (z == 4 && (wz == 5 || wz == 6)) {
                            put_bits(g, sm, x, y, z, wz, kArVentMask, m.tread);
                        } else if (z == 4 && wz == 3) {
                            put_bits(g, sm, x, y, z, wz, kArGlassX, m.glass);
                        } else {
                            put_bits(g, sm, x, y, z, wz, kArWallW1,
                                     m.wallpaper);
                            put_bits(g, sm, x, y, z, wz,
                                     ar_rect_mask(1, 1, 0, 7), m.plaster);
                        }
                    }
                } else {
                    put_cell(g, sm, x, y, z, m.concrete);
                }
            }
        }
    }
    for (int y = s.y0 - 1; y <= s.y1 + 1; ++y) {
        for (int x = s.x0 - 1; x <= s.x1 + 1; ++x)
            put_cell(g, sm, x, y, 7, m.concrete);
    }
}

void ar_stamp_secret_s2(MacroGrid& g, SubField<CellType>& sm,
                        const ArRect& s) {
    const ArMats& m = ar_mats();

    for (int y = s.y0 - 1; y <= s.y1 + 1; ++y) {
        for (int x = s.x0 - 3; x <= s.x1 + 1; ++x) {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, 2, wz, kArAllBits, m.asphalt);
        }
    }
    for (int y = s.y0 - 1; y <= s.y1 + 1; ++y) {
        for (int x = s.x0 - 1; x <= s.x1 + 1; ++x) {
            const bool outer =
                (x == s.x0 - 1 || x == s.x1 + 1 || y == s.y0 - 1 ||
                 y == s.y1 + 1);
            if (!outer) continue;
            const bool acidGate =
                (x == s.x0 - 1 && (y == s.y0 + 1 || y == s.y0 + 2));
            for (int z = 3; z <= 6; ++z) {
                if (acidGate && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool slit =
                            (z == 4 && y == s.y0 + 1 && (wz == 3 || wz == 4));
                        put_bits(g, sm, x, y, z, wz, kArGlassX,
                                 slit ? m.glass : m.rust);
                    }
                } else {
                    put_cell(g, sm, x, y, z, z == 6 ? m.tin : m.asphalt);
                }
            }
        }
    }
    for (int y = s.y0 - 1; y <= s.y1 + 1; ++y) {
        for (int x = s.x0 - 1; x <= s.x1 + 1; ++x)
            put_cell(g, sm, x, y, 7, m.asphalt);
    }
}

void ar_stamp_chief_office(MacroGrid& g, SubField<CellType>& sm) {
    const ArMats& m = ar_mats();
    for (int y = 30; y <= 35; ++y) {
        for (int x = 60; x <= 63; ++x) {
            put_bits(g, sm, x, y, 2, 7, kArAllBits, m.terrazzo);
            const bool outer = (x == 60 || x == 63 || y == 30 || y == 35);
            if (outer) {
                const bool breach = (x == 60 && (y == 31 || y == 32));
                for (int z = 3; z <= 6; ++z) {
                    if (breach && (z == 3 || z == 4)) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            if (z == 4 && (wz == 5 || wz == 6)) {
                                put_bits(g, sm, x, y, z, wz, kArVentMask,
                                         m.tread);
                            } else if (z == 4 && wz == 3) {
                                put_bits(g, sm, x, y, z, wz, kArGlassX,
                                         m.glass);
                            } else {
                                put_bits(g, sm, x, y, z, wz, kArWallW1,
                                         m.wallpaper);
                                put_bits(g, sm, x, y, z, wz,
                                         ar_rect_mask(1, 1, 0, 7), m.plaster);
                            }
                        }
                    } else {
                        put_cell(g, sm, x, y, z, m.concrete);
                    }
                }
            }
            put_cell(g, sm, x, y, 7, m.concrete);
        }
    }
}

void ar_stamp_diagonals_and_detail(MacroGrid& g, SubField<CellType>& sm,
                                   int number, std::uint32_t seed) {
    const ArMats& m = ar_mats();
    const ArRect aquas[2] = {kArAquaWest, kArAquaEast};
    const std::uint32_t flip =
        hash3(static_cast<std::uint32_t>(number), seed, 0xA8D1u);

    for (int ai = 0; ai < 2; ++ai) {
        const ArRect& r = aquas[ai];
        const bool rev = ((flip >> ai) & 1u) != 0u;
        for (int step = 3; step <= 26; ++step) {
            const int cx = r.x0 + step;
            const int cy = rev ? (r.y1 - step) : (r.y0 + step);
            if (cy < r.y0 + 3 || cy > r.y1 - 3) continue;
            for (int w = -1; w <= 1; ++w) {
                put_bits(g, sm, cx, cy + w, 10, 6, kArAllBits, m.rust);
                put_bits(g, sm, cx, cy + w, 10, 7, kArAllBits, m.tread);
                if (w == 0) {
                    put_bits(g, sm, cx, cy, 16, 4, kArTrayMask, m.pipe_metal);
                    put_bits(g, sm, cx, cy, 16, 5, ar_rect_mask(2, 5, 3, 4),
                             m.rubber);
                }
            }
        }
        for (int cx = r.x0 + 6; cx <= r.x1 - 6; cx += 6) {
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, cx, r.y0 + 3, 3, wz, ar_rect_mask(1, 6, 2, 5),
                         wz == 3 ? m.tin : m.wood);
                put_bits(g, sm, cx, r.y1 - 3, 3, wz, ar_rect_mask(1, 6, 2, 5),
                         wz == 3 ? m.tin : m.wood);
            }
        }
    }

    for (int d = 0; d < 6; ++d) {
        const std::uint32_t h =
            hash3(static_cast<std::uint32_t>(number + d * 19), seed, 0xA8B0u);
        const int rx = 20 + static_cast<int>(h % 88u);
        const int ry = 20 + static_cast<int>((h >> 8) % 88u);
        if (ar_in_any_hub_foyer(rx, ry) || ar_in_any_shelter(rx, ry) ||
            ar_in_stair_footprint(rx, ry) || ar_is_main_aisle(rx, ry) ||
            ar_in_rect(rx, ry, kArAquaWest) || ar_in_rect(rx, ry, kArAquaEast))
            continue;
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, rx, ry, 3, wz, ar_rect_mask(1, 6, 1, 6),
                     wz == 3 ? m.rust : m.rubble);
        put_bits(g, sm, rx, ry, 4, 0, ar_rect_mask(2, 5, 3, 4), m.rust);
    }

    static constexpr int kCollapseSpots[4][2] = {
        {48, 56}, {86, 42}, {48, 102}, {88, 114},
    };
    for (int ci = 0; ci < 4; ++ci) {
        const std::uint32_t ch =
            hash3(static_cast<std::uint32_t>(number + ci * 23), seed, 0xA8F1u);
        const int cx = kCollapseSpots[ci][0] + static_cast<int>(ch & 3u);
        const int cy = kCollapseSpots[ci][1] + static_cast<int>((ch >> 2) & 3u);
        if (ar_is_main_aisle(cx, cy) || ar_in_stair_footprint(cx, cy)) continue;
        for (int dx = 0; dx <= 1; ++dx) {
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, cx + dx, cy, 3, wz, ar_rect_mask(1, 6, 1, 6),
                         wz == 3 ? m.wallpaper : (wz == 2 ? m.wood : m.rubble));
        }
    }

    for (const ArHubInfo& h : kArHubs) {
        for (int dy = -5; dy <= 5; ++dy) {
            put_bits(g, sm, h.foyer.x0, h.cy + dy, 3, 0, kArWallW2,
                     m.dirty_concrete);
            put_bits(g, sm, h.foyer.x0, h.cy + dy, 6, 6, kArWallW2,
                     m.pipe_metal);
            put_bits(g, sm, h.foyer.x1, h.cy + dy, 3, 0, kArWallE2,
                     m.dirty_concrete);
            put_bits(g, sm, h.foyer.x1, h.cy + dy, 6, 6, kArWallE2,
                     m.pipe_metal);
        }
        put_bits(g, sm, h.cx + 5, h.cy, 2, 7, ar_rect_mask(1, 6, 1, 6),
                 m.glass);
        put_bits(g, sm, h.cx - 5, h.cy, 2, 7, kArAllBits, m.rubber_floor);
    }
}

void ar_stamp_mainframe_cable_trays(MacroGrid& g, SubField<CellType>& sm) {
    const ArMats& m = ar_mats();
    static constexpr int kHubX[4] = {16, 80, 16, 80};
    static constexpr int kHubY[4] = {16, 16, 80, 80};
    static constexpr int kMidX = 58;
    static constexpr int kMidY = 80;
    for (int h = 0; h < 4; ++h) {
        const int hx = kHubX[h];
        const int hy = kHubY[h];
        const int dx = (hx < kMidX) - (hx > kMidX);
        const int dy = (hy < kMidY) - (hy > kMidY);
        for (int t = 0; t <= 8; ++t) {
            const int x = hx + dx * t;
            const int y = hy + dy * t;
            if (x == hx && y == hy) continue;
            const CellType sheath[4] = {m.pipe_metal, m.rust, m.plastic,
                                        m.painted_wood};
            const CellType insul[4] = {m.rubber, m.tin, m.lino, m.tread};
            put_bits(g, sm, x, y, 2, 6, kArAisleLane, sheath[h]);
            put_bits(g, sm, x, y, 2, 7, kArAisleLane, insul[h]);
        }
    }
}

void ar_stamp_barricades(MacroGrid& g, SubField<CellType>& sm, int number,
                         std::uint32_t seed) {
    const ArMats& m = ar_mats();
    const std::uint32_t variant =
        hash3(static_cast<std::uint32_t>(number), seed, 0xA871u) % 3u;
    for (const ArBarricade& b : kArBarricades[variant]) {
        for (int t = 0; t < b.len; ++t) {
            const int x = b.alongX ? b.x + t : b.x;
            const int y = b.alongX ? b.y : b.y + t;
            if (ar_is_main_aisle(x, y) || ar_in_stair_footprint(x, y) ||
                ar_in_any_lift_shaft(x, y))
                continue;
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, x, y, 3, wz, ar_rect_mask(1, 6, 1, 6),
                         wz == 3 ? m.rubble_wood : m.wood);
            put_bits(g, sm, x, y, 4, 0, ar_rect_mask(2, 5, 2, 5),
                     m.rubble_wood);
        }
    }
    static constexpr int kCoverBaffles[4][2] = {
        {56, 44}, {61, 49}, {56, 78}, {83, 45},
    };
    for (const auto& cb : kCoverBaffles) {
        for (int dx = 0; dx <= 1; ++dx) {
            const int x = cb[0] + dx;
            const int y = cb[1];
            if (ar_is_main_aisle(x, y) || ar_in_stair_footprint(x, y) ||
                ar_in_any_hub_foyer(x, y) || ar_in_any_lift_shaft(x, y))
                continue;
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, x, y, 3, wz, ar_rect_mask(1, 6, 2, 5),
                         wz == 3 ? m.tin : m.wood);
        }
    }
}

void ar_stamp_subfloor_cable_ducts(MacroGrid& g, SubField<CellType>& sm) {
    const ArMats& m = ar_mats();
    const ArRect trays[2] = {kArSecretS3WestTray, kArSecretS3EastTray};
    for (int ti = 0; ti < 2; ++ti) {
        const ArRect& t = trays[ti];
        for (int x = t.x0; x <= t.x1; ++x) {
            for (int wz = 0; wz < 2; ++wz)
                put_bits(g, sm, x, t.y0, 1, wz, kArCableBox, m.pipe_metal);
            put_bits(g, sm, x, t.y1, 1, 0, kArCableBox, m.pipe_metal);
        }
    }
}

void ar_stamp_combustible_shelf_cell(MacroGrid& g, SubField<CellType>& sm,
                                     int x, int y, int baseZ, bool alongX,
                                     std::uint32_t h) {
    const ArMats& m = ar_mats();
    const std::uint64_t frame = alongX ? kArRackFrameX : kArRackFrameY;
    const std::uint64_t plank = alongX ? kArRackX : kArRackY;
    const std::uint64_t paper = alongX ? kArPaperCoreX : kArPaperCoreY;

    for (int dz = 0; dz < 3; ++dz) {
        const int z = baseZ + dz;
        for (int wz = 0; wz < kSubDim; ++wz) {
            if (wz == 0 || wz == 4) {
                put_bits(g, sm, x, y, z, wz, plank, m.wood);
            } else {
                put_bits(g, sm, x, y, z, wz, frame, m.wood);
                const bool gap = (((h >> (dz * 3 + (wz & 3))) & 7u) == 0u);
                if (!gap) {
                    put_bits(g, sm, x, y, z, wz, paper,
                             ((wz & 1) == 0) ? m.wallpaper : m.wood);
                }
            }
            if (z == baseZ)
                put_bits(g, sm, x, y, z, wz, kArBookNiche,
                         ((wz & 1) == 0) ? m.wallpaper : m.wood);
        }
    }
}

void ar_stamp_shelving_labyrinth(MacroGrid& g, SubField<CellType>& sm,
                                 const ArRect& s1, const ArRect& s2,
                                 std::uint32_t seed) {
    for (int ti = 0; ti < kArTierCount; ++ti) {
        const int baseZ = kArTierWalkZ[ti];
        const bool alongX = ((ti & 1) == 0);

        for (int y = 0; y < kArDim; ++y) {
            for (int x = 0; x < kArDim; ++x) {
                if (ar_in_any_lift_shaft(x, y)) continue;
                if (ar_in_stair_footprint(x, y)) continue;
                if (ar_is_main_aisle(x, y)) continue;

                if (ti == 0) {
                    if (ar_in_any_hub_foyer(x, y)) continue;
                    if (ar_in_any_shelter(x, y)) continue;
                    if (ar_in_cryo_yard(x, y)) continue;
                    if (x >= 56 && x <= 74 && y >= 29 && y <= 40) continue;
                    if (x >= 32 && x <= 42 && y >= 62 && y <= 72) continue;
                    if (x >= s1.x0 - 3 && x <= s1.x1 + 2 &&
                        y >= s1.y0 - 2 && y <= s1.y1 + 2)
                        continue;
                    if (x >= s2.x0 - 3 && x <= s2.x1 + 2 &&
                        y >= s2.y0 - 2 && y <= s2.y1 + 2)
                        continue;
                }
                if (ti <= 1) {
                    if (x >= kArAquaWest.x0 - 1 && x <= kArAquaWest.x1 + 1 &&
                        y >= kArAquaWest.y0 - 1 && y <= kArAquaWest.y1 + 1)
                        continue;
                    if (x >= kArAquaEast.x0 - 1 && x <= kArAquaEast.x1 + 1 &&
                        y >= kArAquaEast.y0 - 1 && y <= kArAquaEast.y1 + 1)
                        continue;
                }
                if (ti == 1) {
                    if (ar_in_any_hub_foyer(x, y)) continue;
                }

                const int u = alongX ? x : y;
                const int v = alongX ? y : x;

                const int pitch = ((u >> 4) & 1) == 0 ? 3 : 2;
                if ((v % pitch) != 0) continue;

                const int seg = u / 7;
                if ((u % 7) == 0) continue;
                const std::uint32_t h =
                    hash3(static_cast<std::uint32_t>(x + ti * 31),
                          static_cast<std::uint32_t>(y + seg * 17), seed);
                if ((h & 15u) == 0u) continue;

                ar_stamp_combustible_shelf_cell(g, sm, x, y, baseZ, alongX, h);
            }
        }
    }
}

void ar_stamp_stair_towers(MacroGrid& g, SubField<CellType>& sm) {
    const ArMats& m = ar_mats();
    for (const ArStairTower& st : kArStairs) {
        const int x0 = st.x0;
        const int y0 = st.y0;
        for (int z = 3; z <= 31; ++z) {
            put_cell(g, sm, x0, y0 - 1, z, (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0, y0 + 4, z, (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0 + 7, y0 - 1, z,
                     (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0 + 7, y0 + 4, z,
                     (z & 3) == 0 ? m.rust : m.concrete);
        }

        for (int f = 0; f < 12; ++f) {
            const int wz = kArTierWalkZ[0] + 2 * f;
            const bool goPosX = (f & 1) == 0;
            const int landX = goPosX ? x0 : (x0 + 6);

            if (f > 0) {
                for (int dy = 0; dy < 4; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6,
                                 kArAllBits, m.dirty_concrete);
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7,
                                 kArAllBits, m.tread);
                    }
                }
            }

            const int laneY = goPosX ? y0 : (y0 + 2);
            for (int t = 0; t < 32; ++t) {
                const int topH = wz * kSubDim + kArStepH[t];
                const int cs = t >> 3;
                const int inC = t & 7;
                const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
                const int sx = goPosX ? inC : (7 - inC);
                std::uint64_t colMask = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy)
                    colMask |= std::uint64_t{1} << (sy * kSubDim + sx);
                for (int dy = 0; dy < 2; ++dy) {
                    for (int d = 0; d < 2; ++d) {
                        const int h = topH - d;
                        if (h < 0) continue;
                        put_bits(g, sm, fx, laneY + dy, h >> 3, h & 7, colMask,
                                 d == 0 ? m.tread : m.dirty_concrete);
                    }
                }
            }
        }
    }
}

inline constexpr std::uint8_t kArHome = 0u;
inline constexpr std::uint8_t kArTech = 1u;
inline constexpr int kArAtoms = kArDim * kSubDim;
inline constexpr int kArHomeBlock = 4;
inline constexpr int kArMobSector = 16;
inline constexpr int kArMobTries = 24;
inline constexpr int kArLiftClear = 8;
inline constexpr int kArAtomTries = 9;
inline constexpr int kArAtomTry[kArAtomTries][2] = {
    {4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2}, {4, 2}, {4, 6}, {2, 4}, {6, 4},
};

struct ArPlanned {
    RoomBox box;
    std::uint8_t use;
};

RoomBox ar_box(int x, int y, int z, int sx, int sy, int sz) {
    RoomBox b;
    b.x = static_cast<std::uint8_t>(wrap_macro(x));
    b.y = static_cast<std::uint8_t>(wrap_macro(y));
    b.z = static_cast<std::uint8_t>(z);
    b.sx = static_cast<std::uint8_t>(sx);
    b.sy = static_cast<std::uint8_t>(sy);
    b.sz = static_cast<std::uint8_t>(sz);
    return b;
}

template <typename F>
void ar_room_plan(int number, std::uint32_t seed, F&& decl) {
    std::array<std::int16_t, kVerbCount> vShelter{};
    vShelter[kVerbShelter] = 40;
    vShelter[kVerbStore] = 20;
    vShelter[kVerbDrink] = 10;

    std::array<std::int16_t, kVerbCount> vFoyer{};
    vFoyer[kVerbSocial] = 12;
    vFoyer[kVerbDrink] = 8;

    std::array<std::int16_t, kVerbCount> vAqua{};
    vAqua[kVerbStore] = 24;
    vAqua[kVerbSocial] = 8;

    std::array<std::int16_t, kVerbCount> vStack{};
    vStack[kVerbStore] = 30;

    std::array<std::int16_t, kVerbCount> vBreak{};
    vBreak[kVerbEat] = 10;
    vBreak[kVerbDrink] = 12;
    vBreak[kVerbToilet] = 14;
    vBreak[kVerbSleep] = 8;

    std::array<std::int16_t, kVerbCount> vReading{};
    vReading[kVerbSocial] = 16;
    vReading[kVerbStore] = 22;
    vReading[kVerbDrink] = 10;
    vReading[kVerbSleep] = 6;

    std::array<std::int16_t, kVerbCount> vCryo{};
    vCryo[kVerbStore] = 18;
    vCryo[kVerbDrink] = 8;

    std::array<std::int16_t, kVerbCount> vWc{};
    vWc[kVerbToilet] = 22;
    vWc[kVerbDrink] = 6;

    std::array<std::int16_t, kVerbCount> vChief{};
    vChief[kVerbSocial] = 14;
    vChief[kVerbStore] = 20;
    vChief[kVerbSleep] = 6;

    for (const ArHubInfo& h : kArHubs) {
        decl(ar_box(h.shelter.x0 + 1, h.shelter.y0 + 1, 3,
                    h.shelter.x1 - h.shelter.x0 - 1,
                    h.shelter.y1 - h.shelter.y0 - 1, 3),
             kRoomTagHermetic, vShelter, kArHome);
    }

    decl(ar_box(34, 46, 3, 8, 5, 4), 0u, vFoyer, kArHome);
    decl(ar_box(68, 46, 3, 8, 5, 4), 0u, vFoyer, kArHome);
    decl(ar_box(34, 78, 3, 8, 6, 4), 0u, vFoyer, kArHome);
    decl(ar_box(96, 62, 3, 8, 6, 4), 0u, vFoyer, kArHome);

    decl(ar_box(kArAquaWest.x0 + 2, kArAquaWest.y0 + 2, 3, 26, 28, 7), 0u, vAqua,
         kArHome);
    decl(ar_box(kArAquaEast.x0 + 2, kArAquaEast.y0 + 2, 3, 26, 28, 7), 0u, vAqua,
         kArHome);
    decl(ar_box(kArAquaWest.x0 + 2, kArAquaWest.y0 + 2, 11, 26, 28, 6), 0u, vAqua,
         kArHome);
    decl(ar_box(kArAquaEast.x0 + 2, kArAquaEast.y0 + 2, 11, 26, 28, 6), 0u, vAqua,
         kArHome);

    static constexpr int kZoneCoords[8][2] = {
        {64, 30}, {100, 12}, {102, 52}, {32, 62},
        {42, 106}, {64, 100}, {12, 48}, {110, 112},
    };
    for (int i = 0; i < 8; ++i) {
        for (int ti = 0; ti < kArTierCount; ++ti) {
            const int z = kArTierWalkZ[ti];
            const auto& verbs =
                ((i == 1 || i == 4) && ti == 0)
                    ? vBreak
                    : (((i == 0 || i == 3) && ti == 0) ? vReading : vStack);
            decl(ar_box(kZoneCoords[i][0], kZoneCoords[i][1], z, 10, 10, 4), 0u,
                 verbs, kArHome);
        }
    }

    decl(ar_box(29, 22, 1, 20, 5, 1), 0u, vStack, kArTech);
    decl(ar_box(93, 86, 1, 20, 5, 1), 0u, vStack, kArTech);
    decl(ar_box(11, 11, 19, 4, 10, 4), 0u, vFoyer, kArHome);
    decl(ar_box(75, 75, 19, 4, 10, 4), 0u, vFoyer, kArHome);

    for (const ArRect& cy : kArCryoYards)
        decl(ar_box(cy.x0, cy.y0, 3, 5, 5, 3), 0u, vCryo, kArHome);

    decl(ar_box(33, 107, 3, 8, 5, 3), 0u, vWc, kArHome);
    const ArRect s1Zone = ar_pick_s1(number, seed);
    decl(ar_box(s1Zone.x0, s1Zone.y0, 3, s1Zone.x1 - s1Zone.x0 + 1,
                s1Zone.y1 - s1Zone.y0 + 1, 4),
         0u, vStack, kArHome);
    const ArRect s2Zone = ar_pick_s2(number, seed);
    decl(ar_box(s2Zone.x0, s2Zone.y0, 3, s2Zone.x1 - s2Zone.x0 + 1,
                s2Zone.y1 - s2Zone.y0 + 1, 4),
         0u, vStack, kArHome);
    decl(ar_box(61, 31, 3, 2, 4, 4), 0u, vChief, kArHome);
}

bool ar_atom_solid(const MacroGrid& g, const GravityFrame& f, const int (&p)[3],
                   int da, int db, int up) {
    int q[3] = {p[0], p[1], p[2]};
    q[f.tanA] += da;
    q[f.tanB] += db;
    q[f.axis] += up * f.upSign;
    const int x = wrapi(q[0], kArAtoms);
    const int y = wrapi(q[1], kArAtoms);
    const int z = wrapi(q[2], kArAtoms);
    const SubMask& m = g.mask(x / kSubDim, y / kSubDim, z / kSubDim);
    const int bit = sub_bit(x % kSubDim, y % kSubDim, z % kSubDim);
    return ((m.words[bit / 64] >> (bit % 64)) & 1u) != 0u;
}

bool ar_slab_free(const MacroGrid& g, const GravityFrame& f, const int (&p)[3],
                  int up, int w) {
    for (int db = -w / 2; db <= w / 2; ++db)
        for (int da = -w / 2; da <= w / 2; ++da)
            if (ar_atom_solid(g, f, p, da, db, up)) return false;
    return true;
}

bool ar_supported(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    for (int sb = -2; sb <= -1; ++sb)
        for (int sa = -2; sa <= -1; ++sa) {
            int solid = 0;
            for (int db = sb; db < sb + 4; ++db)
                for (int da = sa; da < sa + 4; ++da)
                    if (ar_atom_solid(g, f, p, da, db, -1)) ++solid;
            if (solid < 12) return false;
        }
    return true;
}

bool ar_atom_wet(const World& w, const int (&p)[3]) {
    const int x = wrapi(p[0], kArAtoms);
    const int y = wrapi(p[1], kArAtoms);
    const int z = wrapi(p[2], kArAtoms);
    const std::size_t ci = macro_index(x / kSubDim, y / kSubDim, z / kSubDim);
    const SubField<CellType>* sm = w.cached_sub_material();
    CellType mat = kCellAir;
    if (sm != nullptr && sm->paged(ci))
        mat = sm->page(ci)[sub_bit(x % kSubDim, y % kSubDim, z % kSubDim)];
    else if (w.grid().masks()[ci].empty())
        mat = w.grid().types()[ci];
    return mat != kCellAir && material_phase(mat) == MatPhase::Liquid;
}

bool ar_find_foot(const World& w, const GravityFrame& f, int (&p)[3]) {
    for (int k = 0; k < kSubDim; ++k, p[f.axis] += f.upSign)
        if (!ar_atom_solid(w.grid(), f, p, 0, 0, 0) && ar_supported(w.grid(), f, p))
            return !ar_atom_wet(w, p);
    return false;
}

bool ar_home_fits(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    for (int k = 0; k < kSubDim; ++k)
        if (!ar_slab_free(g, f, p, k, 4)) return false;
    return true;
}

std::uint16_t ar_mob_fit(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    int bestW = 0;
    int bestH = 0;
    for (int w = 8; w >= 4; --w) {
        int h = 0;
        while (h < 16 && ar_slab_free(g, f, p, h, w)) ++h;
        if (h > bestH) {
            bestH = h;
            bestW = w;
        }
    }
    return bestH >= 4 ? spawn_fit(bestW, bestH) : 0u;
}

void ar_atom_cell(const int (&p)[3], int (&c)[3]) {
    for (int i = 0; i < 3; ++i) c[i] = wrapi(p[i], kArAtoms) / kSubDim;
}

Place ar_place_at(const int (&p)[3]) {
    return place_of_atoms(wrapi(p[0], kArAtoms), wrapi(p[1], kArAtoms),
                          wrapi(p[2], kArAtoms));
}

bool ar_box_holds(const RoomBox& b, const int (&c)[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - o[i], kArDim) >= s[i]) return false;
    return true;
}

int ar_level_atom(const GravityFrame& f, int cell) {
    return f.upSign > 0 ? cell * kSubDim : cell * kSubDim + kSubDim - 1;
}

void ar_box_atom(const GravityFrame& f, const RoomBox& b, int ia, int ib, int k,
                 int (&p)[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    p[f.tanA] = (o[f.tanA] + ia) * kSubDim + kArAtomTry[k][0];
    p[f.tanB] = (o[f.tanB] + ib) * kSubDim + kArAtomTry[k][1];
    p[f.axis] = ar_level_atom(f, f.upSign > 0 ? o[f.axis] : o[f.axis] + s[f.axis] - 1);
}

bool ar_far_from_lifts(const GravityFrame& f, const int (&c)[3]) {
    for (int node = 0; node < kFastHubsPerFloor; ++node) {
        std::uint8_t ca = 0;
        std::uint8_t cb = 0;
        fast_hub_cell(node, ca, cb);
        if (std::abs(wrap_delta(ca, c[f.tanA], kArDim)) < kArLiftClear &&
            std::abs(wrap_delta(cb, c[f.tanB], kArDim)) < kArLiftClear)
            return false;
    }
    return true;
}

bool ar_mob_point(const World& w, const GravityFrame& f,
                  const std::vector<ArPlanned>& plan, int (&p)[3], SpawnPoints& out) {
    if (!ar_find_foot(w, f, p)) return false;
    int c[3];
    ar_atom_cell(p, c);
    if (!ar_far_from_lifts(f, c)) return false;
    for (const ArPlanned& r : plan)
        if (r.use == kArHome && ar_box_holds(r.box, c)) return false;
    const std::uint16_t fit = ar_mob_fit(w.grid(), f, p);
    return fit != 0u && spawn_point(out, ar_place_at(p), SpawnWho::Mob, fit);
}

std::uint32_t ar_home_points(const World& w, const GravityFrame& f, const RoomBox& b,
                             std::uint32_t salt, SpawnPoints& out,
                             std::uint16_t condRow = 0u, bool hasCond = false) {
    const int s[3] = {b.sx, b.sy, b.sz};
    const int na = s[f.tanA];
    const int nb = s[f.tanB];
    std::uint32_t placed = 0u;
    for (int ba = 0; ba < na; ba += kArHomeBlock) {
        for (int bb = 0; bb < nb; bb += kArHomeBlock) {
            const int wa = na - ba < kArHomeBlock ? na - ba : kArHomeBlock;
            const int wb = nb - bb < kArHomeBlock ? nb - bb : kArHomeBlock;
            const int cells = wa * wb;
            const int start = static_cast<int>(
                hash3(salt, static_cast<std::uint32_t>(ba),
                      static_cast<std::uint32_t>(bb)) %
                static_cast<std::uint32_t>(cells));
            bool done = false;
            for (int n = 0; n < cells && !done; ++n) {
                const int c = (start + n) % cells;
                for (int k = 0; k < kArAtomTries && !done; ++k) {
                    int p[3];
                    ar_box_atom(f, b, ba + c % wa, bb + c / wa, k, p);
                    if (!ar_find_foot(w, f, p) || !ar_home_fits(w.grid(), f, p)) continue;
                    int cell[3];
                    ar_atom_cell(p, cell);
                    if (!ar_box_holds(b, cell)) continue;
                    done = true;
                    const SpawnWho who =
                        hasCond ? SpawnWho::ResidentCond : SpawnWho::Resident;
                    const std::uint16_t row = hasCond ? condRow : std::uint16_t{0};
                    if (spawn_point(out, ar_place_at(p), who, row)) {
                        ++placed;
                        hasCond = false;
                    }
                }
            }
        }
    }
    return placed;
}

std::uint32_t ar_tech_point(const World& w, const GravityFrame& f,
                            const std::vector<ArPlanned>& plan, const RoomBox& b,
                            std::uint32_t salt, SpawnPoints& out) {
    const int s[3] = {b.sx, b.sy, b.sz};
    const int na = s[f.tanA];
    const int cells = na * s[f.tanB];
    const int start = static_cast<int>(salt % static_cast<std::uint32_t>(cells));
    for (int n = 0; n < cells; ++n) {
        const int c = (start + n) % cells;
        for (int k = 0; k < kArAtomTries; ++k) {
            int p[3];
            ar_box_atom(f, b, c % na, c / na, k, p);
            if (ar_mob_point(w, f, plan, p, out)) return 1u;
        }
    }
    return 0u;
}

std::uint32_t ar_sector_points(const World& w, const GravityFrame& f,
                               const std::vector<ArPlanned>& plan, std::uint32_t salt,
                               SpawnPoints& out) {
    std::uint32_t placed = 0u;
    for (int sb = 0; sb < kArDim; sb += kArMobSector) {
        for (int sa = 0; sa < kArDim; sa += kArMobSector) {
            for (int t = 0; t < kArMobTries; ++t) {
                const std::uint32_t h =
                    hash3(salt, static_cast<std::uint32_t>(sb * kArDim + sa),
                          static_cast<std::uint32_t>(t));
                const int k = static_cast<int>((h >> 16) % kArAtomTries);
                int p[3];
                p[f.tanA] = (sa + static_cast<int>(h % kArMobSector)) * kSubDim +
                            kArAtomTry[k][0];
                p[f.tanB] = (sb + static_cast<int>((h >> 8) % kArMobSector)) * kSubDim +
                            kArAtomTry[k][1];
                p[f.axis] = ar_level_atom(f, kArTierWalkZ[(h >> 24) % kArTierCount]);
                if (ar_mob_point(w, f, plan, p, out)) {
                    ++placed;
                    break;
                }
            }
        }
    }
    return placed;
}

}

void archive_declare_rules(World& world, int, std::uint32_t) {
    world.gravity().regime = kArchiveGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void archive_apply_rules(World& world, int, std::uint32_t) {
    const CellType water = ar_mats().water;
    const CellType acid = ar_mats().acid;
    const ArRect aquas[2] = {kArAquaWest, kArAquaEast};
    static constexpr int kAcidCellOff[2][2] = {{12, 11}, {20, 19}};
    for (const ArRect& r : aquas) {
        const int ty = r.y0 + 5;
        for (int x = r.x0 + 10; x <= r.x0 + 20; ++x) {
            for (int sz = 0; sz < 2; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, x, ty, 3, sx, sy, sz, water);
        }
        for (int ci = 0; ci < 2; ++ci) {
            const int ax = r.x0 + kAcidCellOff[ci][0];
            const int ay = r.y0 + kAcidCellOff[ci][1];
            for (int sz = 0; sz < kSubDim; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, ax, ay, 3, sx, sy, sz, acid);
            for (int sz = 0; sz < 7; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, ax, ay, 4, sx, sy, sz, acid);
        }
    }
    const ArRect s3Trays[2] = {kArSecretS3WestTray, kArSecretS3EastTray};
    for (const ArRect& t : s3Trays) {
        const int midY = (t.y0 + t.y1) / 2;
        for (int x = t.x0 + 1; x <= t.x1 - 1; ++x) {
            if (ar_is_s3_hatch(x, midY)) continue;
            for (int sz = 0; sz < 2; ++sz)
                for (int sy = 2; sy <= 5; ++sy)
                    for (int sx = 2; sx <= 5; ++sx)
                        put_atom(world, x, midY, 1, sx, sy, sz, water);
        }
    }
}

void generate_archive_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    for (int z = 0; z < kArDim; ++z)
        for (int y = 0; y < kArDim; ++y)
            for (int x = 0; x < kArDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const ArRect s1 = ar_pick_s1(number, seed);
    const ArRect s2 = ar_pick_s2(number, seed);
    sm.reserve_pages(240000);
    ar_stamp_base_strata(g, sm);
    ar_stamp_upper_slabs_and_vault(g, sm);
    ar_stamp_aquarium(g, sm, kArAquaWest);
    ar_stamp_aquarium(g, sm, kArAquaEast);
    ar_stamp_hub_foyers_and_shelters(g, sm);
    ar_stamp_secret_s1(g, sm, s1);
    ar_stamp_secret_s2(g, sm, s2);
    ar_stamp_chief_office(g, sm);
    ar_stamp_shelving_labyrinth(g, sm, s1, s2, seed);
    ar_stamp_diagonals_and_detail(g, sm, number, seed);
    ar_stamp_barricades(g, sm, number, seed);
    ar_stamp_subfloor_cable_ducts(g, sm);
    ar_stamp_mainframe_cable_trays(g, sm);
    ar_stamp_stair_towers(g, sm);
}

std::uint32_t archive_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    out.clear();
    const auto make_leaf = [](std::uint8_t axis) {
        SubMask m;
        const std::uint64_t bits =
            axis == 0u ? kArGlassX : kArGlassY;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = bits;
        return m;
    };

    for (const ArHubInfo& h : kArHubs) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(h.doorX);
        d.cy = static_cast<std::uint8_t>(h.doorY);
        d.cz = 3u;
        d.h = 2u;
        d.axis = h.doorAxis;
        d.leaf = make_leaf(h.doorAxis);
        out.push_back(d);
    }

    const ArRect aquas[2] = {kArAquaWest, kArAquaEast};
    for (const ArRect& r : aquas) {
        const int midX = (r.x0 + r.x1) / 2;
        const int midY = (r.y0 + r.y1) / 2;
        const int zs[2] = {3, 11};
        for (int z : zs) {
            Doorway dw;
            dw.cx = static_cast<std::uint8_t>(r.x0);
            dw.cy = static_cast<std::uint8_t>(midY);
            dw.cz = static_cast<std::uint8_t>(z);
            dw.h = 2u;
            dw.axis = 0u;
            dw.leaf = make_leaf(0u);
            out.push_back(dw);

            Doorway de = dw;
            de.cx = static_cast<std::uint8_t>(r.x1);
            out.push_back(de);

            Doorway ds;
            ds.cx = static_cast<std::uint8_t>(midX);
            ds.cy = static_cast<std::uint8_t>(r.y0);
            ds.cz = static_cast<std::uint8_t>(z);
            ds.h = 2u;
            ds.axis = 1u;
            ds.leaf = make_leaf(1u);
            out.push_back(ds);

            Doorway dn = ds;
            dn.cy = static_cast<std::uint8_t>(r.y1);
            out.push_back(dn);
        }
    }
    return static_cast<std::uint32_t>(out.size());
}

std::uint32_t archive_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    ar_room_plan(number, seed,
                 [&](const RoomBox& b, std::uint16_t tags,
                     const std::array<std::int16_t, kVerbCount>& v, std::uint8_t) {
                     const std::uint16_t owner =
                         floor_room_owner(seed, number, idx++, tags);
                     if (room_declare(out, &b, 1, tags, owner, v.data()) != kNoRoom)
                         ++count;
                 });
    return count;
}

std::uint32_t archive_points(const World& world, int number, std::uint32_t seed,
                             SpawnPoints& out) {
    const GravityFrame f = regime_frame(kArchiveGravity);
    std::vector<ArPlanned> plan;
    ar_room_plan(number, seed,
                 [&](const RoomBox& b, std::uint16_t,
                     const std::array<std::int16_t, kVerbCount>&, std::uint8_t use) {
                     plan.push_back(ArPlanned{b, use});
                 });
    const std::uint32_t salt = hash2(seed, static_cast<std::uint32_t>(number));
    std::uint32_t placed = 0u;
    bool viktorPut = false;
    bool chiefPut = false;
    for (std::size_t i = 0; i < plan.size(); ++i) {
        const std::uint32_t rs = hash2(salt, static_cast<std::uint32_t>(i));
        if (plan[i].use == kArHome) {
            const RoomBox& b = plan[i].box;
            const bool isViktor = !viktorPut && b.z == kArchiveGroundCoord &&
                                  b.x == kArAquaWest.x0 + 2 &&
                                  b.y == kArAquaWest.y0 + 2;
            const bool isChief = !isViktor && !chiefPut &&
                                 b.z == kArchiveGroundCoord && b.x == 64 &&
                                 b.y == 30;
            viktorPut = viktorPut || isViktor;
            chiefPut = chiefPut || isChief;
            const std::uint16_t condRow =
                isViktor ? spawn_cond("is_viktor")
                         : (isChief ? spawn_cond("is_chief_ministry")
                                    : std::uint16_t{0});
            placed += ar_home_points(world, f, b, rs, out, condRow,
                                     isViktor || isChief);
        } else {
            placed += ar_tech_point(world, f, plan, plan[i].box, rs, out);
        }
    }
    return placed + ar_sector_points(world, f, plan, salt, out);
}

}
