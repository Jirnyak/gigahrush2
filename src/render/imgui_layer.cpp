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
std::vector<std::uint8_t> g_fontBytes;
ImFont* g_fontBody = nullptr;
ImFont* g_fontHeading = nullptr;
ImFont* g_fontSmall = nullptr;
SDL_Window* g_window = nullptr;
ImGuiStyle g_baseStyle{};
bool g_hasBaseStyle = false;
float g_appliedScale = 1.0f;
float g_userScale = 1.0f;
int g_colorblindMode = 0;
int g_appliedColorblindMode = -1;
bool g_isDeckRes = false;
bool g_appliedDeckRes = false;

constexpr float kFontBodyPx = 16.0f;
constexpr float kFontHeadingPx = 21.0f;
constexpr float kFontSmallPx = 13.0f;
// 44 px — тап-цель геймпада/тача Steam Deck (Valve HIG), не сходит и на мыши
constexpr float kMinTapTargetPx = 44.0f;
// 0 — атлас не собран из нашего TTF, живёт FontGlobalScale
float g_fontAtlasScale = 0.0f;
bool g_backendReady = false;

bool rebuild_fonts_at_scale(float scale) {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg{};
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = true;
    cfg.FontDataOwnedByAtlas = false;
    io.Fonts->Clear();
    g_fontBody = io.Fonts->AddFontFromMemoryTTF(
        g_fontBytes.data(), static_cast<int>(g_fontBytes.size()),
        kFontBodyPx * scale, &cfg, g_glyphRanges.data());
    if (!g_fontBody) {
        g_fontBytes.clear();
        io.Fonts->AddFontDefault();
        g_fontAtlasScale = 0.0f;
        return false;
    }
    g_fontHeading = io.Fonts->AddFontFromMemoryTTF(
        g_fontBytes.data(), static_cast<int>(g_fontBytes.size()),
        kFontHeadingPx * scale, &cfg, g_glyphRanges.data());
    g_fontSmall = io.Fonts->AddFontFromMemoryTTF(
        g_fontBytes.data(), static_cast<int>(g_fontBytes.size()),
        kFontSmallPx * scale, &cfg, g_glyphRanges.data());
    io.FontDefault = g_fontBody;
    g_fontAtlasScale = scale;
    return true;
}

