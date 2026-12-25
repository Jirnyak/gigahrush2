#include "game/floors/hub_zero/hub_zero.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr std::uint64_t kHzAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t hz_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kHzWallX = hz_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kHzWallY = hz_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kHzLeafX = hz_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kHzLeafY = hz_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kHzPost2x2 = hz_rect_mask(3, 4, 3, 4);
inline constexpr std::uint64_t kHzPost4x4 = hz_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kHzPipeX = hz_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kHzPipeY = hz_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kHzLaneX = hz_rect_mask(1, 6, 3, 4);
inline constexpr std::uint64_t kHzLaneY = hz_rect_mask(3, 4, 1, 6);
inline constexpr std::uint64_t kHzRailW = hz_rect_mask(0, 1, 0, 7);
inline constexpr std::uint64_t kHzRailE = hz_rect_mask(6, 7, 0, 7);
inline constexpr std::uint64_t kHzRailS = hz_rect_mask(0, 7, 0, 1);
inline constexpr std::uint64_t kHzRailN = hz_rect_mask(0, 7, 6, 7);

struct HzMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType slab_tan;
    CellType asphalt;
    CellType terrazzo;
    CellType hub_pad;
    CellType brick;
    CellType plaster;
    CellType wallpaper;
    CellType parquet;
    CellType lino;
    CellType ceramic_tile;
    CellType white_ceramic_tile;
    CellType factory_wall;
    CellType tread;
    CellType rubber_floor;
    CellType pipe_metal;
    CellType rust;
    CellType glass;
    CellType wood;
    CellType painted_wood;
    CellType tin;
    CellType door_steel;
    CellType door_hermetic;
    CellType asbestos_slate;
    CellType soil;
    CellType water;
    CellType rubble_concrete;
    CellType rubble_brick;
    CellType rubble_glass;
    CellType rubble_wood;
};

const HzMats& hz_mats() {
    static const HzMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("slab_tan"),
        material_row("asphalt"),
        material_row("terrazzo"),
        material_row("hub_pad"),
        material_row("brick"),
        material_row("plaster"),
        material_row("wallpaper"),
        material_row("parquet"),
        material_row("lino"),
        material_row("ceramic_tile"),
        material_row("white_ceramic_tile"),
        material_row("factory_wall"),
        material_row("tread"),
        material_row("rubber_floor"),
        material_row("pipe_metal"),
        material_row("rust"),
        material_row("glass"),
        material_row("wood"),
        material_row("painted_wood"),
        material_row("tin"),
        material_row("door_steel"),
        material_row("door_hermetic"),
        material_row("asbestos_slate"),
        material_row("soil"),
        material_row("water"),
        material_row("rubble_concrete"),
        material_row("rubble_brick"),
        material_row("rubble_glass"),
        material_row("rubble_wood"),
    };
    return m;
}

inline std::uint8_t w8(int v) {
    return static_cast<std::uint8_t>(wrap_macro(v));
}

inline bool hz_in_rect(int x, int y, const HzRect& r) {
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

inline bool hz_in_pit_wrapped(int x, int y) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    return hz_in_rect(wx, wy, kHzBoilerPit) || hz_in_rect(wx, wy, kHzDampTrench);
}

inline bool hz_is_road_coord(int c) {
    const int r = wrapi(c - 16, kLatticeSpacing);
    return r <= 1 || r >= kLatticeSpacing - 2;
}

inline bool hz_is_walk_coord(int c) {
    const int r = wrapi(c - 16, kLatticeSpacing);
    return (r >= 2 && r <= 3) || (r >= kLatticeSpacing - 4 && r <= kLatticeSpacing - 3);
}

inline bool hz_is_hub_plaza(int x, int y) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int dx = wrap_delta(static_cast<int>(hx8), x, kMacroDim);
        const int dy = wrap_delta(static_cast<int>(hy8), y, kMacroDim);
        if (dx >= -kFastLobbyR && dx <= kFastLobbyR &&
            dy >= -kFastLobbyR && dy <= kFastLobbyR)
            return true;
    }
    return false;
}

void hz_put_slab(MacroGrid& g, SubField<CellType>& sm, int x, int y, int slabZ,
                 CellType bodyMat, CellType topMat) {
    if (bodyMat == topMat) {
        put_cell(g, sm, x, y, slabZ, bodyMat);
        return;
    }
    for (int wz = 0; wz < kSubDim - 1; ++wz)
        put_bits(g, sm, x, y, slabZ, wz, kHzAllBits, bodyMat);
    put_bits(g, sm, x, y, slabZ, kSubDim - 1, kHzAllBits, topMat);
}

void hz_fill_slab_rect(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                       int x1, int y1, int slabZ, CellType bodyMat,
                       CellType topMat) {
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            hz_put_slab(g, sm, x, y, slabZ, bodyMat, topMat);
}

void hz_stamp_wall_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int walkZ, std::uint64_t mask, CellType lowMat,
                        CellType highMat, bool windowed, CellType glassMat) {
    if (!windowed) {
        for (int wz = 0; wz < kSubDim; ++wz) {
            put_bits(g, sm, x, y, walkZ, wz, mask, wz < 4 ? lowMat : highMat);
            put_bits(g, sm, x, y, walkZ + 1, wz, mask, highMat);
        }
        return;
    }
    for (int wz = 0; wz < 4; ++wz)
        put_bits(g, sm, x, y, walkZ, wz, mask, lowMat);
    for (int wz = 4; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, walkZ, wz, mask, glassMat);
    for (int wz = 0; wz < 5; ++wz)
        put_bits(g, sm, x, y, walkZ + 1, wz, mask, glassMat);
    for (int wz = 5; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, walkZ + 1, wz, mask, highMat);
}

void hz_stamp_wall_band(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int slabZ, std::uint64_t mask, CellType mat) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, slabZ, wz, mask, mat);
}

void hz_stamp_railing(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                      int walkZ, std::uint64_t mask, CellType mat,
                      CellType capMat) {
    for (int wz = 0; wz < 3; ++wz)
        put_bits(g, sm, x, y, walkZ, wz, mask, mat);
    put_bits(g, sm, x, y, walkZ, 3, mask, capMat);
}

void hz_stamp_stair(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                    int dx, int dy, int walkZ, CellType treadMat,
                    CellType bodyMat) {
    const int totalSteps = 32;
    const int riseSub = 24;
    for (int s = 0; s < totalSteps; ++s) {
        const int h = (s * riseSub) / totalSteps;
        const int cellStep = s >> 3;
        const int inCell = s & 7;
        const int cx = x0 + dx * cellStep;
        const int cy = y0 + dy * cellStep;
        const int sx = (dx > 0) ? inCell : ((dx < 0) ? (7 - inCell) : 0);
        const int sy = (dy > 0) ? inCell : ((dy < 0) ? (7 - inCell) : 0);

        std::uint64_t strip = 0ull;
        if (dx != 0) {
            for (int ty = 0; ty < kSubDim; ++ty)
                strip |= std::uint64_t{1} << (ty * kSubDim + sx);
        } else {
            for (int tx = 0; tx < kSubDim; ++tx)
                strip |= std::uint64_t{1} << (sy * kSubDim + tx);
        }
        const int topL = walkZ * kSubDim + h;
        for (int w = 0; w < 2; ++w) {
            const int px = cx + (dy != 0 ? w : 0);
            const int py = cy + (dx != 0 ? w : 0);
            for (int d = 0; d < 3; ++d) {
                const int hz = topL - d;
                if (hz < walkZ * kSubDim - 2) continue;
                put_bits(g, sm, px, py, hz >> 3, hz & 7, strip,
                         d == 0 ? treadMat : bodyMat);
            }
        }
    }
}

void hz_stamp_pit_stair(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                        int dx, int dy, CellType treadMat, CellType bodyMat) {
    const int totalSteps = 24;
    const int riseSub = 16;
    for (int s = 0; s < totalSteps; ++s) {
        const int h = (s * riseSub) / totalSteps;
        const int cellStep = s >> 3;
        const int inCell = s & 7;
        const int cx = x0 + dx * cellStep;
        const int cy = y0 + dy * cellStep;
        const int sx = (dx > 0) ? inCell : ((dx < 0) ? (7 - inCell) : 0);
        const int sy = (dy > 0) ? inCell : ((dy < 0) ? (7 - inCell) : 0);

        std::uint64_t strip = 0ull;
        if (dx != 0) {
            for (int ty = 0; ty < kSubDim; ++ty)
                strip |= std::uint64_t{1} << (ty * kSubDim + sx);
        } else {
            for (int tx = 0; tx < kSubDim; ++tx)
                strip |= std::uint64_t{1} << (sy * kSubDim + tx);
        }
        const int topL = 8 + h;
        for (int w = 0; w < 2; ++w) {
            const int px = cx + (dy != 0 ? w : 0);
            const int py = cy + (dx != 0 ? w : 0);
            for (int d = 0; d < 3; ++d) {
                const int hz = topL - d;
                if (hz < 8) continue;
                put_bits(g, sm, px, py, hz >> 3, hz & 7, strip,
                         d == 0 ? treadMat : bodyMat);
            }
        }
    }
}

void hz_stamp_street_pole(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int armDx, int armDy) {
    const HzMats& m = hz_mats();
    for (int z = 3; z <= 6; ++z)
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kHzPost2x2,
                     z == 3 && wz < 3 ? m.concrete : m.pipe_metal);
    const std::uint64_t armMask = armDx != 0 ? kHzPipeX : kHzPipeY;
    for (int wz = 5; wz <= 6; ++wz) {
        put_bits(g, sm, x, y, 6, wz, armMask, m.pipe_metal);
        put_bits(g, sm, x + armDx, y + armDy, 6, wz, armMask, m.pipe_metal);
    }
}

void hz_stamp_counter(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                      int x1, int y1, int walkZ, CellType baseMat,
                      CellType topMat) {
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            for (int wz = 0; wz < 3; ++wz)
                put_bits(g, sm, x, y, walkZ, wz, kHzAllBits, baseMat);
            put_bits(g, sm, x, y, walkZ, 3, kHzAllBits, topMat);
        }
}

