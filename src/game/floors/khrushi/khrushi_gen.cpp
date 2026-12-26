#include "core/rng.h"
#include "game/floors/khrushi/khrushi.h"

#include "world/anchor.h"
#include "world/destruct.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/subfield.h"
#include "world/matter_stamp.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace giga::game {

namespace {

struct KhrushiMats {
    CellType alcohol;
    CellType asbestos_slate;
    CellType asphalt;
    CellType blood;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType door_steel;
    CellType fuel;
    CellType glass;
    CellType hub_pad;
    CellType lino;
    CellType painted_concrete;
    CellType painted_wood;
    CellType parquet;
    CellType pipe_metal;
    CellType plaster;
    CellType rubber;
    CellType rubble;
    CellType rubble_concrete;
    CellType rubble_glass;
    CellType rust;
    CellType shop_shutter;
    CellType slab_tan;
    CellType soil;
    CellType terrazzo;
    CellType tread;
    CellType wallpaper;
    CellType water;
    CellType white_ceramic_tile;
};

const KhrushiMats& mats() {
    static const KhrushiMats m{
        material_row("alcohol"),
        material_row("asbestos_slate"),
        material_row("asphalt"),
        material_row("blood"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("door_steel"),
        material_row("fuel"),
        material_row("glass"),
        material_row("hub_pad"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("painted_wood"),
        material_row("parquet"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubber"),
        material_row("rubble"),
        material_row("rubble_concrete"),
        material_row("rubble_glass"),
        material_row("rust"),
        material_row("shop_shutter"),
        material_row("slab_tan"),
        material_row("soil"),
        material_row("terrazzo"),
        material_row("tread"),
        material_row("wallpaper"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kRoadHalfLo = -2;
inline constexpr int kRoadHalfHi = 1;
inline constexpr int kWalkW = 2;
inline constexpr int kQuarterOrigin = 16 + kRoadHalfHi + 1 + kWalkW;
inline constexpr int kQuarterSpan =
    kLatticeSpacing - (kRoadHalfHi - kRoadHalfLo + 1) - 2 * kWalkW;

enum SurfKind : std::uint8_t {
    kSurfYard = 0,
    kSurfRoad,
    kSurfWalk,
    kSurfPark,
    kSurfPath,
    kSurfPad,
};

inline constexpr int kBldgDepth = 6;
inline constexpr int kSectionLen = 6;
inline constexpr int kStoreyRise = 12;
inline constexpr int kSlabThick = 2;

struct Building {
    std::uint8_t x0, y0;
    std::uint8_t lenX, lenY;
    std::uint8_t axis;
    std::int8_t courtSign;
    std::uint8_t storeys;
    std::uint8_t broken;
};

struct SkyBridge {
    std::uint8_t x;
    std::uint8_t y0, y1;
    std::uint8_t storey;
};

struct YardCollector {
    std::uint8_t x0, y0;
    std::uint8_t lenX;
    bool hasFuel;
};

using Entrance = KhrushiEntrance;

struct CityPlan {
    std::uint8_t surf[kMacroDim * kMacroDim];
    bool park[kLatticeDim * kLatticeDim];
    std::vector<Building> bldgs;
    std::vector<Entrance> doors;
    std::vector<SkyBridge> bridges;
    std::vector<YardCollector> collectors;
    std::vector<KhrushiSecretBox> secrets;
};

inline std::size_t p2(int x, int y) {
    return static_cast<std::size_t>(wrap_macro(y)) * kMacroDim +
           static_cast<std::size_t>(wrap_macro(x));
}

inline int road_delta(int c) {
    const int rc = lattice_coord(lattice_axis_of(c));
    return wrap_delta(rc, c, kMacroDim);
}

inline bool in_road_band(int d) { return d >= kRoadHalfLo && d <= kRoadHalfHi; }
inline bool in_walk_band(int d) {
    return (d >= kRoadHalfLo - kWalkW && d < kRoadHalfLo) ||
           (d > kRoadHalfHi && d <= kRoadHalfHi + kWalkW);
}

inline int quarter_of(int c) {
    return ((c - kQuarterOrigin) & (kMacroDim - 1)) / kLatticeSpacing;
}

int building_sections(const Building& b) {
    return (b.axis ? b.lenY : b.lenX) / kSectionLen;
}

int building_top_h(const Building& b) {
    return static_cast<int>(b.storeys) * kStoreyRise;
}

void building_entrances(const Building& b, std::vector<Entrance>& out) {
    const int sections = building_sections(b);
    for (int s = 0; s < sections; ++s) {
        const int cf = s * kSectionLen + 2;
        const int cd = b.courtSign > 0 ? kBldgDepth - 1 : 0;
        Entrance e;
        if (b.axis == 0) {
            e.x = static_cast<std::uint8_t>(b.x0 + cf);
            e.y = static_cast<std::uint8_t>(b.y0 + cd);
            e.dx = 0;
            e.dy = b.courtSign;
        } else {
            e.x = static_cast<std::uint8_t>(b.x0 + cd);
            e.y = static_cast<std::uint8_t>(b.y0 + cf);
            e.dx = b.courtSign;
            e.dy = 0;
        }
        out.push_back(e);
    }
}

void place_buildings(CityPlan& p, std::uint32_t salt) {
    static constexpr std::uint8_t kHeightChoices[5] = {6u, 8u, 10u, 12u, 14u};
    bool placedBroken = false;
    auto add = [&](int x0, int y0, int lenX, int lenY, int axis, int court,
                   std::uint32_t bh) -> std::size_t {
        const std::uint8_t st = kHeightChoices[(bh >> 13) % 5u];
        const bool canBreak = !placedBroken && st >= 10u &&
                              ((axis ? lenY : lenX) >= 12);
        std::uint8_t brk = 0u;
        if (canBreak && ((bh >> 17) & 3u) == 0u) {
            brk = 1u;
            placedBroken = true;
        }
        p.bldgs.push_back({static_cast<std::uint8_t>(x0),
                           static_cast<std::uint8_t>(y0),
                           static_cast<std::uint8_t>(lenX),
                           static_cast<std::uint8_t>(lenY),
                           static_cast<std::uint8_t>(axis),
                           static_cast<std::int8_t>(court),
                           st,
                           brk});
        return p.bldgs.size() - 1u;
    };

    for (int qj = 0; qj < kLatticeDim; ++qj) {
        for (int qi = 0; qi < kLatticeDim; ++qi) {
            const int bx = kQuarterOrigin + qi * kLatticeSpacing;
            const int by = kQuarterOrigin + qj * kLatticeSpacing;
            const bool isHubQuarter = ((qi & 1) == 0) && ((qj & 1) == 0);
            if (isHubQuarter) {
                p.secrets.push_back({static_cast<std::uint8_t>(wrap_macro(bx + 7)),
                                     static_cast<std::uint8_t>(wrap_macro(by + 8)),
                                     static_cast<std::uint8_t>(kKhrushiGroundCoord)});
            }
            if (p.park[qj * kLatticeDim + qi]) {
                if (isHubQuarter) {
                    p.collectors.push_back({static_cast<std::uint8_t>(bx + 9),
                                            static_cast<std::uint8_t>(by + 11),
                                            6u,
                                            true});
                }
                continue;
            }
            const std::uint32_t h = hash_u32(
                salt ^ (static_cast<std::uint32_t>(qj * kLatticeDim + qi) + 1u) *
                           0x27220A95u);
            const int pat = static_cast<int>(h & 3u);
            if (pat == 0) {
                const std::size_t iA = add(bx + 8, by + 1, 12, kBldgDepth, 0, +1, h ^ 0x11u);
                const std::size_t iB = add(bx + 8, by + 17, 12, kBldgDepth, 0, -1, h ^ 0x22u);
                (void)add(bx + 1, by + 6, kBldgDepth, 12, 1, +1, h ^ 0x33u);
                const std::uint8_t minSt =
                    std::min(p.bldgs[iA].storeys, p.bldgs[iB].storeys);
                if (minSt >= 6u) {
                    p.bridges.push_back({static_cast<std::uint8_t>(bx + 14),
                                         static_cast<std::uint8_t>(by + 7),
                                         static_cast<std::uint8_t>(by + 16),
                                         static_cast<std::uint8_t>(minSt - 2u)});
                }
            } else if (pat == 3) {
                const int len = 18;
                const int off = 1 + static_cast<int>((h >> 4) %
                                    static_cast<std::uint32_t>(kQuarterSpan - len - 2));
                (void)add(bx + off, by + 1, len, kBldgDepth, 0, +1, h ^ 0x44u);
            } else {
                const int lenA = ((h >> 2) & 1u) ? 18 : 12;
                const int offA = 1 + static_cast<int>((h >> 4) %
                                     static_cast<std::uint32_t>(kQuarterSpan - lenA - 2));
                const int lenB = ((h >> 3) & 1u) ? 18 : 12;
                const int offB = 1 + static_cast<int>((h >> 9) %
                                     static_cast<std::uint32_t>(kQuarterSpan - lenB - 2));
                const std::size_t iA = add(bx + offA, by + 1, lenA, kBldgDepth, 0, +1, h ^ 0x55u);
                const std::size_t iB = add(bx + offB, by + 17, lenB, kBldgDepth, 0, -1, h ^ 0x66u);
                const int overlapLo = std::max(offA, offB);
                const int overlapHi = std::min(offA + lenA - 1, offB + lenB - 1);
                if (overlapHi - overlapLo >= 4 && ((h >> 20) & 1u) == 0u) {
                    const std::uint8_t minSt =
                        std::min(p.bldgs[iA].storeys, p.bldgs[iB].storeys);
                    const int midX = bx + (overlapLo + overlapHi) / 2;
                    p.bridges.push_back({static_cast<std::uint8_t>(midX),
                                         static_cast<std::uint8_t>(by + 7),
                                         static_cast<std::uint8_t>(by + 16),
                                         static_cast<std::uint8_t>(minSt - 2u)});
                }
            }

            p.collectors.push_back({static_cast<std::uint8_t>(bx + 9),
                                    static_cast<std::uint8_t>(by + 11),
                                    6u,
                                    isHubQuarter || (((h >> 21) & 1u) != 0u)});
        }
    }
    if (!placedBroken && !p.bldgs.empty()) {
        p.bldgs[0].broken = 1u;
        if (p.bldgs[0].storeys < 10u) p.bldgs[0].storeys = 12u;
    }
    for (const Building& b : p.bldgs) building_entrances(b, p.doors);
}

void build_city_plan(CityPlan& p, std::uint32_t seed, int number) {
    const std::uint32_t salt =
        hash_u32(seed ^
                 (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^ 0xC17Au);

    for (int qj = 0; qj < kLatticeDim; ++qj)
        for (int qi = 0; qi < kLatticeDim; ++qi)
            p.park[qj * kLatticeDim + qi] =
                (hash_u32(salt ^ static_cast<std::uint32_t>(qj * kLatticeDim + qi) * 0x85EBCA6Bu) & 3u) == 0u;

    for (int y = 0; y < kMacroDim; ++y) {
        const int dy = road_delta(y);
        for (int x = 0; x < kMacroDim; ++x) {
            const int dx = road_delta(x);
            std::uint8_t s;
            if (in_road_band(dx) && in_road_band(dy)) {
                s = kSurfRoad;
            } else if (in_road_band(dx) || in_road_band(dy)) {
                s = kSurfRoad;
            } else if (in_walk_band(dx) || in_walk_band(dy)) {
                s = kSurfWalk;
            } else {
                const int qi = quarter_of(x), qj = quarter_of(y);
                const bool park = p.park[qj * kLatticeDim + qi];
                s = park ? kSurfPark : kSurfYard;
                if (park) {
                    const int lx = (x - kQuarterOrigin) & (kMacroDim - 1);
                    const int ly = (y - kQuarterOrigin) & (kMacroDim - 1);
                    const int mx = lx % kLatticeSpacing, my = ly % kLatticeSpacing;
                    const int mid = kQuarterSpan / 2;
                    if (mx == mid - 1 || mx == mid || my == mid - 1 || my == mid)
                        s = kSurfPath;
                }
            }
            p.surf[p2(x, y)] = s;
        }
    }

    for (int nj = 0; nj < kLatticeDim; ++nj)
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            const int cx = lattice_coord(ni), cy = lattice_coord(nj);
            for (int oy = -kFastLobbyR; oy <= kFastLobbyR; ++oy)
                for (int ox = -kFastLobbyR; ox <= kFastLobbyR; ++ox)
                    p.surf[p2(cx + ox, cy + oy)] = kSurfPad;
        }

    place_buildings(p, salt);

    std::vector<std::uint8_t> occ(kMacroDim * kMacroDim, 0);
    for (const Building& b : p.bldgs)
        for (int oy = 0; oy < b.lenY; ++oy)
            for (int ox = 0; ox < b.lenX; ++ox)
                occ[p2(b.x0 + ox, b.y0 + oy)] = 1;
    for (const Entrance& e : p.doors) {
        int x = e.x + e.dx, y = e.y + e.dy;
        for (int step = 0; step < kQuarterSpan; ++step) {
            const std::size_t i = p2(x, y);
            if (occ[i]) break;
            const std::uint8_t s = p.surf[i];
            if (s != kSurfYard && s != kSurfPark) break;
            p.surf[i] = kSurfPath;
            x += e.dx;
            y += e.dy;
        }
    }
}

inline CellType surf_mat(std::uint8_t s, int x, int y) {
    switch (s) {
        case kSurfRoad: return mats().asphalt;
        case kSurfWalk: {
            const int dx = road_delta(x);
            const int dy = road_delta(y);
            const bool kerb =
                dx == kRoadHalfLo - 1 || dx == kRoadHalfHi + 1 ||
                dy == kRoadHalfLo - 1 || dy == kRoadHalfHi + 1;
            return kerb ? mats().dirty_concrete : mats().concrete;
        }
        case kSurfPark: return mats().soil;
        case kSurfPath: return mats().dirty_concrete;
        case kSurfYard: return mats().soil;
        default: return mats().hub_pad;
    }
}

void put_hlayer(MacroGrid& g, SubField<CellType>& sm, int x, int y, int H,
                std::uint64_t bits, CellType mat) {
    if (H < 0) return;
    put_bits(g, sm, x, y, kKhrushiGroundCoord + (H >> 3), H & 7, bits, mat);
}

inline constexpr std::uint64_t kBandXLo = 0x0303030303030303ull;
inline constexpr std::uint64_t kBandXHi = 0xC0C0C0C0C0C0C0C0ull;
inline constexpr std::uint64_t kBandYLo = 0x000000000000FFFFull;
inline constexpr std::uint64_t kBandYHi = 0xFFFF000000000000ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kWinEdgeX0 = 0x0001010101010100ull;
inline constexpr std::uint64_t kWinEdgeX7 = 0x0080808080808000ull;
inline constexpr std::uint64_t kWinEdgeY0 = 0x000000000000007Eull;
inline constexpr std::uint64_t kWinEdgeY7 = 0x7E00000000000000ull;
inline constexpr std::uint64_t kDoorXLo = 0x0003030303030300ull;
inline constexpr std::uint64_t kDoorXHi = 0x00C0C0C0C0C0C000ull;
inline constexpr std::uint64_t kDoorYLo = 0x0000000000007E7Eull;
inline constexpr std::uint64_t kDoorYHi = 0x7E7E000000000000ull;

inline int bcellx(const Building& b, int fa, int dc) {
    return b.axis ? b.x0 + dc : b.x0 + fa;
}
inline int bcelly(const Building& b, int fa, int dc) {
    return b.axis ? b.y0 + fa : b.y0 + dc;
}

bool core_open_cell(const Building& b, int fa, int dc) {
    const int lo = b.courtSign > 0 ? kBldgDepth - 3 : 1;
    if (dc < lo || dc >= lo + 2) return false;
    const int m = fa % kSectionLen;
    return m == 2 || m == 3;
}

bool in_collector_trench(const CityPlan& plan, int x, int y) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    for (const YardCollector& c : plan.collectors) {
        if (wy == static_cast<int>(c.y0)) {
            const int dx = wrap_delta(c.x0, wx, kMacroDim);
            if (dx >= 0 && dx < static_cast<int>(c.lenX)) return true;
        }
    }
    return false;
}

void stamp_section_flats(MacroGrid& g, SubField<CellType>& sm,
                         const Building& b, int sec) {
    const int base = sec * kSectionLen;
    const int topH = building_top_h(b);
    const std::uint64_t bandDLo = b.axis ? kBandXLo : kBandYLo;
    const std::uint64_t bandDHi = b.axis ? kBandXHi : kBandYHi;
    const std::uint64_t bandFLo = b.axis ? kBandYLo : kBandXLo;
    const std::uint64_t bandFHi = b.axis ? kBandYHi : kBandXHi;
    const std::uint64_t edgeDLo = b.axis ? kEdgeX0 : kEdgeY0;
    const std::uint64_t edgeDHi = b.axis ? kEdgeX7 : kEdgeY7;
    const std::uint64_t edgeFLo = b.axis ? kEdgeY0 : kEdgeX0;
    const std::uint64_t edgeFHi = b.axis ? kEdgeY7 : kEdgeX7;
    const std::uint64_t doorFLo = b.axis ? kDoorYLo : kDoorXLo;
    const std::uint64_t doorFHi = b.axis ? kDoorYHi : kDoorXHi;
    const std::uint64_t doorEdgeFLo = b.axis ? kWinEdgeY0 : kWinEdgeX0;
    const std::uint64_t doorEdgeFHi = b.axis ? kWinEdgeY7 : kWinEdgeX7;
    const std::uint64_t toStreetBand = b.courtSign > 0 ? bandDLo : bandDHi;
    const std::uint64_t toStreetEdge = b.courtSign > 0 ? edgeDLo : edgeDHi;
    const std::uint64_t doorStreet = b.courtSign > 0
                                         ? (b.axis ? kDoorXLo : kDoorYLo)
                                         : (b.axis ? kDoorXHi : kDoorYHi);
    const std::uint64_t toCourtEdge = b.courtSign > 0 ? edgeDHi : edgeDLo;

    auto DC = [&](int j) { return b.courtSign > 0 ? j : kBldgDepth - 1 - j; };

    auto flat_hash = [&](int side, int storey) -> std::uint32_t {
        return hash_u32(static_cast<std::uint32_t>(b.x0) * 73856093u ^
                        static_cast<std::uint32_t>(b.y0) * 19349663u ^
                        static_cast<std::uint32_t>(sec * 32 + side * 16 + storey) *
                            0x9E3779B9u);
    };

    auto wall = [&](int fa, int dc, std::uint64_t band, std::uint64_t door,
                    int side, int role, bool shelterDoor) {
        const int x = bcellx(b, fa, dc), y = bcelly(b, fa, dc);
        for (int H = 0; H < topH; ++H) {
            const int hs = H % kStoreyRise;
            if (hs >= 10) continue;
            const int st = H / kStoreyRise;
            std::uint64_t bits = band;
            const int openTop = (shelterDoor && st == 0) ? 8 : 9;
            if (door && hs < openTop) bits &= ~door;
            const std::uint32_t h = flat_hash(side, st);
            CellType mat = mats().plaster;
            if (shelterDoor && st == 0) {
                mat = hs >= 8 ? mats().door_hermetic : mats().concrete;
            } else if (hs == 0) {
                mat = (role == 1 || role == 2) ? mats().dirty_concrete
                                               : mats().painted_wood;
            } else if (door && hs == 9) {
                mat = mats().painted_wood;
            } else if (role == 3) {
                mat = hs <= 4 ? mats().painted_concrete : mats().plaster;
            } else if (role == 0) {
                if (hs <= 3) {
                    mat = (h & 4u) != 0u ? mats().painted_wood
                                         : mats().painted_concrete;
                } else {
                    mat = (h % 3u) == 0u
                              ? mats().wallpaper
                              : ((h % 3u) == 1u ? mats().plaster
                                                : mats().painted_concrete);
                }
            } else if (role == 1) {
                if (hs <= 5) {
                    mat = (h & 1u) != 0u ? mats().ceramic_tile
                                         : mats().white_ceramic_tile;
                } else {
                    mat = mats().plaster;
                }
            } else {
                mat = hs <= 4 ? mats().painted_wood : mats().plaster;
            }
            put_hlayer(g, sm, x, y, H, bits, mat);
        }
    };

    for (int side = 0; side < 2; ++side) {
        auto F = [&](int f) { return base + (side ? kSectionLen - 1 - f : f); };
        const std::uint64_t bandWet = side ? bandFHi : bandFLo;
        const std::uint64_t doorWet = side ? doorFHi : doorFLo;
        const std::uint64_t edgeWet = side ? edgeFHi : edgeFLo;
        const std::uint64_t doorEdgeWet = side ? doorEdgeFHi : doorEdgeFLo;

        for (int j = 3; j <= 5; ++j)
            wall(F(1), DC(j), bandWet, doorWet, side, j == 3 ? 2 : 1, j == 3);
        wall(F(0), DC(4), toCourtEdge, 0, side, 1, false);
        wall(F(0), DC(3), toCourtEdge, 0, side, 1, false);
        wall(F(0), DC(3), toStreetEdge, 0, side, 3, false);
        wall(F(1), DC(3), toStreetBand, doorStreet, side, 0, false);
        for (int j = 0; j <= 2; ++j)
            wall(F(1), DC(j), edgeWet, (j == 2) ? doorEdgeWet : 0, side,
                 j == 1 ? 3 : 0, false);

        auto floor_over = [&](int fa, int dc, int kind) {
            const int x = bcellx(b, fa, dc), y = bcelly(b, fa, dc);
            auto pick = [&](int storey) -> CellType {
                const std::uint32_t h = flat_hash(side, storey);
                if (kind == 2)
                    return (h & 1u) != 0u ? mats().ceramic_tile
                                          : mats().white_ceramic_tile;
                if (kind == 1) return mats().lino;
                return (h & 2u) != 0u ? mats().lino : mats().parquet;
            };
            put_bits(g, sm, x, y, kKhrushiSlabZ, kSubDim - 1, ~std::uint64_t{0},
                     pick(0));
            for (int s = 1; s < static_cast<int>(b.storeys); ++s)
                put_hlayer(g, sm, x, y, s * kStoreyRise - 1, ~std::uint64_t{0},
                           pick(s));
        };
        for (int j = 3; j <= 5; ++j) {
            floor_over(F(0), DC(j), j == 5 ? 2 : 1);
            floor_over(F(1), DC(j), 1);
        }
        for (int j = 0; j <= 2; ++j)
            for (int f = 0; f <= 2; ++f) floor_over(F(f), DC(j), 0);
    }

    wall(base + 3, DC(0), edgeFLo, 0, 1, 0, false);
    wall(base + 2, DC(1), edgeFHi, 0, 0, 3, false);
    wall(base + 2, DC(2), edgeFHi, 0, 0, 0, false);
    if ((base + kSectionLen) < (b.axis ? b.lenY : b.lenX))
        for (int dc = 0; dc < kBldgDepth; ++dc) {
            const int j = b.courtSign > 0 ? dc : kBldgDepth - 1 - dc;
            wall(base + kSectionLen - 1, dc, edgeFHi, 0, 1,
                 j >= 4 ? 1 : (j == 3 ? 2 : (j == 1 ? 3 : 0)), false);
        }
}

void stamp_pole(World& world, const KhrushiPole& p) {
    const int bx = p.dx < 0 ? p.x - 1 : p.x;
    const int by = p.dy < 0 ? p.y - 1 : p.y;
    const int cx0 = (p.x - bx) * kSubDim;
    const int cy0 = (p.y - by) * kSubDim;
    const int kAcross = 3;
    const int px = p.dx ? cx0 + (p.dx > 0 ? 4 : 3) : cx0 + kAcross;
    const int py = p.dy ? cy0 + (p.dy > 0 ? 4 : 3) : cy0 + kAcross;
    for (int H = 0; H < 3; ++H) {
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                put_atom(world, bx, by, kKhrushiGroundCoord, px + dx, py + dy, H,
                         H == 2 ? mats().rust : mats().dirty_concrete);
    }
    for (int H = 3; H < 9; ++H) {
        for (int a = 0; a <= 1; ++a) {
            const int sx = px + (p.dx ? 0 : a);
            const int sy = py + (p.dy ? 0 : a);
            put_atom(world, bx, by, kKhrushiGroundCoord, sx, sy, H,
                     H < 5 ? mats().rust : mats().pipe_metal);
        }
    }
    for (int H = 9; H <= kKhrushiPoleTopH; ++H)
        put_atom(world, bx, by, kKhrushiGroundCoord, px, py, H,
                 H == kKhrushiPoleTopH ? mats().rust : mats().pipe_metal);
    const int armH = kKhrushiPoleTopH - 1;
    for (int i = 0; i < 8; ++i) {
        const int ox = p.dx ? cx0 + (p.dx > 0 ? 5 + i : 2 - i) : px;
        const int oy = p.dy ? cy0 + (p.dy > 0 ? 5 + i : 2 - i) : py;
        put_atom(world, bx, by, kKhrushiGroundCoord, ox, oy, armH,
                 mats().pipe_metal);
        if (i < 3) {
            const int braceH = armH - 2 + (i == 2 ? 1 : 0);
            put_atom(world, bx, by, kKhrushiGroundCoord, ox, oy, braceH,
                     mats().rust);
        }
        if (i >= 5) {
            for (int w = -1; w <= 1; ++w) {
                const int hx = ox + (p.dx ? 0 : w);
                const int hy = oy + (p.dy ? 0 : w);
                put_atom(world, bx, by, kKhrushiGroundCoord, hx, hy,
                         kKhrushiPoleTopH, mats().asbestos_slate);
            }
        }
    }
}

void stamp_building(World& world, MacroGrid& g, SubField<CellType>& sm,
                    const Building& b, const std::vector<SkyBridge>& bridges) {
    const int La = b.axis ? b.lenY : b.lenX;
    const int sections = building_sections(b);
    const int nStoreys = static_cast<int>(b.storeys);
    const int topH = building_top_h(b);
    auto cellx = [&](int fa, int dc) { return b.axis ? b.x0 + dc : b.x0 + fa; };
    auto celly = [&](int fa, int dc) { return b.axis ? b.y0 + fa : b.y0 + dc; };

    const std::uint64_t bandDLo = b.axis ? kBandXLo : kBandYLo;
    const std::uint64_t bandDHi = b.axis ? kBandXHi : kBandYHi;
    const std::uint64_t edgeDLo = b.axis ? kEdgeX0 : kEdgeY0;
    const std::uint64_t edgeDHi = b.axis ? kEdgeX7 : kEdgeY7;
    const std::uint64_t winDLo = b.axis ? kWinEdgeX0 : kWinEdgeY0;
    const std::uint64_t winDHi = b.axis ? kWinEdgeX7 : kWinEdgeY7;
    const std::uint64_t bandFLo = b.axis ? kBandYLo : kBandXLo;
    const std::uint64_t bandFHi = b.axis ? kBandYHi : kBandXHi;
    const std::uint64_t edgeFLo = b.axis ? kEdgeY0 : kEdgeX0;
    const std::uint64_t edgeFHi = b.axis ? kEdgeY7 : kEdgeX7;

    const int coreDc0 = b.courtSign > 0 ? kBldgDepth - 3 : 0;
    const std::uint32_t bldgHash = hash_u32(
        static_cast<std::uint32_t>(b.x0) * 73856093u ^
        static_cast<std::uint32_t>(b.y0) * 19349663u);
    const bool paintedPanel = (bldgHash % 3u) == 0u;
    const CellType wallMat =
        paintedPanel ? mats().painted_concrete : mats().concrete;
    const CellType gableMat = paintedPanel
                                  ? mats().concrete
                                  : ((bldgHash & 2u) != 0u
                                         ? mats().dirty_concrete
                                         : mats().concrete);

    for (int fa = 0; fa < La; ++fa)
        for (int dc = 0; dc < kBldgDepth; ++dc) {
            const int secBay = fa % kSectionLen;
            const bool inCore =
                (secBay == 2 || secBay == 3) && dc >= coreDc0 && dc < coreDc0 + 3;
            put_bits(g, sm, cellx(fa, dc), celly(fa, dc), kKhrushiSlabZ,
                     kSubDim - 1, ~std::uint64_t{0},
                     inCore ? mats().terrazzo : mats().parquet);
        }

    for (int fa = 0; fa < La; ++fa)
        for (int side = 0; side < 2; ++side) {
            const int dc = side ? kBldgDepth - 1 : 0;
            const int x = cellx(fa, dc), y = celly(fa, dc);
            const std::uint64_t band = side ? edgeDHi : edgeDLo;
            const std::uint64_t win = side ? winDHi : winDLo;
            const bool court = (b.courtSign > 0) == (side == 1);
            const int secBay = fa % kSectionLen;
            const bool entrance = court && secBay == 2;
            const bool groundShutter =
                (court && secBay == 3) || (!court && (secBay == 2 || secBay == 3));
            const bool breakCorner = (b.broken != 0u) && (fa == La - 1) && (side == 0);
            int bridgeStorey = -1;
            if (court && b.axis == 0) {
                for (const SkyBridge& br : bridges) {
                    if (static_cast<int>(br.x) == x &&
                        (y == static_cast<int>(br.y0) - 1 ||
                         y == static_cast<int>(br.y1) + 1)) {
                        bridgeStorey = static_cast<int>(br.storey);
                        break;
                    }
                }
            }
            for (int H = 0; H < topH; ++H) {
                if (breakCorner && H >= topH - kStoreyRise) continue;
                if (entrance && H < 9) continue;
                const int st = H / kStoreyRise;
                const int hs = H % kStoreyRise;
                if (bridgeStorey >= 0 && st == bridgeStorey && hs < 9) {
                    put_hlayer(g, sm, x, y, H, band & ~win, mats().pipe_metal);
                    continue;
                }
                if (H < 2) {
                    put_hlayer(g, sm, x, y, H, band, mats().dirty_concrete);
                    continue;
                }
                if (H == 2) {
                    put_hlayer(g, sm, x, y, H, band, mats().slab_tan);
                    continue;
                }
                const CellType faceMat =
                    (court && H < kStoreyRise)
                        ? (paintedPanel ? mats().concrete
                                        : mats().painted_concrete)
                        : wallMat;
                if (groundShutter && H < kStoreyRise && H <= 8) {
                    put_hlayer(g, sm, x, y, H, band & ~win, faceMat);
                    put_hlayer(g, sm, x, y, H, band & win, mats().shop_shutter);
                } else if (hs >= 3 && hs <= 8) {
                    put_hlayer(g, sm, x, y, H, band & ~win, faceMat);
                    put_hlayer(g, sm, x, y, H, band & win, mats().glass);
                } else if (hs == 2 && (band & win) != 0u) {
                    put_hlayer(g, sm, x, y, H, band, faceMat);
                    put_hlayer(g, sm, x + (b.axis ? (side ? 1 : -1) : 0),
                               y + (b.axis ? 0 : (side ? 1 : -1)), H,
                               b.axis ? (side ? 0x0001010101010100ull
                                              : 0x0080808080808000ull)
                                      : (side ? 0x000000000000007Eull
                                              : 0x7E00000000000000ull),
                               mats().dirty_concrete);
                } else {
                    const bool beltCourse = (hs == 11);
                    const CellType spandrelMat =
                        beltCourse ? mats().dirty_concrete : faceMat;
                    put_hlayer(g, sm, x, y, H, band, spandrelMat);
                    if (secBay == 0 && hs >= 3 && hs <= 10) {
                        const std::uint64_t seamBit =
                            b.axis ? (side ? 0x0000000000000080ull
                                           : 0x0000000000000001ull)
                                   : (side ? 0x0100000000000000ull
                                           : 0x0000000000000001ull);
                        put_hlayer(g, sm, x, y, H, seamBit,
                                   mats().dirty_concrete);
                    }
                    const std::uint32_t chip = hash_u32(
                        bldgHash ^ static_cast<std::uint32_t>(H) * 0x85EBCA6Bu ^
                        static_cast<std::uint32_t>(fa) * 0x27220A95u);
                    if (hs >= 3 && !beltCourse && (chip % 13u) == 0u) {
                        const int czc = kKhrushiGroundCoord + (H >> 3);
                        const int u = static_cast<int>(chip >> 8) % kSubDim;
                        if (b.axis)
                            put_atom(world, x, y, czc, side ? kSubDim - 1 : 0, u,
                                     H & 7, mats().plaster);
                        else
                            put_atom(world, x, y, czc, u, side ? kSubDim - 1 : 0,
                                     H & 7, mats().plaster);
                    }
                }
            }
            if (!breakCorner) {
                for (int H = topH; H < topH + 2; ++H)
                    put_hlayer(g, sm, x, y, H, band,
                               H == topH ? mats().slab_tan : mats().asbestos_slate);
                put_hlayer(g, sm, x + (b.axis ? (side ? 1 : -1) : 0),
                           y + (b.axis ? 0 : (side ? 1 : -1)), topH,
                           b.axis ? (side ? kEdgeX0 : kEdgeX7)
                                  : (side ? kEdgeY0 : kEdgeY7),
                           mats().dirty_concrete);
            }
            if (entrance) {
                const int cxOut = x + (b.axis ? b.courtSign : 0);
                const int cyOut = y + (b.axis ? 0 : b.courtSign);
                put_hlayer(g, sm, cxOut, cyOut, 9, ~std::uint64_t{0}, mats().pipe_metal);
                put_hlayer(g, sm, cxOut, cyOut, 10, ~std::uint64_t{0}, mats().asbestos_slate);
                const std::uint64_t headerEdge = b.axis
                    ? (b.courtSign > 0 ? kEdgeX7 : kEdgeX0)
                    : (b.courtSign > 0 ? kEdgeY7 : kEdgeY0);
                put_hlayer(g, sm, cxOut, cyOut, 9, headerEdge, mats().door_hermetic);
                put_hlayer(g, sm, cxOut, cyOut, 10, headerEdge, mats().slab_tan);
                const std::uint64_t guideStrip = b.axis
                    ? 0x000000FFFF000000ull
                    : 0x1818181818181818ull;
                for (int st = 0; st < 4; ++st) {
                    const int gx = x + (b.axis ? b.courtSign * st : 0);
                    const int gy = y + (b.axis ? 0 : b.courtSign * st);
                    put_bits(g, sm, gx, gy, kKhrushiSlabZ, kSubDim - 1,
                             guideStrip,
                             st == 0 ? mats().door_hermetic : mats().slab_tan);
                }
            }
        }

    for (int dc = 0; dc < kBldgDepth; ++dc)
        for (int end = 0; end < 2; ++end) {
            const int fa = end ? La - 1 : 0;
            const int x = cellx(fa, dc), y = celly(fa, dc);
            const std::uint64_t band = end ? edgeFHi : edgeFLo;
            const bool breakGable = (b.broken != 0u) && (end == 1) && (dc <= 1);
            for (int H = 0; H < topH; ++H) {
                if (breakGable && H >= topH - kStoreyRise) continue;
                put_hlayer(g, sm, x, y, H, band,
                           H < 2 ? mats().dirty_concrete
                                 : (H == 2 ? mats().slab_tan : gableMat));
            }
            if (!breakGable) {
                for (int H = topH; H < topH + 2; ++H)
                    put_hlayer(g, sm, x, y, H, band,
                               H == topH ? mats().slab_tan : mats().asbestos_slate);
                put_hlayer(g, sm, x + (b.axis ? 0 : (end ? 1 : -1)),
                           y + (b.axis ? (end ? 1 : -1) : 0), topH,
                           b.axis ? (end ? kEdgeY0 : kEdgeY7)
                                  : (end ? kEdgeX0 : kEdgeX7),
                           mats().dirty_concrete);
            }
        }

    for (int s = 1; s <= nStoreys; ++s)
        for (int fa = 0; fa < La; ++fa)
            for (int dc = 0; dc < kBldgDepth; ++dc) {
                if (s < nStoreys && core_open_cell(b, fa, dc)) continue;
                if (b.broken != 0u && s == nStoreys && fa == La - 1 && dc == 0)
                    continue;
                const int secBay = fa % kSectionLen;
                const bool inCore = (secBay == 2 || secBay == 3) &&
                                    dc >= coreDc0 && dc < coreDc0 + 3;
                for (int H = s * kStoreyRise - kSlabThick; H < s * kStoreyRise;
                     ++H) {
                    const bool topLayer = H == s * kStoreyRise - 1;
                    CellType slabMat = mats().concrete;
                    if (s == nStoreys) {
                        slabMat = topLayer ? mats().asbestos_slate
                                           : mats().dirty_concrete;
                    } else if (inCore && topLayer) {
                        slabMat = mats().terrazzo;
                    }
                    put_hlayer(g, sm, cellx(fa, dc), celly(fa, dc), H,
                               ~std::uint64_t{0}, slabMat);
                }
            }

    if (b.broken != 0u) {
        const int rx = cellx(La - 1, 0);
        const int ry = celly(La - 1, 0);
        const int rebarH = topH - kStoreyRise;
        for (int i = 0; i < 6; ++i) {
            put_atom(world, rx, ry, kKhrushiGroundCoord, 2 + i, 2, rebarH + i, mats().rust);
            put_atom(world, rx, ry, kKhrushiGroundCoord, 6, 1 + i, rebarH + (i & 3), mats().rust);
        }
        const int debX = b.axis ? rx : rx + 1;
        const int debY = b.axis ? ry + 1 : ry;
        for (int wz = 0; wz < 4; ++wz) {
            put_bits(g, sm, debX, debY, kKhrushiGroundCoord, wz,
                     wz < 2 ? ~std::uint64_t{0} : 0x003C7E7E3C000000ull,
                     (wz & 1) == 0 ? mats().rubble_concrete : mats().rubble);
        }
        const int gx = wrap_macro(b.axis ? debX : debX + 1);
        const int gy = wrap_macro(b.axis ? debY + 1 : debY);
        if (g.mask(gx, gy, kKhrushiGroundCoord).empty()) {
            put_bits(g, sm, gx, gy, kKhrushiGroundCoord, 0,
                     0x0042240000244200ull, mats().rubble_glass);
        }
    }

    for (int sec = 0; sec < sections; ++sec) {
        auto stair_sub = [&](int av, int du, int H, CellType mat) {
            if (H < 0) return;
            const int fsub = (sec * kSectionLen + 2) * kSubDim + av;
            const int dsub =
                b.courtSign > 0 ? kBldgDepth * kSubDim - 1 - du : du;
            const int SX = b.axis ? dsub : fsub;
            const int SY = b.axis ? fsub : dsub;
            put_atom(world, b.x0, b.y0, kKhrushiGroundCoord, SX, SY, H, mat);
        };
        for (int s = 0; s + 1 < nStoreys; ++s) {
            const int base = s * kStoreyRise;
            for (int k = 0; k < 6; ++k)
                for (int t = 0; t < 2; ++t)
                    for (int th = 0; th < kSlabThick; ++th) {
                        const CellType stepMat = th == kSlabThick - 1
                                                     ? mats().terrazzo
                                                     : mats().concrete;
                        for (int av = 0; av < 8; ++av)
                            stair_sub(av, 8 + 2 * k + t, base + k - 1 + th,
                                      stepMat);
                        for (int av = 8; av < 16; ++av)
                            stair_sub(av, 18 - 2 * k + t, base + 5 + k + th,
                                      stepMat);
                    }
            for (int du = 20; du < 24; ++du)
                for (int av = 0; av < 16; ++av)
                    for (int th = 0; th < kSlabThick; ++th)
                        stair_sub(av, du, base + 4 + th,
                                  th == kSlabThick - 1 ? mats().terrazzo
                                                       : mats().concrete);
        }

        const int cf0 = sec * kSectionLen + 2, cf1 = cf0 + 1;
        const int dcLanding = b.courtSign > 0 ? kBldgDepth - 1 : 0;
        for (int i = 0; i < 3; ++i) {
            const int dc = coreDc0 + i;
            const bool landing = dc == dcLanding;
            for (int H = 0; H < topH; ++H) {
                const int hs = H % kStoreyRise;
                if (landing && hs < 9) continue;
                const CellType stairWallMat =
                    hs == 0 ? mats().dirty_concrete
                            : (hs <= 4 ? mats().painted_concrete
                                       : (hs < 10 ? mats().plaster
                                                  : mats().concrete));
                put_hlayer(g, sm, cellx(cf0, dc), celly(cf0, dc), H, bandFLo,
                           stairWallMat);
                put_hlayer(g, sm, cellx(cf1, dc), celly(cf1, dc), H, bandFHi,
                           stairWallMat);
            }
        }
        const int dcStreet = b.courtSign > 0 ? coreDc0 : 2;
        const std::uint64_t bandS = b.courtSign > 0 ? bandDLo : bandDHi;
        for (int H = 0; H < topH; ++H) {
            const int hs = H % kStoreyRise;
            const CellType stairBackMat =
                hs == 0 ? mats().dirty_concrete
                        : (hs <= 4 ? mats().painted_concrete
                                   : (hs < 10 ? mats().plaster
                                              : mats().concrete));
            for (int cf : {cf0, cf1})
                put_hlayer(g, sm, cellx(cf, dcStreet), celly(cf, dcStreet), H,
                           bandS, stairBackMat);
        }

        stamp_section_flats(g, sm, b, sec);
    }
}

void stamp_sky_bridge(MacroGrid& g, SubField<CellType>& sm, const SkyBridge& br) {
    const int baseH = static_cast<int>(br.storey) * kStoreyRise;
    const int y0 = static_cast<int>(br.y0);
    const int y1 = static_cast<int>(br.y1);
    const int x = static_cast<int>(br.x);
    for (int y = y0; y <= y1; ++y) {
        put_hlayer(g, sm, x, y, baseH - 2, ~std::uint64_t{0}, mats().rust);
        put_hlayer(g, sm, x, y, baseH - 1, ~std::uint64_t{0}, mats().tread);
        const bool rib = ((y & 1) == 0);
        for (int hs = 0; hs < 9; ++hs) {
            const CellType sideMat = hs < 3 ? mats().rust
                                            : (rib ? mats().pipe_metal : mats().glass);
            put_hlayer(g, sm, x, y, baseH + hs, kEdgeX0 | kEdgeX7, sideMat);
        }
        put_hlayer(g, sm, x, y, baseH + 9, ~std::uint64_t{0}, mats().asbestos_slate);
    }
    for (int k = 0; k < 12; ++k) {
        const int braceH = baseH - 14 + k;
        if (braceH < 24) continue;
        const int dy = k / 4;
        put_hlayer(g, sm, x, y0 + dy, braceH, kEdgeX0 | kEdgeX7, mats().pipe_metal);
        put_hlayer(g, sm, x, y1 - dy, braceH, kEdgeX0 | kEdgeX7, mats().pipe_metal);
    }
}

void stamp_yard_collector(MacroGrid& g, SubField<CellType>& sm,
                          const YardCollector& c) {
    const int x0 = static_cast<int>(c.x0);
    const int y0 = static_cast<int>(c.y0);
    const int len = static_cast<int>(c.lenX);
    for (int dx = -1; dx <= len; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            const int x = x0 + dx;
            const int y = y0 + dy;
            put_cell(g, sm, x, y, 0, mats().dirty_concrete);
            if (dy == 0 && dx >= 0 && dx < len) {
                if (dx == 0 || dx == 1) {
                    const int stepBase = dx == 0 ? 8 : 0;
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int h = stepBase + (7 - sx);
                        std::uint64_t col = 0ull;
                        for (int sy = 0; sy < kSubDim; ++sy)
                            col |= std::uint64_t{1} << (sy * kSubDim + sx);
                        for (int th = 0; th <= h; ++th) {
                            const int cz = 1 + (th >> 3);
                            const int wz = th & 7;
                            put_bits(g, sm, x, y, cz, wz, col,
                                     th == h ? mats().tread
                                             : mats().dirty_concrete);
                        }
                    }
                } else if (dx == len - 2 || dx == len - 1) {
                    const int stepBase = dx == len - 1 ? 8 : 0;
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int h = stepBase + sx;
                        std::uint64_t col = 0ull;
                        for (int sy = 0; sy < kSubDim; ++sy)
                            col |= std::uint64_t{1} << (sy * kSubDim + sx);
                        for (int th = 0; th <= h; ++th) {
                            const int cz = 1 + (th >> 3);
                            const int wz = th & 7;
                            put_bits(g, sm, x, y, cz, wz, col,
                                     th == h ? mats().tread
                                             : mats().dirty_concrete);
                        }
                    }
                } else {
                    put_bits(g, sm, x, y, 1, 0, ~std::uint64_t{0},
                             mats().dirty_concrete);
                    put_bits(g, sm, x, y, 1, 6, kEdgeY0 | kEdgeY7,
                             mats().pipe_metal);
                    if (dx == len / 2) {
                        put_bits(g, sm, x, y, kKhrushiSlabZ, 6,
                                 ~std::uint64_t{0}, mats().rust);
                        put_bits(g, sm, x, y, kKhrushiSlabZ, 7,
                                 ~std::uint64_t{0}, mats().tread);
                    }
                }
            } else {
                put_cell(g, sm, x, y, 1, mats().brick);
                if (dy == -1 && dx == len / 2) {
                    for (int wz = 0; wz < 4; ++wz)
                        put_bits(g, sm, x, y, 3, wz, kEdgeY7,
                                 mats().dirty_concrete);
                }
            }
        }
    }
}

void stamp_yard_rubble(const CityPlan& plan, MacroGrid& g,
                       SubField<CellType>& sm, std::uint32_t seed,
                       int number) {
    const std::uint32_t salt = hash_u32(
        seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^ 0x7A1Du);
    for (std::size_t di = 0; di < plan.doors.size(); ++di) {
        const std::uint32_t h =
            hash_u32(salt ^ static_cast<std::uint32_t>(di) * 0x9E3779B9u);
        if ((h & 7u) != 0u) continue;
        const Entrance& e = plan.doors[di];
        const int ax = static_cast<int>(e.x) + 3 * static_cast<int>(e.dx);
        const int ay = static_cast<int>(e.y) + 3 * static_cast<int>(e.dy);
        const std::uint8_t s = plan.surf[p2(ax, ay)];
        if (s != kSurfYard && s != kSurfPath) continue;
        const std::uint64_t col = e.dy != 0
            ? (((h >> 4) & 1u) != 0u ? 0x0F0F0F0F0F0F0F0Full
                                     : 0xF0F0F0F0F0F0F0F0ull)
            : (((h >> 4) & 1u) != 0u ? 0x00000000FFFFFFFFull
                                     : 0xFFFFFFFF00000000ull);
        for (int wz = 0; wz < 2; ++wz)
            put_bits(g, sm, ax, ay, kKhrushiGroundCoord, wz, col,
                     (wz & 1) == 0 ? mats().rubble_concrete : mats().rubble);
    }
}

void stamp_secret_penal(MacroGrid& g, SubField<CellType>& sm,
                        const KhrushiSecretBox& sb) {
    const int x0 = static_cast<int>(sb.x0);
    const int y0 = static_cast<int>(sb.y0);
    const int z0 = static_cast<int>(sb.z);
    for (int dy = 0; dy < 2; ++dy) {
        for (int dx = 0; dx < 3; ++dx) {
            const int x = x0 + dx;
            const int y = y0 + dy;
            put_cell(g, sm, x, y, kKhrushiSlabZ, mats().dirty_concrete);
            put_cell(g, sm, x, y, z0 + 2, mats().concrete);
            for (int z = z0; z <= z0 + 1; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    if (dx == 0)
                        put_bits(g, sm, x, y, z, wz, kBandXLo, mats().brick);
                    if (dy == 0)
                        put_bits(g, sm, x, y, z, wz, kBandYLo, mats().brick);
                    if (dy == 1)
                        put_bits(g, sm, x, y, z, wz, kBandYHi, mats().brick);
                    if (dx == 2) {
                        const bool eyeSlit =
                            (z == z0 + 1) && (dy == 0) && (wz == 1 || wz == 2);
                        const bool ventSlit =
                            (z == z0 + 1) && (dy == 0) && (wz == 5 || wz == 6);
                        if (eyeSlit) {
                            put_bits(g, sm, x, y, z, wz, kEdgeX7, mats().glass);
                        } else if (ventSlit) {
                            put_bits(g, sm, x, y, z, wz, kEdgeX7,
                                     wz == 5 ? mats().glass : mats().tread);
                        } else {
                            put_bits(g, sm, x, y, z, wz, kEdgeX7, mats().plaster);
                        }
                    }
                }
            }
        }
    }
    put_bits(g, sm, x0 + 3, y0, z0, 0, 0x0000000000070700ull, mats().rubble);
    put_bits(g, sm, x0 + 3, y0, z0, 0, 0x0042240000000000ull,
             mats().rubble_glass);
    for (int wz = 0; wz < 4; ++wz) {
        put_bits(g, sm, x0 + 3, y0, z0, wz, 0x0000000000000003ull,
                 mats().pipe_metal);
    }
    put_bits(g, sm, x0 + 4, y0, z0, 0, 0x00000000000000FFull,
             mats().pipe_metal);
    for (int dy = 0; dy < 2; ++dy) {
        for (int wz = 0; wz < 4; ++wz) {
            put_bits(g, sm, x0 - 1, y0 + dy, z0, wz, kEdgeX7,
                     wz == 3 ? mats().pipe_metal : mats().dirty_concrete);
        }
    }
}

void stamp_hub_kiosk(MacroGrid& g, SubField<CellType>& sm, int cx, int cy) {
    const int x0 = wrap_macro(cx + 5);
    const int y0 = wrap_macro(cy + 2);
    const int z0 = kKhrushiGroundCoord;
    for (int dy = 0; dy < 2; ++dy) {
        for (int dx = 0; dx < 3; ++dx) {
            const int x = wrap_macro(x0 + dx);
            const int y = wrap_macro(y0 + dy);
            put_bits(g, sm, x, y, kKhrushiSlabZ, kSubDim - 1,
                     ~std::uint64_t{0}, mats().lino);
            put_bits(g, sm, x, y, z0 + 2, 0, ~std::uint64_t{0},
                     mats().dirty_concrete);
            put_bits(g, sm, x, y, z0 + 2, 1, ~std::uint64_t{0},
                     mats().asbestos_slate);
            for (int z = z0; z <= z0 + 1; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const CellType wallKiosk =
                        (z == z0 && wz < 2) ? mats().dirty_concrete
                                            : mats().painted_concrete;
                    if (dx == 2)
                        put_bits(g, sm, x, y, z, wz, kBandXHi, wallKiosk);
                    if (dy == 1)
                        put_bits(g, sm, x, y, z, wz, kBandYHi, wallKiosk);
                    if (dy == 0) {
                        const bool sideWin =
                            (z == z0 + 1) && (dx == 1) && (wz >= 1 && wz <= 3);
                        const bool sideTrim =
                            (z == z0 + 1) && (dx == 1) && (wz == 4);
                        put_bits(g, sm, x, y, z, wz, kBandYLo,
                                 sideWin ? mats().glass
                                         : (sideTrim ? mats().pipe_metal
                                                     : wallKiosk));
                    }
                    if (dx == 0) {
                        const bool eyeSlit =
                            (z == z0 + 1) && (wz == 0 || wz == 1 || wz == 2);
                        const bool corniceSign =
                            (z == z0 + 1) && (wz == 6);
                        const bool ventBar =
                            (z == z0 + 1) && (dy == 0) && (wz == 5);
                        if (eyeSlit) {
                            put_bits(g, sm, x, y, z, wz, kEdgeX0, mats().glass);
                        } else if (corniceSign) {
                            put_bits(g, sm, x, y, z, wz, kEdgeX0,
                                     mats().pipe_metal);
                        } else if (ventBar) {
                            put_bits(g, sm, x, y, z, wz, kEdgeX0, mats().tread);
                        } else {
                            put_bits(g, sm, x, y, z, wz, kEdgeX0,
                                     mats().plaster);
                        }
                    }
                }
            }
        }
    }
    put_bits(g, sm, wrap_macro(cx + 4), wrap_macro(cy + 3), z0, 0,
             0x00000000C0C00000ull, mats().rubble);
    put_bits(g, sm, wrap_macro(cx + 4), wrap_macro(cy + 2), z0, 0,
             0x0024420000422400ull, mats().rubble_glass);
}

void stamp_avenue_checkpoints(const CityPlan& plan, MacroGrid& g,
                              SubField<CellType>& sm) {
    for (int nj = 0; nj < kLatticeDim; ++nj) {
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            if (((ni + nj) & 1) == 0) continue;
            const int cx = lattice_coord(ni);
            const int cy = lattice_coord(nj);
            for (int dy = -1; dy <= 0; ++dy) {
                const int bx = wrap_macro(cx + 3);
                const int by = wrap_macro(cy + dy);
                const std::uint8_t s = plan.surf[p2(bx, by)];
                if (s != kSurfWalk && s != kSurfRoad) continue;
                for (int wz = 0; wz < 4; ++wz) {
                    put_bits(g, sm, bx, by, kKhrushiGroundCoord, wz,
                             kBandXLo,
                             wz < 2 ? mats().brick : mats().rubble_concrete);
                }
            }
            const int sx = wrap_macro(cx + kFastLobbyR);
            const int sy = wrap_macro(cy - kFastLobbyR);
            put_bits(g, sm, sx, sy, kKhrushiGroundCoord, 5, ~std::uint64_t{0},
                     mats().pipe_metal);
        }
    }
}

