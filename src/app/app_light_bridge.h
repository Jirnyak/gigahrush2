#pragma once

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/light_bake.h"
#include "game/light_vis_bake.h"
#include "render/gpu_light_grid.h"
#include "world/level_stack.h"

namespace giga {
class World;
namespace game {
struct NetworkField;
}
} // namespace giga

namespace giga::app {

class LightBridgeState {
public:
    explicit LightBridgeState(game::LampTable& table) : lampTable(table) {}

    std::vector<game::BakedLight> bakedFloorLights;
    game::EmitterField emitterField;
    game::MobileEmitterField mobileEmitterField;
    game::EmitterClusters emitterClusters;
    game::LampTable& lampTable;
    std::vector<std::uint32_t> bakedLightSlots;
    std::uint32_t lightVisTableGen = 0;
    std::uint32_t staticTableGen = 0;

    void rebuild_static_light_table(Registry& reg, LayerId layer, bool reset,
                                    const game::NetworkField* net = nullptr,
                                    std::uint64_t simTick = 0u);

    void collect_scene_lights(gpu::GpuLightGrid& grid, const vec3& camPos,
                              float timeSec, const Registry& reg,
                              LayerId activeLayer, std::uint64_t simTick = 0u);

    void floor_light_rebuild(Registry& reg, const World& world,
                             int floorNumber, LayerId layer);

private:
    std::vector<gpu::GpuPointLight> staticLightBase_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> bakedSlotById_;
    std::vector<std::uint32_t> slotDeadGen_;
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

    std::vector<std::uint8_t> confirmedScratch_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> byIdScratch_;
    std::vector<game::BakedLight> mobileLightsScratch_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> mobileMergeScratch_;
    std::vector<DynLightCandidate> dynCandidatesScratch_;
    std::array<std::uint64_t, 8> prevTopDynKeys_{};
    std::uint32_t prevTopDynCount_ = 0u;
};

} // namespace giga::app
