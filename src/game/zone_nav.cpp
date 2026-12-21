#include "game/zone_nav.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/jobs.h"
#include "core/rng.h"
#include "world/types.h"

namespace giga::game {
namespace {

// макс. глубина обрыва 16 м (штраф <= 448 << kZoneUnreachable)
inline constexpr int kZoneCliffCheckCells = 8;

struct ZonePairEdge {
    std::uint32_t pair;
    std::uint16_t cost;
};

struct HeapNode {
    std::uint32_t dist;
    std::uint32_t node;
};

inline bool heap_greater(const HeapNode& a, const HeapNode& b) {
    return a.dist > b.dist;
}

inline std::uint32_t pack_pair(RoomId a, RoomId b) {
    return a < b ? (static_cast<std::uint32_t>(a) << 16) | b
                 : (static_cast<std::uint32_t>(b) << 16) | a;
}

bool hangs(const StandField& stand, int x, int y, int z) {
    const GravityFrame gf = regime_frame(stand.regime);
    if (!gf.pull) return false;
    return stand.window(x, y, z, 2 * gf.axis + (gf.upSign > 0 ? 0 : 1)).open;
}

int cell_drop_depth(const StandField& stand, int x, int y, int z) {
    const CellStep down = regime_down(stand.regime);
    if (down.x == 0 && down.y == 0 && down.z == 0) return 0;
    int cx = wrap_macro(x), cy = wrap_macro(y), cz = wrap_macro(z);
    int drop = 0;
    while (drop < kZoneCliffCheckCells) {
        if (!hangs(stand, cx, cy, cz)) break;
        cx = wrap_macro(cx + down.x);
        cy = wrap_macro(cy + down.y);
        cz = wrap_macro(cz + down.z);
        ++drop;
    }
    return drop;
}

std::uint16_t face_transition_cost(const StandField& stand, int ax, int ay, int az,
                                   int bx, int by, int bz) {
    const CellStep down = regime_down(stand.regime);
    if (down.x == 0 && down.y == 0 && down.z == 0) return 1u;
    const int da = cell_drop_depth(stand, ax, ay, az);
    const int db = cell_drop_depth(stand, bx, by, bz);
    const int maxDrop = da > db ? da : db;
    if (maxDrop <= kZoneCliffFreeCells) return 1u;
    return static_cast<std::uint16_t>(
        kZoneCliffBaseCost * static_cast<std::uint16_t>(maxDrop - kZoneCliffFreeCells));
}

// Целевое число секторов, минимизирующее память S² + Z²/S:
// d/dS (S² + Z²/S) = 2S − Z²/S² = 0 => S = floor((Z²/2)^(1/3)), зажато в [1, Z].
inline std::uint32_t target_sector_count(std::uint32_t z) {
    if (z <= 1u) return z;
    const double sRaw =
        std::cbrt(static_cast<double>(z) * static_cast<double>(z) * 0.5);
    std::uint32_t s = static_cast<std::uint32_t>(std::floor(sRaw));
    if (s < 1u) s = 1u;
    if (s > z) s = z;
    return s;
}

// Проверка связности сектора `t` после удаления из него вершины `dropV`.
// Работает на O(|t|) без аллокаций: `verts` содержит вершины сектора `t`.
bool sector_connected_without(const ZoneGraph& g,
                              const std::vector<std::uint32_t>& secId,
                              std::uint32_t t,
                              const std::vector<std::uint32_t>& verts,
                              std::uint32_t dropV,
                              std::vector<std::uint32_t>& stamp,
                              std::uint32_t& curStamp,
                              std::vector<std::uint32_t>& bfsQ) {
    // 1 оставшаяся вершина всегда связна
    if (verts.size() <= 2u) return verts.size() == 2u;
    std::uint32_t start = UINT32_MAX;
    for (std::uint32_t u : verts) {
        if (u != dropV) {
            start = u;
            break;
        }
    }
    if (start == UINT32_MAX) return false;
    ++curStamp;
    if (curStamp == 0u) {
        std::fill(stamp.begin(), stamp.end(), 0u);
        curStamp = 1u;
    }
    bfsQ.clear();
    stamp[start] = curStamp;
    bfsQ.push_back(start);
    for (std::size_t h = 0; h < bfsQ.size(); ++h) {
        const std::uint32_t u = bfsQ[h];
        for (const RoomId* it = g.begin(u); it != g.end(u); ++it) {
            const RoomId nb = *it;
            if (nb == kNoRoom || nb > g.zones) continue;
            const std::uint32_t v = static_cast<std::uint32_t>(nb) - 1u;
            if (v == dropV || secId[v] != t || stamp[v] == curStamp) continue;
            stamp[v] = curStamp;
            bfsQ.push_back(v);
        }
    }
    return bfsQ.size() == verts.size() - 1u;
}

// Детерминированная разбивка `ZoneGraph` на связные сбалансированные секторы.
// Возвращает число секторов S и плотный `sectorOf[0..Z-1]` в [0..S-1].
std::uint32_t partition_zone_graph(const ZoneGraph& g,
                                   std::vector<std::uint16_t>& outSectorOf) {
    const std::uint32_t Z = g.zones;
    outSectorOf.assign(Z, 0u);
    if (Z == 0u) return 0u;

    const std::uint32_t sTarget = target_sector_count(Z);
    const std::uint32_t idealCap =
        std::max<std::uint32_t>(1u, (Z + sTarget - 1u) / sTarget);

    std::vector<std::uint32_t> secId(Z, UINT32_MAX);
    std::vector<std::vector<std::uint32_t>> secVerts;
    std::vector<std::uint8_t> secIsIsolated;
    secVerts.reserve(sTarget + 64u);
    secIsIsolated.reserve(sTarget + 64u);
    std::uint32_t bigZ = 0u;

    // Временные буферы переиспользуются по всем компонентам.
    std::vector<std::uint8_t> compVisited(Z, 0u);
    std::vector<std::uint8_t> inFrontier(Z, 0u);
    std::vector<std::uint32_t> comp;
    std::vector<std::uint32_t> frontier;
    std::vector<std::uint32_t> sq;
    std::vector<std::uint32_t> stamp(Z, 0u);
    std::vector<std::uint32_t> bfsQ;
    std::uint32_t curStamp = 1u;

    for (std::uint32_t root = 0; root < Z; ++root) {
        if (compVisited[root]) continue;
        // 1. Выделяем связную компоненту в BFS-порядке.
        comp.clear();
        compVisited[root] = 1u;
        comp.push_back(root);
        for (std::size_t h = 0; h < comp.size(); ++h) {
            const std::uint32_t u = comp[h];
            for (const RoomId* it = g.begin(u); it != g.end(u); ++it) {
                const RoomId nb = *it;
                if (nb == kNoRoom || nb > Z) continue;
                const std::uint32_t v = static_cast<std::uint32_t>(nb) - 1u;
                if (!compVisited[v]) {
                    compVisited[v] = 1u;
                    comp.push_back(v);
                }
            }
        }

        const std::uint32_t K = static_cast<std::uint32_t>(comp.size());
        // Маленькую компоненту целиком кладём в один изолированный сектор:
        // она не имеет внешних рёбер и не попадает в матрицу `sectorDist`.
        if (sTarget == 1u || K <= idealCap + idealCap / 2u) {
            const std::uint32_t sid = static_cast<std::uint32_t>(secVerts.size());
            secVerts.emplace_back(comp.begin(), comp.end());
            secIsIsolated.push_back(1u);
            for (std::uint32_t v : comp) secId[v] = sid;
            continue;
        }
        bigZ += K;

        // 2. Крупная компонента: целимся в kK сбалансированных кусков по ~capK зон.
        const std::uint32_t kK =
            std::max<std::uint32_t>(2u, (K + idealCap / 2u) / idealCap);
        const std::uint32_t capK =
            std::max<std::uint32_t>(2u, (K + kK - 1u) / kK);
        const std::uint32_t minK = std::max<std::uint32_t>(2u, capK / 2u);
        const std::uint32_t maxK =
            std::max<std::uint32_t>(capK + 2u, (capK * 3u) / 2u);

        const std::uint32_t firstSec = static_cast<std::uint32_t>(secVerts.size());
        frontier.clear();
        std::size_t frontierHead = 0;
        std::size_t compCursor = 0;
        std::uint32_t assigned = 0;

        // Фаза А: связное BFS-выращивание по фронту с капом capK.
        while (assigned < K) {
            std::uint32_t seed = UINT32_MAX;
            std::uint32_t bestDeg = UINT32_MAX;
            std::size_t checked = 0;
            while (frontierHead < frontier.size() &&
                   secId[frontier[frontierHead]] != UINT32_MAX) {
                ++frontierHead;
            }
            for (std::size_t i = frontierHead;
                 i < frontier.size() && checked < 512u; ++i) {
                const std::uint32_t cand = frontier[i];
                if (secId[cand] != UINT32_MAX) continue;
                ++checked;
                std::uint32_t freeDeg = 0;
                for (const RoomId* it = g.begin(cand); it != g.end(cand); ++it) {
                    const RoomId nb = *it;
                    if (nb == kNoRoom || nb > Z) continue;
                    if (secId[static_cast<std::uint32_t>(nb) - 1u] == UINT32_MAX)
                        ++freeDeg;
                }
                if (freeDeg < bestDeg) {
                    bestDeg = freeDeg;
                    seed = cand;
                    if (bestDeg <= 1u) break;
                }
            }
            if (seed == UINT32_MAX) {
                while (compCursor < comp.size() &&
                       secId[comp[compCursor]] != UINT32_MAX) {
                    ++compCursor;
                }
                seed = comp[compCursor++];
            }

            const std::uint32_t sid = static_cast<std::uint32_t>(secVerts.size());
            sq.clear();
            secId[seed] = sid;
            sq.push_back(seed);
            std::size_t hSafe = 0;
            std::size_t hAny = 0;
            while (sq.size() < capK && (hSafe < sq.size() || hAny < sq.size())) {
                const bool safeOnly = hSafe < sq.size();
                const std::uint32_t u = safeOnly ? sq[hSafe++] : sq[hAny++];
                const std::uint32_t deg = g.degree(u);
                for (std::uint32_t slot = 0; slot < deg; ++slot) {
                    if (safeOnly && g.edge_cost(u, slot) > 1u) continue;
                    const RoomId nb = g.begin(u)[slot];
                    if (nb == kNoRoom || nb > Z) continue;
                    const std::uint32_t v = static_cast<std::uint32_t>(nb) - 1u;
                    if (secId[v] != UINT32_MAX) continue;
                    secId[v] = sid;
                    sq.push_back(v);
                    if (sq.size() >= capK) break;
                }
            }
            for (std::uint32_t u : sq) {
                for (const RoomId* it = g.begin(u); it != g.end(u); ++it) {
                    const RoomId nb = *it;
                    if (nb == kNoRoom || nb > Z) continue;
                    const std::uint32_t v = static_cast<std::uint32_t>(nb) - 1u;
                    if (secId[v] == UINT32_MAX && !inFrontier[v]) {
                        inFrontier[v] = 1u;
                        frontier.push_back(v);
                    }
                }
            }
            assigned += static_cast<std::uint32_t>(sq.size());
            secVerts.emplace_back(sq.begin(), sq.end());
            secIsIsolated.push_back(0u);
        }

        const std::uint32_t endSec = static_cast<std::uint32_t>(secVerts.size());

        // Фаза Б: слияние мелких хвостов (< minK) с наименьшим смежным сектором в пределах maxK.
        bool mergedAny = true;
        while (mergedAny) {
            mergedAny = false;
            for (std::uint32_t s = firstSec; s < endSec; ++s) {
                const std::size_t sz = secVerts[s].size();
                if (sz == 0u || sz >= minK) continue;
                std::uint32_t bestT = UINT32_MAX;
                std::uint16_t bestCost = UINT16_MAX;
                std::size_t bestSize = SIZE_MAX;
                for (std::uint32_t u : secVerts[s]) {
                    const std::uint32_t deg = g.degree(u);
                    for (std::uint32_t slot = 0; slot < deg; ++slot) {
                        const RoomId nb = g.begin(u)[slot];
                        if (nb == kNoRoom || nb > Z) continue;
                        const std::uint32_t t =
                            secId[static_cast<std::uint32_t>(nb) - 1u];
                        if (t == s || t < firstSec || t >= endSec) continue;
                        const std::size_t tz = secVerts[t].size();
                        if (tz == 0u || sz + tz > maxK) continue;
                        const std::uint16_t ec = g.edge_cost(u, slot);
                        if (ec < bestCost ||
                            (ec == bestCost &&
                             (tz < bestSize || (tz == bestSize && t < bestT)))) {
                            bestCost = ec;
                            bestSize = tz;
                            bestT = t;
                        }
                    }
                }
                if (bestT != UINT32_MAX) {
                    for (std::uint32_t u : secVerts[s]) {
                        secId[u] = bestT;
                        secVerts[bestT].push_back(u);
                    }
                    secVerts[s].clear();
                    mergedAny = true;
                }
            }
        }

        // Фаза В: перетягивание неартикуляционных граничных вершин от крупных соседей
        // в оставшиеся мелкие секторы (< minK), не допуская разрыва связности донора.
        for (std::uint32_t s = firstSec; s < endSec; ++s) {
            while (!secVerts[s].empty() && secVerts[s].size() < minK) {
                std::uint32_t bestV = UINT32_MAX;
                std::uint32_t bestT = UINT32_MAX;
                std::size_t bestTSize = secVerts[s].size() + 1u;
                for (std::uint32_t u : secVerts[s]) {
                    for (const RoomId* it = g.begin(u); it != g.end(u); ++it) {
                        const RoomId nb = *it;
                        if (nb == kNoRoom || nb > Z) continue;
                        const std::uint32_t v = static_cast<std::uint32_t>(nb) - 1u;
                        const std::uint32_t t = secId[v];
                        if (t == s || t < firstSec || t >= endSec) continue;
                        const std::size_t tz = secVerts[t].size();
                        if (tz <= bestTSize) continue;
                        if (!sector_connected_without(g, secId, t, secVerts[t],
                                                      v, stamp, curStamp, bfsQ))
                            continue;
                        bestTSize = tz;
                        bestT = t;
                        bestV = v;
                    }
                }
                if (bestV == UINT32_MAX) break;
                secId[bestV] = s;
                secVerts[s].push_back(bestV);
                auto& tv = secVerts[bestT];
                for (std::size_t i = 0; i < tv.size(); ++i) {
                    if (tv[i] == bestV) {
                        tv[i] = tv.back();
                        tv.pop_back();
                        break;
                    }
                }
            }
        }

    }

    const std::uint32_t sDistTarget = bigZ ? target_sector_count(bigZ) : 0u;
    const std::uint32_t softMax =
        std::max<std::uint32_t>(4u, (idealCap * 3u) / 2u);
    const std::uint32_t hardMax = std::max<std::uint32_t>(4u, idealCap * 2u);
    const std::uint32_t totalS = static_cast<std::uint32_t>(secVerts.size());
    std::vector<std::uint8_t> secBusy;
    struct MergeCand {
        std::uint64_t prod;
        std::uint32_t sum;
        std::uint32_t a;
        std::uint32_t b;
    };
    std::vector<MergeCand> cands;
    auto merge_rounds = [&](std::uint32_t capSum, int maxRounds) {
        for (int round = 0; round < maxRounds; ++round) {
            std::uint32_t liveSec = 0u;
            for (std::uint32_t s = 0u; s < totalS; ++s)
                if (!secVerts[s].empty() && !secIsIsolated[s]) ++liveSec;
            if (liveSec <= sDistTarget) break;
            cands.clear();
            for (std::uint32_t s = 0u; s < totalS; ++s) {
                if (secIsIsolated[s]) continue;
                const std::uint32_t sz =
                    static_cast<std::uint32_t>(secVerts[s].size());
                if (sz == 0u) continue;
                for (std::uint32_t u : secVerts[s]) {
                    for (const RoomId* it = g.begin(u); it != g.end(u); ++it) {
                        const RoomId nb = *it;
                        if (nb == kNoRoom || nb > Z) continue;
                        const std::uint32_t t =
                            secId[static_cast<std::uint32_t>(nb) - 1u];
                        if (t <= s || secIsIsolated[t]) continue;
                        const std::uint32_t tz =
                            static_cast<std::uint32_t>(secVerts[t].size());
                        if (tz == 0u || sz + tz > capSum) continue;
                        const std::uint64_t prod =
                            static_cast<std::uint64_t>(sz) * tz;
                        if (2ull * prod >= 2ull * liveSec - 1ull) continue;
                        cands.push_back(MergeCand{prod, sz + tz, s, t});
                    }
                }
            }
            if (cands.empty()) break;
            std::sort(cands.begin(), cands.end(),
                      [](const MergeCand& x, const MergeCand& y) {
                          if (x.prod != y.prod) return x.prod < y.prod;
                          if (x.sum != y.sum) return x.sum < y.sum;
                          if (x.a != y.a) return x.a < y.a;
                          return x.b < y.b;
                      });
            secBusy.assign(totalS, 0u);
            bool anyMerged = false;
            for (const MergeCand& c : cands) {
                if (secBusy[c.a] || secBusy[c.b]) continue;
                if (secVerts[c.a].empty() || secVerts[c.b].empty()) continue;
                const std::uint32_t sz =
                    static_cast<std::uint32_t>(secVerts[c.a].size());
                const std::uint32_t tz =
                    static_cast<std::uint32_t>(secVerts[c.b].size());
                if (sz + tz > capSum) continue;
                if (2ull * static_cast<std::uint64_t>(sz) * tz >=
                    2ull * liveSec - 1ull)
                    continue;
                std::uint32_t keep = c.a;
                std::uint32_t drop = c.b;
                if (tz > sz) std::swap(keep, drop);
                for (std::uint32_t u : secVerts[drop]) {
                    secId[u] = keep;
                    secVerts[keep].push_back(u);
                }
                secVerts[drop].clear();
                secBusy[keep] = 1u;
                secBusy[drop] = 1u;
                --liveSec;
                anyMerged = true;
                if (liveSec <= sDistTarget) break;
            }
            if (!anyMerged) break;
        }
    };
    merge_rounds(softMax, 12);
    merge_rounds(hardMax, 16);
    // Перетягиваем граничные неартикуляционные вершины от более крупных соседей
    // к более мелким (уменьшая ΣZ_s²) и добиваем возможные слияния.
    for (int pass = 0; pass < 2; ++pass) {
        bool movedAny = false;
        for (std::uint32_t s = 0u; s < totalS; ++s) {
            if (secIsIsolated[s]) continue;
            while (!secVerts[s].empty() && secVerts[s].size() < idealCap) {
                std::uint32_t bestV = UINT32_MAX;
                std::uint32_t bestT = UINT32_MAX;
                std::size_t bestTSize = secVerts[s].size() + 2u;
                for (std::uint32_t u : secVerts[s]) {
                    for (const RoomId* it = g.begin(u); it != g.end(u); ++it) {
                        const RoomId nb = *it;
                        if (nb == kNoRoom || nb > Z) continue;
                        const std::uint32_t v =
                            static_cast<std::uint32_t>(nb) - 1u;
                        const std::uint32_t t = secId[v];
                        if (t == s) continue;
                        const std::size_t tz = secVerts[t].size();
                        if (tz < bestTSize) continue;
                        if (!sector_connected_without(g, secId, t, secVerts[t],
                                                      v, stamp, curStamp, bfsQ))
                            continue;
                        bestTSize = tz;
                        bestT = t;
                        bestV = v;
                    }
                }
                if (bestV == UINT32_MAX) break;
                secId[bestV] = s;
                secVerts[s].push_back(bestV);
                auto& tv = secVerts[bestT];
                for (std::size_t i = 0; i < tv.size(); ++i) {
                    if (tv[i] == bestV) {
                        tv[i] = tv.back();
                        tv.pop_back();
                        break;
                    }
                }
                movedAny = true;
            }
        }
        if (!movedAny) break;
    }
    merge_rounds(hardMax, 8);

    // Компактизация непустых секторов в плотный диапазон [0..S-1] в порядке зон 0..Z-1.
    std::vector<std::uint32_t> remap(secVerts.size(), UINT32_MAX);
    std::uint32_t S = 0u;
    for (std::uint32_t z = 0; z < Z; ++z) {
        const std::uint32_t raw = secId[z];
        if (remap[raw] == UINT32_MAX) remap[raw] = S++;
        outSectorOf[z] = static_cast<std::uint16_t>(remap[raw]);
    }
    return S;
}

struct SectorEdge {
    std::uint16_t fromSec;
    std::uint16_t toSec;
    std::uint16_t cost;
    RoomId portal;
};

void flood_toward(std::uint8_t* plane, std::vector<std::uint32_t>& q,
                  std::vector<std::uint32_t>& next, const RoomId* zoneOf,
                  const StandField& stand) {
    const int W = kMacroDim;
    for (;;) {
        for (std::size_t head = 0; head < q.size(); ++head) {
            const std::uint32_t c = q[head];
            const int cz = static_cast<int>(c) / (W * W);
            const int cy = (static_cast<int>(c) / W) % W;
            const int cx = static_cast<int>(c) % W;
            const RoomId mine = zoneOf[c];
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(cx + nav::kNavDir[d][0]);
                const int ny = wrap_macro(cy + nav::kNavDir[d][1]);
                const int nz = wrap_macro(cz + nav::kNavDir[d][2]);
                const std::size_t ni = macro_index(nx, ny, nz);
                if (zoneOf[ni] != mine) continue;
                if (plane[ni] != kZoneFlowNone) continue;
                if (!stand.window(cx, cy, cz, d).open) continue;
                plane[ni] = static_cast<std::uint8_t>(d ^ 1);
                if (!hangs(stand, nx, ny, nz))
                    q.push_back(static_cast<std::uint32_t>(ni));
                else
                    next.push_back(static_cast<std::uint32_t>(ni));
            }
        }
        if (next.empty()) break;
        q.swap(next);
        next.clear();
    }
}

void bake_zone_home(const FloorRooms& fr, const ZonePartition& part,
                    const StandField& stand, ZoneFlow& out) {
    out.home.clear();
    if (!part.built() || !stand.built() ||
        fr.roomAt.size() < kMacroCells || part.at.size() < kMacroCells)
        return;
    out.home.assign(kMacroCells, kZoneFlowNone);
    std::vector<std::uint32_t> q, next;
    q.reserve(1u << 16);
    next.reserve(1u << 12);
    const int W = kMacroDim;
    for (std::size_t i = 0; i < kMacroCells; ++i) {
        const RoomId z = part.at[i];
        if (z == kNoRoom || fr.roomAt[i] != z) continue;
        out.home[i] = kZoneFlowHome;
        const int cz = static_cast<int>(i) / (W * W);
        const int cy = (static_cast<int>(i) / W) % W;
        const int cx = static_cast<int>(i) % W;
        if (!hangs(stand, cx, cy, cz))
            q.push_back(static_cast<std::uint32_t>(i));
        else
            next.push_back(static_cast<std::uint32_t>(i));
    }
    flood_toward(out.home.data(), q, next, part.at.data(), stand);
}

}

