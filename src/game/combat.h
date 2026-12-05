#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "ecs/components.h"
#include "core/table_guard.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/charge.h"
#include "game/damage_channel.h"
#include "game/event_bus.h"
#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_table.h"
#include <unordered_set>

#include "game/noise.h"
#include "game/particles.h"
#include "game/ranged_table.h"
#include "game/npc_pool.h"
#include "core/wrap.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/materials.h"

namespace giga {
struct CarveScratch;  // world/destruct.h — слив предложения карва
struct CarveResult;
} // namespace giga

namespace giga::game {

// Строка таблицы пропов ([prop_table.h]) — forward: заголовок минимален,
// enum с явным подлежащим типом декларируется без включения таблицы.
enum class PropId : std::uint16_t;

inline std::uint64_t cell_key(int x, int y, int z) {
    return (static_cast<std::uint64_t>(x & 0xFFFF) << 32) |
           (static_cast<std::uint64_t>(y & 0xFFFF) << 16) |
           (static_cast<std::uint64_t>(z & 0xFFFF));
}

inline constexpr std::size_t kMaxDestroyedShields = 128;

inline constexpr float kPowerCutRadius = 12.0f;

// клетка мельче радиуса 12 м, иначе штамп раздувает зону; решётка 64³ по биту — 32 КиБ
inline constexpr float kPowerCutCoarse = 2.0f * kCellSize; // 4 м
inline constexpr int kPowerCutCoarseDim =
    static_cast<int>(kWorldExtent / kPowerCutCoarse); // 64
static_assert((kPowerCutCoarseDim & (kPowerCutCoarseDim - 1)) == 0,
              "coarse power grid must stay a power of two: wrap is a mask");

// Tracks destroyed electrical shields and localized power outages (Pure POD).
struct PowerGridState {
    std::uint64_t destroyedShieldKeys[kMaxDestroyedShields] = {};
    std::uint32_t count = 0;
    std::uint64_t cutBits[static_cast<std::size_t>(kPowerCutCoarseDim) *
                          kPowerCutCoarseDim * kPowerCutCoarseDim / 64] = {};

    static std::uint32_t coarse_bit(int gx, int gy, int gz) {
        const int m = kPowerCutCoarseDim - 1;
        return static_cast<std::uint32_t>(
            ((gz & m) * kPowerCutCoarseDim + (gy & m)) * kPowerCutCoarseDim +
            (gx & m));
    }

    static vec3 shield_pos(std::uint64_t k) {
        const int sx = static_cast<int>((k >> 32) & 0xFFFF);
        const int sy = static_cast<int>((k >> 16) & 0xFFFF);
        const int sz = static_cast<int>(k & 0xFFFF);
        // Z-up: the 0.40 m mount offset rides the vertical (z) axis.
        return vec3{sx * kCellSize, sy * kCellSize, sz * kCellSize + 0.40f};
    }

    void stamp_power_cut(const vec3& sp) {
        const float halfDiag = kPowerCutCoarse * 0.8660254f; // √3/2
        const float reach = kPowerCutRadius + halfDiag;
        const int rc = static_cast<int>(reach / kPowerCutCoarse) + 1;
        for (int dz = -rc; dz <= rc; ++dz)
            for (int dy = -rc; dy <= rc; ++dy)
                for (int dx = -rc; dx <= rc; ++dx) {
                    const int gx =
                        static_cast<int>(sp.x / kPowerCutCoarse) + dx;
                    const int gy =
                        static_cast<int>(sp.y / kPowerCutCoarse) + dy;
                    const int gz =
                        static_cast<int>(sp.z / kPowerCutCoarse) + dz;
                    const vec3 centre{(gx + 0.5f) * kPowerCutCoarse,
                                      (gy + 0.5f) * kPowerCutCoarse,
                                      (gz + 0.5f) * kPowerCutCoarse};
                    if (wrap_dist2(centre, sp, kWorldExtent) > reach * reach)
                        continue;
                    const std::uint32_t b = coarse_bit(gx, gy, gz);
                    cutBits[b >> 6] |= (std::uint64_t{1} << (b & 63));
                }
    }

