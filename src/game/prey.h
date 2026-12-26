#pragma once

#include <cstdint>

#include "core/math.h"
#include "core/row_law.h"
#include "ecs/registry.h"
#include "game/faction.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/pairs.h"

namespace giga::game {

struct FoeMasks {
    std::uint16_t of[kFactionCount] = {};
    std::int8_t rel[kFactionCount][kFactionCount] = {};
};
static_assert(kFactionCount <= 16, "строка маски — u16: бит на фракцию");

struct Struck {
    std::uint64_t tick = 0;
    vec3 from{0.0f, 0.0f, 0.0f};
};

struct PairEnd {
    Entity body = entt::null;
    NpcId rec = kInvalidNpc;
};

// книга этажа вмещает столько пар, сколько этаж вмещает записей и объектов
inline constexpr std::uint32_t kFloorPairBits = 20;

int relation_number(const Registry& reg, const NpcPool& pool, int faction, const PairEnd& self,
                    const PairEnd& other);

std::int32_t pair_owed(const Registry& reg, const NpcPool& pool, const PairEnd& self,
                       const PairEnd& other);

std::int32_t pair_give(Registry& reg, NpcPool& pool, const PairEnd& giver, const PairEnd& taker,
                       std::uint32_t value, std::uint64_t tick);

std::uint32_t pair_repay(Registry& reg, NpcPool& pool, const PairEnd& creditor,
                         const PairEnd& debtor, std::uint32_t value);

void pairs_embody(Registry& reg, NpcPool& pool, NpcId id, Entity body);

void pairs_fold(Registry& reg, NpcPool& pool, Entity body);

// на время записи мира долги этажа между записями ложатся в книгу башни; put = false — забрать их обратно
void pairs_lend(const Registry& reg, NpcPool& pool, bool put);

template <class Visit>
void pair_debtors(const Registry& reg, const NpcPool& pool, const PairEnd& self, Visit&& visit) {
    if (const PairBook* const floor = reg.ctx().find<PairBook>();
        floor != nullptr && self.body != entt::null)
        pairs_each(*floor, static_cast<std::uint32_t>(entt::to_integral(self.body)),
                   [&](const PairView& v) {
                       const Entity other = static_cast<Entity>(v.other);
                       const NpcRef* const ref =
                           reg.valid(other) ? reg.try_get<const NpcRef>(other) : nullptr;
                       if (v.owed > 0 && ref != nullptr && npc_ref_current(pool, *ref))
                           visit(ref->id, static_cast<std::uint32_t>(v.owed));
                   });
    if (pool.valid(self.rec))
        pairs_each(pool.pairs(), npc_handle(self.rec, pool.generation(self.rec)),
                   [&](const PairView& v) {
                       if (v.owed > 0) visit(npc_handle_id(v.other), static_cast<std::uint32_t>(v.owed));
                   });
}

}

GIGA_ROW(giga::game::Struck);
