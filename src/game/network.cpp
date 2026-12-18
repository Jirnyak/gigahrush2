#include "game/network.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/wrap.h"
#include "game/noise.h"
#include "world/destruct.h"
#include "world/world.h"

namespace giga::game {

static std::uint8_t network_source_level(const NetworkField& field, std::uint16_t sourceSlot,
                                         std::uint64_t simTick);

namespace {

static_assert(std::is_same_v<CellType, std::uint16_t>);

inline constexpr int kNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

inline bool bit_test(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool submask_contains(const SubMask& gridMask, const SubMask& need) {
    for (std::size_t w = 0; w < kSubMaskWords; ++w)
        if ((gridMask.words[w] & need.words[w]) != need.words[w]) return false;
    return true;
}

inline bool route_cell_intact(const MacroGrid& grid, const NetworkRouteCell& rc) {
    const SubMask& gm = grid.masks()[rc.ci];
    if (rc.hasMask != 0u) return submask_contains(gm, rc.allow);
    return !gm.empty();
}

inline std::size_t find_route_begin(const std::vector<NetworkRouteCell>& routes,
                                    std::uint32_t ci) {
    const auto it = std::lower_bound(
        routes.begin(), routes.end(), ci,
        [](const NetworkRouteCell& a, std::uint32_t key) { return a.ci < key; });
    return static_cast<std::size_t>(it - routes.begin());
}

inline std::size_t find_node_begin(const NetworkField& field, std::uint32_t ci) {
    const auto it = std::lower_bound(
        field.nodeOrder.begin(), field.nodeOrder.end(), ci,
        [&field](std::uint16_t idx, std::uint32_t key) {
            return field.nodes[idx].ci < key;
        });
    return static_cast<std::size_t>(it - field.nodeOrder.begin());
}

constexpr std::uint8_t kCellNodeClosedSwitch = 1u;
constexpr std::uint8_t kCellNodeOpenSwitch = 2u;
constexpr std::uint8_t kCellNodeConsumer = 4u;

std::uint8_t cell_node_flags(const NetworkField& field, std::uint8_t domIdx,
                             std::uint32_t ci) {
    if (!bit_test(field.nodeCellBits, ci)) return 0u;
    std::uint8_t flags = 0u;
    const std::size_t n = field.nodeOrder.size();
    for (std::size_t i = find_node_begin(field, ci); i < n; ++i) {
        const NetworkNode& nd = field.nodes[field.nodeOrder[i]];
        if (nd.ci != ci) break;
        if (nd.domain != domIdx) continue;
        if (nd.kind == static_cast<std::uint8_t>(NetworkNodeKind::Switch))
            flags |= nd.enabled == 0u ? kCellNodeClosedSwitch : kCellNodeOpenSwitch;
        else if (nd.kind == static_cast<std::uint8_t>(NetworkNodeKind::Consumer))
            flags |= kCellNodeConsumer;
    }
    return flags;
}

bool cell_route_state(const NetworkField& field, std::uint8_t domIdx,
                      std::uint32_t ci, bool& outBroken) {
    outBroken = false;
    if (!bit_test(field.routeCellBits, ci)) return false;
    const std::size_t n = field.routes.size();
    for (std::size_t i = find_route_begin(field.routes, ci); i < n; ++i) {
        const NetworkRouteCell& rc = field.routes[i];
        if (rc.ci != ci) break;
        if (rc.domain == domIdx) {
            outBroken = rc.broken != 0u;
            return true;
        }
    }
    return false;
}

inline void record_energized(NetworkField& field, std::uint8_t domIdx,
                             std::uint32_t ci) {
    auto& buf = field.energizedCells[domIdx];
    std::size_t& cnt = field.energizedCount[domIdx];
    if (cnt < buf.size()) buf[cnt++] = ci;
}

void rebuild_domain_bfs(NetworkField& field, std::uint8_t domIdx,
                        bool recordOutages, std::uint64_t simTick) {
    if (domIdx >= kNetworkCount) return;
    auto& plane = field.cellSource[domIdx];
    if (plane.size() != kMacroCells) return;

    if (recordOutages) {
        const std::size_t nn = field.nodes.size();
        for (std::size_t i = 0; i < nn; ++i) {
            const NetworkNode& nd = field.nodes[i];
            if (nd.domain != domIdx ||
                nd.kind != static_cast<std::uint8_t>(NetworkNodeKind::Consumer))
                continue;
            const std::uint8_t tag = plane[nd.ci];
            field.nodePrevLevel[i] =
                tag != kNoNetworkSource
                    ? network_source_level(field, static_cast<std::uint16_t>(tag - 1u),
                                           simTick)
                    : 0u;
        }
    }

    auto& eCells = field.energizedCells[domIdx];
    const std::size_t prevEnergized = field.energizedCount[domIdx];
    for (std::size_t i = 0; i < prevEnergized; ++i)
        plane[eCells[i]] = kNoNetworkSource;
    field.energizedCount[domIdx] = 0u;

    const NetworkDef& def = network_def(static_cast<NetworkDomain>(domIdx));
    std::size_t head = 0u;
    std::size_t tail = 0u;
    const std::size_t qCap = field.bfsQueue.size();

    for (std::uint16_t slot = 0; slot < field.sourceCount; ++slot) {
        const NetworkNode& src = field.nodes[field.sourceToNode[slot]];
        if (src.domain != domIdx || src.enabled == 0u) continue;
        if ((cell_node_flags(field, domIdx, src.ci) & kCellNodeClosedSwitch) != 0u)
            continue;
        bool broken = false;
        if (cell_route_state(field, domIdx, src.ci, broken) && broken) continue;
        const std::uint8_t tag = static_cast<std::uint8_t>(slot + 1u);
        if (plane[src.ci] == kNoNetworkSource) {
            plane[src.ci] = tag;
            record_energized(field, domIdx, src.ci);
            if (tail < qCap) {
                field.bfsQueue[tail] = src.ci;
                field.bfsHop[tail] = 0u;
                ++tail;
            }
        }
    }

    while (head < tail) {
        const std::uint32_t ci = field.bfsQueue[head];
        const std::uint16_t hop = field.bfsHop[head];
        ++head;
        if (hop >= def.maxHops) continue;
        const std::uint8_t tag = plane[ci];
        int cx = 0;
        int cy = 0;
        int cz = 0;
        network_cell_coords(ci, cx, cy, cz);

        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(cx + kNetDir[d][0]);
            const int ny = wrap_macro(cy + kNetDir[d][1]);
            const int nz = wrap_macro(cz + kNetDir[d][2]);
            const std::uint32_t nci =
                static_cast<std::uint32_t>(macro_index(nx, ny, nz));
            if (plane[nci] != kNoNetworkSource) continue;
            const bool hasRoute = bit_test(field.routeCellBits, nci);
            const bool hasNode = bit_test(field.nodeCellBits, nci);
            if (!hasRoute && !hasNode) continue;
            const std::uint8_t nFlags =
                hasNode ? cell_node_flags(field, domIdx, nci) : 0u;
            if ((nFlags & kCellNodeClosedSwitch) != 0u) continue;

            bool broken = false;
            if (hasRoute && cell_route_state(field, domIdx, nci, broken)) {
                if (broken) continue;
                plane[nci] = tag;
                record_energized(field, domIdx, nci);
                if (tail < qCap) {
                    field.bfsQueue[tail] = nci;
                    field.bfsHop[tail] = static_cast<std::uint16_t>(hop + 1u);
                    ++tail;
                }
            } else if ((nFlags & kCellNodeOpenSwitch) != 0u) {
                plane[nci] = tag;
                record_energized(field, domIdx, nci);
                if (tail < qCap) {
                    field.bfsQueue[tail] = nci;
                    field.bfsHop[tail] = static_cast<std::uint16_t>(hop + 1u);
                    ++tail;
                }
            } else if ((nFlags & kCellNodeConsumer) != 0u) {
                plane[nci] = tag;
                record_energized(field, domIdx, nci);
            }
        }
    }

    if (recordOutages) {
        const std::size_t nn = field.nodes.size();
        for (std::size_t i = 0; i < nn; ++i) {
            const NetworkNode& nd = field.nodes[i];
            if (nd.domain != domIdx ||
                nd.kind != static_cast<std::uint8_t>(NetworkNodeKind::Consumer))
                continue;
            const std::uint8_t prev = field.nodePrevLevel[i];
            if (prev > 0u && plane[nd.ci] == kNoNetworkSource) {
                if (field.outageCount < kMaxNetworkOutages) {
                    field.outages[field.outageCount++] = NetworkOutage{
                        nd.ci,
                        nd.userTag,
                        static_cast<std::uint16_t>(i),
                        domIdx,
                        prev,
                    };
                }
                ++field.totalOutages;
            }
        }
    }

    ++field.epoch;
}

}

std::size_t NetworkField::bytes() const noexcept {
    std::size_t total =
        routes.capacity() * sizeof(NetworkRouteCell) +
        nodes.capacity() * sizeof(NetworkNode) +
        nodeOrder.capacity() * sizeof(std::uint16_t) +
        nodePrevLevel.capacity() * sizeof(std::uint8_t) +
        routeCellBits.capacity() * sizeof(std::uint64_t) +
        nodeCellBits.capacity() * sizeof(std::uint64_t) +
        bfsQueue.capacity() * sizeof(std::uint32_t) +
        bfsHop.capacity() * sizeof(std::uint16_t);
    for (std::size_t d = 0; d < kNetworkCount; ++d) {
        total += cellSource[d].capacity() * sizeof(std::uint8_t);
        total += energizedCells[d].capacity() * sizeof(std::uint32_t);
    }
    return total;
}

void network_add_route_cell(NetworkTopology& topo, NetworkDomain domain,
                            int cx, int cy, int cz) {
    if (!network_valid(domain)) return;
    NetworkRouteCell rc{};
    rc.ci = static_cast<std::uint32_t>(
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)));
    rc.domain = static_cast<std::uint8_t>(domain);
    rc.hasMask = 0u;
    topo.routes.push_back(rc);
}