void hz_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const HzMats& m = hz_mats();
    for (int y = 0; y < kMacroDim; ++y) {
        for (int x = 0; x < kMacroDim; ++x) {
            put_cell(g, sm, x, y, 0, m.dirty_concrete);
            if (hz_in_pit_wrapped(x, y)) continue;
            put_cell(g, sm, x, y, 1, m.dirty_concrete);
            if (hz_is_hub_plaza(x, y)) {
                hz_put_slab(g, sm, x, y, kHzSlabZ, m.concrete, m.hub_pad);
                continue;
            }
            const bool rx = hz_is_road_coord(x);
            const bool ry = hz_is_road_coord(y);
            if (rx || ry) {
                hz_put_slab(g, sm, x, y, kHzSlabZ, m.concrete, m.asphalt);
                if (rx && !ry && ((y & 3) < 2) &&
                    wrapi(x - 16, kLatticeSpacing) == 0)
                    put_bits(g, sm, x, y, kHzSlabZ, kSubDim - 1, kHzLaneY,
                             m.slab_tan);
                if (ry && !rx && ((x & 3) < 2) &&
                    wrapi(y - 16, kLatticeSpacing) == 0)
                    put_bits(g, sm, x, y, kHzSlabZ, kSubDim - 1, kHzLaneX,
                             m.slab_tan);
                continue;
            }
            if (hz_is_walk_coord(x) || hz_is_walk_coord(y)) {
                hz_put_slab(g, sm, x, y, kHzSlabZ, m.concrete, m.slab_tan);
                continue;
            }
            hz_put_slab(g, sm, x, y, kHzSlabZ, m.concrete, m.terrazzo);
        }
    }
}

void hz_stamp_hub_landmarks(MacroGrid& g, SubField<CellType>& sm) {
    const HzMats& m = hz_mats();
    const CellType accents[4] = {
        m.ceramic_tile,
        m.lino,
        m.door_steel,
        m.slab_tan,
    };
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        const CellType acc = accents[hub & 3];

        for (int sy : {-1, 1}) {
            for (int sx : {-1, 1}) {
                const int px = hx + sx * kFastLobbyR;
                const int py = hy + sy * kFastLobbyR;
                for (int z = 3; z <= 6; ++z)
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, px, py, z, wz, kHzPost4x4,
                                 (z == 4 && wz >= 2 && wz <= 5) ? acc
                                                                : m.pipe_metal);
            }
        }
        for (int span = -kFastLobbyR; span <= kFastLobbyR; ++span) {
            for (int side : {-1, 1}) {
                for (int wz = 0; wz < 4; ++wz) {
                    put_bits(g, sm, hx + span, hy + side * kFastLobbyR, 7, wz,
                             kHzPipeX, m.pipe_metal);
                    put_bits(g, sm, hx + side * kFastLobbyR, hy + span, 7, wz,
                             kHzPipeY, m.pipe_metal);
                }
            }
        }
        for (int d = kFastLobbyR + 1; d <= kFastLobbyR + 7; ++d) {
            put_bits(g, sm, hx + d, hy, kHzSlabZ, kSubDim - 1, kHzLaneX, acc);
            put_bits(g, sm, hx - d, hy, kHzSlabZ, kSubDim - 1, kHzLaneX, acc);
            put_bits(g, sm, hx, hy + d, kHzSlabZ, kSubDim - 1, kHzLaneY, acc);
            put_bits(g, sm, hx, hy - d, kHzSlabZ, kSubDim - 1, kHzLaneY, acc);
        }
    }

    for (int nj = 0; nj < kLatticeDim; ++nj) {
        const int cy = lattice_coord(nj);
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            const int cx = lattice_coord(ni);
            hz_stamp_street_pole(g, sm, cx + 12, cy - 3, 0, 1);
            hz_stamp_street_pole(g, sm, cx - 12, cy + 3, 0, -1);
            hz_stamp_street_pole(g, sm, cx - 3, cy + 12, 1, 0);
            hz_stamp_street_pole(g, sm, cx + 3, cy - 12, -1, 0);
        }
    }
}

bool hz_in_stair_cutout_res(int qi, int qj, int lx, int ly, int tier) {
    if (tier < 1) return false;
    const bool isTransfer0 = (qi == 0 && qj == 0);
    const bool isYakovQ = (qi == 1 && qj == 1);
    if (isTransfer0) {
        if (lx >= 18 && lx <= 21 && ly >= 1 && ly <= 2) return true;
        if (lx >= 18 && lx <= 21 && ly >= 21 && ly <= 22) return true;
        return false;
    }
    if (isYakovQ) {
        if (lx >= 2 && lx <= 5 && ly >= 1 && ly <= 2) return true;
        if (lx >= 2 && lx <= 5 && ly >= 21 && ly <= 22) return true;
        return false;
    }
    if (lx >= 2 && lx <= 5 && ly >= 1 && ly <= 2) return true;
    if (lx >= 18 && lx <= 21 && ly >= 21 && ly <= 22) return true;
    return false;
}

bool hz_is_bridge_opening_res(int qi, int qj, int lx, int ly, int tier) {
    if (qi == 0 && qj == 0 && tier == 1 && lx == 23 && (ly == 10 || ly == 11))
        return true;
    if (qi == 1 && qj == 0 && tier == 1 && lx == 0 && (ly == 10 || ly == 11))
        return true;
    if (qi == 1 && qj == 0 && tier == 2 && lx == 23 && (ly == 10 || ly == 11))
        return true;
    if (qi == 0 && qj == 0 && tier == 1 && ly == 23 && (lx == 10 || lx == 11))
        return true;
    if (qi == 0 && qj == 1 && tier == 1 && ly == 0 && (lx == 10 || lx == 11))
        return true;
    if (qi == 0 && qj == 1 && tier == 1 && ly == 23 && (lx == 9 || lx == 10 || lx == 11 || lx == 12))
        return true;
    if (qi == 1 && qj == 0 && tier == 2 && ly == 23 && (lx == 10 || lx == 11))
        return true;
    if (qi == 1 && qj == 1 && tier == 2 && ly == 0 && (lx == 10 || lx == 11))
        return true;
    if (qi == 3 && qj == 0 && tier == 1 && ly == 23 && (lx == 10 || lx == 11))
        return true;
    if (qi == 3 && qj == 1 && tier == 1 && ly == 0 && (lx == 10 || lx == 11))
        return true;
    return false;
}

