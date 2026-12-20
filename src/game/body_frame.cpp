#include "game/body_frame.h"

namespace giga::game {

float eye_lift_of_height(float heightM) {
    return heightM * 0.43f;
}

vec3 body_eye(const vec3& pos, const vec3& half, const GravityFrame& gf) {
    const float h = 2.0f * (gf.axis == 0 ? half.x : gf.axis == 1 ? half.y : half.z);
    const float lift = static_cast<float>(gf.upSign) * eye_lift_of_height(h);
    vec3 eye = pos;
    if (gf.axis == 0) eye.x += lift;
    else if (gf.axis == 1) eye.y += lift;
    else eye.z += lift;
    return eye;
}

}
