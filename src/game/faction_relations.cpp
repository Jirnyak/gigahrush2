#include "game/faction_relations.h"

#include <vector>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/ai.h"
#include "game/equip.h"
#include "game/guide.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/hunt.h"
#include "game/weapon_table.h"
#include "game/noise.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr std::uint8_t C = static_cast<std::uint8_t>(Faction::Citizens);
[[maybe_unused]] constexpr std::uint8_t L = static_cast<std::uint8_t>(Faction::Liquidators);
[[maybe_unused]] constexpr std::uint8_t K = static_cast<std::uint8_t>(Faction::Cultists);
[[maybe_unused]] constexpr std::uint8_t S = static_cast<std::uint8_t>(Faction::Scientists);
[[maybe_unused]] constexpr std::uint8_t W = static_cast<std::uint8_t>(Faction::Wild);
[[maybe_unused]] constexpr std::uint8_t P = kFactionOwn;

std::int8_t clamp8(int v) {
    if (v > 127) v = 127;
    if (v < -128) v = -128;
    return static_cast<std::int8_t>(v);
}

#include "core/rng.h"
constexpr float kFeudSpeed = kRunSpeedMps;

} // namespace

const FactionRelations kBaseFactionMatrix = {{
    /* Cit    */ 100,  50,   0,  50, -50,  50,
    /* Liq    */  50, 100, -50,  50, -50,  25,
    /* Cul    */   0, -50, 100, -20, -50,   0,
    /* Sci    */  50,  50, -20, 100, -50,  25,
    /* Wild   */ -50, -50, -50, -50, 100, -50,
    /* Own    */  50,  25,   0,  25, -50, 100,
}};

// Monsters vs each faction. Cultists at +50 are the one society monsters leave
// alone — fiction, not balance. Everyone else is squarely hostile.
std::int8_t FactionRelations::add_mutual(std::uint8_t a, std::uint8_t b, int delta) {
    if (a >= kRelFactionCount || b >= kRelFactionCount) return 0;
    const std::int8_t nv = clamp8(at(a, b) + delta);
    at(a, b) = nv;
    at(b, a) = nv;   // symmetric by construction; there are no one-sided grudges
    return nv;
}

void FactionRelations::reset() { *this = kBaseFactionMatrix; }

std::uint8_t rel_row(const NpcPool& pool, NpcId id) {
    // const_cast: NpcPool's accessors are non-const by design (it is an SoA table
    // meant to be written through), but this is genuinely a read.
    NpcPool& p = const_cast<NpcPool&>(pool);
    if (!p.valid(id)) return C;
    // Строка — номер фракции записи, у игрока тоже («Свои», Ш3): флаг
    // `is_player` о вражде ничего не говорит.
    const std::uint16_t f = p.faction(id);
    return static_cast<std::uint8_t>(f % kFactionCount);
}

bool bodies_hostile(const FactionRelations& rel, const NpcPool& pool, NpcId a,
                    NpcId b) {
    if (a == b) return false;
    // без проверки rel_row сложил бы висячий id в строку жильцов
    if (!pool.valid(a) || !pool.valid(b)) return false;
    return rel.hostile(rel_row(pool, a), rel_row(pool, b));
}

bool npc_seeks_fight(std::uint32_t bodyId, std::uint64_t tick) {
    const std::uint64_t phase =
        static_cast<std::uint64_t>(giga::hash_u32(bodyId ^ 0x7c3ad19fu)) % kFeudEpochTicks;
    const std::uint32_t epoch =
        static_cast<std::uint32_t>((tick + phase) / kFeudEpochTicks);
    const std::uint32_t h = giga::hash_u32((bodyId * 0x9e3779b9u) ^ giga::hash_u32(epoch));
    return h % kFeudShare == 0u;
}

FactionFoe nearest_faction_foe(const Registry& reg, const NpcPool& pool,
                               const FactionRelations& rel, LayerId layer,
                               Entity self, NpcId selfId, const vec3& from,
                               float radius, const CellBins* bins8m) {
    FactionFoe best;
    float bestD2 = radius * radius;

    auto consider = [&](Entity e) {
        if (e == self) return;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) return;
        // Dead и Corpse мертвы (у трупа pool.alive==false, а NpcRef остаётся):
        // иначе живые убегают от трупов или бьют мёртвое тело.
        if (reg.any_of<Dead, Corpse>(e)) return;

        const NpcId id = reg.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) return;
        if (!bodies_hostile(rel, pool, selfId, id)) return;

        const float dx = wrap_delta_f(from.x, tr.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(from.y, tr.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(from.z, tr.pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > bestD2 || (d2 == bestD2 && (best.e == entt::null || e >= best.e)))
            return;
        bestD2 = d2;
        best.e = e;
        best.id = id;
        best.pos = tr.pos;
    };

    if (bins8m != nullptr) {
        bins8m->for_each_near_8m(static_cast<std::uint32_t>(layer), from,
                                 consider);
    } else {
        for (auto e : reg.view<const NpcRef, const Transform>()) consider(e);
    }
    return best;
}

