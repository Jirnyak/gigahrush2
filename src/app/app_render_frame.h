#pragma once

#include <cstdint>
#include <vector>

#include "ecs/registry.h"

struct SDL_Window;

namespace giga {
struct CameraMatrices;
struct CameraSeat;
namespace gpu {
struct VulkanDevice;
struct VulkanRenderer;
}
}

namespace giga::app {

struct AppState;
struct RenderFrameState;
struct ShotCaptureState;

void render_frame_prep_physics(RenderFrameState& st, AppState& ctx);

bool render_frame_record(RenderFrameState& st, AppState& ctx);

bool render_frame_present_and_shot(RenderFrameState& st, ShotCaptureState& shot,
                                   AppState& ctx);

void shot_handle_early_player_death(ShotCaptureState& shot,
                                    const char* shotPath, int& shotFrames,
                                    std::uint64_t simTick, int currentFloor,
                                    Registry& reg, SDL_Window* window,
                                    const CameraSeat& camera, CameraMatrices& lastCamMat);

void shot_verify_on_exit(ShotCaptureState& shot, const char* shotPath,
                         int shotFrames, gpu::VulkanDevice& device,
                         gpu::VulkanRenderer& renderer, int& exitCode);

}
