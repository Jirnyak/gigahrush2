#include "game/place.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/action_table.h"
#include "game/effect.h"
#include "game/guide.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/prop_system.h"
#include "game/serve.h"
#include "game/settle.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/surface.h"
#include "world/types.h"

namespace giga::game {

static_assert(kVerbNeedFood == NeedFood && kVerbNeedWater == NeedWater &&
                  kVerbNeedSleep == NeedSleep && kVerbNeedPee == NeedPee &&
                  kVerbNeedPoo == NeedPoo,
              "kVerbNeed* bit masks must match NeedBit in needs.h");
static_assert(kRoomBodiesPerCell ==
                  (kSubDim / kBodyClearanceSub) * (kSubDim / kBodyClearanceSub),
              "kRoomBodiesPerCell must match ceil(body_width / subvoxel) grid");

namespace {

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
                                const DemandE3 demand[kVerbCount],
                                VerbId* topVerb) {
    std::int64_t acc = 0;
    std::int64_t top = 0;
    VerbId topV = static_cast<VerbId>(kVerbCount);
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        const std::int64_t offer =
            static_cast<std::int64_t>(decl[v]) + static_cast<std::int64_t>(sup[v]);
        const std::int64_t term = static_cast<std::int64_t>(demand[v]) * offer;
        acc += term;
        if (term > top) {
            top = term;
            topV = static_cast<VerbId>(v);
        }
    }
    if (topVerb != nullptr) *topVerb = topV;
    return static_cast<std::int32_t>(acc / kDemandFull);
}

int errand_target_cell(FloorRooms& fr, RoomId roomId,
                       const ZoneNav* zones, const MacroGrid* grid,
                       const GravityField* gravity,
                       int cx, int cy, int cz, int& tx, int& ty, int& tz) {
    if (roomId == kNoRoom || roomId > fr.features.size()) return -1;
    const int fallback = place_target_cell(fr, roomId, cx, cy, cz, tx, ty, tz);
    const GravityRegime reg =
        gravity != nullptr ? gravity->regime : GravityRegime::NegZ;
    auto cell_ok = [&](int ox, int oy, int oz, bool needZone, bool needStand) {
        if (room_at(fr, ox, oy, oz) != roomId) return false;
        if (grid != nullptr && grid->mask(ox, oy, oz).full()) return false;
        if (needStand && grid != nullptr &&
            !cell_standable_on_grid(*grid, reg, ox, oy, oz))
            return false;
        if (needZone && zones != nullptr && zones->part.built() &&
            zones->part.cell(ox, oy, oz) != roomId)
            return false;
        return true;
    };
    const bool hasZones = zones != nullptr && zones->part.built();
    if (fallback >= 0 && cell_ok(tx, ty, tz, hasZones, grid != nullptr))
        return fallback;

    const RoomFeature& rf = fr.features[roomId - 1];
    int bestDist = -1;
    int bx = tx, by = ty, bz = tz;
    std::size_t bestBi = fr.boxes.size();
    for (int pass = 0; pass < 2 && bestDist < 0; ++pass) {
        const bool needStand = (grid != nullptr);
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
                        if (!cell_ok(ox, oy, oz, needZone, needStand)) continue;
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
        if (grid != nullptr && !fr.boxAnchors.empty() &&
            fr.boxAnchors.size() == fr.boxes.size() &&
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
                    *grid, wrap_macro(bx + step.x), wrap_macro(by + step.y),
                    wrap_macro(bz + step.z), anchor_face_pack(gf.axis, gf.upSign));
                if (sf.columns > 0) a.support = anchor_from_surface(sf);
            }
        }
        return bestDist;
    }
    if (grid != nullptr && !fr.boxAnchors.empty() &&
        fr.boxAnchors.size() == fr.boxes.size()) {
        for (std::uint32_t b = 0; b < rf.boxCount; ++b) {
            const std::size_t bi = static_cast<std::size_t>(rf.boxFirst) + b;
            if (bi >= fr.boxAnchors.size()) break;
            fr.boxAnchors[bi].valid = 0;
        }
    }
    return -1;
}

} // namespace

std::int32_t place_interest(const FloorRooms& fr, RoomId id,
                            const DemandE3 demand[kVerbCount],
                            VerbId* topVerb) {
    return place_interest_adj(fr.room_declared(id), fr.room_supply(id), demand,
                              topVerb);
}

