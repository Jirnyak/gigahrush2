#include "sim/controller.h"

#include <cmath>

#include "core/math.h"
#include "ecs/components.h"
#include "sim/camera.h"

namespace giga {

void controller_step(Registry& reg, float dt, const GravityField* gravity) {
    auto view = reg.view<Transform, Velocity, Controller, CameraTag>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& vel = view.get<Velocity>(e);
        auto& ctl = view.get<Controller>(e);
        auto& cam = view.get<CameraTag>(e);

        GravityRegime r = GravityRegime::NegZ;
        if (gravity != nullptr) {
            r = gravity->regime;
            if (r == GravityRegime::Custom)
                r = regime_from_vector(gravity->at(tr.pos));
        }
        const GravityFrame f = regime_frame(r);
        const vec3 up = regime_up(r);
        const vec3 right = camera_right(cam.yaw, f);
        const vec3 fwd = camera_forward(cam.yaw, ctl.fly ? cam.pitch : 0.0f, f);

        // wishDir components: x=forward, y=right, z=up (each in [-1,1]).
        vec3 wish = fwd * ctl.wishDir.x + right * ctl.wishDir.y;
        if (ctl.fly) wish += up * ctl.wishDir.z;

        const float len = length(wish);
        if (len > kWishMinLen) wish = wish * (1.0f / len);
        const vec3 desired = wish * ctl.moveSpeed;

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
