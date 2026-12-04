#pragma once

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/inventory.h"
#include "game/npc_pool.h"
#include "game/object_ref.h"
#include "game/quest_table.h"

namespace giga::game {

class EventBus;

struct Desire {
    std::uint64_t issued = 0;
    NpcHandle customer = kInvalidHandle;
    NpcHandle executor = kInvalidHandle;
    ObjectRef target{};
    std::uint16_t amount = 0;
    QuestId quest = kNoQuest;
    std::uint8_t pad_ = 0;
};
static_assert(sizeof(Desire) == 32);

// у заказчика одно желание за раз — строк не больше, чем записей пула
inline constexpr std::uint32_t kDesireCap = kNpcPoolSize;

struct Desires {
    std::vector<Desire> rows;
};

enum class Urgent : std::uint8_t {
    None = 0,
    Wounded,
    Thirsty,
    Hungry,
    NoAmmo,
    Broken,
};

struct NeedAsk {
    Urgent need = Urgent::None;
    ItemId target = kInvalidItem;
    std::uint16_t amount = 0;
};

NeedAsk desire_need(const NpcPool& pool, NpcId id, std::uint32_t seed);

enum class DesireOutcome : std::uint8_t {
    Silent,
    NoNeed,
    Asked,
    Waiting,
    Busy,
    Done,
    NotGiven,
};

struct DesireTalk {
    DesireOutcome outcome = DesireOutcome::Silent;
    Urgent need = Urgent::None;
    ItemId target = kInvalidItem;
    std::uint16_t amount = 0;
    std::uint16_t xp = 0;
};

struct DesireCtx {
    Registry* reg = nullptr;
    NpcPool* pool = nullptr;
    Desires* desires = nullptr;
    EventBus* bus = nullptr;
    Entity executor = entt::null;
    NpcId customer = kInvalidNpc;
    std::uint64_t tick = 0;
};

DesireTalk desire_talk(const DesireCtx& c);

bool desire_marked(const DesireCtx& c);

void desire_sweep(Desires& t, const NpcPool& pool);

}
