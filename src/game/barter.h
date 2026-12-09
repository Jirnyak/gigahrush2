#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "game/deed.h"
#include "game/equip.h"
#include "game/faction.h"
#include "game/inventory.h"
#include "game/item_table.h"
#include "game/npc_pool.h"

namespace giga::game {

struct BarterTerms {
    std::uint16_t chargeMultE3 = 1150;
    std::uint16_t payMultE3 = 850;
};

BarterTerms barter_terms_for(Faction who);
BarterTerms barter_terms_adjusted(Faction who, std::int16_t affinity,
                                  std::uint16_t demandE3 = 1000);

enum class BarterSide : std::uint8_t { Own = 0, Their, Count };

struct BarterLine {
    ItemId item = kInvalidItem;
    std::uint16_t n = 0;
};

struct BarterOffer {
    BarterLine line[static_cast<std::size_t>(BarterSide::Count)][kInvSlots]{};
};

std::uint16_t barter_cap(const Inventory& inv, const Equipped* eq, int slot);

// строка весов помнит предмет, а не только клетку: клетку могли перезанять, пока окно открыто — тогда на весах ноль
std::uint16_t barter_offered(const BarterOffer& o, BarterSide side, const Inventory& inv,
                             const Equipped* eq, int slot);

std::uint16_t barter_offer_step(BarterOffer& o, BarterSide side, const Inventory& inv,
                                const Equipped* eq, int slot, std::int32_t delta);

struct BarterPreview {
    std::int64_t takeCost = 0;
    std::int64_t givePay = 0;
    std::int64_t cash = 0;
    bool covered = false;
    bool anyMarked = false;
    bool ok = false;
    std::int64_t creditUsed = 0;
};

BarterPreview barter_preview(const Inventory& own, const Equipped* ownEq,
                             const Inventory& their, const Equipped* theirEq,
                             const BarterOffer& offer, const BarterTerms& terms,
                             std::int64_t credit = 0);

BarterPreview barter_commit(Inventory& own, const Equipped* ownEq,
                            Inventory& their, const Equipped* theirEq,
                            const BarterOffer& offer, const BarterTerms& terms,
                            std::int64_t credit = 0);

struct BarterRequest {
    BarterOffer offer{};
    std::int64_t credit = 0;
    vec3 pos{};
    Entity actor = entt::null;
    Entity partner = entt::null;
    NpcId ownId = kInvalidNpc;
    NpcId theirId = kInvalidNpc;
    BarterTerms terms{};
    std::uint16_t demandE3 = 1000;
    std::uint8_t useCustomTerms = 0;
    std::uint8_t pad_ = 0;
};
static_assert(std::is_trivially_copyable_v<BarterRequest>);

inline constexpr std::size_t kBarterQueueCap = 8;

struct BarterRequestQueue {
    BarterRequest items[kBarterQueueCap]{};
    std::uint32_t count = 0;
    std::uint32_t dropped = 0;
};
static_assert(std::is_trivially_copyable_v<BarterRequestQueue>);

struct BarterOutcome {
    BarterPreview preview{};
    Entity actor = entt::null;
    Entity partner = entt::null;
    NpcId ownId = kInvalidNpc;
    NpcId theirId = kInvalidNpc;
    std::uint8_t validActors = 0;
    std::uint8_t pad_[3]{};
};
static_assert(std::is_trivially_copyable_v<BarterOutcome>);

bool barter_request_push(BarterRequestQueue& q, const BarterRequest& req);

std::uint32_t barter_queue_step(BarterRequestQueue& q, NpcPool& pool,
                                const Registry* reg, EventBus* bus,
                                std::uint64_t tick,
                                BarterOutcome* out = nullptr,
                                std::uint32_t outCap = 0);

} // namespace giga::game