void stamp_avenue_gantries(MacroGrid& g, SubField<CellType>& sm) {
    static constexpr int kMidT[4] = {0, 32, 64, 96};
    static constexpr std::uint64_t kPost2x2 = 0x0000001818000000ull;
    static constexpr std::uint64_t kPipeSpanX = 0x0000FF0000FF0000ull;
    static constexpr std::uint64_t kPipeSpanY = 0x2424242424242424ull;
    static constexpr std::uint64_t kBeamSpanX = 0x000000FFFF000000ull;
    static constexpr std::uint64_t kBeamSpanY = 0x1818181818181818ull;

    auto stamp_span = [&](bool alongY, int rc, int t) {
        const int dLo = kRoadHalfLo - kWalkW;
        const int dHi = kRoadHalfHi + kWalkW;
        for (int sideD : {dLo, dHi}) {
            const int px = wrap_macro(alongY ? (rc + sideD) : t);
            const int py = wrap_macro(alongY ? t : (rc + sideD));
            for (int z = kKhrushiGroundCoord; z <= 21; ++z) {
                if (!g.mask(px, py, z).empty()) continue;
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, px, py, z, wz, kPost2x2,
                             (z == kKhrushiGroundCoord && wz < 3)
                                 ? mats().dirty_concrete
                                 : ((z & 3) == 0 ? mats().rust
                                                 : mats().pipe_metal));
                }
            }
        }
        const std::uint64_t pMask = alongY ? kPipeSpanX : kPipeSpanY;
        const std::uint64_t bMask = alongY ? kBeamSpanX : kBeamSpanY;
        for (int d = dLo; d <= dHi; ++d) {
            const int sx = wrap_macro(alongY ? (rc + d) : t);
            const int sy = wrap_macro(alongY ? t : (rc + d));
            const bool isPost = (d == dLo || d == dHi);
            if (isPost || g.mask(sx, sy, 12).empty()) {
                put_bits(g, sm, sx, sy, 12, 2, bMask, mats().rust);
                put_bits(g, sm, sx, sy, 12, 3, pMask, mats().pipe_metal);
                put_bits(g, sm, sx, sy, 12, 4, pMask, mats().pipe_metal);
                put_bits(g, sm, sx, sy, 12, 5, bMask, mats().asbestos_slate);
            }
            if (isPost || g.mask(sx, sy, 21).empty()) {
                put_bits(g, sm, sx, sy, 21, 0, bMask, mats().dirty_concrete);
                put_bits(g, sm, sx, sy, 21, 1, bMask, mats().rust);
                put_bits(g, sm, sx, sy, 21, 2, pMask, mats().pipe_metal);
                put_bits(g, sm, sx, sy, 21, 3, pMask, mats().pipe_metal);
                put_bits(g, sm, sx, sy, 21, 4, bMask, mats().rust);
                put_bits(g, sm, sx, sy, 21, 5, ~std::uint64_t{0},
                         mats().asbestos_slate);
            }
        }
    };

    for (int r = 0; r < kLatticeDim; ++r) {
        const int rc = lattice_coord(r);
        for (int t : kMidT) {
            stamp_span(true, rc, t);
            stamp_span(false, rc, t);
        }
    }
}

}

