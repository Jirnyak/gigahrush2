#include "game/antourage/antourage.h"

#include <algorithm>
#include <cmath>

#include "world/anchor.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace giga::game {

namespace {

std::uint32_t anchor_cell(const SubVoxelAnchor& a) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(a.cx), wrap_macro(a.cy), wrap_macro(a.cz)));
}

bool same_anchor(const SubVoxelAnchor& a, const SubVoxelAnchor& b) {
    return anchor_cell(a) == anchor_cell(b) && a.face == b.face &&
           a.subX == b.subX && a.subY == b.subY && a.subZ == b.subZ;
}

const SubVoxelAnchor& end_anchor(const AntourageBake& b, const AntourageEnd& e) {
    const WireChain& c = b.wires[e.index];
    return (e.bits & kLooseA0) != 0 ? c.a0 : c.a1;
}

static std::uint32_t atoms_of(float units) {
    return units > 1.0f ? static_cast<std::uint32_t>(std::ceil(units)) : 1u;
}

bool let_go(const World& w, AntourageBake& b, const AntourageEnd& e,
            ParticleBurstQueue* bursts, std::uint32_t seed) {
    WireChain& c = b.wires[e.index];
    if ((c.loose & e.bits) == e.bits) return false;
    const bool was = wire_live_pins(c) != 0u;
    c.loose |= e.bits;
    if (!was || wire_live_pins(c) != 0u) return false;
    const vec3 mid = c.p[kWirePoints / 2];
    if (bursts != nullptr)
        push_broken(*bursts, c.matId, mid, normalize(w.gravity().at(mid)) * kBurstAim,
                    atoms_of(c.restLen * static_cast<float>(kWirePoints - 1) / kVoxelSize),
                    seed ^ e.index * 0x9E3779B9u);
    return true;
}

}

void antourage_index_anchors(const World& w, AntourageBake& b) {
    b.ends.clear();
    b.ends.reserve(2u * b.wires.size());
    for (std::size_t i = 0; i < b.wires.size(); ++i) {
        const WireChain& c = b.wires[i];
        const std::uint32_t idx = static_cast<std::uint32_t>(i);
        if (same_anchor(c.a0, c.a1)) {
            b.ends.push_back({anchor_cell(c.a0), idx,
                              static_cast<std::uint8_t>(kLooseA0 | kLooseA1)});
            continue;
        }
        b.ends.push_back({anchor_cell(c.a0), idx, kLooseA0});
        b.ends.push_back({anchor_cell(c.a1), idx, kLooseA1});
    }
    std::sort(b.ends.begin(), b.ends.end(),
              [](const AntourageEnd& x, const AntourageEnd& y) {
                  return x.cell < y.cell;
              });
    for (const AntourageEnd& e : b.ends)
        if (!anchor_alive(w, end_anchor(b, e))) b.wires[e.index].loose |= e.bits;
}

std::uint32_t antourage_anchor_step(const World& w, AntourageBake& b,
                                    std::uint32_t cell, ParticleBurstQueue* bursts,
                                    std::uint32_t seed) {
    auto it = std::lower_bound(
        b.ends.begin(), b.ends.end(), cell,
        [](const AntourageEnd& e, std::uint32_t c) { return e.cell < c; });
    std::uint32_t dead = 0;
    for (; it != b.ends.end() && it->cell == cell; ++it) {
        if (anchor_alive(w, end_anchor(b, *it))) continue;
        if (let_go(w, b, *it, bursts, seed)) ++dead;
    }
    return dead;
}

std::uint8_t wire_live_pins(const WireChain& c) {
    std::uint8_t m = c.pinMask;
    if ((c.loose & kLooseA0) != 0) m &= ~std::uint8_t{1u};
    if ((c.loose & kLooseA1) != 0)
        m &= static_cast<std::uint8_t>(~(1u << (kWirePoints - 1)));
    return m;
}

}
