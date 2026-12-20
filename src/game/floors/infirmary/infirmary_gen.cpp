#include "game/floors/infirmary/infirmary.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr int kInfDim = kMacroDim;
inline constexpr int kInfTierCount = 4;
inline constexpr int kInfTierWalkZ[kInfTierCount] = {3, 11, 19, 27};
inline constexpr int kInfVaultZ = 33;
inline constexpr int kInfRoofCapZ = 36;

inline constexpr std::uint64_t kInfAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t inf_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kInfPost4x4 = inf_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kInfGlassX = inf_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kInfGlassY = inf_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kInfGlassBrokenX =
    inf_rect_mask(3, 4, 0, 1) | inf_rect_mask(3, 4, 6, 7);
inline constexpr std::uint64_t kInfRailW = inf_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kInfRailE = inf_rect_mask(7, 7, 0, 7);
inline constexpr std::uint64_t kInfRailS = inf_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kInfRailN = inf_rect_mask(0, 7, 7, 7);
inline constexpr std::uint64_t kInfVentMask =
    inf_rect_mask(0, 1, 1, 2) | inf_rect_mask(0, 1, 5, 6);

inline constexpr std::uint8_t kInfStepH[32] = {
    0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,  6,  7,  7,
    8,  8,  9,  9,  10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15,
};

struct InfMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType white_ceramic_tile;
    CellType ceramic_tile;
    CellType terrazzo;
    CellType tread;
    CellType glass;
    CellType plaster;
    CellType pipe_metal;
    CellType rust;
    CellType tin;
    CellType rubber_floor;
    CellType rubble;
    CellType alcohol;
    CellType blood;
    CellType rubble_glass;
    CellType toxic_gas;
};

const InfMats& inf_mats() {
    static const InfMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("white_ceramic_tile"),
        material_row("ceramic_tile"),
        material_row("terrazzo"),
        material_row("tread"),
        material_row("glass"),
        material_row("plaster"),
        material_row("pipe_metal"),
        material_row("rust"),
        material_row("tin"),
        material_row("rubber_floor"),
        material_row("rubble"),
        material_row("alcohol"),
        material_row("blood"),
        material_row("rubble_glass"),
        material_row("toxic_gas"),
    };
    return m;
}

struct InfRect {
    int x0, y0, x1, y1;
};

inline bool inf_in_rect(int x, int y, const InfRect& r) {
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

struct InfAtrium {
    InfRect outer;
    InfRect well;
};

inline constexpr InfAtrium kInfAtriums[2] = {
    {{24, 24, 64, 64}, {34, 34, 54, 54}},
    {{88, 24, 122, 64}, {96, 34, 114, 54}},
};

inline constexpr InfRect kInfSurgicalWing{24, 88, 60, 118};
inline constexpr InfRect kInfProcRoom{64, 52, 72, 62};
inline constexpr InfRect kInfSecretVaultCands[3] = {
    {66, 96, 76, 106},
    {50, 2, 60, 12},
    {114, 96, 124, 106},
};

inline InfRect inf_pick_vault(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x1251u) % 3u;
    return kInfSecretVaultCands[ix];
}

struct InfBreaches {
    std::uint32_t count;
    std::uint32_t box[2];
};

inline std::uint32_t inf_box_index(int ai, int ti, int side, int byIdx) {
    return static_cast<std::uint32_t>(ai * 32 + ti * 8 + side * 4 + byIdx);
}

inline InfBreaches inf_breach_boxes(int number, std::uint32_t seed) {
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x12E1u);
    InfBreaches br;
    br.count = 1u + (h & 1u);
    br.box[0] = (h >> 4) % 64u;
    br.box[1] = ((h >> 12) % 64u + 7u) % 64u;
    return br;
}

inline bool inf_box_breached(const InfBreaches& br, std::uint32_t idx) {
    for (std::uint32_t b = 0; b < br.count; ++b)
        if (br.box[b] == idx) return true;
    return false;
}

struct InfHubInfo {
    int cx;
    int cy;
    InfRect shelter;
    int doorX;
    int doorY;
    std::uint8_t doorAxis;
};

inline constexpr InfHubInfo kInfHubs[4] = {
    {16, 16, {4, 12, 9, 20}, 9, 16, 0u},
    {80, 16, {68, 12, 73, 20}, 73, 16, 0u},
    {16, 80, {4, 76, 9, 84}, 9, 80, 0u},
    {80, 80, {68, 76, 73, 84}, 73, 80, 0u},
};

struct InfStairTower {
    int x0;
    int y0;
};

inline constexpr InfStairTower kInfStairs[6] = {
    {26, 20}, {66, 40}, {90, 20}, {116, 68}, {34, 84}, {94, 84},
};

inline constexpr InfRect kInfDrainGrates[3] = {
    {12, 22, 15, 22},
    {12, 86, 15, 86},
    {90, 113, 94, 113},
};

inline bool inf_in_any_well(int x, int y) {
    for (const InfAtrium& a : kInfAtriums)
        if (inf_in_rect(x, y, a.well)) return true;
    return false;
}

inline bool inf_in_well_gallery(int x, int y) {
    for (const InfAtrium& a : kInfAtriums) {
        const InfRect ring{a.well.x0 - 4, a.well.y0 - 4, a.well.x1 + 4,
                           a.well.y1 + 4};
        if (inf_in_rect(x, y, ring) && !inf_in_rect(x, y, a.well)) return true;
    }
    return false;
}

inline bool inf_in_any_lift_shaft(int x, int y) {
    for (const InfHubInfo& h : kInfHubs) {
        if (x >= h.cx - kFastShaftR && x <= h.cx + kFastShaftR &&
            y >= h.cy - kFastShaftR && y <= h.cy + kFastShaftR)
            return true;
    }
    return false;
}

inline bool inf_in_any_stair_well(int x, int y) {
    for (const InfStairTower& st : kInfStairs) {
        if (x >= st.x0 && x <= st.x0 + 7 && y >= st.y0 && y <= st.y0 + 3)
            return true;
    }
    return false;
}