void khrushi_bake_antourage(const World&, int number, std::uint32_t seed,
                            AntourageBake& out) {
    std::vector<KhrushiPole> poles;
    khrushi_poles(seed, number, poles);
    std::uint32_t strung = 0;
    const std::size_t pitchSteps = static_cast<std::size_t>(kMacroDim / 8);
    const float hookZ =
        static_cast<float>(kKhrushiGroundCoord * kSubDim + kKhrushiPoleTopH -
                           1) *
        (kCellSize / 8.0f);

    auto attach = [&](const KhrushiPole& p, float along) {
        vec3 a{(static_cast<float>(p.x) + 0.5f) * kCellSize +
                   static_cast<float>(p.dx) * 0.3f,
               (static_cast<float>(p.y) + 0.5f) * kCellSize +
                   static_cast<float>(p.dy) * 0.3f,
               hookZ - 0.05f};
        if (p.dx != 0) a.y = along;
        else a.x = along;
        return a;
    };

    for (std::size_t line = 0; line < 16; ++line) {
        const std::size_t r = line / 4, k = line % 4;
        for (std::size_t i = 0; i < pitchSteps; ++i) {
            const std::size_t j = (i + 1) % pitchSteps;
            const KhrushiPole& pa = poles[(r * pitchSteps + i) * 4 + k];
            const KhrushiPole& pb = poles[(r * pitchSteps + j) * 4 + k];
            const float ta = (static_cast<float>(4u + 8u * i) + 0.5f) * kCellSize;
            const float tb = ta + 8.0f * kCellSize;
            WireChain c{};
            const vec3 a = attach(pa, ta);
            const vec3 b = attach(pb, tb);
            const float spanM = 8.0f * kCellSize;
            const float sag = 0.05f * spanM;
            for (int pt = 0; pt < kWirePoints; ++pt) {
                const float s = static_cast<float>(pt) /
                                static_cast<float>(kWirePoints - 1);
                vec3 q{a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s,
                       a.z + (b.z - a.z) * s};
                q.z -= sag * 4.0f * s * (1.0f - s);
                c.p[pt] = q;
            }
            c.restLen = spanM * 1.02f / static_cast<float>(kWirePoints - 1);
            {
                const int az = kKhrushiGroundCoord +
                               ((kKhrushiPoleTopH - 1) >> 3);
                const std::uint8_t hangFace = anchor_face_pack(2, -1);
                c.a0 = anchor_centre(pa.x, pa.y, az, hangFace);
                c.a1 = anchor_centre(pb.x, pb.y, az, hangFace);
            }
            c.pinMask = 0x81;
            c.matId = static_cast<std::uint8_t>(mats().rubber);
            out.wires.push_back(c);
            ++strung;
        }
    }
    const int azCross = kKhrushiGroundCoord + ((kKhrushiPoleTopH - 1) >> 3);
    const std::uint8_t hangFaceCross = anchor_face_pack(2, -1);
    for (std::size_t r = 0; r < static_cast<std::size_t>(kLatticeDim); ++r) {
        for (std::size_t i = 0; i < pitchSteps; i += 2u) {
            const float along =
                (static_cast<float>(4u + 8u * i) + 0.5f) * kCellSize;
            for (std::size_t pair = 0; pair < 2u; ++pair) {
                const KhrushiPole& pa = poles[(r * pitchSteps + i) * 4 + pair * 2];
                const KhrushiPole& pb =
                    poles[(r * pitchSteps + i) * 4 + pair * 2 + 1];
                const vec3 a = attach(pa, along);
                const vec3 b = attach(pb, along);
                const float spanM = 5.0f * kCellSize - 0.6f;
                const float sag = 0.05f * spanM;
                WireChain c{};
                for (int pt = 0; pt < kWirePoints; ++pt) {
                    const float s = static_cast<float>(pt) /
                                    static_cast<float>(kWirePoints - 1);
                    vec3 q{a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s,
                           a.z + (b.z - a.z) * s};
                    q.z -= sag * 4.0f * s * (1.0f - s);
                    c.p[pt] = q;
                }
                c.restLen = spanM * 1.02f / static_cast<float>(kWirePoints - 1);
                c.a0 = anchor_centre(pa.x, pa.y, azCross, hangFaceCross);
                c.a1 = anchor_centre(pb.x, pb.y, azCross, hangFaceCross);
                c.pinMask = 0x81;
                c.matId = static_cast<std::uint8_t>(mats().rubber);
                out.wires.push_back(c);
                ++strung;
            }
        }
    }
    std::fprintf(stderr, "[khrushi] street wires: %u strung, %zu total in bake\n",
                 strung, out.wires.size());
}