std::uint32_t faction_feud_step(Registry& reg, NpcPool& pool,
                                const FactionRelations& rel, LayerId layer,
                                std::uint64_t tick,
                                const GravityField* gravity,
                                const ZoneNav* zones, const MacroGrid* grid) {
    const GravityFrame gf = steer_frame_of(gravity);
    // Земля сторожа края — та же, что возьмёт писатель ([game/guide.h]).
    const SteerGround ground = steer_ground_of(grid, gravity);
    const std::uint32_t phaseNow = static_cast<std::uint32_t>(tick % kFeudPeriod);
    const std::uint64_t visit = tick / kFeudPeriod;

    struct Swing {
        Entity attacker;
        Entity target;
        std::int16_t raw;
    };
    static thread_local std::vector<Swing> queued;
    queued.clear();
    static thread_local CellBins foeBins8m;
    bool foeBinsBuilt = false;

    steer_pool_warm(reg);
    auto view = reg.view<const Transform, const NpcRef>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        // носитель камеры не нападает сам, но целью остаётся — для того у игрока строка матрицы
        if (reg.all_of<CameraTag>(e)) continue;
        if (reg.all_of<Dead>(e)) continue;
        if (steer_claimed_by_stronger(reg, e, SteerRank::Feud, tick)) continue;
        if (const AiBrain* b = reg.try_get<AiBrain>(e)) {
            if (b->currentIntent != kIntentNone &&
                b->currentIntent != IntentCombat)
                continue;
        }

        // Identity-hash stagger: a body's slot is a function of its own id, so the
        // crowd spreads evenly across the period with no scheduling state.
        const std::uint32_t id = static_cast<std::uint32_t>(entt::to_integral(e));
        if (giga::hash_u32(id) % kFeudPeriod != phaseNow) continue;
        if (!npc_seeks_fight(id, tick)) continue;

        const NpcId selfId = reg.get<const NpcRef>(e).id;
        if (!pool.valid(selfId) || !pool.alive(selfId)) continue;

        if (!foeBinsBuilt) {
            fill_npc_bins_8m(reg, layer, foeBins8m);
            foeBinsBuilt = true;
        }
        const FactionFoe foe =
            nearest_faction_foe(reg, pool, rel, layer, e, selfId, tr.pos,
                                kFeudRadius, &foeBins8m);
        if (foe.e == entt::null) continue;   // nobody to fight; wander keeps steering

        const Equipped* eq = reg.try_get<Equipped>(e);
        const MeleeDef* w =
            melee_for_item(equipped_melee(pool.inventory(selfId), eq));
        if (!w) w = &unarmed_melee();

        const float dx = wrap_delta_f(tr.pos.x, foe.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(tr.pos.y, foe.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(tr.pos.z, foe.pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;

        const float reach = static_cast<float>(w->reachMm) * 0.001f + kMeleeReachSlack;
        const bool inReach = d2 <= reach * reach;

        if (inReach) {
            // Стоит и бьёт: владеемый ноль заявкой.
            steer_claim(reg, e, tick, SteerRank::Feud, target_hold());
        } else {
            const vec3 toFoe{dx, dy, dz};
            Target walk;
            if (steer_pursue(reg, e, zones, gf, ground, tr.pos, toFoe, toFoe,
                             kFeudSpeed, SteerRank::Feud, walk))
                steer_claim(reg, e, tick, SteerRank::Feud, walk);
            continue;   // out of reach
        }

        std::uint32_t visitsPerSwing =
            static_cast<std::uint32_t>(w->cooldownMs) /
            (kFeudPeriod * static_cast<std::uint32_t>(kSimStepMs));
        if (visitsPerSwing == 0) visitsPerSwing = 1;
        const std::uint64_t off =
            static_cast<std::uint64_t>(giga::hash_u32(id ^ 0x5f1e3a9bu) % visitsPerSwing);
        if ((visit + off) % visitsPerSwing != 0) continue;   // between swings

        std::int16_t raw = static_cast<std::int16_t>(w->dmg);

        const std::uint8_t ra = rel_row(pool, selfId);
        const std::uint8_t rb = rel_row(pool, foe.id);
        constexpr std::uint8_t kLiq = static_cast<std::uint8_t>(Faction::Liquidators);
        constexpr std::uint8_t kCul = static_cast<std::uint8_t>(Faction::Cultists);
        constexpr std::uint8_t kWld = static_cast<std::uint8_t>(Faction::Wild);
        const bool isFatalFeud =
            (ra == kLiq && (rb == kCul || rb == kWld)) ||
            (rb == kLiq && (ra == kCul || ra == kWld));

        if (!reg.all_of<CameraTag>(foe.e) && !isFatalFeud) {
            std::int16_t hp = 0, maxHp = 0;
            if (!entity_health(reg, pool, foe.e, hp, maxHp)) continue;
            std::int16_t floorHp =
                static_cast<std::int16_t>(maxHp * kFeudMinHpPct / 100);
            if (floorHp < 1) floorHp = 1;      // a 1 HP body still cannot be killed
            if (hp <= floorHp) continue;       // already beaten; leave it standing
            if (raw > hp - floorHp) raw = static_cast<std::int16_t>(hp - floorHp);
        }
        if (raw <= 0) continue;


        queued.push_back(Swing{e, foe.e, raw});
    }

    std::uint32_t hits = 0;
    for (const Swing& s : queued) {
        const DamageResult r = apply_damage(reg, pool, s.target, s.raw,
                                            DamageChannel::Kinetic, s.attacker);
        if (r.hit) ++hits;
    }
    return hits;
}

} // namespace giga::game