    void destroy_shield(int cx, int cy, int cz) {
        std::uint64_t k = cell_key(cx, cy, cz);
        for (std::uint32_t i = 0; i < count; ++i) {
            if (destroyedShieldKeys[i] == k) return;
        }
        if (count >= kMaxDestroyedShields) {
            std::fprintf(stderr,
                         "[powergrid] destroyed-shield cap %zu FULL, shield "
                         "(%d,%d,%d) dropped\n",
                         kMaxDestroyedShields, cx, cy, cz);
            return;
        }
        destroyedShieldKeys[count++] = k;
        stamp_power_cut(shield_pos(k));
    }

    bool is_shield_destroyed(int cx, int cy, int cz) const {
        std::uint64_t k = cell_key(cx, cy, cz);
        for (std::uint32_t i = 0; i < count; ++i) {
            if (destroyedShieldKeys[i] == k) return true;
        }
        return false;
    }

    bool is_power_cut(const vec3& pos) const {
        // std::floor, не int-каст: позиция лампы может свеситься чуть ниже
        // нуля (tr.pos.z − dropM), а обрезание к нулю сорвало бы wrap-маску.
        const int gx = static_cast<int>(std::floor(pos.x / kPowerCutCoarse));
        const int gy = static_cast<int>(std::floor(pos.y / kPowerCutCoarse));
        const int gz = static_cast<int>(std::floor(pos.z / kPowerCutCoarse));
        const std::uint32_t b = coarse_bit(gx, gy, gz);
        if (((cutBits[b >> 6] >> (b & 63)) & 1u) == 0u) return false;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (wrap_dist2(shield_pos(destroyedShieldKeys[i]), pos,
                           kWorldExtent) <= kPowerCutRadius * kPowerCutRadius)
                return true;
        }
        return false;
    }
};
static_assert(std::is_trivially_copyable_v<PowerGridState>, "PowerGridState must stay a pure POD struct");

// Словарь каналов урона (`DamageChannel`, `kDamageChannels`) — [damage_channel.h],
// класс таблиц: его читают и закон урона здесь, и таблицы ниже ступени тел.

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

// Fixed corpse inventory. 8 slots covers Boss (5 rolls @ 100%) plus a bundled
// ammo pack when a firearm pays — still a pure POD array, no heap, no vector.
inline constexpr std::size_t kMaxCorpseSlots = 8;

struct Corpse {
    std::uint32_t deathTick = 0;
    std::uint8_t mobKind = 0xFF;  // 0xFF for NPC record, or MobKind
    bool searched = false;
    vec3 bodyHalf{0.0f, 0.0f, 0.0f};
};
static_assert(std::is_trivially_copyable_v<Corpse>, "Corpse component must stay a pure POD struct");


struct Projectile {
    Entity source = entt::null;   // for the kill feed; may already be dead
    std::int16_t dmg = 0;
    std::uint16_t ttlMs = 0;      // hard bound, so a stray shot cannot live forever
    std::uint8_t gravityPct = 100;
    std::uint8_t proj = 0;
    std::uint8_t channel = static_cast<std::uint8_t>(DamageChannel::Kinetic);
    std::uint8_t hitKind = 0xFF;
};

// пуля эталона падает ~2.4 м/с² (1.2 клетки/с² при клетке 2 м) против kProjGravity 6.0 — 40 %
inline constexpr std::uint8_t kGunGravityPct = 40;

// body_mass_kg взрослого 1.75 м: 22 · 1.75² = 67.4 кг
inline constexpr float kKnockbackRefMassKg = 67.4f;

// лишь нижняя граница: выход ствола из своей сферы попадания гарантирует muzzle_point, не это число
inline constexpr float kMuzzleForward = 1.7f;

struct GunHand {
    std::uint16_t magCount = 0;
    ItemId weapon = kInvalidItem;
};

struct PlayerRanged {
    GunHand hand[2];            // [0] = ЛКМ, [1] = ПКМ
    std::uint32_t shots = 0;    // cumulative; survives possession like kills does
    std::uint32_t hits = 0;
};

