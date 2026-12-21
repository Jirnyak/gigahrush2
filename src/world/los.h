#pragma once

#include <cstdint>

#include "core/math.h"

namespace giga {

class MacroGrid;
template <class T>
class SubField;



enum class RaySees : std::uint8_t { Solid, Strike };

struct SubRayHit {
    // параметр контакта вдоль [a,b], 0..1
    float t = 0.0f;
    // макро-клетка попадания (обёрнута)
    int cx = 0, cy = 0, cz = 0;
    // субвоксель в клетке, 0..kSubDim-1
    int sx = 0, sy = 0, sz = 0;
    // ось грани входа: 0=x 1=y 2=z; -1 = старт в тверди
    int axis = -1;
    // нормаль грани входа = sign по axis (против хода)
    float sign = 0.0f;
    bool pinned = false;
    bool struck = false;
};
bool sub_march(const MacroGrid& grid, const vec3& a, const vec3& b,
               SubRayHit& out, RaySees sees = RaySees::Solid);

float sight_transmittance(const MacroGrid& grid,
                          const SubField<std::uint16_t>* subMat,
                          const vec3& a, const vec3& b);

}