std::int32_t place_interest(const Room& r, const DemandE3 demand[kVerbCount],
                            VerbId* topVerb) {
    return place_interest_adj(r.declared, r.supply, demand, topVerb);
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
            oz = wrap_macro(box.z + box.sz / 2); // без якорей — центр бокса (без Z-up)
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

int place_target_cell(const FloorRooms& fr, const Room& r, int cx, int cy, int cz,
                      int& tx, int& ty, int& tz) {
    if (r.boxCount == 0) return -1;
    const bool useAnchors =
        !fr.boxAnchors.empty() && fr.boxAnchors.size() == fr.boxes.size();
    int best = -1;
    for (std::uint32_t b = 0; b < r.boxCount; ++b) {
        const std::size_t bi = static_cast<std::size_t>(r.boxFirst) + b;
        if (bi >= fr.boxes.size()) break; // пул боксов короче заявки — не UB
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
            oz = wrap_macro(box.z + box.sz / 2); // без якорей — центр бокса (без Z-up)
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

std::int32_t place_crowd_cost(const FloorRooms& fr, RoomId id,
                              int cx, int cy, int cz) {
    if (id == kNoRoom || id > fr.records.size()) return 0;
    const std::uint16_t occ = room_occupants(fr, id);
    if (occ == 0) return 0;
    const bool isHere = room_at(fr, cx, cy, cz) == id;
    const std::uint32_t others =
        isHere ? static_cast<std::uint32_t>(occ - 1u)
               : static_cast<std::uint32_t>(occ);
    const std::uint32_t cap = fr.room_capacity(id);
    if (cap == 0 || others < cap) return 0;
    const std::uint32_t excess = (others - cap) + 1u;
    return static_cast<std::int32_t>(excess) * kRoomCrowdCostPerExtra;
}

std::int32_t place_crowd_cost(const FloorRooms& fr, const Room& r,
                              int cx, int cy, int cz) {
    // Фасад Room передан по значению — найти RoomId из указателя нельзя,
    // поиск живого переполнения всегда идёт через overload по RoomId.
    (void)fr;
    (void)r;
    (void)cx;
    (void)cy;
    (void)cz;
    return 0;
}

void rooms_occupants_rebuild(FloorRooms& fr, const Registry& reg,
                             LayerId layer) {
    rooms_occupants_clear(fr);
    if (fr.empty()) return;
    auto view = reg.view<const NpcRef, const Transform>();
    for (auto e : view) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const RoomId at = room_at(fr, cell_of_metres(tr.pos.x),
                                  cell_of_metres(tr.pos.y),
                                  cell_of_metres(tr.pos.z));
        if (at != kNoRoom) room_occupant_add(fr, at, +1);
        const ErrandPlan* plan = reg.try_get<ErrandPlan>(e);
        if (plan != nullptr && plan->room != kNoRoom && plan->room != at)
            room_occupant_add(fr, plan->room, +1);
    }
}

std::int32_t place_cost(const FloorRooms& fr, RoomId id, int cx, int cy, int cz) {
    int tx = 0, ty = 0, tz = 0;
    const int cells = place_target_cell(fr, id, cx, cy, cz, tx, ty, tz);
    if (cells < 0) return 0;
    return cells * kPlacePathCostPerCell + place_crowd_cost(fr, id, cx, cy, cz);
}

std::int32_t place_cost(const FloorRooms& fr, const Room& r, int cx, int cy, int cz) {
    int tx = 0, ty = 0, tz = 0;
    const int cells = place_target_cell(fr, r, cx, cy, cz, tx, ty, tz);
    if (cells < 0) return 0;
    return cells * kPlacePathCostPerCell + place_crowd_cost(fr, r, cx, cy, cz);
}

void carried_offer(const Inventory& inv, std::int32_t out[kVerbCount]) {
    for (std::size_t v = 0; v < kVerbCount; ++v) out[v] = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& sl = inv.slots[i];
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item))
            continue;
        for (std::size_t v = 0; v < kVerbCount; ++v) {
            if (kVerbAction[v] >= kActionCount) continue; // не деянием — не в сумму
            const std::int32_t amt = item_verbs(sl.item)[v];
            if (amt > out[v]) out[v] = amt;
        }
    }
}