std::uint32_t khrushi_entrances(std::uint32_t seed, int number,
                                std::vector<KhrushiEntrance>& out) {
    CityPlan p;
    build_city_plan(p, seed, number);
    out.insert(out.end(), p.doors.begin(), p.doors.end());
    return static_cast<std::uint32_t>(p.doors.size());
}

std::uint32_t khrushi_roofs(std::uint32_t seed, int number,
                            std::vector<KhrushiRoof>& out) {
    CityPlan p;
    build_city_plan(p, seed, number);
    for (const Building& b : p.bldgs) {
        const std::uint8_t insetX = b.lenX > 2u ? 1u : 0u;
        const std::uint8_t insetY = b.lenY > 2u ? 1u : 0u;
        out.push_back(KhrushiRoof{
            static_cast<std::uint8_t>(wrap_macro(static_cast<int>(b.x0) + insetX)),
            static_cast<std::uint8_t>(wrap_macro(static_cast<int>(b.y0) + insetY)),
            static_cast<std::uint8_t>(b.lenX - 2u * insetX),
            static_cast<std::uint8_t>(b.lenY - 2u * insetY),
            static_cast<std::uint8_t>(kKhrushiGroundCoord +
                                      building_top_h(b) / kSubDim)});
    }
    return static_cast<std::uint32_t>(p.bldgs.size());
}