inline bool inf_is_reception_corridor(int x, int y) {
    if (x >= 13 && x <= 19) return true;
    if (x >= 77 && x <= 83) return true;
    if (y >= 13 && y <= 19) return true;
    if (y >= 77 && y <= 83) return true;
    return false;
}

void inf_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const InfMats& m = inf_mats();
    for (int y = 0; y < kInfDim; ++y) {
        for (int x = 0; x < kInfDim; ++x) {
            put_cell(g, sm, x, y, 0, m.concrete);
            put_cell(g, sm, x, y, 1, m.dirty_concrete);
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kInfAllBits, m.concrete);

            CellType surf = m.terrazzo;
            if (inf_is_reception_corridor(x, y)) {
                surf = ((x + y) & 1) == 0 ? m.white_ceramic_tile
                                          : m.terrazzo;
            } else if (inf_in_any_well(x, y) ||
                       inf_in_rect(x, y, kInfSurgicalWing)) {
                surf = ((x + y) & 1) == 0 ? m.white_ceramic_tile
                                          : m.ceramic_tile;
            } else if (inf_in_rect(x, y, kInfSecretVaultCands[0]) ||
                       inf_in_rect(x, y, kInfSecretVaultCands[1]) ||
                       inf_in_rect(x, y, kInfSecretVaultCands[2])) {
                surf = m.rubber_floor;
            } else if (x == 14 || x == 78 || y == 14 || y == 78) {
                surf = m.rubber_floor;
            } else {
                surf = ((x & 3) == 0 || (y & 3) == 0) ? m.ceramic_tile
                                                      : m.terrazzo;
            }
            put_bits(g, sm, x, y, 2, 7, kInfAllBits, surf);
        }
    }
}

void inf_stamp_tiers_and_skylight_vault(MacroGrid& g, SubField<CellType>& sm) {
    const InfMats& m = inf_mats();

    for (int ti = 1; ti < kInfTierCount; ++ti) {
        const int walkZ = kInfTierWalkZ[ti];
        const int slabZ = walkZ - 1;
        for (int y = 0; y < kInfDim; ++y) {
            for (int x = 0; x < kInfDim; ++x) {
                if (inf_in_any_lift_shaft(x, y)) continue;
                if (inf_in_any_stair_well(x, y)) continue;
                if (inf_in_any_well(x, y)) continue;
                if (ti == 1 && inf_in_rect(x, y, kInfSurgicalWing) &&
                    x >= 30 && x <= 54 && y >= 94 && y <= 112)
                    continue;

                put_bits(g, sm, x, y, slabZ, 0, kInfAllBits,
                         m.white_ceramic_tile);
                for (int wz = 1; wz < 7; ++wz)
                    put_bits(g, sm, x, y, slabZ, wz, kInfAllBits, m.concrete);
                put_bits(g, sm, x, y, slabZ, 7, kInfAllBits,
                         inf_is_reception_corridor(x, y) ? m.terrazzo
                                                         : m.white_ceramic_tile);
            }
        }
    }

    for (int y = 0; y < kInfDim; ++y) {
        for (int x = 0; x < kInfDim; ++x) {
            const bool rib = ((x & 7) == 0 || (y & 7) == 0);
            if (rib) {
                put_cell(g, sm, x, y, kInfVaultZ - 1, m.white_ceramic_tile);
                put_cell(g, sm, x, y, kInfVaultZ, m.concrete);
            } else {
                put_bits(g, sm, x, y, kInfVaultZ, 0, kInfAllBits,
                         m.white_ceramic_tile);
                for (int wz = 1; wz < kSubDim; ++wz)
                    put_bits(g, sm, x, y, kInfVaultZ, wz, kInfAllBits,
                             m.concrete);
            }
            for (int z = kInfVaultZ + 1; z <= kInfRoofCapZ; ++z)
                put_cell(g, sm, x, y, z, m.concrete);
        }
    }
}

