#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/condition_table.h"
#include "game/inventory.h"

namespace giga {
class LevelStack;
}

namespace giga::game {

class NpcPool;
struct LightVisBake;
struct LampTable;
struct EffectMask;

struct BodyView {
    const Registry* reg = nullptr;
    const NpcPool* pool = nullptr;
    const std::uint64_t* tick = nullptr;
    const std::uint32_t* liveLayer = nullptr;
    const std::uint8_t* samosborPhase = nullptr;
    const LevelStack* stack = nullptr;
    const LightVisBake* lightVis = nullptr;
    const LampTable* lamps = nullptr;
};

bool body_answer(const BodyView& v, const CondAtom& a, Entity who, ItemId ctxItem,
                 std::int32_t& out);

// строка условия у тела без собеседника и без предмета; генератор пускает сюда только ярус тел
bool cond_holds_body(const BodyView& v, CondId cond, Entity self);

const BodyView* body_view_of(const Registry& reg);

void body_held(const Registry& reg, const BodyView* view, Entity e, std::uint64_t tick,
               EffectMask& held);

}
