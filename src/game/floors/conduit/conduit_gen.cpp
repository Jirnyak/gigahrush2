#include "game/floors/conduit/conduit.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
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

inline constexpr int kCnDim = kMacroDim;
inline constexpr int kCnMidZ = 13;
inline constexpr int kCnGantryZ = 21;
inline constexpr int kCnVaultZ = 29;
inline constexpr int kCnRoofCapZ = 32;

inline constexpr std::uint64_t kCnAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t cn_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kCnPost4x4 = cn_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kCnPipeCoreX =
    cn_rect_mask(0, 7, 1, 2) | cn_rect_mask(0, 7, 5, 6);
inline constexpr std::uint64_t kCnPipeCoreY =
    cn_rect_mask(1, 2, 0, 7) | cn_rect_mask(5, 6, 0, 7);
inline constexpr std::uint64_t kCnPipeSingleX = cn_rect_mask(0, 7, 2, 5);
inline constexpr std::uint64_t kCnPipeSingleY = cn_rect_mask(2, 5, 0, 7);
inline constexpr std::uint64_t kCnGlassX = cn_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kCnGlassY = cn_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kCnPaneX = cn_rect_mask(3, 3, 0, 7);
inline constexpr std::uint64_t kCnPaneY = cn_rect_mask(0, 7, 3, 3);
inline constexpr std::uint64_t kCnRailS = cn_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kCnRailN = cn_rect_mask(0, 7, 7, 7);

inline constexpr std::uint8_t kCnStepH[32] = {
    0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,  6,  7,  7,
    8,  8,  9,  9,  10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15,
};

struct CnMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType rubber_floor;
    CellType tread;
    CellType pipe_metal;
    CellType rust;
    CellType tin;
    CellType glass;
    CellType door_hermetic;
    CellType asphalt;
    CellType asbestos_slate;
    CellType rubble;
    CellType toxic_gas;
    CellType methane;
    CellType water;
    CellType plaster;
};

const CnMats& cn_mats() {
    static const CnMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("rubber_floor"),
        material_row("tread"),
        material_row("pipe_metal"),
        material_row("rust"),
        material_row("tin"),
        material_row("glass"),
        material_row("door_hermetic"),
        material_row("asphalt"),
        material_row("asbestos_slate"),
        material_row("rubble"),
        material_row("toxic_gas"),
        material_row("methane"),
        material_row("water"),
        material_row("plaster"),
    };
    return m;
}

struct CnRect {
    int x0, y0, x1, y1;
};

inline bool cn_in_rect(int x, int y, const CnRect& r) {
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

inline constexpr CnRect kCnAquas[4] = {
    {28, 10, 42, 22},
    {92, 10, 106, 22},
    {28, 74, 42, 86},
    {92, 74, 106, 86},
};

inline constexpr CnRect kCnDrainAdit{12, 63, 115, 65};
inline constexpr CnRect kCnDrainTrenchWest{12, 63, 19, 64};
inline constexpr CnRect kCnDrainTrenchEast{108, 63, 115, 64};
inline constexpr CnRect kCnPlasterStash{59, 18, 63, 22};
inline constexpr CnRect kCnPlasterStashNorth{59, 82, 63, 86};

inline constexpr CnRect kCnSecretS2Cands[3] = {
    {56, 52, 68, 64},
    {56, 36, 68, 48},
    {56, 112, 68, 124},
};

inline CnRect cn_pick_s2(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0xC152u) % 3u;
    return kCnSecretS2Cands[ix];
}

struct CnHubInfo {
    int cx;
    int cy;
    CnRect shelter;
    int doorX;
    int doorY;
    std::uint8_t doorAxis;
};

inline constexpr CnHubInfo kCnHubs[4] = {
    {16, 16, {4, 12, 9, 20}, 9, 16, 0u},
    {80, 16, {68, 12, 73, 20}, 73, 16, 0u},
    {16, 80, {4, 76, 9, 84}, 9, 80, 0u},
    {80, 80, {68, 76, 73, 84}, 73, 80, 0u},
};

struct CnStairTower {
    int x0;
    int y0;
};

inline constexpr CnStairTower kCnStairs[6] = {
    {48, 24}, {112, 24}, {48, 88}, {112, 88}, {12, 50}, {76, 50},
};

inline bool cn_in_any_lift_shaft(int x, int y) {
    for (const CnHubInfo& h : kCnHubs) {
        if (x >= h.cx - kFastShaftR && x <= h.cx + kFastShaftR &&
            y >= h.cy - kFastShaftR && y <= h.cy + kFastShaftR)
            return true;
    }
    return false;
}

inline bool cn_in_any_aqua(int x, int y) {
    for (const CnRect& a : kCnAquas)
        if (cn_in_rect(x, y, a)) return true;
    return false;
}

inline bool cn_in_drain_adit(int x, int y) {
    return cn_in_rect(x, y, kCnDrainAdit);
}

inline bool cn_in_drain_trench(int x, int y) {
    return cn_in_rect(x, y, kCnDrainTrenchWest) ||
           cn_in_rect(x, y, kCnDrainTrenchEast);
}

inline bool cn_in_any_stair_well(int x, int y) {
    for (const CnStairTower& st : kCnStairs) {
        if (x >= st.x0 && x <= st.x0 + 7 && y >= st.y0 && y <= st.y0 + 3)
            return true;
    }
    return false;
}

inline bool cn_in_any_stair_pad(int x, int y) {
    for (const CnStairTower& st : kCnStairs) {
        if (x >= st.x0 - 2 && x <= st.x0 + 9 && y >= st.y0 - 2 &&
            y <= st.y0 + 5)
            return true;
    }
    return false;
}

inline bool cn_is_patrol_corridor(int x, int y) {
    if (y >= 23 && y <= 26) return true;
    if (y >= 87 && y <= 90) return true;
    if (y >= 15 && y <= 17) return true;
    if (y >= 79 && y <= 81) return true;
    if (x >= 15 && x <= 17) return true;
    if (x >= 79 && x <= 81) return true;
    if (x >= 45 && x <= 47) return true;
    if (x >= 109 && x <= 111) return true;
    return false;
}