void network_add_route_mask(NetworkTopology& topo, NetworkDomain domain,
                            int cx, int cy, int cz, const SubMask& allow) {
    if (!network_valid(domain)) return;
    NetworkRouteCell rc{};
    rc.ci = static_cast<std::uint32_t>(
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)));
    rc.domain = static_cast<std::uint8_t>(domain);
    rc.hasMask = allow.empty() ? 0u : 1u;
    rc.allow = allow;
    topo.routes.push_back(rc);
}

std::uint16_t network_add_source(NetworkTopology& topo, NetworkDomain domain,
                                 int cx, int cy, int cz,
                                 std::uint8_t supplyLevel, bool enabled,
                                 std::uint32_t userTag,
                                 std::uint16_t capacity) {
    if (!network_valid(domain) || topo.nodes.size() >= kNoNetworkNode)
        return kNoNetworkNode;
    NetworkNode nd{};
    nd.ci = static_cast<std::uint32_t>(
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)));
    nd.userTag = userTag;
    nd.domain = static_cast<std::uint8_t>(domain);
    nd.kind = static_cast<std::uint8_t>(NetworkNodeKind::Source);
    nd.enabled = enabled ? 1u : 0u;
    nd.supplyLevel = supplyLevel;
    nd.capacity = capacity;
    const std::uint16_t id = static_cast<std::uint16_t>(topo.nodes.size());
    topo.nodes.push_back(nd);
    return id;
}

