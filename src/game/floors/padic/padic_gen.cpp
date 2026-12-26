#include "core/rng.h"
#include "core/wrap.h"
#include "game/floors/padic/padic.h"

#include "world/destruct.h"
#include "world/lattice.h"
#include "world/materials.h"

#include <cstdio>
#include "world/subfield.h"
#include "world/matter_stamp.h"
#include "world/types.h"
#include "world/world.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <vector>

namespace giga::game {

namespace {

struct PadicMats {
    CellType alcohol;
    CellType asbestos_slate;
    CellType asphalt;
    CellType blood;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_steel;
    CellType fuel;
    CellType glass;
    CellType lino;
    CellType painted_concrete;
    CellType painted_wood;
    CellType parquet;
    CellType pipe_metal;
    CellType plaster;
    CellType rubber_floor;
    CellType rubble;
    CellType rubble_concrete;
    CellType rubble_glass;
    CellType rubble_plaster;
    CellType rust;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType urine;
    CellType wallpaper;
    CellType water;
    CellType white_ceramic_tile;
    CellType wood;
};

const PadicMats& mats() {
    static const PadicMats m{
        material_row("alcohol"),
        material_row("asbestos_slate"),
        material_row("asphalt"),
        material_row("blood"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_steel"),
        material_row("fuel"),
        material_row("glass"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("painted_wood"),
        material_row("parquet"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubber_floor"),
        material_row("rubble"),
        material_row("rubble_concrete"),
        material_row("rubble_glass"),
        material_row("rubble_plaster"),
        material_row("rust"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("urine"),
        material_row("wallpaper"),
        material_row("water"),
        material_row("white_ceramic_tile"),
        material_row("wood")};
    return m;
}

inline constexpr int kStorey = 3;
inline constexpr int kLastBase = 123;
inline constexpr int kCeilW = 6;
inline constexpr int kFloorW = 7;

inline constexpr int kBasementTopZ = 35;
inline constexpr int kHiveTopZ = 89;

inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kWallY3 = 0x00000000FF000000ull;
inline constexpr std::uint64_t kWallX3 = 0x0808080808080808ull;
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kEntryX04 = 0x1F1F1F1F1F1F1F1Full;
inline constexpr std::uint64_t kBeamCenter = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kEdgeRing = 0xFF818181818181FFull;

inline constexpr int kCorr0 = kLatticeHalf;

inline std::uint32_t lcg(std::uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}
inline int rnd(std::uint32_t& s, int lo, int hi) {
    return lo + static_cast<int>(lcg(s) % static_cast<std::uint32_t>(hi - lo + 1));
}

struct PlanWall {
    std::uint8_t axis;
    std::uint8_t c;
    std::uint8_t a0;
    std::uint8_t len;
    std::uint8_t kind;
};
struct PlanStair {
    std::uint8_t x, y;
};
struct Rect {
    int x0, x1, y0, y1;
};
enum : std::uint8_t {
    kLeafDwelling = 0,
    kLeafToilet = 1,
    kLeafKitchen = 2,
    kLeafStrip = 3,
};
struct PlanRoom {
    Rect r;
    std::uint8_t leaf;
};

struct AtriumCollapse {
    std::size_t roomIdx;
    int bLo;
    int bHi;
};

struct StashDoor {
    std::size_t roomIdx;
    int doorX;
    int doorY;
};

struct SecretChamber {
    std::size_t roomIdx;
    int b;
    std::uint8_t kind;
    int doorX;
    int doorY;
};

struct Plan {
    std::vector<PlanWall> walls;
    std::vector<Doorway> doors;
    std::vector<PlanStair> stairs;
    std::vector<PlanRoom> rooms;
    std::vector<AtriumCollapse> atriums;
    std::vector<SecretChamber> secrets;
    std::vector<StashDoor> stashDoors;
    std::vector<CellType> floorMat;
    std::vector<std::uint8_t> cellKind;
    std::vector<std::uint16_t> cellRoom;
    std::vector<std::uint8_t> grate;
    std::vector<std::uint8_t> opening;
    std::vector<std::uint8_t> blockOf;
};

inline std::uint8_t w8(int c) { return static_cast<std::uint8_t>(wrap_macro(c)); }
inline std::size_t p2(int x, int y) {
    return static_cast<std::size_t>(wrap_macro(y)) * kMacroDim + wrap_macro(x);
}

void add_wall(Plan& p, int axis, int c, int a0, int a1, std::uint8_t kind = 0) {
    p.walls.push_back({static_cast<std::uint8_t>(axis), w8(c), w8(a0),
                       static_cast<std::uint8_t>(a1 - a0 + 1), kind});
}
SubMask wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

void add_door(Plan& p, int x, int y, int axis) {
    p.doors.push_back({w8(x), w8(y), 0, 2, static_cast<std::uint8_t>(axis),
                       wall_section(axis)});
    p.opening[p2(x, y)] = 1;
}

void bsp(Plan& p, std::uint32_t& rng, Rect r, int minSpan, bool doors,
         std::vector<Rect>& leaves) {
    const int w = r.x1 - r.x0, h = r.y1 - r.y0;
    const bool canX = w >= 2 * minSpan, canY = h >= 2 * minSpan;
    if (!canX && !canY) {
        leaves.push_back(r);
        return;
    }
    bool splitX = canX;
    if (canX && canY) splitX = w > h || (w == h && (lcg(rng) & 1u));
    if (splitX) {
        const int s = r.x0 + minSpan + rnd(rng, 0, w - 2 * minSpan);
        add_wall(p, 0, s, r.y0, r.y1);
        if (doors) add_door(p, s, rnd(rng, r.y0 + 1, r.y1 - 1), 0);
        bsp(p, rng, {r.x0, s, r.y0, r.y1}, minSpan, doors, leaves);
        bsp(p, rng, {s, r.x1, r.y0, r.y1}, minSpan, doors, leaves);
    } else {
        const int s = r.y0 + minSpan + rnd(rng, 0, h - 2 * minSpan);
        add_wall(p, 1, s, r.x0, r.x1);
        if (doors) add_door(p, rnd(rng, r.x0 + 1, r.x1 - 1), s, 1);
        bsp(p, rng, {r.x0, r.x1, r.y0, s}, minSpan, doors, leaves);
        bsp(p, rng, {r.x0, r.x1, s, r.y1}, minSpan, doors, leaves);
    }
}

bool room_near_hub(const Rect& r) {
    for (int y = r.y0; y <= r.y1; ++y)
        for (int x = r.x0; x <= r.x1; ++x)
            if (fast_hub_near(x, y) >= 0) return true;
    return false;
}

void fill_mat(Plan& p, const Rect& r, CellType mat, bool interiorOnly) {
    const int pad = interiorOnly ? 1 : 0;
    for (int y = r.y0 + pad; y <= r.y1 - pad; ++y)
        for (int x = r.x0 + pad; x <= r.x1 - pad; ++x)
            p.floorMat[p2(x, y)] = mat;
}

void mark_room(Plan& p, const Rect& r, std::uint8_t kind, std::uint16_t rid) {
    for (int y = r.y0 + 1; y <= r.y1 - 1; ++y)
        for (int x = r.x0 + 1; x <= r.x1 - 1; ++x) {
            const std::size_t i2 = p2(x, y);
            p.cellKind[i2] = kind;
            p.cellRoom[i2] = rid;
        }
}

void furnish_apartment(Plan& p, std::uint32_t& rng, const Rect& apt,
                       const Rect& block) {
    std::vector<Rect> rooms;
    bsp(p, rng, apt, 5, true, rooms);
    for (int pass = 0; pass < 2 && pass < static_cast<int>(rooms.size()); ++pass) {
        std::size_t best = 0;
        std::int32_t bestArea = 0x7FFFFFFF;
        for (std::size_t i = 0; i < rooms.size(); ++i) {
            const std::int32_t a = (rooms[i].x1 - rooms[i].x0) *
                                   (rooms[i].y1 - rooms[i].y0);
            if (a < bestArea) { bestArea = a; best = i; }
        }
        fill_mat(p, rooms[best], mats().lino, true);
        const bool hubView = pass == 0 && room_near_hub(rooms[best]);
        const std::uint8_t leaf = hubView ? kLeafDwelling
                                          : (pass == 0 ? kLeafToilet
                                                       : kLeafKitchen);
        p.rooms.push_back({rooms[best], leaf});
        mark_room(p, rooms[best], hubView ? 1 : (pass == 0 ? 2 : 3),
                  static_cast<std::uint16_t>(p.rooms.size()));
        rooms.erase(rooms.begin() + static_cast<std::ptrdiff_t>(best));
    }
    for (const Rect& r : rooms) {
        p.rooms.push_back({r, kLeafDwelling});
        mark_room(p, r, 1, static_cast<std::uint16_t>(p.rooms.size()));
    }
    std::size_t stashRoom = 0;
    for (const Rect& r : rooms) {
        for (std::size_t i = p.rooms.size(); i > 0; --i) {
            if (p.rooms[i - 1].leaf == kLeafDwelling &&
                p.rooms[i - 1].r.x0 == r.x0 && p.rooms[i - 1].r.x1 == r.x1 &&
                p.rooms[i - 1].r.y0 == r.y0 && p.rooms[i - 1].r.y1 == r.y1) {
                stashRoom = i - 1;
                break;
            }
        }
        if (stashRoom != 0) break;
    }
    struct Edge { int axis, c, lo, hi; };
    Edge cand[4];
    int n = 0;
    if (apt.x0 == block.x0) cand[n++] = {0, apt.x0, apt.y0, apt.y1};
    if (apt.x1 == block.x1) cand[n++] = {0, apt.x1, apt.y0, apt.y1};
    if (apt.y0 == block.y0) cand[n++] = {1, apt.y0, apt.x0, apt.x1};
    if (apt.y1 == block.y1) cand[n++] = {1, apt.y1, apt.x0, apt.x1};
    if (n == 0) cand[n++] = {0, apt.x0, apt.y0, apt.y1};
    const Edge e = cand[lcg(rng) % static_cast<std::uint32_t>(n)];
    const int at = rnd(rng, e.lo + 1, e.hi - 1);
    if (e.axis == 0) {
        add_door(p, e.c, at, 0);
        if (stashRoom != 0) p.stashDoors.push_back({stashRoom, e.c, at});
    } else {
        add_door(p, at, e.c, 1);
        if (stashRoom != 0) p.stashDoors.push_back({stashRoom, at, e.c});
    }
}

bool is_room_excluded_at(const Plan& p, std::size_t ridx, int b) {
    for (const AtriumCollapse& ac : p.atriums) {
        if (ac.roomIdx == ridx && b >= ac.bLo && b <= ac.bHi) return true;
    }
    for (const SecretChamber& sc : p.secrets) {
        if (sc.roomIdx == ridx && b == sc.b) return true;
    }
    return false;
}

inline bool is_lattice_shaft_cell(int x, int y) {
    return (wrap_macro(x) & 31) == 16 && (wrap_macro(y) & 31) == 16;
}

bool is_torus_well(int x, int y) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            if (((nx & 1) == 0) && ((ny & 1) == 0)) continue;
            const int cx = lattice_coord(nx);
            if ((wx == cx || wx == wrap_macro(cx + 1)) &&
                (wy == cy || wy == wrap_macro(cy + 1))) {
                return true;
            }
        }
    }
    return false;
}

void build_plan(Plan& p, std::uint32_t seed, int number) {
    p.floorMat.assign(static_cast<std::size_t>(kMacroDim) * kMacroDim, mats().terrazzo);
    p.cellKind.assign(p.floorMat.size(), 0);
    p.cellRoom.assign(p.floorMat.size(), 0);
    p.grate.assign(p.floorMat.size(), 0);
    p.opening.assign(p.floorMat.size(), 0);
    p.blockOf.assign(p.floorMat.size(), 0xFF);
    std::uint32_t rng = hash_u32(seed ^
                             (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                             0x7AD1Cu);
    if (rng == 0) rng = 0x7AD1Cu;

    for (int i = 0; i < kLatticeDim; ++i) {
        const int c = kCorr0 + i * kLatticeSpacing;
        for (int t = 0; t < kMacroDim; ++t) {
            if (t % 16 == 8 || t % 16 == 9) {
                p.grate[p2(t, c)] = p.grate[p2(t, c + 1)] = 1;
                p.grate[p2(c, t)] = p.grate[p2(c + 1, t)] = 1;
            }
        }
    }

    std::vector<std::pair<std::size_t, int>> stripDoors;
    for (int bj = 0; bj < kLatticeDim; ++bj) {
        for (int bi = 0; bi < kLatticeDim; ++bi) {
            const int bx = kCorr0 + bi * kLatticeSpacing + 2;
            const int by = kCorr0 + bj * kLatticeSpacing + 2;
            const Rect block{bx, bx + 29, by, by + 29};
            const std::uint8_t bIdx =
                static_cast<std::uint8_t>(bj * kLatticeDim + bi);
            for (int y = block.y0; y <= block.y1; ++y)
                for (int x = block.x0; x <= block.x1; ++x) {
                    p.floorMat[p2(x, y)] = mats().parquet;
                    p.blockOf[p2(x, y)] = bIdx;
                }
            add_wall(p, 0, block.x0, block.y0, block.y1, 1);
            add_wall(p, 0, block.x1, block.y0, block.y1, 1);
            add_wall(p, 1, block.y0, block.x0, block.x1, 1);
            add_wall(p, 1, block.y1, block.x0, block.x1, 1);

            Rect main = block;
            const bool hasStair = ((bi + bj) & 1) == 0;
            if (hasStair) {
                const int sx = bx + 13;
                p.stairs.push_back({w8(sx), w8(by + 1)});
                add_wall(p, 1, by + 3, block.x0, block.x1, 3);
                add_wall(p, 0, sx - 1, by, by + 3, 2);
                add_wall(p, 0, sx + 4, by, by + 3, 2);
                p.opening[p2(sx, by)] = 1;
                for (int ly = by + 1; ly <= by + 2; ++ly)
                    for (int lx = sx; lx <= sx + 3; ++lx) {
                        p.floorMat[p2(lx, ly)] = 0;
                        p.cellKind[p2(lx, ly)] = 5;
                    }
                std::vector<Rect> strip;
                bsp(p, rng, {block.x0, sx - 1, by, by + 3}, 6, true, strip);
                bsp(p, rng, {sx + 4, block.x1, by, by + 3}, 6, true, strip);
                for (const Rect& s : strip) {
                    const int at = rnd(rng, s.x0 + 1, s.x1 - 1);
                    add_door(p, at, by, 1);
                    fill_mat(p, s, mats().rubber_floor, true);
                    p.rooms.push_back({s, kLeafStrip});
                    const std::size_t idx = p.rooms.size() - 1u;
                    mark_room(p, s, 4, static_cast<std::uint16_t>(p.rooms.size()));
                    stripDoors.emplace_back(idx, at);
                }
                main.y0 = by + 3;
            }

            std::vector<Rect> apts;
            bsp(p, rng, main, 9, false, apts);
            for (const Rect& a : apts) furnish_apartment(p, rng, a, block);
        }
    }

    static constexpr int kAtriumBands[4][2] = {
        {12, 30},
        {33, 54},
        {57, 78},
        {81, 102},
    };
    int atriumCount = 0;
    for (std::size_t i = 0; i < p.rooms.size() && atriumCount < 4; ++i) {
        const PlanRoom& pr = p.rooms[i];
        if (pr.leaf != kLeafDwelling) continue;
        if ((pr.r.x1 - pr.r.x0) < 6 || (pr.r.y1 - pr.r.y0) < 6) continue;
        if (room_near_hub(pr.r)) continue;
        const int wantQuad = atriumCount;
        const int qx = (wrap_macro(pr.r.x0) >= 64) ? 1 : 0;
        const int qy = (wrap_macro(pr.r.y0) >= 64) ? 1 : 0;
        if ((qy * 2 + qx) != wantQuad) continue;
        p.atriums.push_back({i, kAtriumBands[atriumCount][0], kAtriumBands[atriumCount][1]});
        ++atriumCount;
    }

    static constexpr int kS1Storeys[5] = {3, 6, 12, 45, 78};
    static constexpr int kS2Storeys[2] = {9, 21};
    int s1Placed = 0;
    int s2Placed = 0;
    bool s3Placed = false;
    for (const auto& [ridx, dx] : stripDoors) {
        const PlanRoom& pr = p.rooms[ridx];
        if (room_near_hub(pr.r)) continue;
        if (s1Placed < 5) {
            p.secrets.push_back({ridx, kS1Storeys[s1Placed], 1u, dx, pr.r.y0});
            ++s1Placed;
        } else if (s2Placed < 2) {
            p.secrets.push_back({ridx, kS2Storeys[s2Placed], 2u, dx, pr.r.y0});
            ++s2Placed;
        } else if (!s3Placed) {
            p.secrets.push_back({ridx, 39, 3u, dx, pr.r.y0});
            s3Placed = true;
            break;
        }
    }
}

void stamp_sandwich(MacroGrid& g, SubField<CellType>& sm, const Plan& p,
                    int zc) {
    const bool basement = zc <= kBasementTopZ;
    const bool attic = zc > kHiveTopZ;
    const std::uint32_t storeyIdx = static_cast<std::uint32_t>(zc / kStorey);
    const int bAbove = (zc == kMacroDim - 1) ? 0 : (zc + 1);
    const int bBelow = (zc == kMacroDim - 1) ? kLastBase : (zc - 2);

    for (int y = 0; y < kMacroDim; ++y) {
        for (int x = 0; x < kMacroDim; ++x) {
            if (is_lattice_shaft_cell(x, y) || fast_hub_near(x, y) >= 0) continue;
            const std::size_t i2 = p2(x, y);
            const CellType mat = p.floorMat[i2];
            if (mat == 0) continue;

            if (zc == kMacroDim - 1 && is_torus_well(x, y)) {
                put_bits(g, sm, x, y, zc, kFloorW, kEdgeRing, mats().tread);
                continue;
            }

            const std::uint16_t rid = p.cellRoom[i2];
            if (rid > 0u) {
                const std::size_t ridx = static_cast<std::size_t>(rid - 1u);
                bool inAtrium = false;
                for (const AtriumCollapse& ac : p.atriums) {
                    if (ac.roomIdx == ridx && bAbove > ac.bLo && bAbove <= ac.bHi) {
                        inAtrium = true;
                        break;
                    }
                }
                if (inAtrium) {
                    const Rect& r = p.rooms[ridx].r;
                    const int dxR = x - r.x0;
                    const int dyR = y - r.y0;
                    const bool onDiag = (dxR == dyR) || (dxR + dyR == (r.x1 - r.x0));
                    const bool onEdge = (x == r.x0 + 1 || x == r.x1 - 1 ||
                                         y == r.y0 + 1 || y == r.y1 - 1);
                    if (onDiag && ((bAbove & 1) == 0)) {
                        const std::uint64_t diagPat =
                            (dxR == dyR) ? 0xC0E070381C0E0703ull
                                         : 0x03070E1C3870E0C0ull;
                        put_bits(g, sm, x, y, zc, kFloorW, diagPat,
                                 mats().dirty_concrete);
                    } else if (onEdge) {
                        put_bits(g, sm, x, y, zc, kFloorW, kBeamCenter,
                                 mats().rust);
                    } else if (x == (r.x0 + r.x1) / 2) {
                        put_bits(g, sm, x, y, zc, kFloorW, kWallX34,
                                 mats().rust);
                    } else if ((bAbove & 1) != 0 &&
                               (dyR == 0 || dxR == 0)) {
                        put_bits(g, sm, x, y, zc, kFloorW, 0x000000003C3C0000ull,
                                 mats().wood);
                    }
                    continue;
                }

                for (const SecretChamber& sc : p.secrets) {
                    if (sc.kind == 3u && sc.roomIdx == ridx && bBelow == sc.b) {
                        const Rect& r = p.rooms[ridx].r;
                        const bool isHatch =
                            (x == (r.x0 + r.x1) / 2) && (y == (r.y0 + r.y1) / 2);
                        put_bits(g, sm, x, y, zc, kFloorW, kAllBits,
                                 isHatch ? mats().tread : mats().lino);
                        goto next_cell;
                    }
                }
            }

            if (p.grate[i2]) {
                put_bits(g, sm, x, y, zc, kFloorW, kGrateBars, mats().tread);
                continue;
            }
            {
                const std::uint8_t ck = p.cellKind[i2];
                const std::uint32_t rh = hash_u32(
                    static_cast<std::uint32_t>(rid) * 0x9E3779B9u ^
                    storeyIdx * 0x85EBCA6Bu ^
                    static_cast<std::uint32_t>(p.blockOf[i2]) * 2654435761u);
                CellType floorMat = mat;
                CellType ceilMat = mats().plaster;
                bool fragileFloor = false;
                if (basement) {
                    ceilMat = mats().dirty_concrete;
                    if (ck == 0 || ck == 4) {
                        floorMat = mats().dirty_concrete;
                    } else {
                        floorMat = (rh & 1u) != 0u ? mats().rubber_floor
                                                   : mats().dirty_concrete;
                    }
                } else if (attic) {
                    ceilMat = mats().asbestos_slate;
                    floorMat = (ck == 0) ? mats().tread
                                         : ((rh & 1u) != 0u ? mats().concrete
                                                            : mats().tread);
                } else if (ck == 0) {
                    floorMat = mats().terrazzo;
                    ceilMat = mats().painted_concrete;
                } else if (ck == 1) {
                    fragileFloor = (rh % 3u) == 0u;
                    floorMat = fragileFloor
                        ? ((rh & 4u) != 0u ? mats().plaster : mats().parquet)
                        : ((rh % 3u) == 1u ? mats().lino : mats().parquet);
                } else if (ck == 2) {
                    floorMat = (rh & 1u) != 0u ? mats().white_ceramic_tile
                                               : mats().ceramic_tile;
                } else if (ck == 3) {
                    floorMat = (rh & 1u) != 0u ? mats().lino : mats().ceramic_tile;
                } else if (ck == 4) {
                    floorMat = (rh & 1u) != 0u ? mats().rubber_floor
                                               : mats().dirty_concrete;
                    ceilMat = mats().dirty_concrete;
                }
                put_bits(g, sm, x, y, zc, kFloorW, kAllBits, floorMat);
                if (!fragileFloor)
                    put_bits(g, sm, x, y, zc, kCeilW, kAllBits, ceilMat);
                if (ck == 0 && (zc == 2 || zc == 5 || zc == kMacroDim - 1 || (zc % 12) == 2)) {
                    const CellType hubMats[4] = {
                        mats().ceramic_tile,
                        mats().lino,
                        mats().door_steel,
                        mats().rust,
                    };
                    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                        std::uint8_t hx8 = 0u, hy8 = 0u;
                        fast_hub_cell(hub, hx8, hy8);
                        const int dxH = wrap_delta(static_cast<int>(hx8), x, kMacroDim);
                        const int dyH = wrap_delta(static_cast<int>(hy8), y, kMacroDim);
                        const int adx = dxH < 0 ? -dxH : dxH;
                        const int ady = dyH < 0 ? -dyH : dyH;
                        if (ady == 0 && adx >= 2 && adx <= 10) {
                            put_bits(g, sm, x, y, zc, kFloorW, kWallY34, hubMats[hub]);
                            put_bits(g, sm, x, y, zc, kCeilW, kWallY34, hubMats[hub]);
                        } else if (adx == 0 && ady >= 2 && ady <= 10) {
                            put_bits(g, sm, x, y, zc, kFloorW, kWallX34, hubMats[hub]);
                            put_bits(g, sm, x, y, zc, kCeilW, kWallX34, hubMats[hub]);
                        }
                    }
                }
            }
        next_cell:;
        }
    }
}

void stamp_walls(MacroGrid& g, SubField<CellType>& sm, const Plan& p, int b,
                 std::uint32_t floorSalt) {
    const bool basement = b <= kBasementTopZ;
    const bool attic = b > kHiveTopZ;
    const std::uint32_t storeyIdx = static_cast<std::uint32_t>(b / kStorey);
    for (const PlanWall& w : p.walls) {
        const std::uint64_t pat = w.axis == 0 ? kWallX34 : kWallY34;
        for (int k = 0; k < w.len; ++k) {
            const int x = w.axis == 0 ? w.c : wrap_macro(w.a0 + k);
            const int y = w.axis == 0 ? wrap_macro(w.a0 + k) : w.c;
            if (is_lattice_shaft_cell(x, y) || fast_hub_near(x, y) >= 0) continue;
            const std::size_t i2 = p2(x, y);
            const bool gap = p.opening[i2] != 0;

            bool sealSecretS1 = false;
            bool sealSecretS2 = false;
            bool sealSecretS3 = false;
            bool sealStash = false;
            if (gap) {
                for (const SecretChamber& sc : p.secrets) {
                    if (sc.b == b && wrap_macro(sc.doorX) == wrap_macro(x) &&
                        wrap_macro(sc.doorY) == wrap_macro(y)) {
                        if (sc.kind == 1u) sealSecretS1 = true;
                        else if (sc.kind == 2u) sealSecretS2 = true;
                        else if (sc.kind == 3u) sealSecretS3 = true;
                        break;
                    }
                }
                if (!sealSecretS1 && !sealSecretS2 && !sealSecretS3) {
                    for (const StashDoor& sd : p.stashDoors) {
                        if (b == 42 && (sd.roomIdx % 13u) == 0u &&
                            wrap_macro(sd.doorX) == wrap_macro(x) &&
                            wrap_macro(sd.doorY) == wrap_macro(y)) {
                            sealStash = true;
                            break;
                        }
                    }
                }
            }

            if (sealStash) {
                const std::uint64_t thin = w.axis == 0 ? kWallX3 : kWallY3;
                for (int wz = 0; wz < 8; ++wz) {
                    put_bits(g, sm, x, y, b, wz, thin,
                             wz < 2 ? mats().wood : mats().plaster);
                    put_bits(g, sm, x, y, b + 1, wz, thin,
                             wz < 2 ? mats().wood : mats().plaster);
                }
                continue;
            }

            if (sealSecretS1) {
                const std::uint64_t thin = w.axis == 0 ? kWallX3 : kWallY3;
                for (int wz = 0; wz < 8; ++wz) {
                    put_bits(g, sm, x, y, b, wz, thin, mats().plaster);
                    if (wz == 1 || wz == 6) {
                        put_bits(g, sm, x, y, b + 1, wz, thin, mats().glass);
                    } else if (wz == 7) {
                        put_bits(g, sm, x, y, b + 1, wz, thin, mats().tread);
                    } else {
                        put_bits(g, sm, x, y, b + 1, wz, thin, mats().plaster);
                    }
                }
                put_bits(g, sm, x, y, b + 2, 0, thin, mats().tin);
                for (int wz = 1; wz < 6; ++wz)
                    put_bits(g, sm, x, y, b + 2, wz, pat, mats().painted_concrete);
                put_bits(g, sm, x, wrap_macro(y - 1), b, 0,
                         0x0000000000001818ull, mats().rubble);
                put_bits(g, sm, x, wrap_macro(y - 1), b, 0,
                         0x0042240000240000ull, mats().rubble_glass);
                for (int wz = 0; wz < 6; ++wz)
                    put_bits(g, sm, x, wrap_macro(y - 1), b, wz,
                             0x0000000000000003ull,
                             wz < 3 ? mats().rust : mats().pipe_metal);
                continue;
            }

            if (sealSecretS2) {
                const std::uint64_t thin = w.axis == 0 ? kWallX3 : kWallY3;
                if (b >= kStorey) {
                    put_bits(g, sm, x, y, b - 1, kFloorW, kAllBits,
                             mats().asphalt);
                    put_bits(g, sm, x, wrap_macro(y - 1), b - 1, kFloorW,
                             kAllBits, mats().asphalt);
                }
                for (int wz = 0; wz < 8; ++wz) {
                    put_bits(g, sm, x, y, b, wz, thin, mats().rust);
                    if (wz == 6) {
                        put_bits(g, sm, x, y, b + 1, wz, thin, mats().glass);
                    } else if (wz == 7) {
                        put_bits(g, sm, x, y, b + 1, wz, thin, mats().tread);
                    } else {
                        put_bits(g, sm, x, y, b + 1, wz, thin, mats().rust);
                    }
                }
                put_bits(g, sm, x, y, b + 2, 0, thin, mats().tin);
                for (int wz = 1; wz < 6; ++wz)
                    put_bits(g, sm, x, y, b + 2, wz, pat, mats().dirty_concrete);
                put_bits(g, sm, x, wrap_macro(y - 1), b, 0,
                         0x0000000000001818ull, mats().rust);
                put_bits(g, sm, x, wrap_macro(y - 1), b, 0,
                         0x0024420000000000ull, mats().rubble_glass);
                for (int wz = 0; wz < 5; ++wz)
                    put_bits(g, sm, x, wrap_macro(y - 1), b, wz,
                             0x00000000000000C0ull, mats().pipe_metal);
                continue;
            }

            if (sealSecretS3) {
                for (int wz = 0; wz < 8; ++wz) {
                    put_bits(g, sm, x, y, b, wz, pat, mats().brick);
                    put_bits(g, sm, x, y, b + 1, wz, pat, mats().brick);
                }
                for (int wz = 0; wz < 6; ++wz)
                    put_bits(g, sm, x, y, b + 2, wz, pat, mats().brick);
                continue;
            }

            const std::size_t i0 =
                w.axis == 0 ? p2(x - 1, y) : p2(x, y - 1);
            const std::size_t i1 =
                w.axis == 0 ? p2(x + 1, y) : p2(x, y + 1);
            const std::uint8_t k0 = p.cellKind[i0];
            const std::uint8_t k1 = p.cellKind[i1];
            const std::uint16_t rid =
                p.cellRoom[i0] != 0 ? p.cellRoom[i0] : p.cellRoom[i1];
            const std::uint32_t wh = hash_u32(
                static_cast<std::uint32_t>(rid) * 0x9E3779B9u ^
                storeyIdx * 0x85EBCA6Bu ^
                static_cast<std::uint32_t>(w.c) * 374761393u);

            bool communalBreach = false;
            const int breachK = 6 + static_cast<int>((wh >> 5) % 12u);
            if (!basement && !attic && w.kind == 1 && !gap &&
                ((storeyIdx + (floorSalt & 3u)) % 5u) == 2u &&
                (k == breachK || k == breachK + 1)) {
                communalBreach = true;
            }

            CellType wmat = mats().plaster;
            if (basement) {
                wmat = (w.kind == 2 || (wh & 1u) != 0u) ? mats().brick
                                                        : mats().dirty_concrete;
            } else if (attic) {
                wmat = (w.kind == 1 || w.kind == 2)
                    ? mats().painted_concrete
                    : ((wh & 1u) != 0u ? mats().tin : mats().asbestos_slate);
            } else if (w.kind == 1 || w.kind == 2) {
                wmat = mats().painted_concrete;
            } else if (k0 == 2 || k1 == 2 || k0 == 3 || k1 == 3) {
                wmat = (wh & 3u) != 0u ? mats().white_ceramic_tile
                                       : mats().ceramic_tile;
            } else if (w.kind == 3 || k0 == 4 || k1 == 4) {
                wmat = (wh & 1u) != 0u ? mats().dirty_concrete : mats().painted_wood;
            } else {
                wmat = (wh % 3u) != 0u ? mats().wallpaper : mats().plaster;
            }
            if (!gap && !communalBreach) {
                const CellType cur0 = g.cell(x, y, b);
                const CellType cur1 = g.cell(x, y, b + 1);
                const CellType mat0 = (cur0 != kCellAir) ? cur0 : wmat;
                const CellType mat1 = (cur1 != kCellAir) ? cur1 : wmat;
                for (int wz = 0; wz < 8; ++wz) {
                    put_bits(g, sm, x, y, b, wz, pat, mat0);
                    put_bits(g, sm, x, y, b + 1, wz, pat, mat1);
                }
                if (!basement && !attic && w.kind == 0 &&
                    (wh & 7u) == 3u && w.len > 2 && k > 0 && k < w.len - 1 &&
                    cur0 == kCellAir) {
                    const std::uint64_t chip =
                        0x0000000000307878ull >> static_cast<int>((wh >> 8) & 7u);
                    put_bits(g, sm, x, y, b, 0, chip & pat, mats().plaster);
                    put_bits(g, sm, x, y, b, 1, chip & pat, mats().rubble_plaster);
                }
            } else if (communalBreach) {
                for (int wz = 0; wz < 2; ++wz)
                    put_bits(g, sm, x, y, b, wz, pat,
                             wz == 1 ? mats().painted_wood : mats().rubble_concrete);
                put_bits(g, sm, x, y, b, 0, (~pat) & 0x0042240000244200ull,
                         mats().rubble_glass);
            }
            for (int wz = 0; wz < 6; ++wz)
                put_bits(g, sm, x, y, b + 2, wz, pat, wmat);
        }
    }

    if (b >= 6 && (storeyIdx % 4u) == (floorSalt & 3u)) {
        const std::uint32_t bh = hash_u32(floorSalt ^ (storeyIdx * 0x85EBCA6Bu));
        const int ci = static_cast<int>(bh & 3u);
        const int corrC = kCorr0 + ci * kLatticeSpacing;
        const int along = kCorr0 + static_cast<int>((bh >> 4) & 3u) * kLatticeSpacing + 6;
        const bool alongX = ((bh >> 8) & 1u) == 0u;
        const int rx = alongX ? wrap_macro(along) : wrap_macro(corrC);
        const int ry = alongX ? wrap_macro(corrC) : wrap_macro(along);
        if (fast_hub_near(rx, ry) < 0 && !is_lattice_shaft_cell(rx, ry) &&
            !is_torus_well(rx, ry) && p.grate[p2(rx, ry)] == 0u) {
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, rx, ry, b, wz,
                         wz < 2 ? 0x003C7E7E7E3C0000ull : 0x00003C3C3C000000ull,
                         (wz & 1) == 0 ? mats().rubble_concrete : mats().rubble);
            }
            const int gx = wrap_macro(rx + (alongX ? -1 : 0));
            const int gy = wrap_macro(ry + (alongX ? 0 : -1));
            if (fast_hub_near(gx, gy) < 0 && !is_lattice_shaft_cell(gx, gy) &&
                !is_torus_well(gx, gy) && p.grate[p2(gx, gy)] == 0u &&
                g.mask(gx, gy, b).empty()) {
                put_bits(g, sm, gx, gy, b, 0, 0x0042240000244200ull,
                         mats().rubble_glass);
            }
        }
    }