RoomId ZonePartition::cell(int x, int y, int z) const {
    if (at.size() < kMacroCells) return kNoRoom;
    return at[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))];
}

static void bake_zone_partition(const FloorRooms& fr, const StandField& stand,
                                ZonePartition& out) {
    out = ZonePartition{};
    if (!stand.built() || fr.roomAt.size() < kMacroCells ||
        fr.empty() || fr.size() >= kZoneUnreachable)
        return;
    out.zones = static_cast<std::uint32_t>(fr.size());
    out.at.assign(kMacroCells, kNoRoom);
    RoomId* at = out.at.data();

    std::vector<std::uint32_t> q;
    q.reserve(1u << 16);
    // Семена тоже проходят касание: объявленная клетка посреди воздуха — не место, тело из неё упадёт
    for (std::size_t i = 0; i < kMacroCells; ++i) {
        const RoomId rid = fr.roomAt[i];
        if (rid == kNoRoom || rid > out.zones) continue;
        const int x = static_cast<int>(i % kMacroDim);
        const int y = static_cast<int>((i / kMacroDim) % kMacroDim);
        const int z = static_cast<int>(i / (kMacroDim * kMacroDim));
        if (!stand.rest(x, y, z)) continue;
        at[i] = rid;
        q.push_back(static_cast<std::uint32_t>(i));
    }
    if (q.empty()) {
        out = ZonePartition{};
        return;
    }

    const int W = kMacroDim;
    for (std::size_t head = 0; head < q.size(); ++head) {
        const std::uint32_t ci = q[head];
        const int cz = static_cast<int>(ci) / (W * W);
        const int cy = (static_cast<int>(ci) / W) % W;
        const int cx = static_cast<int>(ci) % W;
        const RoomId owner = at[ci];
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(cx + nav::kNavDir[d][0]);
            const int ny = wrap_macro(cy + nav::kNavDir[d][1]);
            const int nz = wrap_macro(cz + nav::kNavDir[d][2]);
            const std::size_t ni = macro_index(nx, ny, nz);
            if (at[ni] != kNoRoom) continue;
            if (!stand.window(cx, cy, cz, d).open) continue;
            if (!stand.rest(nx, ny, nz)) continue;
            at[ni] = owner;
            q.push_back(static_cast<std::uint32_t>(ni));
        }
    }
    out.cells = static_cast<std::uint32_t>(q.size());
}

