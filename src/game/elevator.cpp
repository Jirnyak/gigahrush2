#include "game/elevator.h"

#include <cmath>

#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/embody.h"
#include "game/fast_travel.h"
#include "game/floor_kind.h"
#include "game/noise.h"
#include "game/prop_system.h"

namespace giga::game {

namespace {

// 1 мм запас от грани 2 м клетки: больше ULP float32 на 256 м (~3e-5 м), не даёт выпасть в соседа
inline constexpr float kCabinEdgeMarginM = 1e-3f;
inline constexpr float kCabinClampHalfM = 0.5f * kCellSize - kCabinEdgeMarginM;

vec3 axis_unit(int axis, float sign) {
    vec3 v{0.0f, 0.0f, 0.0f};
    if (axis == 0) v.x = sign;
    else if (axis == 1) v.y = sign;
    else v.z = sign;
    return v;
}

quat frame_basis_quat(const GravityFrame& f) {
    const vec3 a = axis_unit(f.tanA, 1.0f);
    const vec3 up = axis_unit(f.axis, static_cast<float>(f.upSign));
    const vec3 b = cross(up, a);
    return quat_from_basis(a, b, up);
}

bool same_gravity_frame(const GravityFrame& a, const GravityFrame& b) {
    return a.axis == b.axis && a.upSign == b.upSign &&
           a.tanA == b.tanA && a.tanB == b.tanB;
}

vec3 cabin_centre(const CabinCell& c) {
    return vec3{(static_cast<float>(wrap_macro(c.cx)) + 0.5f) * kCellSize,
                (static_cast<float>(wrap_macro(c.cy)) + 0.5f) * kCellSize,
                (static_cast<float>(wrap_macro(c.cz)) + 0.5f) * kCellSize};
}

float clamp_cabin_coord(float v) {
    if (v < -kCabinClampHalfM) return -kCabinClampHalfM;
    if (v > kCabinClampHalfM) return kCabinClampHalfM;
    return v;
}

void set_cell_axis(CabinCell& c, int axis, std::uint8_t val) {
    if (axis == 0) c.cx = val;
    else if (axis == 1) c.cy = val;
    else c.cz = val;
}

} // namespace

std::uint32_t floor_ride_ms(int floor) {
    static_assert(kFloorRideMs.size() == kFloorClaimCount);
    for (std::size_t i = 0u; i < kFloorClaimCount; ++i)
        if (kFloorClaims[i].number == floor) return kFloorRideMs[i];
    return 0u;
}

std::uint32_t elevator_ride_ms(int fromFloor, int toFloor) {
    if (fromFloor == toFloor) return 0u;
    const int lo = fromFloor < toFloor ? fromFloor : toFloor;
    const int hi = fromFloor < toFloor ? toFloor : fromFloor;
    std::uint32_t total = 0u;
    for (std::size_t i = 0u; i < kFloorClaimCount; ++i) {
        const int num = kFloorClaims[i].number;
        if (num == fromFloor) continue;
        if (num >= lo && num <= hi) total += kFloorRideMs[i];
    }
    return total;
}

std::uint32_t elevator_ride_ticks(int fromFloor, int toFloor) {
    return ms_to_ticks(elevator_ride_ms(fromFloor, toFloor));
}

bool in_cabin(const vec3& pos, const CabinCell& cabin) {
    return cell_of_metres(pos.x) == wrap_macro(cabin.cx) &&
           cell_of_metres(pos.y) == wrap_macro(cabin.cy) &&
           cell_of_metres(pos.z) == wrap_macro(cabin.cz);
}

bool elevator_cabin_powered(const NetworkField* network, const CabinCell& cabin,
                            std::uint64_t simTick) {
    if (network == nullptr || !network->built() ||
        !network->has_domain(NetworkDomain::Power))
        return true;
    static constexpr int kOff[7][3] = {
        {0, 0, 0},
        {1, 0, 0}, {-1, 0, 0},
        {0, 1, 0}, {0, -1, 0},
        {0, 0, 1}, {0, 0, -1},
    };
    const int cx = static_cast<int>(cabin.cx);
    const int cy = static_cast<int>(cabin.cy);
    const int cz = static_cast<int>(cabin.cz);
    for (const auto& d : kOff) {
        if (network_cell_powered(*network, NetworkDomain::Power,
                                 cx + d[0], cy + d[1], cz + d[2], simTick))
            return true;
    }
    return false;
}

static quat cabin_frame_rotation(const GravityFrame& fromFrame,
                          const GravityFrame& dstFrame) {
    if (same_gravity_frame(fromFrame, dstFrame)) return quat{};
    const quat qFrom = frame_basis_quat(fromFrame);
    const quat qDst = frame_basis_quat(dstFrame);
    const quat qFromInv{-qFrom.x, -qFrom.y, -qFrom.z, qFrom.w};
    return quat_normalize(quat_mul(qDst, qFromInv));
}

CabinCell ride_from_cell(const Registry& reg, Entity rider, int hub,
                         std::uint8_t coord, const GravityFrame& frame) {
    if (hub >= 0 && hub < kFastHubsPerFloor)
        return lift_cabin_cell(frame, hub, coord);
    CabinCell c{};
    if (const Transform* tr = reg.try_get<const Transform>(rider)) {
        c.cx = cell_of_body(tr->pos.x);
        c.cy = cell_of_body(tr->pos.y);
        c.cz = cell_of_body(tr->pos.z);
    }
    return c;
}

CabinCell ride_to_cell(CabinCell from, int hub, std::uint8_t coord,
                       const GravityFrame& frame) {
    if (hub >= 0 && hub < kFastHubsPerFloor)
        return lift_cabin_cell(frame, hub, coord);
    set_cell_axis(from, frame.axis, coord);
    return from;
}

bool cabin_depart(Registry& reg, const NpcPool& pool, LayerId fromLayer,
                  CabinCell from, const GravityFrame& fromFrame, bool sweep,
                  Entity rider, CabinCargo& out, NoiseField* noise) {
    out.e.clear();
    out.clampToCabin.clear();
    out.from = from;
    out.frame = fromFrame;
    out.rider = entt::null;
    if (fromLayer == kInvalidLayer) return false;
    if (rider != entt::null) {
        if (!reg.valid(rider)) return false;
        const Transform* tr = reg.try_get<const Transform>(rider);
        if (tr == nullptr || tr->layer != fromLayer) return false;
        if (const NpcRef* ref = reg.try_get<const NpcRef>(rider))
            if (ref->id == kInvalidNpc || !npc_ref_current(pool, *ref))
                return false;
    }
    const auto anchored = [&](Entity e) {
        return reg.all_of<StaticPropTag>(e);
    };
    const auto take = [&](Entity e, bool root) {
        reg.get<Transform>(e).layer = kInvalidLayer;
        out.e.push_back(e);
        out.clampToCabin.push_back(root ? 1u : 0u);
    };

    for (auto e : reg.view<Transform>()) {
        if (anchored(e) || reg.any_of<Anchor, BodySegment>(e)) continue;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != fromLayer) continue;
        if (e == rider || (sweep && in_cabin(tr.pos, from))) take(e, true);
    }
    out.rider = rider;

