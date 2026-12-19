#pragma once
#include <cmath>
#include <cstdint>

#include "core/math.h"

namespace giga {

enum class GravityRegime : std::uint8_t {
    NegX, PosX, NegY, PosY, NegZ, PosZ,
    Zero,   // no gravity: every air cell is valid ground, agents fly
    Custom, // mixed/regional: consumers must fall back to the vector field
};

struct CellStep {
    int x = 0, y = 0, z = 0;
};
constexpr CellStep regime_down(GravityRegime r) {
    switch (r) {
    case GravityRegime::NegX: return {-1, 0, 0};
    case GravityRegime::PosX: return {1, 0, 0};
    case GravityRegime::NegY: return {0, -1, 0};
    case GravityRegime::PosY: return {0, 1, 0};
    case GravityRegime::NegZ: return {0, 0, -1};
    case GravityRegime::PosZ: return {0, 0, 1};
    default:                  return {0, 0, 0};
    }
}

struct GravityFrame {
    int axis = 2;            // 0 = X, 1 = Y, 2 = Z — the axis gravity runs on
    int upSign = 1;          // +1 when "up" is +axis (-Z pull => up is +Z)
    int tanA = 0, tanB = 1;  // the other two axes, ascending
    bool pull = true;        // does gravity actually pull along it?
};

constexpr GravityFrame axis_frame(int axis, int upSign, bool pull) {
    GravityFrame f{};
    f.axis = axis;
    f.upSign = upSign;
    f.tanA = axis == 0 ? 1 : 0;
    f.tanB = axis == 2 ? 1 : 2;
    f.pull = pull;
    return f;
}

constexpr GravityFrame regime_frame(GravityRegime r) {
    const CellStep d = regime_down(r);
    if (d.x != 0) return axis_frame(0, d.x < 0 ? 1 : -1, true);
    if (d.y != 0) return axis_frame(1, d.y < 0 ? 1 : -1, true);
    if (d.z != 0) return axis_frame(2, d.z < 0 ? 1 : -1, true);
    return axis_frame(2, 1, false);
}

static_assert(
    [] {
        for (int i = 0; i <= static_cast<int>(GravityRegime::Custom); ++i) {
            const GravityRegime r = static_cast<GravityRegime>(i);
            const CellStep d = regime_down(r);
            const GravityFrame f = regime_frame(r);
            const int c[3] = {d.x, d.y, d.z};
            const int n = (c[0] != 0 ? 1 : 0) + (c[1] != 0 ? 1 : 0) + (c[2] != 0 ? 1 : 0);
            if (r == GravityRegime::Zero || r == GravityRegime::Custom) {
                if (n != 0 || f.pull) return false;
                continue;
            }
            if (f.axis < 0 || f.axis > 2 || f.tanA < 0 || f.tanA > 2 || f.tanB < 0 ||
                f.tanB > 2 || f.axis == f.tanA || f.axis == f.tanB || f.tanA == f.tanB)
                return false;
            if (n != 1 || c[f.axis] * c[f.axis] != 1 || !f.pull) return false;
            if (f.upSign != -c[f.axis]) return false;
            if (i != 2 * f.axis + (c[f.axis] > 0 ? 1 : 0)) return false;
        }
        return true;
    }(),
    "directional regime: one unit axis Neg/Pos by name, pulls, up opposite down, "
    "tangents complete the axes; Zero and Custom: no down, no pull");

inline vec3 regime_up(GravityRegime r) {
    const GravityFrame f = regime_frame(r);
    vec3 u{0.0f, 0.0f, 0.0f};
    if (f.axis == 0) u.x = static_cast<float>(f.upSign);
    else if (f.axis == 1) u.y = static_cast<float>(f.upSign);
    else u.z = static_cast<float>(f.upSign);
    return u;
}

inline constexpr int kMaxGravityFrames = 6;

inline GravityRegime regime_from_vector(vec3 g) {
    if (!std::isfinite(g.x) || !std::isfinite(g.y) || !std::isfinite(g.z))
        return GravityRegime::Zero;
    const float ax = g.x < 0 ? -g.x : g.x;
    const float ay = g.y < 0 ? -g.y : g.y;
    const float az = g.z < 0 ? -g.z : g.z;
    if (ax < 1e-4f && ay < 1e-4f && az < 1e-4f) return GravityRegime::Zero;
    if (ax >= ay && ax >= az)
        return g.x < 0 ? GravityRegime::NegX : GravityRegime::PosX;
    if (ay >= az) return g.y < 0 ? GravityRegime::NegY : GravityRegime::PosY;
    return g.z < 0 ? GravityRegime::NegZ : GravityRegime::PosZ;
}

struct GravityField {
    vec3 global{0.0f, 0.0f, -9.81f};

    GravityRegime effective_regime() const {
        return regime == GravityRegime::Custom ? regime_from_vector(global)
                                               : regime;
    }

    vec3 up_vector() const { return regime_up(effective_regime()); }

    GravityRegime regime = GravityRegime::NegZ;

    vec3 at(vec3) const { return global; }
};

inline GravityFrame steer_frame_of(const GravityField* g) {
    const GravityRegime r =
        g != nullptr ? g->effective_regime() : GravityRegime::NegZ;
    return regime_frame(r);
}

// Под Zero кадров шесть: бюджет на кадр потребитель делит на их число, а не умножает вшестеро
inline int gravity_frames(const GravityField& g, GravityFrame* out) {
    if (!out) return 0;
    const GravityRegime r = g.effective_regime();
    if (r != GravityRegime::Zero) {
        out[0] = regime_frame(r);
        return 1;
    }
    for (int i = 0; i < kMaxGravityFrames; ++i)
        out[i] = axis_frame(i / 2, (i & 1) ? -1 : 1, false);
    return kMaxGravityFrames;
}

} // namespace giga
