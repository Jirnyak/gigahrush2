#include "core/rng.h"
#include "game/floors/padic/padic.h"

#include "world/destruct.h"
#include "world/lattice.h"
#include "world/materials.h"

#include <cstdio>
#include "world/stain.h"
#include "world/subfield.h"
#include "world/matter_stamp.h"
#include "world/types.h"
#include "world/world.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace giga::game {

namespace {

struct PadicMats {
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType lino;
    CellType painted_concrete;
    CellType painted_wood;
    CellType parquet;
    CellType plaster;
    CellType rubber_floor;
    CellType rubble;
    CellType terrazzo;
    CellType tread;
    CellType wallpaper;
    CellType water;
    CellType white_ceramic_tile;
};

CellType material_row(const char* name) {
    const CellType id = material_id_by_name(name);
    if (id < kMatCount) return id;
    std::fprintf(stderr, "[padic] ДЕФЕКТ МОДУЛЯ: нет строки материала «%s» в data/materials.csv\n", name);
    return kCellAir;
}

const PadicMats& mats() {
    static const PadicMats m{
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("painted_wood"),
        material_row("parquet"),
        material_row("plaster"),
        material_row("rubber_floor"),
        material_row("rubble"),
        material_row("terrazzo"),
        material_row("tread"),
        material_row("wallpaper"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}


inline constexpr int kStorey = 3;      // cells per storey
inline constexpr int kLastBase = 123;  // storeys at b = 0,3,...,123; 126..127 attic
inline constexpr int kCeilW = 6;       // sandwich: ceiling sub-layer == mask word 6
inline constexpr int kFloorW = 7;      // sandwich: floor sub-layer  == mask word 7

// слой sz маски — ровно одно u64 (бит = sx + 8·sy + 64·sz): штамп слоя — один OR
inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
// Thin wall bits inside one layer: sy in {3,4} / sx in {3,4}.
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
// Grate bars: sx even, every sy row ("1/8 0 1/8 0" along x).
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;
// Stair entry strip: sx in [0,5) — the shared landing at the shaft mouth.
inline constexpr std::uint64_t kEntryX04 = 0x1F1F1F1F1F1F1F1Full;

// Corridor bands hug the lattice lines so every lobby is a corridor crossing.
inline constexpr int kCorr0 = kLatticeHalf; // 16: corridor cells {16,17} etc.

inline std::uint32_t lcg(std::uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}
inline int rnd(std::uint32_t& s, int lo, int hi) { // inclusive
    return lo + static_cast<int>(lcg(s) % static_cast<std::uint32_t>(hi - lo + 1));
}

struct PlanWall {
    std::uint8_t axis; // 0: wall line x==c spanning y; 1: wall line y==c spanning x
    std::uint8_t c;
    std::uint8_t a0;   // start along the span axis (wrapped)
    std::uint8_t len;  // cells covered (unwrapped length)
    std::uint8_t kind;
};
struct PlanStair {
    std::uint8_t x, y; // box cells [x, x+3] times rows {y (flight A), y+1 (flight B)}
};
struct Rect {
    int x0, x1, y0, y1;
};
enum : std::uint8_t {
    kLeafDwelling = 0, // жилая комната квартиры (паркет)
    kLeafToilet = 1,   // самый малый лист квартиры — санузел (лино)
    kLeafKitchen = 2,  // второй малый — кухонная ниша (лино)
    kLeafStrip = 3,    // кладовки/консьержки лестничной полосы (лино)
};
struct PlanRoom {
    Rect r;
    std::uint8_t leaf; // kLeaf*
};

struct Plan {
    std::vector<PlanWall> walls;
    std::vector<Doorway> doors;      // z ignored here; stamped per storey
    std::vector<PlanStair> stairs;
    std::vector<PlanRoom> rooms;     // все обитаемые листья — для объявления комнат
    std::vector<CellType> floorMat;  // per plan cell; 0 = open shaft column
    std::vector<std::uint8_t> cellKind;
    std::vector<std::uint16_t> cellRoom;
    std::vector<std::uint8_t> grate;     // corridor grate strips
    std::vector<std::uint8_t> opening;   // doorway/entry-gap cells: no wall at z=b..b+1
    // block index (0..15) of each cell, 0xFF = corridor — hole placement uses it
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
    bsp(p, rng, apt, 5, /*doors=*/true, rooms);
    for (int pass = 0; pass < 2 && pass < static_cast<int>(rooms.size()); ++pass) {
        std::size_t best = 0;
        std::int32_t bestArea = 0x7FFFFFFF;
        for (std::size_t i = 0; i < rooms.size(); ++i) {
            const std::int32_t a = (rooms[i].x1 - rooms[i].x0) *
                                   (rooms[i].y1 - rooms[i].y0);
            if (a < bestArea) { bestArea = a; best = i; }
        }
        fill_mat(p, rooms[best], mats().lino, /*interiorOnly=*/true);
        p.rooms.push_back({rooms[best],
                           pass == 0 ? kLeafToilet : kLeafKitchen});
        mark_room(p, rooms[best], pass == 0 ? 2 : 3,
                  static_cast<std::uint16_t>(p.rooms.size()));
        rooms.erase(rooms.begin() + static_cast<std::ptrdiff_t>(best));
    }
    for (const Rect& r : rooms) {
        p.rooms.push_back({r, kLeafDwelling});
        mark_room(p, r, 1, static_cast<std::uint16_t>(p.rooms.size()));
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
    if (e.axis == 0) add_door(p, e.c, at, 0);
    else add_door(p, at, e.c, 1);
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
    if (rng == 0) rng = 0x7AD1Cu; // an all-zero LCG stream is a degenerate plan

    // Corridor grates: bars every 16 cells along each corridor, both rows, off
    // the lattice lines (x%16 in {8,9} never hits a corridor band).
    for (int i = 0; i < kLatticeDim; ++i) {
        const int c = kCorr0 + i * kLatticeSpacing;
        for (int t = 0; t < kMacroDim; ++t) {
            if (t % 16 == 8 || t % 16 == 9) {
                p.grate[p2(t, c)] = p.grate[p2(t, c + 1)] = 1;
                p.grate[p2(c, t)] = p.grate[p2(c + 1, t)] = 1;
            }
        }
    }

    // Blocks: 4x4, each 30x30 wall lines, bounded by corridors on all sides.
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
            // Perimeter walls.
            add_wall(p, 0, block.x0, block.y0, block.y1, 1);
            add_wall(p, 0, block.x1, block.y0, block.y1, 1);
            add_wall(p, 1, block.y0, block.x0, block.x1, 1);
            add_wall(p, 1, block.y1, block.x0, block.x1, 1);

            Rect main = block;
            const bool hasStair = ((bi + bj) & 1) == 0;
            if (hasStair) {
                // Stair box on the north edge (facing the X-corridor): rows
                // by+1, by+2 between ring walls, entry gap in the perimeter.
                const int sx = bx + 13;
                p.stairs.push_back({w8(sx), w8(by + 1)});
                add_wall(p, 1, by + 3, block.x0, block.x1, 3); // strip boundary
                add_wall(p, 0, sx - 1, by, by + 3, 2);          // shaft ring west
                add_wall(p, 0, sx + 4, by, by + 3, 2);          // shaft ring east
                p.opening[p2(sx, by)] = 1;                   // corridor mouth
                for (int ly = by + 1; ly <= by + 2; ++ly)
                    for (int lx = sx; lx <= sx + 3; ++lx) {
                        p.floorMat[p2(lx, ly)] = 0; // open shaft column
                        p.cellKind[p2(lx, ly)] = 5;
                    }
                // The two strip remainders beside the shaft become shallow
                // corridor-facing rooms (storage, концьержки).
                std::vector<Rect> strip;
                bsp(p, rng, {block.x0, sx - 1, by, by + 3}, 6, true, strip);
                bsp(p, rng, {sx + 4, block.x1, by, by + 3}, 6, true, strip);
                for (const Rect& s : strip) {
                    const int at = rnd(rng, s.x0 + 1, s.x1 - 1);
                    add_door(p, at, by, 1); // each opens onto the corridor
                    fill_mat(p, s, mats().rubber_floor, /*interiorOnly=*/true);
                    p.rooms.push_back({s, kLeafStrip});
                    mark_room(p, s, 4, static_cast<std::uint16_t>(p.rooms.size()));
                }
                main.y0 = by + 3;
            }

            // Apartments (solid between), then rooms (doored) inside each.
            std::vector<Rect> apts;
            bsp(p, rng, main, 9, /*doors=*/false, apts);
            for (const Rect& a : apts) furnish_apartment(p, rng, a, block);
        }
    }
}

// The sandwich of one storey, at cell layer zc (== b+2, or 127 for the attic).
void stamp_sandwich(MacroGrid& g, SubField<CellType>& sm, const Plan& p,
                    int zc) {
    const bool deep = zc < 18;
    const std::uint32_t storeyIdx = static_cast<std::uint32_t>(zc / kStorey);
    for (int y = 0; y < kMacroDim; ++y) {
        for (int x = 0; x < kMacroDim; ++x) {
            const std::size_t i2 = p2(x, y);
            const CellType mat = p.floorMat[i2];
            if (mat == 0) continue; // stair shaft: open, landings stamped there
            if (p.grate[i2]) {
                put_bits(g, sm, x, y, zc, kFloorW, kGrateBars, mats().tread);
                continue;
            }
            const std::uint8_t ck = p.cellKind[i2];
            const std::uint32_t rh = hash_u32(
                static_cast<std::uint32_t>(p.cellRoom[i2]) * 0x9E3779B9u ^
                storeyIdx * 0x85EBCA6Bu ^
                static_cast<std::uint32_t>(p.blockOf[i2]) * 2654435761u);
            CellType floorMat = mat;
            CellType ceilMat = mats().plaster;
            if (deep) {
                ceilMat = mats().dirty_concrete;
                if (ck == 0 || ck == 4) {
                    floorMat = mats().rubber_floor;
                } else {
                    floorMat = (rh & 1u) != 0u ? mats().rubber_floor
                                               : mats().dirty_concrete;
                }
            } else if (ck == 0) {
                floorMat = mats().terrazzo;
                ceilMat = mats().painted_concrete;
            } else if (ck == 1) {
                floorMat = (rh % 3u) == 0u ? mats().lino : mats().parquet;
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
            put_bits(g, sm, x, y, zc, kCeilW, kAllBits, ceilMat);
        }
    }
}

// Thin walls, floor to ceiling (22 sub-voxels), with door/entry gaps at
// z = b..b+1 and the lintel kept at b+2.
void stamp_walls(MacroGrid& g, SubField<CellType>& sm, const Plan& p, int b) {
    const bool deep = b < 18;
    const std::uint32_t storeyIdx = static_cast<std::uint32_t>(b / kStorey);
    for (const PlanWall& w : p.walls) {
        const std::uint64_t pat = w.axis == 0 ? kWallX34 : kWallY34;
        for (int k = 0; k < w.len; ++k) {
            const int x = w.axis == 0 ? w.c : wrap_macro(w.a0 + k);
            const int y = w.axis == 0 ? wrap_macro(w.a0 + k) : w.c;
            const std::size_t i2 = p2(x, y);
            const bool gap = p.opening[i2] != 0;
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
            CellType wmat = mats().plaster;
            if (deep) {
                wmat = (w.kind == 2 || (wh & 1u) != 0u) ? mats().brick
                                                        : mats().dirty_concrete;
            } else if (w.kind == 1 || w.kind == 2) {
                wmat = mats().painted_concrete;
            } else if (k0 == 2 || k1 == 2 || k0 == 3 || k1 == 3) {
                wmat = (wh & 1u) != 0u ? mats().white_ceramic_tile
                                       : mats().ceramic_tile;
            } else if (w.kind == 3 || k0 == 4 || k1 == 4) {
                wmat = (wh & 1u) != 0u ? mats().brick : mats().painted_wood;
            } else {
                wmat = (wh % 3u) != 0u ? mats().wallpaper : mats().plaster;
            }
            if (!gap) {
                for (int wz = 0; wz < 8; ++wz) {
                    put_bits(g, sm, x, y, b, wz, pat, wmat);
                    put_bits(g, sm, x, y, b + 1, wz, pat, wmat);
                }
            }
            for (int wz = 0; wz < 6; ++wz)
                put_bits(g, sm, x, y, b + 2, wz, pat, wmat);
        }
    }
}

void stamp_stair(MacroGrid& g, SubField<CellType>& sm, const PlanStair& st,
                 int b, std::uint32_t storeyHash) {
    const int X = st.x, Y = st.y;
    const bool deep = b < 18;
    const CellType treadMat = deep ? mats().dirty_concrete : mats().terrazzo;
    const CellType baseMat = deep ? mats().dirty_concrete : mats().concrete;
    // Flight A (row Y, sub rows 0..7), rising +x: step i tops out at level i.
    for (int i = 1; i <= 11; ++i) {
        for (int dx = 0; dx < 2; ++dx) {
            const int SX = 5 + 2 * (i - 1) + dx;
            for (int SY = 0; SY < 8; ++SY)
                for (int L = i - 2; L < i; ++L)
                    put_sub(g, sm, X, Y, b, SX, SY, L,
                            L == i - 1 ? treadMat : baseMat);
        }
    }
    // Mid landing: both rows, level 12 top, 2/8 thick.
    for (int SX = 27; SX < 32; ++SX)
        for (int SY = 0; SY < 16; ++SY)
            for (int L = 10; L < 12; ++L)
                put_sub(g, sm, X, Y, b, SX, SY, L,
                        L == 11 ? treadMat : baseMat);
    // Flight B (row Y+1, sub rows 8..15), rising -x from the mid landing.
    for (int k = 1; k <= 11; ++k) {
        for (int dx = 0; dx < 2; ++dx) {
            const int SX = 27 - 2 * k + dx;
            for (int SY = 8; SY < 16; ++SY)
                for (int L = 10 + k; L < 12 + k; ++L)
                    put_sub(g, sm, X, Y, b, SX, SY, L,
                            L == 11 + k ? treadMat : baseMat);
        }
    }
    for (int row = 0; row < 2; ++row) {
        put_bits(g, sm, X, Y + row, b + 2, kCeilW, kEntryX04, baseMat);
        put_bits(g, sm, X, Y + row, b + 2, kFloorW, kEntryX04,
                 deep ? mats().rubber_floor : mats().terrazzo);
    }
    // Procedural blockage: ~1 flight in 7 is buried. A 2 m stepped rubble mound
    // over the middle steps — impassable without carving through it.
    if ((storeyHash & 7u) == 0u) {
        const bool onA = (storeyHash & 8u) == 0u;
        for (int i = 4; i <= 8; ++i) {
            for (int dx = 0; dx < 2; ++dx) {
                const int SX = onA ? 5 + 2 * (i - 1) + dx : 27 - 2 * i + dx;
                const int SY0 = onA ? 0 : 8;
                const int Lb = onA ? i : 12 + i;
                for (int SY = SY0; SY < SY0 + 8; ++SY)
                    for (int L = Lb; L < Lb + 8; ++L)
                        put_sub(g, sm, X, Y, b, SX, SY, L, mats().rubble);
            }
        }
    }
}

// Ragged holes: unions of discs at sub-voxel resolution punched through both
// sandwich layers — "не просто квадраты". Varies per storey by hash.
void punch_holes(MacroGrid& g, SubField<CellType>& sm, const Plan& p, int zc,
                 std::uint32_t h) {
    for (int blk = 0; blk < kLatticeDim * kLatticeDim; ++blk) {
        std::uint32_t r = hash_u32(h ^ (0xB10Cu + static_cast<std::uint32_t>(blk)));
        if ((r % 5u) >= 2u) continue; // 40% of blocks per storey get one hole
        const int bi = blk % kLatticeDim, bj = blk / kLatticeDim;
        const int bx = kCorr0 + bi * kLatticeSpacing + 2;
        const int by = kCorr0 + bj * kLatticeSpacing + 2;
        // Blob centre, in unwrapped sub-voxel coordinates, well inside the block.
        r = hash_u32(r);
        const int cxs = (bx + 4 + static_cast<int>(r % 22u)) * kSubDim + 4;
        r = hash_u32(r);
        const int cys = (by + 4 + static_cast<int>(r % 22u)) * kSubDim + 4;
        struct Disc { int x, y, r; };
        Disc d[4];
        r = hash_u32(r);
        const int nd = 2 + static_cast<int>(r % 3u);
        int reach = 0;
        for (int k = 0; k < nd; ++k) {
            r = hash_u32(r);
            d[k].x = cxs + static_cast<int>(r % 17u) - 8;
            r = hash_u32(r);
            d[k].y = cys + static_cast<int>(r % 17u) - 8;
            r = hash_u32(r);
            d[k].r = 5 + static_cast<int>(r % 8u);
            const int e = (k == 0 ? 0 : 8) + d[k].r;
            if (e > reach) reach = e;
        }
        const int c0x = (cxs - reach) >> 3, c1x = (cxs + reach) >> 3;
        const int c0y = (cys - reach) >> 3, c1y = (cys + reach) >> 3;
        for (int cy = c0y; cy <= c1y; ++cy) {
            for (int cx = c0x; cx <= c1x; ++cx) {
                if (p.floorMat[p2(cx, cy)] == 0) continue; // stair shaft
                std::uint64_t cut = 0;
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int ax = cx * kSubDim + sx, ay = cy * kSubDim + sy;
                        for (int k = 0; k < nd; ++k) {
                            const int dx = ax - d[k].x, dy = ay - d[k].y;
                            if (dx * dx + dy * dy <= d[k].r * d[k].r) {
                                cut |= std::uint64_t{1} << (sx + sy * kSubDim);
                                break;
                            }
                        }
                    }
                if (!cut) continue;
                const int wx = wrap_macro(cx), wy = wrap_macro(cy);
                SubMask& m = g.mask(wx, wy, zc);
                m.words[kCeilW] &= ~cut;
                m.words[kFloorW] &= ~cut;
                if (m.empty()) {
                    const std::size_t ci = macro_index(wx, wy, zc);
                    g.clear_cell(wx, wy, zc);
                    sm.drop_page(ci);
                }
            }
        }
    }
}

void stamp_lattice(MacroGrid& g, SubField<CellType>& sm) {
    constexpr int kShaftR = kFastShaftR;
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int cy = lattice_coord(ny);
            for (int z = 0; z < kMacroDim; ++z)
                for (int dy = -kShaftR; dy <= kShaftR; ++dy)
                    for (int dx = -kShaftR; dx <= kShaftR; ++dx) {
                        const int x = wrap_macro(cx + dx), y = wrap_macro(cy + dy);
                        g.clear_cell(x, y, z);
                        sm.drop_page(macro_index(x, y, z));
                    }
        }
    }
}

} // namespace

