#include "game/antourage/antourage.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/physics.h"
#include "world/anchor.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace giga::game {

namespace {

void vec_set(vec3& v, int axis, float s) { vec_axis(v, axis) = s; }
void vec_add(vec3& v, int axis, float s) { vec_axis(v, axis) += s; }

}

void antourage_detach_step(const World& w, std::vector<DetachedPiece>& pieces,
                           float dt) {
    if (pieces.empty() || !(dt > 0.0f) || !std::isfinite(dt)) return;
    for (std::size_t i = 0; i < pieces.size();) {
        DetachedPiece& d = pieces[i];
        d.life -= dt;
        if (d.life <= 0.0f) {
            d = pieces.back();
            pieces.pop_back();
            continue;
        }
        d.vel = d.vel + w.gravity().at(d.pos) * dt;
        const vec3 half = d.scale * 0.5f;
        if (aabb_overlaps_solid(w, d.pos, half)) {
            d.pos = d.pos + d.vel * dt;
            d.yaw += d.spin * dt;
            ++i;
            continue;
        }
        bool grounded = false;
        for (int a = 0; a < 3; ++a) {
            vec3 next = d.pos;
            vec_add(next, a, vec_axis(d.vel, a) * dt);
            if (!aabb_overlaps_solid(w, next, half)) {
                d.pos = next;
                continue;
            }
            vec_set(d.vel, a, vec_axis(d.vel, a) * -0.18f);
            grounded = true;
        }
        if (grounded) {
            d.vel = d.vel * 0.6f;
            d.spin *= 0.5f;
        }
        d.yaw += d.spin * dt;
        ++i;
    }
}

static bool antourage_alive(const WireChain& c) { return wire_live_pins(c) != 0u; }
static bool antourage_alive(const ClothSheet& s) { return cloth_live_pins(s) != 0u; }

namespace {

std::uint32_t anchor_cell(const SubVoxelAnchor& a) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(a.cx), wrap_macro(a.cy), wrap_macro(a.cz)));
}

bool same_anchor(const SubVoxelAnchor& a, const SubVoxelAnchor& b) {
    return anchor_cell(a) == anchor_cell(b) && a.face == b.face &&
           a.subX == b.subX && a.subY == b.subY && a.subZ == b.subZ;
}

std::uint8_t& loose_of(AntourageBake& b, const AntourageEnd& e) {
    switch (e.kind) {
    case AntourageKind::Wire: return b.wires[e.index].loose;
    case AntourageKind::Cloth: return b.cloths[e.index].loose;
    case AntourageKind::Piece: break;
    }
    return b.instances[e.index].loose;
}

template <class T>
void index_pair(std::vector<AntourageEnd>& out, const std::vector<T>& rows,
                AntourageKind kind) {
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const T& r = rows[i];
        const std::uint32_t idx = static_cast<std::uint32_t>(i);
        if (same_anchor(r.a0, r.a1)) {
            out.push_back({anchor_cell(r.a0), idx, kind,
                           static_cast<std::uint8_t>(kLooseA0 | kLooseA1)});
            continue;
        }
        out.push_back({anchor_cell(r.a0), idx, kind, kLooseA0});
        out.push_back({anchor_cell(r.a1), idx, kind, kLooseA1});
    }
}

const SubVoxelAnchor& end_anchor(const AntourageBake& b, const AntourageEnd& e) {
    const bool first = (e.bits & kLooseA0) != 0;
    switch (e.kind) {
    case AntourageKind::Wire: return first ? b.wires[e.index].a0 : b.wires[e.index].a1;
    case AntourageKind::Cloth: return first ? b.cloths[e.index].a0 : b.cloths[e.index].a1;
    case AntourageKind::Piece: break;
    }
    return first ? b.instances[e.index].a0 : b.instances[e.index].a1;
}

static std::uint32_t atoms_of(float units) {
    return units > 1.0f ? static_cast<std::uint32_t>(std::ceil(units)) : 1u;
}