    if (b == 3 || b == 21 || b == 39 || b == 57) {
        for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
            std::uint8_t hx = 0u, hy = 0u;
            fast_hub_cell(hub, hx, hy);
            const int cx = static_cast<int>(hx);
            const int cy = static_cast<int>(hy);
            put_bits(g, sm, wrap_macro(cx + 4), cy, b + 2, 5, kWallX3,
                     mats().tin);
            put_bits(g, sm, wrap_macro(cx - 4), cy, b + 2, 5, kWallX3,
                     mats().tin);
            put_bits(g, sm, cx, wrap_macro(cy + 4), b + 2, 5, kWallY3,
                     mats().tin);
            put_bits(g, sm, cx, wrap_macro(cy - 4), b + 2, 5, kWallY3,
                     mats().tin);
        }
    }
}

void stamp_stair(World& world, MacroGrid& g, SubField<CellType>& sm,
                 const PlanStair& st, int b, std::uint32_t storeyHash) {
    const int X = st.x, Y = st.y;
    const bool basement = b <= kBasementTopZ;
    const bool attic = b > kHiveTopZ;
    const CellType treadMat = basement ? mats().dirty_concrete
                                       : (attic ? mats().tread : mats().terrazzo);
    const CellType baseMat = basement ? mats().dirty_concrete
                                      : (attic ? mats().rust : mats().concrete);
    for (int i = 1; i <= 11; ++i) {
        for (int dx = 0; dx < 2; ++dx) {
            const int SX = 5 + 2 * (i - 1) + dx;
            for (int SY = 0; SY < 8; ++SY)
                for (int L = i > 1 ? i - 2 : 0; L < i; ++L)
                    put_atom(world, X, Y, b, SX, SY, L,
                             L == i - 1 ? treadMat : baseMat);
        }
    }
    for (int SX = 27; SX < 32; ++SX)
        for (int SY = 0; SY < 16; ++SY)
            for (int L = 10; L < 12; ++L)
                put_atom(world, X, Y, b, SX, SY, L,
                         L == 11 ? treadMat : baseMat);
    for (int k = 1; k <= 11; ++k) {
        for (int dx = 0; dx < 2; ++dx) {
            const int SX = 27 - 2 * k + dx;
            for (int SY = 8; SY < 16; ++SY)
                for (int L = 10 + k; L < 12 + k; ++L)
                    put_atom(world, X, Y, b, SX, SY, L,
                             L == 11 + k ? treadMat : baseMat);
        }
    }
    for (int row = 0; row < 2; ++row) {
        put_bits(g, sm, X, Y + row, b + 2, kCeilW, kEntryX04, baseMat);
        put_bits(g, sm, X, Y + row, b + 2, kFloorW, kEntryX04,
                 basement ? mats().rubber_floor : treadMat);
    }
    if ((storeyHash & 7u) == 0u && b >= 6) {
        const bool onA = (storeyHash & 8u) == 0u;
        for (int i = 4; i <= 8; ++i) {
            for (int dx = 0; dx < 2; ++dx) {
                const int SX = onA ? 5 + 2 * (i - 1) + dx : 27 - 2 * i + dx;
                const int SY0 = onA ? 0 : 8;
                const int Lb = onA ? i : 12 + i;
                for (int SY = SY0; SY < SY0 + 8; ++SY)
                    for (int L = Lb; L < Lb + 6; ++L)
                        put_atom(world, X, Y, b, SX, SY, L, mats().rubble);
                for (int SY = SY0 + 3; SY < SY0 + 5; ++SY)
                    put_atom(world, X, Y, b, SX, SY, Lb + 6, mats().wood);
            }
        }
    }
}

}