void apply_crt_palette(ImGuiStyle& st, int cbMode) {
    ImVec4* c = st.Colors;
    ImVec4 text = crt::kText;
    ImVec4 muted{0.42f, 0.68f, 0.44f, 1.00f};
    ImVec4 phosphor = crt::kPhosphor;
    ImVec4 amber = crt::kAmber;
    ImVec4 edge = crt::kEdge;
    ImVec4 active = crt::kControlActive;
    ImVec4 frameAct = crt::kFrameActive;
    ImVec4 selBg = crt::kTextSelectedBg;
    ImVec4 rowAlt = crt::kTableRowAlt;

    if (cbMode == 1) {
        text = ImVec4(0.86f, 0.94f, 1.00f, 1.00f);
        muted = ImVec4(0.46f, 0.60f, 0.78f, 1.00f);
        phosphor = ImVec4(0.35f, 0.78f, 1.00f, 1.00f);
        amber = ImVec4(1.00f, 0.86f, 0.28f, 1.00f);
        edge = ImVec4(0.16f, 0.34f, 0.52f, 1.00f);
        frameAct = ImVec4(0.18f, 0.40f, 0.62f, 1.00f);
        active = ImVec4(0.22f, 0.48f, 0.72f, 1.00f);
        selBg = ImVec4(0.18f, 0.42f, 0.66f, 0.58f);
        rowAlt = ImVec4(0.05f, 0.10f, 0.16f, 0.42f);
    } else if (cbMode == 2) {
        text = ImVec4(0.84f, 0.97f, 0.96f, 1.00f);
        muted = ImVec4(0.42f, 0.64f, 0.64f, 1.00f);
        phosphor = ImVec4(0.26f, 0.90f, 0.86f, 1.00f);
        amber = ImVec4(1.00f, 0.82f, 0.24f, 1.00f);
        edge = ImVec4(0.12f, 0.36f, 0.38f, 1.00f);
        frameAct = ImVec4(0.14f, 0.44f, 0.46f, 1.00f);
        active = ImVec4(0.18f, 0.52f, 0.55f, 1.00f);
        selBg = ImVec4(0.14f, 0.46f, 0.48f, 0.58f);
        rowAlt = ImVec4(0.04f, 0.11f, 0.12f, 0.42f);
    } else if (cbMode == 3) {
        text = ImVec4(0.88f, 0.98f, 0.96f, 1.00f);
        muted = ImVec4(0.46f, 0.64f, 0.66f, 1.00f);
        phosphor = ImVec4(0.30f, 0.92f, 0.84f, 1.00f);
        amber = ImVec4(1.00f, 0.62f, 0.52f, 1.00f);
        edge = ImVec4(0.14f, 0.36f, 0.36f, 1.00f);
        frameAct = ImVec4(0.16f, 0.42f, 0.42f, 1.00f);
        active = ImVec4(0.20f, 0.50f, 0.50f, 1.00f);
        selBg = ImVec4(0.16f, 0.46f, 0.44f, 0.58f);
        rowAlt = ImVec4(0.04f, 0.11f, 0.11f, 0.42f);
    }

    c[ImGuiCol_Text] = text;
    c[ImGuiCol_TextDisabled] = muted;
    c[ImGuiCol_WindowBg] = crt::kBg;
    c[ImGuiCol_ChildBg] = crt::kBg;
    c[ImGuiCol_PopupBg] = crt::kPanel;
    c[ImGuiCol_Border] = edge;
    c[ImGuiCol_BorderShadow] = crt::kTransparent;
    c[ImGuiCol_FrameBg] = crt::kPanel;
    c[ImGuiCol_FrameBgHovered] = edge;
    c[ImGuiCol_FrameBgActive] = frameAct;
    c[ImGuiCol_TitleBg] = crt::kBg;
    c[ImGuiCol_TitleBgActive] = crt::kPanel;
    c[ImGuiCol_TitleBgCollapsed] = crt::kBg;
    c[ImGuiCol_MenuBarBg] = crt::kPanel;
    c[ImGuiCol_ScrollbarBg] = crt::kBg;
    c[ImGuiCol_ScrollbarGrab] = muted;
    c[ImGuiCol_ScrollbarGrabHovered] = phosphor;
    c[ImGuiCol_ScrollbarGrabActive] = amber;
    c[ImGuiCol_CheckMark] = phosphor;
    c[ImGuiCol_SliderGrab] = phosphor;
    c[ImGuiCol_SliderGrabActive] = amber;
    c[ImGuiCol_Button] = crt::kPanel;
    c[ImGuiCol_ButtonHovered] = edge;
    c[ImGuiCol_ButtonActive] = active;
    c[ImGuiCol_Header] = crt::kPanel;
    c[ImGuiCol_HeaderHovered] = edge;
    c[ImGuiCol_HeaderActive] = active;
    c[ImGuiCol_Separator] = edge;
    c[ImGuiCol_SeparatorHovered] = phosphor;
    c[ImGuiCol_SeparatorActive] = amber;
    c[ImGuiCol_ResizeGrip] = muted;
    c[ImGuiCol_ResizeGripHovered] = phosphor;
    c[ImGuiCol_ResizeGripActive] = amber;
    c[ImGuiCol_Tab] = crt::kPanel;
    c[ImGuiCol_TabHovered] = edge;
    c[ImGuiCol_TabActive] = active;
    c[ImGuiCol_TabUnfocused] = crt::kBg;
    c[ImGuiCol_TabUnfocusedActive] = crt::kPanel;
    c[ImGuiCol_PlotLines] = phosphor;
    c[ImGuiCol_PlotLinesHovered] = amber;
    c[ImGuiCol_PlotHistogram] = phosphor;
    c[ImGuiCol_PlotHistogramHovered] = amber;
    c[ImGuiCol_TableHeaderBg] = crt::kPanel;
    c[ImGuiCol_TableBorderStrong] = edge;
    c[ImGuiCol_TableBorderLight] = muted;
    c[ImGuiCol_TableRowBg] = crt::kTransparent;
    c[ImGuiCol_TableRowBgAlt] = rowAlt;
    c[ImGuiCol_TextSelectedBg] = selBg;
    c[ImGuiCol_DragDropTarget] = amber;
    c[ImGuiCol_NavHighlight] = phosphor;
    c[ImGuiCol_NavWindowingHighlight] = phosphor;
    c[ImGuiCol_NavWindowingDimBg] = crt::kDimOverlay;
    c[ImGuiCol_ModalWindowDimBg] = crt::kModalDimBg;
    st.DisabledAlpha = 0.52f;
}

float compute_ui_scale(SDL_Window* window, const ImGuiIO& io) {
    float dispScale = window ? SDL_GetWindowDisplayScale(window) : 1.0f;
    if (!std::isfinite(dispScale) || dispScale <= 0.0f) dispScale = 1.0f;
    const bool deckRes =
        std::fabs(io.DisplaySize.x - 1280.0f) <= 2.0f &&
        std::fabs(io.DisplaySize.y - 800.0f) <= 2.0f;
    g_isDeckRes = deckRes;
    const float resBoost = (io.DisplaySize.y >= 1800.0f) ? 1.45f
                         : (io.DisplaySize.y >= 1300.0f ? 1.20f
                                                        : (deckRes ? 1.08f : 1.0f));
    const float base = std::clamp(std::max(dispScale, resBoost), 1.0f, 2.25f);
    const float desired = std::clamp(base * g_userScale, 0.75f, 2.5f);
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return desired;
    const float maxFit = std::clamp(
        std::min(io.DisplaySize.x / 640.0f, io.DisplaySize.y / 480.0f), 0.75f, 2.5f);
    return std::clamp(std::min(desired, maxFit), 0.75f, 2.5f);
}
}