static void bake_zone_graph(const ZonePartition& part, const StandField& stand, ZoneGraph& out) {
    out = ZoneGraph{};
    const std::size_t zones = part.zones;
    if (!part.built() || !stand.built() ||
        part.at.size() < kMacroCells)
        return;
    // Кап u16 как у RoomId: зона 65536 молча свернулась бы в 0 = kNoRoom
    // не бейкуем ложь; вызывающий увидит !built()
    if (zones >= kZoneUnreachable) return;
    out.zones = static_cast<std::uint32_t>(zones);

    std::vector<ZonePairEdge> pairs;
    pairs.reserve(1u << 16);
    const RoomId* zoneOf = part.at.data();
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y)
            for (int x = 0; x < kMacroDim; ++x) {
                const RoomId a = zoneOf[macro_index(x, y, z)];
                if (a == kNoRoom || a > zones) continue;
                for (int axis = 0; axis < 3; ++axis) {
                    const int nx = axis == 0 ? wrap_macro(x + 1) : x;
                    const int ny = axis == 1 ? wrap_macro(y + 1) : y;
                    const int nz = axis == 2 ? wrap_macro(z + 1) : z;
                    const RoomId b = zoneOf[macro_index(nx, ny, nz)];
                    if (b == kNoRoom || b == a || b > zones) continue;
                    if (!stand.window(x, y, z, 2 * axis + 1).open) continue;
                    const std::uint16_t edgeCost =
                        face_transition_cost(stand, x, y, z, nx, ny, nz);
                    pairs.push_back(ZonePairEdge{pack_pair(a, b), edgeCost});
                }
            }

    // Дедуп: берём минимальную цену среди всех граней между парой зон.
    std::sort(pairs.begin(), pairs.end(),
              [](const ZonePairEdge& l, const ZonePairEdge& r) {
                  if (l.pair != r.pair) return l.pair < r.pair;
                  return l.cost < r.cost;
              });
    pairs.erase(std::unique(pairs.begin(), pairs.end(),
                            [](const ZonePairEdge& l, const ZonePairEdge& r) {
                                return l.pair == r.pair;
                            }),
                pairs.end());

    // ВТОРОЙ ПРОХОД — степени, префиксная сумма, заполнение. Ребро
    // неориентированное, поэтому каждая пара даёт ДВЕ записи.
    out.offset.assign(zones + 1, 0);
    for (const ZonePairEdge& e : pairs) {
        ++out.offset[static_cast<RoomId>(e.pair >> 16) - 1 + 1];
        ++out.offset[static_cast<RoomId>(e.pair & 0xFFFFu) - 1 + 1];
    }
    for (std::size_t i = 1; i <= zones; ++i) out.offset[i] += out.offset[i - 1];
    out.nbr.assign(out.offset[zones], kNoRoom);
    out.cost.assign(out.offset[zones], 1u);
    std::vector<std::uint32_t> cursor(out.offset.begin(), out.offset.end() - 1);
    for (const ZonePairEdge& e : pairs) {
        const RoomId a = static_cast<RoomId>(e.pair >> 16);
        const RoomId b = static_cast<RoomId>(e.pair & 0xFFFFu);
        const std::uint32_t ia = cursor[a - 1]++;
        const std::uint32_t ib = cursor[b - 1]++;
        out.nbr[ia] = b;
        out.cost[ia] = e.cost;
        out.nbr[ib] = a;
        out.cost[ib] = e.cost;
    }
}

