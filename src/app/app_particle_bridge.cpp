#include "app/app_particle_bridge.h"

#include <cstdio>
#include <cstdlib>

#include "ecs/components.h"
#include "game/body_mesh_table.h"
#include "game/prop_table.h"
#include "render/material_table.h"
#include "world/material_props.h"
#include "world/world.h"

namespace giga::app {

void ParticleBridgeState::pack_particles(std::vector<gpu::GpuParticle>& out,
                                         const vec3& pos, const vec3& dir,
                                         const game::ParticleDef& def,
                                         const vec3& tint, std::uint8_t count,
                                         std::uint32_t seed) {
    // xorshift32 залипает в нуле при seed * 0x9e3779b9u + 1 == 0
    std::uint32_t initState = seed * 0x9e3779b9u + 1u;
    if (initState == 0u) initState = 1u;
    ParticleRng rng{initState};
    out.reserve(out.size() + count);
    for (std::uint8_t k = 0; k < count; ++k) {
        gpu::GpuParticle p{};
        const float life =
            def.lifeS * (0.7f + 0.3f * (rng.next() * 0.5f + 0.5f));
        p.posLife = vec4{pos.x + rng.next() * 0.12f,
                         pos.y + rng.next() * 0.12f,
                         pos.z + rng.next() * 0.12f, life};
        p.velTotal = vec4{(dir.x + rng.next() * 0.6f) * def.speedMps,
                          (dir.y + rng.next() * 0.6f) * def.speedMps,
                          (dir.z + rng.next() * 0.6f) * def.speedMps, life};
        p.colorSize = vec4{tint.x, tint.y, tint.z, def.sizeM};
        p.phys = vec4{def.gravityMul, def.drag, def.bounce,
                      static_cast<float>(def.emissive)};
        out.push_back(p);
    }
}

void ParticleBridgeState::drain_particle_bursts(gpu::VerletPass& pass,
                                                game::ParticleBurstQueue& q) {
    if (!pass.ready() || q.count == 0) {
        q.clear();
        return;
    }
    particlesScratch_.clear();
    const std::uint8_t shardKind =
        static_cast<std::uint8_t>(game::particle_row("shard"));
    for (std::uint16_t i = 0; i < q.count; ++i) {
        const game::ParticleBurst& b = q.items[i];
        if (b.kind >= game::kParticleKindCount) continue;
        const game::ParticleDef& def = game::kParticleTable[b.kind];
        const vec3 tint = def.colorFromMaterial
                              ? kMaterial[b.matId < kMatCount ? b.matId : 0]
                              : vec3{def.r, def.g, def.b};
        if (b.kind == shardKind) {
            shardsScratch_.clear();
            pack_particles(shardsScratch_, b.pos, b.dir, def, tint, b.count,
                           b.seed);
            if (!shardsScratch_.empty()) {
                pass.spawn_shards(
                    shardsScratch_.data(),
                    static_cast<std::uint32_t>(shardsScratch_.size()), b.seed);
            }
            continue;
        }
        pack_particles(particlesScratch_, b.pos, b.dir, def, tint, b.count,
                       b.seed);
    }
    if (!particlesScratch_.empty()) {
        pass.spawn_particles(
            particlesScratch_.data(),
            static_cast<std::uint32_t>(particlesScratch_.size()));
    }
    q.clear();
}

void ParticleBridgeState::spawn_carve_particles(gpu::VerletPass& pass,
                                                const CarveResult& res,
                                                std::uint32_t seed) {
    if (!pass.ready()) return;
    particlesScratch_.clear();
    const auto voxel_pos = [](const CarvedVoxel& v) {
        const int cx = static_cast<int>(v.cell) & 127;
        const int cy = (static_cast<int>(v.cell) >> 7) & 127;
        const int cz = (static_cast<int>(v.cell) >> 14) & 127;
        const int sx = v.bit & 7, sy = (v.bit >> 3) & 7, sz = v.bit >> 6;
        return vec3{(static_cast<float>(cx * 8 + sx) + 0.5f) * kVoxelSize,
                    (static_cast<float>(cy * 8 + sy) + 0.5f) * kVoxelSize,
                    (static_cast<float>(cz * 8 + sz) + 0.5f) * kVoxelSize};
    };
    const game::ParticleDef& dust =
        game::particle_def(game::particle_row("dust"));
    const std::size_t nd = res.destroyed.size();
    const std::size_t sd = nd > 48 ? nd / 48 : 1;
    for (std::size_t i = 0; i < nd; i += sd) {
        const CarvedVoxel& v = res.destroyed[i];
        const vec3 tint = kMaterial[v.mat < kMatCount ? v.mat : 0];
        pack_particles(particlesScratch_, voxel_pos(v),
                       vec3{0.0f, 0.0f, 0.35f}, dust, tint, 1,
                       seed ^ static_cast<std::uint32_t>(i));
    }
    const game::ParticleDef& debris =
        game::particle_def(game::particle_row("debris"));
    const std::size_t nt = res.detached.size();
    const std::size_t st = nt > 24 ? nt / 24 : 1;
    for (std::size_t i = 0; i < nt; i += st) {
        const CarvedVoxel& v = res.detached[i];
        const vec3 tint = kMaterial[v.mat < kMatCount ? v.mat : 0];
        pack_particles(particlesScratch_, voxel_pos(v),
                       vec3{0.0f, 0.0f, -0.2f}, debris, tint, 1,
                       seed ^ 0x5bd1e995u ^ static_cast<std::uint32_t>(i));
    }
    if (!particlesScratch_.empty()) {
        pass.spawn_particles(
            particlesScratch_.data(),
            static_cast<std::uint32_t>(particlesScratch_.size()));
    }
}

void ParticleBridgeState::emit_prop_instances(
    gpu::PropPass& propPass,
    const std::vector<game::DetachedPiece>* falling) const {
    propPass.clear_instances();
    for (const CachedPropInstance& c : propMergeCache_)
        propPass.add_mesh_instance(c.mesh, c.instance);
    if (falling != nullptr) {
        for (const game::DetachedPiece& d : *falling) {
            gpu::PropInstance pi{};
            pi.origin = d.pos;
            pi.rot = quat_about_z(d.yaw);
            pi.scale = d.scale;
            pi.matId = d.matId;
            pi.color = kMaterial[d.matId < kMatCount ? d.matId : 0];
            if (d.shape < static_cast<std::uint8_t>(gpu::kPropShapeCount))
                propPass.add_instance(static_cast<gpu::PropShape>(d.shape), pi);
        }
    }
}

void ParticleBridgeState::merge_ecs_prop_meshes(
    const Registry& reg, LayerId layer, gpu::PropPass& propPass,
    const game::AntourageBake* ab, const World& world,
    std::vector<vec3>* dripEmitters,
    const std::vector<game::DetachedPiece>* falling) {
    propMergeCache_.clear();
    propInstsScratch_.clear();
    game::collect_static_prop_mesh_instances(reg, layer, propInstsScratch_);
    const std::size_t expected =
        propInstsScratch_.size() + (ab != nullptr ? ab->instances.size() : 0u);
    propMergeCache_.reserve(expected);

    auto view = reg.view<const Transform, const game::PropMesh,
                         const game::StaticPropTag>();
    std::size_t idx = 0;
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (idx >= propInstsScratch_.size()) break;
        const auto& m = propInstsScratch_[idx++];
        std::uint16_t meshIdx = m.shape;
        std::uint32_t lookLayer = 0u;
        if (const auto* po = reg.try_get<const game::PropOf>(e);
            po != nullptr && game::prop_valid(po->id)) {
            const game::PropDef& pd = game::prop_def(po->id);
            if (pd.model < game::kPropModelCount) {
                meshIdx = game::prop_mesh(pd);
                lookLayer = game::prop_layer(pd);
            }
        }
        if (meshIdx >= kMeshCount) continue;
        gpu::PropInstance pi{};
        pi.origin = m.origin;
        pi.rot = m.rot;
        pi.color = m.color;
        pi.scale = m.scale;
        pi.matId = m.matId;
        pi.flags = m.flags;
        pi.look = lookLayer;
        pi.lightSlot = m.lightSlot < gpu::kNoGlowSlot
                           ? static_cast<std::uint16_t>(m.lightSlot)
                           : gpu::kNoGlowSlot;
        propMergeCache_.push_back(CachedPropInstance{meshIdx, pi});
    }
    if (ab == nullptr) {
        emit_prop_instances(propPass, falling);
        return;
    }
    static const bool antourageDebug =
        std::getenv("GIGA_ANTOURAGE_DEBUG") != nullptr;
    const CellType pipeMat = material_row("pipe_metal");
    if (dripEmitters) dripEmitters->clear();
    for (const game::AntourageInstance& it : ab->instances) {
        if (!game::antourage_alive(world, it)) {
            if (dripEmitters && it.matId == pipeMat &&
                dripEmitters->size() < 96u)
                dripEmitters->push_back(it.pos);
            continue;
        }
        gpu::PropInstance pi{};
        pi.origin = it.pos;
        pi.rot = quat_about_z(it.yaw);
        pi.scale = it.scale;
        pi.matId = it.matId;
        const bool ownColor =
            it.color.x != 0.0f || it.color.y != 0.0f || it.color.z != 0.0f;
        pi.color = antourageDebug ? vec3{1.0f, 0.0f, 1.0f}
                   : ownColor     ? it.color
                                  : kMaterial[it.matId < kMatCount ? it.matId
                                                                   : 0];
        if (it.shape < static_cast<std::uint8_t>(gpu::kPropShapeCount))
            propMergeCache_.push_back(CachedPropInstance{it.shape, pi});
    }