std::uint32_t khrushi_secrets(std::uint32_t seed, int number,
                              std::vector<KhrushiSecretBox>& out) {
    CityPlan p;
    build_city_plan(p, seed, number);
    out.insert(out.end(), p.secrets.begin(), p.secrets.end());
    return static_cast<std::uint32_t>(p.secrets.size());
}

std::uint32_t khrushi_bridges(std::uint32_t seed, int number,
                              std::vector<KhrushiBridgeSpot>& out) {
    CityPlan p;
    build_city_plan(p, seed, number);
    for (const SkyBridge& br : p.bridges) {
        const int baseH = static_cast<int>(br.storey) * kStoreyRise;
        const int cz = kKhrushiGroundCoord + (baseH >> 3);
        const int midY = (static_cast<int>(br.y0) + static_cast<int>(br.y1)) / 2;
        out.push_back(KhrushiBridgeSpot{
            br.x,
            static_cast<std::uint8_t>(wrap_macro(midY)),
            static_cast<std::uint8_t>(cz)});
    }
    return static_cast<std::uint32_t>(p.bridges.size());
}

std::uint32_t khrushi_poles(std::uint32_t, int,
                            std::vector<KhrushiPole>& out) {
    std::uint32_t n = 0;
    for (int r = 0; r < kLatticeDim; ++r) {
        const int rc = lattice_coord(r);
        const int lo = wrap_macro(rc + kRoadHalfLo - 1);
        const int hi = wrap_macro(rc + kRoadHalfHi + 1);
        for (int t = 4; t < kMacroDim; t += 8) {
            const std::uint8_t tt = static_cast<std::uint8_t>(t);
            out.push_back({static_cast<std::uint8_t>(lo), tt, +1, 0});
            out.push_back({static_cast<std::uint8_t>(hi), tt, -1, 0});
            out.push_back({tt, static_cast<std::uint8_t>(lo), 0, +1});
            out.push_back({tt, static_cast<std::uint8_t>(hi), 0, -1});
            n += 4;
        }
    }
    return n;
}