static void bake_zone_dist(const ZoneGraph& g, ZoneDist& out, int threads,
                    const std::atomic<bool>* cancel) {
    out = ZoneDist{};
    if (!g.built() || g.zones >= kZoneUnreachable) return;
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) return;

    const std::uint32_t Z = g.zones;
    out.zones = Z;
    out.sectors = partition_zone_graph(g, out.sectorOf);
    const std::uint32_t S = out.sectors;
    if (S == 0u || S >= kZoneUnreachable) {
        out = ZoneDist{};
        return;
    }

    // 1. Локальные индексы зон внутри своих секторов и CSR сектор -> зоны.
    out.sectorSize.assign(S, 0u);
    out.localIdx.assign(Z, 0u);
    for (std::uint32_t z = 0; z < Z; ++z) {
        const std::uint16_t s = out.sectorOf[z];
        out.localIdx[z] = out.sectorSize[s]++;
    }

    std::vector<std::uint32_t> secVertOff(S + 1u, 0u);
    out.intraOffset.assign(S + 1u, 0u);
    for (std::uint32_t s = 0; s < S; ++s) {
        const std::uint32_t sz = out.sectorSize[s];
        const std::uint64_t nextIntra =
            static_cast<std::uint64_t>(out.intraOffset[s]) +
            static_cast<std::uint64_t>(sz) * sz;
        if (nextIntra > UINT32_MAX) {
            out = ZoneDist{};
            return;
        }
        secVertOff[s + 1u] = secVertOff[s] + sz;
        out.intraOffset[s + 1u] = static_cast<std::uint32_t>(nextIntra);
    }
    std::vector<std::uint32_t> secVerts(Z, 0u);
    for (std::uint32_t z = 0; z < Z; ++z) {
        const std::uint16_t s = out.sectorOf[z];
        secVerts[secVertOff[s] + out.localIdx[z]] = z;
    }

    // 2. Собираем межсекторные рёбра и канонические порталы + флаг границы.
    std::vector<std::uint8_t> isBorder(Z, 0u);
    std::vector<SectorEdge> edges;
    edges.reserve(g.nbr.size() / 4u + 16u);
    for (std::uint32_t u = 0; u < Z; ++u) {
        const std::uint16_t sU = out.sectorOf[u];
        const std::uint32_t deg = g.degree(u);
        for (std::uint32_t slot = 0; slot < deg; ++slot) {
            const RoomId nb = g.begin(u)[slot];
            if (nb == kNoRoom || nb > Z) continue;
            const std::uint32_t v = static_cast<std::uint32_t>(nb) - 1u;
            const std::uint16_t sV = out.sectorOf[v];
            if (sU == sV) continue;
            isBorder[u] = 1u;
            const std::uint16_t ec = std::max<std::uint16_t>(1u, g.edge_cost(u, slot));
            edges.push_back(SectorEdge{sU, sV, ec, static_cast<RoomId>(u + 1u)});
        }
    }
    std::sort(edges.begin(), edges.end(),
              [](const SectorEdge& a, const SectorEdge& b) {
                  if (a.fromSec != b.fromSec) return a.fromSec < b.fromSec;
                  if (a.toSec != b.toSec) return a.toSec < b.toSec;
                  if (a.cost != b.cost) return a.cost < b.cost;
                  return a.portal < b.portal;
              });
    edges.erase(std::unique(edges.begin(), edges.end(),
                            [](const SectorEdge& a, const SectorEdge& b) {
                                return a.fromSec == b.fromSec &&
                                       a.toSec == b.toSec;
                            }),
                edges.end());

    out.sectorOffset.assign(S + 1u, 0u);
    for (const SectorEdge& e : edges) ++out.sectorOffset[e.fromSec + 1u];
    for (std::uint32_t s = 1u; s <= S; ++s)
        out.sectorOffset[s] += out.sectorOffset[s - 1u];
    out.sectorNbr.resize(edges.size());
    out.sectorEdgeCost.resize(edges.size());
    out.sectorPortal.resize(edges.size());
    for (std::size_t i = 0; i < edges.size(); ++i) {
        out.sectorNbr[i] = edges[i].toSec;
        out.sectorEdgeCost[i] = edges[i].cost;
        out.sectorPortal[i] = edges[i].portal;
    }

    // 3. Внутрисекторные таблицы кратчайших путей (Дейкстра строго в подграфе
    //    сектора) и расстояние от каждой зоны до ближайшей границы своего сектора.
    out.intraDist.assign(out.intraOffset[S], kZoneUnreachable);
    out.borderDist.assign(Z, 0u);
    parallel_for(
        static_cast<int>(S),
        [&g, &out, &secVertOff, &secVerts, &isBorder, cancel, Z](int si) {
            if (cancel != nullptr && cancel->load(std::memory_order_relaxed))
                return;
            const std::uint32_t s = static_cast<std::uint32_t>(si);
            const std::uint32_t sz = out.sectorSize[s];
            const std::uint32_t vBeg = secVertOff[s];
            std::uint16_t* mat = out.intraDist.data() + out.intraOffset[s];

            std::vector<HeapNode> pq;
            pq.reserve(sz * 2u);

            // Матрица внутри сектора s.
            for (std::uint32_t srcLoc = 0; srcLoc < sz; ++srcLoc) {
                std::uint16_t* row = mat + static_cast<std::size_t>(srcLoc) * sz;
                row[srcLoc] = 0u;
                pq.clear();
                pq.push_back(HeapNode{0u, secVerts[vBeg + srcLoc]});
                while (!pq.empty()) {
                    std::pop_heap(pq.begin(), pq.end(), heap_greater);
                    const HeapNode cur = pq.back();
                    pq.pop_back();
                    if (cur.dist > row[out.localIdx[cur.node]]) continue;
                    const std::uint32_t deg = g.degree(cur.node);
                    for (std::uint32_t slot = 0; slot < deg; ++slot) {
                        const RoomId nb = g.begin(cur.node)[slot];
                        if (nb == kNoRoom || nb > Z) continue;
                        const std::uint32_t v = static_cast<std::uint32_t>(nb) - 1u;
                        if (out.sectorOf[v] != s) continue;
                        const std::uint32_t raw =
                            cur.dist + std::max<std::uint16_t>(1u, g.edge_cost(cur.node, slot));
                        const std::uint16_t nd =
                            raw >= kZoneUnreachable
                                ? static_cast<std::uint16_t>(kZoneUnreachable - 1u)
                                : static_cast<std::uint16_t>(raw);
                        const std::uint16_t lv = out.localIdx[v];
                        if (nd < row[lv]) {
                            row[lv] = nd;
                            pq.push_back(HeapNode{nd, v});
                            std::push_heap(pq.begin(), pq.end(), heap_greater);
                        }
                    }
                }
            }

            // Многоисточниковый Дейкстра от всех граничных зон сектора s.
            pq.clear();
            bool hasBorder = false;
            for (std::uint32_t loc = 0; loc < sz; ++loc) {
                const std::uint32_t z = secVerts[vBeg + loc];
                if (isBorder[z]) {
                    hasBorder = true;
                    out.borderDist[z] = 0u;
                    pq.push_back(HeapNode{0u, z});
                } else {
                    out.borderDist[z] = kZoneUnreachable;
                }
            }
            if (!hasBorder) {
                for (std::uint32_t loc = 0; loc < sz; ++loc)
                    out.borderDist[secVerts[vBeg + loc]] = 0u;
                return;
            }
            while (!pq.empty()) {
                std::pop_heap(pq.begin(), pq.end(), heap_greater);
                const HeapNode cur = pq.back();
                pq.pop_back();
                if (cur.dist > out.borderDist[cur.node]) continue;
                const std::uint32_t deg = g.degree(cur.node);
                for (std::uint32_t slot = 0; slot < deg; ++slot) {
                    const RoomId nb = g.begin(cur.node)[slot];
                    if (nb == kNoRoom || nb > Z) continue;
                    const std::uint32_t v = static_cast<std::uint32_t>(nb) - 1u;
                    if (out.sectorOf[v] != s) continue;
                    const std::uint32_t raw =
                        cur.dist + std::max<std::uint16_t>(1u, g.edge_cost(cur.node, slot));
                    const std::uint16_t nd =
                        raw >= kZoneUnreachable
                            ? static_cast<std::uint16_t>(kZoneUnreachable - 1u)
                            : static_cast<std::uint16_t>(raw);
                    if (nd < out.borderDist[v]) {
                        out.borderDist[v] = nd;
                        pq.push_back(HeapNode{nd, v});
                        std::push_heap(pq.begin(), pq.end(), heap_greater);
                    }
                }
            }
        },
        threads);
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out = ZoneDist{};
        return;
    }

    out.sectorDistId.assign(S, kZoneUnreachable);
    std::vector<std::uint16_t> connSectors;
    connSectors.reserve(S);
    for (std::uint32_t s = 0u; s < S; ++s) {
        if (out.sectorOffset[s + 1u] > out.sectorOffset[s]) {
            out.sectorDistId[s] =
                static_cast<std::uint16_t>(connSectors.size());
            connSectors.push_back(static_cast<std::uint16_t>(s));
        }
    }
    const std::uint32_t D = static_cast<std::uint32_t>(connSectors.size());
    out.distSectors = D;
    out.sectorDist.assign(static_cast<std::size_t>(D) * D, kZoneUnreachable);
    if (D > 0u) {
        parallel_for(
            static_cast<int>(D),
            [&out, &connSectors, D, cancel](int srcIdx) {
                if (cancel != nullptr &&
                    cancel->load(std::memory_order_relaxed))
                    return;
                std::uint16_t* row =
                    out.sectorDist.data() +
                    static_cast<std::size_t>(srcIdx) * D;
                std::vector<HeapNode> pq;
                pq.reserve(D * 2u);
                const std::uint16_t d0 = static_cast<std::uint16_t>(srcIdx);
                row[d0] = 0u;
                pq.push_back(HeapNode{0u, connSectors[srcIdx]});
                while (!pq.empty()) {
                    std::pop_heap(pq.begin(), pq.end(), heap_greater);
                    const HeapNode cur = pq.back();
                    pq.pop_back();
                    const std::uint16_t u = static_cast<std::uint16_t>(cur.node);
                    const std::uint16_t dU = out.sectorDistId[u];
                    if (cur.dist > row[dU]) continue;
                    const std::uint32_t eBeg = out.sectorOffset[u];
                    const std::uint32_t eEnd = out.sectorOffset[u + 1u];
                    for (std::uint32_t e = eBeg; e < eEnd; ++e) {
                        const std::uint16_t v = out.sectorNbr[e];
                        const std::uint16_t dV = out.sectorDistId[v];
                        if (dV == kZoneUnreachable) continue;
                        const std::uint32_t raw = cur.dist + out.sectorEdgeCost[e];
                        const std::uint16_t nd =
                            raw >= kZoneUnreachable
                                ? static_cast<std::uint16_t>(kZoneUnreachable - 1u)
                                : static_cast<std::uint16_t>(raw);
                        if (nd < row[dV]) {
                            row[dV] = nd;
                            pq.push_back(HeapNode{nd, v});
                            std::push_heap(pq.begin(), pq.end(), heap_greater);
                        }
                    }
                }
            },
            threads);
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            out = ZoneDist{};
            return;
        }
    }
}

