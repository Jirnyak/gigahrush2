#pragma once

#include <array>
#include <cstdint>

#include "game/floor_registry.h"
#include "world/lattice.h"
#include "world/types.h"
#include "core/wrap.h"

namespace giga::game {

inline constexpr int kLiftGridDim = kLatticeDim / 2; // 2
// Выводится из лифтовой сетки, не из всей грани решётки (план, §Дизайн).
inline constexpr int kFastHubsPerFloor = kLiftGridDim * kLiftGridDim; // 4

struct LiftEntrance {
    int h;    // walkable storey клетки входа (и пола кабины под ней)
    int side; // 0..3 = +x, -x, +y, -y — сторона проёма в кольце
};
using LiftEntrances = std::array<LiftEntrance, kFastHubsPerFloor>;

// Латтис-индекс оси -> лифтовый индекс [0, kLiftGridDim), или -1: нечётный
// узел — лифта нет.
inline constexpr int lift_axis_of(int latticeIx) {
    return (latticeIx & 1) == 0 ? latticeIx / 2 : -1;
}

// True when (cx,cy) is exactly a LIFT node centre — the cabin cell. Z is the
// walkable storey (arrival z / slab), not a lattice iz, so boarding is XY-only.
inline bool on_fast_hub(int cx, int cy) {
    const int wx = wrapi(cx, kMacroDim);
    const int wy = wrapi(cy, kMacroDim);
    const int ix = lattice_axis_of(wx);
    const int iy = lattice_axis_of(wy);
    if (lift_axis_of(ix) < 0 || lift_axis_of(iy) < 0) return false;
    return lattice_coord(ix) == wx && lattice_coord(iy) == wy;
}

// Hub index in [0, kFastHubsPerFloor), or -1 when not standing on a cabin.
inline int fast_hub_at(int cx, int cy) {
    if (!on_fast_hub(cx, cy)) return -1;
    const int lx = lift_axis_of(lattice_axis_of(wrapi(cx, kMacroDim)));
    const int ly = lift_axis_of(lattice_axis_of(wrapi(cy, kMacroDim)));
    return ly * kLiftGridDim + lx;
}

// радиусы штампа здесь, а не в генераторах: штамп и проба «у шахты» обязаны читать одно число
inline constexpr int kFastShaftR = 1;   // 3x3 air column, full height
inline constexpr int kFastLobbyR = 3;   // 7x7 cleared lobby at each storey base

inline int fast_hub_near(int cx, int cy) {
    const int wx = wrapi(cx, kMacroDim);
    const int wy = wrapi(cy, kMacroDim);
    const int ix = lattice_axis_of(wx);
    const int iy = lattice_axis_of(wy);
    const int lx = lift_axis_of(ix);
    const int ly = lift_axis_of(iy);
    if (lx < 0 || ly < 0) return -1; // узел без лифта
    const int dx = wrap_delta(lattice_coord(ix), wx, kMacroDim);
    const int dy = wrap_delta(lattice_coord(iy), wy, kMacroDim);
    const int ax = dx < 0 ? -dx : dx;
    const int ay = dy < 0 ? -dy : dy;
    if (ax > kFastShaftR || ay > kFastShaftR) return -1;
    return ly * kLiftGridDim + lx;
}

// Write the macro cell of hub `hub` (0..kFastHubsPerFloor) into cx/cy. No-op
// on a bad index.
inline void fast_hub_cell(int hub, std::uint8_t& cx, std::uint8_t& cy) {
    if (hub < 0 || hub >= kFastHubsPerFloor) return;
    const int ix = (hub % kLiftGridDim) * 2; // лифтовый -> чётный латтис-индекс
    const int iy = (hub / kLiftGridDim) * 2;
    cx = static_cast<std::uint8_t>(lattice_coord(ix));
    cy = static_cast<std::uint8_t>(lattice_coord(iy));
}

// Dense unlock set over every legal floor label. Flat bytes, no heap, no tick work.
struct FastTravelState {
    void reset() {
        for (std::uint8_t& b : bits_) b = 0;
    }

    void unlock(int floor) {
        const int s = slot_of(floor);
        if (s < 0) return;
        bits_[static_cast<std::size_t>(s >> 3)] |=
            static_cast<std::uint8_t>(1u << (s & 7));
    }

    bool unlocked(int floor) const {
        const int s = slot_of(floor);
        if (s < 0) return false;
        return (bits_[static_cast<std::size_t>(s >> 3)] &
                static_cast<std::uint8_t>(1u << (s & 7))) != 0;
    }

    int unlocked_count() const {
        int n = 0;
        for (int f = kMinFloor; f <= kMaxFloor; ++f)
            if (unlocked(f)) ++n;
        return n;
    }

    static constexpr std::size_t wire_bytes() { return static_cast<std::size_t>(kBytes); }
    const std::uint8_t* raw() const { return bits_; }
    std::uint8_t* raw() { return bits_; }

private:
    static constexpr int kBytes = (kFloorSlots + 7) / 8; // 32
    std::uint8_t bits_[kBytes]{};

    static int slot_of(int floor) {
        if (floor < kMinFloor || floor > kMaxFloor) return -1;
        return floor - kMinFloor;
    }
};

// Why a fast-travel attempt was refused. Ok means the gate passed (caller still
// has to run the streamer ride, which may no-op on an unregistered floor).
enum class FastTravelGate : std::uint8_t {
    Ok = 0,
    NotInCabin,
    Locked,     // destination floor not yet discovered
    NoFloor,    // destination has no registered module
    SameFloor,  // already there
};

// Pure gate: does not mutate state. `hubOut` receives the boarding hub
// [0, kFastHubsPerFloor) when the result is Ok; otherwise left untouched.
FastTravelGate fast_travel_gate(const FastTravelState& ft,
                                const FloorRegistry& floors, int fromFloor,
                                int toFloor, int cx, int cy, int* hubOut);

} // namespace giga::game
