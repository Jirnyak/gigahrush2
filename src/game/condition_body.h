#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/condition_table.h"
#include "game/inventory.h"
#include "game/npc_ref.h"

namespace giga {
class LevelStack;
}

namespace giga::game {

struct LightVisBake;
struct LampTable;
struct EffectMask;

struct BodyView {
    const Registry* reg = nullptr;
    const NpcPool* pool = nullptr;
    const std::uint64_t* tick = nullptr;
    const std::uint32_t* liveLayer = nullptr;
    const LevelStack* stack = nullptr;
    const LightVisBake* lightVis = nullptr;
    const LampTable* lamps = nullptr;
};

struct CondWho {
    Entity body = entt::null;
    NpcHandle rec = kInvalidHandle;
};

inline bool cond_subject(const BodyView& v, const CondWho& who, NpcId& rec) {
    rec = kInvalidNpc;
    if (v.reg == nullptr || v.pool == nullptr) return false;
    if (who.body == entt::null) {
        if (!v.pool->handle_valid(who.rec)) return false;
        rec = npc_handle_id(who.rec);
        return true;
    }
    if (!v.reg->valid(who.body)) return false;
    const NpcRef* ref = v.reg->try_get<const NpcRef>(who.body);
    if (ref != nullptr && npc_ref_current(*v.pool, *ref)) rec = ref->id;
    return true;
}

bool body_answer(const BodyView& v, const CondAtom& a, const CondWho& who, ItemId ctxItem,
                 std::int32_t& out);

// строка условия у тела или записи без собеседника и без предмета; генератор пускает сюда только ярус тел
bool cond_holds_body(const BodyView& v, CondId cond, const CondWho& self);

const BodyView* body_view_of(const Registry& reg);

void body_held(const Registry& reg, const BodyView* view, Entity e, std::uint64_t tick,
               EffectMask& held);

}
