#pragma once

#if !defined(GIGA_FLOOR_SELF_hub_zero) && !defined(GIGA_FLOOR_SEAM)
#error "hub_zero.h: floor module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kHub_zeroGravity = GravityRegime::NegZ;
inline constexpr int kHub_zeroGroundCoord = 3;
inline constexpr std::uint32_t kHub_zeroGenVersion = 4u;

inline constexpr int kHzSlabZ = 2;
inline constexpr int kHzTierCount = 4;
inline constexpr int kHzTierSlabZ[kHzTierCount] = {2, 5, 8, 11};
inline constexpr int kHzTierWalkZ[kHzTierCount] = {3, 6, 9, 12};
inline constexpr int kHzQSpan = 24;

inline constexpr int hz_qx(int qi) { return 20 + qi * 32; }
inline constexpr int hz_qy(int qj) { return 20 + qj * 32; }

struct HzRect {
    int x0;
    int y0;
    int x1;
    int y1;
};

struct HzDoorDef {
    int x;
    int y;
    int z;
    std::uint8_t axis;
};

struct HzQuarterDef {
    int qi;
    int qj;
    int tiers;
    std::uint8_t district;
};

inline constexpr std::uint8_t kHzDistTransfer = 0u;
inline constexpr std::uint8_t kHzDistPublic = 1u;
inline constexpr std::uint8_t kHzDistResidential = 2u;
inline constexpr std::uint8_t kHzDistTechnical = 3u;
inline constexpr std::uint8_t kHzDistAbandoned = 4u;

inline constexpr HzQuarterDef kHzQuarters[16] = {
    {0, 0, 4, kHzDistTransfer},
    {1, 0, 4, kHzDistTransfer},
    {2, 0, 4, kHzDistPublic},
    {3, 0, 4, kHzDistResidential},
    {0, 1, 4, kHzDistResidential},
    {1, 1, 4, kHzDistResidential},
    {2, 1, 4, kHzDistPublic},
    {3, 1, 3, kHzDistResidential},
    {0, 2, 3, kHzDistTechnical},
    {1, 2, 3, kHzDistTechnical},
    {2, 2, 3, kHzDistAbandoned},
    {3, 2, 3, kHzDistAbandoned},
    {0, 3, 3, kHzDistTechnical},
    {1, 3, 2, kHzDistAbandoned},
    {2, 3, 3, kHzDistAbandoned},
    {3, 3, 3, kHzDistAbandoned},
};

inline constexpr HzRect kHzOlgaMed{20, 20, 29, 28};
inline constexpr HzRect kHzReception{20, 28, 29, 36};
inline constexpr HzRect kHzPlayerRoom{52, 37, 58, 43};
inline constexpr HzRect kHzCantina{85, 21, 105, 34};
inline constexpr HzRect kHzRyumochnaya{85, 35, 95, 43};
inline constexpr HzRect kHzBloknetHall{96, 35, 106, 43};
inline constexpr HzRect kHzBarterShop{85, 53, 94, 62};
inline constexpr HzRect kHzCommandant{95, 53, 106, 62};
inline constexpr HzRect kHzYakovRoom{65, 65, 75, 75};
inline constexpr HzRect kHzWorkshop{21, 85, 33, 96};
inline constexpr HzRect kHzPublicBaths{34, 85, 42, 96};
inline constexpr HzRect kHzBoilerHall{53, 85, 71, 100};
inline constexpr HzRect kHzBoilerPit{56, 88, 68, 97};
inline constexpr HzRect kHzSwitchboard{53, 101, 74, 106};
inline constexpr HzRect kHzDampTrench{56, 120, 68, 126};

void hub_zero_declare_rules(World& world, int number, std::uint32_t seed);
void hub_zero_apply_rules(World& world, int number, std::uint32_t seed);
void generate_hub_zero_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t hub_zero_doorways(int number, std::uint32_t seed,
                                std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t hub_zero_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t hub_zero_room_boxes(std::vector<RoomBox>& out);

std::uint32_t hub_zero_place(const FloorPlaceCtx& ctx);

std::uint32_t hub_zero_points(const World& world, int number, std::uint32_t seed,
                              SpawnPoints& out);

}