std::uint16_t network_add_switch(NetworkTopology& topo, NetworkDomain domain,
                                 int cx, int cy, int cz, bool enabled,
                                 std::uint32_t userTag) {
    if (!network_valid(domain) || topo.nodes.size() >= kNoNetworkNode)
        return kNoNetworkNode;
    NetworkNode nd{};
    nd.ci = static_cast<std::uint32_t>(
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)));
    nd.userTag = userTag;
    nd.domain = static_cast<std::uint8_t>(domain);
    nd.kind = static_cast<std::uint8_t>(NetworkNodeKind::Switch);
    nd.enabled = enabled ? 1u : 0u;
    nd.capacity = 0u;
    const std::uint16_t id = static_cast<std::uint16_t>(topo.nodes.size());
    topo.nodes.push_back(nd);
    return id;
}

std::uint16_t network_add_consumer(NetworkTopology& topo, NetworkDomain domain,
                                   int cx, int cy, int cz,
                                   std::uint32_t userTag) {
    if (!network_valid(domain) || topo.nodes.size() >= kNoNetworkNode)
        return kNoNetworkNode;
    NetworkNode nd{};
    nd.ci = static_cast<std::uint32_t>(
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)));
    nd.userTag = userTag;
    nd.domain = static_cast<std::uint8_t>(domain);
    nd.kind = static_cast<std::uint8_t>(NetworkNodeKind::Consumer);
    nd.enabled = 1u;
    nd.capacity = 0u;
    const std::uint16_t id = static_cast<std::uint16_t>(topo.nodes.size());
    topo.nodes.push_back(nd);
    return id;
}

