#pragma once

#include <cstdint>
#include <type_traits>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/condition_table.h"
#include "game/inventory.h"
#include "game/verb_table.h"

namespace giga::game {

class EventBus;
class NpcPool;
struct ItemInstances;

enum class ItemOpKind : std::uint8_t {
    Grant = 0,
    Transform,
    Recharge,
    Count
};

enum class ItemOpFail : std::uint8_t {
    None = 0,
    BadSpec,
    NoActor,
    ConditionFailed,
    MissingSource,
    MissingReagent,
    AlreadyFull,
    NoChargeCap,
    NoSpace,
    InstanceCap,
    Count
};

struct ItemOpSpec {
    ItemOpKind kind = ItemOpKind::Grant;
    CondId cond = kNoCond;
    VerbId verb = kVerbCraft;
    std::uint8_t pad_ = 0;
    ItemId sourceItem = kInvalidItem;
    ItemId targetItem = kInvalidItem;
    std::uint16_t count = 1;
    std::uint16_t chargeDelta = 0;
    std::uint16_t xp = 0;
    std::uint16_t pad2_ = 0;
};
static_assert(std::is_trivially_copyable_v<ItemOpSpec>);

struct ItemOpResult {
    ItemOpFail fail = ItemOpFail::None;
    std::uint8_t pad_[3] = {};
    ItemId produced = kInvalidItem;
    std::uint16_t quantity = 0;
    std::uint16_t chargeAfter = 0;

    constexpr bool ok() const { return fail == ItemOpFail::None; }
};
static_assert(std::is_trivially_copyable_v<ItemOpResult>);

struct ItemOpCtx {
    Registry* reg = nullptr;
    NpcPool* pool = nullptr;
    ItemInstances* instances = nullptr;
    EventBus* bus = nullptr;
    Entity actor = entt::null;
    vec3 pos{};
    std::uint64_t tick = 0;
};

ItemOpFail item_op_can_apply(const ItemOpCtx& ctx, const ItemOpSpec& spec);

ItemOpResult item_op_grant(const ItemOpCtx& ctx, ItemId sourceItem, ItemId targetItem,
                           std::uint16_t count, CondId cond = kNoCond,
                           std::uint16_t xp = 0, VerbId verb = kVerbCraft);

ItemOpResult item_op_transform(const ItemOpCtx& ctx, ItemId sourceItem, ItemId targetItem,
                               CondId cond = kNoCond, std::uint16_t xp = 0,
                               VerbId verb = kVerbCraft);

ItemOpResult item_op_recharge(const ItemOpCtx& ctx, ItemId targetItem, ItemId reagentItem,
                              std::uint16_t reagentCount, std::uint16_t chargeDelta,
                              CondId cond = kNoCond, std::uint16_t xp = 0,
                              VerbId verb = kVerbCraft);

ItemOpResult item_op_execute(const ItemOpCtx& ctx, const ItemOpSpec& spec);

} // namespace giga::game