    // Мировой якорь связи (jl.b == null) держит геометрию покинутого этажа — рвём до переноса
    for (;;) {
        Entity staleLinks[32];
        std::uint32_t staleN = 0u;
        for (auto link : reg.view<const JointLink>()) {
            const JointLink& jl = reg.get<const JointLink>(link);
            if (jl.b != entt::null || !reg.valid(jl.a)) continue;
            const Transform* tr = reg.try_get<const Transform>(jl.a);
            if (!tr || tr->layer != kInvalidLayer) continue;
            staleLinks[staleN++] = link;
            if (staleN == 32u) break;
        }
        for (std::uint32_t i = 0u; i < staleN; ++i)
            if (reg.valid(staleLinks[i])) reg.destroy(staleLinks[i]);
        if (staleN < 32u) break;
    }

    for (auto e : reg.view<const Anchor, Transform>()) {
        if (anchored(e)) continue;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != fromLayer) continue;
        const Anchor& cb = reg.get<const Anchor>(e);
        bool follow = false;
        if (cb.to != entt::null && reg.valid(cb.to)) {
            const Transform* ct = reg.try_get<const Transform>(cb.to);
            follow = ct != nullptr && ct->layer == kInvalidLayer;
        } else {
            follow = sweep && in_cabin(tr.pos, from);
        }
        if (follow) take(e, false);
    }

    for (auto e : reg.view<const BodySegment, Transform>()) {
        if (anchored(e)) continue;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != fromLayer) continue;
        const BodySegment& bs = reg.get<const BodySegment>(e);
        if (bs.root == entt::null || !reg.valid(bs.root)) continue;
        const Transform* rt = reg.try_get<const Transform>(bs.root);
        if (rt != nullptr && rt->layer == kInvalidLayer) take(e, false);
    }
    if (noise != nullptr)
        noise_publish(*noise, fromLayer, cabin_centre(from),
                      sound_noise(SoundRow::LiftHum), kNoiseAnonActor);
    return true;
}

