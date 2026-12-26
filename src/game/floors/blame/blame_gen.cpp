#include "core/rng.h"
#include "game/floors/blame/blame.h"

#include "world/destruct.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace giga::game {

namespace {

struct BlameMats {
    CellType acid;
    CellType alcohol;
    CellType asbestos_slate;
    CellType blood;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_steel;
    CellType fuel;
    CellType glass;
    CellType lino;
    CellType methane;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType rubber;
    CellType rubber_floor;
    CellType rubble;
    CellType rubble_concrete;
    CellType rubble_glass;
    CellType rust;
    CellType shop_shutter;
    CellType slab_tan;
    CellType tin;
    CellType tread;
};

const BlameMats& mats() {
    static const BlameMats m{
        material_row("acid"),
        material_row("alcohol"),
        material_row("asbestos_slate"),
        material_row("blood"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_steel"),
        material_row("fuel"),
        material_row("glass"),
        material_row("lino"),
        material_row("methane"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("rubble"),
        material_row("rubble_concrete"),
        material_row("rubble_glass"),
        material_row("rust"),
        material_row("shop_shutter"),
        material_row("slab_tan"),
        material_row("tin"),
        material_row("tread")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kCable2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kThinX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kThinY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kThinX01 = 0x0303030303030303ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kVentX = 0x1800180018001800ull;
inline constexpr std::uint64_t kBracketBeamY = 0x0000001818000000ull;

inline constexpr int kHermPostHorizons[4] = {0, 4, 8, 12};
inline constexpr int kHermPostDx0 = 6;
inline constexpr int kHermPostDx1 = 12;
inline constexpr int kHermPostDy0 = -4;
inline constexpr int kHermPostDy1 = 1;
inline constexpr int kHermPostDoorDx = 9;

inline std::uint32_t lcg(std::uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}

inline int rnd(std::uint32_t& s, int lo, int hi) {
    return lo + static_cast<int>(lcg(s) % static_cast<std::uint32_t>(hi - lo + 1));
}

struct Sculpt {
    std::vector<CellType> m;
    Sculpt() : m(static_cast<std::size_t>(kDim) * kDim * kDim, kCellAir) {}
    CellType& at(int x, int y, int z) {
        return m[(static_cast<std::size_t>(wrap_macro(z)) * kDim +
                  wrap_macro(y)) * kDim + wrap_macro(x)];
    }
    void box(int x0, int x1, int y0, int y1, int z0, int z1, CellType v) {
        for (int z = z0; z < z1; ++z)
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) at(x, y, z) = v;
    }
    bool solid(int x, int y, int z) { return at(x, y, z) != kCellAir; }
};

struct Plan {
    int rot;
    int tA, gap, tB, slit;
    int pSlit0, pPlat0;
    int zPlat;
    int xc, tC;
    int yc1, tc1;
    int yc2, tc2, zc2;
    int wellX, wellY, wellW;
    int deckZ[8];
    int nDecks;
    int boreY[3];
    int boreZ[3];
    int secretS1Y;
    int secretS2Y;
};

bool y_clear_of_lattice(int y, int margin) {
    const int wy = wrap_macro(y);
    const int ly = lattice_coord(lattice_axis_of(wy));
    const int dy = wrap_delta(ly, wy, kDim);
    const int ady = dy < 0 ? -dy : dy;
    return ady > margin;
}

int pick_clear_y(int baseY, int margin) {
    for (int off = 0; off < 32; ++off) {
        const int cand = wrap_macro(baseY + off);
        if (y_clear_of_lattice(cand, margin) &&
            y_clear_of_lattice(cand + 3, margin))
            return cand;
    }
    return 32;
}

void build_plan(Plan& p, std::uint32_t seed, int number) {
    std::uint32_t rng = hash_u32(seed ^
                                 (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                                 0xB1A3Eu);
    if (rng == 0u) rng = 0xB1A3Eu;

    p.rot = rnd(rng, 0, kDim - 1);
    p.tA = rnd(rng, 22, 28);
    p.gap = rnd(rng, 10, 14);
    p.tB = rnd(rng, 18, 22);
    p.slit = rnd(rng, 3, 4);
    p.pSlit0 = p.tA + p.gap + p.tB;
    p.pPlat0 = p.pSlit0 + p.slit;
    p.zPlat = rnd(rng, 18, 24);
    {
        const int backW = kDim - p.pPlat0;
        p.tC = rnd(rng, 12, 16);
        p.xc = p.pPlat0 + (backW - p.tC) / 2 + rnd(rng, -4, 4);
    }

    p.yc1 = rnd(rng, 4, 36);
    p.tc1 = rnd(rng, 8, 12);
    p.yc2 = p.yc1 + 64 + rnd(rng, -12, 12);
    p.tc2 = rnd(rng, 8, 12);
    p.zc2 = rnd(rng, 56, 80);

    p.wellW = rnd(rng, 10, 13);
    p.wellX = rnd(rng, 4, p.tA - p.wellW - 4);
    p.wellY = rnd(rng, 0, kDim - 1);

    for (int i = 0; i < 7; ++i) p.deckZ[i] = 10 + i * 16 + rnd(rng, 0, 5);
    p.deckZ[7] = p.zPlat - 6;
    p.nDecks = 8;

    for (int i = 0; i < 3; ++i) {
        p.boreY[i] = pick_clear_y(rnd(rng, 0, kDim - 4), 5);
        p.boreZ[i] = rnd(rng, p.zPlat + 6, kDim - 16);
    }
    p.secretS1Y = pick_clear_y(p.yc1 + 18, 6);
    p.secretS2Y = pick_clear_y(p.yc1 + 42, 6);
}

void sculpt_masses(Sculpt& s, const Plan& p) {
    const int r = p.rot;
    auto wall_box = [&](int x0, int x1, int style) {
        for (int z = 0; z < kDim; ++z) {
            const bool infillBand = ((z / 12 + style) % 3) == 1;
            for (int y = 0; y < kDim; ++y) {
                const int ym = y & 15;
                CellType mat = mats().concrete;
                if (ym < 4) mat = mats().dirty_concrete;
                else if (infillBand && ym >= 5 && ym <= 12)
                    mat = style == 1 ? mats().asbestos_slate
                                     : mats().painted_concrete;
                for (int x = x0; x < x1; ++x) s.at(x, y, z) = mat;
            }
        }
    };
    auto rib_box = [&](int y0, int y1, int z0, int z1) {
        for (int z = z0; z < z1; ++z) {
            const CellType mat =
                (z & 15) < 2 ? mats().asbestos_slate : mats().dirty_concrete;
            for (int y = y0; y < y1; ++y)
                for (int x = 0; x < kDim; ++x) s.at(x, y, z) = mat;
        }
    };
    wall_box(r, r + p.tA, 0);
    wall_box(r + p.tA + p.gap, r + p.pSlit0, 1);
    rib_box(p.yc1, p.yc1 + p.tc1, 0, kDim);
    rib_box(p.yc2, p.yc2 + p.tc2, p.zc2, kDim);
    s.box(r + p.pPlat0, r + kDim, 0, kDim, 0, p.zPlat, mats().dirty_concrete);
    s.box(r + p.pPlat0, r + kDim, 0, kDim, p.zPlat - 1, p.zPlat, mats().concrete);
    wall_box(r + p.xc, r + p.xc + p.tC, 2);
}

void carve_voids(Sculpt& s, const Plan& p) {
    const int r = p.rot;
    s.box(r + p.tA, r + p.tA + p.gap, 0, kDim, 0, kDim, kCellAir);
    s.box(r + p.pSlit0, r + p.pSlit0 + p.slit, 0, kDim, 0, kDim, kCellAir);
    for (int st = 0; st < 3; ++st)
        s.box(r + p.pPlat0 + 2 * st, r + p.pPlat0 + 2 * st + 2, 0, kDim,
              p.zPlat - 6 + 2 * st, p.zPlat, kCellAir);
    s.box(r + p.wellX, r + p.wellX + p.wellW, p.wellY, p.wellY + p.wellW, 0,
          kDim, kCellAir);
}

void sculpt_megabuttresses(Sculpt& s, const Plan& p) {
    const int r = p.rot;
    const CellType dconc = mats().dirty_concrete;
    const CellType rust = mats().rust;
    const CellType conc = mats().concrete;

    static constexpr int kButtYOff[4] = {0, 32, 64, 96};
    static constexpr int kButtZ0[4] = {10, 40, 70, 96};
    for (int bi = 0; bi < 4; ++bi) {
        const int y0 = pick_clear_y(p.yc1 + kButtYOff[bi] + 10, 6);
        const int z0 = kButtZ0[bi];
        const bool rising = (bi & 1) == 0;
        for (int step = 0; step < p.gap + 2; ++step) {
            const int x = r + p.tA - 1 + step;
            const int dz = (step * 3) / 4;
            const int z = wrap_macro(rising ? (z0 + dz) : (z0 + 12 - dz));
            for (int dy = 0; dy < 4; ++dy) {
                const int y = wrap_macro(y0 + dy);
                const bool edge = (dy == 0 || dy == 3);
                s.at(x, y, z) = edge ? rust : dconc;
                s.at(x, y, wrap_macro(z - 1)) = conc;
                s.at(x, y, wrap_macro(z - 2)) = dconc;
            }
        }
    }
}

void carve_bores(Sculpt& s, const Plan& p, std::uint32_t& rng) {
    const int r = p.rot;
    for (int i = 0; i < 3; ++i) {
        s.box(r - 1, r + p.tA + 1, p.boreY[i], p.boreY[i] + 3, p.boreZ[i],
              p.boreZ[i] + 3, kCellAir);
    }
    for (int i = 0; i < 2; ++i) {
        const int y = rnd(rng, 0, kDim - 4);
        const int z = rnd(rng, 8, kDim - 12);
        s.box(r + p.tA + p.gap - 1, r + p.pSlit0 + 1, y, y + 3, z, z + 3,
              kCellAir);
    }
}

void carve_secrets_in_sculpt(Sculpt& s, const Plan& p) {
    const int r = p.rot;
    s.box(r + p.tA - 4, r + p.tA - 1, p.secretS1Y, p.secretS1Y + 4, 3, 6,
          kCellAir);
    s.box(r + p.tA - 4, r + p.tA - 1, p.secretS1Y, p.secretS1Y + 4, 2, 3,
          mats().dirty_concrete);
    s.box(r + p.tA - 1, r + p.tA, p.secretS1Y + 1, p.secretS1Y + 3, 3, 6,
          kCellAir);

    s.box(r + p.tA + p.gap, r + p.pSlit0, p.secretS2Y, p.secretS2Y + 2, 3, 6,
          kCellAir);
    s.box(r + p.tA + p.gap, r + p.pSlit0, p.secretS2Y, p.secretS2Y + 2, 2, 3,
          mats().dirty_concrete);
}

void sculpt_pipes(Sculpt& s, const Plan& p, std::uint32_t& rng) {
    const int r = p.rot;
    for (int i = 0; i < 2; ++i) {
        const int y = pick_clear_y(rnd(rng, 0, kDim - 4), 5);
        const int z = rnd(rng, 14, kDim - 18);
        s.box(r + p.tA - 2, r + p.tA + p.gap + 2, y, y + 3, z, z + 3,
              mats().pipe_metal);
        s.box(r + p.tA - 2, r + p.tA + p.gap + 2, y + 1, y + 2, z + 1, z + 2,
              kCellAir);
    }
}

struct Roof {
    std::uint8_t x, y, w, d, z;
};

void sculpt_town(Sculpt& s, const Plan& p, std::uint32_t& rng,
                 std::vector<Roof>& roofs) {
    const int r = p.rot;
    const int x0 = p.pPlat0 + 8;
    for (int gy = 2; gy < kDim - 8; gy += 9) {
        for (int gx = x0; gx < kDim - 8; gx += 9) {
            if (rnd(rng, 0, 4) >= 3) continue;
            const int w = rnd(rng, 4, 6), d = rnd(rng, 4, 6);
            const int hc = rnd(rng, 2, 5);
            const int side = rnd(rng, 0, 3);
            const int doorAt = rnd(rng, 1, 2);
            if (gx + w > p.xc - 4 && gx < p.xc + p.tC + 4) continue;
            bool fits = true;
            for (int y = gy; y < gy + d && fits; ++y)
                for (int x = gx; x < gx + w && fits; ++x)
                    fits = s.solid(r + x, y, p.zPlat - 1) &&
                           !s.solid(r + x, y, p.zPlat) &&
                           !s.solid(r + x, y, p.zPlat + hc);
            if (!fits) continue;
            const int style = (gx + gy) & 3;
            for (int z = p.zPlat; z < p.zPlat + hc; ++z)
                for (int y = gy; y < gy + d; ++y)
                    for (int x = gx; x < gx + w; ++x) {
                        const bool edgeX = (x == gx || x == gx + w - 1);
                        const bool edgeY = (y == gy || y == gy + d - 1);
                        if (!edgeX && !edgeY) continue;
                        const bool corner = edgeX && edgeY;
                        CellType mat = corner ? mats().dirty_concrete
                                              : mats().slab_tan;
                        if (style == 1) {
                            mat = (z == p.zPlat && !corner) ? mats().shop_shutter
                                                            : mats().tin;
                        } else if (style == 2 && !corner) {
                            mat = mats().painted_concrete;
                        } else if (style == 3 && !corner) {
                            mat = mats().asbestos_slate;
                        }
                        s.at(r + x, y, z) = mat;
                    }
            int dx = gx, dy = gy;
            if (side == 0) { dx = gx + doorAt; dy = gy; }
            else if (side == 1) { dx = gx + doorAt; dy = gy + d - 1; }
            else if (side == 2) { dx = gx; dy = gy + doorAt; }
            else { dx = gx + w - 1; dy = gy + doorAt; }
            s.at(r + dx, dy, p.zPlat) = kCellAir;
            s.at(r + dx, dy, p.zPlat + 1) = kCellAir;
            const int winSide = (side ^ 1);
            int wx = gx, wy = gy;
            if (winSide == 0) { wx = gx + w / 2; wy = gy; }
            else if (winSide == 1) { wx = gx + w / 2; wy = gy + d - 1; }
            else if (winSide == 2) { wx = gx; wy = gy + d / 2; }
            else { wx = gx + w - 1; wy = gy + d / 2; }
            if (hc >= 2) s.at(r + wx, wy, p.zPlat + 1) = mats().glass;
            if ((style & 1) == 0 && w >= 5 && d >= 5) {
                const int bx = side < 2 ? gx : gx + w / 2;
                const int by = side < 2 ? gy + d / 2 : gy;
                s.at(r + bx, by, p.zPlat) = mats().plaster;
                s.at(r + bx, by, p.zPlat + 1) = mats().plaster;
            }
            roofs.push_back({static_cast<std::uint8_t>(wrap_macro(r + gx)),
                             static_cast<std::uint8_t>(wrap_macro(gy)),
                             static_cast<std::uint8_t>(w),
                             static_cast<std::uint8_t>(d),
                             static_cast<std::uint8_t>(p.zPlat + hc)});
        }
    }
}

void carve_labyrinth(Sculpt& s, const Plan& p, std::uint32_t& rng) {
    const int r = p.rot;
    struct WallRange { int x0, x1; };
    const WallRange walls[3] = {{2, p.tA - 2},
                                {p.tA + p.gap + 2, p.pSlit0 - 2},
                                {p.xc + 2, p.xc + p.tC - 2}};
    for (int band = 3; band + 2 <= 125; band += 6) {
        for (int w = 0; w < 3; ++w) {
            const WallRange wr = walls[w];
            for (int walk = 0; walk < 9; ++walk) {
                int x = rnd(rng, wr.x0, wr.x1 - 1);
                int y = rnd(rng, 0, kDim - 1);
                for (int seg = 0; seg < 9; ++seg) {
                    const int along = rnd(rng, 3, 8);
                    const int dir = rnd(rng, 0, 3);
                    for (int t = 0; t < along; ++t) {
                        if (dir < 2) {
                            const int nx = x + (dir == 0 ? -1 : 1);
                            if (nx < wr.x0 || nx >= wr.x1) {
                                if (rnd(rng, 0, 2) == 0) {
                                    const int fx = dir == 0 ? wr.x0 - 2
                                                            : wr.x1 + 1;
                                    for (int px = (dir == 0 ? fx : x);
                                         px <= (dir == 0 ? x : fx); ++px)
                                        for (int dz = 0; dz < 2; ++dz)
                                            for (int dy = 0; dy < 2; ++dy)
                                                s.at(r + px, y + dy,
                                                     band + dz) = kCellAir;
                                }
                                break;
                            }
                            x = nx;
                        } else {
                            y += (dir == 2 ? -1 : 1);
                        }
                        for (int dz = 0; dz < 2; ++dz)
                            for (int dy = 0; dy < 2; ++dy)
                                s.at(r + x, y + dy, band + dz) = kCellAir;
                    }
                }
            }
        }
    }
}

struct NodeInfo {
    bool pylon;
};

struct ArrivalDrift {
    int mx;
    int my;
    int ux;
    int uy;
};

bool in_any_lattice_footprint(int x, int y) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int lx = lattice_coord(lattice_axis_of(wx));
    const int ly = lattice_coord(lattice_axis_of(wy));
    const int dx = wrap_delta(lx, wx, kDim);
    const int dy = wrap_delta(ly, wy, kDim);
    return (dx >= -kFastLobbyR && dx <= kFastLobbyR) &&
           (dy >= -kFastLobbyR && dy <= kFastLobbyR);
}

void collect_exterior_air(Sculpt& s, std::vector<std::uint8_t>& extAir) {
    extAir.assign(static_cast<std::size_t>(kDim) * kDim, 0u);
    for (int y = 0; y < kDim; ++y) {
        for (int x = 0; x < kDim; ++x) {
            if (in_any_lattice_footprint(x, y)) continue;
            if (!s.solid(x, y, 3) && !s.solid(x, y, 4) && !s.solid(x, y, 5))
                extAir[static_cast<std::size_t>(y) * kDim +
                       static_cast<std::size_t>(x)] = 1u;
        }
    }
}

void carve_arrival_drifts(Sculpt& s, const std::vector<std::uint8_t>& extAir,
                          std::vector<ArrivalDrift>& drifts) {
    static constexpr int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int cy = lattice_coord(ny);
            int bestDir = -1;
            int bestDist = kDim;
            for (int dir = 0; dir < 4; ++dir) {
                const int ux = kDirs[dir][0];
                const int uy = kDirs[dir][1];
                const int ox = ux != 0 ? cx : cx + 2;
                const int oy = uy != 0 ? cy : cy + 2;
                for (int d = 3; d <= kDim - 4; ++d) {
                    const int px = wrap_macro(ox + ux * d);
                    const int py = wrap_macro(oy + uy * d);
                    if (extAir[static_cast<std::size_t>(py) * kDim +
                               static_cast<std::size_t>(px)] != 0u) {
                        if (d < bestDist) {
                            bestDist = d;
                            bestDir = dir;
                        }
                        break;
                    }
                }
            }
            if (bestDir < 0) continue;
            const int ux = kDirs[bestDir][0];
            const int uy = kDirs[bestDir][1];
            const int ox = ux != 0 ? cx : cx + 2;
            const int oy = uy != 0 ? cy : cy + 2;
            for (int d = 2; d < bestDist; ++d) {
                const int px = ox + ux * d;
                const int py = oy + uy * d;
                s.at(px, py, 3) = kCellAir;
                s.at(px, py, 4) = kCellAir;
                if (d >= 3) s.at(px, py, 5) = kCellAir;
                if (!s.solid(px, py, 2)) s.at(px, py, 2) = mats().rubber_floor;
            }
            const int mx = wrap_macro(ox + ux * bestDist);
            const int my = wrap_macro(oy + uy * bestDist);
            s.at(mx, my, 3) = kCellAir;
            s.at(mx, my, 4) = kCellAir;
            s.at(mx, my, 5) = kCellAir;
            drifts.push_back(ArrivalDrift{mx, my, ux, uy});
        }
    }
}

void sculpt_lattice(Sculpt& s, NodeInfo (&nodes)[kLatticeDim][kLatticeDim]) {
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            int solidCount = 0;
            for (int z = 0; z < kDim; ++z)
                if (s.solid(cx, cy, z)) ++solidCount;
            const bool pylon = solidCount < kDim / 2;
            nodes[ny][nx].pylon = pylon;

            if (pylon) {
                for (int z = 0; z < kDim; ++z)
                    for (int dy = -3; dy <= 3; ++dy)
                        for (int dx = -3; dx <= 3; ++dx)
                            if (!s.solid(cx + dx, cy + dy, z)) {
                                const bool outerShell =
                                    (dx == -3 || dx == 3 || dy == -3 || dy == 3);
                                const CellType shellMat =
                                    (z & 7) >= 5 ? mats().asbestos_slate
                                                 : mats().dirty_concrete;
                                s.at(cx + dx, cy + dy, z) =
                                    outerShell ? shellMat : mats().concrete;
                            }
            }
            for (int k = 0; k < 16; ++k) {
                const int zb = 8 * k + 2;
                const int lr = pylon ? 2 : kFastLobbyR;
                for (int dz = 1; dz <= 2; ++dz)
                    for (int dy = -lr; dy <= lr; ++dy)
                        for (int dx = -lr; dx <= lr; ++dx)
                            s.at(cx + dx, cy + dy, zb + dz) = kCellAir;
                for (int dy = -kFastLobbyR; dy <= kFastLobbyR; ++dy)
                    for (int dx = -kFastLobbyR; dx <= kFastLobbyR; ++dx)
                        if (!s.solid(cx + dx, cy + dy, zb))
                            s.at(cx + dx, cy + dy, zb) = mats().rubber_floor;
                if (k == 0 || ((k & 3) == 0 && fast_hub_near(cx, cy) >= 0)) {
                    for (int dy = -2; dy <= 2; ++dy)
                        for (int dx = -2; dx <= 2; ++dx) {
                            if (std::abs(dx) <= kFastShaftR &&
                                std::abs(dy) <= kFastShaftR)
                                continue;
                            if (!s.solid(cx + dx, cy + dy, zb + 3))
                                s.at(cx + dx, cy + dy, zb + 3) = mats().concrete;
                        }
                }
                if (pylon && (k & 1) == 0) {
                    for (int dx : {-3, -2, 2, 3})
                        for (int dz = 1; dz <= 2; ++dz)
                            s.at(cx + dx, cy, zb + dz) = kCellAir;
                }
                static constexpr int kPortal[4][2] = {{3, 2}, {-3, 2}, {-2, 3}, {-2, -3}};
                for (const auto& pt : kPortal) {
                    for (int dz = 1; dz <= 3; ++dz)
                        s.at(cx + pt[0], cy + pt[1], zb + dz) = kCellAir;
                    if (!s.solid(cx + pt[0], cy + pt[1], zb))
                        s.at(cx + pt[0], cy + pt[1], zb) = mats().rubber_floor;
                }
            }
            for (int z = 0; z < kDim; ++z)
                for (int dy = -kFastShaftR; dy <= kFastShaftR; ++dy)
                    for (int dx = -kFastShaftR; dx <= kFastShaftR; ++dx)
                        s.at(cx + dx, cy + dy, z) = kCellAir;
        }
    }
}

