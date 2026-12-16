#pragma once

#include <cstdint>
#include <type_traits>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/damage_channel.h"
#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/particles.h"
#include "world/gravity.h"
#include "world/macro_grid.h"

namespace giga {
class World;
}

namespace giga::game {

struct NoiseField;

struct Armour {
    std::int8_t resist[kDamageChannels] = {};
};

struct GodMode {};

// урон без живого автора (падение, газ, голод) — от мира, не от жертвы: иначе смерть — «убил себя»
inline constexpr Entity kWorldActor{entt::null};

struct Dead {
    Entity killer = kWorldActor;
    std::uint8_t channel = 0;
};

struct Corpse {
    std::uint32_t deathTick = 0;
    std::uint8_t mobKind = 0xFF;  // 0xFF for NPC record, or MobKind
    bool searched = false;
    vec3 bodyHalf{0.0f, 0.0f, 0.0f};
};
static_assert(std::is_trivially_copyable_v<Corpse>, "Corpse component must stay a pure POD struct");

// body_mass_kg взрослого 1.75 м: 22 · 1.75² = 67.4 кг
inline constexpr float kKnockbackRefMassKg = 67.4f;

// The best armour in an inventory, by total resistance across all channels, or
// kInvalidItem for none. Same `eq` strictness rule as equipped_melee.
ItemId equipped_armour(const Inventory& inv, const Equipped* eq = nullptr);

void sync_armour(Registry& reg, const NpcPool& pool, Entity e);

struct DamageResult {
    std::int16_t applied = 0;  // AFTER mitigation — the only number worth reporting
    std::int16_t blocked = 0;
    bool lethal = false;       // this hit took it to zero
    bool hit = false;          // false when the target holds no HP at all
};

inline constexpr std::uint8_t kDmgPremitigated = 1u;

struct StainSink {
    World* world = nullptr;
    std::vector<std::uint32_t>* dirty = nullptr;
};

struct Offence {
    Entity who = entt::null;
    vec3 from{0.0f, 0.0f, 0.0f};
    std::uint64_t tick = 0;
    NpcHandle whoHandle = kInvalidHandle;
    bool retaliatory = false;
};

inline constexpr std::uint64_t kNoTick = ~std::uint64_t{0};

DamageResult apply_damage(Registry& reg, NpcPool& pool, Entity target,
                          std::int16_t raw, DamageChannel ch, Entity source,
                          const MacroGrid* grid = nullptr,
                          ParticleBurstQueue* particles = nullptr,
                          const GravityField* gravity = nullptr,
                          std::uint8_t flags = 0u,
                          const StainSink* stain = nullptr,
                          std::uint64_t tick = kNoTick,
                          NoiseField* noise = nullptr);

std::int16_t apply_heal(Registry& reg, NpcPool& pool, Entity target, std::int16_t amount);

float armour_keep(const Registry& reg, Entity target, DamageChannel ch,
                  const NpcPool* pool = nullptr,
                  FormRole extraRole = FormRole::Count);

}
