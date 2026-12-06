#include "sim/controller.h"

#include <cmath>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "sim/camera.h"
#include "world/types.h"

namespace giga {

namespace {

inline bool finite_vec3(vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline vec3 safe_wish_dir(vec3 w) {
    return vec3{std::isfinite(w.x) ? w.x : 0.0f,
                std::isfinite(w.y) ? w.y : 0.0f,
                std::isfinite(w.z) ? w.z : 0.0f};
}

} // namespace

void controller_step(Registry& reg, float dt, const GravityField* gravity) {
    if (!(dt > 0.0f) || !std::isfinite(dt)) return;
    auto view = reg.view<Transform, Velocity, Controller, CameraTag>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& vel = view.get<Velocity>(e);
        auto& ctl = view.get<Controller>(e);
        auto& cam = view.get<CameraTag>(e);

        GravityRegime r = GravityRegime::NegZ;
        if (gravity != nullptr) {
            r = gravity->regime;
            if (r == GravityRegime::Custom) {
                const vec3 samplePos = finite_vec3(tr.pos)
                    ? wrap_pos(tr.pos, kWorldExtent)
                    : vec3{0.0f, 0.0f, 0.0f};
                r = regime_from_vector(gravity->at(samplePos));
            }
        }
        const GravityFrame f = regime_frame(r);
        const vec3 up = regime_up(r);
        const vec3 right = camera_right(cam.yaw, f);
        const vec3 fwd = camera_forward(cam.yaw, ctl.fly ? cam.pitch : 0.0f, f);

        // wishDir components: x=forward, y=right, z=up (each in [-1,1]).
        const vec3 wdir = safe_wish_dir(ctl.wishDir);
        vec3 wish = fwd * wdir.x + right * wdir.y;
        if (ctl.fly) wish += up * wdir.z;

        const float maxAbs = std::fmax(
            std::fabs(wish.x), std::fmax(std::fabs(wish.y), std::fabs(wish.z)));
        if (maxAbs > 1e6f && std::isfinite(maxAbs))
            wish = wish * (1.0f / maxAbs);
        const float len = length(wish);
        if (len > kWishMinLen && std::isfinite(len))
            wish = wish * (1.0f / len);
        else
            wish = vec3{0.0f, 0.0f, 0.0f};

        const float speed =
            (std::isfinite(ctl.moveSpeed) && ctl.moveSpeed > 0.0f)
                ? ctl.moveSpeed
                : 0.0f;
        vec3 desired = wish * speed;
        if (!finite_vec3(desired)) desired = vec3{0.0f, 0.0f, 0.0f};

        if (ctl.fly) {
            // Direct control on all axes.
            vel.v = desired;
        } else {
            const vec3 prev =
                finite_vec3(vel.v) ? vel.v : vec3{0.0f, 0.0f, 0.0f};
            vel.v = desired + up * dot(prev, up);
            if (auto* c = reg.try_get<Climb>(e)) c->drive = length(desired);
        }
    }
}

} // namespace giga