void inf_stamp_quarantine_atriums(MacroGrid& g, SubField<CellType>& sm,
                                  int number, std::uint32_t seed) {
    const InfMats& m = inf_mats();
    const InfBreaches breaches = inf_breach_boxes(number, seed);

    for (int ai = 0; ai < 2; ++ai) {
        const InfAtrium& a = kInfAtriums[ai];

        for (int ti = 0; ti < kInfTierCount; ++ti) {
            const int wz0 = kInfTierWalkZ[ti];
            const int topZ = wz0 + 6;

            for (int y = a.well.y0 - 1; y <= a.well.y1 + 1; ++y) {
                for (int x = a.well.x0 - 1; x <= a.well.x1 + 1; ++x) {
                    const bool onW = (x == a.well.x0 - 1);
                    const bool onE = (x == a.well.x1 + 1);
                    const bool onS = (y == a.well.y0 - 1);
                    const bool onN = (y == a.well.y1 + 1);
                    if (!onW && !onE && !onS && !onN) continue;
                    const bool corner = (onW || onE) && (onS || onN);
                    const bool post =
                        corner || ((onW || onE) && ((y - a.well.y0) % 5 == 0)) ||
                        ((onS || onN) && ((x - a.well.x0) % 5 == 0));

                    if (ti > 0) {
                        const std::uint64_t rm =
                            onW ? kInfRailE
                                : (onE ? kInfRailW
                                       : (onS ? kInfRailN : kInfRailS));
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, x, y, wz0, rz, rm,
                                     rz == 3 ? m.pipe_metal : m.glass);
                    }
                    if (post) {
                        for (int z = wz0; z <= topZ; ++z)
                            for (int wz = 0; wz < kSubDim; ++wz)
                                put_bits(g, sm, x, y, z, wz, kInfPost4x4,
                                         m.white_ceramic_tile);
                    }
                }
            }

            const int boxSideW[2] = {a.outer.x0, a.well.x1 + 5};
            for (int side = 0; side < 2; ++side) {
                const int bx0 = boxSideW[side];
                const int bx1 = bx0 + 5;
                int byIdx = 0;
                for (int by0 = a.outer.y0 + 2; by0 + 6 <= a.outer.y1 - 2;
                     by0 += 8, ++byIdx) {
                    const int by1 = by0 + 6;
                    const bool breached = inf_box_breached(
                        breaches, inf_box_index(ai, ti, side, byIdx));
                    const int faceX = (side == 0) ? bx1 : bx0;
                    const int doorY = by0 + 3;

                    for (int y = by0; y <= by1; ++y) {
                        for (int x = bx0; x <= bx1; ++x) {
                            const bool onWall = (x == bx0 || x == bx1 ||
                                                 y == by0 || y == by1);
                            if (!onWall) continue;
                            const bool isDoor = (x == faceX && y == doorY);
                            const bool isGlassFront = (x == faceX && !isDoor);
                            for (int z = wz0; z <= wz0 + 3; ++z) {
                                if (isDoor && (z == wz0 || z == wz0 + 1))
                                    continue;
                                if (isGlassFront) {
                                    const std::uint64_t gm =
                                        (breached && (z == wz0 + 1))
                                            ? kInfGlassBrokenX
                                            : kInfGlassX;
                                    for (int wz = 0; wz < kSubDim; ++wz) {
                                        const bool sill =
                                            (z == wz0 && wz < 3);
                                        put_bits(g, sm, x, y, z, wz, gm,
                                                 sill ? m.ceramic_tile
                                                      : (breached && (z == wz0 + 1))
                                                            ? m.rubble_glass
                                                            : m.glass);
                                    }
                                } else {
                                    put_cell(g, sm, x, y, z,
                                             z == wz0 ? m.ceramic_tile
                                                      : m.white_ceramic_tile);
                                }
                            }
                        }
                    }
                    if (breached && ti == 0) {
                        for (int y = doorY; y <= doorY + 1; ++y)
                            for (int x = bx0 + 1; x <= bx0 + 4; ++x)
                                put_bits(g, sm, x, y, 2, 7,
                                         inf_rect_mask(2, 5, 2, 5),
                                         m.rubble_glass);
                    }
                }
            }
        }
    }
}

void inf_stamp_reception_partitions_and_surgical(MacroGrid& g,
                                                 SubField<CellType>& sm,
                                                 const InfRect& sv) {
    const InfMats& m = inf_mats();

    for (const InfHubInfo& h : kInfHubs) {
        const int px = h.cx + 6;
        for (int dy = -6; dy <= 6; ++dy) {
            if (dy >= -2 && dy <= 2) continue;
            const int y = h.cy + dy;
            const bool breached = (dy == -4 || dy == 4);
            for (int z = 3; z <= 6; ++z) {
                if (dy == -6 || dy == 6) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, px, y, z, wz, kInfPost4x4,
                                 m.white_ceramic_tile);
                } else {
                    const std::uint64_t gm =
                        (breached && z == 4) ? kInfGlassBrokenX : kInfGlassX;
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool sill = (z == 3 && wz < 2);
                        put_bits(g, sm, px, y, z, wz, gm,
                                 sill ? m.ceramic_tile : m.glass);
                    }
                }
            }
        }

        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y) {
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x) {
                const bool border = (x == h.shelter.x0 || x == h.shelter.x1 ||
                                     y == h.shelter.y0 || y == h.shelter.y1);
                if (!border) continue;
                const bool isDoor = (x == h.doorX && y == h.doorY);
                for (int z = 3; z <= 6; ++z) {
                    if (isDoor && (z == 3 || z == 4)) continue;
                    put_cell(g, sm, x, y, z,
                             z == 3 ? m.ceramic_tile : m.white_ceramic_tile);
                }
            }
        }
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y)
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x)
                put_cell(g, sm, x, y, 7, m.concrete);
    }

    const InfRect& sw = kInfSurgicalWing;
    for (int y = sw.y0; y <= sw.y1; ++y) {
        for (int x = sw.x0; x <= sw.x1; ++x) {
            const bool onW = (x == sw.x0);
            const bool onE = (x == sw.x1);
            const bool onS = (y == sw.y0);
            const bool onN = (y == sw.y1);
            if (!onW && !onE && !onS && !onN) continue;
            const bool door =
                ((onS || onN) && x >= 40 && x <= 44) ||
                ((onW || onE) && y >= 101 && y <= 105);
            const bool quietBypass = (onW && (y == 95 || y == 96));
            for (int z = 3; z <= 14; ++z) {
                if (door && (z == 3 || z == 4 || z == 11 || z == 12)) continue;
                if (quietBypass && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool slit = (z == 4 && wz == 2);
                        const bool ventLip = (z == 4 && (wz == 5 || wz == 6));
                        put_bits(g, sm, x, y, z, wz, kInfGlassX,
                                 slit ? m.glass
                                      : (ventLip ? m.tread : m.plaster));
                    }
                    continue;
                }
                const std::uint64_t gm =
                    (onW || onE) ? kInfGlassX : kInfGlassY;
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const bool sill = (z == 3 && wz < 3) || (z == 11 && wz < 3);
                    put_bits(g, sm, x, y, z, wz, gm,
                             sill ? m.ceramic_tile : m.glass);
                }
            }
        }
    }

    const int midX = (sv.x0 + sv.x1) / 2;
    const int midY = (sv.y0 + sv.y1) / 2;
    for (int y = sv.y0; y <= sv.y1; ++y) {
        for (int x = sv.x0; x <= sv.x1; ++x) {
            const bool border =
                (x == sv.x0 || x == sv.x1 || y == sv.y0 || y == sv.y1);
            if (!border) continue;
            const bool s1Wall = (x == sv.x0 && (y == midY - 1 || y == midY));
            const bool s2Vent = (y == sv.y0 && (x == midX - 1 || x == midX));
            for (int z = 3; z <= 6; ++z) {
                if (s1Wall && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        if (z == 4 && (wz == 5 || wz == 6)) {
                            put_bits(g, sm, x, y, z, wz, kInfVentMask, m.tread);
                        } else {
                            put_bits(g, sm, x, y, z, wz,
                                     inf_rect_mask(0, 0, 0, 7),
                                     m.white_ceramic_tile);
                            put_bits(g, sm, x, y, z, wz,
                                     inf_rect_mask(1, 1, 0, 7), m.plaster);
                        }
                    }
                } else if (s2Vent && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        put_bits(g, sm, x, y, z, wz,
                                 inf_rect_mask(0, 7, 0, 0), m.rust);
                        put_bits(g, sm, x, y, z, wz,
                                 inf_rect_mask(0, 7, 1, 1), m.tin);
                    }
                } else {
                    put_cell(g, sm, x, y, z, m.concrete);
                }
            }
        }
    }
    for (int y = sv.y0; y <= sv.y1; ++y)
        for (int x = sv.x0; x <= sv.x1; ++x)
            put_cell(g, sm, x, y, 7, m.concrete);

    const InfRect& pr = kInfProcRoom;
    const int prMidY = (pr.y0 + pr.y1) / 2;
    for (int y = pr.y0; y <= pr.y1; ++y) {
        for (int x = pr.x0; x <= pr.x1; ++x) {
            const bool border =
                (x == pr.x0 || x == pr.x1 || y == pr.y0 || y == pr.y1);
            if (!border) continue;
            const bool s1Breach = (x == pr.x0 && (y == prMidY - 1 || y == prMidY));
            const bool obsWindow = (x == pr.x1 && y >= pr.y0 + 2 && y <= pr.y1 - 2);
            for (int z = 3; z <= 6; ++z) {
                if (s1Breach && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        if (z == 4 && (wz == 1 || wz == 2)) {
                            put_bits(g, sm, x, y, z, wz, inf_rect_mask(0, 0, 0, 7),
                                     m.glass);
                        } else if (z == 4 && (wz == 5 || wz == 6)) {
                            put_bits(g, sm, x, y, z, wz, kInfVentMask, m.tread);
                        } else {
                            put_bits(g, sm, x, y, z, wz, inf_rect_mask(0, 0, 0, 7),
                                     m.plaster);
                        }
                    }
                } else if (obsWindow && z == 4) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kInfGlassX, m.glass);
                } else {
                    put_cell(g, sm, x, y, z,
                             z == 3 ? m.ceramic_tile : m.white_ceramic_tile);
                }
            }
        }
    }
    for (int y = pr.y0; y <= pr.y1; ++y)
        for (int x = pr.x0; x <= pr.x1; ++x)
            put_cell(g, sm, x, y, 7, m.concrete);
    put_bits(g, sm, pr.x0 - 1, prMidY, 3, 0, inf_rect_mask(4, 7, 2, 5), m.rubble);
}