static RoomId zone_next(const ZoneGraph& g, const ZoneDist& dist, RoomId from,
                        RoomId to) {
    if (!g.built() || !dist.built()) return kNoRoom;
    if (from == kNoRoom || to == kNoRoom || from == to) return kNoRoom;
    const std::uint32_t f = static_cast<std::uint32_t>(from) - 1u;
    const std::uint32_t t = static_cast<std::uint32_t>(to) - 1u;
    if (f >= g.zones || t >= g.zones || f >= dist.zones || t >= dist.zones)
        return kNoRoom;

    const std::uint16_t sA = dist.sectorOf[f];
    const std::uint16_t sB = dist.sectorOf[t];

    // Случай 1: обе зоны в одном связном секторе -> строгий спуск по intraDist[sA].
    if (sA == sB) {
        const std::uint32_t sz = dist.sectorSize[sA];
        const std::uint32_t off = dist.intraOffset[sA];
        const std::uint16_t locT = dist.localIdx[t];
        const std::uint16_t curD =
            dist.intraDist[off + static_cast<std::size_t>(dist.localIdx[f]) * sz +
                           locT];
        if (curD == kZoneUnreachable || curD == 0u) return kNoRoom;
        RoomId best = kNoRoom;
        std::uint32_t bestScore = UINT32_MAX;
        std::uint16_t bestRem = curD;
        const std::uint32_t deg = g.degree(f);
        for (std::uint32_t slot = 0; slot < deg; ++slot) {
            const RoomId nb = g.begin(f)[slot];
            if (nb == kNoRoom || nb > g.zones || nb > dist.zones) continue;
            const std::uint32_t n = static_cast<std::uint32_t>(nb) - 1u;
            if (dist.sectorOf[n] != sA) continue;
            const std::uint16_t d =
                dist.intraDist[off + static_cast<std::size_t>(dist.localIdx[n]) * sz +
                               locT];
            if (d >= curD) continue;
            const std::uint32_t score =
                static_cast<std::uint32_t>(g.edge_cost(f, slot)) + d;
            if (best == kNoRoom || score < bestScore ||
                (score == bestScore && d < bestRem)) {
                bestScore = score;
                bestRem = d;
                best = nb;
            }
        }
        return best;
    }

    // Случай 2: разные секторы -> сначала проверяем достижимость на графе секторов.
    const std::uint16_t sd = dist.sector_dist(sA, sB);
    // другая компонента связности
    if (sd == kZoneUnreachable) return kNoRoom;

    // 2a. Переходим напрямую в соседний сектор только если вес ребра укладывается
    //     в кратчайший секторный бюджет (не прыгаем в обрыв мимо дешёвого портала).
    {
        RoomId bestCross = kNoRoom;
        std::uint32_t bestTotal = sd;
        std::uint16_t bestNsd = sd;
        const std::uint32_t deg = g.degree(f);
        for (std::uint32_t slot = 0; slot < deg; ++slot) {
            const RoomId nb = g.begin(f)[slot];
            if (nb == kNoRoom || nb > g.zones || nb > dist.zones) continue;
            const std::uint32_t n = static_cast<std::uint32_t>(nb) - 1u;
            const std::uint16_t sN = dist.sectorOf[n];
            if (sN == sA) continue;
            const std::uint16_t nsd = dist.sector_dist(sN, sB);
            if (nsd == kZoneUnreachable || nsd >= sd) continue;
            const std::uint32_t total =
                static_cast<std::uint32_t>(g.edge_cost(f, slot)) + nsd;
            if (total <= bestTotal &&
                (bestCross == kNoRoom || total < bestTotal || nsd < bestNsd)) {
                bestTotal = total;
                bestNsd = nsd;
                bestCross = nb;
            }
        }
        if (bestCross != kNoRoom) return bestCross;
    }

    // 2б. Иначе идём внутри sA к каноническому порталу portal(sA, sNext),
    //     где sectorEdgeCost + sectorDist == sd.
    RoomId portal = kNoRoom;
    std::uint16_t portalNextSec = kZoneUnreachable;
    const std::uint32_t eBeg = dist.sectorOffset[sA];
    const std::uint32_t eEnd = dist.sectorOffset[sA + 1u];
    for (std::uint32_t e = eBeg; e < eEnd; ++e) {
        const std::uint16_t sN = dist.sectorNbr[e];
        const std::uint16_t nsd = dist.sector_dist(sN, sB);
        if (nsd != kZoneUnreachable &&
            std::min<std::uint32_t>(
                kZoneUnreachable - 1u,
                static_cast<std::uint32_t>(nsd) + dist.sectorEdgeCost[e]) == sd) {
            portal = dist.sectorPortal[e];
            portalNextSec = sN;
            break;
        }
    }
    if (portal == kNoRoom || portal > dist.zones) return kNoRoom;

    const std::uint32_t p = static_cast<std::uint32_t>(portal) - 1u;
    if (p == f && portalNextSec != kZoneUnreachable) {
        RoomId bestExit = kNoRoom;
        std::uint16_t bestCost = UINT16_MAX;
        const std::uint32_t deg = g.degree(f);
        for (std::uint32_t slot = 0; slot < deg; ++slot) {
            const RoomId nb = g.begin(f)[slot];
            if (nb == kNoRoom || nb > g.zones || nb > dist.zones) continue;
            const std::uint32_t n = static_cast<std::uint32_t>(nb) - 1u;
            if (dist.sectorOf[n] != portalNextSec) continue;
            const std::uint16_t ec = g.edge_cost(f, slot);
            if (bestExit == kNoRoom || ec < bestCost) {
                bestCost = ec;
                bestExit = nb;
            }
        }
        return bestExit;
    }
    const std::uint32_t sz = dist.sectorSize[sA];
    const std::uint32_t off = dist.intraOffset[sA];
    const std::uint16_t locP = dist.localIdx[p];
    const std::uint16_t curD =
        dist.intraDist[off + static_cast<std::size_t>(dist.localIdx[f]) * sz +
                       locP];
    if (curD == kZoneUnreachable || curD == 0u) return kNoRoom;
    RoomId best = kNoRoom;
    std::uint32_t bestScore = UINT32_MAX;
    std::uint16_t bestRem = curD;
    const std::uint32_t deg = g.degree(f);
    for (std::uint32_t slot = 0; slot < deg; ++slot) {
        const RoomId nb = g.begin(f)[slot];
        if (nb == kNoRoom || nb > g.zones || nb > dist.zones) continue;
        const std::uint32_t n = static_cast<std::uint32_t>(nb) - 1u;
        if (dist.sectorOf[n] != sA) continue;
        const std::uint16_t d =
            dist.intraDist[off + static_cast<std::size_t>(dist.localIdx[n]) * sz +
                           locP];
        if (d >= curD) continue;
        const std::uint32_t score =
            static_cast<std::uint32_t>(g.edge_cost(f, slot)) + d;
        if (best == kNoRoom || score < bestScore ||
            (score == bestScore && d < bestRem)) {
            bestScore = score;
            bestRem = d;
            best = nb;
        }
    }
    return best;
}

