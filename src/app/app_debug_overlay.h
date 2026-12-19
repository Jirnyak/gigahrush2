#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/speech.h"
#include "world/level_stack.h"

namespace giga {
namespace game {
struct AiTick;
class Chronicle;
struct CraftingState;
struct FloorColumn;
class FloorRegistry;
struct FloorRooms;
struct FloorSpec;
class FloorStreamer;
class MacroSim;
struct MacroStats;
struct NeedsTick;
struct NoiseField;
class NpcPool;
struct PlaceTick;
class RebakeScheduler;
struct RelationTick;
struct RunLedger;
}
namespace gpu {
class GpuCullPass;
class GpuLightGrid;
class PropPass;
class VerletPass;
class VoxelMirror;
struct VulkanRenderer;
}
}

namespace giga::app {

struct DebugOverlayCtx {
    Registry& reg;
    const game::NpcPool& pool;
    const LevelStack& stack;
    Entity player = entt::null;
    LayerId activeLayer = kInvalidLayer;
    int currentFloor = 0;
    const game::FloorSpec* currentSpec = nullptr;
    std::uint64_t simTick = 0;
    float frameDt = 0.0f;
    int fbw = 0;
    int fbh = 0;
    float cubeMs = 0.0f;
    float bodyMs = 0.0f;
    const char* buildKind = "";
    std::int32_t account = 0;

    const gpu::VulkanRenderer& renderer;
    const gpu::VoxelMirror& voxelMirror;
    const gpu::PropPass& propPass;
    const gpu::GpuCullPass& cullPass;
    const gpu::VerletPass& verletPass;
    const std::vector<vec3>& dripEmitters;

    const game::FloorStreamer& streamer;
    const game::FloorRegistry& registry;
    const game::FloorColumn& floors;
    const game::RebakeScheduler& nav;
    const game::FloorRooms& floorRooms;
    const game::NeedsTick& needs;
    int needsHpLost = 0;
    std::uint32_t meleeHits = 0;
    std::uint32_t deaths = 0;
    std::uint32_t kills = 0;
    std::uint32_t heardMobs = 0;
    const game::RunLedger& ledger;
    std::int32_t containerTake = 0;
    const game::CraftingState& crafting;
    std::uint32_t crafted = 0;
    std::uint32_t scrapped = 0;
    std::uint32_t recipesLearned = 0;
    const game::MacroSim& macroSim;
    const game::MacroStats& macroStats;
    const game::RelationTick& relTick;
    const game::Chronicle& chron;
    const game::AiTick& aiTick;
    const game::PlaceTick& placeTick;
    const game::NoiseField& noiseField;

    const char* speechLine = nullptr;
    game::SpeechSituation speechSit = game::SpeechSituation::Ambient;
    const char* saveLine = nullptr;
    std::uint64_t saveLineAt = 0;
    const char* elevDiagLine = nullptr;
    std::uint64_t elevDiagAt = 0;
    const gpu::GpuLightGrid* lightGrid = nullptr;
};

void draw_debug_overlay(const DebugOverlayCtx& ctx);

}