void inf_stamp_stair_towers(MacroGrid& g, SubField<CellType>& sm) {
    const InfMats& m = inf_mats();
    for (const InfStairTower& st : kInfStairs) {
        const int x0 = st.x0;
        const int y0 = st.y0;
        for (int z = 3; z <= 31; ++z) {
            put_cell(g, sm, x0, y0 - 1, z, m.white_ceramic_tile);
            put_cell(g, sm, x0, y0 + 4, z, m.white_ceramic_tile);
            put_cell(g, sm, x0 + 7, y0 - 1, z, m.white_ceramic_tile);
            put_cell(g, sm, x0 + 7, y0 + 4, z, m.white_ceramic_tile);
        }

        for (int f = 0; f < 12; ++f) {
            const int wz = 3 + 2 * f;
            const bool goPosX = (f & 1) == 0;
            const int landX = goPosX ? x0 : (x0 + 6);

            if (f > 0) {
                for (int dy = 0; dy < 4; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6,
                                 kInfAllBits, m.concrete);
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7,
                                 kInfAllBits, m.terrazzo);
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
                for (int dy = 0; dy < 2; ++dy) {
                    for (int d = 0; d < 2; ++d) {
                        const int h = topH - d;
                        if (h < 0) continue;
                        put_bits(g, sm, fx, laneY + dy, h >> 3, h & 7, colMask,
                                 d == 0 ? m.terrazzo : m.concrete);
                    }
                }
            }
        }
        const int topSlabZ = kInfTierWalkZ[kInfTierCount - 1] - 1;
        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, x0 + dx, y0 + dy, topSlabZ, 6, kInfAllBits,
                         m.concrete);
                put_bits(g, sm, x0 + dx, y0 + dy, topSlabZ, 7, kInfAllBits,
                         m.terrazzo);
            }
        }
    }
}

void inf_stamp_breach_spills(World& world, int number, std::uint32_t seed) {
    const InfMats& m = inf_mats();
    const InfBreaches br = inf_breach_boxes(number, seed);
    for (std::uint32_t b = 0; b < br.count; ++b) {
        const std::uint32_t idx = br.box[b];
        const int ai = static_cast<int>(idx / 32u);
        const int ti = static_cast<int>((idx % 32u) / 8u);
        const int side = static_cast<int>((idx % 8u) / 4u);
        const int byIdx = static_cast<int>(idx % 4u);
        const InfAtrium& a = kInfAtriums[ai];
        const int bx0 = (side == 0) ? a.outer.x0 : (a.well.x1 + 5);
        const int by0 = a.outer.y0 + 2 + byIdx * 8;
        const int pz = (ti == 0) ? 3 : kInfTierWalkZ[ti];
        const CellType pool = (b & 1u) == 0u ? m.blood : m.toxic_gas;
        for (int y = by0 + 2; y <= by0 + 4; ++y)
            for (int x = bx0 + 2; x <= bx0 + 4; ++x)
                for (int sy = 1; sy < kSubDim; sy += 2)
                    for (int sx = 1; sx < kSubDim; sx += 2)
                        put_atom(world, x, y, pz, sx, sy, 0, pool);
    }
}