static int zone_nbr_slot(const ZoneGraph& g, RoomId zone, RoomId nbr) {
    if (!g.built() || zone == kNoRoom || nbr == kNoRoom) return -1;
    const std::uint32_t z = static_cast<std::uint32_t>(zone) - 1u;
    if (z >= g.zones) return -1;
    const RoomId* b = g.begin(z);
    const RoomId* e = g.end(z);
    const RoomId* it = std::lower_bound(b, e, nbr);
    if (it == e || *it != nbr) return -1;
    return static_cast<int>(it - b);
}

static void bake_zone_flow(const ZonePartition& part, const ZoneGraph& g, const StandField& stand,
                    ZoneFlow& out, const std::atomic<bool>* cancel) {
    out = ZoneFlow{};
    if (!part.built() || !g.built() || !stand.built() ||
        part.at.size() < kMacroCells || part.zones != g.zones)
        return;
    const std::uint32_t Z = g.zones;

    // Плоскостей — ровно максимальная степень зоны (k-е поля разных зон не пересекаются).
    std::uint32_t planes = 0;
    for (std::uint32_t z = 0; z < Z; ++z)
        if (g.degree(z) > planes) planes = g.degree(z);
    // граф без рёбер — вести некуда
    if (planes == 0) return;
    out.planes = planes;
    out.dir.assign(static_cast<std::size_t>(planes) * kMacroCells, kZoneFlowNone);

    // Клетки по зонам, CSR: обход зоны обязан стоить размер ЗОНЫ, а не размер
    // тора, — иначе бейк стал бы Z × 2M и съел бы весь смысл обрезки.
    std::vector<std::uint32_t> cellOff(Z + 1, 0);
    for (std::size_t i = 0; i < kMacroCells; ++i) {
        const RoomId rid = part.at[i];
        if (rid != kNoRoom && rid <= Z) ++cellOff[rid];
    }
    for (std::uint32_t z = 1; z <= Z; ++z) cellOff[z] += cellOff[z - 1];
    std::vector<std::uint32_t> cellsOf(cellOff[Z]);
    {
        std::vector<std::uint32_t> cur(cellOff.begin(), cellOff.end() - 1);
        for (std::size_t i = 0; i < kMacroCells; ++i) {
            const RoomId rid = part.at[i];
            if (rid != kNoRoom && rid <= Z)
                cellsOf[cur[rid - 1u]++] = static_cast<std::uint32_t>(i);
        }
    }

    const int W = kMacroDim;
    const GravityFrame gf = regime_frame(stand.regime);
    const int gravAxis = gf.pull ? gf.axis : -1;
    std::vector<std::uint32_t> q, next;
    q.reserve(1u << 12);
    next.reserve(1u << 12);
    for (std::uint32_t z = 0; z < Z; ++z) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            out = ZoneFlow{};
            return;
        }
        const std::uint32_t deg = g.degree(z);
        for (std::uint32_t k = 0; k < deg; ++k) {
            const RoomId target = g.nbr[g.offset[z] + k];
            std::uint8_t* plane =
                out.dir.data() + static_cast<std::size_t>(k) * kMacroCells;
            q.clear();
            next.clear();
            for (std::uint32_t ci = cellOff[z]; ci < cellOff[z + 1]; ++ci) {
                const std::uint32_t c = cellsOf[ci];
                const int cz = static_cast<int>(c) / (W * W);
                const int cy = (static_cast<int>(c) / W) % W;
                const int cx = static_cast<int>(c) % W;
                int bestD = -1;
                std::uint16_t bestCost = UINT16_MAX;
                bool bestVert = true;
                for (int d = 0; d < 6; ++d) {
                    const int nx = wrap_macro(cx + nav::kNavDir[d][0]);
                    const int ny = wrap_macro(cy + nav::kNavDir[d][1]);
                    const int nz = wrap_macro(cz + nav::kNavDir[d][2]);
                    const std::size_t ni = macro_index(nx, ny, nz);
                    if (part.at[ni] != target) continue;
                    if (!stand.window(cx, cy, cz, d).open) continue;
                    const std::uint16_t fc =
                        face_transition_cost(stand, cx, cy, cz, nx, ny, nz);
                    const bool vert = (gravAxis >= 0 && (d >> 1) == gravAxis);
                    if (bestD < 0 || fc < bestCost ||
                        (fc == bestCost && bestVert && !vert)) {
                        bestD = d;
                        bestCost = fc;
                        bestVert = vert;
                    }
                }
                if (bestD >= 0) {
                    // Направление ПЕРЕХОДА, а не отметка: из этой клетки шаг `d`
                    // уже выводит в целевую зону.
                    plane[c] = static_cast<std::uint8_t>(bestD);
                    // Семя ложится в слой по своей цене — опёртое в текущий, висящее в следующий: иначе порядок ломается
                    if (!hangs(stand, cx, cy, cz))
                        q.push_back(c);
                    else
                        next.push_back(c);
                }
            }
            flood_toward(plane, q, next, part.at.data(), stand);
        }
    }
}