void network_set_source_phases(NetworkTopology& topo, std::uint16_t nodeId,
                               std::uint8_t p0, std::uint8_t p1,
                               std::uint8_t p2, std::uint8_t p3,
                               std::uint8_t phaseOffset) {
    if (nodeId >= topo.nodes.size()) return;
    NetworkNode& nd = topo.nodes[nodeId];
    nd.phasePct[0] = p0 > 100u ? 100u : p0;
    nd.phasePct[1] = p1 > 100u ? 100u : p1;
    nd.phasePct[2] = p2 > 100u ? 100u : p2;
    nd.phasePct[3] = p3 > 100u ? 100u : p3;
    nd.phaseOffset = static_cast<std::uint8_t>(phaseOffset & (kLightPhases - 1));
}

void bake_network_field(const NetworkTopology& topo, const MacroGrid& grid,
                        NetworkField& out, const std::atomic<bool>* cancel) {
    out.breachCount = 0u;
    out.totalBreaches = 0u;
    out.outageCount = 0u;
    out.totalOutages = 0u;
    out.sourceCount = 0u;
    out.routes.clear();
    out.nodes.clear();
    out.nodeOrder.clear();

    std::uint64_t activeMask = 0ull;
    out.routes.reserve(topo.routes.size());
    for (const NetworkRouteCell& rc : topo.routes) {
        if (rc.ci >= kMacroCells || rc.domain >= kNetworkCount) continue;
        out.routes.push_back(rc);
        activeMask |= 1ull << rc.domain;
    }
    std::sort(out.routes.begin(), out.routes.end(),
              [](const NetworkRouteCell& a, const NetworkRouteCell& b) {
                  return a.ci != b.ci ? a.ci < b.ci : a.domain < b.domain;
              });
    std::size_t write = 0u;
    for (std::size_t i = 0; i < out.routes.size(); ++i) {
        if (write > 0u && out.routes[write - 1u].ci == out.routes[i].ci &&
            out.routes[write - 1u].domain == out.routes[i].domain) {
            NetworkRouteCell& dst = out.routes[write - 1u];
            if (out.routes[i].hasMask != 0u) {
                if (dst.hasMask == 0u) {
                    dst.allow = out.routes[i].allow;
                    dst.hasMask = 1u;
                } else {
                    for (std::size_t w = 0; w < kSubMaskWords; ++w)
                        dst.allow.words[w] |= out.routes[i].allow.words[w];
                }
            }
        } else {
            out.routes[write++] = out.routes[i];
        }
    }
    out.routes.resize(write);

    out.nodes.reserve(topo.nodes.size());
    for (const NetworkNode& nd : topo.nodes) {
        if (out.nodes.size() >= kNoNetworkNode) break;
        if (nd.ci >= kMacroCells || nd.domain >= kNetworkCount) continue;
        NetworkNode copy = nd;
        for (int p = 0; p < kLightPhases; ++p)
            if (copy.phasePct[p] > 100u) copy.phasePct[p] = 100u;
        copy.phaseOffset = static_cast<std::uint8_t>(copy.phaseOffset & (kLightPhases - 1));
        copy.sourceSlot = 0xFFu;
        const std::uint16_t idx = static_cast<std::uint16_t>(out.nodes.size());
        if (copy.kind == static_cast<std::uint8_t>(NetworkNodeKind::Source) &&
            out.sourceCount < kMaxNetworkSources) {
            copy.sourceSlot = static_cast<std::uint8_t>(out.sourceCount);
            out.sourceToNode[out.sourceCount++] = idx;
        }
        out.nodes.push_back(copy);
        activeMask |= 1ull << copy.domain;
    }

    if (activeMask == 0ull) {
        std::vector<NetworkRouteCell>{}.swap(out.routes);
        std::vector<NetworkNode>{}.swap(out.nodes);
        std::vector<std::uint16_t>{}.swap(out.nodeOrder);
        std::vector<std::uint8_t>{}.swap(out.nodePrevLevel);
        std::vector<std::uint64_t>{}.swap(out.routeCellBits);
        std::vector<std::uint64_t>{}.swap(out.nodeCellBits);
        std::vector<std::uint32_t>{}.swap(out.bfsQueue);
        std::vector<std::uint16_t>{}.swap(out.bfsHop);
        for (std::size_t d = 0; d < kNetworkCount; ++d) {
            std::vector<std::uint8_t>{}.swap(out.cellSource[d]);
            std::vector<std::uint32_t>{}.swap(out.energizedCells[d]);
            out.energizedCount[d] = 0u;
        }
        ++out.epoch;
        return;
    }

    out.nodeOrder.resize(out.nodes.size());
    for (std::size_t i = 0; i < out.nodes.size(); ++i)
        out.nodeOrder[i] = static_cast<std::uint16_t>(i);
    std::sort(out.nodeOrder.begin(), out.nodeOrder.end(),
              [&out](std::uint16_t a, std::uint16_t b) {
                  const NetworkNode& na = out.nodes[a];
                  const NetworkNode& nb = out.nodes[b];
                  if (na.ci != nb.ci) return na.ci < nb.ci;
                  if (na.domain != nb.domain) return na.domain < nb.domain;
                  return a < b;
              });
    out.nodePrevLevel.assign(out.nodes.size(), 0u);

    const bool gridReady = grid.masks().size() == kMacroCells;
    out.routeCellBits.assign(kMacroCells / 64u, 0ull);
    for (NetworkRouteCell& rc : out.routes) {
        bit_set(out.routeCellBits, rc.ci);
        rc.broken = (gridReady && route_cell_intact(grid, rc)) ? 0u : 1u;
    }
    out.nodeCellBits.assign(kMacroCells / 64u, 0ull);
    for (const NetworkNode& nd : out.nodes)
        bit_set(out.nodeCellBits, nd.ci);

    const std::size_t maxReachable = out.routes.size() + out.nodes.size();
    out.bfsQueue.assign(maxReachable, 0u);
    out.bfsHop.assign(maxReachable, 0u);

    for (std::size_t d = 0; d < kNetworkCount; ++d) {
        if ((activeMask & (1ull << d)) != 0ull) {
            out.cellSource[d].assign(kMacroCells, kNoNetworkSource);
            out.energizedCells[d].assign(maxReachable, 0u);
            out.energizedCount[d] = 0u;
        } else {
            std::vector<std::uint8_t>{}.swap(out.cellSource[d]);
            std::vector<std::uint32_t>{}.swap(out.energizedCells[d]);
            out.energizedCount[d] = 0u;
        }
    }

    ++out.epoch;
    for (std::size_t d = 0; d < kNetworkCount; ++d) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) return;
        if ((activeMask & (1ull << d)) != 0ull)
            rebuild_domain_bfs(out, static_cast<std::uint8_t>(d), false, 0u);
    }
}

