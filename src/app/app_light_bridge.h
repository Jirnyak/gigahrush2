#pragma once

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/light_bake.h"
#include "game/prop_light.h"
#include "render/gpu_light_grid.h"
#include "world/level_stack.h"

namespace giga {
class World;
} // namespace giga

namespace giga::app {

class LightBridgeState {
public:
    explicit LightBridgeState(game::FloorLights& floorLights) : lights(floorLights) {}

    game::FloorLights& lights;
    game::MobileEmitterField mobileEmitterField;

    void collect_scene_lights(gpu::GpuLightGrid& grid, const vec3& camPos,
                              float timeSec, const Registry& reg,
                              LayerId activeLayer, std::uint64_t simTick = 0u);

    void floor_light_rebuild(Registry& reg, const World& world,
                             int floorNumber, LayerId layer);

    void floor_entered(const World& world);

private:
    std::vector<gpu::GpuPointLight> staticLightBase_;
    std::uint32_t lightTableUploadedGen_ = 0;

    struct DynLightCandidate {
        vec3 pos{};
        float radiusM = 0.0f;
        vec3 color{};
        float intensity = 0.0f;
        vec3 dir{0.0f, 0.0f, 1.0f};
        float cosOuter = -2.0f;
        float score = 0.0f;
        std::uint64_t key = 0u;
        std::uint8_t tier = 0u;
    };

    std::vector<game::BakedLight> mobileLightsScratch_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> mobileMergeScratch_;
    std::vector<DynLightCandidate> dynCandidatesScratch_;
    std::array<std::uint64_t, 8> prevTopDynKeys_{};
    std::uint32_t prevTopDynCount_ = 0u;
};

} // namespace giga::app
