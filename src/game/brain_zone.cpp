#include "game/brains/brain_window.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "core/wrap.h"
#include "ecs/registry.h"
#include "game/brain.h"
#include "game/demand.h"
#include "game/guide.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "game/settle.h"
#include "game/zone_nav.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/surface.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr std::int32_t kPlacePathCostPerCell = 1;

// Лишнее тело стоит как путь в один бин: kPlacePathCostPerCell (1) × 8 клеток
constexpr std::int32_t kRoomCrowdCostPerExtra = kRoomBinEdge;

// Накопитель i64: спрос (до 1000) × предложение i32 переполняет i32 уже одним слагаемым
std::int32_t dot_e3(const DemandE3 demand[kVerbCount], const std::int32_t* v) {
    std::int64_t acc = 0;
    for (std::size_t i = 0; i < kVerbCount; ++i)
        acc += static_cast<std::int64_t>(demand[i]) * static_cast<std::int64_t>(v[i]);
    return static_cast<std::int32_t>(acc / kDemandFull);
}

int cell_dist_l1(int ax, int ay, int az, int bx, int by, int bz) {
    return std::abs(wrap_delta(ax, bx, kMacroDim)) +
           std::abs(wrap_delta(ay, by, kMacroDim)) +
           std::abs(wrap_delta(az, bz, kMacroDim));
}

std::int32_t place_interest_adj(std::span<const std::int16_t, kVerbCount> decl,
                                std::span<const std::int32_t, kVerbCount> sup,
                                const DemandE3 demand[kVerbCount]) {
    std::int64_t acc = 0;
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        const std::int64_t offer =
            static_cast<std::int64_t>(decl[v]) + static_cast<std::int64_t>(sup[v]);
        acc += static_cast<std::int64_t>(demand[v]) * offer;
    }
    return static_cast<std::int32_t>(acc / kDemandFull);
}

int place_target_cell(const FloorRooms& fr, RoomId id, int cx, int cy, int cz,
                      int& tx, int& ty, int& tz) {
    if (id == kNoRoom || id > fr.features.size()) return -1;
    const RoomFeature& f = fr.features[id - 1];
    if (f.boxCount == 0) return -1;
    const bool useAnchors =
        !fr.boxAnchors.empty() && fr.boxAnchors.size() == fr.boxes.size();
    int best = -1;
    for (std::uint32_t b = 0; b < f.boxCount; ++b) {
        const std::size_t bi = static_cast<std::size_t>(f.boxFirst) + b;
        if (bi >= fr.boxes.size()) break;
        int ox = 0, oy = 0, oz = 0;
        if (useAnchors) {
            const RoomTargetAnchor& anc = fr.boxAnchors[bi];
            if (!anc.valid) continue;
            ox = anc.cx;
            oy = anc.cy;
            oz = anc.cz;
        } else {
            const RoomBox& box = fr.boxes[bi];
            ox = wrap_macro(box.x + box.sx / 2);
            oy = wrap_macro(box.y + box.sy / 2);
            oz = wrap_macro(box.z + box.sz / 2);
        }
        const int d = cell_dist_l1(cx, cy, cz, ox, oy, oz);
        if (best < 0 || d < best) {
            best = d;
            tx = ox;
            ty = oy;
            tz = oz;
        }
    }
    return best;
}

