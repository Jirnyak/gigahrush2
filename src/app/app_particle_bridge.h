#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/antourage/antourage.h"
#include "game/particle_table.h"
#include "game/particles.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "render/prop_pass.h"
#include "render/verlet_pass.h"
#include "world/destruct.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::app {

struct ParticleRng {
    std::uint32_t s = 1u;

    float next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return static_cast<float>(static_cast<std::int32_t>(s)) *
               (1.0f / 2147483648.0f);
    }
};

class ParticleBridgeState {
public:
    void drain_particle_bursts(gpu::VerletPass& pass,
                               game::ParticleBurstQueue& q);

    void merge_ecs_prop_meshes(const Registry& reg, LayerId layer,
                               gpu::PropPass& propPass);

    void upload_wires(gpu::VerletPass& verletPass,
                      const game::AntourageBake* ab);

    void upload_cloths(gpu::VerletPass& verletPass,
                       const game::AntourageBake* ab);

private:
    static void pack_particles(std::vector<gpu::GpuParticle>& out,
                               const vec3& pos, const vec3& dir,
                               const game::ParticleDef& def, const vec3& tint,
                               std::uint8_t count, std::uint32_t seed);

    std::vector<gpu::GpuWireChain> wiresScratch_;
    std::vector<gpu::GpuClothSheet> clothsScratch_;
    std::vector<gpu::GpuParticle> particlesScratch_;
    std::vector<gpu::GpuParticle> shardsScratch_;
    std::vector<game::PropMeshInstance> propInstsScratch_;
};

}