void carve_spirals_and_arteries_in_sculpt(Sculpt& s) {
    struct FlatPt { int dx, dy, dz; };
    static constexpr FlatPt kFlats[] = {
        { 4,  2, 0},
        { 4, -3, 2}, { 4, -4, 2}, { 3, -4, 2},
        {-2, -4, 4}, {-3, -4, 4}, {-4, -4, 4}, {-4, -3, 4},
        {-4,  2, 6}, {-4,  3, 6}, {-4,  4, 6}, {-3,  4, 6},
        { 2,  4, 8}, { 3,  4, 8}, { 4,  4, 8}, { 4,  3, 8},
    };
    struct Flight { int dx0, dy0, ux, uy, dz; };
    static constexpr Flight kFlights[4] = {
        { 4,  1,  0, -1, 0},
        { 2, -4, -1,  0, 2},
        {-4, -2,  0,  1, 4},
        {-2,  4,  1,  0, 6},
    };
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            for (int k = 0; k < 16; ++k) {
                const int walkZ = 8 * k + 3;
                for (const FlatPt& fp : kFlats) {
                    const int wz = walkZ + fp.dz;
                    for (int hz = 0; hz < 3; ++hz)
                        s.at(cx + fp.dx, cy + fp.dy, wz + hz) = kCellAir;
                }
                for (const Flight& fl : kFlights) {
                    const int wz = walkZ + fl.dz;
                    for (int cs = 0; cs < 4; ++cs) {
                        const int fx = cx + fl.dx0 + fl.ux * cs;
                        const int fy = cy + fl.dy0 + fl.uy * cs;
                        for (int hz = 0; hz < 4; ++hz)
                            s.at(fx, fy, wz + hz) = kCellAir;
                    }
                }
            }
        }
    }

    auto in_lobby_core = [](int x, int y) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int lx = lattice_coord(lattice_axis_of(wx));
        const int ly = lattice_coord(lattice_axis_of(wy));
        return std::abs(wrap_delta(lx, wx, kDim)) <= 2 &&
               std::abs(wrap_delta(ly, wy, kDim)) <= 2;
    };

    static constexpr int kHorizons[] = {0, 4, 8, 12};
    for (int k : kHorizons) {
        const int walkZ = 8 * k + 3;
        for (int ny = 0; ny < kLatticeDim; ++ny) {
            const int ay = lattice_coord(ny) + 2;
            for (int x = 0; x < kDim; ++x) {
                const int hLim = in_lobby_core(x, ay) ? 2 : 3;
                for (int hz = 0; hz < hLim; ++hz)
                    s.at(x, ay, walkZ + hz) = kCellAir;
            }
        }
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int ax = lattice_coord(nx) - 2;
            for (int y = 0; y < kDim; ++y) {
                const int hLim = in_lobby_core(ax, y) ? 2 : 3;
                for (int hz = 0; hz < hLim; ++hz)
                    s.at(ax, y, walkZ + hz) = kCellAir;
            }
        }
    }

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        for (int k : kHorizons) {
            const int ceilZ = 8 * k + 5;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    if (std::abs(dx) <= kFastShaftR &&
                        std::abs(dy) <= kFastShaftR)
                        continue;
                    if (!s.solid(hx + dx, hy + dy, ceilZ))
                        s.at(hx + dx, hy + dy, ceilZ) = mats().concrete;
                }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            for (int z = 0; z < kDim; ++z)
                for (int dy = -kFastShaftR; dy <= kFastShaftR; ++dy)
                    for (int dx = -kFastShaftR; dx <= kFastShaftR; ++dx)
                        s.at(cx + dx, cy + dy, z) = kCellAir;
        }
    }
}