void hz_stamp_residential_quarter(MacroGrid& g, SubField<CellType>& sm,
                                  const HzQuarterDef& q, std::uint32_t seed) {
    const HzMats& m = hz_mats();
    const int bx = hz_qx(q.qi);
    const int by = hz_qy(q.qj);
    const std::uint32_t qh =
        hash3(seed, static_cast<std::uint32_t>(q.qi),
              static_cast<std::uint32_t>(q.qj));
    const bool isTransfer0 = (q.qi == 0 && q.qj == 0);
    const bool isHousing1 = (q.qi == 1 && q.qj == 0);
    const bool isCommunalW = (q.qi == 0 && q.qj == 1);
    const bool isYakovQ = (q.qi == 1 && q.qj == 1);
    const bool isSeamGate = (q.qi == 3 && q.qj == 0);
    const bool isTerraced = (q.qi == 3 && q.qj == 1);
    const CellType extMat =
        (isTransfer0 || isCommunalW) ? m.concrete
                                     : (isHousing1 || isTerraced
                                            ? m.slab_tan
                                            : m.painted_concrete);
    const CellType partMat = (qh & 4u) != 0u ? m.wallpaper : m.plaster;
    const CellType flatFloor = (qh & 2u) != 0u ? m.lino : m.parquet;

    for (int ly = 0; ly < kHzQSpan; ++ly) {
        for (int lx = 0; lx < kHzQSpan; ++lx) {
            const int wx = bx + lx;
            const int wy = by + ly;
            const bool inCourt = lx >= 8 && lx <= 15 && ly >= 8 && ly <= 15;
            if (inCourt) {
                const bool planter =
                    lx >= 10 && lx <= 13 && ly >= 10 && ly <= 13;
                hz_put_slab(g, sm, wx, wy, kHzSlabZ, m.concrete,
                            planter ? m.soil : m.terrazzo);
                continue;
            }
            if (isTransfer0 && hz_in_rect(wx, wy, kHzOlgaMed)) {
                hz_put_slab(g, sm, wx, wy, kHzSlabZ, m.concrete, m.lino);
            } else if (isTransfer0 && hz_in_rect(wx, wy, kHzReception)) {
                hz_put_slab(g, sm, wx, wy, kHzSlabZ, m.concrete, m.terrazzo);
            } else if (isYakovQ && hz_in_rect(wx, wy, kHzYakovRoom)) {
                hz_put_slab(g, sm, wx, wy, kHzSlabZ, m.concrete,
                            lx >= 18 ? m.rubber_floor : m.parquet);
            } else if ((lx >= 1 && lx <= 5 && ly >= 1 && ly <= 3) ||
                       (lx >= 18 && lx <= 22 && ly >= 20 && ly <= 22)) {
                hz_put_slab(g, sm, wx, wy, kHzSlabZ, m.concrete, m.terrazzo);
            } else {
                hz_put_slab(g, sm, wx, wy, kHzSlabZ, m.concrete, flatFloor);
            }
        }
    }

    for (int tier = 0; tier < q.tiers; ++tier) {
        const int walkZ = kHzTierWalkZ[tier];
        const int slabZ = kHzTierSlabZ[tier];

        if (tier > 0) {
            for (int ly = 0; ly < kHzQSpan; ++ly) {
                for (int lx = 0; lx < kHzQSpan; ++lx) {
                    const int wx = bx + lx;
                    const int wy = by + ly;
                    const bool yakovCeil =
                        isYakovQ && tier == 1 && hz_in_rect(wx, wy, kHzYakovRoom);
                    if (lx >= 8 && lx <= 15 && ly >= 8 && ly <= 15 && !yakovCeil)
                        continue;
                    if (hz_in_stair_cutout_res(q.qi, q.qj, lx, ly, tier))
                        continue;
                    const bool isBalcony =
                        (lx == 7 || lx == 16 || ly == 7 || ly == 16) &&
                        lx >= 7 && lx <= 16 && ly >= 7 && ly <= 16;
                    const bool isPlayerFlat =
                        (q.qi == 1 && q.qj == 0 && tier == 1 && lx <= 6 &&
                         ly >= 17);
                    CellType top = isBalcony
                                       ? m.terrazzo
                                       : (isPlayerFlat ? m.parquet : flatFloor);
                    hz_put_slab(g, sm, wx, wy, slabZ, m.concrete, top);
                }
            }
        }

        for (int ly = 0; ly < kHzQSpan; ++ly) {
            for (int side = 0; side < 2; ++side) {
                const int lx = side == 0 ? 0 : (kHzQSpan - 1);
                if (hz_is_bridge_opening_res(q.qi, q.qj, lx, ly, tier)) continue;
                if (tier == 0 && side == 0 && (ly == 11 || ly == 12)) continue;
                if (tier == 0 && side == 1 && (ly == 11 || ly == 12)) continue;
                if (isTransfer0 && tier == 0 && side == 0 && ly >= 11 &&
                    ly <= 14)
                    continue;
                if (isYakovQ && tier == 0 && side == 1 && ly == 18) continue;
                if (isSeamGate && tier <= 1 && (ly >= 10 && ly <= 13)) continue;
                const bool win = ((ly % 3) == 1) && ly > 1 && ly < 22;
                hz_stamp_wall_cell(g, sm, bx + lx, by + ly, walkZ, kHzWallX,
                                   m.dirty_concrete, extMat, win, m.glass);
            }
        }
        for (int lx = 0; lx < kHzQSpan; ++lx) {
            for (int side = 0; side < 2; ++side) {
                const int ly = side == 0 ? 0 : (kHzQSpan - 1);
                if (hz_is_bridge_opening_res(q.qi, q.qj, lx, ly, tier)) continue;
                if (tier == 0 && (lx == 11 || lx == 12)) continue;
                const bool win = ((lx % 3) == 1) && lx > 1 && lx < 22;
                hz_stamp_wall_cell(g, sm, bx + lx, by + ly, walkZ, kHzWallY,
                                   m.dirty_concrete, extMat, win, m.glass);
            }
        }

        const int cLo = tier == 0 ? 7 : 6;
        const int cHi = tier == 0 ? 16 : 17;
        for (int ly = cLo; ly <= cHi; ++ly) {
            if (isTransfer0 && tier == 0 && ly >= 1 && ly <= 16) continue;
            if (isYakovQ && tier == 0 && ly >= 13) continue;
            const bool openL =
                (ly == 11 || ly == 12 || ly == 8 || ly == 15);
            const bool openR =
                (ly == 11 || ly == 12 || ly == 8 || ly == 15);
            if (!openL) {
                const bool win = (ly == 9 || ly == 10 || ly == 13 || ly == 14);
                hz_stamp_wall_cell(g, sm, bx + cLo, by + ly, walkZ, kHzWallX,
                                   partMat, extMat, win, m.glass);
            }
            if (!openR) {
                const bool win = (ly == 9 || ly == 10 || ly == 13 || ly == 14);
                hz_stamp_wall_cell(g, sm, bx + cHi, by + ly, walkZ, kHzWallX,
                                   partMat, extMat, win, m.glass);
            }
        }
        for (int lx = cLo; lx <= cHi; ++lx) {
            if (isTransfer0 && tier == 0 && lx >= 10 && lx <= 15) continue;
            const bool openT = (lx == 11 || lx == 12 || lx == 8 || lx == 15);
            const bool openB = (lx == 11 || lx == 12 || lx == 8 || lx == 15);
            if (!openT) {
                const bool win = (lx == 9 || lx == 10 || lx == 13 || lx == 14);
                hz_stamp_wall_cell(g, sm, bx + lx, by + cLo, walkZ, kHzWallY,
                                   partMat, extMat, win, m.glass);
            }
            if (!openB) {
                const bool win = (lx == 9 || lx == 10 || lx == 13 || lx == 14);
                hz_stamp_wall_cell(g, sm, bx + lx, by + cHi, walkZ, kHzWallY,
                                   partMat, extMat, win, m.glass);
            }
        }

        if (tier > 0) {
            for (int l = 7; l <= 16; ++l) {
                hz_stamp_railing(g, sm, bx + l, by + 7, walkZ, kHzRailN,
                                 extMat, m.pipe_metal);
                hz_stamp_railing(g, sm, bx + l, by + 16, walkZ, kHzRailS,
                                 extMat, m.pipe_metal);
                hz_stamp_railing(g, sm, bx + 7, by + l, walkZ, kHzRailE,
                                 extMat, m.pipe_metal);
                hz_stamp_railing(g, sm, bx + 16, by + l, walkZ, kHzRailW,
                                 extMat, m.pipe_metal);
            }
            if (isTransfer0) {
                for (int lx = 18; lx <= 21; ++lx) {
                    hz_stamp_railing(g, sm, bx + lx, by + 3, walkZ, kHzRailS,
                                     m.concrete, m.pipe_metal);
                    hz_stamp_railing(g, sm, bx + lx, by + 20, walkZ, kHzRailN,
                                     m.concrete, m.pipe_metal);
                }
            } else if (isYakovQ) {
                for (int lx = 2; lx <= 5; ++lx) {
                    hz_stamp_railing(g, sm, bx + lx, by + 3, walkZ, kHzRailS,
                                     m.concrete, m.pipe_metal);
                    hz_stamp_railing(g, sm, bx + lx, by + 20, walkZ, kHzRailN,
                                     m.concrete, m.pipe_metal);
                }
            } else {
                for (int lx = 2; lx <= 5; ++lx)
                    hz_stamp_railing(g, sm, bx + lx, by + 3, walkZ, kHzRailS,
                                     m.concrete, m.pipe_metal);
                for (int lx = 18; lx <= 21; ++lx)
                    hz_stamp_railing(g, sm, bx + lx, by + 20, walkZ, kHzRailN,
                                     m.concrete, m.pipe_metal);
            }
        }

        if (isHousing1 && tier == 1) {
            for (int ly = 18; ly <= 22; ++ly) {
                if (ly == 20) continue;
                hz_stamp_wall_cell(g, sm, 58, 20 + ly, walkZ, kHzWallX,
                                   m.wallpaper, m.plaster, ly == 19 || ly == 21,
                                   m.glass);
            }
        }

        if (!(isTransfer0 && tier == 0)) {
            for (int lx = 1; lx <= cLo - 1; ++lx) {
                if (lx == 3) continue;
                hz_stamp_wall_cell(g, sm, bx + lx, by + 6, walkZ, kHzWallY,
                                   partMat, partMat, false, m.glass);
                hz_stamp_wall_cell(g, sm, bx + lx, by + 17, walkZ, kHzWallY,
                                   partMat, partMat, false, m.glass);
            }
        }
        if (!(isYakovQ && tier == 0)) {
            for (int lx = cHi + 1; lx <= 22; ++lx) {
                if (lx == 20) continue;
                hz_stamp_wall_cell(g, sm, bx + lx, by + 6, walkZ, kHzWallY,
                                   partMat, partMat, false, m.glass);
                hz_stamp_wall_cell(g, sm, bx + lx, by + 17, walkZ, kHzWallY,
                                   partMat, partMat, false, m.glass);
            }
        }
        if (!(isTransfer0 && tier == 0)) {
            for (int ly = 1; ly <= cLo - 1; ++ly) {
                if (ly == 3) continue;
                hz_stamp_wall_cell(g, sm, bx + 11, by + ly, walkZ, kHzWallX,
                                   partMat, partMat, false, m.glass);
            }
        }
        if (!(isYakovQ && tier == 0)) {
            for (int ly = cHi + 1; ly <= 22; ++ly) {
                if (ly == 20) continue;
                hz_stamp_wall_cell(g, sm, bx + 12, by + ly, walkZ, kHzWallX,
                                   partMat, partMat, false, m.glass);
            }
        }

        if (isTransfer0 && tier == 0) {
            for (int ly = 1; ly <= 8; ++ly) {
                if (ly == 4) continue;
                const bool win = (ly == 2 || ly == 3 || ly == 6 || ly == 7);
                hz_stamp_wall_cell(g, sm, 29, 20 + ly, walkZ, kHzWallX,
                                   m.white_ceramic_tile, m.plaster, win,
                                   m.glass);
            }
            for (int lx = 1; lx <= 9; ++lx) {
                if (lx == 4) continue;
                hz_stamp_wall_cell(g, sm, 20 + lx, 28, walkZ, kHzWallY,
                                   m.white_ceramic_tile, m.plaster,
                                   lx == 6 || lx == 7, m.glass);
            }
            for (int lx = 1; lx <= 9; ++lx) {
                if (lx == 4 || lx == 5) continue;
                hz_stamp_wall_cell(g, sm, 20 + lx, 36, walkZ, kHzWallY,
                                   m.painted_concrete, m.plaster, false,
                                   m.glass);
            }
            for (int ly = 9; ly <= 16; ++ly) {
                if (ly >= 11 && ly <= 14) continue;
                hz_stamp_wall_cell(g, sm, 29, 20 + ly, walkZ, kHzWallX,
                                   m.painted_concrete, m.plaster, false,
                                   m.glass);
            }
        }

        if (isYakovQ && tier == 0) {
            for (int ly = 65; ly <= 75; ++ly) {
                if (ly == 70) continue;
                hz_stamp_wall_cell(g, sm, 65, ly, walkZ, kHzWallX, m.brick,
                                   m.plaster, ly == 67 || ly == 68, m.glass);
            }
            for (int lx = 65; lx <= 75; ++lx) {
                if (lx == 70) continue;
                hz_stamp_wall_cell(g, sm, lx, 65, walkZ, kHzWallY, m.brick,
                                   m.plaster, lx == 67 || lx == 68, m.glass);
            }
        }

        if (isYakovQ && tier >= 1) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, 75, 67, walkZ, wz, kHzPost2x2, m.pipe_metal);
                put_bits(g, sm, 75, 67, walkZ + 1, wz, kHzPost2x2, m.pipe_metal);
            }
        }

        if (tier + 1 < q.tiers) {
            if (isTransfer0) {
                hz_stamp_stair(g, sm, bx + 21, by + 1, -1, 0, walkZ, m.terrazzo,
                               m.concrete);
                hz_stamp_stair(g, sm, bx + 21, by + 21, -1, 0, walkZ,
                               m.terrazzo, m.concrete);
            } else if (isYakovQ) {
                hz_stamp_stair(g, sm, bx + 2, by + 1, 1, 0, walkZ, m.terrazzo,
                               m.concrete);
                hz_stamp_stair(g, sm, bx + 2, by + 21, 1, 0, walkZ, m.terrazzo,
                               m.concrete);
            } else {
                hz_stamp_stair(g, sm, bx + 2, by + 1, 1, 0, walkZ, m.terrazzo,
                               m.concrete);
                hz_stamp_stair(g, sm, bx + 21, by + 21, -1, 0, walkZ,
                               m.terrazzo, m.concrete);
            }
        }
    }

    const int roofZ = kHzTierSlabZ[q.tiers - 1] + 3;
    for (int ly = 0; ly < kHzQSpan; ++ly) {
        for (int lx = 0; lx < kHzQSpan; ++lx) {
            if (lx >= 7 && lx <= 16 && ly >= 7 && ly <= 16) continue;
            if (isTerraced && lx >= 2 && lx <= 5 && ly >= 1 && ly <= 2) continue;
            hz_put_slab(g, sm, bx + lx, by + ly, roofZ, m.concrete,
                        isTerraced ? m.terrazzo : m.asbestos_slate);
        }
    }
    if (isTerraced) {
        hz_stamp_stair(g, sm, bx + 2, by + 1, 1, 0, kHzTierWalkZ[q.tiers - 1],
                       m.terrazzo, m.concrete);
    }
    for (int l = 0; l < kHzQSpan; ++l) {
        hz_stamp_railing(g, sm, bx + l, by, roofZ + 1, kHzRailS, extMat,
                         m.slab_tan);
        hz_stamp_railing(g, sm, bx + l, by + 23, roofZ + 1, kHzRailN, extMat,
                         m.slab_tan);
        hz_stamp_railing(g, sm, bx, by + l, roofZ + 1, kHzRailW, extMat,
                         m.slab_tan);
        hz_stamp_railing(g, sm, bx + 23, by + l, roofZ + 1, kHzRailE, extMat,
                         m.slab_tan);
    }
}