void padic_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kPadicGravity;
}

void padic_apply_rules(World& world, int number, std::uint32_t seed) {
    Plan p;
    build_plan(p, seed, number);

    SubField<CellType>& subMat =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    auto pour_level = [&](int cx, int cy, int cz, float frac) {
        const std::size_t ci = macro_index(wrap_macro(cx), wrap_macro(cy), cz);
        const SubMask& m = world.grid().masks()[ci];
        int quanta = static_cast<int>(frac * kSubVoxels);
        for (int b = 0; b < kSubVoxels && quanta > 0; ++b) {
            if (m.test(b)) continue;
            if (const CellType* pg = subMat.page(ci); pg && pg[b] != kCellAir)
                continue;
            put_atom(world, cx, cy, cz, b & 7, (b >> 3) & 7, b >> 6, mats().water);
            --quanta;
        }
    };

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int cy = lattice_coord(ny);
            if (fast_hub_near(cx, cy) >= 0) continue;
            for (int z = 0; z <= 2; ++z) pour_level(cx, cy, z, 0.8f);
            pour_level(cx + 1, cy, 0, 0.45f);
            pour_level(cx, cy + 1, 0, 0.45f);
            pour_level(cx, cy, 3, 0.25f);
        }
    }
    for (const PlanStair& st : p.stairs)
        for (int row = 0; row < 2; ++row)
            for (int dx = 0; dx < 4; ++dx)
                pour_level(st.x + dx, st.y + row, 1, 0.5f);

    const std::uint32_t drainSalt =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x0D3A1E0u));
    for (int bj = 0; bj < kLatticeDim; ++bj) {
        for (int bi = 0; bi < kLatticeDim; ++bi) {
            const int bx = kCorr0 + bi * kLatticeSpacing + 2;
            const int by = kCorr0 + bj * kLatticeSpacing + 2;
            const std::uint32_t nh =
                hash_u32(drainSalt ^ (static_cast<std::uint32_t>(bj * kLatticeDim + bi) *
                                      0x9E3779B9u));
            const int px = bx + 4 + static_cast<int>((nh >> 4) & 15u);
            const int py = by + 4 + static_cast<int>((nh >> 12) & 15u);
            const int pz = static_cast<int>((nh >> 20) & 7u);
            const CellType drop = ((nh >> 28) & 3u) == 0u ? mats().urine
                                                          : mats().water;
            if (world.grid().cell(px, py, pz) != kCellAir) continue;
            for (int dz = 0; dz < 3; ++dz)
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx)
                        put_atom(world, px + dx, py + dy, pz + dz, 3, 3, 3, drop);
        }
    }

    auto smear_floor = [&](int tx, int ty, int tz, CellType liquid) {
        if (tz < kStorey || tz >= kMacroDim) return;
        const int wx = wrap_macro(tx);
        const int wy = wrap_macro(ty);
        if (world.grid().mask(wx, wy, tz - 1).empty()) return;
        const std::size_t ci = macro_index(wx, wy, tz);
        const SubMask& mask = world.grid().masks()[ci];
        const CellType* pg = subMat.page(ci);
        for (int sy = 2; sy <= 5; ++sy) {
            for (int sx = 2; sx <= 5; ++sx) {
                if (((sx + sy) & 1) != 0) continue;
                const int bit = (sy << 3) | sx;
                if (mask.test(bit)) continue;
                if (pg && pg[bit] != kCellAir) continue;
                put_atom(world, wx, wy, tz, sx, sy, 0, liquid);
            }
        }
    };

    for (const SecretChamber& sc : p.secrets) {
        const CellType trail =
            sc.kind == 1u ? mats().alcohol : mats().blood;
        smear_floor(sc.doorX, sc.doorY - 1, sc.b, trail);
        smear_floor(sc.doorX, sc.doorY - 2, sc.b, trail);
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int cy = lattice_coord(ny);
            if (fast_hub_near(cx, cy) >= 0) continue;
            if (((nx + ny) & 1) != 0) continue;
            smear_floor(cx + 1, cy, 3, mats().fuel);
            smear_floor(cx, cy + 1, 3, mats().fuel);
        }
    }

    static constexpr int kBaitLevels[4] = {3, 15, 27, 39};
    for (int k = 0; k < 4; ++k) {
        std::uint8_t hbx = 0u, hby = 0u;
        fast_hub_cell(k & 3, hbx, hby);
        const int bx = wrap_macro(static_cast<int>(hbx) + 10);
        const int by = wrap_macro(static_cast<int>(hby) + 1);
        const CellType spill = (k & 1) == 0 ? mats().fuel : mats().alcohol;
        smear_floor(bx, by, kBaitLevels[k], spill);
        smear_floor(bx + 1, by, kBaitLevels[k], spill);
    }

    static constexpr int kSkirmishLevels[4] = {21, 33, 45, 57};
    static constexpr int kSkirmishXY[4][2] = {
        {37, 17}, {61, 17}, {37, 81}, {101, 81},
    };
    for (int li = 0; li < 4; ++li) {
        const int sb = kSkirmishLevels[li];
        for (int si = 0; si < 4; ++si) {
            const CellType spill =
                ((li + si) & 1) == 0 ? mats().fuel : mats().alcohol;
            smear_floor(kSkirmishXY[si][0], kSkirmishXY[si][1], sb, spill);
            smear_floor(kSkirmishXY[si][0] + 1, kSkirmishXY[si][1], sb, spill);
        }
    }
}