void cn_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const CnMats& m = cn_mats();
    for (int y = 0; y < kCnDim; ++y) {
        for (int x = 0; x < kCnDim; ++x) {
            put_cell(g, sm, x, y, 0, m.concrete);
            if (!cn_in_drain_adit(x, y))
                put_cell(g, sm, x, y, 1, m.dirty_concrete);
            if (!cn_in_drain_trench(x, y)) {
                for (int wz = 0; wz < 7; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kCnAllBits, m.concrete);

                CellType surf = m.dirty_concrete;
                if (cn_in_any_aqua(x, y)) {
                    surf = m.asphalt;
                } else if (cn_is_patrol_corridor(x, y)) {
                    surf = ((x + y) & 1) == 0 ? m.tread : m.rubber_floor;
                } else if (cn_in_rect(x, y, kCnSecretS2Cands[0]) ||
                           cn_in_rect(x, y, kCnSecretS2Cands[1]) ||
                           cn_in_rect(x, y, kCnSecretS2Cands[2])) {
                    surf = m.concrete;
                } else {
                    surf = ((x & 3) == 0 || (y & 3) == 0) ? m.tread
                                                          : m.dirty_concrete;
                }
                put_bits(g, sm, x, y, 2, 7, kCnAllBits, surf);
            }
        }
    }
}

void cn_stamp_drain_ramps(MacroGrid& g, SubField<CellType>& sm) {
    const CnMats& m = cn_mats();
    for (int i = 0; i < 8; ++i) {
        const int top = 22 - 2 * i;
        const int wx = kCnDrainTrenchWest.x0 + i;
        const int ex = kCnDrainTrenchEast.x1 - i;
        for (int y = kCnDrainAdit.y0; y <= kCnDrainAdit.y0 + 1; ++y) {
            for (int h = top; h > top - 2; --h) {
                put_bits(g, sm, wx, y, h >> 3, h & 7, kCnAllBits, m.tread);
                put_bits(g, sm, ex, y, h >> 3, h & 7, kCnAllBits, m.tread);
            }
        }
    }
    for (int x = kCnDrainTrenchWest.x0; x <= kCnDrainTrenchWest.x1; ++x) {
        for (int rz = 0; rz < 3; ++rz) {
            put_bits(g, sm, x, kCnDrainAdit.y0 - 1, 3, rz, kCnRailN,
                     rz == 2 ? m.pipe_metal : m.rust);
            put_bits(g, sm, x, kCnDrainAdit.y1 + 1, 3, rz, kCnRailS,
                     rz == 2 ? m.pipe_metal : m.rust);
        }
    }
    for (int x = kCnDrainTrenchEast.x0; x <= kCnDrainTrenchEast.x1; ++x) {
        for (int rz = 0; rz < 3; ++rz) {
            put_bits(g, sm, x, kCnDrainAdit.y0 - 1, 3, rz, kCnRailN,
                     rz == 2 ? m.pipe_metal : m.rust);
            put_bits(g, sm, x, kCnDrainAdit.y1 + 1, 3, rz, kCnRailS,
                     rz == 2 ? m.pipe_metal : m.rust);
        }
    }
}

void cn_stamp_ceiling_and_decks(MacroGrid& g, SubField<CellType>& sm) {
    const CnMats& m = cn_mats();
    for (int y = 0; y < kCnDim; ++y) {
        for (int x = 0; x < kCnDim; ++x) {
            const bool rib = ((x & 7) == 0 || (y & 7) == 0);
            if (rib) {
                put_cell(g, sm, x, y, kCnVaultZ - 1, m.concrete);
                put_cell(g, sm, x, y, kCnVaultZ, m.dirty_concrete);
            } else {
                for (int wz = 4; wz < kSubDim; ++wz)
                    put_bits(g, sm, x, y, kCnVaultZ, wz, kCnAllBits,
                             m.concrete);
            }
            for (int z = kCnVaultZ + 1; z <= kCnRoofCapZ; ++z)
                put_cell(g, sm, x, y, z, m.concrete);
        }
    }

    const int deckZs[2] = {kCnMidZ, kCnGantryZ};
    for (int dz : deckZs) {
        const int slabZ = dz - 1;
        for (int y = 0; y < kCnDim; ++y) {
            for (int x = 0; x < kCnDim; ++x) {
                if (cn_in_any_lift_shaft(x, y)) continue;
                if (cn_in_any_stair_well(x, y)) continue;
                if (dz == kCnMidZ && cn_in_any_aqua(x, y)) continue;

                const bool walkwayX =
                    (y >= 23 && y <= 26) || (y >= 87 && y <= 90) ||
                    (y >= 49 && y <= 51) || (y >= 113 && y <= 115);
                const bool aquaFlank =
                    (dz == kCnMidZ) &&
                    ((y >= 7 && y <= 9) || (y >= 71 && y <= 73)) &&
                    ((x >= 16 && x <= 47) || (x >= 80 && x <= 111));
                const bool walkwayY =
                    (x >= 45 && x <= 47) || (x >= 109 && x <= 111) ||
                    (x >= 13 && x <= 15) || (x >= 77 && x <= 79);
                const bool stairDeck = cn_in_any_stair_pad(x, y);
                if (!walkwayX && !aquaFlank && !walkwayY && !stairDeck) continue;

                put_bits(g, sm, x, y, slabZ, 6, kCnAllBits, m.rust);
                put_bits(g, sm, x, y, slabZ, 7, kCnAllBits, m.tread);

                if ((walkwayX || aquaFlank) && !walkwayY && !stairDeck &&
                    (x % 5) != 0) {
                    if (y == 23 || y == 87 || y == 49 || y == 113 || y == 7 ||
                        y == 71) {
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, x, y, dz, rz, kCnRailS,
                                     rz == 3 ? m.pipe_metal : m.rust);
                    }
                    if (y == 26 || y == 90 || y == 51 || y == 115) {
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, x, y, dz, rz, kCnRailN,
                                     rz == 3 ? m.pipe_metal : m.rust);
                    }
                }
            }
        }
    }
}