std::uint32_t khrushi_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out) {
    CityPlan p;
    build_city_plan(p, seed, number);
    std::uint32_t n = 0u;
    for (const Building& b : p.bldgs) {
        const int sections = building_sections(b);
        const std::uint8_t axis = b.axis ? 1u : 0u;
        const std::uint64_t doorFLo = b.axis ? kDoorYLo : kDoorXLo;
        const std::uint64_t doorFHi = b.axis ? kDoorYHi : kDoorXHi;
        for (int sec = 0; sec < sections; ++sec) {
            const int base = sec * kSectionLen;
            for (int side = 0; side < 2; ++side) {
                const int f1 = base + (side ? kSectionLen - 2 : 1);
                const int dc3 = b.courtSign > 0 ? 3 : kBldgDepth - 4;
                const int x = wrap_macro(bcellx(b, f1, dc3));
                const int y = wrap_macro(bcelly(b, f1, dc3));
                SubMask leaf{};
                const std::uint64_t pat = side ? doorFHi : doorFLo;
                for (std::size_t wz = 0; wz < kSubMaskWords; ++wz)
                    leaf.words[wz] = pat;
                out.push_back(Doorway{static_cast<std::uint8_t>(x),
                                      static_cast<std::uint8_t>(y),
                                      static_cast<std::uint8_t>(kKhrushiGroundCoord),
                                      1u, axis, leaf});
                ++n;
            }
        }
    }
    return n;
}

