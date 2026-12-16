#pragma once

#include "ecs/registry.h"
#include "game/condition_body.h"
#include "game/condition_table.h"
#include "game/inventory.h"

namespace giga::game {

class Chronicle;
struct FactionRelations;

struct CondView {
    BodyView body;
    const Chronicle* chron = nullptr;
    const FactionRelations* rel = nullptr;
};

struct CondCtx {
    const CondView* view = nullptr;
    Entity self = entt::null;
    Entity partner = entt::null;
    ItemId item = kInvalidItem;
    std::int32_t amount = 0;
    // этаж контекста — читается атомом ChronicleFloor (сирена-навес, Б27);
    // читатели без этажа оставляют 0: ни одна их строка атом не называет
    std::int16_t floor = 0;
};

bool cond_ask(const CondCtx& ctx, const CondAtom& a, std::int32_t& out);

bool cond_eval(const CondCtx& ctx, CondId id);

}