int errand_target_cell(FloorRooms& fr, RoomId roomId, const ZoneNav& zones,
                       const MacroGrid& grid, const GravityField* gravity,
                       int cx, int cy, int cz, int& tx, int& ty, int& tz) {
    if (roomId == kNoRoom || roomId > fr.features.size()) return -1;
    const int fallback = place_target_cell(fr, roomId, cx, cy, cz, tx, ty, tz);
    const GravityRegime reg =
        gravity != nullptr ? gravity->regime : GravityRegime::NegZ;
    auto cell_ok = [&](int ox, int oy, int oz, bool needZone) {
        if (room_at(fr, ox, oy, oz) != roomId) return false;
        if (grid.mask(ox, oy, oz).full()) return false;
        if (!cell_standable_on_grid(grid, reg, ox, oy, oz)) return false;
        if (needZone && zones.part.built() && zones.part.cell(ox, oy, oz) != roomId)
            return false;
        return true;
    };
    const bool hasZones = zones.part.built();
    if (fallback >= 0 && cell_ok(tx, ty, tz, hasZones)) return fallback;

    const RoomFeature& rf = fr.features[roomId - 1];
    int bestDist = -1;
    int bx = tx, by = ty, bz = tz;
    std::size_t bestBi = fr.boxes.size();
    for (int pass = 0; pass < 2 && bestDist < 0; ++pass) {
        const bool needZone = (pass == 0);
        if (needZone && !hasZones) continue;
        for (std::uint32_t b = 0; b < rf.boxCount; ++b) {
            const std::size_t bi = static_cast<std::size_t>(rf.boxFirst) + b;
            if (bi >= fr.boxes.size()) break;
            const RoomBox& box = fr.boxes[bi];
            for (int dz = 0; dz < box.sz; ++dz)
                for (int dy = 0; dy < box.sy; ++dy)
                    for (int dx = 0; dx < box.sx; ++dx) {
                        const int ox = wrap_macro(box.x + dx);
                        const int oy = wrap_macro(box.y + dy);
                        const int oz = wrap_macro(box.z + dz);
                        if (!cell_ok(ox, oy, oz, needZone)) continue;
                        const int d = cell_dist_l1(cx, cy, cz, ox, oy, oz);
                        if (bestDist < 0 || d < bestDist) {
                            bestDist = d;
                            bx = ox;
                            by = oy;
                            bz = oz;
                            bestBi = bi;
                        }
                    }
        }
    }
    if (bestDist >= 0) {
        tx = bx;
        ty = by;
        tz = bz;
        if (!fr.boxAnchors.empty() && fr.boxAnchors.size() == fr.boxes.size() &&
            bestBi < fr.boxAnchors.size()) {
            RoomTargetAnchor& a = fr.boxAnchors[bestBi];
            a.cx = static_cast<std::uint8_t>(bx);
            a.cy = static_cast<std::uint8_t>(by);
            a.cz = static_cast<std::uint8_t>(bz);
            a.valid = 1u;
            const GravityFrame gf = regime_frame(reg);
            if (gf.pull) {
                const CellStep step = regime_down(reg);
                const SurfaceFace sf = surface_face_at(
                    grid, wrap_macro(bx + step.x), wrap_macro(by + step.y),
                    wrap_macro(bz + step.z), anchor_face_pack(gf.axis, gf.upSign));
                if (sf.columns > 0) a.support = anchor_from_surface(sf);
            }
        }
        return bestDist;
    }
    if (!fr.boxAnchors.empty() && fr.boxAnchors.size() == fr.boxes.size()) {
        for (std::uint32_t b = 0; b < rf.boxCount; ++b) {
            const std::size_t bi = static_cast<std::size_t>(rf.boxFirst) + b;
            if (bi >= fr.boxAnchors.size()) break;
            fr.boxAnchors[bi].valid = 0;
        }
    }
    return -1;
}

std::int32_t place_crowd_cost(const FloorRooms& fr, RoomId id, int cx, int cy, int cz) {
    if (id == kNoRoom || id > fr.records.size()) return 0;
    const std::uint16_t occ = room_occupants(fr, id);
    if (occ == 0) return 0;
    const bool isHere = room_at(fr, cx, cy, cz) == id;
    const std::uint32_t others =
        isHere ? static_cast<std::uint32_t>(occ - 1u) : static_cast<std::uint32_t>(occ);
    const std::uint32_t cap = fr.room_capacity(id);
    if (cap == 0 || others < cap) return 0;
    const std::uint32_t excess = (others - cap) + 1u;
    return static_cast<std::int32_t>(excess) * kRoomCrowdCostPerExtra;
}

std::int32_t place_cost(const FloorRooms& fr, RoomId id, int cx, int cy, int cz) {
    int tx = 0, ty = 0, tz = 0;
    const int cells = place_target_cell(fr, id, cx, cy, cz, tx, ty, tz);
    if (cells < 0) return 0;
    return cells * kPlacePathCostPerCell + place_crowd_cost(fr, id, cx, cy, cz);
}

