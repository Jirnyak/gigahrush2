#pragma once

#include "ecs/registry.h"
#include "sim/camera.h"

namespace giga::app {

void camera_place(CameraSeat& cam, const Registry& reg, Entity pilot);
// Центр кадра — центр конуса тела только отсюда
bool camera_on_sight(const CameraSeat& cam, const Registry& reg, Entity body);

}