void sculpt_hermetic_posts(Sculpt& s) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        for (int k : kHermPostHorizons) {
            const int walkZ = 8 * k + 3;
            const int floorZ = walkZ - 1;
            const int ceilZ = walkZ + 2;
            for (int dy = kHermPostDy0; dy <= kHermPostDy1; ++dy) {
                const bool edgeY = (dy == kHermPostDy0 || dy == kHermPostDy1);
                for (int dx = kHermPostDx0; dx <= kHermPostDx1; ++dx) {
                    const bool edgeX = (dx == kHermPostDx0 || dx == kHermPostDx1);
                    const bool wall = edgeX || edgeY;
                    const bool corner = edgeX && edgeY;
                    const bool door = (dx == kHermPostDoorDx && dy == kHermPostDy1);
                    const int px = hx + dx;
                    const int py = hy + dy;
                    s.at(px, py, floorZ) =
                        wall ? mats().dirty_concrete : mats().rubber_floor;
                    s.at(px, py, ceilZ) =
                        wall ? mats().dirty_concrete : mats().concrete;
                    for (int dz = 0; dz < 2; ++dz) {
                        if (!wall || door) {
                            s.at(px, py, walkZ + dz) = kCellAir;
                        } else if (corner) {
                            s.at(px, py, walkZ + dz) = mats().dirty_concrete;
                        } else {
                            s.at(px, py, walkZ + dz) =
                                dz == 0 ? mats().concrete : mats().painted_concrete;
                        }
                    }
                }
            }
        }
    }
}

void stamp_hermetic_post_shells(MacroGrid& g, SubField<CellType>& sm) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        for (int k : kHermPostHorizons) {
            const int walkZ = 8 * k + 3;
            const int floorZ = walkZ - 1;
            const int ceilZ = walkZ + 2;
            for (int dy = kHermPostDy0; dy <= kHermPostDy1; ++dy) {
                const bool edgeY = (dy == kHermPostDy0 || dy == kHermPostDy1);
                for (int dx = kHermPostDx0; dx <= kHermPostDx1; ++dx) {
                    const bool edgeX = (dx == kHermPostDx0 || dx == kHermPostDx1);
                    const bool wall = edgeX || edgeY;
                    const bool corner = edgeX && edgeY;
                    const bool door = (dx == kHermPostDoorDx && dy == kHermPostDy1);
                    const int px = hx + dx;
                    const int py = hy + dy;
                    put_cell(g, sm, px, py, floorZ,
                             wall ? mats().dirty_concrete : mats().rubber_floor);
                    put_cell(g, sm, px, py, ceilZ,
                             wall ? mats().dirty_concrete : mats().concrete);
                    for (int dz = 0; dz < 2; ++dz) {
                        if (!wall || door) {
                            put_cell(g, sm, px, py, walkZ + dz, kCellAir);
                        } else if (corner) {
                            put_cell(g, sm, px, py, walkZ + dz,
                                     mats().dirty_concrete);
                        } else {
                            put_cell(g, sm, px, py, walkZ + dz,
                                     dz == 0 ? mats().concrete
                                             : mats().painted_concrete);
                        }
                    }
                }
            }
            const int extY = hy + kHermPostDy1 + 1;
            for (int dx = kHermPostDoorDx - 1; dx <= kHermPostDoorDx + 1; ++dx) {
                const int px = hx + dx;
                put_cell(g, sm, px, extY, walkZ, kCellAir);
                put_cell(g, sm, px, extY, walkZ + 1, kCellAir);
                if (g.mask(wrap_macro(px), wrap_macro(extY), floorZ).empty())
                    put_bits(g, sm, px, extY, floorZ, 7, kAllBits, mats().tread);
            }
        }
    }
}

void stamp_sculpt(MacroGrid& g, SubField<CellType>& sm, Sculpt& s) {
    sm.clear();
    for (int z = 0; z < kDim; ++z)
        for (int y = 0; y < kDim; ++y)
            for (int x = 0; x < kDim; ++x) {
                put_cell(g, sm, x, y, z, kCellAir);
                const CellType v = s.at(x, y, z);
                if (v != kCellAir) put_cell(g, sm, x, y, z, v);
            }
}

void stamp_deck_row(MacroGrid& g, SubField<CellType>& sm, int x0, int x1,
                    int y, int rows, int walkZ, CellType mat,
                    std::uint64_t bits, int skipX) {
    for (int row = 0; row < rows; ++row)
        for (int x = x0; x < x1; ++x) {
            if (x == skipX) continue;
            put_bits(g, sm, x, y + row, walkZ - 1, 7, bits, mat);
        }
}

struct BlBridgeSpan {
    int deck;
    int y;
    int x0;
    int x1;
    bool side;
    bool forced;
};

bool bl_gap_side(const Plan& p, int x0, int x1) {
    return x0 < p.tA + p.gap && x1 > p.tA;
}

bool bl_span_reroute(const std::vector<BlBridgeSpan>& spans,
                     const Plan& p, int idx) {
    const BlBridgeSpan& a = spans[static_cast<std::size_t>(idx)];
    for (int j = 0; j < static_cast<int>(spans.size()); ++j) {
        if (j == idx) continue;
        const BlBridgeSpan& b = spans[static_cast<std::size_t>(j)];
        if (b.deck == a.deck || !b.side) continue;
        if (std::abs(p.deckZ[b.deck] - p.deckZ[a.deck]) > 24) continue;
        if (std::abs(b.y - a.y) > 2) continue;
        if (b.x0 < a.x1 && a.x0 < b.x1) return true;
    }
    return false;
}

void stamp_bridges(MacroGrid& g, SubField<CellType>& sm, Sculpt& s,
                   const Plan& p, std::uint32_t& rng, std::uint32_t seed,
                   std::vector<BlBridgeSpan>& spans) {
    const int r = p.rot;
    for (int i = 0; i < p.nDecks; ++i) {
        const int z = p.deckZ[i];
        if (z < 2 || z > kDim - 3) continue;
        for (int y = rnd(rng, 0, 9); y < kDim - 1; y += rnd(rng, 11, 17)) {
            if (rnd(rng, 0, 2) == 0) continue;
            int x = 1;
            while (x < kDim) {
                if (!s.solid(r + x - 1, y, z - 1)) { ++x; continue; }
                int b = x;
                bool clear = true;
                while (b < kDim && !s.solid(r + b, y, z - 1)) {
                    for (int dz = -1; dz <= 2 && clear; ++dz)
                        clear = !s.solid(r + b, y, z + dz) &&
                                !s.solid(r + b, y + 1, z + dz);
                    if (!clear) break;
                    ++b;
                }
                if (!clear || b >= kDim) { x = b + 1; continue; }
                const int len = b - x;
                if (len >= 3 && len <= 44 && rnd(rng, 0, 2) != 0) {
                    spans.push_back(BlBridgeSpan{i, y, x, b,
                                                 bl_gap_side(p, x, b), false});
                }
                x = b + 1;
            }
        }
    }

    std::uint32_t crng = hash_u32(seed ^ 0xB10D3C01u);
    const int nCollapses = 1 + static_cast<int>(crng % 2u);
    int collapsed = 0;
    for (int i = 0;
         i < static_cast<int>(spans.size()) && collapsed < nCollapses; ++i) {
        BlBridgeSpan& sp = spans[static_cast<std::size_t>(i)];
        if (!sp.side || sp.x1 - sp.x0 < 10 || sp.forced) continue;
        bool deckTaken = false;
        for (const BlBridgeSpan& o : spans)
            if (o.forced && o.deck == sp.deck) deckTaken = true;
        if (deckTaken) continue;
        if (!bl_span_reroute(spans, p, i)) continue;
        sp.forced = true;
        ++collapsed;
    }

    for (int idx = 0; idx < static_cast<int>(spans.size()); ++idx) {
        const BlBridgeSpan& sp = spans[static_cast<std::size_t>(idx)];
        const int z = p.deckZ[sp.deck];
        const bool rubberDeck = ((sp.deck + sp.y) & 1) != 0;
        const bool canBreak = !sp.side || bl_span_reroute(spans, p, idx);
        const bool broken = sp.forced ||
                            (sp.x1 - sp.x0 >= 8 && canBreak &&
                             rnd(rng, 0, 3) == 0);
        if (!broken) {
            stamp_deck_row(g, sm, r + sp.x0, r + sp.x1, sp.y, 2, z,
                           rubberDeck ? mats().rubber_floor : mats().tread,
                           rubberDeck ? kAllBits : kGrateBars, -9999);
            for (int x = r + sp.x0; x < r + sp.x1; ++x) {
                if ((x & 3) == 0) {
                    put_bits(g, sm, x, sp.y, z - 1, 6, kThinX34, mats().rust);
                    put_bits(g, sm, x, sp.y + 1, z - 1, 6, kThinX34, mats().rust);
                }
            }
            if (sp.x1 - sp.x0 >= 10) {
                const int midX = r + sp.x0 + (sp.x1 - sp.x0) / 2;
                const int pocketY = wrap_macro(sp.y - 1);
                if (!in_any_lattice_footprint(midX, pocketY) &&
                    !in_any_lattice_footprint(midX + 1, pocketY) &&
                    !s.solid(midX, pocketY, z) &&
                    !s.solid(midX + 1, pocketY, z) &&
                    !s.solid(midX, pocketY, z + 1) &&
                    !s.solid(midX + 1, pocketY, z + 1)) {
                    for (int px = midX; px <= midX + 1; ++px) {
                        put_bits(g, sm, px, pocketY, z - 1, 6, kAllBits,
                                 mats().rust);
                        put_bits(g, sm, px, pocketY, z - 1, 7, kAllBits,
                                 mats().tread);
                        for (int wz = 0; wz < 4; ++wz)
                            put_bits(g, sm, px, pocketY, z, wz, kEdgeY0,
                                     wz == 3 ? mats().pipe_metal : mats().rust);
                    }
                }
                const int mouthA = wrap_macro(r + sp.x0 + 1);
                const int mouthB = wrap_macro(r + sp.x1 - 2);
                for (int mx : {mouthA, mouthB}) {
                    if (!in_any_lattice_footprint(mx, sp.y) &&
                        g.mask(mx, sp.y, z).empty()) {
                        put_bits(g, sm, mx, sp.y, z, 0,
                                 0x0042240000244200ull, mats().rubble_glass);
                    }
                }
            }
            continue;
        }
        const int mid = sp.forced ? r + p.tA + p.gap / 2 : r + sp.x0 + (sp.x1 - sp.x0) / 2;
        const int bx = mid >= r + sp.x0 + 2 && mid < r + sp.x1 - 1
                           ? mid : r + sp.x0 + (sp.x1 - sp.x0) / 2;
        stamp_deck_row(g, sm, r + sp.x0, r + sp.x1, sp.y, 2, z,
                       rubberDeck ? mats().rubber_floor : mats().tread,
                       rubberDeck ? kAllBits : kGrateBars, bx);
        const CellType tooth = sp.forced ? mats().rubble_concrete : mats().rubble;
        for (int row = 0; row < 2; ++row) {
            put_bits(g, sm, bx - 1, sp.y + row, z - 1, 7,
                     0x8080808080808080ull, tooth);
            put_bits(g, sm, bx + 1, sp.y + row, z - 1, 7,
                     0x0101010101010101ull, tooth);
        }
    }
}

