#include "render/imgui_layer.h"

#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#include <SDL3/SDL.h>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

namespace giga::gpu {

bool ImGuiLayer::init(VulkanDevice& dev, SDL_Window* window,
                      VkRenderPass renderPass, std::uint32_t imageCount) {
    dev_ = &dev;

    VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64},
    };
    VkDescriptorPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pci.maxSets = 64;
    pci.poolSizeCount = 1;
    pci.pPoolSizes = sizes;
    VK_TRY(vkCreateDescriptorPool(dev.device, &pci, nullptr, &pool_));

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    {
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowRounding = 0.0f;
        st.ChildRounding = 0.0f;
        st.FrameRounding = 0.0f;
        st.PopupRounding = 0.0f;
        st.ScrollbarRounding = 0.0f;
        st.GrabRounding = 0.0f;
        st.TabRounding = 0.0f;
        st.WindowBorderSize = 2.0f;
        st.ChildBorderSize = 1.0f;
        st.FrameBorderSize = 1.0f;
        st.PopupBorderSize = 1.0f;
        st.WindowPadding = ImVec2(10.0f, 8.0f);
        st.FramePadding = ImVec2(8.0f, 4.0f);
        st.ItemSpacing = ImVec2(8.0f, 4.0f);
        st.ScrollbarSize = 14.0f;
        st.GrabMinSize = 12.0f;
        ImVec4* c = st.Colors;
        const ImVec4 bg{0.02f, 0.04f, 0.02f, 0.88f};
        const ImVec4 panel{0.04f, 0.08f, 0.04f, 0.92f};
        const ImVec4 edge{0.10f, 0.28f, 0.10f, 1.00f};
        const ImVec4 phosphor{0.349f, 0.949f, 0.400f, 1.00f}; // #59F266
        const ImVec4 amber{0.95f, 0.78f, 0.25f, 1.00f};
        const ImVec4 dim{0.20f, 0.45f, 0.22f, 1.00f};
        const ImVec4 text{0.75f, 1.00f, 0.78f, 1.00f};
        c[ImGuiCol_Text] = text;
        c[ImGuiCol_TextDisabled] = dim;
        c[ImGuiCol_WindowBg] = bg;
        c[ImGuiCol_ChildBg] = bg;
        c[ImGuiCol_PopupBg] = panel;
        c[ImGuiCol_Border] = edge;
        c[ImGuiCol_BorderShadow] = ImVec4{0, 0, 0, 0};
        c[ImGuiCol_FrameBg] = panel;
        c[ImGuiCol_FrameBgHovered] = edge;
        c[ImGuiCol_FrameBgActive] = ImVec4{0.12f, 0.35f, 0.12f, 1.00f};
        c[ImGuiCol_TitleBg] = bg;
        c[ImGuiCol_TitleBgActive] = panel;
        c[ImGuiCol_TitleBgCollapsed] = bg;
        c[ImGuiCol_MenuBarBg] = panel;
        c[ImGuiCol_ScrollbarBg] = bg;
        c[ImGuiCol_ScrollbarGrab] = dim;
        c[ImGuiCol_ScrollbarGrabHovered] = phosphor;
        c[ImGuiCol_ScrollbarGrabActive] = amber;
        c[ImGuiCol_CheckMark] = phosphor;
        c[ImGuiCol_SliderGrab] = phosphor;
        c[ImGuiCol_SliderGrabActive] = amber;
        c[ImGuiCol_Button] = panel;
        c[ImGuiCol_ButtonHovered] = edge;
        c[ImGuiCol_ButtonActive] = ImVec4{0.15f, 0.40f, 0.15f, 1.00f};
        c[ImGuiCol_Header] = panel;
        c[ImGuiCol_HeaderHovered] = edge;
        c[ImGuiCol_HeaderActive] = ImVec4{0.15f, 0.40f, 0.15f, 1.00f};
        c[ImGuiCol_Separator] = edge;
        c[ImGuiCol_SeparatorHovered] = phosphor;
        c[ImGuiCol_SeparatorActive] = amber;
        c[ImGuiCol_ResizeGrip] = dim;
        c[ImGuiCol_ResizeGripHovered] = phosphor;
        c[ImGuiCol_ResizeGripActive] = amber;
        c[ImGuiCol_Tab] = panel;
        c[ImGuiCol_TabHovered] = edge;
        c[ImGuiCol_TabActive] = edge;
        c[ImGuiCol_TabUnfocused] = bg;
        c[ImGuiCol_TabUnfocusedActive] = panel;
        c[ImGuiCol_PlotLines] = phosphor;
        c[ImGuiCol_PlotLinesHovered] = amber;
        c[ImGuiCol_PlotHistogram] = phosphor;
        c[ImGuiCol_PlotHistogramHovered] = amber;
        c[ImGuiCol_TableHeaderBg] = panel;
        c[ImGuiCol_TableBorderStrong] = edge;
        c[ImGuiCol_TableBorderLight] = dim;
        c[ImGuiCol_TableRowBg] = ImVec4{0, 0, 0, 0};
        c[ImGuiCol_TableRowBgAlt] = ImVec4{0.05f, 0.10f, 0.05f, 0.40f};
        c[ImGuiCol_TextSelectedBg] = ImVec4{0.20f, 0.55f, 0.22f, 0.55f};
        c[ImGuiCol_DragDropTarget] = amber;
        c[ImGuiCol_NavHighlight] = phosphor;
        c[ImGuiCol_NavWindowingHighlight] = phosphor;
        c[ImGuiCol_NavWindowingDimBg] = ImVec4{0, 0, 0, 0.55f};
        c[ImGuiCol_ModalWindowDimBg] = ImVec4{0, 0, 0, 0.65f};
    }
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // no imgui.ini side effects for a debug HUD

    {
        // Не голый GetGlyphRangesCyrillic: в нём нет знаков препинания, ₽, Latin-Ext и рамок.
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
        builder.AddRanges(io.Fonts->GetGlyphRangesCyrillic());
        static const ImWchar kExtraRanges[] = {
            0x0100, 0x024F,
            0x2000, 0x206F,
            0x20A0, 0x20CF,
            0x2100, 0x214F,
            0x2190, 0x2194,
            0x2212, 0x2212,
            0x2500, 0x257F,
            0
        };
        builder.AddRanges(kExtraRanges);
        static ImVector<ImWchar> glyphRanges;
        glyphRanges.clear();
        builder.BuildRanges(&glyphRanges);
        bool fontLoaded = false;
        auto try_load_font_utf8 = [&](const std::string& utf8Path) -> bool {
            std::FILE* fp = fopen_utf8(utf8Path, "rb");
            if (!fp) return false;
            std::fseek(fp, 0, SEEK_END);
            const long sz = std::ftell(fp);
            std::fseek(fp, 0, SEEK_SET);
            if (sz <= 0 || sz > 32 * 1024 * 1024) {
                std::fclose(fp);
                return false;
            }
            void* buf = ImGui::MemAlloc(static_cast<std::size_t>(sz));
            if (!buf) {
                std::fclose(fp);
                return false;
            }
            const std::size_t rd =
                std::fread(buf, 1, static_cast<std::size_t>(sz), fp);
            std::fclose(fp);
            if (rd != static_cast<std::size_t>(sz)) {
                ImGui::MemFree(buf);
                return false;
            }
            ImFontConfig cfg{};
            cfg.FontDataOwnedByAtlas = true;
            return io.Fonts->AddFontFromMemoryTTF(
                       buf, static_cast<int>(sz), 15.0f, &cfg,
                       glyphRanges.Data) != nullptr;
        };
        if (const char* base = SDL_GetBasePath(); base && *base != '\0') {
            std::string root(base);
            if (root.back() != '/' && root.back() != '\\') root.push_back('/');
            const char* bundled[] = {
                "assets/fonts/JetBrainsMono-Regular.ttf",
                "../Resources/assets/fonts/JetBrainsMono-Regular.ttf",
            };
            for (const char* rel : bundled) {
                if (try_load_font_utf8(root + rel)) {
                    fontLoaded = true;
                    break;
                }
            }
        }
        const char* candidates[] = {
            "C:/Windows/Fonts/consola.ttf",
            "C:/Windows/Fonts/tahoma.ttf",
            "C:/Windows/Fonts/segoeui.ttf",
            "/System/Library/Fonts/Menlo.ttc",
            "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
            "C:/Windows/Fonts/arial.ttf",
            "/Library/Fonts/Arial Unicode.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
            "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
            "/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
        };
        if (!fontLoaded) {
            for (const char* path : candidates) {
                std::error_code ec;
                if (std::filesystem::exists(path, ec)) {
                    if (io.Fonts->AddFontFromFileTTF(path, 15.0f, nullptr, glyphRanges.Data)) {
                        fontLoaded = true;
                        break;
                    }
                }
            }
        }
        if (!fontLoaded) {
            std::fprintf(stderr, "[imgui] no TTF font loaded; Cyrillic/₽ glyphs will be missing\n");
        }
    }

    auto fail_init = [&](bool shutdownSdl) {
        if (shutdownSdl) ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        if (pool_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(dev.device, pool_, nullptr);
            pool_ = VK_NULL_HANDLE;
        }
        dev_ = nullptr;
        return false;
    };

    if (!ImGui_ImplSDL3_InitForVulkan(window)) return fail_init(false);

    ImGui_ImplVulkan_InitInfo info{};
    info.Instance = dev.instance;
    info.PhysicalDevice = dev.physical;
    info.Device = dev.device;
    info.QueueFamily = dev.families.graphics;
    info.Queue = dev.graphicsQueue;
    info.DescriptorPool = pool_;
    info.RenderPass = renderPass;
    info.MinImageCount = imageCount < 2 ? 2 : imageCount;
    info.ImageCount = imageCount < 2 ? 2 : imageCount;
    info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    if (!ImGui_ImplVulkan_Init(&info)) return fail_init(true);

    ready_ = true;
    return true;
}

bool ImGuiLayer::process_event(const SDL_Event& e) {
    return ImGui_ImplSDL3_ProcessEvent(&e);
}

void ImGuiLayer::begin_frame() {
    if (!ready_) return;
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void ImGuiLayer::render(VkCommandBuffer cmd) {
    if (!ready_) return;
    ImGui::Render();
    if (ImDrawData* dd = ImGui::GetDrawData())
        ImGui_ImplVulkan_RenderDrawData(dd, cmd);
}

void ImGuiLayer::destroy() {
    if (!dev_) return;
    if (ready_) {
        vkDeviceWaitIdle(dev_->device);
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        ready_ = false;
    }
    if (pool_) {
        vkDestroyDescriptorPool(dev_->device, pool_, nullptr);
        pool_ = VK_NULL_HANDLE;
    }
    dev_ = nullptr;
}

}
