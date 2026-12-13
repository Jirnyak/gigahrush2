#include "core/rng.h"
#include "game/floors/blame/blame.h"

#include "world/destruct.h"
#include "world/stain.h"
#include "world/lattice.h"
#include "world/materials.h"

#include <cstdio>
#include "world/subfield.h"
#include "world/matter_stamp.h"
#include "world/types.h"
#include "world/world.h"

#include <cstdint>
#include <vector>

namespace giga::game {

namespace {

struct BlameMats {
    CellType asbestos_slate;
    CellType brick;
    CellType concrete;
    CellType dirty_concrete;
    CellType factory_wall;
    CellType pipe_metal;
    CellType rubber_floor;
    CellType rubble;
    CellType shop_shutter;
    CellType slab_tan;
    CellType tread;
};

const BlameMats& mats() {
    static const BlameMats m{
        material_row("asbestos_slate"),
        material_row("brick"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("factory_wall"),
        material_row("pipe_metal"),
        material_row("rubber_floor"),
        material_row("rubble"),
        material_row("shop_shutter"),
        material_row("slab_tan"),
        material_row("tread")};
    return m;
}


inline constexpr int kDim = kMacroDim; // 128 on every axis, wrapped

inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
// Grate bars: sx even, every sy row — merges to 4 boxes a cell ([voxels.md]).
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;

inline std::uint32_t lcg(std::uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}
inline int rnd(std::uint32_t& s, int lo, int hi) { // inclusive
    return lo + static_cast<int>(lcg(s) % static_cast<std::uint32_t>(hi - lo + 1));
}

struct Sculpt {
    std::vector<CellType> m;
    Sculpt() : m(static_cast<std::size_t>(kDim) * kDim * kDim, kCellAir) {}
    CellType& at(int x, int y, int z) {
        return m[(static_cast<std::size_t>(wrap_macro(z)) * kDim +
                  wrap_macro(y)) * kDim + wrap_macro(x)];
    }
    // Half-open box in UNWRAPPED coordinates; every written cell wraps.
    void box(int x0, int x1, int y0, int y1, int z0, int z1, CellType v) {
        for (int z = z0; z < z1; ++z)
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) at(x, y, z) = v;
    }
    bool solid(int x, int y, int z) { return at(x, y, z) != kCellAir; }
};

struct Plan {
    int rot;               // torus rotation of the massing along x
    int tA, gap, tB, slit; // wall A | main chasm | wall B | slit crevasse
    int pSlit0, pPlat0;    // slit start = tA+gap+tB; platform start after slit
    int zPlat;             // platform top (cells)
    int xc, tC;            // wall C: splits the back canyon into two narrow ones
    int yc1, tc1;          // full-height cross rib (y-band)
    int yc2, tc2, zc2;     // sky slab: y-band, hanging at z in [zc2, 128)
    int wellX, wellY, wellW; // interior well inside wall A
    int deckZ[8];          // bridge deck walk levels (generic facing-pair scan)
    int nDecks;
};

void build_plan(Plan& p, std::uint32_t seed, int number) {
    std::uint32_t rng = hash_u32(seed ^
                                 (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                                 0xB1A3Eu);
    if (rng == 0) rng = 0xB1A3Eu;

    p.rot = rnd(rng, 0, kDim - 1);
    p.tA = rnd(rng, 22, 28);
    p.gap = rnd(rng, 9, 12);
    p.tB = rnd(rng, 18, 24);
    p.slit = rnd(rng, 3, 4);
    p.pSlit0 = p.tA + p.gap + p.tB;
    p.pPlat0 = p.pSlit0 + p.slit;
    p.zPlat = rnd(rng, 18, 24);
    // Wall C: a third full-height ring centred in the back region, leaving two
    // town canyons of roughly (backW - tC) / 2 ≈ 15..22 cells each.
    {
        const int backW = kDim - p.pPlat0;
        p.tC = rnd(rng, 12, 16);
        p.xc = p.pPlat0 + (backW - p.tC) / 2 + rnd(rng, -4, 4);
    }

    p.yc1 = rnd(rng, 4, 36);
    p.tc1 = rnd(rng, 8, 12);
    p.yc2 = p.yc1 + 64 + rnd(rng, -12, 12); // opposite side of the torus
    p.tc2 = rnd(rng, 8, 12);
    p.zc2 = rnd(rng, 56, 80);

    p.wellW = rnd(rng, 10, 13);
    p.wellX = rnd(rng, 4, p.tA - p.wellW - 4);
    p.wellY = rnd(rng, 0, kDim - 1);

    for (int i = 0; i < 7; ++i) p.deckZ[i] = 10 + i * 16 + rnd(rng, 0, 5);
    p.deckZ[7] = p.zPlat - 6; // the terrace level: planks across the slit
    p.nDecks = 8;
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
                else if (infillBand && ym >= 5 && ym <= 12) mat = mats().brick;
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
    // The two great walls: full-torus rings along y, full height.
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
    // THE MAIN CHASM — all y, all z. Cuts the cross rib and the sky slab; a
    // body dropped here falls 256 m and arrives from above (z wraps).
    s.box(r + p.tA, r + p.tA + p.gap, 0, kDim, 0, kDim, kCellAir);
    // The slit crevasse along wall B's back face — narrow, also bottomless.
    s.box(r + p.pSlit0, r + p.pSlit0 + p.slit, 0, kDim, 0, kDim, kCellAir);
    // Terrace steps: the platform edge cascades down toward the slit.
    for (int st = 0; st < 3; ++st)
        s.box(r + p.pPlat0 + 2 * st, r + p.pPlat0 + 2 * st + 2, 0, kDim,
              p.zPlat - 6 + 2 * st, p.zPlat, kCellAir);
    // Interior well inside wall A: a full-height square shaft of quiet.
    s.box(r + p.wellX, r + p.wellX + p.wellW, p.wellY, p.wellY + p.wellW, 0,
          kDim, kCellAir);
}

void carve_bores(Sculpt& s, const Plan& p, std::uint32_t& rng) {
    const int r = p.rot;
    for (int i = 0; i < 3; ++i) {
        const int y = rnd(rng, 0, kDim - 4);
        const int z = rnd(rng, p.zPlat + 4, kDim - 12);
        s.box(r - 1, r + p.tA + 1, y, y + 3, z, z + 3, kCellAir);
    }
    for (int i = 0; i < 2; ++i) {
        const int y = rnd(rng, 0, kDim - 4);
        const int z = rnd(rng, 8, kDim - 12);
        s.box(r + p.tA + p.gap - 1, r + p.pSlit0 + 1, y, y + 3, z, z + 3,
              kCellAir);
    }
}

void sculpt_pipes(Sculpt& s, const Plan& p, std::uint32_t& rng) {
    const int r = p.rot;
    for (int i = 0; i < 2; ++i) {
        const int y = rnd(rng, 0, kDim - 4);
        const int z = rnd(rng, 12, kDim - 16);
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
    const int x0 = p.pPlat0 + 8; // clear of the terrace steps
    for (int gy = 2; gy < kDim - 8; gy += 9) {
        for (int gx = x0; gx < kDim - 8; gx += 9) {
            if (rnd(rng, 0, 4) >= 3) continue;
            const int w = rnd(rng, 4, 6), d = rnd(rng, 4, 6);
            const int hc = rnd(rng, 2, 4);
            const int side = rnd(rng, 0, 3);
            const int doorAt = rnd(rng, 1, 2);
            // Keep clear of wall C's faces — that airspace belongs to its
            // serpentine strips and cornices.
            if (gx + w > p.xc - 4 && gx < p.xc + p.tC + 4) continue;
            // Ground must be street, the volume above must be open sky.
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
                                                            : mats().factory_wall;
                        } else if (style == 2 && !corner) {
                            mat = mats().brick;
                        } else if (style == 3 && !corner) {
                            mat = mats().asbestos_slate;
                        }
                        s.at(r + x, y, z) = mat;
                    }
            // One door, 1 cell wide, 2 tall.
            int dx = gx, dy = gy;
            if (side == 0) { dx = gx + doorAt; dy = gy; }
            else if (side == 1) { dx = gx + doorAt; dy = gy + d - 1; }
            else if (side == 2) { dx = gx; dy = gy + doorAt; }
            else { dx = gx + w - 1; dy = gy + doorAt; }
            s.at(r + dx, dy, p.zPlat) = kCellAir;
            s.at(r + dx, dy, p.zPlat + 1) = kCellAir;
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
    struct WallRange { int x0, x1; }; // interior shell kept 2 cells thick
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
                    const int dir = rnd(rng, 0, 3); // -x +x -y +y
                    for (int t = 0; t < along; ++t) {
                        if (dir < 2) {
                            const int nx = x + (dir == 0 ? -1 : 1);
                            if (nx < wr.x0 || nx >= wr.x1) {
                                // The shell. Usually a dead end; sometimes the
                                // corridor keeps going and the wall does not.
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
            // z=3..5 air distinguishes full-height voids from 2-cell labyrinth pockets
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
                // offset +2 clears every 3x3 lift pillar while staying inside the 5x5 lobby ring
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
                if (!s.solid(px, py, 2)) s.at(px, py, 2) = mats().rubber_floor;
            }
            drifts.push_back(ArrivalDrift{wrap_macro(ox + ux * bestDist),
                                          wrap_macro(oy + uy * bestDist),
                                          ux, uy});
        }
    }
}

void stamp_drift_catwalks(MacroGrid& g, SubField<CellType>& sm, Sculpt& s,
                          const std::vector<ArrivalDrift>& drifts) {
    for (const ArrivalDrift& dr : drifts) {
        for (int z = 3; z <= 4; ++z) {
            g.clear_cell(dr.mx, dr.my, z);
            sm.drop_page(macro_index(dr.mx, dr.my, z));
        }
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
        const int deckLen = span > 0 ? span : 2;
        for (int d = 0; d < deckLen; ++d) {
            const int px = dr.mx + dr.ux * d;
            const int py = dr.my + dr.uy * d;
            if (s.solid(px, py, 2)) break;
            put_bits(g, sm, px, py, 2, 7, kGrateBars, mats().tread);
        }
    }
}

void sculpt_lattice(Sculpt& s, const Plan& /*p*/, NodeInfo (&nodes)[kLatticeDim][kLatticeDim]) {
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
                                                 : mats().factory_wall;
                                s.at(cx + dx, cy + dy, z) =
                                    outerShell ? shellMat : mats().dirty_concrete;
                            }
            }
            for (int k = 0; k < 16; ++k) {
                const int zb = 8 * k + 2;
                const int lr = pylon ? 2 : kFastLobbyR; // pylon keeps a shell
                for (int dz = 1; dz <= 2; ++dz)
                    for (int dy = -lr; dy <= lr; ++dy)
                        for (int dx = -lr; dx <= lr; ++dx)
                            s.at(cx + dx, cy + dy, zb + dz) = kCellAir;
                // The floor of the band is not negotiable — arrival stands on it.
                for (int dy = -kFastLobbyR; dy <= kFastLobbyR; ++dy)
                    for (int dx = -kFastLobbyR; dx <= kFastLobbyR; ++dx)
                        if (!s.solid(cx + dx, cy + dy, zb))
                            s.at(cx + dx, cy + dy, zb) = mats().rubber_floor;
                // Pylon doorways toward the facing walls, every other band.
                if (pylon && (k & 1) == 0) {
                    for (int dx : {-3, -2, 2, 3})
                        for (int dz = 1; dz <= 2; ++dz)
                            s.at(cx + dx, cy, zb + dz) = kCellAir;
                }
                // Spiral and transit artery portals on every band k.
                static constexpr int kPortal[4][2] = {{3, 2}, {-3, 2}, {-2, 3}, {-2, -3}};
                for (const auto& pt : kPortal) {
                    for (int dz = 1; dz <= 3; ++dz)
                        s.at(cx + pt[0], cy + pt[1], zb + dz) = kCellAir;
                    if (!s.solid(cx + pt[0], cy + pt[1], zb))
                        s.at(cx + pt[0], cy + pt[1], zb) = mats().rubber_floor;
                }
            }
            // The shaft itself: 3x3 air through every z, carved LAST so no
            // stage above can seal it.
            for (int z = 0; z < kDim; ++z)
                for (int dy = -kFastShaftR; dy <= kFastShaftR; ++dy)
                    for (int dx = -kFastShaftR; dx <= kFastShaftR; ++dx)
                        s.at(cx + dx, cy + dy, z) = kCellAir;
        }
    }
}