RideResult cabin_arrive(Registry& reg, NpcPool& pool, const CabinCargo& cargo,
                        int dstFloor, LayerId dstLayer, CabinCell dst,
                        const GravityFrame& dstFrame, Entity* outMovedBodies,
                        std::uint32_t outMovedCap,
                        std::uint32_t* outMovedWritten,
                        NoiseField* noise) {
    RideResult r;
    r.player = cargo.rider;
    r.floor = dstFloor;
    r.layer = dstLayer;
    if (outMovedWritten) *outMovedWritten = 0u;
    if (dstLayer == kInvalidLayer) return r;

    const GravityFrame& fromFrame = cargo.frame;
    const vec3 fromCentre = cabin_centre(cargo.from);
    const vec3 dstCentre = cabin_centre(dst);
    const bool sameFrame = same_gravity_frame(fromFrame, dstFrame);
    const quat qDelta = cabin_frame_rotation(fromFrame, dstFrame);

    std::uint32_t written = 0u;
    auto map_point = [&](const vec3& pos, bool clampLocal) -> vec3 {
        vec3 local = wrap_delta3(fromCentre, pos, kWorldExtent);
        if (clampLocal) {
            local.x = clamp_cabin_coord(local.x);
            local.y = clamp_cabin_coord(local.y);
            local.z = clamp_cabin_coord(local.z);
        }
        const vec3 rotated = sameFrame ? local : quat_rotate(qDelta, local);
        return wrap_pos(dstCentre + rotated, kWorldExtent);
    };

    for (std::size_t i = 0; i < cargo.e.size(); ++i) {
        const Entity e = cargo.e[i];
        if (!reg.valid(e)) continue;
        Transform& tr = reg.get<Transform>(e);
        tr.pos = map_point(tr.pos, cargo.clampToCabin[i] != 0u);
        tr.layer = dstLayer;

        if (Velocity* v = reg.try_get<Velocity>(e)) *v = Velocity{};
        if (RigidBody* rb = reg.try_get<RigidBody>(e)) {
            rb->w = vec3{0.0f, 0.0f, 0.0f};
            rb->asleep = false;
            rb->touchedTick = false;
            rb->sleepTicks = 0u;
        }
        if (!sameFrame) {
            tr.q = quat_normalize(quat_mul(qDelta, tr.q));
            if (fromFrame.axis != dstFrame.axis) {
                if (AABB* ab = reg.try_get<AABB>(e)) {
                    const vec3 rh = quat_rotate(qDelta, ab->half);
                    ab->half = vec3{std::fabs(rh.x), std::fabs(rh.y),
                                    std::fabs(rh.z)};
                }
            }
        }
        if (GravityAffected* ga = reg.try_get<GravityAffected>(e))
            ga->grounded = false;
        if (BodyParts* bp = reg.try_get<BodyParts>(e)) {
            for (std::uint8_t k = 0u; k < bp->count; ++k) {
                bp->part[k].pos = map_point(bp->part[k].pos, false);
                if (!sameFrame)
                    bp->part[k].q =
                        quat_normalize(quat_mul(qDelta, bp->part[k].q));
            }
        }
        reg.remove<Impact>(e);

        if (const NpcRef* ref = reg.try_get<const NpcRef>(e)) {
            if (npc_ref_current(pool, *ref)) {
                pool.cx(ref->id) = cell_of_body(tr.pos.x);
                pool.cy(ref->id) = cell_of_body(tr.pos.y);
                pool.cz(ref->id) = cell_of_body(tr.pos.z);
                pool.set_floor(ref->id, static_cast<std::int16_t>(dstFloor));
            }
            ++r.movedBodies;
            if (outMovedBodies && written < outMovedCap)
                outMovedBodies[written++] = e;
        } else {
            ++r.movedOther;
        }
        ++r.movedTotal;
    }

    if (outMovedWritten) *outMovedWritten = written;
    if (noise != nullptr)
        noise_publish(*noise, dstLayer, dstCentre,
                      sound_noise(SoundRow::LiftBell), kNoiseAnonActor);
    r.moved = true;
    return r;
}