RoomId place_pick(const FloorRooms& fr, const DemandE3 demand[kVerbCount],
                  int cx, int cy, int cz, const std::int32_t* carried) {
    RoomId room = kNoRoom;
    if (fr.empty() || fr.bins.empty() || fr.binCeil.empty()) return room;

    std::int32_t best = carried != nullptr ? dot_e3(demand, carried) : 0;
    std::int32_t bestCost = 0;
    const RoomId hereId = room_at(fr, cx, cy, cz);
    if (hereId != kNoRoom && hereId <= fr.features.size()) {
        const std::int32_t hereNet =
            place_interest_adj(fr.room_declared(hereId), fr.room_supply(hereId), demand) -
            place_crowd_cost(fr, hereId, cx, cy, cz);
        if (hereNet > 0) best += hereNet;
    }

    const std::int32_t top = dot_e3(demand, fr.maxOffer);
    if (top <= best) return room;

    const int bx = cx >> kRoomBinShift;
    const int by = cy >> kRoomBinShift;
    const int bz = cz >> kRoomBinShift;

    for (int r = 0; r <= kRoomBinDim / 2; ++r) {
        const std::int32_t lower =
            r > 1 ? static_cast<std::int32_t>(r - 1) * kRoomBinEdge : 0;
        if (top - lower <= best) break;

        for (int dz = -r; dz <= r; ++dz)
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::abs(dx) != r && std::abs(dy) != r && std::abs(dz) != r)
                        continue;
                    const std::size_t bi = room_bin_index(bx + dx, by + dy, bz + dz);
                    const std::int32_t ceilBound =
                        dot_e3(demand, &fr.binCeil[bi * kVerbCount]);
                    if (ceilBound - lower <= best) continue;
                    for (const RoomId id : fr.bins[bi]) {
                        if (id == kNoRoom || id > fr.features.size()) continue;
                        if (!fr.boxAnchors.empty() &&
                            fr.boxAnchors.size() == fr.boxes.size()) {
                            int ax = 0, ay = 0, az = 0;
                            if (place_target_cell(fr, id, cx, cy, cz, ax, ay, az) < 0)
                                continue;
                        }
                        const std::int32_t cost = place_cost(fr, id, cx, cy, cz);
                        const std::int32_t score =
                            place_interest_adj(fr.room_declared(id), fr.room_supply(id),
                                               demand) -
                            cost;
                        const bool better =
                            score > best ||
                            (score == best && room != kNoRoom && cost < bestCost) ||
                            (score == best && room != kNoRoom && cost == bestCost &&
                             id < room);
                        if (!better) continue;
                        best = score;
                        bestCost = cost;
                        room = id;
                    }
                }
    }
    return room;
}

}

RoomId brain_zone_stroll(const BrainCtx& c, const BrainSelf& s, std::uint32_t salt,
                         float metres) {
    return zone_pick_near(c.zones, s.body.zone, salt,
                          zone_hops_for_metres(c.zones.part, metres));
}

SteerFail brain_zone_reach(const BrainCtx& c, const BrainSelf& s, RoomId target) {
    const vec3& pos = s.body.pos;
    return steer_to_zone(c.zones, c.gf, c.ground, pos, s.body.half, cell_of_metres(pos.x),
                         cell_of_metres(pos.y), cell_of_metres(pos.z), s.body.zone, target,
                         steer_climbs(c.reg, s.e))
        .fail;
}

RoomId brain_zone_serve(const BrainCtx& c, const BrainSelf& s) {
    if (s.id == kInvalidNpc) return kNoRoom;
    NpcPool& pool = c.pool;
    const Needs row = needs_row_for(pool, s.id);
    DemandE3 demand[kVerbCount];
    body_demand(row, static_cast<float>(pool.hp(s.id)), static_cast<float>(pool.max_hp(s.id)),
                demand);
    std::int32_t carried[kVerbCount];
    carried_offer(pool.inventory(s.id), carried);
    const vec3& pos = s.body.pos;
    return place_pick(c.rooms, demand, cell_of_metres(pos.x), cell_of_metres(pos.y),
                      cell_of_metres(pos.z), carried);
}

bool brain_zone_open(BrainCtx& c, const BrainSelf& s, RoomId zone) {
    const vec3& pos = s.body.pos;
    int tx = 0, ty = 0, tz = 0;
    return errand_target_cell(c.rooms, zone, c.zones, c.grid, c.gravity, cell_of_metres(pos.x),
                              cell_of_metres(pos.y), cell_of_metres(pos.z), tx, ty, tz) >= 0;
}

}
