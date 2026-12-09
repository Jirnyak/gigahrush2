#pragma once

#include <array>
#include <cstdint>
#include <type_traits>

#include "game/floor_registry.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/types.h"
#include "core/wrap.h"

namespace giga::game {

inline constexpr int kLiftGridDim = kLatticeDim / 2;
inline constexpr int kFastHubsPerFloor = kLiftGridDim * kLiftGridDim;

struct LiftEntrance {
    int h = 0;
    int side = 0;
};
using LiftEntrances = std::array<LiftEntrance, kFastHubsPerFloor>;

inline constexpr int lift_axis_of(int latticeIx) {
    if (latticeIx < 0 || latticeIx >= kLatticeDim) return -1;
    return (latticeIx & 1) == 0 ? latticeIx / 2 : -1;
}

inline int fast_hub_at(int cx, int cy) {
    const int wx = wrapi(cx, kMacroDim);
    const int wy = wrapi(cy, kMacroDim);
    const int ix = lattice_axis_of(wx);
    const int iy = lattice_axis_of(wy);
    const int lx = lift_axis_of(ix);
    const int ly = lift_axis_of(iy);
    if (lx < 0 || ly < 0) return -1;
    if (lattice_coord(ix) != wx || lattice_coord(iy) != wy) return -1;
    return ly * kLiftGridDim + lx;
}

inline bool on_fast_hub(int cx, int cy) { return fast_hub_at(cx, cy) >= 0; }

// радиусы штампа здесь, а не в генераторах: штамп и проба «у шахты» обязаны читать одно число
inline constexpr int kFastShaftR = 1;
inline constexpr int kFastLobbyR = 3;

inline int fast_hub_near(int cx, int cy) {
    const int wx = wrapi(cx, kMacroDim);
    const int wy = wrapi(cy, kMacroDim);
    const int ix = lattice_axis_of(wx);
    const int iy = lattice_axis_of(wy);
    const int lx = lift_axis_of(ix);
    const int ly = lift_axis_of(iy);
    if (lx < 0 || ly < 0) return -1;
    const int dx = wrap_delta(lattice_coord(ix), wx, kMacroDim);
    const int dy = wrap_delta(lattice_coord(iy), wy, kMacroDim);
    const int ax = dx < 0 ? -dx : dx;
    const int ay = dy < 0 ? -dy : dy;
    if (ax > kFastShaftR || ay > kFastShaftR) return -1;
    return ly * kLiftGridDim + lx;
}

inline void fast_hub_cell(int hub, std::uint8_t& cx, std::uint8_t& cy) {
    if (hub < 0 || hub >= kFastHubsPerFloor) return;
    const int ix = (hub % kLiftGridDim) * 2;
    const int iy = (hub / kLiftGridDim) * 2;
    cx = static_cast<std::uint8_t>(lattice_coord(ix));
    cy = static_cast<std::uint8_t>(lattice_coord(iy));
}

struct CabinCell {
    std::uint8_t cx = 0;
    std::uint8_t cy = 0;
    std::uint8_t cz = 0;
};

inline CabinCell lift_cabin_cell(const GravityFrame& f, int hub, int coord) {
    std::uint8_t a = 0, b = 0;
    fast_hub_cell(hub, a, b);
    int c[3] = {0, 0, 0};
    c[f.tanA] = a;
    c[f.tanB] = b;
    c[f.axis] = wrapi(coord, kMacroDim);
    return CabinCell{static_cast<std::uint8_t>(c[0]), static_cast<std::uint8_t>(c[1]),
                     static_cast<std::uint8_t>(c[2])};
}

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
    static constexpr int kBytes = (kFloorSlots + 7) / 8;
    std::uint8_t bits_[kBytes]{};

    static int slot_of(int floor) {
        if (floor < kMinFloor || floor > kMaxFloor) return -1;
        return floor - kMinFloor;
    }
};
static_assert(std::is_trivially_copyable_v<FastTravelState>);
static_assert(sizeof(FastTravelState) == FastTravelState::wire_bytes());

enum class FastTravelGate : std::uint8_t {
    Ok = 0,
    NotInCabin,
    Locked,
    NoFloor,
    SameFloor,
};

FastTravelGate fast_travel_gate(const FastTravelState& ft,
                                const FloorRegistry& floors, int fromFloor,
                                int toFloor, int cx, int cy, int* hubOut);

} // namespace giga::game