    emit_prop_instances(propPass, falling);
}

void ParticleBridgeState::upload_wires(gpu::VerletPass& verletPass,
                                       const game::AntourageBake* ab) {
    if (!verletPass.ready()) return;
    wiresScratch_.clear();
    if (ab != nullptr) {
        wiresScratch_.reserve(ab->wires.size());
        for (const game::WireChain& c : ab->wires) {
            gpu::GpuWireChain g{};
            g.meta = vec4{c.restLen, 1.0f, 0.0f, static_cast<float>(c.matId)};
            for (int i = 0; i < gpu::kWireChainPoints; ++i) {
                const bool pinned =
                    (static_cast<std::uint32_t>(c.pinMask) &
                     (1u << static_cast<std::uint32_t>(i))) != 0u;
                g.cur[i] = vec4{c.p[i].x, c.p[i].y, c.p[i].z,
                                pinned ? 0.0f : 1.0f};
                g.prev[i] = vec4{c.p[i].x, c.p[i].y, c.p[i].z, 0.0f};
            }
            wiresScratch_.push_back(g);
        }
    }
    verletPass.upload_wires(wiresScratch_.data(),
                            static_cast<std::uint32_t>(wiresScratch_.size()));
    if (std::getenv("GIGA_WIRE_DBG") != nullptr)
        for (std::size_t i = 0; i < wiresScratch_.size() && i < 20u; ++i)
            std::fprintf(stderr, "[wire] %zu mid (%.1f %.1f %.1f)\n", i,
                         wiresScratch_[i].cur[4].x, wiresScratch_[i].cur[4].y,
                         wiresScratch_[i].cur[4].z);
}