void stamp_sculpt(MacroGrid& g, SubField<CellType>& sm, Sculpt& s) {
    sm.clear();
    for (int z = 0; z < kDim; ++z)
        for (int y = 0; y < kDim; ++y)
            for (int x = 0; x < kDim; ++x) {
                g.clear_cell(x, y, z);
                const CellType v = s.at(x, y, z);
                if (v != kCellAir) g.fill_cell(x, y, z, v);
            }
}

void stamp_deck_row(MacroGrid& g, SubField<CellType>& sm, int x0, int x1,
                    int y, int rows, int walkZ, CellType mat,
                    std::uint64_t bits) {
    for (int row = 0; row < rows; ++row)
        for (int x = x0; x < x1; ++x)
            put_bits(g, sm, x, y + row, walkZ - 1, 7, bits, mat);
}

void stamp_bridges(MacroGrid& g, SubField<CellType>& sm, Sculpt& s,
                   const Plan& p, std::uint32_t& rng) {
    const int r = p.rot;
    for (int i = 0; i < p.nDecks; ++i) {
        const int z = p.deckZ[i];
        if (z < 2 || z > kDim - 3) continue;
        for (int y = rnd(rng, 0, 9); y < kDim - 1; y += rnd(rng, 11, 17)) {
            if (rnd(rng, 0, 2) == 0) continue;
            int x = 1;
            while (x < kDim) {
                if (!s.solid(r + x - 1, y, z - 1)) { ++x; continue; }
                int b = x; // air run [x, b) from a solid anchor at x-1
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
                    const bool rubberDeck = ((i + y) & 1) != 0;
                    stamp_deck_row(g, sm, r + x, r + b, y, 2, z,
                                   rubberDeck ? mats().rubber_floor
                                              : mats().tread,
                                   rubberDeck ? kAllBits : kGrateBars);
                    if (len >= 8 && rnd(rng, 0, 3) == 0) {
                        // Broken mid-span: one cell stripped back, rubble
                        // teeth on the stubs — a 2 m jump over the void.
                        const int bx = r + x + len / 2;
                        for (int row = 0; row < 2; ++row) {
                            const int wx = wrap_macro(bx);
                            const int wy = wrap_macro(y + row);
                            SubMask& m = g.mask(wx, wy, z - 1);
                            m.words[7] = 0;
                            if (m.empty()) {
                                g.clear_cell(wx, wy, z - 1);
                                sm.drop_page(macro_index(wx, wy, z - 1));
                            }
                            put_bits(g, sm, bx - 1, y + row, z - 1, 7,
                                     0x8080808080808080ull, mats().rubble);
                            put_bits(g, sm, bx + 1, y + row, z - 1, 7,
                                     0x0101010101010101ull, mats().rubble);
                        }
                    }
                }
                x = b + 1;
            }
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
                            break; // blocked run, no walk here
                    }
                    if (reach == 0) continue;
                    const int x0 = dir > 0 ? cx + 4 : cx - reach + 1;
                    const int x1 = dir > 0 ? cx + reach : cx - 3;
                    const bool rubberDeck = ((nx + ny + k / 2) & 1) != 0;
                    stamp_deck_row(g, sm, x0, x1, cy, 1, z,
                                   rubberDeck ? mats().rubber_floor
                                              : mats().tread,
                                   rubberDeck ? kAllBits : kGrateBars);
                }
            }
        }
    }
}