void stamp_buttress_ribs(MacroGrid& g, SubField<CellType>& sm, const Plan& p) {
    const int r = p.rot;
    static constexpr int kButtYOff[4] = {0, 32, 64, 96};
    static constexpr int kButtZ0[4] = {10, 40, 70, 96};
    for (int bi = 0; bi < 4; ++bi) {
        const int y0 = pick_clear_y(p.yc1 + kButtYOff[bi] + 10, 6);
        const int z0 = kButtZ0[bi];
        const bool rising = (bi & 1) == 0;
        for (int step = 0; step < p.gap + 2; ++step) {
            const int x = r + p.tA - 1 + step;
            const int dz = (step * 3) / 4;
            const int z = wrap_macro(rising ? (z0 + dz) : (z0 + 12 - dz));
            for (int dy = 0; dy < 4; ++dy) {
                const int y = wrap_macro(y0 + dy);
                if (dy != 0 && dy != 3) continue;
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, x, y, z, wz, kThinX01,
                             wz < 2 ? mats().tread : mats().concrete);
                put_bits(g, sm, x, y, wrap_macro(z - 2), 0, kThinX34,
                         mats().dirty_concrete);
                if ((step & 3) == 1)
                    put_bits(g, sm, x, y, wrap_macro(z - 2), 1, kThinX34,
                             mats().tin);
            }
        }
    }
}

void stamp_deck_ascents(MacroGrid& g, SubField<CellType>& sm, Sculpt& s,
                        const Plan& p,
                        const std::vector<BlBridgeSpan>& spans) {
    static constexpr int kArteryZ[4] = {3, 35, 67, 99};
    const int r = p.rot;
    for (const BlBridgeSpan& sp : spans) {
        if (!sp.side || sp.x1 - sp.x0 < 6) continue;
        const int z = p.deckZ[sp.deck];
        int targetZ = 0;
        int bestRise = 13;
        for (const int az : kArteryZ) {
            const int rise = az - z;
            if (rise > 0 && rise < bestRise) {
                bestRise = rise;
                targetZ = az;
            }
        }
        if (targetZ == 0) continue;
        int bestAy = 0;
        int bestDy = kDim;
        for (int ny = 0; ny < kLatticeDim; ++ny) {
            const int ay = lattice_coord(ny) + 2;
            const int dy = wrap_delta(sp.y, ay, kDim);
            if (std::abs(dy) < bestDy) {
                bestDy = std::abs(dy);
                bestAy = ay;
            }
        }
        if (bestDy > 20) continue;
        const int dyv = wrap_delta(sp.y, bestAy, kDim);
        const int steps = std::max(bestRise, std::abs(dyv));
        if (steps < 2) continue;
        const int x0 = wrap_macro(r + ((sp.deck & 1) != 0 ? sp.x1 - 1 : sp.x0));
        bool clear = true;
        for (int t = 1; t <= steps && clear; ++t) {
            const int yy = wrap_macro(sp.y + (dyv * t) / steps);
            const int zz = wrap_macro(z + (bestRise * t) / steps);
            for (int hz = 0; hz < 3 && clear; ++hz)
                clear = !s.solid(x0, yy, zz + hz);
        }
        if (!clear) continue;
        const bool wide = (sp.deck & 1) == 0;
        for (int t = 1; t <= steps; ++t) {
            const int yy = wrap_macro(sp.y + (dyv * t) / steps);
            const int zz = wrap_macro(z + (bestRise * t) / steps);
            for (int row = 0; row < (wide ? 2 : 1); ++row) {
                put_bits(g, sm, x0, yy + row, wrap_macro(zz - 1), 6, kAllBits,
                         mats().dirty_concrete);
                put_bits(g, sm, x0, yy + row, wrap_macro(zz - 1), 7, kAllBits,
                         mats().tread);
            }
        }
    }
}

void stamp_cranes_and_hanging_cages(MacroGrid& g, SubField<CellType>& sm,
                                    Sculpt& s, const Plan& p) {
    const int r = p.rot;
    const CellType pipe = mats().pipe_metal;
    const CellType rust = mats().rust;
    const CellType tin = mats().tin;
    const CellType tread = mats().tread;
    const CellType glass = mats().glass;
    const CellType rub = mats().rubber;

    static constexpr int kCraneZ[4] = {16, 40, 68, 96};
    for (int ci = 0; ci < 4; ++ci) {
        const int cy = pick_clear_y(p.yc1 + ci * 32 + 22, 7);
        const int boomZ = kCraneZ[ci];
        const int cxMid = r + p.tA + p.gap / 2;
        if (in_any_lattice_footprint(cxMid, cy)) continue;

        for (int x = r + p.tA - 1; x <= r + p.tA + p.gap - 2; ++x) {
            put_bits(g, sm, x, cy, boomZ, 6, kBracketBeamY, rust);
            put_bits(g, sm, x, cy, boomZ, 7, kBracketBeamY, pipe);
            put_bits(g, sm, x, cy + 1, boomZ, 7, kBracketBeamY, pipe);
            if ((x & 1) == 0)
                put_bits(g, sm, x, cy, boomZ, 5, kBracketBeamY,
                         mats().tin);
        }

        const int cageZ0 = boomZ - 7;
        for (int z = cageZ0 + 4; z < boomZ; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, cxMid - 1, cy - 1, z, wz, kCable2x2, pipe);
                put_bits(g, sm, cxMid + 1, cy - 1, z, wz, kCable2x2, pipe);
                put_bits(g, sm, cxMid - 1, cy + 2, z, wz, kCable2x2, pipe);
                put_bits(g, sm, cxMid + 1, cy + 2, z, wz, kCable2x2, pipe);
            }
        }
        for (int dy = -1; dy <= 2; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int px = cxMid + dx;
                const int py = cy + dy;
                if (s.solid(px, py, cageZ0)) continue;
                put_bits(g, sm, px, py, cageZ0, 6, kAllBits, rust);
                put_bits(g, sm, px, py, cageZ0, 7, kAllBits, tread);
                put_bits(g, sm, px, py, cageZ0 + 3, 6, kAllBits, tin);
                put_bits(g, sm, px, py, cageZ0 + 3, 7, kAllBits, tin);
            }
        }
        if (!s.solid(cxMid - 2, cy, cageZ0 + 1) &&
            !in_any_lattice_footprint(cxMid - 2, cy)) {
            for (int wz = 0; wz < 5; ++wz)
                put_bits(g, sm, cxMid - 2, cy, cageZ0 + 1, wz, kEdgeX7,
                         wz == 4 ? pipe : rust);
        }
        for (int dy = 0; dy <= 1; ++dy) {
            if (!s.solid(cxMid + 2, cy + dy, cageZ0 + 1) &&
                !in_any_lattice_footprint(cxMid + 2, cy + dy)) {
                for (int wz = 0; wz < 5; ++wz)
                    put_bits(g, sm, cxMid + 2, cy + dy, cageZ0 + 1, wz, kEdgeX0,
                             wz == 4 ? pipe : rust);
            }
        }

        const int tankX = r + p.tA + 2;
        const int tankY = wrap_macro(cy + 4);
        const int tankZ0 = boomZ - 5;
        bool tankFits = true;
        for (int dy = 0; dy < 3 && tankFits; ++dy) {
            for (int dx = 0; dx < 3 && tankFits; ++dx) {
                const int px = tankX + dx;
                const int py = tankY + dy;
                if (in_any_lattice_footprint(px, py)) tankFits = false;
                for (int dz = 0; dz < 3 && tankFits; ++dz) {
                    if (s.solid(px, py, tankZ0 + dz)) tankFits = false;
                }
            }
        }
        if (tankFits) {
            for (int z = tankZ0 + 3; z < boomZ; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, tankX, tankY, z, wz, kCable2x2, pipe);
                    put_bits(g, sm, tankX + 2, tankY + 2, z, wz, kCable2x2, pipe);
                }
            }
            for (int dy = 0; dy < 3; ++dy) {
                for (int dx = 0; dx < 3; ++dx) {
                    const int px = tankX + dx;
                    const int py = tankY + dy;
                    const bool center = (dx == 1 && dy == 1);
                    const CellType botMat = center ? glass : rub;
                    put_bits(g, sm, px, py, tankZ0, 0, kAllBits, botMat);
                    put_bits(g, sm, px, py, tankZ0, 1, kAllBits, botMat);
                    const bool rim = (dx == 0 || dx == 2 || dy == 0 || dy == 2);
                    if (rim) {
                        for (int dz = 0; dz < 3; ++dz) {
                            const CellType wm = dz == 2 ? rub : glass;
                            const int wzHi = dz == 2 ? 2 : kSubDim;
                            for (int wz = (dz == 0 ? 2 : 0); wz < wzHi; ++wz)
                                put_bits(g, sm, px, py, tankZ0 + dz, wz,
                                         kAllBits, wm);
                        }
                    }
                }
            }
        }

        const int btY = pick_clear_y(p.yc1 + ci * 32 + 10, 6);
        const int btX = r + p.tA + p.gap - 5;
        const int btZ0 = boomZ - 6;
        bool btFits = (p.gap >= 10) && (btZ0 >= 6);
        for (int dy = 0; dy < 3 && btFits; ++dy) {
            for (int dx = 0; dx < 3 && btFits; ++dx) {
                const int px = btX + dx;
                const int py = wrap_macro(btY + dy);
                if (in_any_lattice_footprint(px, py)) btFits = false;
                for (int dz = 0; dz < 3 && btFits; ++dz) {
                    if (s.solid(px, py, btZ0 + dz)) btFits = false;
                }
            }
        }
        if (btFits) {
            for (int z = btZ0 + 3; z < boomZ; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, btX, wrap_macro(btY), z, wz, kCable2x2,
                             pipe);
                    put_bits(g, sm, btX + 2, wrap_macro(btY + 2), z, wz,
                             kCable2x2, pipe);
                }
            }
            for (int dy = 0; dy < 3; ++dy) {
                for (int dx = 0; dx < 3; ++dx) {
                    const int px = btX + dx;
                    const int py = wrap_macro(btY + dy);
                    const bool center = (dx == 1 && dy == 1);
                    const bool rim = (dx == 0 || dx == 2 || dy == 0 || dy == 2);
                    const CellType botMat = center ? glass : rub;
                    put_bits(g, sm, px, py, btZ0, 0, kAllBits, botMat);
                    put_bits(g, sm, px, py, btZ0, 1, kAllBits, botMat);
                    if (rim) {
                        for (int dz = 0; dz < 3; ++dz) {
                            const CellType wm = dz == 2 ? rub : glass;
                            const int wzHi = dz == 2 ? 2 : kSubDim;
                            for (int wz = (dz == 0 ? 2 : 0); wz < wzHi; ++wz)
                                put_bits(g, sm, px, py, btZ0 + dz, wz,
                                         kAllBits, wm);
                        }
                    }
                }
            }
        }
    }
}

