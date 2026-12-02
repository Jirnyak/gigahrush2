#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/room.h"
#include "world/clearance.h"
#include "world/gravity.h"
#include "world/nav.h"
#include "world/types.h"

namespace giga {
class MacroGrid;

namespace game {

inline constexpr std::uint16_t kZoneUnreachable = 0xFFFFu;

struct ZonePartition {
    std::uint32_t zones = 0;     // Z — столько же, сколько объявлено
    std::vector<RoomId> at;      // kMacroCells, u16; kNoRoom = толща
    std::uint32_t cells = 0;

    bool built() const { return zones != 0 && !at.empty(); }
    RoomId cell(int x, int y, int z) const;
};

void bake_zone_partition(const FloorRooms& fr, const ClearanceField& oracle, int size,
                         GravityRegime gravity, ZonePartition& out);

// Индекс зоны с нуля (RoomId − 1): ноль RoomId занят kNoRoom
struct ZoneGraph {
    std::uint32_t zones = 0;            // Z
    std::vector<std::uint32_t> offset;  // Z + 1, offset[0] == 0
    std::vector<RoomId> nbr;            // offset[Z] элементов, RoomId как есть

    bool built() const { return zones != 0 && offset.size() == zones + 1u; }

    // Соседки зоны `z` (нулевой индекс) — непрерывный диапазон.
    const RoomId* begin(std::uint32_t z) const {
        return nbr.data() + offset[z];
    }
    const RoomId* end(std::uint32_t z) const { return nbr.data() + offset[z + 1]; }
    std::uint32_t degree(std::uint32_t z) const {
        return offset[z + 1] - offset[z];
    }
};

struct ZoneDist {
    std::uint32_t zones = 0;       // Z
    std::uint32_t sectors = 0;     // S (число связных секторов)
    std::uint32_t distSectors = 0; // D <= S (секторов с внешними рёбрами)

    std::vector<std::uint16_t> sectorOf;     // Z: индекс сектора [0..S-1]
    std::vector<std::uint16_t> localIdx;     // Z: локальный индекс [0..Z_s-1]
    std::vector<std::uint16_t> borderDist;   // Z: хопов внутри сектора до ближайшей границы сектора

    std::vector<std::uint16_t> sectorSize;   // S: Z_s (число зон в секторе s)
    std::vector<std::uint16_t> sectorDistId; // S: индекс в [0..D-1] или kZoneUnreachable (изолир.)
    std::vector<std::uint32_t> intraOffset;  // S + 1: смещения квадратов Z_s² в intraDist
    std::vector<std::uint16_t> intraDist;    // сумма Z_s²: точные расстояния внутри сектора

    std::vector<std::uint16_t> sectorDist;   // D²: расстояния на графе связных секторов
    std::vector<std::uint32_t> sectorOffset; // S + 1: CSR смещений соседей сектора
    std::vector<std::uint16_t> sectorNbr;    // отсортированные соседние секторы
    std::vector<RoomId> sectorPortal;        // каноническая зона сектора sA, смежная с sectorNbr

    bool built() const {
        return zones != 0 && sectors != 0 &&
               sectorOf.size() == zones &&
               localIdx.size() == zones &&
               borderDist.size() == zones &&
               sectorSize.size() == sectors &&
               sectorDistId.size() == sectors &&
               intraOffset.size() == static_cast<std::size_t>(sectors) + 1u &&
               intraDist.size() == intraOffset[sectors] &&
               sectorDist.size() == static_cast<std::size_t>(distSectors) * distSectors &&
               sectorOffset.size() == static_cast<std::size_t>(sectors) + 1u &&
               sectorNbr.size() == sectorOffset[sectors] &&
               sectorPortal.size() == sectorOffset[sectors];
    }
    std::uint16_t sector_dist(std::uint16_t sA, std::uint16_t sB) const {
        if (sA == sB) return 0u;
        const std::uint16_t dA = sectorDistId[sA];
        const std::uint16_t dB = sectorDistId[sB];
        if (dA == kZoneUnreachable || dB == kZoneUnreachable)
            return kZoneUnreachable;
        return sectorDist[static_cast<std::size_t>(dA) * distSectors + dB];
    }
    std::uint16_t at(std::uint32_t from, std::uint32_t to) const {
        if (from == to) return 0u;
        const std::uint16_t sA = sectorOf[from];
        const std::uint16_t sB = sectorOf[to];
        if (sA == sB) {
            const std::uint32_t sz = sectorSize[sA];
            const std::uint32_t off = intraOffset[sA];
            return intraDist[off + static_cast<std::size_t>(localIdx[from]) * sz +
                             localIdx[to]];
        }
        const std::uint16_t sd = sector_dist(sA, sB);
        if (sd == kZoneUnreachable) return kZoneUnreachable;
        const std::uint32_t est = static_cast<std::uint32_t>(borderDist[from]) +
                                  static_cast<std::uint32_t>(sd) +
                                  static_cast<std::uint32_t>(borderDist[to]);
        return est >= kZoneUnreachable
                   ? static_cast<std::uint16_t>(kZoneUnreachable - 1u)
                   : static_cast<std::uint16_t>(est);
    }
    // ОЗУ по капу — печатать вслух на бейке: «бейк без замера прячет свою
    // регрессию».
    std::size_t bytes() const {
        return sectorOf.size() * sizeof(std::uint16_t) +
               localIdx.size() * sizeof(std::uint16_t) +
               borderDist.size() * sizeof(std::uint16_t) +
               sectorSize.size() * sizeof(std::uint16_t) +
               sectorDistId.size() * sizeof(std::uint16_t) +
               intraOffset.size() * sizeof(std::uint32_t) +
               intraDist.size() * sizeof(std::uint16_t) +
               sectorDist.size() * sizeof(std::uint16_t) +
               sectorOffset.size() * sizeof(std::uint32_t) +
               sectorNbr.size() * sizeof(std::uint16_t) +
               sectorPortal.size() * sizeof(RoomId);
    }
};

void bake_zone_graph(const ZonePartition& part, const ClearanceField& oracle,
                     int size, ZoneGraph& out);

void bake_zone_dist(const ZoneGraph& g, ZoneDist& out, int threads = 0,
                    const std::atomic<bool>* cancel = nullptr);

RoomId zone_next(const ZoneGraph& g, const ZoneDist& dist, RoomId from,
                 RoomId to);

int zone_nbr_slot(const ZoneGraph& g, RoomId zone, RoomId nbr);


inline constexpr std::uint8_t kZoneFlowNone = 0xFFu; // не моя зона / не достигнута

// 16 плоскостей × 2 МиБ (байт на клетку) = 32 МиБ; зоны большей степени уходят в overflow
inline constexpr std::uint32_t kZoneFlowMaxPlanes = 16u;

struct ZoneFlow {
    std::uint32_t planes = 0;      // min(maxDegree, kZoneFlowMaxPlanes)
    std::uint32_t maxDegree = 0;   // истинная максимальная степень зоны в графе
    std::vector<std::uint8_t> dir; // planes × kMacroCells