void cn_stamp_gas_aquariums(MacroGrid& g, SubField<CellType>& sm) {
    const CnMats& m = cn_mats();
    for (const CnRect& a : kCnAquas) {
        const int cx = (a.x0 + a.x1) / 2;
        const int cy = (a.y0 + a.y1) / 2;
        for (int y = a.y0; y <= a.y1; ++y) {
            for (int x = a.x0; x <= a.x1; ++x) {
                const bool onW = (x == a.x0);
                const bool onE = (x == a.x1);
                const bool onS = (y == a.y0);
                const bool onN = (y == a.y1);
                const bool border = onW || onE || onS || onN;
                const bool corner = (onW || onE) && (onS || onN);
                const bool mullion =
                    corner || ((onW || onE) && ((y - a.y0) % 4 == 0)) ||
                    ((onS || onN) && ((x - a.x0) % 4 == 0));

                if (!border) {
                    const bool viewPort =
                        (x >= a.x0 + 3 && x <= a.x1 - 3 && y >= a.y0 + 3 &&
                         y <= a.y1 - 3);
                    const bool tierRing =
                        viewPort &&
                        (x == a.x0 + 3 || x == a.x1 - 3 || y == a.y0 + 3 ||
                         y == a.y1 - 3);
                    const bool tierHatch =
                        viewPort && !tierRing && (y == cy) &&
                        (x == cx - 2 || x == cx + 1);
                    if (tierRing) {
                        put_bits(g, sm, x, y, 10, 3, kCnAllBits, m.tread);
                        put_bits(g, sm, x, y, 10, 4, kCnAllBits, m.tread);
                    } else if (tierHatch) {
                        put_bits(g, sm, x, y, 10, 3, kCnAllBits, m.glass);
                    } else {
                        put_bits(g, sm, x, y, 10, 3, kCnAllBits,
                                 viewPort ? m.glass : m.concrete);
                        put_bits(g, sm, x, y, 10, 4, kCnAllBits,
                                 viewPort ? m.glass : m.concrete);
                    }
                    const bool roofHatch =
                        (y == cy) && (x == cx - 3 || x == cx + 2);
                    if (roofHatch) {
                        put_bits(g, sm, x, y, 18, 7, kCnAllBits, m.glass);
                    } else {
                        put_bits(g, sm, x, y, 18, 6, kCnAllBits, m.concrete);
                        put_bits(g, sm, x, y, 18, 7, kCnAllBits, m.tread);
                        if ((y - a.y0) % 4 == 0) {
                            for (int wz = 0; wz < 6; ++wz)
                                put_bits(g, sm, x, y, 18, wz, kCnAllBits,
                                         m.concrete);
                        }
                    }
                    continue;
                }

                put_cell(g, sm, x, y, 18, m.concrete);

                for (int z = 3; z <= 17; ++z) {
                    if (mullion) {
                        put_cell(g, sm, x, y, z,
                                 (z == 10 || z == 17) ? m.door_hermetic
                                                      : m.concrete);
                    } else if (z == 10) {
                        put_cell(g, sm, x, y, z, m.concrete);
                    } else {
                        const std::uint64_t sMask =
                            (onW || onE) ? kCnGlassX : kCnGlassY;
                        const std::uint64_t pMask =
                            (onW || onE) ? kCnPaneX : kCnPaneY;
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool sill =
                                (z == 3 && wz < 2) || (z == 11 && wz < 2);
                            put_bits(g, sm, x, y, z, wz,
                                     sill ? sMask : pMask,
                                     sill ? m.concrete : m.glass);
                        }
                    }
                }
            }
        }

        for (int i = 0; i < 7; ++i) {
            const int top = 26 + 2 * i;
            for (int dy = 0; dy < 2; ++dy) {
                for (int h = top; h > top - 2; --h)
                    put_bits(g, sm, a.x0 - 4 + i, a.y0 - 2 + dy, h >> 3,
                             h & 7, kCnAllBits, m.tread);
            }
        }
        for (int i = 0; i < 6; ++i) {
            for (int dy = 0; dy < 2; ++dy) {
                put_bits(g, sm, a.x0 + 3 + i, a.y0 - 2 + dy, 4, 6, kCnAllBits,
                         m.tread);
                put_bits(g, sm, a.x0 + 3 + i, a.y0 - 2 + dy, 4, 7, kCnAllBits,
                         m.tread);
            }
        }
        for (int i = 0; i < 6; i += 3) {
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, a.x0 + 3 + i, a.y0 - 1, 4, wz, kCnAllBits,
                         m.concrete);
        }
        for (int i = 2; i < 6; ++i) {
            for (int wz = 0; wz < 3; ++wz)
                put_bits(g, sm, a.x0 + 3 + i, a.y0 - 2, 5, wz, kCnAllBits,
                         m.rust);
        }
    }
}

void cn_stamp_cascading_airlocks(MacroGrid& g, SubField<CellType>& sm) {
    const CnMats& m = cn_mats();
    static constexpr int kAirlockXs[4] = {24, 44, 88, 108};
    static constexpr int kCorridorYs[2] = {23, 87};

    for (int cy0 : kCorridorYs) {
        for (int ax : kAirlockXs) {
            for (int dy = -1; dy <= 4; ++dy) {
                const int y = cy0 + dy;
                const bool opening = (dy == 1 || dy == 2);
                const bool quietFlank = (dy == -1) && (ax == 24 || ax == 88);
                for (int z = 3; z <= 7; ++z) {
                    if (opening && (z == 3 || z == 4)) continue;
                    if (quietFlank && (z == 3 || z == 4)) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool ventLip = (z == 4 && (wz == 5 || wz == 6));
                            const bool slit = (z == 4 && (wz == 2 || wz == 3));
                            put_bits(g, sm, ax, y, z, wz,
                                     slit ? kCnGlassX : kCnPipeSingleX,
                                     slit ? m.glass
                                          : (ventLip ? m.tread : m.plaster));
                        }
                    } else {
                        put_cell(g, sm, ax, y, z,
                                 (dy == 0 || dy == 3) ? m.door_hermetic
                                                      : m.concrete);
                    }
                }
            }
        }
    }
}

