#include "game/economy.h"

#include <cstdint>

#include "game/equip.h"
#include "game/item_table.h"

namespace giga::game {

namespace {

Inventory* lookup_npc_inventory(void* user, std::uint32_t actorId) {
    NpcPool* pool = static_cast<NpcPool*>(user);
    if (pool == nullptr || !pool->alive(actorId)) return nullptr;
    return &pool->inventory(actorId);
}

std::uint64_t equipped_mask_of(const Registry* reg, Entity actor) {
    if (reg == nullptr || !reg->valid(actor)) return 0;
    const Equipped* eq = reg->try_get<Equipped>(actor);
    if (eq == nullptr) return 0;
    std::uint64_t mask = 0;
    if (eq->handL >= 0 && eq->handL < kInvSlots) mask |= 1ull << static_cast<std::uint32_t>(eq->handL);
    if (eq->handR >= 0 && eq->handR < kInvSlots) mask |= 1ull << static_cast<std::uint32_t>(eq->handR);
    if (eq->armor >= 0 && eq->armor < kInvSlots) mask |= 1ull << static_cast<std::uint32_t>(eq->armor);
    return mask;
}

} // namespace

std::int32_t teller_deposit_cash(Inventory& inv, std::int32_t& account) {
    std::int32_t moved = 0;
    for (ItemSlot& s : inv.slots) {
        if (s.count == 0 || !item_valid(s.item)) continue;
        const ItemDef& d = item_def(s.item);
        const std::int64_t worth =
            static_cast<std::int64_t>(d.value) * s.count * d.parPct / 100;
        if (worth <= 0) continue;
        if (worth > INT32_MAX - moved || account > INT32_MAX - worth) break;
        account += static_cast<std::int32_t>(worth);
        moved += static_cast<std::int32_t>(worth);
        s = ItemSlot{};
    }
    return moved;
}

std::int32_t teller_withdraw_cash(Inventory& inv, std::int32_t& account,
                                  std::int32_t amount) {
    const ItemId unit = money_unit();
    if (amount <= 0 || account <= 0 || unit == kInvalidItem) return 0;
    const std::int32_t face = item_def(unit).value;
    if (face <= 0) return 0;
    std::int32_t want = (amount < account ? amount : account) / face;
    std::int32_t landed = 0;
    while (want > 0) {
        const std::uint16_t chunk =
            static_cast<std::uint16_t>(want > 65535 ? 65535 : want);
        const std::uint16_t unplaced = inventory_give(inv, unit, chunk);
        landed += chunk - unplaced;
        want -= chunk;
        if (unplaced != 0) break;
    }
    account -= landed * face;
    return landed * face;
}

void record_floor(RunLedger& led, int floorZ) {
    const int a = floorZ < 0 ? -floorZ : floorZ;
    const int best = led.deepestFloor < 0 ? -led.deepestFloor : led.deepestFloor;
    if (a > best) {
        led.deepestFloor = floorZ;
        led.deepestBand = economy_band(floorZ);
    }
}

bool teller_request_push(TellerRequestQueue& q, const TellerRequest& req) {
    if (req.kind == TellerReqKind::None || req.kind >= TellerReqKind::Count ||
        req.npcId == kInvalidNpc)
        return false;
    if (q.count >= kTellerQueueCap) {
        ++q.dropped;
        return false;
    }
    q.items[q.count++] = req;
    return true;
}

std::uint32_t teller_drain_requests(TellerRequestQueue& q, NpcPool& pool,
                                    EventBus* bus, std::uint64_t tick,
                                    TellerOutcome* out, std::uint32_t outCap) {
    const std::uint32_t n = q.count < kTellerQueueCap ? q.count : static_cast<std::uint32_t>(kTellerQueueCap);
    for (std::uint32_t i = 0; i < n; ++i) {
        const TellerRequest& req = q.items[i];
        TellerOutcome res{};
        res.actor = req.actor;
        res.npcId = req.npcId;
        res.kind = req.kind;
        if (pool.alive(req.npcId)) {
            Inventory& inv = pool.inventory(req.npcId);
            std::int32_t& acc = pool.account(req.npcId);
            if (req.kind == TellerReqKind::DepositAll)
                res.moved = teller_deposit_cash(inv, acc);
            else if (req.kind == TellerReqKind::Withdraw)
                res.moved = teller_withdraw_cash(inv, acc, req.amount);
            res.accountAfter = acc;
            res.ok = res.moved > 0 ? 1u : 0u;
            if (res.moved > 0 && bus != nullptr) {
                bus->publish(EventType::ItemTransferred, req.npcId, kInvalidNpc,
                             static_cast<std::uint32_t>(res.moved), tick);
                deed_publish(*bus, kVerbTrade, req.actor, kDeedNotPerson, req.pos, tick);
            }
        }
        if (out != nullptr && i < outCap) out[i] = res;
    }
    q.count = 0;
    return n;
}

EconomyDrainCounts economy_drain_queues(CraftRequestQueue* craftQ,
                                        CraftingState* crafting,
                                        BarterRequestQueue* barterQ,
                                        TellerRequestQueue* tellerQ,
                                        NpcPool& pool, const Registry* reg,
                                        EventBus* bus, std::uint64_t tick,
                                        CraftOutcome* craftOut,
                                        std::uint32_t craftOutCap,
                                        BarterOutcome* barterOut,
                                        std::uint32_t barterOutCap,
                                        TellerOutcome* tellerOut,
                                        std::uint32_t tellerOutCap) {
    EconomyDrainCounts counts{};
    if (craftQ != nullptr && crafting != nullptr) {
        const std::uint32_t n =
            craftQ->count < kCraftQueueCap ? craftQ->count : static_cast<std::uint32_t>(kCraftQueueCap);
        for (std::uint32_t i = 0; i < n; ++i)
            if (craftQ->items[i].equippedMask == 0)
                craftQ->items[i].equippedMask = equipped_mask_of(reg, craftQ->items[i].actor);
        counts.craft = craft_queue_step(*craftQ, *crafting, &lookup_npc_inventory, &pool,
                                        bus, tick, craftOut, craftOutCap);
    }
    if (barterQ != nullptr)
        counts.barter = barter_queue_step(*barterQ, pool, reg, bus, tick, barterOut, barterOutCap);
    if (tellerQ != nullptr)
        counts.teller = teller_drain_requests(*tellerQ, pool, bus, tick, tellerOut, tellerOutCap);
    return counts;
}

} // namespace giga::game