namespace {

PlacePick place_pick_impl(const FloorRooms& fr, const DemandE3 demand[kVerbCount],
                          int cx, int cy, int cz, const std::int32_t* carried) {
    PlacePick out;
    if (fr.empty() || fr.bins.empty() || fr.binCeil.empty()) return out;

    std::int32_t best = carried != nullptr ? dot_e3(demand, carried) : 0;
    std::int32_t bestCost = 0;
    VerbId bestVerb = static_cast<VerbId>(kVerbCount);
    const RoomId hereId = room_at(fr, cx, cy, cz);
    if (hereId != kNoRoom && hereId <= fr.features.size()) {
        VerbId hereVerb = static_cast<VerbId>(kVerbCount);
        const std::int32_t hereNet =
            place_interest_adj(fr.room_declared(hereId), fr.room_supply(hereId),
                               demand, &hereVerb) -
            place_crowd_cost(fr, hereId, cx, cy, cz);
        if (hereNet > 0) {
            best += hereNet;
            bestVerb = hereVerb;
        }
    }

    const std::int32_t top = dot_e3(demand, fr.maxOffer);
    if (top <= best) return out;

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
                    ++out.bins;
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
                        ++out.judged;
                        const std::int32_t cost = place_cost(fr, id, cx, cy, cz);
                        VerbId candVerb = static_cast<VerbId>(kVerbCount);
                        const std::int32_t score =
                            place_interest_adj(fr.room_declared(id),
                                               fr.room_supply(id), demand,
                                               &candVerb) -
                            cost;
                        const bool better =
                            score > best ||
                            (score == best && out.room != kNoRoom && cost < bestCost) ||
                            (score == best && out.room != kNoRoom && cost == bestCost &&
                             id < out.room);
                        if (!better) continue;
                        best = score;
                        bestCost = cost;
                        bestVerb = candVerb;
                        out.room = id;
                    }
                }
    }
    out.score = best;
    out.cost = out.room == kNoRoom ? 0 : bestCost;
    // Ярлык осмыслен ровно тогда, когда есть пара: без комнаты не выиграл
    // никто, и называть глагол места под ногами было бы ложью о решении.
    out.verb = out.room == kNoRoom ? static_cast<VerbId>(kVerbCount) : bestVerb;
    return out;
}

} // namespace

PlacePick place_pick(const FloorRooms& fr, const DemandE3 demand[kVerbCount],
                     int cx, int cy, int cz, const std::int32_t* carried) {
    return place_pick_impl(fr, demand, cx, cy, cz, carried);
}

