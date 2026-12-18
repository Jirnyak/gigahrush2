#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "game/particles.h"
#include "world/anchor.h"

namespace giga {
class World;
class MacroGrid;
}

namespace giga::game {

inline constexpr std::uint8_t kLooseA0 = 1u;
inline constexpr std::uint8_t kLooseA1 = 2u;

inline constexpr int kWirePoints = 8;
struct WireChain {
    vec3 p[kWirePoints];       // rest pose, world units
    float restLen = 0.0f;      // segment rest length (uniform per chain)
    SubVoxelAnchor a0, a1;
    // бит i — точка i закреплена: 0x81 — оба конца (провод), 0x01 — только верх (полоса-занавеска)
    std::uint8_t pinMask = 0x81;
    std::uint8_t matId = 0;
    std::uint8_t loose = 0;
};

inline constexpr int kClothW = 8;
inline constexpr int kClothH = 4;
inline constexpr int kClothPoints = kClothW * kClothH; // 32 — one pin bit each
struct ClothSheet {
    vec3 p[kClothPoints];    // rest pose, world units, row-major from the top
    float restX = 0.0f;      // horizontal neighbour rest length
    float restY = 0.0f;      // vertical neighbour rest length
    SubVoxelAnchor a0, a1;
    // Bit i pins point i. Default: the whole top row hangs, the rest swings.
    std::uint32_t pinMask = 0xFFu;
    std::uint8_t matId = 0;
    std::uint8_t loose = 0;
};

struct AntourageInstance {
    vec3 pos;                     // world centre
    vec3 scale;                   // metres per axis (unit shapes span +-0.5)
    vec3 color{0.0f, 0.0f, 0.0f}; // 0,0,0 = material albedo
    float yaw = 0.0f;             // Z-axis yaw
    std::uint8_t shape = 0;
    std::uint8_t matId = 0;
    std::uint8_t loose = 0;
    SubVoxelAnchor a0, a1;
};

enum class AntourageKind : std::uint8_t { Piece, Wire, Cloth };

struct AntourageEnd {
    std::uint32_t cell = 0;
    std::uint32_t index = 0;
    AntourageKind kind = AntourageKind::Piece;
    std::uint8_t bits = 0;
};

struct AntourageBake {
    std::vector<AntourageInstance> instances;
    std::vector<WireChain> wires;
    std::vector<ClothSheet> cloths;
    std::vector<AntourageEnd> ends;
    std::uint32_t pipeCells = 0;   // cells the pipe walker traversed (stats)
};

// номера PropShape из render/prop_mesh.h: game не включает render/, совпадение держит рука
inline constexpr std::uint8_t kShapeBox = 0;
inline constexpr std::uint8_t kShapeCylinderX = 1;
inline constexpr std::uint8_t kShapeCylinderY = 2;
inline constexpr std::uint8_t kShapeCylinderZ = 3;

// Pipe mesh radius. Purely visual — antourage carries no collision.
inline constexpr float kPipeRadius = 0.30f;

void bake_antourage(const World& w, int number, unsigned seed,
                    AntourageBake& out);

void antourage_index_anchors(const World& w, AntourageBake& b);

bool antourage_alive(const AntourageInstance& it);
bool antourage_alive(const WireChain& c);
bool antourage_alive(const ClothSheet& s);

std::uint8_t wire_live_pins(const WireChain& c);
std::uint32_t cloth_live_pins(const ClothSheet& s);

inline constexpr float kAntourageFallSec = 8.0f;

struct FallClock {
    std::vector<float> left;

    // One piece, one frame. `held` is the live-grid answer ("something still
    // holds it"). Returns whether the piece is still simulated and drawn.
    bool step(std::size_t i, bool held, float dt) {
        if (left.size() <= i) left.resize(i + 1, -1.0f);
        if (held) {                      // still hanging: no clock at all
            left[i] = -1.0f;
            return true;
        }
        if (left[i] == 0.0f) return false;   // spent, and stays spent
        if (left[i] < 0.0f) {            // severed THIS frame: start falling
            left[i] = kAntourageFallSec;
            return true;
        }
        left[i] -= dt;
        if (left[i] > 0.0f) return true;
        left[i] = 0.0f;
        return false;
    }
    void clear() { left.clear(); }
};

struct DetachedPiece {
    vec3 pos;
    vec3 vel;
    vec3 scale;             // metres per axis, as on AntourageInstance
    float yaw = 0.0f;       // current spin about the up axis
    float spin = 0.0f;      // rad/s, scrubbed by every contact
    float life = 0.0f;      // seconds left; <= 0 is gone
    std::uint8_t shape = 0;
    std::uint8_t matId = 0;
};

void antourage_detach_step(const World& w, std::vector<DetachedPiece>& pieces,
                           float dt);

std::uint32_t antourage_anchor_step(const World& w, AntourageBake& b,
                                    std::uint32_t cell, ParticleBurstQueue* bursts,
                                    std::uint32_t seed,
                                    std::vector<DetachedPiece>* fell);

} // namespace giga::game
