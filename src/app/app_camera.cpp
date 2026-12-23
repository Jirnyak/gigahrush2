#include "app/app_camera.h"

#include "ecs/components.h"
#include "game/body_pose.h"

namespace giga::app {

void camera_place(CameraSeat& cam, const Registry& reg, Entity pilot) {
    if (pilot != cam.pilot && reg.valid(pilot)) {
        cam.pilot = pilot;
        cam.to = pilot;
        cam.node = game::body_sense_node(reg, pilot);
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
