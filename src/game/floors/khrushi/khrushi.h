#pragma once

#if !defined(GIGA_FLOOR_SELF_khrushi) && !defined(GIGA_FLOOR_SEAM)
#error "khrushi.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/floor_window.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr int kKhrushiFloorNumber = 6;

inline constexpr GravityRegime kKhrushiGravity = GravityRegime::NegZ;

inline constexpr int kKhrushiGroundCoord = 3;

inline constexpr FloorSpec kKhrushiRules{
    FloorKind::Khrushi, "Khrushi", 380, {7, 1, 1, 0, 1}, 0.10f, 1, 90,
    {{PropId::ElectricalShield, 7, kNoLight, InteractId::ElectricalShield},
     {PropId::Terminal, 4, LightId::Terminal, InteractId::Terminal},
     {PropId::Terminal, 1, LightId::Terminal, InteractId::CashDesk}},
    {{PropId::Workbench, 2, kNoLight, InteractId::Workbench},
     {PropId::Lathe, 1, kNoLight, InteractId::Lathe}},
    {{PropId::FloodLamp, 1, LightId::FloodLamp, kNoInteract},
     {PropId::BareBulb, 1, LightId::BareBulb, kNoInteract}},
    {{ContainerKind::PublicBox, 30}, {ContainerKind::RoomStash, 55},
     {ContainerKind::Safe, 15}},
};

// поднимать рукой при правке выхода генератора или каркаса: иначе снимок ляжет на чужую геометрию
inline constexpr std::uint32_t kKhrushiGenVersion = 3;

// The street slab cell (one FULL cell of concrete, both faces real surfaces —
// the top is the street, the bottom is the "sky" of the wrapped torus).
inline constexpr int kKhrushiSlabZ = 2;

// The module's LAWS, before any geometry: gravity frame + sub-material
// registry. Runs on every floor entry, generated or restored. Idempotent.
void khrushi_declare_rules(World& world, int number, const FloorSpec& spec,
                           unsigned seed);

// The module's rules ON TOP of finished geometry (generated or restored).
// Deterministic in (seed, number).
void khrushi_apply_rules(World& world, int number, const FloorSpec& spec,
                         unsigned seed);

void generate_khrushi_floor(World& world, int number, const FloorSpec& spec,
                            unsigned seed);

struct Doorway;
std::uint32_t khrushi_doorways(int number, unsigned seed,
                               std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t khrushi_rooms(int number, unsigned seed, FloorRooms& out,
                            const FloorSpec* spec = nullptr);

struct KhrushiPole {
    std::uint8_t x, y;  // kerb cell of the pole
    std::int8_t dx, dy; // unit step towards the road (the hook direction)
};

// Pole height in sub-voxels (5 m): the hook arm is its top sub-layer, so the
// lamp seeder and the wire hook both derive the hook cell from THIS.
inline constexpr int kKhrushiPoleTopH = 20;

// A подъезд: the facade cell holding the entrance opening, and the outward
// step into the courtyard. One per section, emitted in building order.
struct KhrushiEntrance {
    std::uint8_t x, y;
    std::int8_t dx, dy;
};

// Deterministic replay of the plan's entrance list (same law as the poles:
// one source, no local copies).
std::uint32_t khrushi_entrances(unsigned seed, int number,
                                std::vector<KhrushiEntrance>& out);

// Deterministic in (seed, number) like the geometry. Returns count appended.
std::uint32_t khrushi_poles(unsigned seed, int number,
                            std::vector<KhrushiPole>& out);

struct KhrushiRoof {
    std::uint8_t x0, y0;   // min-corner клетки футпринта
    std::uint8_t lenX, lenY; // размеры футпринта в клетках
    std::uint8_t z;        // ходовая клетка над плитой
};
std::uint32_t khrushi_roofs(unsigned seed, int number,
                            std::vector<KhrushiRoof>& out);

struct AntourageBake;
void khrushi_bake_antourage(const World& world, int number, unsigned seed,
                            AntourageBake& out);

std::uint32_t khrushi_place(const FloorPlaceCtx& ctx);

} // namespace giga::game
