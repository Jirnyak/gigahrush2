#include "sim/controller.h"

#include <cmath>

#include "core/math.h"
#include "ecs/components.h"
#include "sim/camera.h"

namespace giga {

namespace {
// vec3 is a plain {x,y,z} POD, so an axis index needs a selector. Local because
// nothing else needs it; `physics.cpp` has a read-only `axis_of` twin.
inline float& comp(vec3& v, int i) { return i == 0 ? v.x : (i == 1 ? v.y : v.z); }
} // namespace

void controller_step(Registry& reg, float dt, const GravityField* gravity) {
    auto view = reg.view<Transform, Velocity, Controller, CameraTag>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& vel = view.get<Velocity>(e);
        auto& ctl = view.get<Controller>(e);
        auto& cam = view.get<CameraTag>(e);

        int tanA = 0, tanB = 1;
        float upSign = 1.0f;
        vec3 up{0.0f, 0.0f, 1.0f};
        if (gravity) {
            GravityRegime r = gravity->regime;
            if (r == GravityRegime::Custom)
                r = regime_from_vector(gravity->at(tr.pos));
            const GravityFrame f = regime_frame(r);
            tanA = f.tanA;
            tanB = f.tanB;
            upSign = static_cast<float>(f.upSign);
            up = vec3{0.0f, 0.0f, 0.0f};
            comp(up, f.axis) = upSign;
        }

        float cy = std::cos(cam.yaw), sy = std::sin(cam.yaw);

        // right — из рыскания, не cross(fwd, up): базис не вырождается при взгляде вдоль тяжести
        vec3 fwd{0.0f, 0.0f, 0.0f};
        comp(fwd, tanA) = cy;
        comp(fwd, tanB) = sy;
        vec3 right{0.0f, 0.0f, 0.0f};
        comp(right, tanA) = sy * upSign;
        comp(right, tanB) = -cy * upSign;

        if (ctl.fly) fwd = camera_forward(cam.yaw, cam.pitch);

        // wishDir components: x=forward, y=right, z=up (each in [-1,1]).
        vec3 wish = fwd * ctl.wishDir.x + right * ctl.wishDir.y;
        if (ctl.fly) wish += up * ctl.wishDir.z;

        float len = length(wish);
        if (len > kWishMinLen) wish = wish * (1.0f / len);
        vec3 desired = wish * ctl.moveSpeed;

        if (ctl.fly) {
            // Direct control on all axes.
            vel.v = desired;
        } else {
            vel.v = desired + up * dot(vel.v, up);
            if (auto* c = reg.try_get<Climb>(e)) c->drive = length(desired);
        }
    }
    (void)dt;
}

} // namespace giga
