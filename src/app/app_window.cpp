#include "app/app_window.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include "app/app_state.h"
#include "render/crt_style.h"
#include "render/gpu_timer.h"
#include "render/imgui_layer.h"
#include "render/vk_renderer.h"

namespace giga::app {

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand) {
    if (autoStand) return;
    SDL_PumpEvents();
    if (!renderer.begin_frame(window, 0.0f, 0.0f, 0.0f)) return;
    VkCommandBuffer lcmd = renderer.current_cmd();
    for (std::uint32_t p = 0; p < gpu::kGpuPassCount; ++p) {
        const auto gp = static_cast<gpu::GpuPass>(p);
        if (gp == gpu::GpuPass::Hud) continue;
        renderer.timer.pass_begin(lcmd, gp);
        renderer.timer.pass_end(lcmd, gp);
    }
    renderer.begin_post_pass();
    hud.begin_frame();
    {
        const ImGuiIO& io = ImGui::GetIO();
        ImDrawList* bdl = ImGui::GetBackgroundDrawList();
        bdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        const char* word = "Загрузка";
        const ImVec2 ts = ImGui::CalcTextSize(word);
        bdl->AddText(ImVec2((io.DisplaySize.x - ts.x) * 0.5f,
                            (io.DisplaySize.y - ts.y) * 0.5f),
                     ImGui::GetColorU32(ImGuiCol_Text), word);
    }
    renderer.timer.pass_begin(lcmd, gpu::GpuPass::Hud);
    hud.render(lcmd);
    renderer.timer.pass_end(lcmd, gpu::GpuPass::Hud);
    renderer.end_frame(window);
}

void apply_mouse_capture(AppState& ctx) {
    const bool free = ctx.hands_free();
    if (!free) ctx.cursorFree = false;
    const bool want = free && !ctx.cursorFree;
    // Только при смене: каждый set_mouselook(false) чистит нажатое, а новый захват взводит защиту от скачка
    if (ctx.input.mouselook() == want) return;
    ctx.input.set_mouselook(want);
    if (ctx.window) SDL_SetWindowRelativeMouseMode(ctx.window, want);
}

}
