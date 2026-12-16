#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "core/math.h"
#include "core/calendar.h"
#include "game/network_table.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

struct NoiseField;

inline constexpr int kLightPhases = 4;
inline constexpr std::uint64_t kLightPhaseTicks = kCycleTicks / kLightPhases;

inline constexpr int light_phase(std::uint64_t tick) {
    return static_cast<int>((tick / kLightPhaseTicks) % kLightPhases);
}
// Сравнивать внутри сим-цикла: кадр несёт до 8 подтиков, раз в кадр виден лишь последний
inline constexpr bool light_phase_border(std::uint64_t prev, std::uint64_t now) {
    return light_phase(prev) != light_phase(now);
}

inline constexpr std::uint16_t kNoNetworkNode = 0xFFFFu;
inline constexpr std::uint8_t kNoNetworkSource = 0u;
// Форма Б24/Р10: ёмкость узла u16 — 0 = пустой, 0xFFFF = бесконечный
// источник/магистраль (аккумулятор — source с конечной ёмкостью).
inline constexpr std::uint16_t kCapInfinite = 0xFFFFu;
inline constexpr std::size_t kMaxNetworkSources = 255u;
inline constexpr std::size_t kMaxNetworkBreaches = 64u;
inline constexpr std::size_t kMaxNetworkOutages = 64u;

// Закрытый словарь рода узла (форма Б24/Р10): 0=source, 1=consumer, 2=switch.
enum class NetworkNodeKind : std::uint8_t {
    Source = 0,
    Consumer = 1,
    Switch = 2,
    Count
};

struct NetworkRouteCell {
    std::uint32_t ci = 0u;
    std::uint8_t domain = 0u;
    std::uint8_t broken = 0u;
    std::uint8_t hasMask = 0u;
    std::uint8_t pad_ = 0u;
    SubMask allow{};
};
static_assert(sizeof(NetworkRouteCell) == 72 &&
              std::is_trivially_copyable_v<NetworkRouteCell>);

struct NetworkNode {
    std::uint32_t ci = 0u;
    std::uint32_t userTag = 0u;
    std::uint8_t domain = 0u;
    std::uint8_t kind = 0u;
    std::uint8_t enabled = 1u;
    std::uint8_t supplyLevel = 0u;
    std::uint8_t phasePct[kLightPhases] = {100u, 100u, 100u, 100u};
    std::uint8_t phaseOffset = 0u;
    std::uint8_t sourceSlot = 0xFFu;
    std::uint16_t capacity = 0u;
};
static_assert(sizeof(NetworkNode) == 20 &&
              std::is_trivially_copyable_v<NetworkNode>);

struct NetworkBreach {
    std::uint32_t ci = 0u;
    std::uint16_t material = kCellAir;
    std::uint16_t atomsPerSec = 0u;
    std::uint8_t domain = 0u;
    std::uint8_t breachMode = 0u;
    std::uint8_t pressureLevel = 0u;
    std::uint8_t pad_[5] = {};
};
static_assert(sizeof(NetworkBreach) == 16 &&
              std::is_trivially_copyable_v<NetworkBreach>);

struct NetworkOutage {
    std::uint32_t ci = 0u;
    std::uint32_t userTag = 0u;
    std::uint16_t nodeId = kNoNetworkNode;
    std::uint8_t domain = 0u;
    std::uint8_t prevLevel = 0u;
};
static_assert(sizeof(NetworkOutage) == 12 &&
              std::is_trivially_copyable_v<NetworkOutage>);

struct NetworkTopology {
    std::vector<NetworkRouteCell> routes;
    std::vector<NetworkNode> nodes;

    bool empty() const noexcept { return routes.empty() && nodes.empty(); }
    void clear() {
        routes.clear();
        nodes.clear();
    }
};

struct NetworkField {
    std::array<std::vector<std::uint8_t>, kNetworkCount> cellSource{};
    std::array<std::vector<std::uint32_t>, kNetworkCount> energizedCells{};
    std::array<std::size_t, kNetworkCount> energizedCount{};

    std::vector<NetworkRouteCell> routes;
    std::vector<NetworkNode> nodes;
    std::vector<std::uint16_t> nodeOrder;
    std::vector<std::uint8_t> nodePrevLevel;
    std::array<std::uint16_t, kMaxNetworkSources> sourceToNode{};
    std::uint16_t sourceCount = 0u;