std::uint64_t network_patch_cells(NetworkField& field, const MacroGrid& grid,
                                  const std::uint32_t* cells, std::size_t n,
                                  std::uint64_t simTick, bool events) {
    if (!field.built() || cells == nullptr || n == 0u || field.routes.empty() ||
        grid.masks().size() != kMacroCells)
        return 0ull;

    std::uint64_t dirtyDomains = 0ull;
    const std::size_t routeCount = field.routes.size();
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells || !bit_test(field.routeCellBits, ci)) continue;

        for (std::size_t r = find_route_begin(field.routes, ci); r < routeCount;
             ++r) {
            NetworkRouteCell& rc = field.routes[r];
            if (rc.ci != ci) break;
            const std::uint8_t nowBroken = route_cell_intact(grid, rc) ? 0u : 1u;
            if (nowBroken == rc.broken) continue;

            rc.broken = nowBroken;
            dirtyDomains |= 1ull << rc.domain;

            if (events && nowBroken != 0u) {
                const auto& plane = field.cellSource[rc.domain];
                const std::uint8_t prevTag =
                    plane.size() == kMacroCells ? plane[ci] : kNoNetworkSource;
                const std::uint8_t prevLevel =
                    prevTag != kNoNetworkSource
                        ? network_source_level(
                              field, static_cast<std::uint16_t>(prevTag - 1u),
                              simTick)
                        : 0u;
                const NetworkDef& def =
                    network_def(static_cast<NetworkDomain>(rc.domain));
                std::uint16_t atoms = 0u;
                if (def.breachMode ==
                        static_cast<std::uint8_t>(NetworkBreachMode::Leak) &&
                    prevLevel > 0u && def.leakAtomsPerSec > 0u) {
                    const std::uint32_t scaled =
                        (static_cast<std::uint32_t>(def.leakAtomsPerSec) *
                             prevLevel +
                         127u) /
                        255u;
                    atoms = static_cast<std::uint16_t>(scaled == 0u ? 1u : scaled);
                }
                if (field.breachCount < kMaxNetworkBreaches) {
                    field.breaches[field.breachCount++] = NetworkBreach{
                        ci,
                        def.contentMat,
                        atoms,
                        rc.domain,
                        def.breachMode,
                        prevLevel,
                        {},
                    };
                }
                ++field.totalBreaches;
            }
        }
    }

    if (dirtyDomains == 0ull) return 0ull;
    for (std::size_t d = 0; d < kNetworkCount; ++d) {
        if ((dirtyDomains & (1ull << d)) != 0ull)
            rebuild_domain_bfs(field, static_cast<std::uint8_t>(d), events,
                               simTick);
    }
    return dirtyDomains;
}