void hz_stamp_public_quarters(MacroGrid& g, SubField<CellType>& sm) {
    const HzMats& m = hz_mats();

    hz_fill_slab_rect(g, sm, 85, 21, 105, 34, kHzSlabZ, m.concrete, m.terrazzo);
    hz_fill_slab_rect(g, sm, 85, 35, 95, 43, kHzSlabZ, m.concrete, m.parquet);
    hz_fill_slab_rect(g, sm, 96, 35, 106, 43, kHzSlabZ, m.concrete, m.terrazzo);

    for (int zStep = 0; zStep < 2; ++zStep) {
        const int walkZ = kHzTierWalkZ[zStep];
        for (int y = 21; y <= 34; ++y) {
            if (zStep == 0 && (y == 26 || y == 28))
                hz_stamp_wall_cell(g, sm, 85, y, walkZ, kHzWallX,
                                   m.door_hermetic, m.door_hermetic, false,
                                   m.glass);
            else if (!(zStep == 0 && y == 27))
                hz_stamp_wall_cell(g, sm, 85, y, walkZ, kHzWallX,
                                   m.painted_concrete, m.concrete,
                                   zStep == 1 && (y % 3) == 1, m.glass);
            hz_stamp_wall_cell(g, sm, 105, y, walkZ, kHzWallX,
                               m.painted_concrete, m.concrete,
                               zStep == 1 && (y % 3) == 1, m.glass);
        }
        for (int x = 85; x <= 105; ++x) {
            hz_stamp_wall_cell(g, sm, x, 21, walkZ, kHzWallY,
                               m.painted_concrete, m.concrete,
                               zStep == 1 && (x % 3) == 1, m.glass);
            if (zStep == 0 && (x == 94 || x == 96))
                hz_stamp_wall_cell(g, sm, x, 34, walkZ, kHzWallY,
                                   m.door_hermetic, m.door_hermetic, false,
                                   m.glass);
            else if (!(zStep == 0 && x == 95))
                hz_stamp_wall_cell(g, sm, x, 34, walkZ, kHzWallY,
                                   m.painted_concrete, m.concrete, false,
                                   m.glass);
        }
    }
    for (int y = 21; y <= 34; ++y) {
        hz_stamp_wall_band(g, sm, 85, y, 5, kHzWallX, m.concrete);
        hz_stamp_wall_band(g, sm, 105, y, 5, kHzWallX, m.concrete);
    }
    for (int x = 85; x <= 105; ++x) {
        hz_stamp_wall_band(g, sm, x, 21, 5, kHzWallY, m.concrete);
        hz_stamp_wall_band(g, sm, x, 34, 5, kHzWallY, m.concrete);
    }
    hz_fill_slab_rect(g, sm, 86, 22, 104, 24, 5, m.concrete, m.terrazzo);
    hz_fill_slab_rect(g, sm, 104, 25, 104, 26, 5, m.concrete, m.terrazzo);
    for (int x = 86; x <= 104; ++x) {
        if (x >= 100 && x <= 103) continue;
        hz_stamp_railing(g, sm, x, 24, 6, kHzRailN, m.concrete, m.pipe_metal);
    }
    hz_stamp_stair(g, sm, 100, 25, 1, 0, 3, m.terrazzo, m.concrete);
    hz_stamp_counter(g, sm, 88, 23, 98, 23, 3, m.ceramic_tile, m.tin);
    hz_fill_slab_rect(g, sm, 85, 21, 105, 34, 8, m.concrete, m.terrazzo);
    hz_fill_slab_rect(g, sm, 84, 29, 84, 32, 8, m.concrete, m.terrazzo);
    for (int x = 85; x <= 105; ++x)
        hz_stamp_railing(g, sm, x, 21, 9, kHzRailS, m.concrete, m.pipe_metal);
    for (int y = 22; y <= 34; ++y) {
        if (y < 29 || y > 32)
            hz_stamp_railing(g, sm, 85, y, 9, kHzRailW, m.concrete,
                             m.pipe_metal);
        hz_stamp_railing(g, sm, 105, y, 9, kHzRailE, m.concrete, m.pipe_metal);
    }

    for (int y = 35; y <= 43; ++y) {
        if (y != 39)
            hz_stamp_wall_cell(g, sm, 85, y, 3, kHzWallX, m.dirty_concrete,
                               m.painted_concrete, y == 37 || y == 41, m.glass);
        if (y != 39)
            hz_stamp_wall_cell(g, sm, 96, y, 3, kHzWallX, m.dirty_concrete,
                               m.painted_concrete, false, m.glass);
        hz_stamp_wall_cell(g, sm, 106, y, 3, kHzWallX, m.painted_concrete,
                           m.concrete, y == 37 || y == 41, m.glass);
    }
    for (int x = 85; x <= 106; ++x) {
        if (x == 90 || (x >= 99 && x <= 103)) continue;
        hz_stamp_wall_cell(g, sm, x, 43, 3, kHzWallY,
                           x <= 95 ? m.dirty_concrete : m.painted_concrete,
                           x <= 95 ? m.painted_concrete : m.concrete,
                           x == 87 || x == 93 || x == 97 || x == 104, m.glass);
    }
    hz_stamp_counter(g, sm, 87, 37, 92, 37, 3, m.wood, m.painted_wood);
    hz_stamp_counter(g, sm, 87, 38, 87, 40, 3, m.wood, m.painted_wood);

    for (int y = 35; y <= 43; ++y)
        for (int x = 85; x <= 106; ++x) {
            if (x >= 101 && x <= 104 && y >= 36 && y <= 37) continue;
            hz_put_slab(g, sm, x, y, 5, m.concrete, m.parquet);
        }
    for (int tier = 1; tier < 4; ++tier) {
        const int walkZ = kHzTierWalkZ[tier];
        const int slabZ = kHzTierSlabZ[tier];
        if (tier > 1) {
            for (int y = 35; y <= 43; ++y)
                for (int x = 85; x <= 106; ++x) {
                    if (x >= 101 && x <= 104 && y >= 36 && y <= 37) continue;
                    hz_put_slab(g, sm, x, y, slabZ, m.concrete, m.parquet);
                }
        }
        for (int y = 35; y <= 43; ++y) {
            if (!(tier == 2 && (y == 36 || y == 37)))
                hz_stamp_wall_cell(g, sm, 85, y, walkZ, kHzWallX,
                                   m.dirty_concrete, m.slab_tan,
                                   y == 38 || y == 41, m.glass);
            hz_stamp_wall_cell(g, sm, 106, y, walkZ, kHzWallX, m.dirty_concrete,
                               m.slab_tan, y == 38 || y == 41, m.glass);
        }
        for (int x = 85; x <= 106; ++x) {
            if (tier == 2 && (x == 95 || x == 96)) continue;
            hz_stamp_wall_cell(g, sm, x, 35, walkZ, kHzWallY, m.plaster,
                               m.slab_tan, x == 89 || x == 99, m.glass);
            hz_stamp_wall_cell(g, sm, x, 43, walkZ, kHzWallY, m.dirty_concrete,
                               m.slab_tan, (x % 3) == 1, m.glass);
        }
        for (int y = 36; y <= 42; ++y) {
            if (y == 39) continue;
            hz_stamp_wall_cell(g, sm, 93, y, walkZ, kHzWallX, m.wallpaper,
                               m.wallpaper, false, m.glass);
            hz_stamp_wall_cell(g, sm, 99, y, walkZ, kHzWallX, m.wallpaper,
                               m.wallpaper, false, m.glass);
        }
        if (tier < 3) {
            hz_stamp_stair(g, sm, 101, 36, 1, 0, walkZ, m.terrazzo, m.concrete);
        }
    }
    hz_stamp_stair(g, sm, 101, 36, 1, 0, 3, m.terrazzo, m.concrete);
    hz_fill_slab_rect(g, sm, 85, 35, 106, 43, 14, m.concrete, m.asbestos_slate);

    hz_fill_slab_rect(g, sm, 85, 53, 94, 62, kHzSlabZ, m.concrete, m.lino);
    hz_fill_slab_rect(g, sm, 95, 53, 106, 62, kHzSlabZ, m.concrete, m.parquet);
    hz_fill_slab_rect(g, sm, 85, 63, 106, 74, kHzSlabZ, m.concrete, m.terrazzo);

    for (int y = 53; y <= 62; ++y) {
        hz_stamp_wall_cell(g, sm, 85, y, 3, kHzWallX, m.painted_concrete,
                           m.slab_tan, y == 56 || y == 59, m.glass);
        if (y != 58)
            hz_stamp_wall_cell(g, sm, 95, y, 3, kHzWallX, m.painted_concrete,
                               m.plaster, false, m.glass);
        hz_stamp_wall_cell(g, sm, 106, y, 3, kHzWallX, m.painted_concrete,
                           m.slab_tan, y == 56 || y == 59, m.glass);
    }
    for (int x = 85; x <= 106; ++x) {
        if ((x >= 87 && x <= 92) || x == 100) continue;
        hz_stamp_wall_cell(g, sm, x, 53, 3, kHzWallY, m.painted_concrete,
                           m.slab_tan, x == 97 || x == 103, m.glass);
    }
    for (int x = 85; x <= 106; ++x) {
        if (x == 90 || x == 100) continue;
        hz_stamp_wall_cell(g, sm, x, 62, 3, kHzWallY, m.painted_concrete,
                           m.plaster, x == 87 || x == 93 || x == 97 || x == 103,
                           m.glass);
    }
    hz_stamp_counter(g, sm, 87, 56, 92, 56, 3, m.wood, m.painted_wood);

    for (int px : {87, 93, 99, 104}) {
        for (int py : {66, 72}) {
            for (int z = 3; z <= 4; ++z)
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, px, py, z, wz, kHzPost4x4, m.concrete);
        }
    }
    hz_stamp_counter(g, sm, 89, 68, 92, 68, 3, m.wood, m.painted_wood);
    hz_stamp_counter(g, sm, 98, 68, 101, 68, 3, m.wood, m.painted_wood);

    for (int tier = 1; tier < 4; ++tier) {
        const int walkZ = kHzTierWalkZ[tier];
        const int slabZ = kHzTierSlabZ[tier];
        for (int y = 53; y <= 74; ++y) {
            for (int x = 85; x <= 106; ++x) {
                if (x >= 89 && x <= 102 && y >= 64 && y <= 72) continue;
                if (x >= 101 && x <= 104 && y >= 54 && y <= 55) continue;
                hz_put_slab(g, sm, x, y, slabZ, m.concrete,
                            y >= 63 ? m.terrazzo : m.parquet);
            }
        }
        for (int y = 53; y <= 74; ++y) {
            hz_stamp_wall_cell(g, sm, 85, y, walkZ, kHzWallX, m.slab_tan,
                               m.slab_tan, (y % 3) == 1, m.glass);
            hz_stamp_wall_cell(g, sm, 106, y, walkZ, kHzWallX, m.slab_tan,
                               m.slab_tan, (y % 3) == 1, m.glass);
        }
        for (int x = 85; x <= 106; ++x) {
            hz_stamp_wall_cell(g, sm, x, 53, walkZ, kHzWallY, m.slab_tan,
                               m.slab_tan, (x % 3) == 1, m.glass);
            if (!(tier == 1 && x >= 93 && x <= 96))
                hz_stamp_wall_cell(g, sm, x, 74, walkZ, kHzWallY, m.slab_tan,
                                   m.slab_tan, (x % 3) == 1, m.glass);
        }
        for (int x = 89; x <= 102; ++x) {
            hz_stamp_railing(g, sm, x, 63, walkZ, kHzRailN, m.concrete,
                             m.pipe_metal);
            hz_stamp_railing(g, sm, x, 73, walkZ, kHzRailS, m.concrete,
                             m.pipe_metal);
        }
        for (int y = 64; y <= 72; ++y) {
            hz_stamp_railing(g, sm, 88, y, walkZ, kHzRailE, m.concrete,
                             m.pipe_metal);
            hz_stamp_railing(g, sm, 103, y, walkZ, kHzRailW, m.concrete,
                             m.pipe_metal);
        }
        if (tier < 3) {
            hz_stamp_stair(g, sm, 101, 54, 1, 0, walkZ, m.terrazzo, m.concrete);
        }
    }
    hz_stamp_stair(g, sm, 101, 54, 1, 0, 3, m.terrazzo, m.concrete);
    for (int y = 53; y <= 74; ++y)
        for (int x = 85; x <= 106; ++x) {
            if (x >= 89 && x <= 102 && y >= 64 && y <= 72) continue;
            hz_put_slab(g, sm, x, y, 14, m.concrete, m.asbestos_slate);
        }
}