void khrushi_declare_rules(World& world, int,
                           std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kKhrushiGravity;
}

void khrushi_apply_rules(World& world, int number,
                         std::uint32_t seed) {
    CityPlan plan;
    build_city_plan(plan, seed, number);
    const CellType cWater = mats().water;
    const CellType cFuel = mats().fuel;
    for (const YardCollector& c : plan.collectors) {
        for (int dx = 1; dx + 1 < static_cast<int>(c.lenX); ++dx) {
            const int wx = wrap_macro(static_cast<int>(c.x0) + dx);
            const int wy = wrap_macro(static_cast<int>(c.y0));
            const SubMask& m = world.grid().mask(wx, wy, 1);
            for (int sz = 1; sz <= 4; ++sz) {
                for (int sy = 0; sy < kSubDim; ++sy) {
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        if (m.test(sub_bit(sx, sy, sz))) continue;
                        put_atom(world, wx, wy, 1, sx, sy, sz, cWater);
                    }
                }
            }
            if (c.hasFuel && (dx == 2 || dx == 3)) {
                for (int sy = 0; sy < kSubDim; ++sy) {
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        if (m.test(sub_bit(sx, sy, 5))) continue;
                        put_atom(world, wx, wy, 1, sx, sy, 5, cFuel);
                    }
                }
            }
        }
    }

    auto pour_ground_smear = [&](int tx, int ty, CellType liquid) {
        const int wx = wrap_macro(tx);
        const int wy = wrap_macro(ty);
        if (world.grid().mask(wx, wy, kKhrushiSlabZ).empty()) return;
        const SubMask& m = world.grid().mask(wx, wy, kKhrushiGroundCoord);
        for (int sy = 2; sy <= 5; ++sy) {
            for (int sx = 2; sx <= 5; ++sx) {
                if (((sx + sy) & 1) != 0) continue;
                if (m.test(sub_bit(sx, sy, 0))) continue;
                put_atom(world, wx, wy, kKhrushiGroundCoord, sx, sy, 0, liquid);
            }
        }
    };

    for (const KhrushiSecretBox& sb : plan.secrets) {
        pour_ground_smear(static_cast<int>(sb.x0) + 3, static_cast<int>(sb.y0),
                          mats().alcohol);
        pour_ground_smear(static_cast<int>(sb.x0) + 4, static_cast<int>(sb.y0),
                          mats().blood);
    }

    for (const Building& b : plan.bldgs) {
        if (b.broken == 0u) continue;
        const int La = b.axis ? b.lenY : b.lenX;
        const int rx = wrap_macro(bcellx(b, La - 1, 0));
        const int ry = wrap_macro(bcelly(b, La - 1, 0));
        const int bx = wrap_macro(b.axis ? rx : rx + 2);
        const int by = wrap_macro(b.axis ? ry + 2 : ry);
        pour_ground_smear(bx, by, mats().blood);
        pour_ground_smear(bx + 1, by, mats().alcohol);
    }

    for (int nj = 0; nj < kLatticeDim; ++nj) {
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            if (((ni + nj) & 1) == 0) continue;
            const int cx = lattice_coord(ni);
            const int cy = lattice_coord(nj);
            const CellType spill =
                ((ni & 1) == 0) ? mats().fuel : mats().alcohol;
            pour_ground_smear(cx + 2, cy - 1, spill);
            pour_ground_smear(cx + 2, cy, spill);
        }
    }
}

void generate_khrushi_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);

    sm.clear();
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y)
            for (int x = 0; x < kMacroDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    CityPlan plan;
    build_city_plan(plan, seed, number);

    sm.reserve_pages(160000);

    for (int y = 0; y < kMacroDim; ++y)
        for (int x = 0; x < kMacroDim; ++x) {
            const std::uint8_t s = plan.surf[p2(x, y)];
            if (s == kSurfPad) {
                put_cell(g, sm, x, y, kKhrushiSlabZ, mats().hub_pad);
                continue;
            }
            if (in_collector_trench(plan, x, y)) continue;
            for (int wz = 0; wz < kSubDim - 1; ++wz)
                put_bits(g, sm, x, y, kKhrushiSlabZ, wz, ~std::uint64_t{0},
                         mats().concrete);
            put_bits(g, sm, x, y, kKhrushiSlabZ, kSubDim - 1, ~std::uint64_t{0},
                     surf_mat(s, x, y));
        }

    for (const YardCollector& c : plan.collectors) stamp_yard_collector(g, sm, c);
    for (const Building& b : plan.bldgs)
        stamp_building(world, g, sm, b, plan.bridges);
    for (const SkyBridge& br : plan.bridges) stamp_sky_bridge(g, sm, br);
    for (const KhrushiSecretBox& sb : plan.secrets) stamp_secret_penal(g, sm, sb);
    stamp_yard_rubble(plan, g, sm, seed, number);

    std::vector<KhrushiPole> poles;
    khrushi_poles(seed, number, poles);
    for (const KhrushiPole& p : poles) stamp_pole(world, p);

    const CellType hubMats[4] = {
        mats().ceramic_tile,
        mats().lino,
        mats().door_steel,
        mats().rust,
    };
    for (int nj = 0; nj < kLatticeDim; ++nj)
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            const int cx = lattice_coord(ni), cy = lattice_coord(nj);
            const bool isLiftHub = ((ni & 1) == 0) && ((nj & 1) == 0);
            const int hubIdx = (nj / 2) * 2 + (ni / 2);
            const CellType accent = hubMats[hubIdx & 3];
            for (int sy = -1; sy <= 1; sy += 2)
                for (int sx = -1; sx <= 1; sx += 2) {
                    const int px = cx + sx * kFastLobbyR;
                    const int py = cy + sy * kFastLobbyR;
                    put_cell(g, sm, px, py, kKhrushiGroundCoord, mats().hub_pad);
                    if (isLiftHub) {
                        for (int wz = 4; wz <= 6; ++wz)
                            put_bits(g, sm, px, py, kKhrushiGroundCoord, wz,
                                     ~std::uint64_t{0}, accent);
                    }
                }
            if (isLiftHub) {
                for (int d = kFastLobbyR + 1; d <= kFastLobbyR + 8; ++d) {
                    put_bits(g, sm, cx + d, cy, kKhrushiSlabZ, kSubDim - 1,
                             0x0000FF0000FF0000ull, mats().pipe_metal);
                    put_bits(g, sm, cx - d, cy, kKhrushiSlabZ, kSubDim - 1,
                             0x0000FF0000FF0000ull, mats().pipe_metal);
                    put_bits(g, sm, cx, cy + d, kKhrushiSlabZ, kSubDim - 1,
                             0x2424242424242424ull, mats().pipe_metal);
                    put_bits(g, sm, cx, cy - d, kKhrushiSlabZ, kSubDim - 1,
                             0x2424242424242424ull, mats().pipe_metal);
                    put_bits(g, sm, cx + d, cy, kKhrushiSlabZ, kSubDim - 1,
                             0x000000FFFF000000ull, accent);
                    put_bits(g, sm, cx - d, cy, kKhrushiSlabZ, kSubDim - 1,
                             0x000000FFFF000000ull, accent);
                    put_bits(g, sm, cx, cy + d, kKhrushiSlabZ, kSubDim - 1,
                             0x1818181818181818ull, accent);
                    put_bits(g, sm, cx, cy - d, kKhrushiSlabZ, kSubDim - 1,
                             0x1818181818181818ull, accent);
                }
                for (int gside : {-1, 1}) {
                    for (int span = -2; span <= 2; ++span) {
                        put_bits(g, sm, cx + gside * kFastLobbyR, cy + span,
                                 kKhrushiGroundCoord + 2, 0,
                                 0x1818181818181818ull, mats().pipe_metal);
                        put_bits(g, sm, cx + span, cy + gside * kFastLobbyR,
                                 kKhrushiGroundCoord + 2, 0,
                                 0x000000FFFF000000ull, mats().pipe_metal);
                    }
                }
                stamp_hub_kiosk(g, sm, cx, cy);
            }
        }
    stamp_avenue_checkpoints(plan, g, sm);
    stamp_avenue_gantries(g, sm);
}

