#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "game/barter.h"
#include "game/craft.h"
#include "game/deed.h"
#include "game/item_table.h"
#include "game/npc_pool.h"

namespace giga::game {

struct RunLedger {
    std::int32_t deepestFloor = 0; // подписанный: подвал [-127, +127] — та половина, что важна
    std::uint8_t deepestBand = 0;
};
static_assert(sizeof(RunLedger) == 8,
              "RunLedger — глубина рана, сейв пинит его размер; рост — руками "
              "вместе с kSaveVersion в той же правке");
static_assert(alignof(RunLedger) == 4);

void record_floor(RunLedger& led, int floorZ);

std::int32_t teller_deposit_cash(Inventory& inv, std::int32_t& account);

std::int32_t teller_withdraw_cash(Inventory& inv, std::int32_t& account,
                                  std::int32_t amount);

enum class TellerReqKind : std::uint8_t {
    None = 0,
    DepositAll,
    Withdraw,
    Count
};

struct TellerRequest {
    vec3 pos{};
    Entity actor = entt::null;
    NpcId npcId = kInvalidNpc;
    std::int32_t amount = 0;
    TellerReqKind kind = TellerReqKind::None;
    std::uint8_t pad_[3]{};
};
static_assert(sizeof(TellerRequest) == 28);
static_assert(std::is_trivially_copyable_v<TellerRequest>);

inline constexpr std::size_t kTellerQueueCap = 16;

struct TellerRequestQueue {
    TellerRequest items[kTellerQueueCap]{};
    std::uint32_t count = 0;
    std::uint32_t dropped = 0;
};
static_assert(std::is_trivially_copyable_v<TellerRequestQueue>);

struct TellerOutcome {
    Entity actor = entt::null;
    NpcId npcId = kInvalidNpc;
    std::int32_t moved = 0;
    std::int32_t accountAfter = 0;
    TellerReqKind kind = TellerReqKind::None;
    std::uint8_t ok = 0;
    std::uint8_t pad_[2]{};
};
static_assert(std::is_trivially_copyable_v<TellerOutcome>);

bool teller_request_push(TellerRequestQueue& q, const TellerRequest& req);

std::uint32_t teller_drain_requests(TellerRequestQueue& q, NpcPool& pool,
                                    EventBus* bus, std::uint64_t tick,
                                    TellerOutcome* out = nullptr,
                                    std::uint32_t outCap = 0);

struct EconomyDrainCounts {
    std::uint32_t craft = 0;
    std::uint32_t barter = 0;
    std::uint32_t teller = 0;
};

EconomyDrainCounts economy_drain_queues(CraftRequestQueue* craftQ,
                                        CraftingState* crafting,
                                        BarterRequestQueue* barterQ,
                                        TellerRequestQueue* tellerQ,
                                        NpcPool& pool, const Registry* reg,
                                        EventBus* bus, std::uint64_t tick,
                                        CraftOutcome* craftOut = nullptr,
                                        std::uint32_t craftOutCap = 0,
                                        BarterOutcome* barterOut = nullptr,
                                        std::uint32_t barterOutCap = 0,
                                        TellerOutcome* tellerOut = nullptr,
                                        std::uint32_t tellerOutCap = 0);

} // namespace giga::game