void stamp_crane_artery_beams(MacroGrid& g, SubField<CellType>& sm, Sculpt& s,
                              const Plan& p) {
    static constexpr int kArteryZ[4] = {3, 35, 67, 99};
    static constexpr int kCraneZ[4] = {16, 40, 68, 96};
    for (int ci = 0; ci < 4; ++ci) {
        const int cy = pick_clear_y(p.yc1 + ci * 32 + 22, 7);
        const int cageZ0 = kCraneZ[ci] - 7;
        const int cxMid = wrap_macro(p.rot + p.tA + p.gap / 2);
        if (in_any_lattice_footprint(cxMid, cy)) continue;
        int targetZ = 0;
        int bestRise = 13;
        for (const int az : kArteryZ) {
            const int rise = az - cageZ0;
            if (rise > 0 && rise < bestRise) {
                bestRise = rise;
                targetZ = az;
            }
        }
        if (targetZ == 0) continue;
        int bestAy = 0;
        int bestDy = kDim;
        for (int ny = 0; ny < kLatticeDim; ++ny) {
            const int ay = lattice_coord(ny) + 2;
            const int dy = wrap_delta(cy, ay, kDim);
            if (std::abs(dy) < bestDy) {
                bestDy = std::abs(dy);
                bestAy = ay;
            }
        }
        if (bestDy > 20 || in_any_lattice_footprint(cxMid, bestAy)) continue;
        const int dyv = wrap_delta(cy, bestAy, kDim);
        const int steps = std::max(bestRise, std::abs(dyv));
        if (steps < 2) continue;
        bool clear = true;
        for (int t = 1; t <= steps && clear; ++t) {
            const int yy = wrap_macro(cy + (dyv * t) / steps);
            const int zz = wrap_macro(cageZ0 + (bestRise * t) / steps);
            for (int hz = 0; hz < 3 && clear; ++hz)
                clear = !s.solid(cxMid, yy, zz + hz) &&
                        !s.solid(cxMid + 1, yy, zz + hz);
        }
        if (!clear) continue;
        for (int t = 1; t <= steps; ++t) {
            const int yy = wrap_macro(cy + (dyv * t) / steps);
            const int zz = wrap_macro(cageZ0 + (bestRise * t) / steps);
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, cxMid + dx, yy, wrap_macro(zz - 1), 6, kAllBits,
                         mats().dirty_concrete);
                put_bits(g, sm, cxMid + dx, yy, wrap_macro(zz - 1), 7, kAllBits,
                         mats().tread);
            }
            put_bits(g, sm, cxMid, yy, wrap_macro(zz - 1), 0, kThinX34,
                     mats().pipe_metal);
        }
    }
}

void stamp_pylon_slits_and_grates(World& world, MacroGrid& g,
                                  SubField<CellType>& sm,
                                  const NodeInfo (&nodes)[kLatticeDim][kLatticeDim]) {
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            if (!nodes[ny][nx].pylon) continue;
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            for (int k = 0; k < 16; k += 4) {
                const int walkZ = 8 * k + 3;
                for (int z = walkZ; z <= walkZ + 1; ++z) {
                    for (int wz = 2; wz <= 5; ++wz) {
                        for (int sy = 3; sy <= 4; ++sy) {
                            put_atom(world, cx + 3, cy, z, 4, sy, wz, kCellAir);
                            put_atom(world, cx - 3, cy, z, 3, sy, wz, kCellAir);
                            put_atom(world, cx, cy + 3, z, 3, 4, wz, kCellAir);
                            put_atom(world, cx, cy - 3, z, 3, 4, wz, kCellAir);
                        }
                    }
                }
                put_bits(g, sm, cx + 2, cy, walkZ - 1, 7, kGrateBars,
                         mats().tread);
                put_bits(g, sm, cx - 2, cy, walkZ - 1, 7, kGrateBars,
                         mats().tread);
            }
        }
    }
}

void stamp_secret_barriers(World& world, MacroGrid& g, SubField<CellType>& sm,
                           const Plan& p) {
    const int r = p.rot;
    const CellType brick = mats().brick;
    const CellType plaster = mats().plaster;
    const CellType tread = mats().tread;
    const CellType rust = mats().rust;
    const CellType tin = mats().tin;

    const int sx = r + p.tA - 1;
    for (int dy = 1; dy <= 2; ++dy) {
        const int y = p.secretS1Y + dy;
        for (int z = 3; z <= 5; ++z) {
            if (z == 5 && dy == 1) {
                for (int wz = 0; wz < 4; ++wz)
                    put_bits(g, sm, sx, y, z, wz, kThinX34, plaster);
                for (int wz = 4; wz <= 6; ++wz)
                    put_bits(g, sm, sx, y, z, wz, kVentX, tread);
                put_bits(g, sm, sx, y, z, 7, kThinX34, brick);
            } else if (z == 4 && dy == 1) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, sx, y, z, wz, kThinX34,
                             (wz == 2 || wz == 3) ? mats().glass : plaster);
            } else {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, sx, y, z, wz, kThinX34,
                             dy == 1 ? plaster : brick);
            }
        }
    }
    for (int wz = 0; wz < 3; ++wz) {
        put_bits(g, sm, r + p.tA, p.secretS1Y + 2, 3, wz,
                 0x0000000000000003ull, mats().pipe_metal);
    }
    put_bits(g, sm, r + p.tA, p.secretS1Y + 1, 5, 6, kEdgeX0, mats().pipe_metal);
    put_bits(g, sm, r + p.tA, p.secretS1Y + 2, 5, 6, kEdgeX0, mats().pipe_metal);

    const int s2x = r + p.tA + p.gap + 1;
    for (int dy = 0; dy < 2; ++dy) {
        const int y = p.secretS2Y + dy;
        put_bits(g, sm, r + p.tA + p.gap, y, 2, 7, kAllBits, mats().rubber);
        put_bits(g, sm, s2x + 1, y, 2, 7, kAllBits, mats().rubber);
        for (int z = 3; z <= 5; ++z) {
            const CellType m = ((dy + z) & 1) == 0 ? rust : tin;
            for (int wz = 0; wz < kSubDim; ++wz) {
                const bool slit = (z == 5 && dy == 0 && wz >= 2 && wz <= 4);
                put_bits(g, sm, s2x, y, z, wz, kThinX01,
                         slit ? mats().glass : m);
            }
        }
    }
    put_bits(g, sm, r + p.tA + p.gap - 1, p.secretS2Y, 2, 7, kEdgeX7,
             mats().rubber);
    for (int wz = 0; wz < 4; ++wz) {
        put_bits(g, sm, r + p.tA + p.gap - 1, p.secretS2Y, 3, wz, kEdgeX7,
                 wz == 3 ? mats().pipe_metal : mats().rubber);
    }
    put_bits(g, sm, r + p.tA + p.gap, p.secretS2Y, 5, 6, kEdgeX0,
             mats().pipe_metal);
    put_bits(g, sm, r + p.tA + p.gap, p.secretS2Y + 1, 5, 6, kEdgeX0,
             mats().pipe_metal);

    put_bits(g, sm, r + p.tA, p.secretS1Y + 1, 3, 0, 0x0024420000244200ull,
             mats().rubble_glass);
    if (!in_any_lattice_footprint(wrap_macro(r + p.tA + 1),
                                  wrap_macro(p.secretS1Y + 2))) {
        put_bits(g, sm, r + p.tA + 1, p.secretS1Y + 2, 3, 0,
                 0x00000000000000FFull, mats().pipe_metal);
    }
    if (!in_any_lattice_footprint(wrap_macro(r + p.tA + p.gap),
                                  wrap_macro(p.secretS2Y + 1))) {
        put_bits(g, sm, r + p.tA + p.gap, p.secretS2Y + 1, 3, 0,
                 0x0042240000244200ull, mats().rubble_glass);
    }

    static constexpr int kCraneZ[4] = {16, 40, 68, 96};
    for (int ci = 0; ci < 4; ++ci) {
        const int cy = pick_clear_y(p.yc1 + ci * 32 + 22, 7);
        const int boomZ = kCraneZ[ci];
        for (int s = 0; s < 32; ++s) {
            put_atom(world, r + p.tA, cy, boomZ, s, 4, 32 - s, mats().pipe_metal);
            put_atom(world, r + p.tA, cy, boomZ, s, 3, 31 - s, rust);
        }
    }
}

void stamp_catwalks(MacroGrid& g, SubField<CellType>& sm, Sculpt& s,
                    const NodeInfo (&nodes)[kLatticeDim][kLatticeDim]) {
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            if (!nodes[ny][nx].pylon) continue;
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            for (int k = 0; k < 16; k += 2) {
                const int z = 8 * k + 3;
                for (int dir : {-1, 1}) {
                    int reach = 0;
                    for (int d = 4; d <= 40; ++d) {
                        if (s.solid(cx + dir * d, cy, z - 1)) { reach = d; break; }
                        if (s.solid(cx + dir * d, cy, z) ||
                            s.solid(cx + dir * d, cy, z + 1))
                            break;
                    }
                    if (reach == 0) continue;
                    const int x0 = dir > 0 ? cx + 4 : cx - reach + 1;
                    const int x1 = dir > 0 ? cx + reach : cx - 3;
                    const bool rubberDeck = ((nx + ny + k / 2) & 1) != 0;
                    stamp_deck_row(g, sm, x0, x1, cy, 1, z,
                                   rubberDeck ? mats().rubber_floor
                                              : mats().tread,
                                   rubberDeck ? kAllBits : kGrateBars, -9999);
                    if (x1 - x0 >= 8) {
                        const int midX = (x0 + x1) / 2;
                        const int bayY = wrap_macro(cy + 1);
                        if (!in_any_lattice_footprint(midX, bayY) &&
                            !in_any_lattice_footprint(midX + 1, bayY) &&
                            !s.solid(midX, bayY, z) &&
                            !s.solid(midX + 1, bayY, z) &&
                            !s.solid(midX, bayY, z + 1) &&
                            !s.solid(midX + 1, bayY, z + 1)) {
                            for (int px = midX; px <= midX + 1; ++px) {
                                put_bits(g, sm, px, bayY, z - 1, 6, kAllBits,
                                         mats().rust);
                                put_bits(g, sm, px, bayY, z - 1, 7, kAllBits,
                                         mats().tread);
                                for (int wz = 0; wz < 4; ++wz)
                                    put_bits(g, sm, px, bayY, z, wz, kEdgeY7,
                                             wz == 3 ? mats().pipe_metal
                                                     : mats().rust);
                            }
                        }
                    }
                }
            }
        }
    }
}

void stamp_abyss_perches(MacroGrid& g, SubField<CellType>& sm, Sculpt& s,
                         const Plan& p) {
    static constexpr int kPerchHorizons[4] = {0, 4, 8, 12};
    const int faceX = wrap_macro(p.rot + p.tA);
    for (int pi = 0; pi < 4; ++pi) {
        const int walkZ = 8 * kPerchHorizons[pi] + 3;
        const int fz = wrap_macro(walkZ - 1);
        const int ny = pi % kLatticeDim;
        const int ay = lattice_coord(ny) + 2;
        const int dirY = (pi & 1) == 0 ? 1 : -1;
        bool ok = true;
        for (int step = 1; step <= 9 && ok; ++step) {
            const int py = wrap_macro(ay + dirY * step);
            if (in_any_lattice_footprint(faceX, py)) ok = false;
            for (int hz = 0; hz < 3 && ok; ++hz)
                if (s.solid(faceX, py, wrap_macro(walkZ + hz))) ok = false;
        }
        const int endY = wrap_macro(ay + dirY * 8);
        const int endY2 = wrap_macro(ay + dirY * 9);
        if (!ok || in_any_lattice_footprint(wrap_macro(faceX + 1), endY) ||
            in_any_lattice_footprint(wrap_macro(faceX + 1), endY2))
            continue;
        for (int dy : {endY, endY2}) {
            for (int hz = 0; hz < 3 && ok; ++hz)
                if (s.solid(wrap_macro(faceX + 1), dy, wrap_macro(walkZ + hz)))
                    ok = false;
        }
        if (!ok) continue;
        for (int step = 1; step <= 7; ++step) {
            const int py = wrap_macro(ay + dirY * step);
            put_bits(g, sm, faceX, py, fz, 7, kGrateBars, mats().tread);
        }
        for (int dy : {endY, endY2}) {
            for (int dx = 0; dx <= 1; ++dx) {
                const int px = wrap_macro(faceX + dx);
                put_bits(g, sm, px, dy, fz, 6, kAllBits, mats().rust);
                put_bits(g, sm, px, dy, fz, 7, kAllBits, mats().tread);
            }
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, wrap_macro(faceX + 1), dy, walkZ, wz, kEdgeX7,
                         wz == 3 ? mats().pipe_metal : mats().rust);
            put_bits(g, sm, wrap_macro(faceX + 1), dy, walkZ, 4, kEdgeX7,
                     mats().tin);
        }
    }
}

