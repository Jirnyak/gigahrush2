#pragma once

#include <array>
#include <cstdint>

#include "core/math.h"
#include "core/row_law.h"
#include "ecs/registry.h"
#include "game/faction.h"
#include "game/npc_pool.h"

namespace giga::game {

struct FoeMasks {
    std::uint16_t of[kFactionCount] = {};
    std::int8_t rel[kFactionCount][kFactionCount] = {};
};
static_assert(kFactionCount <= 16, "строка маски — u16: бит на фракцию");

// цель места — номер тела этажа, а не записи: у твари записи нет
struct BodyRelations {
    std::array<Relationship, kRelSlots> rel{};
    std::uint64_t hitTick = 0;
    vec3 hitFrom{0.0f, 0.0f, 0.0f};
};

struct PairEnd {
    Entity body = entt::null;
    NpcId rec = kInvalidNpc;
};

int relation_number(const Registry& reg, const NpcPool& pool, int faction, const PairEnd& self,
                    const PairEnd& other);

void pair_harm(Registry& reg, Entity victim, Entity doer, const vec3& from, std::uint32_t price,
               std::uint64_t tick);

std::uint32_t pair_repay(Registry& reg, NpcPool& pool, const PairEnd& creditor,
                         const PairEnd& debtor, std::uint32_t value);

}

GIGA_ROW(giga::game::BodyRelations);