void cn_stamp_hub_shelters_and_secret_s2(MacroGrid& g,
                                         SubField<CellType>& sm,
                                         const CnRect& s) {
    const CnMats& m = cn_mats();
    for (const CnHubInfo& h : kCnHubs) {
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y) {
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x) {
                const bool border = (x == h.shelter.x0 || x == h.shelter.x1 ||
                                     y == h.shelter.y0 || y == h.shelter.y1);
                if (!border) continue;
                const bool isDoor = (x == h.doorX && y == h.doorY);
                for (int z = 3; z <= 6; ++z) {
                    if (isDoor && (z == 3 || z == 4)) continue;
                    put_cell(g, sm, x, y, z, m.concrete);
                }
                const bool cnr =
                    (x == h.shelter.x0 || x == h.shelter.x1) &&
                    (y == h.shelter.y0 || y == h.shelter.y1);
                if (!isDoor && !cnr) {
                    const int nx =
                        x == h.shelter.x0 ? x + 1 : (x == h.shelter.x1 ? x - 1 : x);
                    const int ny =
                        y == h.shelter.y0 ? y + 1 : (y == h.shelter.y1 ? y - 1 : y);
                    const std::uint32_t dh = hash3(static_cast<std::uint32_t>(x),
                                                   static_cast<std::uint32_t>(y),
                                                   0x0D01u);
                    const std::uint64_t strip =
                        (nx != x) ? ((nx > x) ? cn_rect_mask(0, 0, 0, 7)
                                              : cn_rect_mask(7, 7, 0, 7))
                                  : ((ny > y) ? cn_rect_mask(0, 7, 0, 0)
                                              : cn_rect_mask(0, 7, 7, 7));
                    const CellType det =
                        (dh & 3u) == 0u
                            ? m.dirty_concrete
                            : ((dh & 3u) == 1u ? m.rust : m.concrete);
                    if (det != m.concrete) {
                        for (int z = 4; z <= 6; ++z)
                            for (int wz = 0; wz < kSubDim; ++wz)
                                put_bits(g, sm, nx, ny, z, wz, strip, det);
                    }
                }
            }
        }
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y)
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x)
                put_cell(g, sm, x, y, 7, m.concrete);
        for (int y = h.shelter.y0 + 1; y <= h.shelter.y1 - 1; ++y)
            for (int x = h.shelter.x0 + 1; x <= h.shelter.x1 - 1; ++x)
                if (((y - h.shelter.y0) & 1) == 0)
                    put_bits(g, sm, x, y, 6, 7, kCnAllBits, m.pipe_metal);
        for (int dy = -2; dy <= 2; ++dy) {
            put_bits(g, sm, h.cx + 4, h.cy + dy, 7, 6, kCnPost4x4, m.rust);
            put_bits(g, sm, h.cx + 4, h.cy + dy, 7, 7, kCnAllBits, m.pipe_metal);
        }
        for (int z = 3; z <= 6; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, h.cx + 4, h.cy - 2, z, wz, kCnPost4x4, m.concrete);
                put_bits(g, sm, h.cx + 4, h.cy + 2, z, wz, kCnPost4x4, m.concrete);
            }
        }
        for (int lx = 4; lx <= 11; ++lx) {
            put_bits(g, sm, h.cx + lx, h.cy, 2, 7, kCnPipeSingleX, m.tread);
            for (int wz = 5; wz <= 7; ++wz)
                put_bits(g, sm, h.cx + lx, h.cy, 6, wz, kCnPipeSingleX,
                         (lx & 3) == 0 ? m.rust : m.pipe_metal);
        }
    }

    const int midX = (s.x0 + s.x1) / 2;
    for (int y = s.y0; y <= s.y1; ++y) {
        for (int x = s.x0; x <= s.x1; ++x) {
            const bool border =
                (x == s.x0 || x == s.x1 || y == s.y0 || y == s.y1);
            if (!border) continue;
            const bool sluice = (y == s.y0 && (x == midX - 1 || x == midX));
            const bool northExit = (y == s.y1 && (x == midX - 1 || x == midX));
            for (int z = 3; z <= 7; ++z) {
                if (northExit && (z == 3 || z == 4)) continue;
                if (sluice && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        put_bits(g, sm, x, y, z, wz, cn_rect_mask(0, 7, 0, 0),
                                 m.rust);
                        put_bits(g, sm, x, y, z, wz, cn_rect_mask(0, 7, 1, 1),
                                 m.tin);
                    }
                } else {
                    put_cell(g, sm, x, y, z, m.concrete);
                }
            }
        }
    }
    for (int y = s.y0; y <= s.y1; ++y)
        for (int x = s.x0; x <= s.x1; ++x)
            put_cell(g, sm, x, y, 8, m.concrete);
}

void cn_stamp_plaster_stash(MacroGrid& g, SubField<CellType>& sm) {
    const CnMats& m = cn_mats();
    const CnRect alcoves[2] = {kCnPlasterStash, kCnPlasterStashNorth};
    for (int ai = 0; ai < 2; ++ai) {
        const CnRect& al = alcoves[ai];
        const int midX = (al.x0 + al.x1) / 2;
        const int peekY = ai == 0 ? al.y0 : al.y1;
        for (int y = al.y0; y <= al.y1; ++y) {
            for (int x = al.x0; x <= al.x1; ++x) {
                const bool border =
                    (x == al.x0 || x == al.x1 || y == al.y0 || y == al.y1);
                if (border) {
                    const bool peek = (y == peekY && x == midX);
                    for (int z = 3; z <= 6; ++z) {
                        if (peek && z == 4) {
                            for (int wz = 0; wz < kSubDim; ++wz) {
                                const bool slit = (wz == 2 || wz == 3);
                                put_bits(g, sm, x, y, z, wz,
                                         slit ? kCnGlassY : kCnAllBits,
                                         slit ? m.glass : m.plaster);
                            }
                        } else {
                            put_cell(g, sm, x, y, z, m.plaster);
                        }
                    }
                }
                put_cell(g, sm, x, y, 7, m.plaster);
            }
        }
    }
}