void stamp_serpentine(MacroGrid& g, SubField<CellType>& sm, int cx0, int y0,
                      int zTop, int zBot) {
    zTop -= (zTop - zBot) % 3; // land the last leg exactly on zBot's level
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
        // The leg from landing l (walk level `lvl`) down to landing l+1, in
        // this leg's own lane: 8 sub-columns of depth, alternating by parity.
        const int baseZ = lvl - 3;
        const int lane = (l & 1) * 8;
        for (int i = 1; i <= 24; ++i) {
            for (int pair = 0; pair < 2; ++pair) {
                const int sy = lowSide ? 16 + 2 * (24 - i) + pair
                                       : 16 + 2 * (i - 1) + pair;
                for (int SX = lane; SX < lane + 8; ++SX)
                    for (int L = i - 2; L < i; ++L)
                        put_sub(g, sm, cx0, y0, baseZ, SX, sy, L,
                                mats().dirty_concrete);
            }
        }
    }
}

// A cornice: a bare 2 m-deep ledge running along a face — no rail, no roof.
void stamp_cornice(MacroGrid& g, SubField<CellType>& sm, int faceAirX, int y0,
                   int len, int walkZ) {
    for (int y = y0; y < y0 + len; ++y) {
        put_bits(g, sm, faceAirX, y, walkZ - 1, 6, kAllBits,
                 mats().dirty_concrete);
        put_bits(g, sm, faceAirX, y, walkZ - 1, 7, kAllBits,
                 mats().dirty_concrete);
    }
}

