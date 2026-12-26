#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/action_table.h"
#include "game/body_kind.h"
#include "game/damage.h"
#include "game/event_bus.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/particles.h"
#include "game/rpg.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/los.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace giga {
struct CarveScratch;
struct CarveResult;
}

namespace giga::game {

struct PlayerMelee {
    std::uint32_t kills = 0;
};

struct LandCtx {
    ParticleBurstQueue* particles = nullptr;
    const GravityField* gravity = nullptr;
    std::uint64_t tick = 0;
    EventBus* bus = nullptr;
    vec3 at{0.0f, 0.0f, 0.0f};
    NoiseField* noise = nullptr;
    std::uint8_t part = 0;
};

inline constexpr std::size_t kMaxCarveProposals = 128;

struct CarveProposal {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float energy = 0.0f;
    std::uint32_t seed = 0;
    // CellType
    std::uint16_t pourMat = 0;
    std::uint16_t pourAtoms = 0;
};
static_assert(std::is_trivially_copyable_v<CarveProposal>,
              "CarveProposal must stay a pure POD struct");

struct CarveProposalQueue {
    CarveProposal items[kMaxCarveProposals] = {};
    std::uint8_t count = 0;

    void clear() { count = 0; }

    bool push(float x, float y, float z, float energy, std::uint32_t seed) {
        if (count >= kMaxCarveProposals) return false;
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
            !std::isfinite(energy) || !(energy > 0.0f))
            return false;
        items[count++] = CarveProposal{x, y, z, energy, seed};
        return true;
    }
};
static_assert(std::is_trivially_copyable_v<CarveProposalQueue>,
              "CarveProposalQueue must stay a pure POD struct");

struct CarveApplied {
    // снято субвокселей карвом
    std::int32_t removed = 0;
    // налито атомов продукта
    std::int32_t poured = 0;
};
CarveApplied apply_carve_proposal(World& w, const CarveProposal& pr,
                                  CarveScratch& scratch, CarveResult& res,
                                  std::vector<std::uint32_t>& matterDirty,
                                  ParticleBurstQueue* particles);

inline bool vec3_finite(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline vec3 atom_centre(const SubRayHit& h) {
    return vec3{(static_cast<float>(h.cx * kSubDim + h.sx) + 0.5f) * kVoxelSize,
                (static_cast<float>(h.cy * kSubDim + h.sy) + 0.5f) * kVoxelSize,
                (static_cast<float>(h.cz * kSubDim + h.sz) + 0.5f) * kVoxelSize};
}

inline vec3 hit_normal(const SubRayHit& h) {
    vec3 n{0.0f, 0.0f, 0.0f};
    if (h.axis >= 0) vec_axis(n, h.axis) = h.sign;
    return n;
}

struct HitSinks {
    EventBus* bus = nullptr;
    World* world = nullptr;
    std::vector<std::uint32_t>* dirtyCells = nullptr;
    CarveProposalQueue* carves = nullptr;
    ParticleBurstQueue* particles = nullptr;
    NoiseField* noise = nullptr;
    const GravityField* gravity = nullptr;
    LayerId layer = kInvalidLayer;
};

void strike_noise(const HitSinks& s, const vec3& at, CellType mat, float energy, Entity source);

struct MatterHit {
    vec3 at;
    vec3 normal;
    vec3 vel;
    CellType mat;
    float energy;
};

struct Contact {
    float energy;
    vec3 push;
};

Contact contact(const Registry& reg, float kg, const vec3& v, Entity target);

inline bool living(const Registry& reg, Entity e) {
    return reg.all_of<BodyKind>(e);
}

void forget_holdings(Registry& reg, Entity e);

void land_thing(Registry& reg, const HitSinks& s, Entity e, Entity owner, const MatterHit& strike,
                const vec3& push, Entity source, std::uint32_t seed);

void land_matter(const HitSinks& s, const MatterHit& h, std::uint32_t carveSeed,
                 Entity source);

std::uint32_t wound_price(const Registry& reg, const BodySheetView& s, Entity target,
                          std::int16_t applied, std::uint64_t tick);

void harm_land(Registry& reg, Entity target, Entity source, const DamageResult& dmg,
               std::uint32_t price, std::uint64_t tick);

DamageResult act_land(Registry& reg, NpcPool& pool, ActionId action, Entity target,
                      std::int16_t raw, Entity source, const LandCtx& c);

}