void generate_padic_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);

    sm.clear();
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y)
            for (int x = 0; x < kMacroDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    Plan p;
    build_plan(p, seed, number);
    sm.reserve_pages(700000);

    const std::uint32_t floorSalt =
        hash_u32(seed ^
             (static_cast<std::uint32_t>(number) * 0x51ED270Bu));

    for (int b = 0; b <= kLastBase; b += kStorey) {
        const std::uint32_t sh = hash_u32(floorSalt ^ static_cast<std::uint32_t>(b));
        stamp_sandwich(g, sm, p, b + 2);
        stamp_walls(g, sm, p, b, floorSalt);
        for (std::size_t s = 0; s < p.stairs.size(); ++s)
            stamp_stair(world, g, sm, p.stairs[s], b,
                        hash_u32(sh ^ (0x57A12u + static_cast<std::uint32_t>(s))));
    }
    stamp_sandwich(g, sm, p, kMacroDim - 1);
    for (const PlanStair& st : p.stairs)
        for (int row = 0; row < 2; ++row) {
            put_bits(g, sm, st.x, st.y + row, kMacroDim - 1, kCeilW, kEntryX04,
                     mats().concrete);
            put_bits(g, sm, st.x, st.y + row, kMacroDim - 1, kFloorW, kEntryX04,
                     mats().tread);
        }
}