// A strip start BETWEEN lattice rows: rows sit 32 apart, a strip is 10 wide,
// so +7..+22 past a row never touches the next row's pylon (7x7 around ±3).
int strip_y(std::uint32_t& rng) {
    return lattice_coord(rnd(rng, 0, kLatticeDim - 1)) + 7 + rnd(rng, 0, 15);
}

void stamp_faces(MacroGrid& g, SubField<CellType>& sm, const Plan& p,
                 std::uint32_t& rng) {
    const int r = p.rot;
    // Serpentines: both chasm faces, the town faces (wall A's back and wall
    // C's), and the well interior.
    for (int i = 0; i < 2; ++i)
        stamp_serpentine(g, sm, r + p.tA, strip_y(rng), 123, 3);
    stamp_serpentine(g, sm, r + p.tA + p.gap - 2, strip_y(rng), 123, 3);
    stamp_serpentine(g, sm, r - 2, strip_y(rng), 123, p.zPlat);
    stamp_serpentine(g, sm, r + p.xc - 2, strip_y(rng), 123, p.zPlat);
    stamp_serpentine(g, sm, r + p.wellX, p.wellY, 123, 3);
    // Cornices: the slit's town-facing wall and the chasm faces, sparse.
    for (int i = 0; i < 3; ++i)
        stamp_cornice(g, sm, r + p.pSlit0, rnd(rng, 0, kDim - 40),
                      rnd(rng, 24, 40), p.zPlat + 8 + 16 * i);
    for (int i = 0; i < 2; ++i)
        stamp_cornice(g, sm, r + p.tA, rnd(rng, 0, kDim - 60),
                      rnd(rng, 32, 56), rnd(rng, 30, 110));
}

