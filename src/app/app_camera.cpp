#include "app/app_camera.h"

#include "ecs/components.h"
#include "game/body_pose.h"

namespace giga::app {

static std::uint8_t sight_node(const Registry& reg, Entity body) {
    const game::BodyPlan* plan = reg.try_get<const game::BodyPlan>(body);
    const std::uint8_t seg = plan != nullptr
                                 ? game::form_organ_seg(plan->form, game::FormOrgan::Eye, 0)
                                 : game::kNoSeg;
    return seg != game::kNoSeg ? seg : std::uint8_t{0};
}

bool camera_on_sight(const CameraSeat& cam, const Registry& reg, Entity body) {
    return cam.to == body && reg.valid(body) && cam.node == sight_node(reg, body);
}

void camera_place(CameraSeat& cam, const Registry& reg, Entity pilot) {
    if (pilot != cam.pilot && reg.valid(pilot)) {
        cam.pilot = pilot;
        cam.to = pilot;
        cam.node = sight_node(reg, pilot);
        cam.local = Frame{};
    }
    if (cam.node == 0u || !reg.valid(cam.to) || reg.all_of<BodyParts>(cam.to)) return;
    // Тело умерло, и часть, на которой сидит камера, стала своим телом: по узлу её больше не найти
    for (auto [e, seg, rb] : reg.view<const game::BodySegment, const RigidBody>().each()) {
        if (seg.seg != cam.node || chain_top(e, rb) != cam.to) continue;
        cam.to = e;
        cam.node = 0;
        return;
    }
}

}
