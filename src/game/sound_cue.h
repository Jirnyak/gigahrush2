#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "world/level_stack.h"

namespace giga::game {

struct NoiseField;

// раз в тик ДО всех act_start тика: иначе звук на конце окна теряется, когда окно тут же открывают заново
void sound_cue_step(Registry& reg, LayerId layer, std::uint64_t tick,
                    NoiseField& noise);

}