void hz_stamp_technical_quarters(MacroGrid& g, SubField<CellType>& sm) {
    const HzMats& m = hz_mats();

    hz_fill_slab_rect(g, sm, 21, 85, 33, 96, kHzSlabZ, m.concrete,
                      m.rubber_floor);
    hz_fill_slab_rect(g, sm, 34, 85, 42, 96, kHzSlabZ, m.concrete,
                      m.ceramic_tile);
    hz_fill_slab_rect(g, sm, 21, 97, 42, 106, kHzSlabZ, m.concrete,
                      m.dirty_concrete);

    for (int zStep = 0; zStep < 3; ++zStep) {
        const int walkZ = kHzTierWalkZ[zStep];
        for (int y = 85; y <= 96; ++y) {
            if (!(zStep == 0 && y >= 89 && y <= 92))
                hz_stamp_wall_cell(g, sm, 21, y, walkZ, kHzWallX,
                                   m.dirty_concrete, m.factory_wall,
                                   zStep >= 1 && (y % 3) == 1, m.glass);
            if (!(zStep == 0 && y == 91))
                hz_stamp_wall_cell(g, sm, 33, y, walkZ, kHzWallX,
                                   m.dirty_concrete, m.factory_wall, false,
                                   m.glass);
        }
        for (int x = 21; x <= 33; ++x) {
            if (!(zStep == 1 && x >= 29 && x <= 32))
                hz_stamp_wall_cell(g, sm, x, 85, walkZ, kHzWallY,
                                   m.dirty_concrete, m.factory_wall,
                                   zStep >= 1 && (x % 3) == 1, m.glass);
            if (!(zStep == 0 && x == 27))
                hz_stamp_wall_cell(g, sm, x, 96, walkZ, kHzWallY,
                                   m.dirty_concrete, m.factory_wall, false,
                                   m.glass);
        }
    }
    for (int bandZ : {5, 8}) {
        for (int y = 85; y <= 96; ++y) {
            hz_stamp_wall_band(g, sm, 21, y, bandZ, kHzWallX, m.dirty_concrete);
            hz_stamp_wall_band(g, sm, 33, y, bandZ, kHzWallX, m.dirty_concrete);
        }
        for (int x = 21; x <= 33; ++x) {
            if (bandZ == 5 && x >= 29 && x <= 32)
                hz_put_slab(g, sm, x, 85, 5, m.rust, m.tread);
            else
                hz_stamp_wall_band(g, sm, x, 85, bandZ, kHzWallY,
                                   m.dirty_concrete);
            hz_stamp_wall_band(g, sm, x, 96, bandZ, kHzWallY, m.dirty_concrete);
        }
    }
    hz_fill_slab_rect(g, sm, 22, 86, 32, 88, 5, m.rust, m.tread);
    hz_fill_slab_rect(g, sm, 32, 89, 32, 90, 5, m.rust, m.tread);
    for (int x = 22; x <= 32; ++x) {
        if (x >= 28 && x <= 31) continue;
        hz_stamp_railing(g, sm, x, 88, 6, kHzRailN, m.rust, m.pipe_metal);
    }
    hz_stamp_stair(g, sm, 28, 89, 1, 0, 3, m.tread, m.rust);

    for (int y = 85; y <= 96; ++y) {
        hz_stamp_wall_cell(g, sm, 42, y, 3, kHzWallX, m.white_ceramic_tile,
                           m.ceramic_tile, y == 88 || y == 93, m.glass);
    }
    for (int x = 34; x <= 42; ++x) {
        if (x != 38)
            hz_stamp_wall_cell(g, sm, x, 85, 3, kHzWallY, m.white_ceramic_tile,
                               m.ceramic_tile, false, m.glass);
        if (x != 38)
            hz_stamp_wall_cell(g, sm, x, 96, 3, kHzWallY, m.white_ceramic_tile,
                               m.ceramic_tile, false, m.glass);
    }
    for (int y = 88; y <= 90; ++y)
        hz_stamp_wall_cell(g, sm, 37, y, 3, kHzWallX, m.white_ceramic_tile,
                           m.white_ceramic_tile, false, m.glass);
    for (int y = 92; y <= 94; ++y)
        hz_stamp_wall_cell(g, sm, 37, y, 3, kHzWallX, m.white_ceramic_tile,
                           m.white_ceramic_tile, false, m.glass);

    for (int tier = 0; tier < 3; ++tier) {
        const int walkZ = kHzTierWalkZ[tier];
        const int slabZ = kHzTierSlabZ[tier];
        if (tier > 0) {
            for (int y = 97; y <= 106; ++y)
                for (int x = 21; x <= 42; ++x) {
                    if (x >= 22 && x <= 25 && y >= 103 && y <= 104) continue;
                    hz_put_slab(g, sm, x, y, slabZ, m.concrete, m.tread);
                }
            hz_fill_slab_rect(g, sm, 34, 85, 42, 96, slabZ, m.concrete, m.tread);
            for (int y = 85; y <= 96; ++y) {
                if (tier == 1 && (y == 94 || y == 95)) continue;
                hz_stamp_wall_cell(g, sm, 42, y, walkZ, kHzWallX,
                                   m.dirty_concrete, m.factory_wall,
                                   (y % 3) == 1, m.glass);
            }
            for (int x = 34; x <= 42; ++x)
                hz_stamp_wall_cell(g, sm, x, 85, walkZ, kHzWallY,
                                   m.dirty_concrete, m.factory_wall,
                                   (x % 3) == 1, m.glass);
        }
        for (int y = 97; y <= 106; ++y) {
            if (!(tier == 0 && (y == 100 || y == 101)))
                hz_stamp_wall_cell(g, sm, 21, y, walkZ, kHzWallX,
                                   m.dirty_concrete, m.factory_wall, false,
                                   m.glass);
            hz_stamp_wall_cell(g, sm, 42, y, walkZ, kHzWallX, m.dirty_concrete,
                               m.factory_wall, false, m.glass);
        }
        for (int x = 21; x <= 42; ++x) {
            if (!(tier == 0 && (x == 31 || x == 32)))
                hz_stamp_wall_cell(g, sm, x, 106, walkZ, kHzWallY,
                                   m.dirty_concrete, m.factory_wall,
                                   (x % 4) == 1, m.glass);
        }
        if (tier < 2)
            hz_stamp_stair(g, sm, 22, 103, 1, 0, walkZ, m.tread, m.rust);
    }
    hz_fill_slab_rect(g, sm, 21, 85, 42, 106, 11, m.concrete, m.asbestos_slate);

    hz_fill_slab_rect(g, sm, 53, 85, 71, 100, kHzSlabZ, m.concrete,
                      m.dirty_concrete);
    for (int y = kHzBoilerPit.y0; y <= kHzBoilerPit.y1; ++y)
        for (int x = kHzBoilerPit.x0; x <= kHzBoilerPit.x1; ++x) {
            put_cell(g, sm, x, y, 2, kCellAir);
            put_cell(g, sm, x, y, 1, kCellAir);
            put_cell(g, sm, x, y, 0, m.dirty_concrete);
        }
    hz_fill_slab_rect(g, sm, 60, 90, 64, 95, 1, m.concrete, m.rubber_floor);
    hz_stamp_pit_stair(g, sm, 58, 92, -1, 0, m.tread, m.rust);
    hz_stamp_pit_stair(g, sm, 66, 92, 1, 0, m.tread, m.rust);

    for (int zStep = 0; zStep < 3; ++zStep) {
        const int walkZ = kHzTierWalkZ[zStep];
        for (int y = 85; y <= 100; ++y) {
            if (!(zStep == 0 && y >= 91 && y <= 94) &&
                !(zStep == 1 && (y == 93 || y == 94)))
                hz_stamp_wall_cell(g, sm, 53, y, walkZ, kHzWallX,
                                   m.dirty_concrete, m.brick,
                                   zStep == 2 && (y % 3) == 1, m.glass);
            if (!(zStep == 0 && y == 93))
                hz_stamp_wall_cell(g, sm, 71, y, walkZ, kHzWallX,
                                   m.dirty_concrete, m.brick,
                                   zStep == 2 && (y % 3) == 1, m.glass);
        }
        for (int x = 53; x <= 71; ++x) {
            if (!(zStep == 0 && (x == 61 || x == 62)))
                hz_stamp_wall_cell(g, sm, x, 85, walkZ, kHzWallY,
                                   m.dirty_concrete, m.brick,
                                   zStep == 2 && (x % 3) == 1, m.glass);
            if (!(zStep == 0 && x == 63))
                hz_stamp_wall_cell(g, sm, x, 100, walkZ, kHzWallY,
                                   m.dirty_concrete, m.brick, false, m.glass);
        }
    }
    for (int bandZ : {5, 8}) {
        for (int y = 85; y <= 100; ++y) {
            if (bandZ == 5 && (y == 93 || y == 94))
                hz_put_slab(g, sm, 53, y, 5, m.rust, m.tread);
            else
                hz_stamp_wall_band(g, sm, 53, y, bandZ, kHzWallX,
                                   m.dirty_concrete);
            hz_stamp_wall_band(g, sm, 71, y, bandZ, kHzWallX, m.dirty_concrete);
        }
        for (int x = 53; x <= 71; ++x) {
            hz_stamp_wall_band(g, sm, x, 85, bandZ, kHzWallY, m.dirty_concrete);
            hz_stamp_wall_band(g, sm, x, 100, bandZ, kHzWallY,
                               m.dirty_concrete);
        }
    }
    for (int x = 54; x <= 70; ++x) {
        hz_put_slab(g, sm, x, 86, 5, m.rust, m.tread);
        if (x < 55 || x > 58) hz_put_slab(g, sm, x, 99, 5, m.rust, m.tread);
        hz_stamp_railing(g, sm, x, 86, 6, kHzRailN, m.rust, m.pipe_metal);
        if (x < 54 || x > 58)
            hz_stamp_railing(g, sm, x, 99, 6, kHzRailS, m.rust, m.pipe_metal);
    }
    for (int y = 87; y <= 98; ++y) {
        hz_put_slab(g, sm, 54, y, 5, m.rust, m.tread);
        hz_put_slab(g, sm, 70, y, 5, m.rust, m.tread);
        hz_stamp_railing(g, sm, 54, y, 6, kHzRailE, m.rust, m.pipe_metal);
        hz_stamp_railing(g, sm, 70, y, 6, kHzRailW, m.rust, m.pipe_metal);
    }
    hz_stamp_stair(g, sm, 55, 98, 1, 0, 3, m.tread, m.rust);

    for (int x = 54; x <= 70; ++x) {
        for (int wz = 3; wz <= 5; ++wz) {
            put_bits(g, sm, x, 90, 7, wz, kHzPipeX, m.pipe_metal);
            put_bits(g, sm, x, 95, 7, wz, kHzPipeX, m.pipe_metal);
        }
    }
    hz_fill_slab_rect(g, sm, 53, 85, 71, 100, 11, m.concrete, m.asbestos_slate);

    hz_fill_slab_rect(g, sm, 53, 101, 74, 106, kHzSlabZ, m.concrete,
                      m.rubber_floor);
    for (int y = 101; y <= 106; ++y) {
        hz_stamp_wall_cell(g, sm, 53, y, 3, kHzWallX, m.painted_concrete,
                           m.concrete, false, m.glass);
        if (y != 103)
            hz_stamp_wall_cell(g, sm, 74, y, 3, kHzWallX, m.painted_concrete,
                               m.concrete, false, m.glass);
    }
    for (int x = 53; x <= 74; ++x)
        hz_stamp_wall_cell(g, sm, x, 106, 3, kHzWallY, m.painted_concrete,
                           m.concrete, (x % 4) == 2, m.glass);
    hz_fill_slab_rect(g, sm, 53, 101, 74, 106, 5, m.concrete, m.asbestos_slate);

    const int bx3 = hz_qx(0);
    const int by3 = hz_qy(3);
    hz_fill_slab_rect(g, sm, bx3, by3, bx3 + 23, by3 + 23, kHzSlabZ, m.concrete,
                      m.dirty_concrete);
    for (int tier = 0; tier < 3; ++tier) {
        const int walkZ = kHzTierWalkZ[tier];
        const int slabZ = kHzTierSlabZ[tier];
        if (tier > 0) {
            for (int ly = 0; ly < kHzQSpan; ++ly)
                for (int lx = 0; lx < kHzQSpan; ++lx) {
                    if (lx >= 9 && lx <= 14 && ly >= 2 && ly <= 21 && tier == 1)
                        continue;
                    if (lx >= 2 && lx <= 5 && ly >= 19 && ly <= 20) continue;
                    hz_put_slab(g, sm, bx3 + lx, by3 + ly, slabZ, m.rust,
                                m.tread);
                }
        }
        for (int ly = 0; ly < kHzQSpan; ++ly) {
            if (!(tier == 0 && (ly == 11 || ly == 12)))
                hz_stamp_wall_cell(g, sm, bx3, by3 + ly, walkZ, kHzWallX,
                                   m.dirty_concrete, m.factory_wall, false,
                                   m.glass);
            if (!(tier == 0 && (ly == 11 || ly == 12)))
                hz_stamp_wall_cell(g, sm, bx3 + 23, by3 + ly, walkZ, kHzWallX,
                                   m.dirty_concrete, m.factory_wall, false,
                                   m.glass);
        }
        for (int lx = 0; lx < kHzQSpan; ++lx) {
            if (!(tier == 0 && lx >= 10 && lx <= 13))
                hz_stamp_wall_cell(g, sm, bx3 + lx, by3, walkZ, kHzWallY,
                                   m.dirty_concrete, m.factory_wall, false,
                                   m.glass);
            if (!(tier == 0 && lx >= 10 && lx <= 13))
                hz_stamp_wall_cell(g, sm, bx3 + lx, by3 + 23, walkZ, kHzWallY,
                                   m.dirty_concrete, m.factory_wall, false,
                                   m.glass);
        }
        if (tier < 2)
            hz_stamp_stair(g, sm, bx3 + 2, by3 + 19, 1, 0, walkZ, m.tread,
                           m.rust);
    }
    for (int ly = 1; ly <= 22; ++ly) {
        for (int wz = 2; wz <= 4; ++wz) {
            put_bits(g, sm, bx3 + 9, by3 + ly, 4, wz, kHzPipeY, m.pipe_metal);
            put_bits(g, sm, bx3 + 14, by3 + ly, 4, wz, kHzPipeY, m.pipe_metal);
        }
    }
    hz_fill_slab_rect(g, sm, bx3, by3, bx3 + 23, by3 + 23, 11, m.concrete,
                      m.asbestos_slate);
}

