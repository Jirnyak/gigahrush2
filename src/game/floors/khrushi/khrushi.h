#pragma once

#if !defined(GIGA_FLOOR_SELF_khrushi) && !defined(GIGA_FLOOR_SEAM)
#error "khrushi.h: floor module header included outside its folder and registration seam"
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

inline constexpr GravityRegime kKhrushiGravity = GravityRegime::NegZ;

inline constexpr int kKhrushiGroundCoord = 3;

inline constexpr FloorSpec kKhrushiRules{
    FloorKind::Khrushi, "Khrushi", 380, {7, 1, 1, 0, 1}, 0.10f, 1, 90
};

inline constexpr std::uint32_t kKhrushiGenVersion = 16;

inline constexpr int kKhrushiSlabZ = 2;

void khrushi_declare_rules(World& world, int number, const FloorSpec& spec,
                           std::uint32_t seed);

void khrushi_apply_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void generate_khrushi_floor(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

struct Doorway;
std::uint32_t khrushi_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t khrushi_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec = nullptr);

struct KhrushiPole {
    std::uint8_t x, y;
    std::int8_t dx, dy;
};

inline constexpr int kKhrushiPoleTopH = 20;

struct KhrushiEntrance {
    std::uint8_t x, y;
    std::int8_t dx, dy;
};

std::uint32_t khrushi_entrances(std::uint32_t seed, int number,
                                std::vector<KhrushiEntrance>& out);

std::uint32_t khrushi_poles(std::uint32_t seed, int number,
                            std::vector<KhrushiPole>& out);

struct KhrushiRoof {
    std::uint8_t x0, y0;
    std::uint8_t lenX, lenY;
    std::uint8_t z;
};
std::uint32_t khrushi_roofs(std::uint32_t seed, int number,
                            std::vector<KhrushiRoof>& out);

struct KhrushiSecretBox {
    std::uint8_t x0, y0;
    std::uint8_t z;
};
std::uint32_t khrushi_secrets(std::uint32_t seed, int number,
                              std::vector<KhrushiSecretBox>& out);

struct KhrushiBridgeSpot {
    std::uint8_t x, y, z;
};
std::uint32_t khrushi_bridges(std::uint32_t seed, int number,
                              std::vector<KhrushiBridgeSpot>& out);

struct AntourageBake;
void khrushi_bake_antourage(const World& world, int number, std::uint32_t seed,
                            AntourageBake& out);

std::uint32_t khrushi_place(const FloorPlaceCtx& ctx);

}