void stamp_serpentine(World& world, MacroGrid& g, SubField<CellType>& sm,
                      int cx0, int y0, int zTop, int zBot) {
    zTop -= (zTop - zBot) % 3;
    const int legs = (zTop - zBot) / 3;
    for (int l = 0; l <= legs; ++l) {
        const int lvl = zTop - 3 * l;
        const bool lowSide = (l % 2) == 0;
        const int ly = lowSide ? y0 : y0 + 8;
        for (int row = 0; row < 2; ++row) {
            put_bits(g, sm, cx0, ly + row, lvl - 1, 6, kAllBits,
                     mats().dirty_concrete);
            put_bits(g, sm, cx0, ly + row, lvl - 1, 7, kAllBits,
                     mats().rubber_floor);
            put_bits(g, sm, cx0 + 1, ly + row, lvl - 1, 6, kAllBits,
                     mats().dirty_concrete);
            put_bits(g, sm, cx0 + 1, ly + row, lvl - 1, 7, kAllBits,
                     mats().rubber_floor);
        }
        if (l == legs) break;
        const int baseZ = lvl - 3;
        const int lane = (l & 1) * 8;
        for (int i = 1; i <= 24; ++i) {
            for (int pair = 0; pair < 2; ++pair) {
                const int sy = lowSide ? 16 + 2 * (24 - i) + pair
                                       : 16 + 2 * (i - 1) + pair;
                for (int SX = lane; SX < lane + 8; ++SX)
                    for (int L = i > 1 ? i - 2 : 0; L < i; ++L)
                        put_atom(world, cx0, y0, baseZ, SX, sy, L,
                                 mats().dirty_concrete);
            }
        }
    }
}

void stamp_cornice(MacroGrid& g, SubField<CellType>& sm, int faceAirX, int y0,
                   int len, int walkZ) {
    for (int y = y0; y < y0 + len; ++y) {
        put_bits(g, sm, faceAirX, y, walkZ - 1, 6, kAllBits,
                 mats().dirty_concrete);
        put_bits(g, sm, faceAirX, y, walkZ - 1, 7, kAllBits,
                 mats().dirty_concrete);
    }
}

int strip_y(std::uint32_t& rng) {
    return lattice_coord(rnd(rng, 0, kLatticeDim - 1)) + 7 + rnd(rng, 0, 15);
}

void stamp_faces(World& world, MacroGrid& g, SubField<CellType>& sm,
                 const Plan& p, std::uint32_t& rng) {
    const int r = p.rot;
    for (int i = 0; i < 2; ++i)
        stamp_serpentine(world, g, sm, r + p.tA, strip_y(rng), 123, 3);
    stamp_serpentine(world, g, sm, r + p.tA + p.gap - 2, strip_y(rng), 123, 3);
    stamp_serpentine(world, g, sm, r - 2, strip_y(rng), 123, p.zPlat);
    stamp_serpentine(world, g, sm, r + p.xc - 2, strip_y(rng), 123, p.zPlat);
    stamp_serpentine(world, g, sm, r + p.wellX, p.wellY, 123, 3);
    for (int i = 0; i < 3; ++i)
        stamp_cornice(g, sm, r + p.pSlit0, rnd(rng, 0, kDim - 40),
                      rnd(rng, 24, 40), p.zPlat + 8 + 16 * i);
    for (int i = 0; i < 2; ++i)
        stamp_cornice(g, sm, r + p.tA, rnd(rng, 0, kDim - 60),
                      rnd(rng, 32, 56), rnd(rng, 30, 110));
}

void stamp_roofs(MacroGrid& g, SubField<CellType>& sm, const Plan& p,
                 const std::vector<Roof>& roofs) {
    for (const Roof& rf : roofs) {
        const CellType floorMat =
            ((rf.x + rf.y) & 1) == 0 ? mats().lino : mats().ceramic_tile;
        for (int y = rf.y + 1; y < rf.y + rf.d - 1; ++y)
            for (int x = rf.x + 1; x < rf.x + rf.w - 1; ++x) {
                put_bits(g, sm, x, y, p.zPlat - 1, 7, kAllBits, floorMat);
                put_bits(g, sm, x, y, rf.z - 1, 6, kAllBits,
                         mats().dirty_concrete);
                put_bits(g, sm, x, y, rf.z - 1, 7, kAllBits,
                         mats().asbestos_slate);
            }
        if (rf.w >= 4 && rf.d >= 4) {
            for (int wz = 0; wz < 5; ++wz) {
                put_bits(g, sm, rf.x + 1, rf.y + 1, rf.z, wz, kCable2x2,
                         mats().pipe_metal);
            }
        }
    }
}

void stamp_drift_catwalks(MacroGrid& g, SubField<CellType>& sm, Sculpt& s,
                          const std::vector<ArrivalDrift>& drifts) {
    for (const ArrivalDrift& dr : drifts) {
        if (s.solid(dr.mx, dr.my, 2)) continue;
        int span = 0;
        for (int d = 0; d < 40; ++d) {
            const int px = dr.mx + dr.ux * d;
            const int py = dr.my + dr.uy * d;
            if (s.solid(px, py, 2)) {
                span = d;
                break;
            }
            if (s.solid(px, py, 3) || s.solid(px, py, 4)) break;
        }
        const int deckLen = span > 0 ? span : 3;
        for (int d = 0; d < deckLen; ++d) {
            const int px = dr.mx + dr.ux * d;
            const int py = dr.my + dr.uy * d;
            if (s.solid(px, py, 2)) break;
            put_bits(g, sm, px, py, 2, 6, kAllBits, mats().rust);
            put_bits(g, sm, px, py, 2, 7, kAllBits, mats().tread);
        }
    }
}

void stamp_lattice_spirals(MacroGrid& g, SubField<CellType>& sm) {
    static constexpr int kStepH[32] = {
        0, 0, 1, 1, 2, 2, 3, 3,
        3, 3, 3, 3, 4, 5, 6, 7,
        8, 8, 9, 9, 10, 10, 11, 11,
        11, 11, 11, 11, 12, 13, 14, 15,
    };
    struct FlatPt { int dx, dy, dz; };
    static constexpr FlatPt kFlats[] = {
        { 4,  2, 0},
        { 4, -3, 2}, { 4, -4, 2}, { 3, -4, 2},
        {-2, -4, 4}, {-3, -4, 4}, {-4, -4, 4}, {-4, -3, 4},
        {-4,  2, 6}, {-4,  3, 6}, {-4,  4, 6}, {-3,  4, 6},
        { 2,  4, 8}, { 3,  4, 8}, { 4,  4, 8}, { 4,  3, 8},
    };
    struct Flight { int dx0, dy0, ux, uy, dz; };
    static constexpr Flight kFlights[4] = {
        { 4,  1,  0, -1, 0},
        { 2, -4, -1,  0, 2},
        {-4, -2,  0,  1, 4},
        {-2,  4,  1,  0, 6},
    };

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            for (int k = 0; k < 16; ++k) {
                const int walkZ = 8 * k + 3;
                for (const FlatPt& fp : kFlats) {
                    const int wz = walkZ + fp.dz;
                    const int fz = wrap_macro(wz - 1);
                    put_bits(g, sm, cx + fp.dx, cy + fp.dy, fz, 6, kAllBits,
                             mats().dirty_concrete);
                    put_bits(g, sm, cx + fp.dx, cy + fp.dy, fz, 7, kAllBits,
                             mats().tread);
                }
                for (const Flight& fl : kFlights) {
                    const int wz = walkZ + fl.dz;
                    for (int t = 0; t < 32; ++t) {
                        const int topH = wz * kSubDim + kStepH[t];
                        const int cs = t >> 3;
                        const int inC = t & 7;
                        const int fx = cx + fl.dx0 + fl.ux * cs;
                        const int fy = cy + fl.dy0 + fl.uy * cs;
                        const int linePos = (fl.ux < 0 || fl.uy < 0) ? (7 - inC) : inC;
                        std::uint64_t rowMask = 0ull;
                        for (int w = 0; w < kSubDim; ++w) {
                            const int sx = fl.ux != 0 ? linePos : w;
                            const int sy = fl.uy != 0 ? linePos : w;
                            rowMask |= std::uint64_t{1} << (sy * kSubDim + sx);
                        }
                        for (int th = topH - 1; th <= topH; ++th) {
                            const CellType mat = th == topH ? mats().tread : mats().dirty_concrete;
                            put_bits(g, sm, fx, fy, wrap_macro(th >> 3), th & 7, rowMask, mat);
                        }
                    }
                }
            }
        }
    }
}

void stamp_lattice_arteries(MacroGrid& g, SubField<CellType>& sm, Sculpt& s) {
    static constexpr int kHorizons[] = {0, 4, 8, 12};
    const CellType hubMats[4] = {
        mats().ceramic_tile,
        mats().lino,
        mats().door_steel,
        mats().rust,
    };
    for (int k : kHorizons) {
        const int walkZ = 8 * k + 3;
        const int fz = wrap_macro(walkZ - 1);
        for (int ny = 0; ny < kLatticeDim; ++ny) {
            const int ay = lattice_coord(ny) + 2;
            for (int x = 0; x < kDim; ++x) {
                const bool wasSolid = s.solid(x, ay, fz);
                put_bits(g, sm, x, ay, fz, 7, wasSolid ? kAllBits : kGrateBars,
                         wasSolid ? mats().rubber_floor : mats().tread);
            }
        }
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int ax = lattice_coord(nx) - 2;
            for (int y = 0; y < kDim; ++y) {
                const bool wasSolid = s.solid(ax, y, fz);
                put_bits(g, sm, ax, y, fz, 7, wasSolid ? kAllBits : kGrateBars,
                         wasSolid ? mats().rubber_floor : mats().tread);
            }
        }
        for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
            std::uint8_t hx8 = 0u, hy8 = 0u;
            fast_hub_cell(hub, hx8, hy8);
            const int hx = static_cast<int>(hx8);
            const int hy = static_cast<int>(hy8);
            const CellType accent = hubMats[hub & 3];
            for (int d = 3; d <= 10; ++d) {
                put_bits(g, sm, hx + d, hy + 2, fz, 7,
                         0x000000FFFF000000ull, accent);
                put_bits(g, sm, hx - d, hy + 2, fz, 7,
                         0x000000FFFF000000ull, accent);
                put_bits(g, sm, hx - 2, hy + d, fz, 7,
                         kThinX34, accent);
                put_bits(g, sm, hx - 2, hy - d, fz, 7,
                         kThinX34, accent);
            }
        }
    }
}

void stamp_beacon_cable_trunks(MacroGrid& g, SubField<CellType>& sm) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        for (const int k : {0, 4, 8, 12}) {
            const int cz = 8 * k + 5;
            const int ay = wrap_macro(hy + 2);
            const int ax = wrap_macro(hx - 2);
            for (int d = 3; d <= 30; ++d) {
                if (g.mask(wrap_macro(hx + d), ay, cz).empty())
                    put_bits(g, sm, hx + d, ay, cz, 0, kThinX34,
                             mats().pipe_metal);
                if (g.mask(wrap_macro(hx - d), ay, cz).empty())
                    put_bits(g, sm, hx - d, ay, cz, 0, kThinX34,
                             mats().pipe_metal);
                if (g.mask(ax, wrap_macro(hy + d), cz).empty())
                    put_bits(g, sm, ax, hy + d, cz, 0, kThinX34,
                             mats().pipe_metal);
                if (g.mask(ax, wrap_macro(hy - d), cz).empty())
                    put_bits(g, sm, ax, hy - d, cz, 0, kThinX34,
                             mats().pipe_metal);
            }
        }
    }
}

void stamp_acid_bypass_bulkhead(World& world, const Plan& p,
                                std::uint32_t seed) {
    const int bore = static_cast<int>(hash_u32(seed ^ 0x5AFEu) % 3u);
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    const int x0 = p.rot + p.tA + p.gap + p.tB / 2;
    for (int y = p.boreY[bore]; y < p.boreY[bore] + 3; ++y)
        for (int z = p.boreZ[bore]; z < p.boreZ[bore] + 3; ++z)
            put_cell(g, sm, x0, y, z, ((z ^ y) & 1) != 0 ? mats().tin
                                                          : mats().rust);
    const int sillX = p.rot + p.tA + p.gap - 1;
    const int sillY = p.boreY[bore] + 1;
    const int sillZ = p.boreZ[bore];
    put_bits(g, sm, sillX + 1, sillY, sillZ - 1, 7, kAllBits, mats().rubber);
    for (int wz = 0; wz < 4; ++wz) {
        put_bits(g, sm, sillX, sillY, sillZ, wz, kEdgeX7, mats().pipe_metal);
    }
}

