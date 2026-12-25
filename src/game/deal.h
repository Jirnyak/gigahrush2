#pragma once

#include <cstdint>
#include <utility>

#include "ecs/registry.h"
#include "game/deed.h"
#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_charge.h"
#include "game/object_ref.h"
#include "world/level_stack.h"

namespace giga::game {

class EventBus;
class NpcPool;
struct NoiseField;

struct DealCtx {
    Registry& reg;
    NpcPool& pool;
    EventBus& bus;
    NoiseField* noise = nullptr;
    LayerId layer = kInvalidLayer;
    std::uint64_t tick = 0;
    // надбавка просящего: ложится раз, когда названное число отдано целиком
    std::uint32_t bonus = 0;
};

// false — влито в стопку цели, true — ячейки поменялись местами; from и to различны и в сумке
inline bool cell_shift(Inventory& bag, Equipped* eq, std::uint8_t from, std::uint8_t to) {
    ItemSlot& a = bag.slots[from];
    ItemSlot& b = bag.slots[to];
    const bool swapped = b.count == 0 || stack_pour(a, b) == 0;
    if (swapped) std::swap(a, b);
    if (eq != nullptr && (swapped || a.count == 0)) equip_follow(*eq, from, to, swapped);
    return swapped;
}

// Досягаемость и замок судит зовущий: замок — строка условия, она ступенью выше тел
DeedRefusal deal(const DealCtx& ctx, Entity e, const Deed& deed);

}
