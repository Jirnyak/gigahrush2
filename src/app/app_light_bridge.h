#pragma once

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
    std::vector<game::BakedLight> bakedFloorLights;
    game::EmitterField emitterField;
    game::MobileEmitterField mobileEmitterField;
    game::EmitterClusters emitterClusters;
    game::LampTable lampTable;
    std::vector<std::uint32_t> bakedLightSlots;
    std::uint32_t lightVisTableGen = 0;
    std::uint32_t staticTableGen = 0;

    void rebuild_static_light_table(Registry& reg, LayerId layer, bool reset,
                                    const game::NetworkField* net = nullptr,
                                    std::uint64_t simTick = 0u);

    void collect_scene_lights(gpu::GpuLightGrid& grid, const vec3& camPos,
                              float timeSec, const Registry& reg,
                              LayerId activeLayer);

    void floor_light_rebuild(Registry& reg, const World& world,
                             int floorNumber, LayerId layer);

private:
    std::vector<gpu::GpuPointLight> staticLightBase_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> bakedSlotById_;
    std::vector<std::uint32_t> slotDeadGen_;
    std::uint32_t lightTableUploadedGen_ = 0;

    std::vector<std::uint8_t> confirmedScratch_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> byIdScratch_;
    std::vector<game::BakedLight> mobileLightsScratch_;
};

} // namespace giga::app