bool let_go(const World& w, AntourageBake& b, const AntourageEnd& e,
            ParticleBurstQueue* bursts, std::uint32_t seed,
            std::vector<DetachedPiece>* fell) {
    std::uint8_t& loose = loose_of(b, e);
    if ((loose & e.bits) == e.bits) return false;
    auto fall = [&](vec3 at) { return normalize(w.gravity().at(at)) * kBurstAim; };
    const std::uint32_t i = e.index;
    if (e.kind == AntourageKind::Wire) {
        WireChain& c = b.wires[i];
        const bool was = antourage_alive(c);
        loose |= e.bits;
        if (!was || antourage_alive(c)) return false;
        const vec3 mid = c.p[kWirePoints / 2];
        if (bursts != nullptr)
            push_broken(*bursts, c.matId, mid, fall(mid),
                        atoms_of(c.restLen * static_cast<float>(kWirePoints - 1) / kVoxelSize),
                        seed ^ i * 0x9E3779B9u);
        return true;
    }
    if (e.kind == AntourageKind::Cloth) {
        ClothSheet& s = b.cloths[i];
        const bool was = antourage_alive(s);
        loose |= e.bits;
        if (!was || antourage_alive(s)) return false;
        const vec3 mid = s.p[kClothPoints / 2];
        if (bursts != nullptr)
            push_broken(*bursts, s.matId, mid, fall(mid),
                        atoms_of(s.restX * static_cast<float>(kClothW - 1) * s.restY *
                                 static_cast<float>(kClothH - 1) / (kVoxelSize * kVoxelSize)),
                        seed ^ i * 0x9E3779B9u);
        return true;
    }
    AntourageInstance& it = b.instances[i];
    const bool was = antourage_alive(it);
    loose |= e.bits;
    if (!was) return false;
    if (bursts != nullptr)
        push_broken(*bursts, it.matId, it.pos, fall(it.pos),
                    atoms_of(it.scale.x * it.scale.y * it.scale.z /
                             (kVoxelSize * kVoxelSize * kVoxelSize)),
                    seed ^ i * 0x9E3779B9u);
    if (fell != nullptr) {
        const std::uint32_t h = hash_u32(seed ^ i * 0x27220A95u);
        DetachedPiece d{};
        d.pos = it.pos;
        d.scale = it.scale;
        d.vel = normalize(fall(it.pos)) * 0.6f;
        vec_add(d.vel, anchor_face_axis(it.a0.face),
                static_cast<float>(anchor_face_dir(it.a0.face)) * 0.45f);
        d.spin = (static_cast<float>(h & 255u) / 255.0f - 0.5f) * 2.4f;
        d.life = kAntourageFallSec;
        d.shape = it.shape;
        d.matId = it.matId;
        fell->push_back(d);
    }
    return true;
}

}

void antourage_index_anchors(const World& w, AntourageBake& b) {
    b.ends.clear();
    b.ends.reserve(2u * (b.instances.size() + b.wires.size() + b.cloths.size()));
    index_pair(b.ends, b.instances, AntourageKind::Piece);
    index_pair(b.ends, b.wires, AntourageKind::Wire);
    index_pair(b.ends, b.cloths, AntourageKind::Cloth);
    std::sort(b.ends.begin(), b.ends.end(),
              [](const AntourageEnd& x, const AntourageEnd& y) {
                  return x.cell < y.cell;
              });
    for (const AntourageEnd& e : b.ends)
        if (!anchor_alive(w, end_anchor(b, e))) loose_of(b, e) |= e.bits;
}

std::uint32_t antourage_anchor_step(const World& w, AntourageBake& b,
                                    std::uint32_t cell, ParticleBurstQueue* bursts,
                                    std::uint32_t seed,
                                    std::vector<DetachedPiece>* fell) {
    auto it = std::lower_bound(
        b.ends.begin(), b.ends.end(), cell,
        [](const AntourageEnd& e, std::uint32_t c) { return e.cell < c; });
    std::uint32_t dead = 0;
    for (; it != b.ends.end() && it->cell == cell; ++it) {
        if (anchor_alive(w, end_anchor(b, *it))) continue;
        if (let_go(w, b, *it, bursts, seed, fell)) ++dead;
    }
    return dead;
}

bool antourage_alive(const AntourageInstance& it) { return it.loose == 0; }

std::uint8_t wire_live_pins(const WireChain& c) {
    std::uint8_t m = c.pinMask;
    if ((c.loose & kLooseA0) != 0) m &= ~std::uint8_t{1u};
    if ((c.loose & kLooseA1) != 0)
        m &= static_cast<std::uint8_t>(~(1u << (kWirePoints - 1)));
    return m;
}

std::uint32_t cloth_live_pins(const ClothSheet& s) {
    std::uint32_t m = s.pinMask;
    constexpr std::uint32_t kLeft = (1u << (kClothW / 2)) - 1u;
    constexpr std::uint32_t kRight = ((1u << kClothW) - 1u) & ~kLeft;
    if ((s.loose & kLooseA0) != 0) m &= ~kLeft;
    if ((s.loose & kLooseA1) != 0) m &= ~kRight;
    return m;
}

}
