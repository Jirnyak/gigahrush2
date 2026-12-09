#include "sim/controller.h"

#include "core/math.h"
#include "ecs/components.h"
#include "sim/camera.h"

namespace giga {

namespace {

inline vec3 frame_up_vec(const GravityFrame& f) {
    vec3 u{0.0f, 0.0f, 0.0f};
    if (f.axis == 0) u.x = static_cast<float>(f.upSign);
    else if (f.axis == 1) u.y = static_cast<float>(f.upSign);
    else u.z = static_cast<float>(f.upSign);
    return u;
}

} // namespace

vec3 controller_wish_velocity(const Controller& ctl, const GravityFrame& frame) {
    const vec3 up = frame_up_vec(frame);
    const vec3 right = camera_right(ctl.yaw, frame);
    const vec3 fwd = camera_forward(ctl.yaw, ctl.fly ? ctl.pitch : 0.0f, frame);

    vec3 wish = fwd * ctl.wishDir.x + right * ctl.wishDir.y;
    if (ctl.fly) wish += up * ctl.wishDir.z;

    const float len = length(wish);
    if (len <= kWishMinLen) return vec3{0.0f, 0.0f, 0.0f};
    return wish * (ctl.moveSpeed / len);
}

void apply_controller_velocity(Velocity& vel, const Controller& ctl,
                               const GravityFrame& frame, Climb* climb) {
    const vec3 desired = controller_wish_velocity(ctl, frame);
    if (ctl.fly) {
        vel.v = desired;
        if (climb != nullptr) climb->drive = 0.0f;
        return;
    }
    const vec3 up = frame_up_vec(frame);
    vel.v = desired + up * dot(vel.v, up);
    if (climb != nullptr) climb->drive = length(desired);
}

void controller_step(Registry& reg, float dt, const GravityField* gravity) {
    auto view = reg.view<Transform, Velocity, Controller>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& vel = view.get<Velocity>(e);
        auto& ctl = view.get<Controller>(e);

        GravityRegime r = GravityRegime::NegZ;
        if (gravity != nullptr) {
            r = gravity->regime;
            if (r == GravityRegime::Custom)
                r = regime_from_vector(gravity->at(tr.pos));
        }
        const GravityFrame f = regime_frame(r);
        apply_controller_velocity(vel, ctl, f, reg.try_get<Climb>(e));
    }
    (void)dt;
}

} // namespace giga