    std::vector<std::uint64_t> routeCellBits;
    std::vector<std::uint64_t> nodeCellBits;

    std::vector<std::uint32_t> bfsQueue;
    std::vector<std::uint16_t> bfsHop;

    std::array<NetworkBreach, kMaxNetworkBreaches> breaches{};
    std::uint16_t breachCount = 0u;
    std::uint32_t totalBreaches = 0u;

    std::array<NetworkOutage, kMaxNetworkOutages> outages{};
    std::uint16_t outageCount = 0u;
    std::uint32_t totalOutages = 0u;

    std::uint64_t epoch = 0u;

    bool built() const noexcept { return epoch != 0u; }
    bool has_domain(NetworkDomain d) const noexcept {
        const std::size_t idx = static_cast<std::size_t>(d);
        return idx < kNetworkCount && cellSource[idx].size() == kMacroCells;
    }
    std::size_t bytes() const noexcept;
};

inline void network_cell_coords(std::uint32_t ci, int& cx, int& cy, int& cz) {
    cx = static_cast<int>(ci % kMacroDim);
    cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
    cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
}

void network_add_route_cell(NetworkTopology& topo, NetworkDomain domain,
                            int cx, int cy, int cz);

void network_add_route_mask(NetworkTopology& topo, NetworkDomain domain,
                            int cx, int cy, int cz, const SubMask& allow);

std::uint16_t network_add_source(NetworkTopology& topo, NetworkDomain domain,
                                 int cx, int cy, int cz,
                                 std::uint8_t supplyLevel = 0u,
                                 bool enabled = true,
                                 std::uint32_t userTag = 0u,
                                 std::uint16_t capacity = kCapInfinite);

std::uint16_t network_add_switch(NetworkTopology& topo, NetworkDomain domain,
                                 int cx, int cy, int cz, bool enabled = true,
                                 std::uint32_t userTag = 0u);

std::uint16_t network_add_consumer(NetworkTopology& topo, NetworkDomain domain,
                                   int cx, int cy, int cz,
                                   std::uint32_t userTag = 0u);

void network_set_source_phases(NetworkTopology& topo, std::uint16_t nodeId,
                               std::uint8_t p0, std::uint8_t p1,
                               std::uint8_t p2, std::uint8_t p3,
                               std::uint8_t phaseOffset = 0u);

void bake_network_field(const NetworkTopology& topo, const MacroGrid& grid,
                        NetworkField& out,
                        const std::atomic<bool>* cancel = nullptr);

std::uint64_t network_patch_cells(NetworkField& field, const MacroGrid& grid,
                                  const std::uint32_t* cells, std::size_t n,
                                  std::uint64_t simTick, bool events);

void network_sync_nodes(NetworkField& field, const NetworkTopology& topo);

bool network_set_node_enabled(NetworkField& field, std::uint16_t nodeId,
                              bool enabled, std::uint64_t simTick = 0u,
                              NoiseField* noise = nullptr, LayerId layer = 0u,
                              std::uint32_t actor = 0u);

std::uint8_t network_source_level(const NetworkField& field,
                                  std::uint16_t sourceSlot,
                                  std::uint64_t simTick = 0u);

std::uint8_t network_cell_level(const NetworkField& field, NetworkDomain domain,
                                int cx, int cy, int cz,
                                std::uint64_t simTick = 0u);

std::uint8_t network_pos_level(const NetworkField& field, NetworkDomain domain,
                               const vec3& pos, std::uint64_t simTick = 0u);

float network_pos_level_01(const NetworkField& field, NetworkDomain domain,
                           const vec3& pos, std::uint64_t simTick = 0u);

bool network_cell_powered(const NetworkField& field, NetworkDomain domain,
                          int cx, int cy, int cz, std::uint64_t simTick = 0u);

std::uint8_t network_node_level(const NetworkField& field, std::uint16_t nodeId,
                                std::uint64_t simTick = 0u);

std::uint16_t network_find_switch_near(const NetworkField& field,
                                       const vec3& pos, float maxDistM,
                                       NetworkDomain domain = NetworkDomain::Power);

const char* network_domain_name_ru(NetworkDomain domain);
CellType network_domain_route_mat(NetworkDomain domain);

std::size_t network_take_breaches(NetworkField& field, NetworkBreach* out,
                                  std::size_t cap);

std::size_t network_take_outages(NetworkField& field, NetworkOutage* out,
                                 std::size_t cap);

}