void hz_stamp_abandoned_quarter(MacroGrid& g, SubField<CellType>& sm,
                                const HzQuarterDef& q, std::uint32_t seed) {
    const HzMats& m = hz_mats();
    const int bx = hz_qx(q.qi);
    const int by = hz_qy(q.qj);
    const bool isBorder = (q.qi == 2 && q.qj == 2);
    const bool isTrenchQ = (q.qi == 1 && q.qj == 3);
    const std::uint32_t qh =
        hash3(seed ^ 0xA1B2C3D4u, static_cast<std::uint32_t>(q.qi),
              static_cast<std::uint32_t>(q.qj));

    for (int ly = 0; ly < kHzQSpan; ++ly) {
        for (int lx = 0; lx < kHzQSpan; ++lx) {
            const int wx = bx + lx;
            const int wy = by + ly;
            if (isTrenchQ && hz_in_pit_wrapped(wx, wy)) continue;
            hz_put_slab(g, sm, wx, wy, kHzSlabZ, m.dirty_concrete,
                        (lx >= 7 && lx <= 16 && ly >= 7 && ly <= 16)
                            ? m.dirty_concrete
                            : m.slab_tan);
        }
    }
    if (isTrenchQ) {
        hz_stamp_pit_stair(g, sm, 58, 122, -1, 0, m.tread, m.rust);
        hz_stamp_pit_stair(g, sm, 66, 122, 1, 0, m.tread, m.rust);
    }

    for (int tier = 0; tier < q.tiers; ++tier) {
        const int walkZ = kHzTierWalkZ[tier];
        const int slabZ = kHzTierSlabZ[tier];

        if (tier > 0) {
            for (int ly = 0; ly < kHzQSpan; ++ly) {
                for (int lx = 0; lx < kHzQSpan; ++lx) {
                    if (lx >= 8 && lx <= 15 && ly >= 8 && ly <= 15) continue;
                    if (lx >= 2 && lx <= 5 && ly >= 1 && ly <= 2) continue;
                    const std::uint32_t ch =
                        hash3(qh, static_cast<std::uint32_t>(lx + tier * 31),
                              static_cast<std::uint32_t>(ly));
                    if (tier == q.tiers - 1 && lx >= 15 && ly >= 15 &&
                        (ch & 3u) == 0u)
                        continue;
                    hz_put_slab(g, sm, bx + lx, by + ly, slabZ,
                                m.dirty_concrete, m.slab_tan);
                }
            }
            if (tier == 1) {
                for (int lx = 7; lx <= 16; ++lx) {
                    hz_put_slab(g, sm, bx + lx, by + 11, slabZ, m.rust,
                                m.painted_wood);
                    hz_put_slab(g, sm, bx + lx, by + 12, slabZ, m.rust,
                                m.tread);
                }
            }
        }

        const CellType abWall =
            ((q.qi + q.qj) & 1) == 0 ? m.concrete : m.painted_concrete;
        for (int ly = 0; ly < kHzQSpan; ++ly) {
            const bool breachW = (tier == 0 && (ly >= 10 && ly <= 13)) ||
                                 (tier > 0 && ly >= 16 && ly <= 18);
            const bool breachE = (tier == 0 && (ly >= 10 && ly <= 12)) ||
                                 (tier > 0 && ly >= 5 && ly <= 7);
            if (!breachW)
                hz_stamp_wall_cell(g, sm, bx, by + ly, walkZ, kHzWallX,
                                   m.dirty_concrete, abWall, false, m.glass);
            if (!breachE)
                hz_stamp_wall_cell(g, sm, bx + 23, by + ly, walkZ, kHzWallX,
                                   m.dirty_concrete, abWall, false, m.glass);
        }
        for (int lx = 0; lx < kHzQSpan; ++lx) {
            const bool breachN = (tier == 0 && (lx >= 10 && lx <= 13)) ||
                                 (isBorder && tier == 1 && lx >= 9 && lx <= 12);
            const bool breachS = (tier == 0 && (lx >= 10 && lx <= 12)) ||
                                 (tier > 0 && lx >= 15 && lx <= 18);
            if (!breachN)
                hz_stamp_wall_cell(g, sm, bx + lx, by, walkZ, kHzWallY,
                                   m.dirty_concrete, abWall, false, m.glass);
            if (!breachS)
                hz_stamp_wall_cell(g, sm, bx + lx, by + 23, walkZ, kHzWallY,
                                   m.dirty_concrete, abWall, false, m.glass);
        }

        for (int lx = 1; lx <= 6; ++lx) {
            if (lx == 3 || lx == 4) continue;
            hz_stamp_wall_cell(g, sm, bx + lx, by + 8, walkZ, kHzWallY,
                               m.plaster, m.dirty_concrete, false, m.glass);
        }
        for (int ly = 16; ly <= 22; ++ly) {
            if (ly == 19) continue;
            hz_stamp_wall_cell(g, sm, bx + 16, by + ly, walkZ, kHzWallX,
                               m.plaster, m.dirty_concrete, false, m.glass);
        }

        if (tier + 1 < q.tiers) {
            hz_stamp_stair(g, sm, bx + 2, by + 1, 1, 0, walkZ,
                           m.dirty_concrete, m.concrete);
        }
    }

    for (int i = 0; i < 14; ++i) {
        const std::uint32_t rh = hash3(qh, static_cast<std::uint32_t>(i), 77u);
        const int lx = 8 + static_cast<int>(rh % 8u);
        const int ly = 8 + static_cast<int>((rh >> 8) % 8u);
        const int wx = bx + lx;
        const int wy = by + ly;
        if (isTrenchQ && hz_in_pit_wrapped(wx, wy)) continue;
        const int hSub = 2 + static_cast<int>((rh >> 16) % 4u);
        const CellType rMat =
            (rh & 3u) == 0u
                ? m.rubble_concrete
                : ((rh & 3u) == 1u
                       ? m.rubble_brick
                       : ((rh & 3u) == 2u ? m.rubble_glass : m.rubble_wood));
        for (int wz = 0; wz < hSub; ++wz)
            put_bits(g, sm, wx, wy, 3, wz, hz_rect_mask(1, 6, 1, 6), rMat);
    }

    if (isBorder) {
        for (int ly = 9; ly <= 14; ++ly) {
            if (ly == 12) continue;
            for (int wz = 0; wz < 5; ++wz)
                put_bits(g, sm, bx - 1, by + ly, 3, wz,
                         hz_rect_mask(2, 5, 1, 6),
                         wz == 4 ? m.door_steel : m.rubble_concrete);
        }
        for (int lx = 9; lx <= 14; ++lx) {
            if (lx == 11) continue;
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, bx + lx, by - 1, 3, wz,
                         hz_rect_mask(1, 6, 2, 5),
                         wz == 3 ? m.wood : m.rubble_concrete);
        }
    }

    const int roofZ = kHzTierSlabZ[q.tiers - 1] + 3;
    for (int ly = 0; ly < kHzQSpan; ++ly) {
        for (int lx = 0; lx < kHzQSpan; ++lx) {
            if (lx >= 7 && lx <= 16 && ly >= 7 && ly <= 16) continue;
            if (lx >= 15 && ly >= 15) continue;
            hz_put_slab(g, sm, bx + lx, by + ly, roofZ, m.dirty_concrete,
                        m.asbestos_slate);
        }
    }
}