void padic_declare_rules(World& world, int /*number*/, const FloorSpec& /*spec*/,
                         std::uint32_t /*seed*/) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);

    // значение при входе: тяжесть — закон модуля, в снимок этажа не едет, потребители её перечитывают
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kPadicGravity;
}

void padic_apply_rules(World& world, int number, const FloorSpec& /*spec*/,
                       std::uint32_t seed) {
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
            int cx = lattice_coord(nx);
            int cy = lattice_coord(ny);
            if (fast_hub_near(cx, cy) >= 0) continue; // столб лифта
            for (int z = 0; z <= 2; ++z) pour_level(cx, cy, z, 0.8f);
        }
    }
    for (const PlanStair& st : p.stairs)
        for (int row = 0; row < 2; ++row)
            for (int dx = 0; dx < 4; ++dx)
                pour_level(st.x + dx, st.y + row, 1, 0.5f);

}

void generate_padic_floor(World& world, int number, const FloorSpec& /*spec*/,
                          std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);

    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y)
            for (int x = 0; x < kMacroDim; ++x) g.clear_cell(x, y, z);

    Plan p;
    build_plan(p, seed, number);
    sm.reserve_pages(700000);

    const std::uint32_t floorSalt =
        hash_u32(seed ^
             (static_cast<std::uint32_t>(number) * 0x51ED270Bu));

    for (int b = 0; b <= kLastBase; b += kStorey) {
        const std::uint32_t sh = hash_u32(floorSalt ^ static_cast<std::uint32_t>(b));
        stamp_sandwich(g, sm, p, b + 2);
        punch_holes(g, sm, p, b + 2, sh);
        stamp_walls(g, sm, p, b);
        for (std::size_t s = 0; s < p.stairs.size(); ++s)
            stamp_stair(g, sm, p.stairs[s], b,
                        hash_u32(sh ^ (0x57A12u + static_cast<std::uint32_t>(s))));
    }
    stamp_sandwich(g, sm, p, kMacroDim - 1);
    for (const PlanStair& st : p.stairs)
        for (int row = 0; row < 2; ++row) {
            put_bits(g, sm, st.x, st.y + row, kMacroDim - 1, kCeilW, kEntryX04,
                     mats().concrete);
            put_bits(g, sm, st.x, st.y + row, kMacroDim - 1, kFloorW, kEntryX04,
                     mats().terrazzo);
        }

    stamp_lattice(g, sm);
}