void inf_stamp_corridor_dressing(MacroGrid& g, SubField<CellType>& sm) {
    const InfMats& m = inf_mats();
    for (int y = 0; y < kInfDim; ++y) {
        for (int x = 0; x < kInfDim; ++x) {
            if (!inf_in_well_gallery(x, y)) continue;
            const int nx[4] = {x + 1, x - 1, x, x};
            const int ny[4] = {y, y, y + 1, y - 1};
            for (int d = 0; d < 4; ++d) {
                if (g.cell(nx[d], ny[d], 3) == m.glass) continue;
                const SubMask& wm = g.mask(nx[d], ny[d], 3);
                bool solid = false;
                for (int w = 0; w < static_cast<int>(kSubMaskWords); ++w)
                    solid = solid || wm.words[w] != 0ull;
                if (!solid) continue;
                const std::uint64_t faceCol =
                    (d == 0)   ? inf_rect_mask(0, 0, 0, 7)
                    : (d == 1) ? inf_rect_mask(7, 7, 0, 7)
                    : (d == 2) ? inf_rect_mask(0, 7, 0, 0)
                               : inf_rect_mask(0, 7, 7, 7);
                for (int wz = 0; wz < 2; ++wz)
                    put_bits(g, sm, nx[d], ny[d], 3, wz, faceCol,
                             m.dirty_concrete);
                for (int wz = 2; wz < 6; ++wz)
                    put_bits(g, sm, nx[d], ny[d], 3, wz, faceCol,
                             m.white_ceramic_tile);
                const std::uint32_t chip =
                    hash3(static_cast<std::uint32_t>(nx[d] * 128 + ny[d]), 3u,
                          0x12F1u);
                if ((chip & 7u) == 0u)
                    put_bits(g, sm, nx[d], ny[d], 3, 3, faceCol, m.plaster);
            }
        }
    }
    for (const InfRect& r : kInfDrainGrates)
        for (int y = r.y0; y <= r.y1; ++y)
            for (int x = r.x0; x <= r.x1; ++x)
                put_bits(g, sm, x, y, 2, 7, inf_rect_mask(1, 6, 3, 4),
                         m.tread);
}

template <class InfRoomFn>
void inf_room_plan(int number, std::uint32_t seed, InfRoomFn&& room) {
    auto decl = [&](int x, int y, int z, int sx, int sy, int sz,
                    std::uint16_t tags,
                    const std::array<std::int16_t, kVerbCount>& v) {
        RoomBox b;
        b.x = static_cast<std::uint8_t>(wrap_macro(x));
        b.y = static_cast<std::uint8_t>(wrap_macro(y));
        b.z = static_cast<std::uint8_t>(z);
        b.sx = static_cast<std::uint8_t>(sx);
        b.sy = static_cast<std::uint8_t>(sy);
        b.sz = static_cast<std::uint8_t>(sz);
        room(b, tags, v);
    };

    std::array<std::int16_t, kVerbCount> vShelter{};
    vShelter[kVerbShelter] = 44;
    vShelter[kVerbStore] = 20;
    vShelter[kVerbDrink] = 12;

    std::array<std::int16_t, kVerbCount> vWard{};
    vWard[kVerbSleep] = 22;
    vWard[kVerbDrink] = 12;
    vWard[kVerbStore] = 16;

    std::array<std::int16_t, kVerbCount> vReception{};
    vReception[kVerbSocial] = 14;
    vReception[kVerbDrink] = 12;
    vReception[kVerbToilet] = 12;
    vReception[kVerbEat] = 8;

    for (const InfHubInfo& h : kInfHubs) {
        decl(h.shelter.x0 + 1, h.shelter.y0 + 1, 3,
             h.shelter.x1 - h.shelter.x0 - 1,
             h.shelter.y1 - h.shelter.y0 - 1, 3, kRoomTagHermetic, vShelter);
    }

    decl(30, 68, 3, 28, 7, 5, 0u, vReception);
    decl(90, 68, 3, 24, 7, 5, 0u, vReception);

    for (const InfAtrium& a : kInfAtriums) {
        decl(a.well.x0 + 1, a.well.y0 + 1, 3, a.well.x1 - a.well.x0 - 1,
             a.well.y1 - a.well.y0 - 1, 7, 0u, vReception);
        for (int ti = 0; ti < kInfTierCount; ++ti) {
            const int z = kInfTierWalkZ[ti];
            decl(a.outer.x0 + 1, a.outer.y0 + 2, z, 4, 34, 4, 0u, vWard);
            decl(a.well.x1 + 6, a.outer.y0 + 2, z, 4, 34, 4, 0u, vWard);
        }
    }

    decl(26, 90, 3, 32, 26, 7, 0u, vWard);
    decl(26, 90, 11, 32, 26, 5, 0u, vReception);
    decl(88, 92, 3, 11, 11, 5, 0u, vWard);
    decl(100, 92, 3, 12, 11, 5, 0u, vWard);
    decl(88, 104, 3, 24, 12, 5, 0u, vReception);
    decl(88, 92, 11, 24, 24, 5, 0u, vWard);
    decl(30, 6, 3, 19, 11, 5, 0u, vReception);
    decl(96, 6, 3, 19, 11, 5, 0u, vReception);
    decl(kInfProcRoom.x0 + 1, kInfProcRoom.y0 + 1, 3,
         kInfProcRoom.x1 - kInfProcRoom.x0 - 1,
         kInfProcRoom.y1 - kInfProcRoom.y0 - 1, 3, 0u, vWard);

    const InfRect sv = inf_pick_vault(number, seed);
    decl(sv.x0 + 1, sv.y0 + 1, 3, sv.x1 - sv.x0 - 1, sv.y1 - sv.y0 - 1, 3, 0u,
         vWard);
}