bool gun_loaded(const Registry& reg, const Inventory& inv, Entity e, ItemId gun);

ItemId loaded_gun(const Registry& reg, const Inventory& inv, Entity e,
                  const Equipped* eq);

struct BoiTally {
    std::uint32_t shots = 0;
    std::uint32_t hits = 0;
    std::uint32_t hitsMob = 0;
    std::uint32_t swings = 0;
};

// тик полем: команда чужого тика не исполняется — вселённое тело не наследует зажатый спуск
struct HandTrigger {
    std::uint32_t tick = 0;
    std::uint8_t sockets = 0;
    std::uint8_t held = 0;
};

inline void hand_trigger(Registry& reg, Entity e, std::uint64_t tick,
                         std::uint8_t sockets) {
    const auto t = static_cast<std::uint32_t>(tick);
    const HandTrigger* old = reg.try_get<HandTrigger>(e);
    const std::uint8_t held =
        (old != nullptr && old->tick + 1u == t) ? old->sockets : 0u;
    reg.emplace_or_replace<HandTrigger>(e, HandTrigger{t, sockets, held});
}

inline bool hand_triggered(const Registry& reg, Entity e, std::uint64_t tick,
                           int socket) {
    const HandTrigger* t = reg.try_get<HandTrigger>(e);
    return t != nullptr && t->tick == static_cast<std::uint32_t>(tick) &&
           (t->sockets & (1u << socket)) != 0;
}

std::uint32_t hand_switch_step(Registry& reg, const NpcPool& pool,
                               std::uint64_t tick);

std::uint32_t equip_forget_step(Registry& reg, const NpcPool& pool);

struct PlayerMelee {
    std::uint32_t kills = 0;       // cumulative, survives possession
};

void transfer_player_progression(Registry& reg, Entity from, Entity to);

// косинус полуугла: 0.35 ≈ 70° — щедро в тёмном коридоре, но за спину не достать
inline constexpr float kMeleeFacingDot = 0.35f;

// надбавка на габарит тела, не баф оружия: без неё метровый кулак не дотянулся бы до крупного тела
inline constexpr float kMeleeReachSlack = 0.9f;   // metres

struct MeleeDef;
float melee_reach(const MeleeDef& w);

inline constexpr float kProjGravity = 6.0f;        // m/s^2
inline constexpr std::uint16_t kProjTtlMs = 4000;
inline constexpr float kProjHitRadius = 0.75f;     // metres

inline constexpr float kGrenadeRestitution = 0.38f;   // normal component kept
inline constexpr float kGrenadeFriction    = 0.72f;   // tangential kept per bounce
inline constexpr float kGrenadeRestSpeed   = 0.55f;   // m/s below which it settles

// доля радиуса урона: 0.35 × 5 м (Ф-1) = 1.75 м карва — один проём, а не воронка в комнату
inline constexpr float kBlastCarveScale = 0.35f;

ItemId equipped_melee(const Inventory& inv, const Equipped* eq = nullptr);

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
inline constexpr std::uint8_t kDmgNoFloor = 2u;

struct StainSink {
    World* world = nullptr;
    std::vector<std::uint32_t>* dirty = nullptr;
};

DamageResult apply_damage(Registry& reg, NpcPool& pool, Entity target,
                          std::int16_t raw, DamageChannel ch, Entity source,
                          const MacroGrid* grid = nullptr,
                          ParticleBurstQueue* particles = nullptr,
                          const GravityField* gravity = nullptr,
                          std::uint8_t flags = 0u,
                          const StainSink* stain = nullptr);

float armour_keep(const Registry& reg, Entity target, DamageChannel ch);

std::uint32_t finalize_deaths(Registry& reg, const LevelStack& stack,
                              NpcPool& pool, EventBus& bus,
                              std::uint64_t tick, NoiseField* noise = nullptr,
                              struct DeathCauses* causes = nullptr);

enum class DeathCause : std::uint8_t {
    Attrition = 0, World, Monster, Human, Resident, Unknown, Count
};
inline constexpr std::size_t kDeathCauseCount =
    static_cast<std::size_t>(DeathCause::Count);