void stamp_roofs(MacroGrid& g, SubField<CellType>& sm,
                 const std::vector<Roof>& roofs) {
    for (const Roof& rf : roofs)
        for (int y = rf.y + 1; y < rf.y + rf.d - 1; ++y)
            for (int x = rf.x + 1; x < rf.x + rf.w - 1; ++x) {
                put_bits(g, sm, x, y, rf.z - 1, 6, kAllBits,
                         mats().dirty_concrete);
                put_bits(g, sm, x, y, rf.z - 1, 7, kAllBits,
                         mats().asbestos_slate);
            }
}

void stamp_lattice_spirals(MacroGrid& g, SubField<CellType>& sm) {
    auto clear_w = [&](int x, int y, int z) {
        const int wx = wrap_macro(x), wy = wrap_macro(y), wz = wrap_macro(z);
        g.clear_cell(wx, wy, wz);
        sm.drop_page(macro_index(wx, wy, wz));
    };
    // Z-crossing step profile: 4-atom sz=3 landing keeps win+Z open while 1:1 ramp reaches sz=7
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
                    for (int hz = 0; hz < 3; ++hz) clear_w(cx + fp.dx, cy + fp.dy, wz + hz);
                    const int fz = wrap_macro(wz - 1);
                    put_bits(g, sm, cx + fp.dx, cy + fp.dy, fz, 6, kAllBits, mats().dirty_concrete);
                    put_bits(g, sm, cx + fp.dx, cy + fp.dy, fz, 7, kAllBits, mats().tread);
                }
                for (const Flight& fl : kFlights) {
                    const int wz = walkZ + fl.dz;
                    for (int cs = 0; cs < 4; ++cs) {
                        const int fx = cx + fl.dx0 + fl.ux * cs;
                        const int fy = cy + fl.dy0 + fl.uy * cs;
                        for (int hz = 0; hz < 4; ++hz) clear_w(fx, fy, wz + hz);
                    }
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
    auto clear_w = [&](int x, int y, int z) {
        const int wx = wrap_macro(x), wy = wrap_macro(y), wz = wrap_macro(z);
        g.clear_cell(wx, wy, wz);
        sm.drop_page(macro_index(wx, wy, wz));
    };
    static constexpr int kHorizons[] = {0, 4, 8, 12};
    for (int k : kHorizons) {
        const int walkZ = 8 * k + 3;
        const int fz = wrap_macro(walkZ - 1);
        for (int ny = 0; ny < kLatticeDim; ++ny) {
            const int ay = lattice_coord(ny) + 2;
            for (int x = 0; x < kDim; ++x) {
                for (int hz = 0; hz < 3; ++hz) clear_w(x, ay, walkZ + hz);
                const bool wasSolid = s.solid(x, ay, fz);
                put_bits(g, sm, x, ay, fz, 7, wasSolid ? kAllBits : kGrateBars,
                         wasSolid ? mats().rubber_floor : mats().tread);
            }
        }
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int ax = lattice_coord(nx) - 2;
            for (int y = 0; y < kDim; ++y) {
                for (int hz = 0; hz < 3; ++hz) clear_w(ax, y, walkZ + hz);
                const bool wasSolid = s.solid(ax, y, fz);
                put_bits(g, sm, ax, y, fz, 7, wasSolid ? kAllBits : kGrateBars,
                         wasSolid ? mats().rubber_floor : mats().tread);
            }
        }
    }
}