void cn_stamp_pipe_labyrinth(MacroGrid& g, SubField<CellType>& sm,
                             const CnRect& s2) {
    const CnMats& m = cn_mats();

    static constexpr int kPipeYs[10] = {6, 32, 38, 44, 68, 96, 102, 108, 118,
                                        122};
    for (int py : kPipeYs) {
        const bool lowDuck = ((py & 4) == 0);
        for (int x = 0; x < kCnDim; ++x) {
            if (cn_in_any_lift_shaft(x, py)) continue;
            if (cn_in_any_stair_pad(x, py)) continue;
            if (cn_in_any_aqua(x, py)) continue;
            if (cn_in_rect(x, py, s2)) continue;
            if (x >= 12 && x <= 20 && (py <= 22 || (py >= 74 && py <= 86)))
                continue;
            if (x >= 76 && x <= 84 && (py <= 22 || (py >= 74 && py <= 86)))
                continue;

            const bool doorwayGap = ((x % 13) == 0 || (x % 13) == 1);
            const CellType pmat = ((x & 7) == 0) ? m.rust : m.pipe_metal;

            if (!doorwayGap && !lowDuck) {
                for (int wz = 2; wz <= 6; ++wz)
                    put_bits(g, sm, x, py, 3, wz, kCnPipeCoreX, pmat);
            }
            if (lowDuck && !doorwayGap) {
                put_bits(g, sm, x, py, 3, 5, kCnPipeSingleX, m.pipe_metal);
                put_bits(g, sm, x, py, 3, 6, kCnPipeSingleX, m.pipe_metal);
                if ((x & 7) == 0) {
                    put_bits(g, sm, x, py, 3, 7, kCnPipeSingleX, m.pipe_metal);
                    put_bits(g, sm, x, py, 4, 0, kCnPipeSingleX, m.pipe_metal);
                }
            }
            for (int wz = 2; wz <= 6; ++wz)
                put_bits(g, sm, x, py, 5, wz, kCnPipeSingleX, pmat);
            for (int wz = 1; wz <= 5; ++wz)
                put_bits(g, sm, x, py, 8, wz, kCnPipeCoreX, pmat);
            for (int wz = 2; wz <= 6; ++wz)
                put_bits(g, sm, x, py, 16, wz, kCnPipeSingleX, pmat);
            for (int wz = 2; wz <= 5; ++wz)
                put_bits(g, sm, x, py, 24, wz, kCnPipeCoreX, pmat);

            if ((x % 12) == 0 && !doorwayGap) {
                for (int z = 3; z <= 25; ++z) {
                    if (z == 13 || z == 14 || z == 21 || z == 22) continue;
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, py, z, wz, kCnPost4x4, m.concrete);
                }
            }
        }
    }

    static constexpr int kPipeXs[8] = {22, 34, 58, 66, 86, 98, 118, 124};
    for (int px : kPipeXs) {
        for (int y = 0; y < kCnDim; ++y) {
            if (cn_in_any_lift_shaft(px, y)) continue;
            if (cn_in_any_stair_pad(px, y)) continue;
            if (cn_in_any_aqua(px, y)) continue;
            if (cn_in_rect(px, y, s2)) continue;
            if (cn_is_patrol_corridor(px, y)) continue;

            const CellType pmat = ((y & 7) == 0) ? m.rust : m.pipe_metal;
            for (int wz = 2; wz <= 5; ++wz)
                put_bits(g, sm, px, y, 6, wz, kCnPipeSingleY, pmat);
            for (int wz = 2; wz <= 5; ++wz)
                put_bits(g, sm, px, y, 17, wz, kCnPipeCoreY, pmat);
            for (int wz = 2; wz <= 5; ++wz)
                put_bits(g, sm, px, y, 25, wz, kCnPipeSingleY, pmat);
        }
    }
}

void cn_stamp_ring_partitions(MacroGrid& g, SubField<CellType>& sm,
                              int number, std::uint32_t seed) {
    const CnMats& m = cn_mats();
    static constexpr int kRingGaps[4][2] = {
        {39, 44}, {91, 44}, {39, 68}, {91, 68},
    };
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0xC155u);
    const int closed = static_cast<int>(h & 3u);
    for (int i = 0; i < 4; ++i) {
        if (i != closed) continue;
        const int gx = kRingGaps[i][0];
        const int gy = kRingGaps[i][1];
        for (int dx = 0; dx < 2; ++dx) {
            for (int z = 3; z <= 7; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, gx + dx, gy, z, wz, kCnAllBits,
                             z == 3 ? m.tin : m.rust);
            }
        }
    }
}

void cn_stamp_stair_towers(MacroGrid& g, SubField<CellType>& sm) {
    const CnMats& m = cn_mats();
    for (const CnStairTower& st : kCnStairs) {
        const int x0 = st.x0;
        const int y0 = st.y0;
        for (int z = 3; z <= 23; ++z) {
            put_cell(g, sm, x0, y0 - 1, z, (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0, y0 + 4, z, (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0 + 7, y0 - 1, z,
                     (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0 + 7, y0 + 4, z,
                     (z & 3) == 0 ? m.rust : m.concrete);
        }

        for (int f = 0; f < 9; ++f) {
            const int wz = 3 + 2 * f;
            const bool goPosX = (f & 1) == 0;
            const int landX = goPosX ? x0 : (x0 + 6);

            if (f > 0) {
                for (int dy = 0; dy < 4; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6,
                                 kCnAllBits, m.dirty_concrete);
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7,
                                 kCnAllBits, m.tread);
                    }
                }
            }

            const int laneY = goPosX ? y0 : (y0 + 2);
            for (int t = 0; t < 32; ++t) {
                const int topH = wz * kSubDim + kCnStepH[t];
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

}

void conduit_declare_rules(World& world, int, std::uint32_t) {
    world.gravity().regime = kConduitGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void cn_stamp_diagonals_and_detail(MacroGrid& g, SubField<CellType>& sm,
                                   const CnRect& s2, int number,
                                   std::uint32_t seed) {
    const CnMats& m = cn_mats();
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0xC1D1u);
    const bool flip = (h & 1u) != 0u;

    for (int step = 0; step < 36; ++step) {
        const int cx = 24 + step;
        const int cy = flip ? (66 - step) : (30 + step);
        if (cn_in_any_aqua(cx, cy) || cn_in_rect(cx, cy, s2) ||
            cn_in_any_stair_pad(cx, cy))
            continue;
        for (int wz = 2; wz <= 5; ++wz)
            put_bits(g, sm, cx, cy, 8, wz, kCnPost4x4,
                     (step & 3) == 0 ? m.rust : m.pipe_metal);
        put_bits(g, sm, cx, cy, 12, 6, kCnAllBits, m.rust);
        put_bits(g, sm, cx, cy, 12, 7, kCnAllBits, m.tread);
        for (int wz = 2; wz <= 5; ++wz)
            put_bits(g, sm, cx, cy, 18, wz, kCnPost4x4, m.pipe_metal);
    }

    for (int x : {30, 38}) {
        for (int wz = 0; wz < 4; ++wz) {
            put_bits(g, sm, x, 25, 3, wz, cn_rect_mask(1, 6, 2, 5),
                     wz == 3 ? m.pipe_metal : m.concrete);
            put_bits(g, sm, x + 64, 89, 3, wz, cn_rect_mask(1, 6, 2, 5),
                     wz == 3 ? m.pipe_metal : m.concrete);
        }
        put_bits(g, sm, x + 1, 24, 2, 7, cn_rect_mask(1, 6, 1, 6), m.glass);
        put_bits(g, sm, x + 1, 26, 2, 7, kCnAllBits, m.rubber_floor);
    }

    const int breachX = 32 + static_cast<int>((h >> 3) % 12u);
    const int breachY = 36 + static_cast<int>((h >> 7) % 10u);
    if (!cn_in_rect(breachX, breachY, s2)) {
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, breachX, breachY, 3, wz, cn_rect_mask(1, 6, 1, 6),
                     wz == 3 ? m.rust : m.rubble);
        put_bits(g, sm, breachX, breachY, 4, 0, kCnPost4x4, m.rust);
    }

    static constexpr int kSeedBlock[4][2] = {
        {46, 58}, {110, 58}, {46, 118}, {110, 118},
    };
    const int bIdx = static_cast<int>((h >> 11) & 3u);
    const int bx = kSeedBlock[bIdx][0];
    const int by = kSeedBlock[bIdx][1];
    for (int dx = -1; dx <= 1; ++dx) {
        if (cn_in_rect(bx + dx, by, s2) || cn_in_any_stair_pad(bx + dx, by))
            continue;
        for (int z = 3; z <= 4; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, bx + dx, by, z, wz, cn_rect_mask(0, 7, 2, 2),
                         m.rust);
                put_bits(g, sm, bx + dx, by, z, wz, cn_rect_mask(0, 7, 3, 3),
                         m.tin);
            }
        }
        for (int wz = 0; wz < 3; ++wz)
            put_bits(g, sm, bx + dx, by + 1, 3, wz, cn_rect_mask(1, 6, 1, 5),
                     m.rubble);
    }

    for (int x = 30; x <= 36; ++x) {
        if (!cn_in_rect(x, 44, s2)) {
            for (int wz = 5; wz < kSubDim; ++wz)
                put_bits(g, sm, x, 44, 3, wz, kCnPipeSingleX, m.pipe_metal);
        }
    }
    for (int x = 94; x <= 100; ++x) {
        if (!cn_in_rect(x, 108, s2)) {
            for (int wz = 5; wz < kSubDim; ++wz)
                put_bits(g, sm, x, 108, 3, wz, kCnPipeSingleX, m.pipe_metal);
        }
    }

    static constexpr int kOvbPosts[2][2] = {{36, 56}, {100, 56}};
    for (int pi = 0; pi < 2; ++pi) {
        const int px = kOvbPosts[pi][0];
        const int py = kOvbPosts[pi][1];
        for (int dx = -2; dx <= 2; ++dx) {
            if (dx == 0) continue;
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, px + dx, py - 3, 3, wz,
                         cn_rect_mask(0, 7, 2, 5),
                         wz == 3 ? m.pipe_metal : m.concrete);
                put_bits(g, sm, px + dx, py + 3, 3, wz,
                         cn_rect_mask(0, 7, 2, 5),
                         wz == 3 ? m.pipe_metal : m.concrete);
            }
        }
        for (int dy = -3; dy <= 3; ++dy) {
            put_bits(g, sm, px, py + dy, 7, 6, kCnPost4x4, m.rust);
            put_bits(g, sm, px, py + dy, 7, 7, kCnAllBits, m.pipe_metal);
        }
        for (int z = 3; z <= 6; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, px, py - 3, z, wz, kCnPost4x4, m.concrete);
                put_bits(g, sm, px, py + 3, z, wz, kCnPost4x4, m.concrete);
            }
        }
    }
}