struct DeathCauseRow {
    DeathCause cause;
    const char* name;
};
inline constexpr DeathCauseRow kDeathCauseRows[] = {
    {DeathCause::Attrition, "нужды"},   {DeathCause::World, "мир"},
    {DeathCause::Monster, "монстр"},    {DeathCause::Human, "человек"},
    {DeathCause::Resident, "житель"},   {DeathCause::Unknown, "неизвестно"},
};
GIGA_TABLE_BY_ENUM(kDeathCauseRows, &DeathCauseRow::cause, kDeathCauseCount);

// Счёт по классу ЖЕРТВЫ: житель и монстр гибнут от разного, и сумма по обоим
// скрыла бы ровно тот вопрос, ради которого счёт заведён.
struct DeathCauses {
    std::uint32_t resident[kDeathCauseCount] = {};
    std::uint32_t mob[kDeathCauseCount] = {};
};

DeathCause death_cause(const Registry& reg, Entity victim, const Dead& d);

std::uint32_t mob_attack_step(Registry& reg, const MacroGrid& grid,
                             NpcPool& pool, EventBus& bus,
                             LayerId layer, float dt, std::uint64_t tick,
                             ParticleBurstQueue* particles = nullptr,
                             const GravityField* gravity = nullptr,
                             bool samosborFrenzy = false,
                             const StainSink* stain = nullptr);

void spawn_projectile(Registry& reg, LayerId layer, const vec3& from,
                      const vec3& to, std::int16_t dmg,
                      std::uint16_t projSpeedCmps, Entity source,
                      std::uint8_t projType,
                      const GravityField* gravity = nullptr);

void spawn_projectile_dir(Registry& reg, LayerId layer, const vec3& from,
                          const vec3& dir, std::int16_t dmg,
                          std::uint16_t projSpeedCmps, Entity source,
                          std::uint8_t gravityPct = 100,
                          std::uint8_t channel = 0);

Entity spawn_grenade(Registry& reg, LayerId layer, const vec3& from,
                     const vec3& dir, PropId prop,
                     std::uint16_t projSpeedCmps, Entity source,
                     std::uint16_t fuseMs, std::uint64_t tick,
                     std::uint8_t channel = 0);

std::uint32_t player_throw_step(Registry& reg, NpcPool& pool, LayerId layer,
                                bool wantL, bool wantR, bool wantBag,
                                std::uint64_t tick);

inline constexpr std::size_t kMaxCarveProposals = 128;

struct CarveProposal {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float radius = 0.0f;       // metres
    std::uint16_t power = 0;   // hardness scale ([material_props.h])
    std::uint32_t seed = 0;
    std::uint16_t pourMat = 0;   // CellType
    std::uint16_t pourAtoms = 0;
};
static_assert(std::is_trivially_copyable_v<CarveProposal>,
              "CarveProposal must stay a pure POD struct");

struct CarveProposalQueue {
    CarveProposal items[kMaxCarveProposals] = {};
    std::uint8_t count = 0;
    std::uint16_t droppedFull = 0;
    std::uint16_t droppedDegenerate = 0;
    std::uint16_t clampedRadius = 0;

    void clear() {
        count = 0;
        droppedFull = 0;
        droppedDegenerate = 0;
        clampedRadius = 0;
    }

    bool push(float x, float y, float z, float radius, std::uint16_t power,
              std::uint32_t seed) {
        if (count >= kMaxCarveProposals) {
            ++droppedFull;
            return false;
        }
        if (radius <= 0.0f || power == 0) {
            ++droppedDegenerate;
            return false;
        }
        if (radius > 8.0f) {
            radius = 8.0f; // one carve, not a demolition service
            ++clampedRadius;
        }
        items[count++] = CarveProposal{x, y, z, radius, power, seed};
        return true;
    }
};
static_assert(std::is_trivially_copyable_v<CarveProposalQueue>,
              "CarveProposalQueue must stay a pure POD struct");