std::uint32_t padic_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out) {
    Plan p;
    build_plan(p, seed, number);
    std::uint32_t n = 0;
    for (int b = 0; b <= kLastBase; b += kStorey) {
        for (const Doorway& d : p.doors) {
            bool sealed = false;
            for (const SecretChamber& sc : p.secrets) {
                if (sc.b == b && wrap_macro(sc.doorX) == d.cx &&
                    wrap_macro(sc.doorY) == d.cy) {
                    sealed = true;
                    break;
                }
            }
            if (!sealed && b == 42) {
                for (const StashDoor& sd : p.stashDoors) {
                    if ((sd.roomIdx % 13u) == 0u &&
                        wrap_macro(sd.doorX) == d.cx &&
                        wrap_macro(sd.doorY) == d.cy) {
                        sealed = true;
                        break;
                    }
                }
            }
            if (sealed) continue;
            Doorway w = d;
            w.cz = static_cast<std::uint8_t>(b);
            w.h = 2;
            out.push_back(w);
            ++n;
        }
    }
    return n;
}

std::uint32_t padic_secrets(int number, std::uint32_t seed,
                            std::vector<PadicSecretSpot>& out) {
    Plan p;
    build_plan(p, seed, number);
    for (const SecretChamber& sc : p.secrets) {
        const Rect& r = p.rooms[sc.roomIdx].r;
        out.push_back(PadicSecretSpot{
            w8((r.x0 + r.x1) / 2),
            w8((r.y0 + r.y1) / 2),
            static_cast<std::uint8_t>(sc.b),
            sc.kind});
    }
    return static_cast<std::uint32_t>(p.secrets.size());
}

