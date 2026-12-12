#include "sim/controller.h"

#include <cmath>

#include "core/math.h"
#include "ecs/components.h"
#include "sim/camera.h"

namespace giga {

void controller_step(Registry& reg, float dt, const GravityField* gravity) {
    auto view = reg.view<Transform, Velocity, Controller>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& vel = view.get<Velocity>(e);
        auto& ctl = view.get<Controller>(e);
        if (!ctl.fly) continue;

        GravityRegime r = GravityRegime::NegZ;
        if (gravity != nullptr) {
            r = gravity->regime;
            if (r == GravityRegime::Custom)
                r = regime_from_vector(gravity->at(tr.pos));
        }
        const GravityFrame f = regime_frame(r);
        const vec3 up = regime_up(r);
        const vec3 right = camera_right(ctl.yaw, f);
        const vec3 fwd = camera_forward(ctl.yaw, ctl.pitch, f);

        vec3 wish = fwd * ctl.wishDir.x + right * ctl.wishDir.y + up * ctl.wishDir.z;
        const float len = length(wish);
        if (len > kWishMinLen) wish = wish * (1.0f / len);
        vel.v = wish * ctl.moveSpeed;
    }
    (void)dt;
}

} // namespace giga