void conduit_apply_rules(World& world, int number, std::uint32_t seed) {
    const CellType toxic = cn_mats().toxic_gas;
    const CellType meth = cn_mats().methane;
    const std::uint32_t mix =
        hash3(static_cast<std::uint32_t>(number), seed, 0xC1A4u);
    for (int ai = 0; ai < 4; ++ai) {
        const CnRect& a = kCnAquas[ai];
        const bool swapGas = ((mix >> ai) & 1u) != 0u;
        const CellType lowGas = swapGas ? meth : toxic;
        const CellType highGas = swapGas ? toxic : meth;
        for (int y = a.y0 + 1; y <= a.y1 - 1; ++y) {
            for (int x = a.x0 + 1; x <= a.x1 - 1; ++x) {
                for (int z = 3; z <= 8; ++z) {
                    for (int sz = 0; sz < kSubDim; sz += 2)
                        for (int sy = 0; sy < kSubDim; sy += 2)
                            for (int sx = 0; sx < kSubDim; sx += 2)
                                put_atom(world, x, y, z, sx, sy, sz, lowGas);
                }
                for (int z = 12; z <= 17; ++z) {
                    for (int sz = 0; sz < kSubDim; sz += 2)
                        for (int sy = 0; sy < kSubDim; sy += 2)
                            for (int sx = 0; sx < kSubDim; sx += 2)
                                put_atom(world, x, y, z, sx, sy, sz, highGas);
                }
            }
        }
    }

    const CellType water = cn_mats().water;
    for (int y = kCnDrainAdit.y0; y <= kCnDrainAdit.y1; ++y) {
        for (int x = kCnDrainAdit.x0; x <= kCnDrainAdit.x1; ++x) {
            for (int sz = 0; sz < 2; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, x, y, 1, sx, sy, sz, water);
        }
    }
}

void generate_conduit_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    for (int z = 0; z < kCnDim; ++z)
        for (int y = 0; y < kCnDim; ++y)
            for (int x = 0; x < kCnDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const CnRect s2 = cn_pick_s2(number, seed);
    sm.reserve_pages(240000);
    cn_stamp_base_strata(g, sm);
    cn_stamp_drain_ramps(g, sm);
    cn_stamp_ceiling_and_decks(g, sm);
    cn_stamp_gas_aquariums(g, sm);
    cn_stamp_cascading_airlocks(g, sm);
    cn_stamp_hub_shelters_and_secret_s2(g, sm, s2);
    cn_stamp_plaster_stash(g, sm);
    cn_stamp_pipe_labyrinth(g, sm, s2);
    cn_stamp_diagonals_and_detail(g, sm, s2, number, seed);
    cn_stamp_ring_partitions(g, sm, number, seed);
    cn_stamp_stair_towers(g, sm);
}

std::uint32_t conduit_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    out.clear();
    const auto make_leaf = [](std::uint8_t axis) {
        SubMask m;
        const std::uint64_t bits = axis == 0u ? kCnGlassX : kCnGlassY;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = bits;
        return m;
    };

    for (const CnHubInfo& h : kCnHubs) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(h.doorX);
        d.cy = static_cast<std::uint8_t>(h.doorY);
        d.cz = 3u;
        d.h = 2u;
        d.axis = h.doorAxis;
        d.leaf = make_leaf(h.doorAxis);
        out.push_back(d);
    }

    static constexpr int kAirlockXs[4] = {24, 44, 88, 108};
    static constexpr int kCorridorYs[2] = {24, 88};
    for (int cy : kCorridorYs) {
        for (int ax : kAirlockXs) {
            Doorway d;
            d.cx = static_cast<std::uint8_t>(ax);
            d.cy = static_cast<std::uint8_t>(cy);
            d.cz = 3u;
            d.h = 2u;
            d.axis = 0u;
            d.leaf = make_leaf(0u);
            out.push_back(d);
            Doorway d2 = d;
            d2.cy = static_cast<std::uint8_t>(cy + 1);
            out.push_back(d2);
        }
    }
    return static_cast<std::uint32_t>(out.size());
}