// Корень из объёма занижает размах плоской зоны — смещение безопасно: нога выходит длиннее
static float zone_span_m(const ZonePartition& part) {
    if (!part.built() || part.zones == 0 || part.cells == 0) return 0.0f;
    const double perZone = static_cast<double>(part.cells) /
                           static_cast<double>(part.zones);
    return static_cast<float>(std::cbrt(perZone) * static_cast<double>(kCellSize));
}

void bake_zone_nav(const FloorRooms& fr, ZoneNav& out, int threads,
                   const std::atomic<bool>* cancel) {
    const auto clear = [&]() {
        out.part = ZonePartition{};
        out.graph = ZoneGraph{};
        out.dist = ZoneDist{};
        out.flow = ZoneFlow{};
    };
    const auto stop = [&]() {
        if (cancel == nullptr || !cancel->load(std::memory_order_relaxed)) return false;
        clear();
        return true;
    };
    clear();
    const StandField& stand = out.stand;
    bake_zone_partition(fr, stand, out.part);
    if (stop()) return;
    bake_zone_graph(out.part, stand, out.graph);
    if (stop()) return;
    bake_zone_dist(out.graph, out.dist, threads, cancel);
    if (stop()) return;
    bake_zone_flow(out.part, out.graph, stand, out.flow, cancel);
    if (stop()) return;
    bake_zone_home(fr, out.part, stand, out.flow);
    if (stop()) return;

    if (out.part.built()) {
        const std::size_t owned = out.part.cells;
        const double perZone =
            out.part.zones ? static_cast<double>(owned) /
                                 static_cast<double>(out.part.zones)
                           : 0.0;
        const double edges =
            out.graph.built() ? static_cast<double>(out.graph.nbr.size()) / 2.0 : 0.0;
        const std::uint32_t sTarget = target_sector_count(out.part.zones);
        std::size_t sumSq = 0;
        std::uint16_t maxSec = 0;
        std::uint32_t isoSec = 0;
        for (std::uint32_t s = 0; s < out.dist.sectors; ++s) {
            const std::uint16_t zs = out.dist.sectorSize[s];
            sumSq += static_cast<std::size_t>(zs) * zs;
            if (zs > maxSec) maxSec = zs;
            if (out.dist.sectorOffset[s + 1u] == out.dist.sectorOffset[s])
                ++isoSec;
        }
        const std::size_t actualCost =
            static_cast<std::size_t>(out.dist.distSectors) *
                out.dist.distSectors +
            sumSq;
        const std::size_t idealCost =
            static_cast<std::size_t>(sTarget) * sTarget +
            (sTarget ? (static_cast<std::size_t>(out.part.zones) * out.part.zones) /
                           sTarget
                     : 0u);
        std::size_t homeLed = 0;
        std::vector<std::uint8_t> legless(out.part.zones, 0u);
        for (std::size_t i = 0; i < out.flow.home.size(); ++i) {
            if (out.part.at[i] == kNoRoom) continue;
            if (out.flow.home[i] != kZoneFlowNone) ++homeLed;
            else legless[out.part.at[i] - 1u] = 1u;
        }
        std::uint32_t leglessZones = 0;
        for (const std::uint8_t b : legless) leglessZones += b;
        std::vector<std::uint8_t> seen(out.part.zones, 0u);
        for (std::size_t i = 0; i < kMacroCells; ++i)
            if (out.part.at[i] != kNoRoom) seen[out.part.at[i] - 1u] = 1u;
        std::uint32_t filled = 0, comps = 0, main = 0;
        std::vector<std::uint32_t> q;
        for (std::uint32_t z0 = 0; z0 < out.part.zones; ++z0) {
            if (seen[z0] != 1u) continue;
            ++filled;
            ++comps;
            q.assign(1, z0);
            seen[z0] = 2u;
            for (std::size_t h = 0; h < q.size(); ++h)
                for (const RoomId* it = out.graph.begin(q[h]); it != out.graph.end(q[h]); ++it) {
                    const std::uint32_t v = static_cast<std::uint32_t>(*it) - 1u;
                    if (seen[v] == 2u) continue;
                    if (seen[v] == 1u) ++filled;
                    seen[v] = 2u;
                    q.push_back(v);
                }
            if (q.size() > main) main = static_cast<std::uint32_t>(q.size());
        }
        std::fprintf(stderr,
                     "[zones] клеток зон %zu, с ногой к комнате %zu, без ноги %zu (зон %u) | "
                     "зон без места покоя %u, компонент %u, главная %u зон\n",
                     owned, homeLed, owned - homeLed, leglessZones, out.part.zones - filled, comps,
                     main);
        std::fprintf(stderr,
                     "[zones] зон %u | секторов %u (связн %u, изол %u, цель %u, макс %u) | "
                     "D²+ΣZ_s² %zu vs идеал %zu | dist %.2f МиБ | "
                     "клеток %zu (%.1f/зону ~%.1f м) | рёбер %.0f (ст %.1f) | "
                     "плоск %u | ОЗУ %.1f МиБ\n",
                     out.part.zones, out.dist.sectors, out.dist.distSectors,
                     isoSec, sTarget, maxSec,
                     actualCost, idealCost,
                     static_cast<double>(out.dist.bytes()) / (1024.0 * 1024.0),
                     owned, perZone, static_cast<double>(zone_span_m(out.part)),
                     edges,
                     out.part.zones ? 2.0 * edges / static_cast<double>(out.part.zones)
                                    : 0.0,
                     out.flow.planes,
                     static_cast<double>(out.bytes()) / (1024.0 * 1024.0));
    }
}