inline constexpr GravityFrame kInfFrame = regime_frame(kInfirmaryGravity);
inline constexpr int kInfAtomDim = kMacroDim * kSubDim;
inline constexpr int kInfSupportPatch = 4;
inline constexpr int kInfSupportSolid = 12;
inline constexpr int kInfResidentWidth = 4;
inline constexpr int kInfResidentHeight = 8;
inline constexpr int kInfMobWidthMax = 8;
inline constexpr int kInfMobWidthMin = 4;
inline constexpr int kInfMobHeightMin = 4;
inline constexpr int kInfMobRiseCap = 16;
inline constexpr int kInfMobLiftClear = 8;
inline constexpr int kInfMobLattice = 2;
inline constexpr int kInfResidentSpacing = 5;
inline constexpr int kInfMobSpacing = 16;
inline constexpr int kInfSpotOffsets[5][2] = {
    {4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2},
};

struct InfCell {
    std::uint8_t x, y, z;
};

struct InfSpot {
    Place at;
    std::uint16_t fit = 0;
};

struct InfView {
    const MacroGrid& g;
    const SubField<CellType>* mat;
};

std::size_t inf_atom_index(int a, int b, int h, int& bit) {
    int p[3];
    p[kInfFrame.tanA] = wrapi(a, kInfAtomDim);
    p[kInfFrame.tanB] = wrapi(b, kInfAtomDim);
    p[kInfFrame.axis] = wrapi(h, kInfAtomDim);
    bit = sub_bit(p[0] % kSubDim, p[1] % kSubDim, p[2] % kSubDim);
    return macro_index(p[0] / kSubDim, p[1] / kSubDim, p[2] / kSubDim);
}

bool inf_atom_solid(const InfView& v, int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = inf_atom_index(a, b, h, bit);
    return v.g.masks()[ci].test(bit);
}

bool inf_atom_clear(const InfView& v, int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = inf_atom_index(a, b, h, bit);
    const SubMask& m = v.g.masks()[ci];
    if (m.test(bit)) return false;
    if (v.mat != nullptr)
        if (const CellType* page = v.mat->page(ci)) return page[bit] == kCellAir;
    return !m.empty() || !material_is_medium(v.g.types()[ci]);
}

Place inf_spawn_place(int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = inf_atom_index(a, b, h, bit);
    return place_of_index(ci, bit);
}

bool inf_slab_free(const InfView& v, int a, int b, int h, int w) {
    for (int db = -w / 2; db <= w / 2; ++db)
        for (int da = -w / 2; da <= w / 2; ++da)
            if (!inf_atom_clear(v, a + da, b + db, h)) return false;
    return true;
}

int inf_rise(const InfView& v, int a, int b, int h, int w, int cap) {
    int k = 0;
    while (k < cap && inf_slab_free(v, a, b, h + k * kInfFrame.upSign, w)) ++k;
    return k;
}

bool inf_supported(const InfView& v, int a, int b, int h) {
    const int under = h - kInfFrame.upSign;
    for (int ob = -kInfSupportPatch / 2; ob < 0; ++ob)
        for (int oa = -kInfSupportPatch / 2; oa < 0; ++oa) {
            int solid = 0;
            for (int db = 0; db < kInfSupportPatch; ++db)
                for (int da = 0; da < kInfSupportPatch; ++da)
                    if (inf_atom_solid(v, a + oa + da, b + ob + db, under)) ++solid;
            if (solid < kInfSupportSolid) return false;
        }
    return true;
}

bool inf_foot(const InfView& v, int a, int b, int cellH, int& h) {
    const int h0 = cellH * kSubDim + (kInfFrame.upSign > 0 ? 0 : kSubDim - 1);
    for (int k = 0; k < kSubDim; ++k) {
        h = h0 + k * kInfFrame.upSign;
        if (inf_atom_clear(v, a, b, h) &&
            inf_atom_solid(v, a, b, h - kInfFrame.upSign))
            return true;
    }
    return false;
}

std::uint16_t inf_mob_fit(const InfView& v, int a, int b, int h) {
    std::uint16_t fit = 0;
    int area = 0;
    for (int w = kInfMobWidthMax; w >= kInfMobWidthMin; w -= 2) {
        const int r = inf_rise(v, a, b, h, w, kInfMobRiseCap);
        if (r >= kInfMobHeightMin && w * r > area) {
            area = w * r;
            fit = spawn_fit(w, r);
        }
        if (r == kInfMobRiseCap) break;
    }
    return fit;
}

bool inf_spot(const InfView& v, const InfCell& c, SpawnWho who, InfSpot& out) {
    for (const auto& o : kInfSpotOffsets) {
        const int a = c.x * kSubDim + o[0];
        const int b = c.y * kSubDim + o[1];
        int h = 0;
        if (!inf_foot(v, a, b, c.z, h) || !inf_supported(v, a, b, h)) continue;
        std::uint16_t fit = 0;
        if (who == SpawnWho::Mob) {
            fit = inf_mob_fit(v, a, b, h);
            if (fit == 0) continue;
        } else if (inf_rise(v, a, b, h, kInfResidentWidth, kInfResidentHeight) <
                   kInfResidentHeight) {
            continue;
        }
        out = InfSpot{inf_spawn_place(a, b, h), fit};
        return true;
    }
    return false;
}

int inf_dist2(const InfCell& p, const InfCell& q) {
    const int dx = wrap_delta(p.x, q.x, kInfDim);
    const int dy = wrap_delta(p.y, q.y, kInfDim);
    const int dz = wrap_delta(p.z, q.z, kInfDim);
    return dx * dx + dy * dy + dz * dz;
}

std::uint32_t inf_spread(const InfView& v, const std::vector<InfCell>& cells,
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
        InfSpot s;
        if (!inf_spot(v, cells[best], who, s)) {
            d2[best] = -1;
            continue;
        }
        if (!spawn_point(out, s.at, who, s.fit)) break;
        ++placed;
        for (std::size_t i = 0; i < n; ++i)
            if (d2[i] > 0) d2[i] = std::min(d2[i], inf_dist2(cells[i], cells[best]));
        d2[best] = -1;
    }
    return placed;
}

