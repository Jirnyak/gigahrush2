#include "render/imgui_layer.h"

#include "render/crt_style.h"
#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

namespace giga::gpu {

namespace {
std::vector<ImWchar> g_glyphRanges;
SDL_Window* g_window = nullptr;
ImGuiStyle g_baseStyle{};
bool g_hasBaseStyle = false;
float g_appliedScale = 1.0f;

float compute_ui_scale(SDL_Window* window, const ImGuiIO& io) {
    float dispScale = window ? SDL_GetWindowDisplayScale(window) : 1.0f;
    if (!std::isfinite(dispScale) || dispScale <= 0.0f) dispScale = 1.0f;
    const float resBoost = (io.DisplaySize.y >= 1800.0f) ? 1.5f
                         : (io.DisplaySize.y >= 1300.0f ? 1.25f : 1.0f);
    const float desired = std::clamp(std::max(dispScale, resBoost), 1.0f, 2.5f);
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return desired;
    const float maxFit = std::clamp(
        std::min(io.DisplaySize.x / 640.0f, io.DisplaySize.y / 480.0f), 0.90f, 2.5f);
    return std::clamp(std::min(desired, maxFit), 0.90f, 2.5f);
}
}

bool ImGuiLayer::init(VulkanDevice& dev, SDL_Window* window,
                      VkRenderPass renderPass, std::uint32_t imageCount) {
    if (dev.device == VK_NULL_HANDLE || !window || renderPass == VK_NULL_HANDLE)
        return false;
    if (ready_ || pool_ != VK_NULL_HANDLE) destroy();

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
    dev_ = &dev;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    {
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowRounding = crt::kWindowRounding;
        st.ChildRounding = crt::kWindowRounding;
        st.FrameRounding = crt::kWindowRounding;
        st.PopupRounding = crt::kWindowRounding;
        st.ScrollbarRounding = crt::kWindowRounding;
        st.GrabRounding = crt::kWindowRounding;
        st.TabRounding = crt::kWindowRounding;
        st.WindowBorderSize = crt::kWindowBorder;
        st.ChildBorderSize = crt::kChildBorder;
        st.FrameBorderSize = crt::kFrameBorder;
        st.PopupBorderSize = crt::kPopupBorder;
        st.TabBorderSize = crt::kFrameBorder;
        st.TabBarBorderSize = crt::kFrameBorder;
        st.SeparatorTextBorderSize = crt::kFrameBorder;
        st.WindowMenuButtonPosition = ImGuiDir_None;
        st.WindowPadding = ImVec2(10.0f, 8.0f);
        st.FramePadding = ImVec2(8.0f, 4.0f);
        st.ItemSpacing = ImVec2(8.0f, 4.0f);
        st.ScrollbarSize = 14.0f;
        st.GrabMinSize = 12.0f;
        ImVec4* c = st.Colors;
        c[ImGuiCol_Text] = crt::kText;
        c[ImGuiCol_TextDisabled] = crt::kMuted;
        c[ImGuiCol_WindowBg] = crt::kBg;
        c[ImGuiCol_ChildBg] = crt::kBg;
        c[ImGuiCol_PopupBg] = crt::kPanel;
        c[ImGuiCol_Border] = crt::kEdge;
        c[ImGuiCol_BorderShadow] = crt::kTransparent;
        c[ImGuiCol_FrameBg] = crt::kPanel;
        c[ImGuiCol_FrameBgHovered] = crt::kEdge;
        c[ImGuiCol_FrameBgActive] = crt::kFrameActive;
        c[ImGuiCol_TitleBg] = crt::kBg;
        c[ImGuiCol_TitleBgActive] = crt::kPanel;
        c[ImGuiCol_TitleBgCollapsed] = crt::kBg;
        c[ImGuiCol_MenuBarBg] = crt::kPanel;
        c[ImGuiCol_ScrollbarBg] = crt::kBg;
        c[ImGuiCol_ScrollbarGrab] = crt::kMuted;
        c[ImGuiCol_ScrollbarGrabHovered] = crt::kPhosphor;
        c[ImGuiCol_ScrollbarGrabActive] = crt::kAmber;
        c[ImGuiCol_CheckMark] = crt::kPhosphor;
        c[ImGuiCol_SliderGrab] = crt::kPhosphor;
        c[ImGuiCol_SliderGrabActive] = crt::kAmber;
        c[ImGuiCol_Button] = crt::kPanel;
        c[ImGuiCol_ButtonHovered] = crt::kEdge;
        c[ImGuiCol_ButtonActive] = crt::kControlActive;
        c[ImGuiCol_Header] = crt::kPanel;
        c[ImGuiCol_HeaderHovered] = crt::kEdge;
        c[ImGuiCol_HeaderActive] = crt::kControlActive;
        c[ImGuiCol_Separator] = crt::kEdge;
        c[ImGuiCol_SeparatorHovered] = crt::kPhosphor;
        c[ImGuiCol_SeparatorActive] = crt::kAmber;
        c[ImGuiCol_ResizeGrip] = crt::kMuted;
        c[ImGuiCol_ResizeGripHovered] = crt::kPhosphor;
        c[ImGuiCol_ResizeGripActive] = crt::kAmber;
        c[ImGuiCol_Tab] = crt::kPanel;
        c[ImGuiCol_TabHovered] = crt::kEdge;
        c[ImGuiCol_TabActive] = crt::kControlActive;
        c[ImGuiCol_TabUnfocused] = crt::kBg;
        c[ImGuiCol_TabUnfocusedActive] = crt::kPanel;
        c[ImGuiCol_PlotLines] = crt::kPhosphor;
        c[ImGuiCol_PlotLinesHovered] = crt::kAmber;
        c[ImGuiCol_PlotHistogram] = crt::kPhosphor;
        c[ImGuiCol_PlotHistogramHovered] = crt::kAmber;
        c[ImGuiCol_TableHeaderBg] = crt::kPanel;
        c[ImGuiCol_TableBorderStrong] = crt::kEdge;
        c[ImGuiCol_TableBorderLight] = crt::kMuted;
        c[ImGuiCol_TableRowBg] = crt::kTransparent;
        c[ImGuiCol_TableRowBgAlt] = crt::kTableRowAlt;
        c[ImGuiCol_TextSelectedBg] = crt::kTextSelectedBg;
        c[ImGuiCol_DragDropTarget] = crt::kAmber;
        c[ImGuiCol_NavHighlight] = crt::kPhosphor;
        c[ImGuiCol_NavWindowingHighlight] = crt::kPhosphor;
        c[ImGuiCol_NavWindowingDimBg] = crt::kDimOverlay;
        c[ImGuiCol_ModalWindowDimBg] = crt::kModalDimBg;
    }
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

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
            0x2500, 0x25FF,
            0
        };
        builder.AddRanges(kExtraRanges);
        ImVector<ImWchar> builtRanges;
        builder.BuildRanges(&builtRanges);
        g_glyphRanges.assign(builtRanges.Data, builtRanges.Data + builtRanges.Size);
        auto make_crt_font_cfg = []() {
            ImFontConfig cfg{};
            cfg.OversampleH = 2;
            cfg.OversampleV = 2;
            cfg.PixelSnapH = true;
            return cfg;
        };
        bool fontLoaded = false;
        auto try_load_font_utf8 = [&](const std::string& utf8Path) -> bool {
            std::FILE* fp = fopen_utf8(utf8Path, "rb");
            if (!fp) return false;
            if (std::fseek(fp, 0, SEEK_END) != 0) {
                std::fclose(fp);
                return false;
            }
            const long sz = std::ftell(fp);
            if (std::fseek(fp, 0, SEEK_SET) != 0 || sz <= 100 ||
                sz > 32 * 1024 * 1024) {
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
            ImFontConfig cfg = make_crt_font_cfg();
            cfg.FontDataOwnedByAtlas = true;
            return io.Fonts->AddFontFromMemoryTTF(
                       buf, static_cast<int>(sz), 15.0f, &cfg,
                       g_glyphRanges.data()) != nullptr;
        };
        if (const char* base = SDL_GetBasePath(); base && *base != '\0') {
            std::string root(base);
            if (root.back() != '/' && root.back() != '\\') root.push_back('/');
            const char* bundled[] = {
                "assets/fonts/JetBrainsMono-Regular.ttf",
                "../Resources/assets/fonts/JetBrainsMono-Regular.ttf",
                "../assets/fonts/JetBrainsMono-Regular.ttf",
                "../../assets/fonts/JetBrainsMono-Regular.ttf",
                "../../../assets/fonts/JetBrainsMono-Regular.ttf",
            };
            for (const char* rel : bundled) {
                if (try_load_font_utf8(root + rel)) {
                    fontLoaded = true;
                    break;
                }
            }
        }
        if (!fontLoaded) {
            const char* relBundled[] = {
                "assets/fonts/JetBrainsMono-Regular.ttf",
                "../assets/fonts/JetBrainsMono-Regular.ttf",
                "../../assets/fonts/JetBrainsMono-Regular.ttf",
            };
            for (const char* rel : relBundled) {
                if (try_load_font_utf8(rel)) {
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
            "/usr/share/fonts/TTF/LiberationMono-Regular.ttf",
            "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/TTF/LiberationSans-Regular.ttf",
            "/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/TTF/NotoSans-Regular.ttf",
        };
        if (!fontLoaded) {
            for (const char* path : candidates) {
                std::error_code ec;
                if (std::filesystem::exists(path, ec) &&
                    try_load_font_utf8(path)) {
                    fontLoaded = true;
                    break;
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

    g_window = window;
    g_baseStyle = ImGui::GetStyle();
    g_hasBaseStyle = true;
    g_appliedScale = 1.0f;
    ready_ = true;
    return true;
}

bool ImGuiLayer::process_event(const SDL_Event& e) {
    if (!ready_) return false;
    return ImGui_ImplSDL3_ProcessEvent(&e);
}

void ImGuiLayer::begin_frame() {
    if (!ready_) return;
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    const float scale = compute_ui_scale(g_window, io);
    io.FontGlobalScale = scale;
    if (g_hasBaseStyle && std::abs(scale - g_appliedScale) > 0.01f) {
        ImGui::GetStyle() = g_baseStyle;
        if (std::abs(scale - 1.0f) > 0.01f) ImGui::GetStyle().ScaleAllSizes(scale);
        g_appliedScale = scale;
    }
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
        if (dev_->device != VK_NULL_HANDLE) vkDeviceWaitIdle(dev_->device);
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        ready_ = false;
    }
    if (pool_ != VK_NULL_HANDLE) {
        if (dev_->device != VK_NULL_HANDLE)
            vkDestroyDescriptorPool(dev_->device, pool_, nullptr);
        pool_ = VK_NULL_HANDLE;
    }
    g_glyphRanges.clear();
    g_window = nullptr;
    g_hasBaseStyle = false;
    g_appliedScale = 1.0f;
    dev_ = nullptr;
}

}
