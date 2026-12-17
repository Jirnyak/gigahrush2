#pragma once

#include <cstdint>

#include "core/math.h"

namespace giga {

class MacroGrid;
template <class T>
class SubField;



enum class RaySees : std::uint8_t { Solid, Matter };

struct SubRayHit {
    float t = 0.0f;             // параметр контакта вдоль [a,b], 0..1
    int cx = 0, cy = 0, cz = 0; // макро-клетка попадания (обёрнута)
    int sx = 0, sy = 0, sz = 0; // субвоксель в клетке, 0..kSubDim-1
    int axis = -1;              // ось грани входа: 0=x 1=y 2=z; -1 = старт в тверди
    float sign = 0.0f;          // нормаль грани входа = sign по axis (против хода)
    bool pinned = false;
};
bool sub_march(const MacroGrid& grid, const vec3& a, const vec3& b,
               SubRayHit& out, RaySees sees = RaySees::Solid);

int sub_thickness_cells(const MacroGrid& grid, const vec3& a, const vec3& b);

float sight_transmittance(const MacroGrid& grid,
                          const SubField<std::uint16_t>* subMat,
                          const vec3& a, const vec3& b);

} // namespace giga