void pour_hanging_acid_and_gas(World& world, const Plan& p) {
    const int r = p.rot;
    const CellType cAcid = mats().acid;
    const CellType cMethane = mats().methane;
    const MacroGrid& g = world.grid();

    auto fill_glass_acid_tank = [&](int tankX, int tankY, int tankZ0) {
        const int tx = wrap_macro(tankX);
        const int ty = wrap_macro(tankY);
        if (tankZ0 < 4 || in_any_lattice_footprint(tx, ty)) return;
        const SubMask& bot = g.mask(tx, ty, wrap_macro(tankZ0));
        if (bot.words[0] != kAllBits || bot.words[1] != kAllBits) return;
        if (!g.mask(wrap_macro(tx - 1), ty, wrap_macro(tankZ0)).full() ||
            !g.mask(wrap_macro(tx + 1), ty, wrap_macro(tankZ0)).full() ||
            !g.mask(tx, wrap_macro(ty - 1), wrap_macro(tankZ0)).full() ||
            !g.mask(tx, wrap_macro(ty + 1), wrap_macro(tankZ0)).full())
            return;
        for (int dz = 0; dz <= 1; ++dz) {
            const int z = wrap_macro(tankZ0 + dz);
            const int szLo = dz == 0 ? 2 : 0;
            const int szHi = dz == 0 ? kSubDim : 6;
            for (int sz = szLo; sz < szHi; ++sz) {
                for (int sy = 0; sy < kSubDim; ++sy) {
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int b = (sz << 6) | (sy << 3) | sx;
                        if (g.mask(tx, ty, z).test(b))
                            continue;
                        put_atom(world, tx, ty, z, sx, sy, sz, cAcid);
                    }
                }
            }
        }
    };

    static constexpr int kCraneZ[4] = {16, 40, 68, 96};
    for (int ci = 0; ci < 4; ++ci) {
        const int cy = pick_clear_y(p.yc1 + ci * 32 + 22, 7);
        fill_glass_acid_tank(r + p.tA + 3, cy + 5, kCraneZ[ci] - 5);
        const int btY = pick_clear_y(p.yc1 + ci * 32 + 10, 6);
        fill_glass_acid_tank(r + p.tA + p.gap - 4, btY + 1, kCraneZ[ci] - 6);
    }

    for (int i = 0; i < 3; ++i) {
        const int bx = wrap_macro(r + p.tA / 2);
        const int by = wrap_macro(p.boreY[i] + 1);
        const int bz = wrap_macro(p.boreZ[i] + 2);
        if (!world.grid().mask(bx, by, bz).empty()) continue;
        for (int sz = 4; sz < kSubDim; ++sz) {
            for (int sy = 1; sy < kSubDim - 1; ++sy) {
                for (int sx = 1; sx < kSubDim - 1; ++sx) {
                    put_atom(world, bx, by, bz, sx, sy, sz, cMethane);
                }
            }
        }
    }

    auto pour_trail = [&](int tx, int ty, int tz, CellType liquid) {
        const int wx = wrap_macro(tx);
        const int wy = wrap_macro(ty);
        if (tz < 1 || tz >= kDim) return;
        if (in_any_lattice_footprint(wx, wy)) return;
        if (!g.mask(wx, wy, tz).empty() || g.mask(wx, wy, tz - 1).empty())
            return;
        for (int sy = 2; sy <= 5; ++sy) {
            for (int sx = 2; sx <= 5; ++sx) {
                if (((sx + sy) & 1) != 0) continue;
                put_atom(world, wx, wy, tz, sx, sy, 0, liquid);
            }
        }
    };

    pour_trail(r + p.tA, p.secretS1Y + 1, 3, mats().alcohol);
    pour_trail(r + p.tA + 1, p.secretS1Y + 1, 3, mats().alcohol);
    pour_trail(r + p.tA + p.gap, p.secretS2Y, 3, mats().blood);
    pour_trail(r + p.tA + p.gap, p.secretS2Y + 1, 3, mats().blood);

    for (int k = 0; k < 3; ++k) {
        const int fx = wrap_macro(r + p.pPlat0 + 4 + 6 * k);
        const int fy = wrap_macro(p.yc1 + 10 + 18 * k);
        pour_trail(fx, fy, p.zPlat, mats().fuel);
    }
}

}

std::uint32_t blame_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    out.clear();
    SubMask leafY;
    for (int wz = 0; wz < kSubDim; ++wz) leafY.words[wz] = kThinY34;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        for (int k : kHermPostHorizons) {
            Doorway d;
            d.cx = static_cast<std::uint8_t>(wrap_macro(hx + kHermPostDoorDx));
            d.cy = static_cast<std::uint8_t>(wrap_macro(hy + kHermPostDy1));
            d.cz = static_cast<std::uint8_t>(8 * k + 3);
            d.h = 2u;
            d.axis = 1u;
            d.leaf = leafY;
            out.push_back(d);
        }
    }
    return static_cast<std::uint32_t>(out.size());
}

void blame_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kBlameGravity;
}

void blame_apply_rules(World& world, int number, std::uint32_t seed) {
    Plan p;
    build_plan(p, seed, number);
    pour_hanging_acid_and_gas(world, p);
    stamp_acid_bypass_bulkhead(world, p, seed);
}

void generate_blame_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);

    Plan p;
    build_plan(p, seed, number);
    const std::uint32_t salt = hash_u32(seed ^
                                        (static_cast<std::uint32_t>(number) *
                                         0x51ED270Bu));
    std::uint32_t carveRng = hash_u32(salt ^ 0xCA47Eu);
    std::uint32_t townRng = hash_u32(salt ^ 0x70A2u);
    std::uint32_t mazeRng = hash_u32(salt ^ 0x3A2Eu);
    std::uint32_t faceRng = hash_u32(salt ^ 0xFACEu);
    std::uint32_t deckRng = hash_u32(salt ^ 0xDECCu);

    Sculpt s;
    sculpt_masses(s, p);
    carve_voids(s, p);
    sculpt_megabuttresses(s, p);
    carve_bores(s, p, carveRng);
    carve_secrets_in_sculpt(s, p);
    sculpt_pipes(s, p, carveRng);
    std::vector<Roof> roofs;
    sculpt_town(s, p, townRng, roofs);
    carve_labyrinth(s, p, mazeRng);
    std::vector<std::uint8_t> extAir;
    collect_exterior_air(s, extAir);
    NodeInfo nodes[kLatticeDim][kLatticeDim];
    sculpt_lattice(s, nodes);
    std::vector<ArrivalDrift> drifts;
    carve_arrival_drifts(s, extAir, drifts);
    carve_spirals_and_arteries_in_sculpt(s);
    sculpt_hermetic_posts(s);

    sm.reserve_pages(200000);
    stamp_sculpt(g, sm, s);

    std::vector<BlBridgeSpan> bridgeSpans;
    stamp_bridges(g, sm, s, p, deckRng, seed, bridgeSpans);
    stamp_buttress_ribs(g, sm, p);
    stamp_cranes_and_hanging_cages(g, sm, s, p);
    stamp_crane_artery_beams(g, sm, s, p);
    stamp_secret_barriers(world, g, sm, p);
    stamp_catwalks(g, sm, s, nodes);
    stamp_abyss_perches(g, sm, s, p);
    stamp_deck_ascents(g, sm, s, p, bridgeSpans);
    stamp_faces(world, g, sm, p, faceRng);
    stamp_roofs(g, sm, p, roofs);
    stamp_drift_catwalks(g, sm, s, drifts);
    stamp_lattice_spirals(g, sm);
    stamp_lattice_arteries(g, sm, s);
    stamp_beacon_cable_trunks(g, sm);
    stamp_pylon_slits_and_grates(world, g, sm, nodes);
    stamp_hermetic_post_shells(g, sm);
}

namespace {

struct BlRoomPlan {
    RoomBox box;
    std::uint16_t tags;
    std::array<std::int16_t, kVerbCount> verbs;
};

void bl_room_plan(int number, std::uint32_t seed, std::vector<BlRoomPlan>& out) {
    out.clear();
    Plan p;
    build_plan(p, seed, number);
    const int r = p.rot;
    auto declare_zone = [&](const RoomBox& box, std::uint16_t tags,
                            const std::int16_t* verbs) {
        BlRoomPlan z{box, tags, {}};
        for (std::size_t i = 0; i < kVerbCount; ++i) z.verbs[i] = verbs[i];
        out.push_back(z);
    };

    static constexpr int kBastionCount = 4;
    static constexpr int kPostCount = 4;
    static constexpr int kCraneCount = 4;
    static constexpr int kRelayCount = 2;
    RoomBox bastionBoxes[kBastionCount];
    for (int bi = 0; bi < kBastionCount; ++bi) {
        const int y = pick_clear_y(p.yc1 + bi * 32 + 10, 6);
        bastionBoxes[bi] = RoomBox{static_cast<std::uint8_t>(wrap_macro(r + 2)),
                                   static_cast<std::uint8_t>(wrap_macro(y)),
                                   3, 8, 4, 2};
    }
    RoomBox postBoxes[kPostCount];
    for (int di = 0; di < kPostCount; ++di) {
        const int deck = 2 * di + 1;
        const int y = pick_clear_y(p.yc1 + di * 32 + 20, 6);
        postBoxes[di] = RoomBox{
            static_cast<std::uint8_t>(wrap_macro(r + p.tA + 1)),
            static_cast<std::uint8_t>(wrap_macro(y)),
            static_cast<std::uint8_t>(p.deckZ[deck]), 3, 3, 2};
    }
    static constexpr int kCraneZ[kCraneCount] = {16, 40, 68, 96};
    RoomBox craneBoxes[kCraneCount];
    for (int ci = 0; ci < kCraneCount; ++ci) {
        const int cy = pick_clear_y(p.yc1 + ci * 32 + 22, 7);
        craneBoxes[ci] = RoomBox{
            static_cast<std::uint8_t>(wrap_macro(r + p.tA + p.gap / 2)),
            static_cast<std::uint8_t>(wrap_macro(cy)),
            static_cast<std::uint8_t>(kCraneZ[ci] - 7), 3, 3, 2};
    }
    RoomBox relayBoxes[kRelayCount];
    for (int i = 0; i < kRelayCount; ++i) {
        const int y = pick_clear_y(p.secretS1Y + 12 + i * 20, 6);
        relayBoxes[i] = RoomBox{
            static_cast<std::uint8_t>(wrap_macro(r + p.tA + p.gap + 2)),
            static_cast<std::uint8_t>(wrap_macro(y)), 3, 4, 3, 2};
    }
    const auto spans = [&](const RoomBox* boxes, int count, int verb,
                           const RoomBox& box, std::int16_t* zoneVerbs) {
        for (int i = 0; i < count; ++i) {
            const RoomBox& a = boxes[i];
            if (a.x < box.x + box.sx && box.x < a.x + a.sx &&
                a.y < box.y + box.sy && box.y < a.y + a.sy &&
                a.z < box.z + box.sz && box.z < a.z + a.sz)
                zoneVerbs[verb] = static_cast<std::int16_t>(zoneVerbs[verb] + 4);
        }
    };

    for (int ny = 0; ny < kLatticeDim; ++ny)
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            for (int k = 0; k < 16; ++k) {
                const RoomBox box{static_cast<std::uint8_t>(wrap_macro(cx - 2)),
                                  static_cast<std::uint8_t>(wrap_macro(cy - 2)),
                                  static_cast<std::uint8_t>(8 * k + 3),
                                  5, 5, 2};
                std::int16_t zoneVerbs[kVerbCount] = {};
                zoneVerbs[kVerbWander] = 6;
                spans(bastionBoxes, kBastionCount, kVerbPatrol, box, zoneVerbs);
                spans(postBoxes, kPostCount, kVerbPatrol, box, zoneVerbs);
                spans(craneBoxes, kCraneCount, kVerbWork, box, zoneVerbs);
                spans(relayBoxes, kRelayCount, kVerbStore, box, zoneVerbs);
                declare_zone(box, 0u, zoneVerbs);
            }
        }

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        for (int k : kHermPostHorizons) {
            const RoomBox box{
                static_cast<std::uint8_t>(wrap_macro(hx + kHermPostDx0 + 1)),
                static_cast<std::uint8_t>(wrap_macro(hy + kHermPostDy0 + 1)),
                static_cast<std::uint8_t>(8 * k + 3),
                static_cast<std::uint8_t>(kHermPostDx1 - kHermPostDx0 - 1),
                static_cast<std::uint8_t>(kHermPostDy1 - kHermPostDy0 - 1),
                2u};
            std::int16_t zoneVerbs[kVerbCount] = {};
            zoneVerbs[kVerbShelter] = 10;
            zoneVerbs[kVerbPatrol] = 4;
            zoneVerbs[kVerbStore] = 4;
            declare_zone(box, kRoomTagHermetic, zoneVerbs);
        }
    }
}

}