static bool zone_body_cell(const ZoneNav& zn, int& x, int& y, int& z) {
    x = wrap_macro(x);
    y = wrap_macro(y);
    z = wrap_macro(z);
    if (!zn.part.built()) return false;
    if (zn.part.cell(x, y, z) != kNoRoom) return true;
    const GravityFrame gf = regime_frame(zn.stand.regime);
    const int down = gf.pull ? 2 * gf.axis + (gf.upSign > 0 ? 0 : 1) : 0;
    for (int k = 0; k < 6; ++k) {
        const int d = (down + k) % 6;
        const int nx = wrap_macro(x + nav::kNavDir[d][0]);
        const int ny = wrap_macro(y + nav::kNavDir[d][1]);
        const int nz = wrap_macro(z + nav::kNavDir[d][2]);
        if (zn.part.cell(nx, ny, nz) == kNoRoom) continue;
        x = nx;
        y = ny;
        z = nz;
        return true;
    }
    return false;
}

RoomId zone_of_body(const ZoneNav& zn, int cx, int cy, int cz) {
    if (!zone_body_cell(zn, cx, cy, cz)) return kNoRoom;
    return zn.part.cell(cx, cy, cz);
}

std::uint16_t zone_hops_for_metres(const ZonePartition& part, float metres) {
    const float span = zone_span_m(part);
    if (!std::isfinite(span) || span <= 0.0f || !std::isfinite(metres) ||
        metres <= 0.0f)
        return 1;
    const double hops = static_cast<double>(metres) / static_cast<double>(span);
    // Вверх, а не вниз: бюджет есть ПОТОЛОК времени, и нога чуть длиннее
    // бюджета честнее ноги в ноль прыжков (та была бы «цель — своя зона»).
    const double up = hops < 1.0 ? 1.0 : std::ceil(hops);
    return static_cast<std::uint16_t>(up > 64.0 ? 64.0 : up);
}

RoomId zone_pick_near(const ZoneNav& zn, RoomId from, std::uint32_t salt,
                      std::uint16_t legZones) {
    if (!zn.graph.built() || from == kNoRoom) return kNoRoom;
    const std::uint32_t fromIdx = static_cast<std::uint32_t>(from) - 1u;
    if (fromIdx >= zn.graph.zones) return kNoRoom;

    // "zone"
    constexpr std::uint32_t kZoneWalkSalt = 0x7A6F6E65u;

    RoomId at = from;
    // последняя зона, ОТЛИЧНАЯ от стартовой
    RoomId last = kNoRoom;
    for (std::uint16_t step = 0; step < legZones; ++step) {
        const std::uint32_t idx = static_cast<std::uint32_t>(at) - 1u;
        const std::uint32_t deg = zn.graph.degree(idx);
        // тупик: дальше идти нечем
        if (deg == 0) break;
        // Шаг зависит от НОМЕРА ШАГА, а не только от соли: иначе блуждание из
        // одной зоны с одной солью топталось бы по одному ребру туда-обратно.
        const std::uint32_t h = hash3(salt, step, kZoneWalkSalt);
        const RoomId nextAt = zn.graph.begin(idx)[h % deg];
        if (nextAt == kNoRoom || static_cast<std::uint32_t>(nextAt) > zn.graph.zones)
            break;
        at = nextAt;
        if (at != from) last = at;
    }
    // Вернулись в себя — отдаём последнюю чужую зону пути. Цель «сам в себе»
    // была бы мгновенным прибытием и прибор врал бы прибытиями на ровном месте.
    if (at == from) return last;
    return at;
}

std::uint8_t zone_walk_dir(const ZoneNav& zn, RoomId myZone, RoomId target,
                           int cx, int cy, int cz, int gravityAxis, CellStep* stepCell) {
    if (!zn.built() || myZone == kNoRoom || target == kNoRoom ||
        myZone > zn.graph.zones || target > zn.graph.zones)
        return kZoneFlowNone;
    RoomId curZone = myZone;
    int slot = -1;
    const auto aim = [&]() {
        if (curZone == target) return true;
        const RoomId nextZone = zone_next(zn.graph, zn.dist, curZone, target);
        slot = nextZone == kNoRoom ? -1 : zone_nbr_slot(zn.graph, curZone, nextZone);
        return slot >= 0;
    };
    const auto dir_at = [&](int x, int y, int z) {
        const std::size_t ci = macro_index(x, y, z);
        return curZone == target ? zn.flow.home_at(ci) : zn.flow.at(slot, ci);
    };
    if (!aim()) return kZoneFlowNone;

    int x = cx, y = cy, z = cz;
    if (!zone_body_cell(zn, x, y, z)) return kZoneFlowNone;
    std::uint8_t d = dir_at(x, y, z);
    const auto step = [&](std::uint8_t dir) {
        if (stepCell != nullptr) *stepCell = CellStep{x, y, z};
        return dir;
    };
    // Предел взгляда вперёд — kSubDim: подъём на целую клетку. Дальше ступенька
    // перестаёт быть ступенькой, и честнее отказать, чем вести тело в уступ.
    for (int guard = 0; guard <= kSubDim; ++guard) {
        if (d >= kZoneFlowHome) return kZoneFlowNone;
        // ходьба тратит
        if (gravityAxis < 0 || gravityAxis > 2 || (d >> 1) != gravityAxis) return step(d);
        const int nx = wrap_macro(x + nav::kNavDir[d][0]);
        const int ny = wrap_macro(y + nav::kNavDir[d][1]);
        const int nz = wrap_macro(z + nav::kNavDir[d][2]);
        const RoomId steppedZone = zn.part.cell(nx, ny, nz);
        if (steppedZone == kNoRoom || steppedZone > zn.graph.zones) return step(d);
        if (steppedZone != curZone) {
            curZone = steppedZone;
            if (!aim()) return step(d);
        }
        const std::uint8_t nd = dir_at(nx, ny, nz);
        if (nd == kZoneFlowHome || (nd == kZoneFlowNone && curZone == target)) return step(d);
        x = nx;
        y = ny;
        z = nz;
        d = nd;
    }
    return kZoneFlowNone;
}

}