void network_sync_nodes(NetworkField& field, const NetworkTopology& topo) {
    if (!field.built()) return;
    const std::size_t n = std::min(field.nodes.size(), topo.nodes.size());
    std::uint64_t dirtyDomains = 0ull;
    for (std::size_t i = 0; i < n; ++i) {
        NetworkNode& nd = field.nodes[i];
        if (nd.enabled == topo.nodes[i].enabled) continue;
        nd.enabled = topo.nodes[i].enabled;
        dirtyDomains |= 1ull << nd.domain;
    }
    for (std::size_t d = 0; d < kNetworkCount; ++d) {
        if ((dirtyDomains & (1ull << d)) != 0ull)
            rebuild_domain_bfs(field, static_cast<std::uint8_t>(d), false, 0u);
    }
}

bool network_set_node_enabled(NetworkField& field, std::uint16_t nodeId,
                              bool enabled, std::uint64_t simTick,
                              NoiseField* noise, LayerId layer,
                              std::uint32_t actor) {
    if (!field.built() || nodeId >= field.nodes.size()) return false;
    NetworkNode& nd = field.nodes[nodeId];
    const std::uint8_t next = enabled ? 1u : 0u;
    if (nd.enabled == next) return false;
    nd.enabled = next;
    rebuild_domain_bfs(field, nd.domain, true, simTick);
    if (noise != nullptr) {
        int ncx = 0, ncy = 0, ncz = 0;
        network_cell_coords(nd.ci, ncx, ncy, ncz);
        const vec3 pos{
            (static_cast<float>(ncx) + 0.5f) * kCellSize,
            (static_cast<float>(ncy) + 0.5f) * kCellSize,
            (static_cast<float>(ncz) + 0.5f) * kCellSize};
        noise_publish(*noise, layer, pos, sound_noise(SoundRow::BreakerSwitch),
                      actor);
    }
    return true;
}