namespace {

template <class Visit>
void pd_room_plan(const Plan& p, Visit&& visit) {
    enum : std::uint8_t {
        kRoleDwelling = 0,
        kRoleToilet = 1,
        kRoleKitchen = 2,
        kRoleStrip = 3,
        kRoleBasementCollector = 4,
        kRoleBasementShaft = 5,
        kRoleCommunalKitchen = 6,
        kRoleBath = 7,
        kRoleLiqPost = 8,
        kRoleAtticLoft = 9,
        kRoleAtticWell = 10,
        kRoleAirlock = 11,
        kRoleStairLanding = 12,
        kRoleStash = 13,
        kRoleCount,
    };
    std::int16_t declared[kRoleCount][kVerbCount] = {};
    declared[kRoleDwelling][kVerbSleep] = 30;
    declared[kRoleToilet][kVerbToilet] = 20;
    declared[kRoleKitchen][kVerbEat] = 12;
    declared[kRoleStrip][kVerbStore] = 15;
    declared[kRoleKitchen][kVerbDrink] = 14;
    declared[kRoleToilet][kVerbDrink] = 10;
    declared[kRoleBasementCollector][kVerbStore] = 8;
    declared[kRoleBasementCollector][kVerbWork] = 6;
    declared[kRoleBasementShaft][kVerbWander] = 4;
    declared[kRoleCommunalKitchen][kVerbEat] = 24;
    declared[kRoleCommunalKitchen][kVerbDrink] = 20;
    declared[kRoleCommunalKitchen][kVerbSocial] = 10;
    declared[kRoleBath][kVerbToilet] = 14;
    declared[kRoleBath][kVerbDrink] = 8;
    declared[kRoleLiqPost][kVerbPatrol] = 12;
    declared[kRoleLiqPost][kVerbShelter] = 8;
    declared[kRoleAtticLoft][kVerbSleep] = 8;
    declared[kRoleAtticLoft][kVerbWander] = 6;
    declared[kRoleAtticWell][kVerbWander] = 8;
    declared[kRoleAirlock][kVerbShelter] = 10;
    declared[kRoleStairLanding][kVerbSocial] = 2;
    declared[kRoleStash][kVerbStore] = 10;

    std::uint16_t tags[kRoleCount] = {};
    tags[kRoleAirlock] = kRoomTagHermetic;
    tags[kRoleLiqPost] = kRoomTagHermetic;

    auto is_hermetic_cand = [&](std::size_t ri, int storeyB) -> bool {
        if (is_room_excluded_at(p, ri, storeyB)) return false;
        const Rect& r = p.rooms[ri].r;
        if ((r.x1 - r.x0 - 1) < 3 || (r.y1 - r.y0 - 1) < 3) return false;
        if (room_near_hub(r)) return false;
        for (int y = r.y0; y <= r.y1; ++y)
            for (int x = r.x0; x <= r.x1; ++x)
                if (is_lattice_shaft_cell(x, y)) return false;
        int openings = 0;
        int doorX = -1;
        int doorY = -1;
        for (int x = r.x0; x <= r.x1; ++x) {
            if (p.opening[p2(x, r.y0)] != 0u) {
                if (x == r.x0 || x == r.x1) return false;
                ++openings;
                doorX = wrap_macro(x);
                doorY = wrap_macro(r.y0);
            }
            if (p.opening[p2(x, r.y1)] != 0u) {
                if (x == r.x0 || x == r.x1) return false;
                ++openings;
                doorX = wrap_macro(x);
                doorY = wrap_macro(r.y1);
            }
        }
        for (int y = r.y0 + 1; y < r.y1; ++y) {
            if (p.opening[p2(r.x0, y)] != 0u) {
                ++openings;
                doorX = wrap_macro(r.x0);
                doorY = wrap_macro(y);
            }
            if (p.opening[p2(r.x1, y)] != 0u) {
                ++openings;
                doorX = wrap_macro(r.x1);
                doorY = wrap_macro(y);
            }
        }
        if (openings != 1) return false;
        for (const SecretChamber& sc : p.secrets) {
            if (sc.b == storeyB && wrap_macro(sc.doorX) == doorX &&
                wrap_macro(sc.doorY) == doorY)
                return false;
        }
        bool hasDoor = false;
        for (const Doorway& d : p.doors) {
            if (d.cx == doorX && d.cy == doorY) {
                hasDoor = true;
                break;
            }
        }
        return hasDoor;
    };

    constexpr std::size_t kNoPick = ~std::size_t{0};
    auto pick_hub_shelters = [&](int storeyB, std::size_t (&out)[kFastHubsPerFloor]) {
        for (int h = 0; h < kFastHubsPerFloor; ++h) out[h] = kNoPick;
        for (int h = 0; h < kFastHubsPerFloor; ++h) {
            std::uint8_t hx = 0u, hy = 0u;
            fast_hub_cell(h, hx, hy);
            int bestDist = 1 << 20;
            std::size_t bestRi = kNoPick;
            for (std::size_t ri = 0u; ri < p.rooms.size(); ++ri) {
                bool taken = false;
                for (int prev = 0; prev < h; ++prev)
                    if (out[prev] == ri) taken = true;
                if (taken || !is_hermetic_cand(ri, storeyB)) continue;
                const Rect& r = p.rooms[ri].r;
                const int mx = wrap_macro((r.x0 + r.x1) / 2);
                const int my = wrap_macro((r.y0 + r.y1) / 2);
                const int d = std::abs(wrap_delta(static_cast<int>(hx), mx, kMacroDim)) +
                              std::abs(wrap_delta(static_cast<int>(hy), my, kMacroDim));
                if (d < bestDist) {
                    bestDist = d;
                    bestRi = ri;
                }
            }
            out[h] = bestRi;
        }
    };
    auto in_picks = [&](const std::size_t (&picks)[kFastHubsPerFloor], std::size_t ri) {
        for (int h = 0; h < kFastHubsPerFloor; ++h)
            if (picks[h] == ri) return true;
        return false;
    };
    std::size_t airlockRooms[kFastHubsPerFloor];
    std::size_t liqPostRooms[kFastHubsPerFloor];
    pick_hub_shelters(kPadicGroundCoord, airlockRooms);
    pick_hub_shelters(21, liqPostRooms);

    std::int16_t declStair[kVerbCount] = {};
    declStair[kVerbSocial] = 2;
    for (int b = 0; b <= kLastBase; b += kStorey) {
        const bool basement = b <= kBasementTopZ;
        const bool attic = b > kHiveTopZ;
        for (const PlanStair& st : p.stairs) {
            const RoomBox landing{
                w8(static_cast<int>(st.x) - 2),
                w8(static_cast<int>(st.y) - 3),
                static_cast<std::uint8_t>(b),
                6u, 2u, static_cast<std::uint8_t>(kStorey)};
            visit(landing, 0u, declStair);
        }
        if (basement) {
            for (int bj = 0; bj < kLatticeDim; ++bj) {
                for (int bi = 0; bi < kLatticeDim; ++bi) {
                    const int bx = kCorr0 + bi * kLatticeSpacing + 2;
                    const int by = kCorr0 + bj * kLatticeSpacing + 2;
                    const RoomBox collector{
                        w8(bx + 17), w8(by - 2), static_cast<std::uint8_t>(b),
                        13u, 2u, static_cast<std::uint8_t>(kStorey)};
                    visit(collector, 0u, declared[kRoleBasementCollector]);
                }
            }
        }
        if (attic) {
            for (int bj = 0; bj < kLatticeDim; ++bj) {
                for (int bi = 0; bi < kLatticeDim; ++bi) {
                    const int bx = kCorr0 + bi * kLatticeSpacing + 2;
                    const int by = kCorr0 + bj * kLatticeSpacing + 2;
                    const RoomBox well{
                        w8(bx + 17), w8(by - 2), static_cast<std::uint8_t>(b),
                        13u, 2u, static_cast<std::uint8_t>(kStorey)};
                    visit(well, 0u, declared[kRoleAtticWell]);
                }
            }
        }
        for (std::size_t ri = 0u; ri < p.rooms.size(); ++ri) {
            if (is_room_excluded_at(p, ri, b)) continue;
            const PlanRoom& pr = p.rooms[ri];
            const int sx = pr.r.x1 - pr.r.x0 - 1;
            const int sy = pr.r.y1 - pr.r.y0 - 1;
            if (sx <= 0 || sy <= 0) continue;
            std::uint8_t role = pr.leaf;
            if (b == kPadicGroundCoord && in_picks(airlockRooms, ri)) {
                role = kRoleAirlock;
            } else if (b == 21 && in_picks(liqPostRooms, ri)) {
                role = kRoleLiqPost;
            } else if (basement) {
                role = pr.leaf == kLeafDwelling ? kRoleBasementShaft : kRoleStrip;
            } else if (attic) {
                role = kRoleAtticLoft;
            } else if (pr.leaf == kLeafKitchen &&
                       (pr.r.x1 - pr.r.x0) >= 8 && (pr.r.y1 - pr.r.y0) >= 8) {
                role = kRoleCommunalKitchen;
            } else if (pr.leaf == kLeafToilet &&
                       (pr.r.x1 - pr.r.x0) >= 7 && (pr.r.y1 - pr.r.y0) >= 7) {
                role = kRoleBath;
            }
            const std::uint16_t tag = tags[role];
            // Гермобокс строго по внутреннему воздуху (sz=2), чтобы щит покрыл плиту потолка b+2.
            const std::uint8_t boxSz =
                (tag & kRoomTagHermetic) != 0u ? 2u : static_cast<std::uint8_t>(kStorey);
            const RoomBox box{w8(pr.r.x0 + 1), w8(pr.r.y0 + 1),
                              static_cast<std::uint8_t>(b),
                              static_cast<std::uint8_t>(sx),
                              static_cast<std::uint8_t>(sy),
                              boxSz};
            visit(box, tag, declared[role]);
        }
    }
}

constexpr int kPdBodyAtoms = 4;
constexpr int kPdBodyRise = 8;
constexpr int kPdFootPad = 4;
constexpr int kPdFootSolid = 12;
constexpr int kPdFootSpots[5][2] = {{4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2}};
constexpr int kPdMobWide = 8;
constexpr int kPdMobTall = 16;
constexpr int kPdMobLeast = 4;
constexpr int kPdMobsPerStorey = 2;
constexpr int kPdMobTries = 16;
constexpr int kPdLiftClear = 8;

bool pd_pt_solid(const MacroGrid& g, const GravityFrame& f, const int (&foot)[3], int da,
                 int db, int du) {
    const int n = kMacroDim * kSubDim;
    int q[3] = {foot[0], foot[1], foot[2]};
    q[f.tanA] += da;
    q[f.tanB] += db;
    q[f.axis] += du * f.upSign;
    for (int& c : q) c = wrapi(c, n);
    return g.mask(q[0] / kSubDim, q[1] / kSubDim, q[2] / kSubDim)
        .test(sub_bit(q[0] % kSubDim, q[1] % kSubDim, q[2] % kSubDim));
}

bool pd_pt_footing(const World& world, const GravityFrame& f, const int (&foot)[3]) {
    const MacroGrid& g = world.grid();
    if (pd_pt_solid(g, f, foot, 0, 0, 0) || !pd_pt_solid(g, f, foot, 0, 0, -1)) return false;
    const int n = kMacroDim * kSubDim;
    const int fx = wrapi(foot[0], n);
    const int fy = wrapi(foot[1], n);
    const int fz = wrapi(foot[2], n);
    if (sub_material_at(world, fx / kSubDim, fy / kSubDim, fz / kSubDim,
                        fx % kSubDim, fy % kSubDim, fz % kSubDim) != kCellAir)
        return false;
    for (int sa = -kPdFootPad / 2; sa < 0; ++sa)
        for (int sb = -kPdFootPad / 2; sb < 0; ++sb) {
            int solid = 0;
            for (int da = sa; da < sa + kPdFootPad; ++da)
                for (int db = sb; db < sb + kPdFootPad; ++db)
                    if (pd_pt_solid(g, f, foot, da, db, -1)) ++solid;
            if (solid < kPdFootSolid) return false;
        }
    return true;
}

bool pd_pt_layer_free(const MacroGrid& g, const GravityFrame& f, const int (&foot)[3], int w,
                      int du) {
    for (int da = -w / 2; da <= w / 2; ++da)
        for (int db = -w / 2; db <= w / 2; ++db)
            if (pd_pt_solid(g, f, foot, da, db, du)) return false;
    return true;
}

bool pd_pt_stands(const World& world, const GravityFrame& f, const int (&foot)[3]) {
    if (!pd_pt_footing(world, f, foot)) return false;
    const MacroGrid& g = world.grid();
    for (int du = 0; du < kPdBodyRise; ++du)
        if (!pd_pt_layer_free(g, f, foot, kPdBodyAtoms, du)) return false;
    return true;
}

std::uint16_t pd_mob_fit(const MacroGrid& g, const GravityFrame& f, const int (&foot)[3]) {
    for (int w = kPdMobWide; w >= kPdMobLeast; w -= 2) {
        int h = 0;
        while (h < kPdMobTall && pd_pt_layer_free(g, f, foot, w, h)) ++h;
        if (h >= kPdMobLeast) return spawn_fit(w, h);
    }
    return 0;
}

bool pd_far_from_lift(int ca, int cb) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0, hb = 0;
        fast_hub_cell(hub, ha, hb);
        const int da = std::abs(wrap_delta(static_cast<int>(ha), ca, kMacroDim));
        const int db = std::abs(wrap_delta(static_cast<int>(hb), cb, kMacroDim));
        if (da < kPdLiftClear && db < kPdLiftClear) return false;
    }
    return true;
}