struct CarveApplied {
    std::int32_t removed = 0;  // снято субвокселей карвом
    std::int32_t poured = 0;   // налито атомов продукта
};
CarveApplied apply_carve_proposal(World& w, const CarveProposal& pr,
                                  CarveScratch& scratch, CarveResult& res,
                                  std::vector<std::uint32_t>& matterDirty);

inline std::uint16_t carve_power_from_dmg(std::int16_t dmg) {
    if (dmg < 0) dmg = 0;
    int p = 32 + static_cast<int>(dmg) * 4;
    if (p > 512) p = 512;
    return static_cast<std::uint16_t>(p);
}

// Bullet pockmark radius (metres). Small on purpose: a round scars a wall, it
// does not open a door-sized hole. Melee uses a larger chip.
inline constexpr float kBulletCarveRadius = 0.35f;
inline constexpr float kMeleeCarveRadius = 0.55f;

bool detonate(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
              const vec3& at, std::int16_t dmg, float radiusM, Entity source,
              DamageChannel channel, std::uint64_t tick,
              std::uint32_t seedSalt, CarveProposalQueue* carves = nullptr,
              ParticleBurstQueue* particles = nullptr,
              NoiseField* noise = nullptr);

std::uint32_t charge_step(Registry& reg, NpcPool& pool, LevelStack& stack,
                          LayerId layer, std::uint64_t tick,
                          CarveProposalQueue* carves = nullptr,
                          ParticleBurstQueue* particles = nullptr,
                          NoiseField* noise = nullptr,
                          EventBus* bus = nullptr,
                          std::vector<std::uint32_t>* dirtyCells = nullptr);

std::uint32_t projectile_step(Registry& reg, NpcPool& pool, EventBus& bus,
                              LevelStack& stack, LayerId layer, float dt,
                              std::uint64_t tick,
                              CarveProposalQueue* carves = nullptr,
                              std::vector<std::uint32_t>* stainDirty = nullptr,
                              ParticleBurstQueue* particles = nullptr,
                              NoiseField* noise = nullptr,
                              std::vector<std::uint32_t>* dirtyCells = nullptr,
                              BoiTally* boi = nullptr);

std::uint32_t ranged_step(Registry& reg, NpcPool& pool, LayerId layer,
                          float dt, std::uint64_t tick,
                          NoiseField* noise = nullptr,
                          const GravityField* gravity = nullptr,
                          BoiTally* boi = nullptr);

const MeleeDef& hand_melee(const Inventory* inv, const Equipped* eq, bool right);

struct SwingRecord {
    Entity self = entt::null;
    Entity target = entt::null;
    ItemId item = kInvalidItem;
    std::int16_t dmg = 0;
    bool right = false;
    bool lethal = false;
    std::uint16_t blocked = 0;
};

struct SwingLog {
    SwingRecord rec[32];
    std::uint32_t count = 0;
    std::uint32_t dropped = 0;
};

std::uint32_t swing_step(Registry& reg, NpcPool& pool, EventBus* bus,
                         LayerId layer, std::uint64_t tick,
                         const MacroGrid* grid = nullptr,
                         CarveProposalQueue* carves = nullptr,
                         ParticleBurstQueue* particles = nullptr,
                         const GravityField* gravity = nullptr,
                         BoiTally* boi = nullptr,
                         const StainSink* stain = nullptr,
                         SwingLog* log = nullptr);

// Current/maximum HP of an entity, wherever its HP lives. Returns false if it
// holds none. For HUD and tests.
bool entity_health(const Registry& reg, const NpcPool& pool, Entity e,
                   std::int16_t& hp, std::int16_t& maxHp);

struct MatterExposure {
    float debt = 0.0f;      // HP после брони, ещё не нанесённые
    float elapsed = 0.25f;
    bool floored = false;   // минимум уязвимости этим контактом уже взят
};

std::uint32_t material_damage_step(Registry& reg, NpcPool& pool,
                                   const LevelStack& stack, LayerId layer,
                                   float dt,
                                   ParticleBurstQueue* particles = nullptr);

} // namespace giga::game