PlaceTick place_errand_step(Registry& reg, NpcPool& pool, FloorRooms& fr,
                            LayerId layer, double now, std::uint64_t tick,
                            const GravityField* gravity, const ZoneNav* zones,
                            ServeTick* serve, EventBus* bus,
                            const MacroGrid* grid) {
    PlaceTick out;
    // Телеметрия деяния опциональна у вызывающего, но не внутри: ветки «если
    // счётчик дали» размножили бы условия по всему проходу.
    ServeTick serveSink;
    ServeTick& srv = serve != nullptr ? *serve : serveSink;
    if (zones == nullptr || !zones->built()) return out;
    if (fr.roomAt.empty() || fr.empty()) return out;

    // Пулы греются до открытия вида: рождение пула внутри обхода дангл'ит живой вид
    (void)reg.storage<ErrandPlan>();
    (void)reg.storage<Acting>();
    (void)reg.storage<Dead>();
    (void)reg.storage<EffectSlots>();
    (void)reg.storage<MoveLock>();
    steer_pool_warm(reg);  // четвёртый пул — заявка ведения ([game/guide.h])
    // Учёт занятости комнат (У1.7): перед выбором пересчитываем стоящих в
    // комнатах и уже направленных к ним тел, а по ходу цикла добираем бронь.
    rooms_occupants_rebuild(fr, reg, layer);

    const GravityFrame gf = steer_frame_of(gravity);
    // Земля под сторожа края — та же, что возьмёт писатель ([game/guide.h]).
    const SteerGround ground = steer_ground_of(grid, gravity);
    const auto hold_still = [&reg, tick](Entity e) {
        steer_claim(reg, e, tick, SteerRank::Errand, target_hold());
    };

    auto view = reg.view<const AiBrain, const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (decider_of(reg, e) != Decider::Resident) continue;
        if (steer_claimed_by_stronger(reg, e, SteerRank::Errand, tick))
            continue;

        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id)) continue;
        ++out.considered;

        // Ленивое навешивание — правило `PlayerMelee`/`PatrolPlan`: эмплейс
        // компоненты, которой вид не обходит, итерацию не ломает.
        if (!reg.all_of<ErrandPlan>(e)) reg.emplace<ErrandPlan>(e);
        ErrandPlan& plan = reg.get<ErrandPlan>(e);

        const int cx = cell_of_metres(tr.pos.x);
        const int cy = cell_of_metres(tr.pos.y);
        const int cz = cell_of_metres(tr.pos.z);

        const std::uint32_t idSeed = identity_seed(id);
        const auto stagger = [&]() {
            return static_cast<float>(
                now + static_cast<double>(kRethinkBaseSec) +
                static_cast<double>(rand01(channel_seed(idSeed, kPlaceRepickChannel))) *
                    static_cast<double>(kRethinkSpreadSec));
        };

        // Цель могла исчезнуть вместе с этажом: комнаты пересоздаются на каждом
        // входе (закон 2 room.h), а компонента живёт с телом.
        bool goalValid =
            (plan.room != kNoRoom && plan.room <= fr.features.size());
        if (plan.room != kNoRoom && !goalValid) {
            plan.room = kNoRoom;
            plan.verb = static_cast<VerbId>(kVerbCount);
        }

        int tx = 0, ty = 0, tz = 0;
        bool haveTarget = false;
        if (plan.room != kNoRoom && goalValid) {
            haveTarget =
                errand_target_cell(fr, plan.room, zones, grid, gravity,
                                   cx, cy, cz, tx, ty, tz) >= 0;
            if (room_at(fr, cx, cy, cz) == plan.room ||
                zone_of_body(*zones, cx, cy, cz) == plan.room ||
                (haveTarget && cx == tx && cy == ty && cz == tz)) {
                ++out.arrived;
                if (plan.room == room_at(fr, cx, cy, cz)) ++out.arrivedRoom;
                else room_occupant_add(fr, plan.room, -1);
                plan.room = kNoRoom;
                plan.verb = static_cast<VerbId>(kVerbCount);
                plan.nextPickAt = stagger();
                goalValid = false;
            } else if (!haveTarget) {
                ++out.unreachable;
                ++out.noCell;
                room_occupant_add(fr, plan.room, -1);
                plan.room = kNoRoom;
                plan.verb = static_cast<VerbId>(kVerbCount);
                plan.nextPickAt = stagger();
                ++out.idle;
                continue;
            }
        }

        // ВЫБОР — ПО СОБЫТИЮ: только когда цели нет и стаггер истёк.
        if (plan.room == kNoRoom) {
            if (serve_holding(reg, e, tick)) {
                hold_still(e);
                ++out.serving;
                continue;
            }
            if (now >= static_cast<double>(plan.nextPickAt)) {
                const Needs row = needs_row_for(pool, id);
                DemandE3 demand[kVerbCount];
                body_demand(row, static_cast<float>(pool.hp(id)),
                            static_cast<float>(pool.max_hp(id)), demand);
                std::int32_t carried[kVerbCount];
                carried_offer(pool.inventory(id), carried);
                const PlacePick pick = place_pick_impl(fr, demand, cx, cy, cz, carried);
                out.judged += pick.judged;
                out.bins += pick.bins;
                plan.nextPickAt = stagger();
                if (pick.room != kNoRoom) {
                    plan.room = pick.room;
                    plan.verb = pick.verb;  // ярлык пары — ЗАЧЕМ тело идёт
                    ++plan.picks;
                    ++out.picked;
                    if (fr.room_cells(pick.room) <= 2u) ++out.pickedTight;
                    goalValid = (plan.room <= fr.features.size());
                    if (pick.room != room_at(fr, cx, cy, cz))
                        room_occupant_add(fr, pick.room, +1);
                }
            }
            if (plan.room == kNoRoom) {
                if (serve_begin(ServeCtx{reg, pool, fr, bus, tick}, e, id,
                                tr.pos, srv)) {
                    hold_still(e);
                    ++out.serving;
                    continue;
                }
                ++out.idle;
                continue;
            }
        }
        if (!goalValid) {
            ++out.idle;
            continue;
        }
        if (plan.verb < kVerbCount) ++out.byVerb[plan.verb];

        const RoomId myZone = zone_of_body(*zones, cx, cy, cz);
        if (myZone == kNoRoom) {
            // Тело стоит там, где по карте путей стоять нельзя (нет
            // касания): вести его некуда, отдаём вандеру.
            ++out.offnav;
            ++out.idle;
            continue;
        }
        const AABB* box = reg.try_get<AABB>(e);
        const vec3 half = box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f};
        const SteerStep st = steer_to_zone(
            *zones, gf, ground, tr.pos, half, cx, cy, cz, myZone, plan.room,
            steer_climbs(reg, e));
        // Прибор прогресса: расстояние в ЗОНАХ до цели. Σ по ведомым телам
        // падает ⟺ ходок доходит.
        const std::uint16_t zd = zones->dist.at(
            static_cast<std::uint32_t>(myZone) - 1u,
            static_cast<std::uint32_t>(plan.room) - 1u);
        if (zd != kZoneUnreachable) {
            out.zoneDistSum += zd;
            ++out.zoneDistBodies;
        }
        if (st.fail == SteerFail::NoRoute || st.fail == SteerFail::Edge ||
            st.fail == SteerFail::StepUp ||
            steer_stalled(reg, e, plan.room)) {
            if (st.fail == SteerFail::Edge) ++out.edge;
            else if (st.fail == SteerFail::NoRoute && myZone == plan.room) ++out.ownZone;
            else if (st.fail == SteerFail::NoRoute) ++out.noRoute;
            else if (st.fail == SteerFail::StepUp) ++out.stepUp;
            else {
                ++out.stalled;
                if (zd <= 1u) ++out.stallNear;
                if (zd >= 5u && zd != kZoneUnreachable) ++out.stallFar;
                if (fr.room_cells(plan.room) <= 2u) ++out.stallTight;
                if (room_at(fr, cx, cy, cz) == kNoRoom) ++out.stallCorridor;
                for (auto [o, onr, ot] : reg.view<const NpcRef, const Transform>().each())
                    if (o != e && onr.id != id && ot.layer == layer &&
                        wrap_dist2(ot.pos, tr.pos, kWorldExtent) < 1.0f) {
                        ++out.stallCrowd;
                        break;
                    }
            }
            ++out.unreachable;
            if (plan.room != room_at(fr, cx, cy, cz))
                room_occupant_add(fr, plan.room, -1);
            plan.room = kNoRoom;
            plan.nextPickAt = stagger();
            ++out.idle;
            continue;
        }

        if (st.fail == SteerFail::NoBearing) {
            ++out.idle;
            continue;
        }

        ++out.walking;
        steer_claim(reg, e, tick, SteerRank::Errand,
                    target_zone(plan.room, kErrandSpeed));
    }
    return out;
}