    // Компактный overflow для слотов >= planes (пуст, если maxDegree <= kZoneFlowMaxPlanes).
    // Отсортированный индекс клеток хаб-зон -> (индекс overflow-зоны, локальный индекс в ней).
    std::vector<std::uint32_t> overflowCellCi;
    std::vector<std::uint32_t> overflowCellZoneIdx;
    std::vector<std::uint32_t> overflowCellLocal;
    std::vector<std::uint32_t> overflowZoneDirBase;
    std::vector<std::uint32_t> overflowZoneCells;
    std::vector<std::uint32_t> overflowZoneExtra;
    std::vector<std::uint8_t> overflowDir;

    bool built() const { return planes != 0 && !dir.empty(); }
    std::uint8_t at(int slot, std::size_t cell) const {
        if (slot < 0 || cell >= kMacroCells) return kZoneFlowNone;
        const std::uint32_t uslot = static_cast<std::uint32_t>(slot);
        if (uslot < planes)
            return dir[static_cast<std::size_t>(uslot) * kMacroCells + cell];
        if (overflowCellCi.empty()) return kZoneFlowNone;
        const std::uint32_t ci = static_cast<std::uint32_t>(cell);
        auto it = std::lower_bound(overflowCellCi.begin(), overflowCellCi.end(), ci);
        if (it == overflowCellCi.end() || *it != ci) return kZoneFlowNone;
        const std::size_t idx = static_cast<std::size_t>(it - overflowCellCi.begin());
        const std::uint32_t zIdx = overflowCellZoneIdx[idx];
        const std::uint32_t extra = uslot - planes;
        if (extra >= overflowZoneExtra[zIdx]) return kZoneFlowNone;
        const std::size_t base = overflowZoneDirBase[zIdx];
        const std::size_t stride = overflowZoneCells[zIdx];
        return overflowDir[base + static_cast<std::size_t>(extra) * stride +
                           overflowCellLocal[idx]];
    }
    std::size_t bytes() const {
        return dir.size() +
               overflowCellCi.size() * sizeof(std::uint32_t) +
               overflowCellZoneIdx.size() * sizeof(std::uint32_t) +
               overflowCellLocal.size() * sizeof(std::uint32_t) +
               overflowZoneDirBase.size() * sizeof(std::uint32_t) +
               overflowZoneCells.size() * sizeof(std::uint32_t) +
               overflowZoneExtra.size() * sizeof(std::uint32_t) +
               overflowDir.size();
    }
};

void bake_zone_flow(const ZonePartition& part, const ZoneGraph& g,
                    const ClearanceField& oracle, int size, GravityRegime gravity,
                    ZoneFlow& out);

struct ZoneNav {
    ZonePartition part;
    ZoneGraph graph;
    ZoneDist dist;
    ZoneFlow flow;

    bool built() const {
        return part.built() && graph.built() && dist.built() && flow.built();
    }
    std::size_t bytes() const {
        return part.at.size() * sizeof(RoomId) + dist.bytes() + flow.bytes() +
               graph.nbr.size() * sizeof(RoomId) +
               graph.offset.size() * sizeof(std::uint32_t);
    }
};

void bake_zone_nav(const FloorRooms& fr, const ClearanceField& oracle, int size,
                   GravityRegime gravity, ZoneNav& out, int threads = 0);

std::uint8_t zone_walk_dir(const ZoneNav& zn, RoomId myZone, RoomId target,
                           int cx, int cy, int cz, int gravityAxis);

// Пустая клетка берёт зону соседа: дыры разбивки — от слепоты клиренса, раздутие солгало бы
RoomId zone_of_body(const ZoneNav& zn, int cx, int cy, int cz);

RoomId zone_pick_near(const ZoneNav& zn, RoomId from, std::uint32_t salt,
                      std::uint16_t legZones);

// Корень из объёма занижает размах плоской зоны — смещение безопасно: нога выходит длиннее
float zone_span_m(const ZonePartition& part);
std::uint16_t zone_hops_for_metres(const ZonePartition& part, float metres);

} // namespace game
} // namespace giga