void ParticleBridgeState::upload_cloths(gpu::VerletPass& verletPass,
                                        const game::AntourageBake* ab) {
    if (!verletPass.ready()) return;
    clothsScratch_.clear();
    static_assert(gpu::kClothGridPoints == game::kClothPoints,
                  "grid shape is the CPU/GPU lockstep");
    if (ab != nullptr) {
        clothsScratch_.reserve(ab->cloths.size());
        for (const game::ClothSheet& s : ab->cloths) {
            gpu::GpuClothSheet g{};
            g.meta = vec4{s.restX, 1.0f, s.restY, static_cast<float>(s.matId)};
            for (int i = 0; i < gpu::kClothGridPoints; ++i) {
                const bool pinned =
                    (s.pinMask & (1u << static_cast<std::uint32_t>(i))) != 0u;
                g.cur[i] = vec4{s.p[i].x, s.p[i].y, s.p[i].z,
                                pinned ? 0.0f : 1.0f};
                g.prev[i] = vec4{s.p[i].x, s.p[i].y, s.p[i].z, 0.0f};
            }
            clothsScratch_.push_back(g);
        }
    }
    verletPass.upload_cloths(
        clothsScratch_.data(),
        static_cast<std::uint32_t>(clothsScratch_.size()));
    if (std::getenv("GIGA_WIRE_DBG") != nullptr)
        for (std::size_t i = 0; i < clothsScratch_.size() && i < 20u; ++i)
            std::fprintf(stderr, "[cloth] %zu top (%.1f %.1f %.1f)\n", i,
                         clothsScratch_[i].cur[3].x, clothsScratch_[i].cur[3].y,
                         clothsScratch_[i].cur[3].z);
}

} // namespace giga::app