void pd_mark_box(std::vector<std::uint64_t>& bits, const RoomBox& box) {
    for (int dz = 0; dz < box.sz; ++dz)
        for (int dy = 0; dy < box.sy; ++dy)
            for (int dx = 0; dx < box.sx; ++dx) {
                const std::size_t ci = macro_index(wrap_macro(box.x + dx), wrap_macro(box.y + dy),
                                                   wrap_macro(box.z + dz));
                bits[ci >> 6] |= std::uint64_t{1} << (ci & 63u);
            }
}

std::uint32_t pd_room_resident(const World& world, const GravityFrame& f, const RoomBox& box,
                               std::uint32_t key, SpawnPoints& out) {
    const int o[3] = {box.x, box.y, box.z};
    const int s[3] = {box.sx, box.sy, box.sz};
    const std::uint32_t na = static_cast<std::uint32_t>(s[f.tanA]);
    const std::uint32_t cols = na * static_cast<std::uint32_t>(s[f.tanB]);
    if (cols == 0) return 0;
    std::uint32_t stride = cols * 618u / 1000u;
    if (stride == 0) stride = 1;
    while (std::gcd(stride, cols) != 1u) ++stride;
    const std::uint32_t start = hash_u32(key) % cols;
    const int rise = s[f.axis] * kSubDim;
    const int bottom = f.upSign > 0 ? o[f.axis] * kSubDim : o[f.axis] * kSubDim + rise - 1;
    for (std::uint32_t k = 0; k < cols; ++k) {
        const std::uint32_t col =
            static_cast<std::uint32_t>((start + static_cast<std::uint64_t>(k) * stride) % cols);
        const int ca = o[f.tanA] + static_cast<int>(col % na);
        const int cb = o[f.tanB] + static_cast<int>(col / na);
        if (fast_hub_near(ca, cb) >= 0) continue;
        int foot[3] = {};
        bool found = false;
        for (const auto& spot : kPdFootSpots) {
            for (int du = 0; du < rise && !found; ++du) {
                foot[f.tanA] = ca * kSubDim + spot[0];
                foot[f.tanB] = cb * kSubDim + spot[1];
                foot[f.axis] = bottom + du * f.upSign;
                found = pd_pt_stands(world, f, foot);
            }
            if (found) break;
        }
        if (!found) continue;
        return spawn_point(out, place_of_atoms(foot[0], foot[1], foot[2]), SpawnWho::Resident)
                   ? 1u
                   : 0u;
    }
    return 0;
}

