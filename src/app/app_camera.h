#pragma once

#include "ecs/registry.h"
#include "sim/camera.h"

namespace giga::app {

void camera_place(CameraSeat& cam, const Registry& reg, Entity pilot);

}
