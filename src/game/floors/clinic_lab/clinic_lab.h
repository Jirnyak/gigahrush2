#pragma once

#if !defined(GIGA_FLOOR_SELF_clinic_lab) && !defined(GIGA_FLOOR_SEAM)
#error "clinic_lab.h: floor module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kClinic_labGravity = GravityRegime::NegZ;

inline constexpr int kClinic_labGroundCoord = 3;

inline constexpr FloorSpec kClinic_labRules{
    FloorKind::Clinic_lab, "ClinicLab", 44, {1, 2, 1, 5, 2}, 0.38f, 22, 60
};

inline constexpr std::uint32_t kClinic_labGenVersion = 1;

inline constexpr int kClinicLabGalleryZ = 9;
inline constexpr int kClinicLabSluiceZ = 13;
inline constexpr int kClinicLabRoofZ = 16;
inline constexpr int kClinicLabCapZ = 22;

struct ClinicCamera {
    int cx;
    int cy;
};

inline constexpr ClinicCamera kClinicCameras[4] = {
    {44, 44}, {83, 44}, {44, 83}, {92, 88},
};

inline constexpr int kClinicCameraHalf = 6;

inline constexpr int kClinicHallX0 = 28;
inline constexpr int kClinicHallX1 = 99;
inline constexpr int kClinicHallY0 = 28;
inline constexpr int kClinicHallY1 = 99;

struct ClinicRect {
    int x0, y0, x1, y1;
};

inline constexpr ClinicRect kClinicS1Safe{106, 60, 112, 66};

struct Doorway;
std::uint32_t clinic_lab_doorways(int number, std::uint32_t seed,
                                  std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t clinic_lab_rooms(int number, std::uint32_t seed, FloorRooms& out,
                               const FloorSpec* spec = nullptr);

int clinic_lab_breach_camera(int number, std::uint32_t seed);

ClinicRect clinic_lab_s2(int number, std::uint32_t seed);

void clinic_lab_declare_rules(World& world, int number, const FloorSpec& spec,
                              std::uint32_t seed);

void clinic_lab_apply_rules(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

void generate_clinic_lab_floor(World& world, int number, const FloorSpec& spec,
                               std::uint32_t seed);

std::uint32_t clinic_lab_place(const FloorPlaceCtx& ctx);

}