static std::uint8_t network_source_level(const NetworkField& field,
                                  std::uint16_t sourceSlot,
                                  std::uint64_t simTick) {
    if (sourceSlot >= field.sourceCount) return 0u;
    const NetworkNode& src = field.nodes[field.sourceToNode[sourceSlot]];
    if (src.enabled == 0u) return 0u;
    const NetworkDef& def = network_def(static_cast<NetworkDomain>(src.domain));
    const std::uint8_t base =
        src.supplyLevel != 0u ? src.supplyLevel : def.nominalLevel;
    if (def.usesPhases == 0u) return base;
    const int phase =
        (light_phase(simTick) + static_cast<int>(src.phaseOffset)) &
        (kLightPhases - 1);
    const std::uint32_t rawPct = src.phasePct[phase];
    const std::uint32_t pct = rawPct > 100u ? 100u : rawPct;
    return static_cast<std::uint8_t>((static_cast<std::uint32_t>(base) * pct +
                                      50u) /
                                     100u);
}

std::uint8_t network_cell_level(const NetworkField& field, NetworkDomain domain,
                                int cx, int cy, int cz, std::uint64_t simTick) {
    if (!field.has_domain(domain)) return 0u;
    const std::size_t idx = static_cast<std::size_t>(domain);
    const std::size_t ci =
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const std::uint8_t tag = field.cellSource[idx][ci];
    if (tag == kNoNetworkSource) return 0u;
    return network_source_level(field, static_cast<std::uint16_t>(tag - 1u),
                                simTick);
}

std::uint8_t network_pos_level(const NetworkField& field, NetworkDomain domain,
                               const vec3& pos, std::uint64_t simTick) {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
        return 0u;
    const vec3 wp = wrap_pos(pos, kWorldExtent);
    return network_cell_level(field, domain, cell_of_metres(wp.x),
                              cell_of_metres(wp.y), cell_of_metres(wp.z),
                              simTick);
}

float network_pos_level_01(const NetworkField& field, NetworkDomain domain,
                           const vec3& pos, std::uint64_t simTick) {
    return static_cast<float>(network_pos_level(field, domain, pos, simTick)) *
           (1.0f / 255.0f);
}

bool network_cell_powered(const NetworkField& field, NetworkDomain domain,
                          int cx, int cy, int cz, std::uint64_t simTick) {
    return network_cell_level(field, domain, cx, cy, cz, simTick) > 0u;
}