std::size_t inf_room_bit(int x, int y, int z) {
    return macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
}

bool inf_near_lift(int x, int y) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ca = 0, cb = 0;
        fast_hub_cell(hub, ca, cb);
        if (std::abs(wrap_delta(ca, x, kInfDim)) < kInfMobLiftClear + kFastShaftR &&
            std::abs(wrap_delta(cb, y, kInfDim)) < kInfMobLiftClear + kFastShaftR)
            return true;
    }
    return false;
}

}

void infirmary_declare_rules(World& world, int, std::uint32_t) {
    world.gravity().regime = kInfirmaryGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void infirmary_apply_rules(World& world, int, std::uint32_t) {
    const InfMats& m = inf_mats();

    static constexpr InfRect kAlcoholSpills[5] = {
        {30, 29, 33, 33},
        {38, 40, 44, 44},
        {94, 29, 96, 33},
        {100, 40, 106, 44},
        {34, 98, 42, 104},
    };
    for (const InfRect& r : kAlcoholSpills) {
        for (int y = r.y0; y <= r.y1; ++y)
            for (int x = r.x0; x <= r.x1; ++x)
                for (int sy = 1; sy < kSubDim - 1; sy += 2)
                    for (int sx = 1; sx < kSubDim - 1; sx += 2)
                        put_atom(world, x, y, 3, sx, sy, 0, m.alcohol);
    }

    static constexpr InfRect kBloodPools[3] = {
        {46, 46, 50, 50},
        {106, 46, 110, 50},
        {46, 102, 52, 106},
    };
    for (const InfRect& r : kBloodPools) {
        for (int y = r.y0; y <= r.y1; ++y)
            for (int x = r.x0; x <= r.x1; ++x)
                for (int sy = 0; sy < kSubDim; sy += 2)
                    for (int sx = 0; sx < kSubDim; sx += 2)
                        put_atom(world, x, y, 3, sx, sy, 0, m.blood);
    }
}

void inf_stamp_diagonals_and_acoustics(MacroGrid& g, SubField<CellType>& sm,
                                       int number, std::uint32_t seed) {
    const InfMats& m = inf_mats();
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x12D1u);

    for (int ai = 0; ai < 2; ++ai) {
        const InfAtrium& a = kInfAtriums[ai];
        const bool flip = ((h >> ai) & 1u) != 0u;
        const int span = a.well.x1 - a.well.x0;
        const int bridgeZs[2] = {11, 19};
        for (int bi = 0; bi < 2; ++bi) {
            const int bz = bridgeZs[bi];
            const bool dirFlip = flip ^ (bi == 1);
            for (int step = 0; step <= span; ++step) {
                const int cx = a.well.x0 + step;
                const int cy =
                    dirFlip ? (a.well.y1 - step) : (a.well.y0 + step);
                if (cy < a.well.y0 || cy > a.well.y1) continue;
                for (int w = -1; w <= 1; ++w) {
                    put_bits(g, sm, cx, cy + w, bz - 1, 6, kInfAllBits,
                             m.white_ceramic_tile);
                    put_bits(g, sm, cx, cy + w, bz - 1, 7, kInfAllBits,
                             w == 0 ? m.rubber_floor : m.tread);
                    if (w == -1 || w == 1) {
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, cx, cy + w, bz, rz,
                                     w == -1 ? kInfRailS : kInfRailN,
                                     rz == 3 ? m.pipe_metal : m.glass);
                    }
                }
            }
        }
        for (int s = 0; s < 5; ++s) {
            const int gx = a.well.x0 + 3 + s * 3;
            const int gy = a.well.y0 + 3 + s * 2;
            put_bits(g, sm, gx, gy, 2, 7, inf_rect_mask(1, 6, 1, 6), m.glass);
        }
        for (int cx = a.well.x0 + 4; cx <= a.well.x1 - 4; cx += 6) {
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, cx, a.well.y0 + 2, 3, wz,
                         inf_rect_mask(1, 6, 2, 5),
                         wz == 3 ? m.white_ceramic_tile : m.ceramic_tile);
        }
    }

    for (int d = 0; d < 3; ++d) {
        const int rx = 38 + d * 4 + static_cast<int>((h >> (d * 2)) & 3u);
        const int ry = 44 + d * 2;
        for (int wz = 0; wz < 2; ++wz)
            put_bits(g, sm, rx, ry, 3, wz, inf_rect_mask(1, 5, 1, 5), m.rubble);
    }

    for (int y = 92; y <= 115; ++y) {
        const bool doorGap = (y >= 96 && y <= 98) || (y >= 108 && y <= 110);
        const bool wardBypass = (y == 112 || y == 113);
        for (int z = 3; z <= 6; ++z) {
            if (doorGap && (z == 3 || z == 4)) continue;
            if (wardBypass && (z == 3 || z == 4)) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const bool ventLip = (z == 4 && (wz == 5 || wz == 6));
                    put_bits(g, sm, 99, y, z, wz, kInfGlassX,
                             ventLip ? m.tread : m.plaster);
                }
            } else if (z == 4 && y >= 93 && y <= 101) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, 99, y, z, wz, kInfGlassX, m.glass);
            } else {
                put_cell(g, sm, 99, y, z,
                         z == 3 ? m.ceramic_tile : m.white_ceramic_tile);
            }
        }
    }
    for (int x = 88; x <= 111; ++x) {
        const bool doorGap = (x >= 92 && x <= 94) || (x >= 104 && x <= 106);
        for (int z = 3; z <= 6; ++z) {
            if (doorGap && (z == 3 || z == 4)) continue;
            if (z == 4 && !doorGap) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, x, 103, z, wz, kInfGlassY, m.glass);
            } else {
                put_cell(g, sm, x, 103, z,
                         z == 3 ? m.ceramic_tile : m.white_ceramic_tile);
            }
        }
    }

    const int breachAtrium = static_cast<int>((h >> 7) & 1u);
    const InfAtrium& ba = kInfAtriums[breachAtrium];
    for (int dx = -2; dx <= 2; ++dx) {
        for (int wz = 0; wz < 3; ++wz)
            put_bits(g, sm, ba.well.x0 + 6 + dx, ba.well.y1 - 3, 3, wz,
                     inf_rect_mask(1, 6, 1, 6),
                     wz == 2 ? m.glass : m.rubble);
    }
}