void hz_stamp_sky_bridges(MacroGrid& g, SubField<CellType>& sm) {
    const HzMats& m = hz_mats();

    auto bridge_x = [&](int x0, int x1, int y0, int y1, int walkZ,
                        CellType floorMat, CellType sideMat) {
        const int slabZ = walkZ - 1;
        const int roofZ = walkZ + 2;
        for (int x = x0; x <= x1; ++x) {
            for (int y = y0; y <= y1; ++y) {
                hz_put_slab(g, sm, x, y, slabZ, m.concrete, floorMat);
                hz_put_slab(g, sm, x, y, roofZ, m.concrete, m.asbestos_slate);
            }
            hz_stamp_wall_cell(g, sm, x, y0, walkZ, kHzRailS, sideMat, sideMat,
                               true, m.glass);
            hz_stamp_wall_cell(g, sm, x, y1, walkZ, kHzRailN, sideMat, sideMat,
                               true, m.glass);
        }
    };

    auto bridge_y = [&](int x0, int x1, int y0, int y1, int walkZ,
                        CellType floorMat, CellType sideMat) {
        const int slabZ = walkZ - 1;
        const int roofZ = walkZ + 2;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                hz_put_slab(g, sm, x, y, slabZ, m.concrete, floorMat);
                hz_put_slab(g, sm, x, y, roofZ, m.concrete, m.asbestos_slate);
            }
            hz_stamp_wall_cell(g, sm, x0, y, walkZ, kHzRailW, sideMat, sideMat,
                               true, m.glass);
            hz_stamp_wall_cell(g, sm, x1, y, walkZ, kHzRailE, sideMat, sideMat,
                               true, m.glass);
        }
    };

    bridge_x(44, 51, 29, 32, 6, m.terrazzo, m.painted_concrete);
    bridge_x(76, 83, 29, 32, 9, m.terrazzo, m.painted_concrete);
    bridge_y(29, 32, 44, 51, 6, m.terrazzo, m.concrete);
    bridge_y(61, 64, 44, 51, 9, m.terrazzo, m.slab_tan);
    bridge_y(125, 128, 44, 51, 6, m.terrazzo, m.slab_tan);
    bridge_x(44, 51, 93, 96, 6, m.tread, m.factory_wall);
    bridge_y(29, 32, 76, 84, 6, m.tread, m.factory_wall);
    bridge_y(93, 96, 75, 83, 6, m.tread, m.dirty_concrete);
}

inline constexpr HzDoorDef kHzDoors[] = {
    {29, 24, 3, 0u},
    {24, 28, 3, 1u},
    {58, 40, 6, 0u},
    {85, 27, 3, 0u},
    {95, 34, 3, 1u},
    {85, 39, 3, 0u},
    {90, 43, 3, 1u},
    {96, 39, 3, 0u},
    {100, 53, 3, 1u},
    {95, 58, 3, 0u},
    {75, 70, 3, 0u},
    {65, 70, 3, 0u},
    {33, 91, 3, 0u},
    {27, 96, 3, 1u},
    {38, 85, 3, 1u},
    {63, 100, 3, 1u},
    {74, 103, 3, 0u},
    {71, 93, 3, 0u},
};

}

void hub_zero_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kHub_zeroGravity;
}

void hub_zero_apply_rules(World& world, int, std::uint32_t) {
    const CellType water = hz_mats().water;
    for (int y = kHzBoilerPit.y0 + 1; y <= kHzBoilerPit.y1 - 1; ++y) {
        for (int x = kHzBoilerPit.x0 + 3; x <= kHzBoilerPit.x1 - 3; ++x) {
            if (x >= 60 && x <= 64 && y >= 90 && y <= 95) continue;
            const SubMask& m = world.grid().mask(x, y, 1);
            for (int sz = 0; sz < 2; ++sz)
                for (int sy = 0; sy < kSubDim; sy += 2)
                    for (int sx = 0; sx < kSubDim; sx += 2) {
                        if (m.test(sub_bit(sx, sy, sz))) continue;
                        put_atom(world, x, y, 1, sx, sy, sz, water);
                    }
        }
    }
    for (int y = kHzDampTrench.y0 + 1; y <= kHzDampTrench.y1 - 1; ++y) {
        for (int x = kHzDampTrench.x0 + 3; x <= kHzDampTrench.x1 - 3; ++x) {
            const int wx = wrap_macro(x);
            const int wy = wrap_macro(y);
            const SubMask& m = world.grid().mask(wx, wy, 1);
            for (int sz = 0; sz < 2; ++sz)
                for (int sy = 0; sy < kSubDim; sy += 2)
                    for (int sx = 0; sx < kSubDim; sx += 2) {
                        if (m.test(sub_bit(sx, sy, sz))) continue;
                        put_atom(world, wx, wy, 1, sx, sy, sz, water);
                    }
        }
    }
}