void stamp_lattice_markers(MacroGrid& g, SubField<CellType>& sm) {
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            for (int z = 0; z < kDim; ++z)
                for (int dy = -kFastShaftR; dy <= kFastShaftR; ++dy)
                    for (int dx = -kFastShaftR; dx <= kFastShaftR; ++dx) {
                        const int x = wrap_macro(cx + dx), y = wrap_macro(cy + dy);
                        g.clear_cell(x, y, z);
                        sm.drop_page(macro_index(x, y, z));
                    }
        }
    }
}

} // namespace

std::uint32_t blame_doorways(int /*number*/, std::uint32_t /*seed*/,
                             std::vector<Doorway>& /*out*/) {
    return 0;
}

void blame_declare_rules(World& world, int /*number*/, const FloorSpec& /*spec*/,
                         std::uint32_t /*seed*/) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kBlameGravity;
}

void blame_apply_rules(World& /*world*/, int /*number*/, const FloorSpec& /*spec*/,
                       std::uint32_t /*seed*/) {
}

void generate_blame_floor(World& world, int number, const FloorSpec& /*spec*/,
                          std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();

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
    carve_bores(s, p, carveRng);
    sculpt_pipes(s, p, carveRng);
    std::vector<Roof> roofs;
    sculpt_town(s, p, townRng, roofs);
    carve_labyrinth(s, p, mazeRng);
    std::vector<std::uint8_t> extAir;
    collect_exterior_air(s, extAir);
    NodeInfo nodes[kLatticeDim][kLatticeDim];
    sculpt_lattice(s, p, nodes);
    std::vector<ArrivalDrift> drifts;
    carve_arrival_drifts(s, extAir, drifts);

    sm.reserve_pages(200000);
    stamp_sculpt(g, sm, s);

    stamp_bridges(g, sm, s, p, deckRng);
    stamp_catwalks(g, sm, s, nodes);
    stamp_faces(g, sm, p, faceRng);
    stamp_roofs(g, sm, roofs);
    stamp_drift_catwalks(g, sm, s, drifts);
    stamp_lattice_spirals(g, sm);
    stamp_lattice_arteries(g, sm, s);
    stamp_lattice_markers(g, sm);
}

std::uint32_t blame_rooms(int /*number*/, std::uint32_t /*seed*/,
                          FloorRooms& out, const FloorSpec* /*spec*/) {
    std::int16_t declared[kVerbCount] = {};
    declared[kVerbShelter] = 10;
    std::uint32_t n = 0;
    for (int ny = 0; ny < kLatticeDim; ++ny)
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx), cy = lattice_coord(ny);
            for (int k = 0; k < 16; ++k) {
                const RoomBox box{static_cast<std::uint8_t>(wrap_macro(cx - 2)),
                                  static_cast<std::uint8_t>(wrap_macro(cy - 2)),
                                  static_cast<std::uint8_t>(8 * k + 3),
                                  5, 5, 2};
                if (room_declare(out, &box, 1, kRoomTagHermetic, /*owner=*/0,
                                 declared) != kNoRoom)
                    ++n;
            }
        }
    return n;
}

} // namespace giga::game