RideResult ride_elevator_cabin(Registry& reg, NpcPool& pool,
                               const FloorRegistry& registry,
                               int fromFloor, int dstFloor,
                               CabinCell fromCabin, CabinCell dstCabin,
                               const GravityFrame& fromFrame,
                               const GravityFrame& dstFrame,
                               Entity* outMovedBodies,
                               std::uint32_t outMovedCap,
                               std::uint32_t* outMovedWritten,
                               const NetworkField* network,
                               std::uint64_t simTick,
                               NoiseField* noise) {
    RideResult r;
    r.floor = fromFloor;
    if (outMovedWritten) *outMovedWritten = 0u;
    const LayerId fromLayer = registry.layer_at(fromFloor);
    const LayerId dstLayer = registry.layer_at(dstFloor);
    r.layer = fromLayer;
    if (dstFloor == fromFloor) return r;
    if (fromLayer == kInvalidLayer || dstLayer == kInvalidLayer) return r;
    if (fromLayer == dstLayer) return r;
    if (!elevator_cabin_powered(network, fromCabin, simTick)) return r;

    CabinCargo cargo;
    if (!cabin_depart(reg, pool, fromLayer, fromCabin, fromFrame, true,
                      entt::null, cargo, noise))
        return r;
    return cabin_arrive(reg, pool, cargo, dstFloor, dstLayer, dstCabin,
                        dstFrame, outMovedBodies, outMovedCap,
                        outMovedWritten, noise);
}

RideResult ride_elevator(Registry& reg, NpcPool& pool,
                         const FloorRegistry& registry, Entity rider,
                         int fromFloor, int dir, std::uint8_t arrivalCoord,
                         int landHub, const GravityFrame& fromFrame,
                         const GravityFrame& dstFrame,
                         Entity* outMovedBodies, std::uint32_t outMovedCap,
                         std::uint32_t* outMovedWritten,
                         const NetworkField* network,
                         std::uint64_t simTick,
                         NoiseField* noise) {
    RideResult r;
    r.player = rider;
    r.floor = fromFloor;
    if (outMovedWritten) *outMovedWritten = 0u;
    if (rider == entt::null || !reg.valid(rider)) return r;
    const Transform* tr = reg.try_get<const Transform>(rider);
    if (!tr) return r;
    r.layer = tr->layer;

    const int dstFloor = fromFloor + dir;
    const LayerId fromLayer = registry.layer_at(fromFloor);
    const LayerId dstLayer = registry.layer_at(dstFloor);
    if (dstFloor == fromFloor || dstLayer == kInvalidLayer ||
        fromLayer == kInvalidLayer || fromLayer == dstLayer)
        return r;

    const CabinCell fromCabin =
        ride_from_cell(reg, rider, landHub, arrivalCoord, fromFrame);
    if (!elevator_cabin_powered(network, fromCabin, simTick)) return r;
    CabinCargo cargo;
    if (!cabin_depart(reg, pool, fromLayer, fromCabin, fromFrame,
                      landHub >= 0, rider, cargo, noise))
        return r;
    RideResult out = cabin_arrive(
        reg, pool, cargo, dstFloor, dstLayer,
        ride_to_cell(fromCabin, landHub, arrivalCoord, dstFrame), dstFrame,
        outMovedBodies, outMovedCap, outMovedWritten, noise);
    out.player = rider;
    return out;
}

} // namespace giga::game