namespace {

RoomBox cn_box(int x, int y, int z, int sx, int sy, int sz) {
    RoomBox b;
    b.x = static_cast<std::uint8_t>(wrap_macro(x));
    b.y = static_cast<std::uint8_t>(wrap_macro(y));
    b.z = static_cast<std::uint8_t>(z);
    b.sx = static_cast<std::uint8_t>(sx);
    b.sy = static_cast<std::uint8_t>(sy);
    b.sz = static_cast<std::uint8_t>(sz);
    return b;
}

template <class Emit>
void cn_room_plan(int number, std::uint32_t seed, Emit&& decl) {
    std::array<std::int16_t, kVerbCount> vShelter{};
    vShelter[kVerbShelter] = 48;
    vShelter[kVerbStore] = 20;
    vShelter[kVerbDrink] = 10;

    std::array<std::int16_t, kVerbCount> vAirlock{};
    vAirlock[kVerbShelter] = 24;
    vAirlock[kVerbSocial] = 8;

    std::array<std::int16_t, kVerbCount> vCaisson{};
    vCaisson[kVerbStore] = 24;
    vCaisson[kVerbDrink] = 8;

    std::array<std::int16_t, kVerbCount> vPost{};
    vPost[kVerbStore] = 20;
    vPost[kVerbEat] = 8;
    vPost[kVerbDrink] = 10;
    vPost[kVerbToilet] = 14;
    vPost[kVerbSleep] = 6;

    for (const CnHubInfo& h : kCnHubs) {
        decl(h.shelter.x0 + 1, h.shelter.y0 + 1, 3,
             h.shelter.x1 - h.shelter.x0 - 1,
             h.shelter.y1 - h.shelter.y0 - 1, 3, kRoomTagHermetic, vShelter);
    }

    decl(112, 34, 3, 12, 12, 5, 0u, vCaisson);
    decl(44, 52, 3, 10, 10, 5, 0u, vCaisson);
    decl(112, 52, 3, 12, 10, 5, 0u, vCaisson);
    decl(44, 112, 3, 10, 9, 5, 0u, vCaisson);

    decl(25, 23, 3, 19, 4, 4, 0u, vAirlock);
    decl(89, 23, 3, 19, 4, 4, 0u, vAirlock);
    decl(25, 87, 3, 19, 4, 4, 0u, vAirlock);
    decl(89, 87, 3, 19, 4, 4, 0u, vAirlock);

    static constexpr int kPipeZones[6][2] = {
        {26, 34}, {90, 34}, {26, 98}, {90, 98}, {50, 98}, {114, 98},
    };
    for (int i = 0; i < 6; ++i) {
        decl(kPipeZones[i][0], kPipeZones[i][1], 3, 14, 12, 5, 0u,
             (i == 0 || i == 3) ? vPost : vCaisson);
        decl(kPipeZones[i][0], kPipeZones[i][1], kCnMidZ, 14, 12, 5, 0u,
             vCaisson);
        decl(kPipeZones[i][0], kPipeZones[i][1], kCnGantryZ, 14, 12, 5, 0u,
             vCaisson);
    }

    decl(32, 52, 3, 11, 11, 5, 0u, vPost);
    decl(96, 52, 3, 11, 11, 5, 0u, vPost);
    decl(26, 112, 3, 13, 9, 5, 0u, vCaisson);
    decl(88, 112, 3, 11, 9, 5, 0u, vPost);
    decl(25, 23, kCnMidZ, 19, 4, 4, 0u, vAirlock);
    decl(89, 87, kCnMidZ, 19, 4, 4, 0u, vAirlock);
    decl(25, 23, kCnGantryZ, 19, 4, 4, 0u, vAirlock);
    decl(89, 87, kCnGantryZ, 19, 4, 4, 0u, vAirlock);
    decl(kCnPlasterStash.x0 + 1, kCnPlasterStash.y0 + 1, 3,
         kCnPlasterStash.x1 - kCnPlasterStash.x0 - 1,
         kCnPlasterStash.y1 - kCnPlasterStash.y0 - 1, 3, 0u, vCaisson);
    decl(kCnPlasterStashNorth.x0 + 1, kCnPlasterStashNorth.y0 + 1, 3,
         kCnPlasterStashNorth.x1 - kCnPlasterStashNorth.x0 - 1,
         kCnPlasterStashNorth.y1 - kCnPlasterStashNorth.y0 - 1, 3, 0u,
         vCaisson);

    const CnRect s2 = cn_pick_s2(number, seed);
    decl(s2.x0 + 1, s2.y0 + 1, 3, s2.x1 - s2.x0 - 1, s2.y1 - s2.y0 - 1, 4, 0u,
         vCaisson);
}

}

std::uint32_t conduit_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    cn_room_plan(number, seed,
                 [&](int x, int y, int z, int sx, int sy, int sz,
                     std::uint16_t tags,
                     const std::array<std::int16_t, kVerbCount>& v) {
                     const RoomBox b = cn_box(x, y, z, sx, sy, sz);
                     const std::uint16_t owner =
                         floor_room_owner(seed, number, idx++, tags);
                     if (room_declare(out, &b, 1, tags, owner, v.data()) !=
                         kNoRoom)
                         ++count;
                 });
    return count;
}