std::uint32_t padic_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out) {
    Plan p;
    build_plan(p, seed, number);
    std::uint32_t n = 0;
    for (int b = 0; b <= kLastBase; b += kStorey)
        for (const Doorway& d : p.doors) {
            Doorway w = d;
            w.cz = static_cast<std::uint8_t>(b);
            w.h = 2;
            out.push_back(w);
            ++n;
        }
    return n;
}

std::uint32_t padic_rooms(int number, std::uint32_t seed, FloorRooms& out,
                          const FloorSpec* spec) {
    Plan p;
    build_plan(p, seed, number);

    std::int16_t declared[4][kVerbCount] = {};
    declared[kLeafDwelling][kVerbSleep] = 30;
    declared[kLeafToilet][kVerbToilet] = 20;
    declared[kLeafKitchen][kVerbEat] = 12;
    declared[kLeafStrip][kVerbStore] = 15;
    declared[kLeafKitchen][kVerbDrink] = 14;
    declared[kLeafToilet][kVerbDrink] = 10;
    const std::uint16_t tags[4] = {0, 0, 0, 0};

    std::uint32_t n = 0;
    for (int b = 0; b <= kLastBase; b += kStorey)
        for (const PlanRoom& pr : p.rooms) {
            const int sx = pr.r.x1 - pr.r.x0 - 1; // интерьер строго внутри линий
            const int sy = pr.r.y1 - pr.r.y0 - 1;
            if (sx <= 0 || sy <= 0) continue;
            const RoomBox box{w8(pr.r.x0 + 1), w8(pr.r.y0 + 1),
                              static_cast<std::uint8_t>(b),
                              static_cast<std::uint8_t>(sx),
                              static_cast<std::uint8_t>(sy),
                              static_cast<std::uint8_t>(kStorey)};
            const std::uint16_t tag = tags[pr.leaf];
            const std::uint16_t owner =
                floor_room_owner(spec, seed, number, n, tag);
            if (room_declare(out, &box, 1, tag, owner,
                             declared[pr.leaf]) != kNoRoom)
                ++n;
        }
    return n;
}

} // namespace giga::game