void generate_hub_zero_floor(World& world, int, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y)
            for (int x = 0; x < kMacroDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    sm.reserve_pages(240000);
    hz_stamp_base_strata(g, sm);
    hz_stamp_hub_landmarks(g, sm);

    for (const HzQuarterDef& q : kHzQuarters) {
        if (q.district == kHzDistTransfer || q.district == kHzDistResidential)
            hz_stamp_residential_quarter(g, sm, q, seed);
        else if (q.district == kHzDistAbandoned)
            hz_stamp_abandoned_quarter(g, sm, q, seed);
    }
    hz_stamp_public_quarters(g, sm);
    hz_stamp_technical_quarters(g, sm);
    hz_stamp_sky_bridges(g, sm);
}

std::uint32_t hub_zero_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    out.clear();
    const auto make_leaf = [](std::uint8_t axis) {
        SubMask m;
        const std::uint64_t bits = axis == 0u ? kHzLeafX : kHzLeafY;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = bits;
        return m;
    };
    for (const HzDoorDef& d : kHzDoors) {
        Doorway dw;
        dw.cx = w8(d.x);
        dw.cy = w8(d.y);
        dw.cz = static_cast<std::uint8_t>(d.z);
        dw.h = 2u;
        dw.axis = d.axis;
        dw.leaf = make_leaf(d.axis);
        out.push_back(dw);
    }
    return static_cast<std::uint32_t>(out.size());
}

namespace {

template <class Visit>
void hz_room_plan(Visit&& visit) {
    auto decl = [&](int x, int y, int z, int sx, int sy, int sz,
                    std::uint16_t tags,
                    const std::array<std::int16_t, kVerbCount>& v) {
        RoomBox b;
        b.x = w8(x);
        b.y = w8(y);
        b.z = static_cast<std::uint8_t>(z);
        b.sx = static_cast<std::uint8_t>(sx);
        b.sy = static_cast<std::uint8_t>(sy);
        b.sz = static_cast<std::uint8_t>(sz);
        visit(b, tags, v.data());
    };

    std::array<std::int16_t, kVerbCount> vMed{};
    vMed[kVerbSleep] = 28;
    vMed[kVerbDrink] = 16;
    vMed[kVerbStore] = 18;
    vMed[kVerbSocial] = 10;

    std::array<std::int16_t, kVerbCount> vShelter{};
    vShelter[kVerbShelter] = 44;
    vShelter[kVerbEat] = 26;
    vShelter[kVerbDrink] = 22;
    vShelter[kVerbSocial] = 20;
    vShelter[kVerbStore] = 16;

    std::array<std::int16_t, kVerbCount> vBar{};
    vBar[kVerbSocial] = 28;
    vBar[kVerbEat] = 16;
    vBar[kVerbDrink] = 20;

    std::array<std::int16_t, kVerbCount> vBloknet{};
    vBloknet[kVerbWork] = 22;
    vBloknet[kVerbSocial] = 18;

    std::array<std::int16_t, kVerbCount> vShop{};
    vShop[kVerbStore] = 26;
    vShop[kVerbSocial] = 22;

    std::array<std::int16_t, kVerbCount> vPost{};
    vPost[kVerbPatrol] = 26;
    vPost[kVerbWork] = 20;
    vPost[kVerbStore] = 14;

    std::array<std::int16_t, kVerbCount> vFlat{};
    vFlat[kVerbSleep] = 26;
    vFlat[kVerbEat] = 12;
    vFlat[kVerbDrink] = 12;
    vFlat[kVerbToilet] = 14;
    vFlat[kVerbStore] = 14;
    vFlat[kVerbSocial] = 10;

    std::array<std::int16_t, kVerbCount> vYard{};
    vYard[kVerbSocial] = 14;
    vYard[kVerbDrink] = 10;
    vYard[kVerbWander] = 8;

    std::array<std::int16_t, kVerbCount> vWorkshop{};
    vWorkshop[kVerbWork] = 28;
    vWorkshop[kVerbStore] = 20;
    vWorkshop[kVerbSocial] = 8;

    std::array<std::int16_t, kVerbCount> vBath{};
    vBath[kVerbToilet] = 24;
    vBath[kVerbDrink] = 18;

    std::array<std::int16_t, kVerbCount> vAbandoned{};
    vAbandoned[kVerbWander] = 16;
    vAbandoned[kVerbStore] = 10;

    std::array<std::int16_t, kVerbCount> vAve{};
    vAve[kVerbSocial] = 6;
    vAve[kVerbWander] = 6;

    decl(21, 21, 3, 8, 7, 2, 0u, vMed);
    decl(21, 29, 3, 8, 7, 2, 0u, vYard);
    decl(30, 21, 3, 6, 15, 2, 0u, vYard);
    decl(37, 21, 3, 6, 22, 2, 0u, vFlat);
    for (int tier = 1; tier < 4; ++tier) {
        const int z = kHzTierWalkZ[tier];
        decl(21, 21, z, 6, 22, 2, 0u, vFlat);
        decl(37, 21, z, 6, 22, 2, 0u, vFlat);
        decl(28, 21, z, 8, 5, 2, 0u, vFlat);
        decl(28, 38, z, 8, 5, 2, 0u, vFlat);
    }

    decl(53, 21, 3, 6, 22, 2, 0u, vFlat);
    decl(69, 21, 3, 6, 22, 2, 0u, vFlat);
    decl(60, 28, 3, 8, 8, 2, 0u, vYard);
    decl(53, 21, 6, 6, 16, 2, 0u, vFlat);
    decl(53, 38, 6, 5, 5, 2, 0u, vMed);
    decl(69, 21, 6, 6, 22, 2, 0u, vFlat);
    for (int tier = 2; tier < 4; ++tier) {
        const int z = kHzTierWalkZ[tier];
        decl(53, 21, z, 6, 22, 2, 0u, vFlat);
        decl(69, 21, z, 6, 22, 2, 0u, vFlat);
    }

    decl(86, 22, 3, 19, 12, 5, kRoomTagHermetic, vShelter);
    decl(86, 36, 3, 10, 7, 2, 0u, vBar);
    decl(97, 36, 3, 9, 7, 2, 0u, vBloknet);
    for (int tier = 1; tier < 4; ++tier) {
        decl(86, 36, kHzTierWalkZ[tier], 20, 7, 2, 0u, vFlat);
    }

    decl(86, 54, 3, 9, 8, 2, 0u, vShop);
    decl(96, 54, 3, 10, 8, 2, 0u, vPost);
    decl(86, 63, 3, 20, 11, 2, 0u, vYard);
    for (int tier = 1; tier < 4; ++tier) {
        const int z = kHzTierWalkZ[tier];
        decl(86, 54, z, 20, 9, 2, 0u, vFlat);
    }

    decl(66, 66, 3, 9, 9, 2, 0u, vWorkshop);
    decl(53, 53, 3, 6, 22, 2, 0u, vFlat);
    decl(60, 59, 3, 5, 6, 2, 0u, vYard);
    for (int tier = 1; tier < 4; ++tier) {
        const int z = kHzTierWalkZ[tier];
        decl(53, 53, z, 6, 22, 2, 0u, vFlat);
        decl(69, 53, z, 6, 22, 2, 0u, vFlat);
    }

    const HzQuarterDef resList[3] = {
        {0, 1, 4, kHzDistResidential},
        {3, 0, 4, kHzDistResidential},
        {3, 1, 3, kHzDistResidential},
    };
    for (const HzQuarterDef& q : resList) {
        const int bx = hz_qx(q.qi);
        const int by = hz_qy(q.qj);
        decl(bx + 8, by + 8, 3, 8, 8, 2, 0u, vYard);
        for (int tier = 0; tier < q.tiers; ++tier) {
            const int z = kHzTierWalkZ[tier];
            decl(bx + 1, by + 1, z, 6, 22, 2, 0u, vFlat);
            decl(bx + 17, by + 1, z, 6, 22, 2, 0u, vFlat);
        }
    }

    decl(22, 86, 3, 11, 10, 5, 0u, vWorkshop);
    decl(34, 86, 3, 8, 10, 2, 0u, vBath);
    decl(22, 97, 3, 20, 9, 2, 0u, vWorkshop);
    decl(22, 97, 6, 20, 9, 2, 0u, vWorkshop);
    decl(34, 86, 6, 8, 10, 2, 0u, vWorkshop);
    decl(22, 97, 9, 20, 9, 2, 0u, vWorkshop);

    decl(54, 86, 3, 17, 14, 5, 0u, vWorkshop);
    decl(54, 101, 3, 20, 5, 2, 0u, vWorkshop);

    decl(21, 117, 3, 22, 22, 2, 0u, vWorkshop);
    decl(21, 117, 6, 22, 22, 2, 0u, vWorkshop);

    const HzQuarterDef abList[5] = {
        {2, 2, 3, kHzDistAbandoned},
        {3, 2, 3, kHzDistAbandoned},
        {1, 3, 2, kHzDistAbandoned},
        {2, 3, 3, kHzDistAbandoned},
        {3, 3, 3, kHzDistAbandoned},
    };
    for (const HzQuarterDef& q : abList) {
        const int bx = hz_qx(q.qi);
        const int by = hz_qy(q.qj);
        for (int tier = 0; tier < q.tiers; ++tier) {
            const int z = kHzTierWalkZ[tier];
            decl(bx + 1, by + 1, z, 22, 22, 2, 0u, vAbandoned);
        }
    }

    for (int nj = 0; nj < kLatticeDim; ++nj) {
        const int cy = lattice_coord(nj);
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            const int cx = lattice_coord(ni);
            decl(cx + 4, cy - 2, 3, 24, 4, 2, 0u, vAve);
            decl(cx - 2, cy + 4, 3, 4, 24, 2, 0u, vAve);
        }
    }
}

}

std::uint32_t hub_zero_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    hz_room_plan([&](const RoomBox& b, std::uint16_t tags, const std::int16_t* decl) {
        const std::uint16_t owner = floor_room_owner(seed, number, idx++, tags);
        if (room_declare(out, &b, 1, tags, owner, decl) != kNoRoom) ++count;
    });
    return count;
}

std::uint32_t hub_zero_room_boxes(std::vector<RoomBox>& out) {
    const std::size_t before = out.size();
    hz_room_plan([&](const RoomBox& b, std::uint16_t, const std::int16_t*) { out.push_back(b); });
    return static_cast<std::uint32_t>(out.size() - before);
}

}
