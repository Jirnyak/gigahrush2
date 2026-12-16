#pragma once

#if !defined(GIGA_FLOOR_SELF_cryo_vault) && !defined(GIGA_FLOOR_SEAM)
#error "cryo_vault.h: floor module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kCryo_vaultGravity = GravityRegime::NegZ;

inline constexpr int kCryo_vaultGroundCoord = 3;

inline constexpr FloorSpec kCryo_vaultRules{
    FloorKind::Cryo_vault, "CryoVault", 30, {1, 2, 1, 4, 2}, 0.45f, 25, 55
};

inline constexpr std::uint32_t kCryo_vaultGenVersion = 1;

inline constexpr int kCryoVaultWalkZ = 9;
inline constexpr int kCryoVaultWalkTopZ = 10;
inline constexpr int kCryoVaultCapZ = 12;

struct CryoHall {
    int x0;
    int y0;
    int x1;
    int y1;
};

inline constexpr int kCryoHallHalf = 6;

inline constexpr CryoHall kCryoHalls[3] = {
    {14, 14, 26, 26},
    {101, 14, 113, 26},
    {14, 101, 26, 113},
};

inline constexpr int kCryoHallCx0 = 52;
inline constexpr int kCryoHallCx1 = 75;
inline constexpr int kCryoHallCy0 = 52;
inline constexpr int kCryoHallCy1 = 75;

inline constexpr CryoHall kCryoS1Stash{60, 20, 66, 26};
inline constexpr CryoHall kCryoS2Cell{108, 108, 118, 118};

struct Doorway;
std::uint32_t cryo_vault_doorways(int number, std::uint32_t seed,
                                  std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t cryo_vault_rooms(int number, std::uint32_t seed, FloorRooms& out,
                               const FloorSpec* spec = nullptr);

int cryo_vault_blocked_hall(int number, std::uint32_t seed);

CryoHall cryo_vault_s3_box(int number, std::uint32_t seed, int index);

void cryo_vault_declare_rules(World& world, int number, const FloorSpec& spec,
                              std::uint32_t seed);

void cryo_vault_apply_rules(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

void generate_cryo_vault_floor(World& world, int number, const FloorSpec& spec,
                               std::uint32_t seed);

std::uint32_t cryo_vault_place(const FloorPlaceCtx& ctx);

}