void place_window_add(PlaceWindow& w, const PlaceTick& t) {
    ++w.ticks;
    w.picked += t.picked;
    w.arrived += t.arrived;
    w.arrivedRoom += t.arrivedRoom;
    w.unreachable += t.unreachable;
    w.noCell += t.noCell;
    w.noRoute += t.noRoute;
    w.ownZone += t.ownZone;
    w.edge += t.edge;
    w.stepUp += t.stepUp;
    w.stalled += t.stalled;
    w.stallNear += t.stallNear;
    w.stallTight += t.stallTight;
    w.pickedTight += t.pickedTight;
    w.stallFar += t.stallFar;
    w.stallCorridor += t.stallCorridor;
    w.stallCrowd += t.stallCrowd;
}

void place_window_print(const PlaceWindow& w, std::uint64_t tick, int floor) {
    const auto ull = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    std::fprintf(stderr,
                 "[hod] tick=%llu этаж=%d за %llu тиков | выбрано %llu (в 1–2 клетки %llu), "
                 "дошло до зоны %llu (%.1f%%), из них в комнате %llu, брошено %llu: нет клетки "
                 "цели %llu, зона цели под ногами %llu, нет пути %llu, "
                 "край %llu, ступень %llu, застрял %llu (в соседней зоне цели %llu, за 5+ зон "
                 "%llu, цель в 1–2 клетки %llu, в коридоре %llu, тело ближе 1 м %llu)\n",
                 ull(tick), floor, ull(w.ticks), ull(w.picked), ull(w.pickedTight),
                 ull(w.arrived),
                 w.picked > 0 ? 100.0 * static_cast<double>(w.arrived) /
                                    static_cast<double>(w.picked)
                              : 0.0,
                 ull(w.arrivedRoom), ull(w.unreachable), ull(w.noCell), ull(w.ownZone),
                 ull(w.noRoute), ull(w.edge),
                 ull(w.stepUp), ull(w.stalled), ull(w.stallNear), ull(w.stallFar),
                 ull(w.stallTight), ull(w.stallCorridor), ull(w.stallCrowd));
}

} // namespace giga::game