namespace {

template <class Visit>
void kh_room_plan(int number, std::uint32_t seed, Visit&& visit) {
    CityPlan plan;
    build_city_plan(plan, seed, number);

    enum { kFlatBed = 0, kFlatHall, kFlatKitchen, kFlatBath, kFlatPantry };
    std::int16_t declared[5][kVerbCount] = {};
    declared[kFlatBed][kVerbSleep] = 30;
    declared[kFlatHall][kVerbSleep] = 10;
    declared[kFlatHall][kVerbSocial] = 12;
    declared[kFlatKitchen][kVerbEat] = 12;
    declared[kFlatBath][kVerbToilet] = 20;
    declared[kFlatPantry][kVerbStore] = 15;
    declared[kFlatKitchen][kVerbDrink] = 14;
    declared[kFlatBath][kVerbDrink] = 10;

    struct FlatRoom {
        std::uint8_t role, f0, f1, j0, j1;
    };
    constexpr FlatRoom kFlatRooms[] = {
        {kFlatBed, 0, 0, 0, 2},
        {kFlatHall, 1, 2, 0, 2},
        {kFlatPantry, 0, 0, 3, 3},
        {kFlatKitchen, 0, 0, 4, 4},
        {kFlatBath, 0, 0, 5, 5},
    };

    std::int16_t declShelter[kVerbCount] = {};
    declShelter[kVerbStore] = 15;
    declShelter[kVerbShelter] = 24;

    for (const Building& b : plan.bldgs) {
        const int sections = building_sections(b);
        const int nStoreys = static_cast<int>(b.storeys);
        const int topH = building_top_h(b);
        for (int sec = 0; sec < sections; ++sec) {
            const int base = sec * kSectionLen;
            for (int side = 0; side < 2; ++side) {
                auto F = [&](int f) {
                    return base + (side ? kSectionLen - 1 - f : f);
                };
                auto DC = [&](int j) {
                    return b.courtSign > 0 ? j : kBldgDepth - 1 - j;
                };
                for (int s = 0; s < nStoreys; ++s) {
                    int r0 = -1, r1 = -1;
                    for (int r = 0; r * 8 < topH; ++r) {
                        if ((r * 8 + 4) / kStoreyRise != s) continue;
                        if (r0 < 0) r0 = r;
                        r1 = r;
                    }
                    if (r0 < 0) continue;
                    for (const FlatRoom& fr : kFlatRooms) {
                        if (b.broken != 0u && s == nStoreys - 1 &&
                            sec == sections - 1 && side == 1 &&
                            fr.role == kFlatBed)
                            continue;
                        const int fa0 = std::min(F(fr.f0), F(fr.f1));
                        const int fa1 = std::max(F(fr.f0), F(fr.f1));
                        const int dc0 = std::min(DC(fr.j0), DC(fr.j1));
                        const int dc1 = std::max(DC(fr.j0), DC(fr.j1));
                        const int x0 = bcellx(b, fa0, dc0);
                        const int y0 = bcelly(b, fa0, dc0);
                        const int x1 = bcellx(b, fa1, dc1);
                        const int y1 = bcelly(b, fa1, dc1);
                        const RoomBox box{
                            static_cast<std::uint8_t>(wrap_macro(x0)),
                            static_cast<std::uint8_t>(wrap_macro(y0)),
                            static_cast<std::uint8_t>(kKhrushiGroundCoord + r0),
                            static_cast<std::uint8_t>(x1 - x0 + 1),
                            static_cast<std::uint8_t>(y1 - y0 + 1),
                            static_cast<std::uint8_t>(r1 - r0 + 1)};
                        const bool isShelter =
                            (s == 0 && fr.role == kFlatPantry);
                        const std::uint16_t tags =
                            isShelter ? kRoomTagHermetic : 0u;
                        visit(box, tags,
                              isShelter ? declShelter : declared[fr.role]);
                    }
                }
            }
        }
    }

    std::int16_t declAve[kVerbCount] = {};
    declAve[kVerbSocial] = 2;
    for (int nj = 0; nj < kLatticeDim; ++nj) {
        const int cy = lattice_coord(nj);
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            const int cx = lattice_coord(ni);
            const RoomBox aveX{
                static_cast<std::uint8_t>(wrap_macro(cx + 4)),
                static_cast<std::uint8_t>(wrap_macro(cy - 2)),
                static_cast<std::uint8_t>(kKhrushiGroundCoord),
                24u, 4u, 2u};
            visit(aveX, 0u, declAve);
        }
    }
    for (int nj = 0; nj < kLatticeDim; nj += 2) {
        const int cy = lattice_coord(nj);
        for (int ni = 0; ni < kLatticeDim; ni += 2) {
            const int cx = lattice_coord(ni);
            const RoomBox aveY{
                static_cast<std::uint8_t>(wrap_macro(cx - 2)),
                static_cast<std::uint8_t>(wrap_macro(cy + 4)),
                static_cast<std::uint8_t>(kKhrushiGroundCoord),
                4u, 24u, 2u};
            visit(aveY, 0u, declAve);
        }
    }

    std::int16_t declWorkshop[kVerbCount] = {};
    declWorkshop[kVerbStore] = 20;
    declWorkshop[kVerbSocial] = 4;
    std::int16_t declCommKitchen[kVerbCount] = {};
    declCommKitchen[kVerbEat] = 10;
    declCommKitchen[kVerbDrink] = 8;
    std::int16_t declOuthouse[kVerbCount] = {};
    declOuthouse[kVerbToilet] = 15;
    declOuthouse[kVerbDrink] = 6;
    std::int16_t declYard[kVerbCount] = {};
    declYard[kVerbSocial] = 6;
    std::int16_t declHut[kVerbCount] = {};
    declHut[kVerbStore] = 12;
    const std::uint8_t svcZ = static_cast<std::uint8_t>(kKhrushiGroundCoord);
    for (int nj = 0; nj < kLatticeDim; nj += 2) {
        const int cy = lattice_coord(nj);
        for (int ni = 0; ni < kLatticeDim; ni += 2) {
            const int cx = lattice_coord(ni);
            const RoomBox svc[5] = {
                RoomBox{static_cast<std::uint8_t>(wrap_macro(cx - 2)),
                        static_cast<std::uint8_t>(wrap_macro(cy + 2)), svcZ,
                        2u, 2u, 1u},
                RoomBox{static_cast<std::uint8_t>(wrap_macro(cx + 1)),
                        static_cast<std::uint8_t>(wrap_macro(cy - 3)), svcZ,
                        2u, 2u, 1u},
                RoomBox{static_cast<std::uint8_t>(wrap_macro(cx - 3)),
                        static_cast<std::uint8_t>(wrap_macro(cy - 2)), svcZ,
                        2u, 2u, 1u},
                RoomBox{static_cast<std::uint8_t>(wrap_macro(cx + 2)),
                        static_cast<std::uint8_t>(wrap_macro(cy + 1)), svcZ,
                        2u, 2u, 1u},
                RoomBox{static_cast<std::uint8_t>(wrap_macro(cx - 2)),
                        static_cast<std::uint8_t>(wrap_macro(cy - 3)), svcZ,
                        2u, 1u, 1u},
            };
            const std::int16_t* svcDecl[5] = {
                declWorkshop, declCommKitchen, declOuthouse, declYard, declHut};
            for (int r = 0; r < 5; ++r) visit(svc[r], 0u, svcDecl[r]);
        }
    }
}

}

std::uint32_t khrushi_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t n = 0;
    kh_room_plan(number, seed,
                 [&](const RoomBox& box, std::uint16_t tags, const std::int16_t* decl) {
                     const std::uint16_t owner = floor_room_owner(seed, number, n, tags);
                     if (room_declare(out, &box, 1, tags, owner, decl) != kNoRoom) ++n;
                 });
    return n;
}

std::uint32_t khrushi_room_boxes(int number, std::uint32_t seed,
                                 std::vector<RoomBox>& out) {
    const std::size_t before = out.size();
    kh_room_plan(number, seed, [&](const RoomBox& box, std::uint16_t, const std::int16_t*) {
        out.push_back(box);
    });
    return static_cast<std::uint32_t>(out.size() - before);
}

}
