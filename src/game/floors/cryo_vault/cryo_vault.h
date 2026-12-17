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
    FloorKind::Cryo_vault, "CryoVault", 36, {1, 3, 1, 4, 2}, 0.45f, 24, 58
};

inline constexpr std::uint32_t kCryo_vaultGenVersion = 7;

inline constexpr int kCryoAtriumCx = 48;
inline constexpr int kCryoAtriumCy = 48;
inline constexpr int kCryoPlantCx = 112;
inline constexpr int kCryoPlantCy = 112;
inline constexpr int kCryoTier1WalkZ = 3;
inline constexpr int kCryoTier2WalkZ = 9;
inline constexpr int kCryoTier3WalkZ = 15;
inline constexpr int kCryoCapLoZ = 19;
inline constexpr int kCryoCapHiZ = 21;

struct CryoRect {
    int x0;
    int y0;
    int x1;
    int y1;
};

inline constexpr CryoRect kCryoAtrium{30, 30, 66, 66};
inline constexpr CryoRect kCryoBshuDeck{45, 45, 51, 51};

inline constexpr CryoRect kCryoTanks[4] = {
    {39, 39, 42, 42},
    {54, 39, 57, 42},
    {39, 54, 42, 57},
    {54, 54, 57, 57},
};

inline constexpr CryoRect kCryoWings[4] = {
    {42, 24, 54, 28},
    {42, 68, 54, 72},
    {24, 42, 28, 54},
    {68, 42, 72, 54},
};

inline constexpr CryoRect kCryoDeepHalls[2] = {
    {104, 40, 120, 56},
    {40, 104, 56, 120},
};

inline constexpr CryoRect kCryoPlantRooms[4] = {
    {100, 100, 109, 109},
    {115, 100, 124, 109},
    {100, 115, 109, 124},
    {115, 115, 124, 124},
};

inline constexpr CryoRect kCryoS1Stash{34, 24, 40, 28};
inline constexpr CryoRect kCryoS1Bypass{19, 25, 33, 26};
inline constexpr CryoRect kCryoWestGallery{19, 58, 29, 59};
inline constexpr CryoRect kCryoEastGallery{67, 58, 77, 59};
inline constexpr CryoRect kCryoS2Vault{101, 61, 107, 65};

inline constexpr CryoRect kCryoS3Cabinets[3] = {
    {31, 111, 33, 113},
    {111, 31, 113, 33},
    {63, 111, 65, 113},
};

void cryo_vault_declare_rules(World& world, int number, const FloorSpec& spec,
                              std::uint32_t seed);

void cryo_vault_apply_rules(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

void generate_cryo_vault_floor(World& world, int number, const FloorSpec& spec,
                               std::uint32_t seed);

struct Doorway;
std::uint32_t cryo_vault_doorways(int number, std::uint32_t seed,
                                  std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t cryo_vault_rooms(int number, std::uint32_t seed, FloorRooms& out,
                               const FloorSpec* spec = nullptr);

std::uint32_t cryo_vault_place(const FloorPlaceCtx& ctx);

}
