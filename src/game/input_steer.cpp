#include "game/input_steer.h"

#include "core/math.h"
#include "ecs/components.h"
#include "game/body_const.h"
#include "game/guide.h"
#include "sim/camera.h"
#include "sim/controller.h"

namespace giga::game {

std::uint32_t input_steer_step(Registry& reg, LayerId layer, const GravityField* gravity,
                               std::uint64_t tick) {
    const GravityFrame gf = steer_frame_of(gravity);
    std::uint32_t claimed = 0;
    auto view = reg.view<const Controller, const Transform>();
    for (auto e : view) {
        const Controller& ctl = view.get<const Controller>(e);
        if (ctl.fly || view.get<const Transform>(e).layer != layer) continue;
        const vec3 wish = camera_forward(ctl.yaw, 0.0f, gf) * ctl.wishDir.x +
                          camera_right(ctl.yaw, gf) * ctl.wishDir.y;
        Target t = length(wish) > kWishMinLen
                       ? target_dir(wish, ctl.run ? kRunSpeedMps : kWalkSpeedMps)
                       : target_hold();
        t.drop = kDropAny;
        if (steer_claim(reg, e, tick, SteerRank::Walk, t)) ++claimed;
    }
    return claimed;
}

}