void imgui_set_user_scale(float scale) noexcept {
    g_userScale = std::isfinite(scale) ? std::clamp(scale, 0.75f, 1.75f) : 1.0f;
}

float imgui_user_scale() noexcept {
    return g_userScale;
}

void imgui_set_colorblind_mode(int mode) noexcept {
    g_colorblindMode = std::clamp(mode, 0, 3);
}

int imgui_colorblind_mode() noexcept {
    return g_colorblindMode;
}

bool imgui_is_deck_resolution() noexcept {
    return g_isDeckRes;
}

ImFont* imgui_font_heading() noexcept {
    return g_fontHeading ? g_fontHeading : g_fontBody;
}

ImFont* imgui_font_body() noexcept {
    return g_fontBody;
}

ImFont* imgui_font_small() noexcept {
    return g_fontSmall ? g_fontSmall : g_fontBody;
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
        apply_crt_palette(st, g_colorblindMode);
    }
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;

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
        bool fontLoaded = false;
        g_fontBytes.clear();
        auto load_font_trio_utf8 = [&](const std::string& utf8Path) -> bool {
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
            g_fontBytes.resize(static_cast<std::size_t>(sz));
            const std::size_t rd =
                std::fread(g_fontBytes.data(), 1, g_fontBytes.size(), fp);
            std::fclose(fp);
            if (rd != g_fontBytes.size()) {
                g_fontBytes.clear();
                return false;
            }
            rebuild_fonts_at_scale(1.0f);
            return g_fontBody != nullptr;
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
                if (load_font_trio_utf8(root + rel)) {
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
                if (load_font_trio_utf8(rel)) {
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
            "/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/TTF/NotoSans-Regular.ttf",
            "/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
            "/usr/share/fonts/TTF/LiberationMono-Regular.ttf",
            "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/TTF/LiberationSans-Regular.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
            "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
            "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf",
            "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        };
        if (!fontLoaded) {
            for (const char* path : candidates) {
                std::error_code ec;
                if (std::filesystem::exists(path, ec) &&
                    load_font_trio_utf8(path)) {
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
    g_appliedColorblindMode = g_colorblindMode;
    g_appliedDeckRes = false;
    g_backendReady = true;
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
    // Ждём GPU до пересборки атласа: предыдущий кадр может ещё читать старую VkImageView шрифта
    if (g_backendReady && std::fabs(scale - g_fontAtlasScale) > 0.02f &&
        !g_fontBytes.empty()) {
        if (dev_ && dev_->device != VK_NULL_HANDLE) vkDeviceWaitIdle(dev_->device);
        if (rebuild_fonts_at_scale(scale)) ImGui_ImplVulkan_CreateFontsTexture();
    }
    io.FontGlobalScale = g_fontAtlasScale > 0.0f ? 1.0f : scale;
    const bool paletteChanged = (g_colorblindMode != g_appliedColorblindMode);
    const bool deckChanged = (g_isDeckRes != g_appliedDeckRes);
    if (g_hasBaseStyle &&
        (std::abs(scale - g_appliedScale) > 0.01f || paletteChanged || deckChanged)) {
        if (paletteChanged) {
            apply_crt_palette(g_baseStyle, g_colorblindMode);
            g_appliedColorblindMode = g_colorblindMode;
        }
        ImGui::GetStyle() = g_baseStyle;
        if (std::abs(scale - 1.0f) > 0.01f) ImGui::GetStyle().ScaleAllSizes(scale);
        if (g_isDeckRes) {
            ImGuiStyle& st = ImGui::GetStyle();
            const float padY = (kMinTapTargetPx - kFontBodyPx * scale) * 0.5f;
            if (padY > st.FramePadding.y) st.FramePadding.y = padY;
        }
        g_appliedScale = scale;
        g_appliedDeckRes = g_isDeckRes;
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
    g_fontBytes.clear();
    g_fontBody = nullptr;
    g_fontHeading = nullptr;
    g_fontSmall = nullptr;
    g_window = nullptr;
    g_hasBaseStyle = false;
    g_appliedScale = 1.0f;
    g_appliedColorblindMode = -1;
    g_appliedDeckRes = false;
    g_fontAtlasScale = 0.0f;
    g_backendReady = false;
    dev_ = nullptr;
}

}