void generate_infirmary_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kInfDim; ++z)
        for (int y = 0; y < kInfDim; ++y)
            for (int x = 0; x < kInfDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const InfRect sv = inf_pick_vault(number, seed);
    sm.reserve_pages(240000);
    inf_stamp_base_strata(g, sm);
    inf_stamp_tiers_and_skylight_vault(g, sm);
    inf_stamp_quarantine_atriums(g, sm, number, seed);
    inf_stamp_reception_partitions_and_surgical(g, sm, sv);
    inf_stamp_diagonals_and_acoustics(g, sm, number, seed);
    inf_stamp_stair_towers(g, sm);
    inf_stamp_corridor_dressing(g, sm);
    inf_stamp_breach_spills(world, number, seed);
}

std::uint32_t infirmary_doorways(int, std::uint32_t,
                                 std::vector<Doorway>& out) {
    out.clear();
    const auto make_leaf = [](std::uint8_t axis) {
        SubMask m;
        const std::uint64_t bits = axis == 0u ? kInfGlassX : kInfGlassY;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = bits;
        return m;
    };
    for (const InfHubInfo& h : kInfHubs) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(h.doorX);
        d.cy = static_cast<std::uint8_t>(h.doorY);
        d.cz = 3u;
        d.h = 2u;
        d.axis = h.doorAxis;
        d.leaf = make_leaf(h.doorAxis);
        out.push_back(d);
    }
    for (const InfAtrium& a : kInfAtriums) {
        for (int ti = 0; ti < 3; ++ti) {
            const int wz0 = kInfTierWalkZ[ti];
            for (int by0 = a.outer.y0 + 2; by0 + 6 <= a.outer.y1 - 2;
                 by0 += 8) {
                Doorway dw;
                dw.cx = static_cast<std::uint8_t>(a.outer.x0 + 5);
                dw.cy = static_cast<std::uint8_t>(by0 + 3);
                dw.cz = static_cast<std::uint8_t>(wz0);
                dw.h = 2u;
                dw.axis = 0u;
                dw.leaf = make_leaf(0u);
                out.push_back(dw);

                Doorway de = dw;
                de.cx = static_cast<std::uint8_t>(a.well.x1 + 5);
                out.push_back(de);
            }
        }
    }
    return static_cast<std::uint32_t>(out.size());
}

std::uint32_t infirmary_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    inf_room_plan(number, seed,
                  [&](const RoomBox& b, std::uint16_t tags,
                      const std::array<std::int16_t, kVerbCount>& v) {
                      const std::uint16_t owner =
                          floor_room_owner(seed, number, idx++, tags);
                      if (room_declare(out, &b, 1, tags, owner, v.data()) !=
                          kNoRoom)
                          ++count;
                  });
    return count;
}

std::uint32_t infirmary_points(const World& world, int number,
                               std::uint32_t seed, SpawnPoints& out) {
    const InfView v{world.grid(),
                    world.subfields().find<CellType>(kSubMaterialName)};
    std::vector<std::uint64_t> roomCells(kMacroCells / 64u, 0u);
    std::vector<InfCell> cells;
    std::uint32_t residents = 0u;
    std::uint32_t room = 0u;
    inf_room_plan(number, seed,
                  [&](const RoomBox& b, std::uint16_t,
                      const std::array<std::int16_t, kVerbCount>&) {
                      cells.clear();
                      for (int dy = 0; dy < b.sy; ++dy)
                          for (int dx = 0; dx < b.sx; ++dx) {
                              cells.push_back(InfCell{
                                  static_cast<std::uint8_t>(wrap_macro(b.x + dx)),
                                  static_cast<std::uint8_t>(wrap_macro(b.y + dy)),
                                  b.z});
                              for (int dz = 0; dz < b.sz; ++dz) {
                                  const std::size_t bit =
                                      inf_room_bit(b.x + dx, b.y + dy, b.z + dz);
                                  roomCells[bit / 64u] |= std::uint64_t{1} << (bit % 64u);
                              }
                          }
                      residents += inf_spread(
                          v, cells, kInfResidentSpacing,
                          hash3(static_cast<std::uint32_t>(number), seed, room++),
                          SpawnWho::Resident, out);
                  });

    cells.clear();
    for (int z : kInfTierWalkZ)
        for (int y = 0; y < kInfDim; y += kInfMobLattice)
            for (int x = 0; x < kInfDim; x += kInfMobLattice) {
                const std::size_t bit = inf_room_bit(x, y, z);
                if (((roomCells[bit / 64u] >> (bit % 64u)) & 1u) != 0u) continue;
                if (inf_near_lift(x, y)) continue;
                int h = 0;
                if (!inf_foot(v, x * kSubDim + kSubDim / 2, y * kSubDim + kSubDim / 2,
                              z, h))
                    continue;
                cells.push_back(InfCell{static_cast<std::uint8_t>(x),
                                        static_cast<std::uint8_t>(y),
                                        static_cast<std::uint8_t>(z)});
            }
    const std::uint32_t mobs = inf_spread(
        v, cells, kInfMobSpacing,
        hash3(static_cast<std::uint32_t>(number), seed, 0x6D6F62u),
        SpawnWho::Mob, out);
    std::printf("[infirmary] точки воплощения: жителей %u, мобов %u\n",
                residents, mobs);
    return residents + mobs;
}

}
