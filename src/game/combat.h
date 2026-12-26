#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/mob_table.h"
#include "game/action.h"
#include "game/charge.h"
#include "game/damage.h"
#include "game/damage_channel.h"
#include "game/event_bus.h"
#include "game/light_table.h"
#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_table.h"
#include "game/land.h"
#include "game/noise.h"
#include "game/particles.h"
#include "game/ranged_table.h"
#include "game/npc_pool.h"
#include "core/wrap.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "game/blast.h"
#include "game/death.h"
#include "game/medium_harm.h"
#include "game/projectile.h"

namespace giga {
struct CarveScratch;
struct CarveResult;
template <typename T>
class SubField;
}

namespace giga::game {

enum class PropId : std::uint16_t;
struct CarveProposalQueue;

struct GunHand {
    ItemId weapon = kInvalidItem;
};

struct PlayerRanged {
    // [0] = ЛКМ, [1] = ПКМ
    GunHand hand[2];
};

// тик полем: команда чужого тика не исполняется — вселённое тело не наследует зажатый спуск
struct HandTrigger {
    std::uint32_t tick = 0;
    std::uint8_t sockets = 0;
    std::uint8_t held = 0;
};

inline void hand_trigger(Registry& reg, Entity e, std::uint64_t tick,
                         std::uint8_t sockets) {
    if (!reg.valid(e)) return;
    const auto t = static_cast<std::uint32_t>(tick);
    const HandTrigger* old = reg.try_get<HandTrigger>(e);
    const std::uint8_t held =
        (old != nullptr && old->tick + 1u == t) ? old->sockets : 0u;
    reg.emplace_or_replace<HandTrigger>(e, HandTrigger{t, sockets, held});
}

inline bool hand_triggered(const Registry& reg, Entity e, std::uint64_t tick,
                           int socket) {
    if (!reg.valid(e) || socket < 0 || socket >= 8) return false;
    const HandTrigger* t = reg.try_get<const HandTrigger>(e);
    return t != nullptr && t->tick == static_cast<std::uint32_t>(tick) &&
           (t->sockets & (1u << socket)) != 0;
}

void hand_switch_step(Registry& reg, const NpcPool& pool, std::uint64_t tick);

void equip_forget_step(Registry& reg, const NpcPool& pool);

void mob_attack_step(Registry& reg, const MacroGrid& grid, LayerId layer, std::uint64_t tick,
                     const GravityField* gravity);

inline constexpr int kBagSocket = 2;

void throw_step(Registry& reg, NpcPool& pool, LayerId layer, std::uint64_t tick,
                const GravityField* gravity);

void ranged_step(Registry& reg, NpcPool& pool, const MacroGrid& grid, LayerId layer,
                 std::uint64_t tick, NoiseField* noise);

// чем бьёт гнездо тела: служащее оружие в руке, без него — сам бьющий сегмент числами строки вида
struct Blow {
    ActionId act = kNoMobAct;
    float speedMps = 0.0f;
    float reach = 0.0f;
    std::uint32_t paceMs = 0;
    int cell = -1;
};
Blow body_blow(const MobDef& row, int socket, const Inventory* inv, const Equipped* eq);

struct SwingRecord {
    Entity self = entt::null;
    Entity target = entt::null;
    ItemId item = kInvalidItem;
    std::int16_t dmg = 0;
    bool right = false;
    bool lethal = false;
};

struct SwingLog {
    SwingRecord rec[32];
    std::uint32_t count = 0;
    std::uint32_t dropped = 0;
};

void swing_step(Registry& reg, NpcPool& pool, EventBus* bus, LayerId layer, std::uint64_t tick,
                const MacroGrid* grid, CarveProposalQueue* carves, ParticleBurstQueue* particles,
                const GravityField* gravity, World* world, SwingLog* log, NoiseField* noise,
                std::vector<std::uint32_t>* dirtyCells);

}
