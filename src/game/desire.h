#pragma once

#include <cstdint>
#include <vector>

#include "core/tick.h"
#include "ecs/registry.h"
#include "game/inventory.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "game/object_ref.h"
#include "game/quest_table.h"

namespace giga::game {

class EventBus;
struct CondView;

struct Desire {
    std::uint64_t since = 0;
    NpcHandle customer = kInvalidHandle;
    NpcHandle executor = kInvalidHandle;
    ObjectRef target{};
    std::uint16_t amount = 0;
    QuestId quest = kNoQuest;
    std::uint8_t pad_ = 0;
    std::uint32_t debt = 0;
};
static_assert(sizeof(Desire) == 32);

// у заказчика одно желание за раз — строк не больше, чем записей пула
inline constexpr std::uint32_t kDesireCap = kNpcPoolSize;

// исполненное (amount 0) лежит окно предупреждения нужды — время утолить принесённым; раньше — ферма опыта
inline constexpr std::uint64_t kDesireRestTicks =
    static_cast<std::uint64_t>(kNeedWarnLeadSec) * static_cast<std::uint64_t>(kSimHz);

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
    Done,
    Owed,
    Resting,
    NotGiven,
};

struct DesireTalk {
    DesireOutcome outcome = DesireOutcome::Silent;
    Urgent need = Urgent::None;
    ItemId target = kInvalidItem;
    std::uint16_t amount = 0;
    std::uint16_t xp = 0;
    std::uint32_t debt = 0;
};

struct DesireCtx {
    const CondView* cond = nullptr;
    Registry* reg = nullptr;
    NpcPool* pool = nullptr;
    Desires* desires = nullptr;
    EventBus* bus = nullptr;
    Entity executor = entt::null;
    NpcId customer = kInvalidNpc;
    std::uint64_t tick = 0;
};

struct DesireSweepReport {
    std::uint32_t customerDead = 0;
    std::uint32_t executorDead = 0;
    std::uint32_t targetInvalid = 0;
    std::uint32_t restExpired = 0;
    std::uint32_t alive = 0;
};

DesireTalk desire_talk(const DesireCtx& c);

bool desire_marked(const DesireCtx& c);

DesireSweepReport desire_sweep(Desires& t, const NpcPool& pool, std::uint64_t tick);

DesireSweepReport desire_on_death(Desires& t, const NpcPool& pool, NpcHandle fallen,
                                  std::uint64_t tick);

std::int64_t desire_debt(const Desires& t, NpcHandle customer, NpcHandle executor);

void desire_settle(Desires& t, NpcHandle customer, NpcHandle executor, std::int64_t paid);

}