std::uint32_t blame_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::vector<BlRoomPlan> plan;
    bl_room_plan(number, seed, plan);
    std::uint32_t n = 0u;
    std::uint32_t idx = 0u;
    for (const BlRoomPlan& z : plan) {
        const std::uint16_t owner = floor_room_owner(seed, number, idx++, z.tags);
        if (room_declare(out, &z.box, 1, z.tags, owner, z.verbs.data()) != kNoRoom) ++n;
    }
    return n;
}

namespace {

inline constexpr int kBlCellsPerDweller = 24;
inline constexpr int kBlMobBlock = 32;
inline constexpr int kBlMobTries = 64;
inline constexpr int kBlMobsPerBlock = 2;
inline constexpr int kBlMobLevelGap = 8;
inline constexpr int kBlMobLiftClear = 8 + kFastShaftR;
inline constexpr int kBlDwellerHalf = 2;
inline constexpr int kBlDwellerHeight = 8;
inline constexpr int kBlMobHeightCap = 16;
inline constexpr int kBlMobMinSide = 4;
inline constexpr int kBlMobMinHeight = 4;
inline constexpr int kBlSupportMin = 12;

struct BlFrame {
    int up[3];
    int ta[3];
    int tb[3];
    int axis;
    int tanA;
    int tanB;
};

BlFrame bl_frame() {
    const GravityFrame g = regime_frame(kBlameGravity);
    BlFrame f{};
    f.up[g.axis] = g.upSign;
    f.ta[g.tanA] = 1;
    f.tb[g.tanB] = 1;
    f.axis = g.axis;
    f.tanA = g.tanA;
    f.tanB = g.tanB;
    return f;
}

struct BlAtom {
    int v[3];
};

BlAtom bl_step(const BlAtom& a, const BlFrame& f, int i, int j, int k) {
    BlAtom r{};
    for (int d = 0; d < 3; ++d)
        r.v[d] = a.v[d] + i * f.ta[d] + j * f.tb[d] + k * f.up[d];
    return r;
}

bool bl_atom_solid(const MacroGrid& g, const BlAtom& a) {
    const int n = kMacroDim * kSubDim;
    const int ax = wrapi(a.v[0], n);
    const int ay = wrapi(a.v[1], n);
    const int az = wrapi(a.v[2], n);
    const SubMask& m = g.mask(ax / kSubDim, ay / kSubDim, az / kSubDim);
    const int bit = sub_bit(ax % kSubDim, ay % kSubDim, az % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool bl_foot_air(const World& world, const BlAtom& a) {
    const int n = kMacroDim * kSubDim;
    const int ax = wrapi(a.v[0], n);
    const int ay = wrapi(a.v[1], n);
    const int az = wrapi(a.v[2], n);
    return !bl_atom_solid(world.grid(), a) &&
           sub_material_at(world, ax / kSubDim, ay / kSubDim, az / kSubDim,
                           ax % kSubDim, ay % kSubDim, az % kSubDim) == kCellAir;
}

bool bl_supported(const MacroGrid& g, const BlFrame& f, const BlAtom& foot) {
    int solid = 0;
    for (int j = -2; j < 2; ++j)
        for (int i = -2; i < 2; ++i)
            if (bl_atom_solid(g, bl_step(foot, f, i, j, -1))) ++solid;
    return solid >= kBlSupportMin;
}

bool bl_slab_clear(const MacroGrid& g, const BlFrame& f, const BlAtom& foot,
                   int k, int half) {
    for (int j = -half; j <= half; ++j)
        for (int i = -half; i <= half; ++i)
            if (bl_atom_solid(g, bl_step(foot, f, i, j, k))) return false;
    return true;
}

int bl_clear_height(const MacroGrid& g, const BlFrame& f, const BlAtom& foot,
                    int half, int cap) {
    int h = 0;
    while (h < cap && bl_slab_clear(g, f, foot, h, half)) ++h;
    return h;
}

bool bl_dweller_fits(const World& world, const BlFrame& f, const BlAtom& foot) {
    const MacroGrid& g = world.grid();
    return bl_foot_air(world, foot) && bl_supported(g, f, foot) &&
           bl_clear_height(g, f, foot, kBlDwellerHalf, kBlDwellerHeight) >=
               kBlDwellerHeight;
}

std::uint16_t bl_mob_fit(const World& world, const BlFrame& f, const BlAtom& foot) {
    const MacroGrid& g = world.grid();
    if (!bl_foot_air(world, foot) || !bl_supported(g, f, foot)) return 0;
    int bestW = 0;
    int bestH = 0;
    for (int w = 8; w >= kBlMobMinSide; w -= 2) {
        const int h = bl_clear_height(g, f, foot, w / 2, kBlMobHeightCap);
        if (h >= kBlMobMinHeight && w * w * h > bestW * bestW * bestH) {
            bestW = w;
            bestH = h;
        }
    }
    return bestW == 0 ? std::uint16_t{0} : spawn_fit(bestW, bestH);
}

bool bl_cell_foot(const MacroGrid& g, const BlFrame& f, const int c[3], int cells,
                  BlAtom& out) {
    BlAtom a{};
    for (int d = 0; d < 3; ++d)
        a.v[d] = c[d] * kSubDim + (f.up[d] > 0 ? 0 : (f.up[d] < 0 ? kSubDim - 1 : 4));
    for (int k = 0; k < cells * kSubDim; ++k) {
        const BlAtom at = bl_step(a, f, 0, 0, k);
        if (!bl_atom_solid(g, at) && bl_atom_solid(g, bl_step(at, f, 0, 0, -1))) {
            out = at;
            return true;
        }
    }
    return false;
}

Place bl_place(const BlAtom& a) {
    return place_of_atoms(a.v[0], a.v[1], a.v[2]);
}

bool bl_in_box(const RoomBox& b, const int c[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    for (int d = 0; d < 3; ++d)
        if (wrapi(c[d] - o[d], kMacroDim) >= s[d]) return false;
    return true;
}

bool bl_near_lift(int u, int v, int reach) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int du = wrap_delta(static_cast<int>(hx8), u, kMacroDim);
        const int dv = wrap_delta(static_cast<int>(hy8), v, kMacroDim);
        if (du >= -reach && du <= reach && dv >= -reach && dv <= reach) return true;
    }
    return false;
}

std::uint32_t bl_dweller_points(const World& world, const BlFrame& f,
                                const std::vector<BlRoomPlan>& plan,
                                std::uint32_t seed, SpawnPoints& out) {
    std::uint32_t placed = 0;
    std::vector<std::array<int, 3>> floorCells;
    for (std::size_t r = 0; r < plan.size(); ++r) {
        const RoomBox& b = plan[r].box;
        const int o[3] = {b.x, b.y, b.z};
        const int s[3] = {b.sx, b.sy, b.sz};
        const int base = f.up[f.axis] > 0 ? o[f.axis] : o[f.axis] + s[f.axis] - 1;
        const int span = s[f.axis] < 2 ? s[f.axis] : 2;
        auto owned = [&](const int c[3]) {
            if (!bl_in_box(b, c)) return false;
            if (bl_near_lift(c[f.tanA], c[f.tanB], kFastShaftR)) return false;
            for (std::size_t q = 0; q < r; ++q)
                if (bl_in_box(plan[q].box, c)) return false;
            return true;
        };
        floorCells.clear();
        for (int j = 0; j < s[f.tanB]; ++j) {
            for (int i = 0; i < s[f.tanA]; ++i) {
                int c[3];
                c[f.axis] = base;
                c[f.tanA] = wrap_macro(o[f.tanA] + i);
                c[f.tanB] = wrap_macro(o[f.tanB] + j);
                if (owned(c)) floorCells.push_back({c[0], c[1], c[2]});
            }
        }
        const int n = static_cast<int>(floorCells.size());
        if (n == 0) continue;
        const int quota = (n + kBlCellsPerDweller - 1) / kBlCellsPerDweller;
        const int off = static_cast<int>(
            hash_u32(seed ^ (static_cast<std::uint32_t>(r) * 0x9E3779B9u)) %
            static_cast<std::uint32_t>(n));
        for (int k = 0; k < quota; ++k) {
            const int lo = k * n / quota;
            const int hi = (k + 1) * n / quota;
            for (int t = lo; t < hi; ++t) {
                const std::array<int, 3>& cc = floorCells[static_cast<std::size_t>((off + t) % n)];
                const int c[3] = {cc[0], cc[1], cc[2]};
                BlAtom foot{};
                if (!bl_cell_foot(world.grid(), f, c, span, foot)) continue;
                int fc[3];
                for (int d = 0; d < 3; ++d)
                    fc[d] = wrapi(foot.v[d], kMacroDim * kSubDim) / kSubDim;
                if (!owned(fc)) continue;
                if (!bl_dweller_fits(world, f, foot)) continue;
                if (spawn_point(out, bl_place(foot), SpawnWho::Resident)) ++placed;
                break;
            }
        }
    }
    return placed;
}

std::uint32_t bl_mob_points(const World& world, const BlFrame& f,
                            const std::vector<BlRoomPlan>& plan,
                            std::uint32_t seed, SpawnPoints& out) {
    std::uint32_t placed = 0;
    const int blocks = kMacroDim / kBlMobBlock;
    for (int bw = 0; bw < blocks; ++bw) {
        for (int bv = 0; bv < blocks; ++bv) {
            for (int bu = 0; bu < blocks; ++bu) {
                int levels[kBlMobsPerBlock] = {};
                int got = 0;
                const std::uint32_t bh = hash_u32(
                    seed ^ static_cast<std::uint32_t>((bw * blocks + bv) * blocks + bu) *
                               0x85EBCA6Bu);
                for (int t = 0; t < kBlMobTries && got < kBlMobsPerBlock; ++t) {
                    const std::uint32_t h =
                        hash_u32(bh ^ static_cast<std::uint32_t>(t) * 0x9E3779B9u);
                    const int u = bu * kBlMobBlock + static_cast<int>(h % kBlMobBlock);
                    const int v = bv * kBlMobBlock + static_cast<int>((h >> 8) % kBlMobBlock);
                    if (bl_near_lift(u, v, kBlMobLiftClear)) continue;
                    const int z0 = static_cast<int>((h >> 16) % kBlMobBlock);
                    for (int dz = 0; dz < kBlMobBlock && got < kBlMobsPerBlock; ++dz) {
                        const int z = bw * kBlMobBlock + (z0 + dz) % kBlMobBlock;
                        bool near = false;
                        for (int l = 0; l < got; ++l)
                            if (std::abs(levels[l] - z) < kBlMobLevelGap) near = true;
                        if (near) continue;
                        int c[3];
                        c[f.axis] = z;
                        c[f.tanA] = u;
                        c[f.tanB] = v;
                        BlAtom foot{};
                        if (!bl_cell_foot(world.grid(), f, c, 1, foot)) continue;
                        bool inRoom = false;
                        for (const BlRoomPlan& r : plan)
                            if (bl_in_box(r.box, c)) {
                                inRoom = true;
                                break;
                            }
                        if (inRoom) continue;
                        const std::uint16_t fit = bl_mob_fit(world, f, foot);
                        if (fit == 0) continue;
                        if (!spawn_point(out, bl_place(foot), SpawnWho::Mob, fit)) continue;
                        ++placed;
                        levels[got++] = z;
                    }
                }
            }
        }
    }
    return placed;
}

}

std::uint32_t blame_points(const World& world, int number, std::uint32_t seed,
                           SpawnPoints& out) {
    std::vector<BlRoomPlan> plan;
    bl_room_plan(number, seed, plan);
    const BlFrame f = bl_frame();
    return bl_dweller_points(world, f, plan, seed, out) +
           bl_mob_points(world, f, plan, seed, out);
}
}