std::uint16_t network_find_switch_near(const NetworkField& field,
                                       const vec3& pos, float maxDistM,
                                       NetworkDomain domain) {
    if (!field.built() || !network_valid(domain)) return kNoNetworkNode;
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) ||
        !std::isfinite(pos.z) || !std::isfinite(maxDistM) || maxDistM < 0.0f)
        return kNoNetworkNode;
    const vec3 wp = wrap_pos(pos, kWorldExtent);
    const float maxDist2 = maxDistM * maxDistM;
    const std::uint8_t domIdx = static_cast<std::uint8_t>(domain);
    std::uint16_t bestId = kNoNetworkNode;
    float bestDist2 = maxDist2;
    const std::size_t n = field.nodes.size();
    for (std::size_t i = 0; i < n; ++i) {
        const NetworkNode& nd = field.nodes[i];
        if (nd.domain != domIdx ||
            nd.kind != static_cast<std::uint8_t>(NetworkNodeKind::Switch) ||
            nd.ci >= kMacroCells)
            continue;
        int cx = 0;
        int cy = 0;
        int cz = 0;
        network_cell_coords(nd.ci, cx, cy, cz);
        const vec3 center{
            (static_cast<float>(cx) + 0.5f) * kCellSize,
            (static_cast<float>(cy) + 0.5f) * kCellSize,
            (static_cast<float>(cz) + 0.5f) * kCellSize,
        };
        const float d2 = wrap_dist2(wp, center, kWorldExtent);
        if (d2 <= maxDist2 && (bestId == kNoNetworkNode || d2 < bestDist2)) {
            bestDist2 = d2;
            bestId = static_cast<std::uint16_t>(i);
        }
    }
    return bestId;
}

static std::size_t network_take_breaches(NetworkField& field, NetworkBreach* out,
                                         std::size_t cap) {
    if (out == nullptr || cap == 0u || field.breachCount == 0u) return 0u;
    const std::size_t count =
        std::min<std::size_t>(field.breachCount, kMaxNetworkBreaches);
    const std::size_t take = count < cap ? count : cap;
    std::memcpy(out, field.breaches.data(), take * sizeof(NetworkBreach));
    const std::size_t rem = count - take;
    if (rem > 0u)
        std::memmove(field.breaches.data(), field.breaches.data() + take,
                     rem * sizeof(NetworkBreach));
    field.breachCount = static_cast<std::uint16_t>(rem);
    return take;
}

int network_leak_step(NetworkField& field, World& world,
                      std::vector<std::uint32_t>& wetCells) {
    if (!field.built()) return 0;
    NetworkBreach breaches[kLeakBreachesPerTick]{};
    const std::size_t n =
        network_take_breaches(field, breaches, kLeakBreachesPerTick);
    int budget = kLeakAtomsPerTick;
    for (std::size_t i = 0; i < n && budget > 0; ++i) {
        const NetworkBreach& b = breaches[i];
        if (b.breachMode != static_cast<std::uint8_t>(NetworkBreachMode::Leak) ||
            b.material == kCellAir || b.material >= kMatCount || b.atomsPerSec == 0u)
            continue;
        int cx = 0;
        int cy = 0;
        int cz = 0;
        network_cell_coords(b.ci, cx, cy, cz);
        const vec3 centre{(static_cast<float>(cx) + 0.5f) * kCellSize,
                          (static_cast<float>(cy) + 0.5f) * kCellSize,
                          (static_cast<float>(cz) + 0.5f) * kCellSize};
        const int want = std::min(static_cast<int>(b.atomsPerSec), budget);
        const int poured = pour_matter(world, centre, b.material, want, wetCells);
        if (poured > 0) budget -= poured;
    }
    return kLeakAtomsPerTick - budget;
}

std::size_t network_take_outages(NetworkField& field, NetworkOutage* out,
                                 std::size_t cap) {
    if (out == nullptr || cap == 0u || field.outageCount == 0u) return 0u;
    const std::size_t count =
        std::min<std::size_t>(field.outageCount, kMaxNetworkOutages);
    const std::size_t take = count < cap ? count : cap;
    std::memcpy(out, field.outages.data(), take * sizeof(NetworkOutage));
    const std::size_t rem = count - take;
    if (rem > 0u)
        std::memmove(field.outages.data(), field.outages.data() + take,
                     rem * sizeof(NetworkOutage));
    field.outageCount = static_cast<std::uint16_t>(rem);
    return take;
}

}