std::uint32_t pd_mob_points(const World& world, const GravityFrame& f,
                            const std::vector<std::uint64_t>& roomBits, int number,
                            std::uint32_t seed, SpawnPoints& out) {
    const MacroGrid& g = world.grid();
    const int rise = kStorey * kSubDim;
    std::uint32_t placed = 0;
    for (int b = 0; b <= kLastBase; b += kStorey) {
        const int bottom = f.upSign > 0 ? b * kSubDim : b * kSubDim + rise - 1;
        for (int j = 0; j < kPdMobsPerStorey; ++j) {
            for (int t = 0; t < kPdMobTries; ++t) {
                const std::uint32_t h = hash_u32(
                    seed ^ (static_cast<std::uint32_t>(number) * 0x51ED270Bu) ^
                    (static_cast<std::uint32_t>(b) * 0x9E3779B9u) ^
                    (static_cast<std::uint32_t>(j * kPdMobTries + t) * 0x85EBCA6Bu) ^ 0x4D4F4253u);
                const int line = static_cast<int>(h & 7u);
                const int along = static_cast<int>((h >> 3) % static_cast<std::uint32_t>(kMacroDim));
                const int lane = kCorr0 + (line & 3) * kLatticeSpacing + static_cast<int>((h >> 10) & 1u);
                const int ca = wrap_macro(line < 4 ? along : lane);
                const int cb = wrap_macro(line < 4 ? lane : along);
                if (!pd_far_from_lift(ca, cb)) continue;
                int foot[3] = {};
                bool found = false;
                for (int du = 0; du < rise && !found; ++du) {
                    foot[f.tanA] = ca * kSubDim + kSubDim / 2;
                    foot[f.tanB] = cb * kSubDim + kSubDim / 2;
                    foot[f.axis] = bottom + du * f.upSign;
                    found = pd_pt_footing(world, f, foot);
                }
                if (!found) continue;
                const int n = kMacroDim * kSubDim;
                const std::size_t ci = macro_index(wrapi(foot[0], n) / kSubDim, wrapi(foot[1], n) / kSubDim,
                                                   wrapi(foot[2], n) / kSubDim);
                if ((roomBits[ci >> 6] >> (ci & 63u)) & 1u) continue;
                const std::uint16_t fit = pd_mob_fit(g, f, foot);
                if (fit == 0) continue;
                if (!spawn_point(out, place_of_atoms(foot[0], foot[1], foot[2]), SpawnWho::Mob, fit))
                    return placed;
                ++placed;
                break;
            }
        }
    }
    return placed;
}

}

std::uint32_t padic_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    Plan p;
    build_plan(p, seed, number);
    std::uint32_t n = 0;
    pd_room_plan(p, [&](const RoomBox& box, std::uint16_t tags, const std::int16_t* decl) {
        const std::uint16_t owner = floor_room_owner(seed, number, n, tags);
        if (room_declare(out, &box, 1, tags, owner, decl) != kNoRoom) ++n;
    });
    return n;
}

std::uint32_t padic_points(const World& world, int number, std::uint32_t seed,
                           SpawnPoints& out) {
    Plan p;
    build_plan(p, seed, number);
    const GravityFrame frame = regime_frame(kPadicGravity);
    std::vector<RoomBox> boxes;
    std::vector<std::uint64_t> roomBits(kMacroCells / 64u, 0ull);
    pd_room_plan(p, [&](const RoomBox& box, std::uint16_t, const std::int16_t*) {
        boxes.push_back(box);
        pd_mark_box(roomBits, box);
    });
    const std::uint32_t mobs = pd_mob_points(world, frame, roomBits, number, seed, out);
    std::uint32_t residents = 0;
    for (std::size_t i = 0; i < boxes.size(); ++i)
        residents += pd_room_resident(
            world, frame, boxes[i], seed ^ (static_cast<std::uint32_t>(i) * 0x9E3779B9u) ^ 0x52455349u,
            out);
    std::printf("[padic] точки: мобов %u, жителей %u в %zu комнатах\n", mobs, residents,
                boxes.size());
    return mobs + residents;
}

}