namespace {

inline constexpr int kCnFootSubs[5][2] = {{4, 4}, {2, 2}, {6, 2}, {2, 6}, {6, 6}};
inline constexpr int kCnMobLoZ = 1;
inline constexpr int kCnMobBlock = 8;
inline constexpr int kCnMobTries = 16;
inline constexpr int kCnMobPerBlock = 3;
inline constexpr int kCnLiftClear = 8;

void cn_shift(const int (&a)[3], const GravityFrame& gf, int up, int ta, int tb,
              int (&out)[3]) {
    out[0] = a[0];
    out[1] = a[1];
    out[2] = a[2];
    out[gf.axis] += gf.upSign * up;
    out[gf.tanA] += ta;
    out[gf.tanB] += tb;
}

bool cn_solid(const MacroGrid& g, const int (&a)[3]) {
    const int n = kMacroDim * kSubDim;
    const int x = wrapi(a[0], n);
    const int y = wrapi(a[1], n);
    const int z = wrapi(a[2], n);
    return g.mask(x / kSubDim, y / kSubDim, z / kSubDim)
        .test(sub_bit(x % kSubDim, y % kSubDim, z % kSubDim));
}

bool cn_slab_free(const MacroGrid& g, const GravityFrame& gf,
                  const int (&foot)[3], int up, int w) {
    for (int j = -w / 2; j <= w / 2; ++j)
        for (int i = -w / 2; i <= w / 2; ++i) {
            int p[3];
            cn_shift(foot, gf, up, i, j, p);
            if (cn_solid(g, p)) return false;
        }
    return true;
}

bool cn_foot_ok(const World& world, const GravityFrame& gf,
                const int (&foot)[3]) {
    const MacroGrid& g = world.grid();
    int p[3];
    cn_shift(foot, gf, -1, 0, 0, p);
    if (cn_solid(g, foot) || !cn_solid(g, p)) return false;
    int support = 0;
    for (int j = -2; j < 2; ++j)
        for (int i = -2; i < 2; ++i) {
            cn_shift(foot, gf, -1, i, j, p);
            if (cn_solid(g, p)) ++support;
        }
    if (support < 12) return false;
    const int n = kMacroDim * kSubDim;
    const int x = wrapi(foot[0], n);
    const int y = wrapi(foot[1], n);
    const int z = wrapi(foot[2], n);
    return sub_material_at(world, x / kSubDim, y / kSubDim, z / kSubDim,
                           x % kSubDim, y % kSubDim, z % kSubDim) == kCellAir;
}

bool cn_body_free(const MacroGrid& g, const GravityFrame& gf,
                  const int (&foot)[3]) {
    for (int k = 0; k < 8; ++k)
        if (!cn_slab_free(g, gf, foot, k, 4)) return false;
    return true;
}

std::uint16_t cn_free_box(const MacroGrid& g, const GravityFrame& gf,
                          const int (&foot)[3]) {
    std::uint16_t best = 0;
    int bestScore = 0;
    for (int w = 8; w >= 4; --w) {
        int h = 0;
        while (h < 16 && cn_slab_free(g, gf, foot, h, w)) ++h;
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
void cn_column_feet(const World& world, const GravityFrame& gf, int ca, int cb,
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
            if (cn_foot_ok(world, gf, foot) && take(foot)) return;
        }
    }
}

bool cn_near_lift(int ca, int cb, int r) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0, hb = 0;
        fast_hub_cell(hub, ha, hb);
        const int da = wrap_delta(static_cast<int>(ha), ca, kMacroDim);
        const int db = wrap_delta(static_cast<int>(hb), cb, kMacroDim);
        if (std::abs(da) <= r && std::abs(db) <= r) return true;
    }
    return false;
}

bool cn_box_has(const RoomBox& b, const int (&c)[3]) {
    const int lo[3] = {b.x, b.y, b.z};
    const int size[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - lo[i], kMacroDim) >= size[i]) return false;
    return true;
}

std::uint32_t cn_room_points(const World& world, const GravityFrame& gf,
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
                if (cn_near_lift(ca, cb, kFastShaftR)) continue;
                for (const auto& s : kCnFootSubs) {
                    if (done) break;
                    cn_column_feet(world, gf, ca, cb, s[0], s[1], hLo, hHi,
                                   [&](const int (&foot)[3]) {
                                       if (!cn_body_free(world.grid(), gf, foot))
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

std::uint32_t cn_mob_points(const World& world, const GravityFrame& gf,
                            const std::vector<RoomBox>& rooms,
                            std::uint32_t salt, SpawnPoints& out) {
    const int blocks = kMacroDim / kCnMobBlock;
    std::uint32_t placed = 0;
    for (int bj = 0; bj < blocks; ++bj) {
        for (int bi = 0; bi < blocks; ++bi) {
            int heights[kCnMobPerBlock] = {};
            int got = 0;
            const std::uint32_t h0 = hash3(salt, static_cast<std::uint32_t>(bi),
                                           static_cast<std::uint32_t>(bj));
            for (std::uint32_t t = 0; t < kCnMobTries && got < kCnMobPerBlock; ++t) {
                const std::uint32_t h = hash_u32(h0 + t * 0x9E3779B9u);
                const int ca = bi * kCnMobBlock + static_cast<int>(h & 7u);
                const int cb = bj * kCnMobBlock + static_cast<int>((h >> 3) & 7u);
                if (cn_near_lift(ca, cb, kCnLiftClear - 1)) continue;
                if (cn_in_any_aqua(ca, cb)) continue;
                cn_column_feet(
                    world, gf, ca, cb, 4, 4, kCnMobLoZ, kCnVaultZ,
                    [&](const int (&foot)[3]) {
                        const int fc[3] = {wrapi(foot[0] >> 3, kMacroDim),
                                           wrapi(foot[1] >> 3, kMacroDim),
                                           wrapi(foot[2] >> 3, kMacroDim)};
                        for (const RoomBox& b : rooms)
                            if (cn_box_has(b, fc)) return false;
                        for (int q = 0; q < got; ++q)
                            if (std::abs(heights[q] - fc[gf.axis]) < 2) return false;
                        const std::uint16_t fit = cn_free_box(world.grid(), gf, foot);
                        if (fit == 0) return false;
                        if (spawn_point(out, place_of_atoms(foot[0], foot[1], foot[2]),
                                        SpawnWho::Mob, fit))
                            ++placed;
                        heights[got++] = fc[gf.axis];
                        return got >= kCnMobPerBlock;
                    });
            }
        }
    }
    return placed;
}

}

std::uint32_t conduit_points(const World& world, int number, std::uint32_t seed,
                             SpawnPoints& out) {
    const GravityFrame gf = regime_frame(kConduitGravity);
    std::vector<RoomBox> rooms;
    cn_room_plan(number, seed,
                 [&](int x, int y, int z, int sx, int sy, int sz, std::uint16_t,
                     const std::array<std::int16_t, kVerbCount>&) {
                     rooms.push_back(cn_box(x, y, z, sx, sy, sz));
                 });
    const std::uint32_t salt =
        hash3(static_cast<std::uint32_t>(number), seed, 0xC1F7u);
    std::uint32_t residents = 0;
    std::uint32_t roomsWith = 0;
    for (std::size_t r = 0; r < rooms.size(); ++r) {
        const std::uint32_t n = cn_room_points(
            world, gf, rooms[r], hash_u32(salt ^ static_cast<std::uint32_t>(r)), out);
        residents += n;
        if (n != 0) ++roomsWith;
    }
    const std::uint32_t mobs = cn_mob_points(world, gf, rooms, salt, out);
    std::printf("[conduit] точки: жителей %u в %u комнатах из %zu, мобов %u\n",
                residents, roomsWith, rooms.size(), mobs);
    return residents + mobs;
}

}
