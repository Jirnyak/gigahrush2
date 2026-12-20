#include "render/vk_renderer.h"

#include "render/mem_tally.h"
#include "render/vk_buffer.h"

#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"
#include "render/vk_swapchain.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace giga::gpu {

namespace {

struct PostPush {
    float params0[4];
    float params1[4];
    float resolution[4];
    float style0[4];
    float style1[4];
};
static_assert(sizeof(PostPush) == 80 && sizeof(PostPush) <= 128,
              "PostPush layout must match post_pass.frag and Vulkan 1.0 128B limit");
static_assert(offsetof(PostPush, params0) == 0 &&
              offsetof(PostPush, style1) == 64,
              "PostPush field offsets must match the Push block in post_pass.frag");

bool read_spv(const std::string& path, std::vector<char>& out) {
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n <= 0 || (n % 4) != 0) {
        std::fclose(f);
        return false;
    }
    out.resize(static_cast<std::size_t>(n));
    const bool ok = std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

bool make_module(VkDevice dev, const std::vector<char>& code, VkShaderModule* m) {
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = code.size();
    ci.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
    return vkCreateShaderModule(dev, &ci, nullptr, m) == VK_SUCCESS;
}

VkDeviceSize align_up(VkDeviceSize v, VkDeviceSize align) {
    if (align <= 1) return v;
    return ((v + align - 1) / align) * align;
}

std::uint32_t find_mem_type(const VulkanDevice& d, std::uint32_t typeBits,
                            VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(d.physical, &mp);
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i))
            && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return UINT32_MAX;
}

void drawable_size(SDL_Window* w, int* pw, int* ph) {
    SDL_GetWindowSizeInPixels(w, pw, ph);
}

VulkanRenderer* gActiveRenderer = nullptr;

VkExtent2D compute_scene_extent(VkExtent2D swapExt, float scale) noexcept {
    if (swapExt.width == 0u || swapExt.height == 0u) return swapExt;
    if (scale >= 0.995f) return swapExt;
    const float clamped = std::clamp(scale, 0.50f, 1.0f);
    auto scale_dim = [clamped](std::uint32_t dim) noexcept -> std::uint32_t {
        std::uint32_t v = static_cast<std::uint32_t>(
            std::lround(static_cast<double>(dim) * static_cast<double>(clamped)));
        v = (v + 1u) & ~1u;
        const std::uint32_t floorDim = dim < 64u ? dim : 64u;
        if (v < floorDim) v = floorDim;
        if (v > dim) v = dim;
        return v;
    };
    return VkExtent2D{scale_dim(swapExt.width), scale_dim(swapExt.height)};
}

}

VkExtent2D VulkanRenderer::active_scene_extent(VkDevice device,
                                               VkExtent2D fallback,
                                               std::uint32_t* outGen) noexcept {
    if (gActiveRenderer != nullptr && gActiveRenderer->dev != nullptr &&
        gActiveRenderer->dev->device == device &&
        gActiveRenderer->sceneExtent_.width > 0u &&
        gActiveRenderer->sceneExtent_.height > 0u) {
        if (outGen != nullptr) *outGen = gActiveRenderer->sceneTargetGen_;
        return gActiveRenderer->sceneExtent_;
    }
    if (outGen != nullptr) *outGen = 0u;
    return fallback;
}

void VulkanRenderer::configure_scale_profile() {
    switch (dev->gpuClass) {
        case GpuClass::Discrete:
            baseRenderScale_ = 1.00f;
            break;
        case GpuClass::AppleTbdr:
            baseRenderScale_ = 0.85f;
            break;
        case GpuClass::Integrated:
            baseRenderScale_ = 0.72f;
            break;
        case GpuClass::Software:
            baseRenderScale_ = 0.67f;
            break;
    }

    if (const char* env = std::getenv("GIGA_RENDER_SCALE"); env != nullptr && *env != '\0') {
        char* end = nullptr;
        const double v = std::strtod(env, &end);
        if (end != env && std::isfinite(v))
            baseRenderScale_ = std::clamp(static_cast<float>(v), 0.50f, 1.00f);
    }

    activeRenderScale_ = 1.00f;
    desiredRenderScale_ = 1.00f;
    scaleProfileApplied_ = false;
    sceneScaleDirty_ = false;

    std::fprintf(stderr,
                 "[render] gpu profile %s: renderScale=%.2f\n",
                 gpu_class_name(dev->gpuClass),
                 static_cast<double>(baseRenderScale_));
}

void VulkanRenderer::update_render_scale_target() {
    if (!swapchain_ || swapchain_->extent.width == 0u ||
        swapchain_->extent.height == 0u)
        return;

    if (shotCleanMode || stereo3d) {
        desiredRenderScale_ = 1.00f;
    } else if (!scaleProfileApplied_) {
        desiredRenderScale_ = baseRenderScale_;
        scaleProfileApplied_ = true;
    } else {
        desiredRenderScale_ = baseRenderScale_;
    }

    const VkExtent2D want =
        compute_scene_extent(swapchain_->extent, desiredRenderScale_);
    if (want.width != sceneExtent_.width || want.height != sceneExtent_.height)
        sceneScaleDirty_ = true;
}

bool VulkanRenderer::apply_scene_scale() {
    if (!dev || dev->device == VK_NULL_HANDLE || !swapchain_) return false;
    if (vkWaitForFences(dev->device, kMaxFramesInFlight, inFlight, VK_TRUE,
                        UINT64_MAX) != VK_SUCCESS)
        return false;
    const float prevScale = activeRenderScale_;
    const VkExtent2D prevExtent = sceneExtent_;
    activeRenderScale_ = (shotCleanMode || stereo3d) ? 1.00f : desiredRenderScale_;
    destroy_scene_framebuffers();
    destroy_scene_targets();
    if (!create_scene_targets() || !create_scene_framebuffers()) {
        activeRenderScale_ = prevScale;
        sceneExtent_ = prevExtent;
        framebufferResized = true;
        return false;
    }
    write_post_descriptor();
    ++sceneTargetGen_;
    sceneScaleDirty_ = false;
    std::fprintf(stderr,
                 "[render] scene scale %.2f -> %ux%u (swapchain %ux%u)\n",
                 static_cast<double>(activeRenderScale_), sceneExtent_.width,
                 sceneExtent_.height, swapchain_->extent.width,
                 swapchain_->extent.height);
    return true;
}

bool VulkanRenderer::init(VulkanDevice& d, SDL_Window* window,
                          const char* shaderDir) {
    if (d.device == VK_NULL_HANDLE || !window || !shaderDir) return false;
    dev = &d;
    configure_scale_profile();
    swapchain_ = new VulkanSwapchain();
    auto setup = [&]() -> bool {
        int w = 0, h = 0;
        drawable_size(window, &w, &h);
        if (!swapchain_->create(d, w, h)) return false;
        if (!create_scene_targets()) return false;
        if (!create_render_pass()) return false;
        if (!create_post_render_pass()) return false;
        if (!create_framebuffers()) return false;
        if (!create_post_descriptors()) return false;
        if (!create_post_pipeline(shaderDir)) return false;
        if (!create_commands()) return false;
        if (!create_frame_sync()) return false;
        if (!create_present_semaphores()) return false;
        return true;
    };
    if (!setup()) {
        destroy();
        return false;
    }
    ++sceneTargetGen_;
    gActiveRenderer = this;
    timer.init(d);
    return true;
}

bool VulkanRenderer::create_render_pass() {
    VkAttachmentDescription color{};
    color.format = hdrFormat;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference ref{};
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription depth{};
    depth.format = depthFormat;
    depth.samples = VK_SAMPLE_COUNT_1_BIT;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference depthRef{};
    depthRef.attachment = 1;
    depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    sub.pDepthStencilAttachment = &depthRef;

    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                           | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT
                           | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                           | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT
                           | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].srcAccessMask = 0;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                            | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    VkAttachmentDescription atts[2] = {color, depth};
    VkRenderPassCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ci.attachmentCount = 2;
    ci.pAttachments = atts;
    ci.subpassCount = 1;
    ci.pSubpasses = &sub;
    ci.dependencyCount = 2;
    ci.pDependencies = deps;
    VK_TRY(vkCreateRenderPass(dev->device, &ci, nullptr, &renderPass));
    return true;
}

bool VulkanRenderer::create_post_render_pass() {
    const bool skipPost = (raster_skip_mask() & kSkipPost) != 0u;
    VkAttachmentDescription color{};
    color.format = swapchain_->format;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = skipPost ? VK_ATTACHMENT_LOAD_OP_CLEAR
                            : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference ref{};
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;

    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.srcAccessMask = 0;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ci.attachmentCount = 1;
    ci.pAttachments = &color;
    ci.subpassCount = 1;
    ci.pSubpasses = &sub;
    ci.dependencyCount = 1;
    ci.pDependencies = &dep;
    VK_TRY(vkCreateRenderPass(dev->device, &ci, nullptr, &postRenderPass));
    return true;
}

bool VulkanRenderer::create_scene_targets() {
    if (!swapchain_ || swapchain_->extent.width == 0 ||
        swapchain_->extent.height == 0)
        return false;
    sceneExtent_ = compute_scene_extent(swapchain_->extent, activeRenderScale_);
    auto build = [&]() -> bool {
        VkMemoryRequirements hdrReq[kMaxFramesInFlight]{};
        VkMemoryRequirements depthReq[kMaxFramesInFlight]{};
        std::uint32_t hdrCommonBits = ~0u;
        std::uint32_t depthCommonBits = ~0u;

        for (int f = 0; f < kMaxFramesInFlight; ++f) {
            VkImageCreateInfo hdrInfo{};
            hdrInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            hdrInfo.imageType = VK_IMAGE_TYPE_2D;
            hdrInfo.extent = {sceneExtent_.width, sceneExtent_.height, 1};
            hdrInfo.mipLevels = 1;
            hdrInfo.arrayLayers = 1;
            hdrInfo.format = hdrFormat;
            hdrInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
            hdrInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            hdrInfo.usage =
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            hdrInfo.samples = VK_SAMPLE_COUNT_1_BIT;
            hdrInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            VK_TRY(vkCreateImage(dev->device, &hdrInfo, nullptr, &hdrImages_[f]));
            vkGetImageMemoryRequirements(dev->device, hdrImages_[f], &hdrReq[f]);
            hdrCommonBits &= hdrReq[f].memoryTypeBits;

            VkImageCreateInfo depthInfo{};
            depthInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            depthInfo.imageType = VK_IMAGE_TYPE_2D;
            depthInfo.extent = {sceneExtent_.width, sceneExtent_.height, 1};
            depthInfo.mipLevels = 1;
            depthInfo.arrayLayers = 1;
            depthInfo.format = depthFormat;
            depthInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
            depthInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            depthInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                              VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
            depthInfo.samples = VK_SAMPLE_COUNT_1_BIT;
            depthInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            VK_TRY(vkCreateImage(dev->device, &depthInfo, nullptr, &depthImages_[f]));
            vkGetImageMemoryRequirements(dev->device, depthImages_[f], &depthReq[f]);
            depthCommonBits &= depthReq[f].memoryTypeBits;
        }

        const std::uint32_t lazyDepthType = find_mem_type(
            *dev, depthCommonBits,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT);
        bool depthBoundLazy = false;
        if (lazyDepthType != UINT32_MAX) {
            VkDeviceSize dOff[kMaxFramesInFlight]{};
            VkDeviceSize dTotal = 0;
            for (int f = 0; f < kMaxFramesInFlight; ++f) {
                dTotal = align_up(dTotal, depthReq[f].alignment);
                dOff[f] = dTotal;
                dTotal += depthReq[f].size;
            }
            VkMemoryAllocateInfo dai{};
            dai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            dai.allocationSize = dTotal;
            dai.memoryTypeIndex = lazyDepthType;
            if (vkAllocateMemory(dev->device, &dai, nullptr, &depthMemory) ==
                VK_SUCCESS) {
                depthLazy_ = true;
                depthTalliedBytes_ = 0;
                for (int f = 0; f < kMaxFramesInFlight; ++f)
                    VK_TRY(vkBindImageMemory(dev->device, depthImages_[f],
                                             depthMemory, dOff[f]));
                depthBoundLazy = true;
            } else {
                depthMemory = VK_NULL_HANDLE;
            }
        }

        const std::uint32_t commonType = depthBoundLazy
            ? UINT32_MAX
            : find_mem_type(*dev, hdrCommonBits & depthCommonBits,
                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        bool sharedOk = false;
        if (commonType != UINT32_MAX) {
            VkDeviceSize hOff[kMaxFramesInFlight]{};
            VkDeviceSize dOff[kMaxFramesInFlight]{};
            VkDeviceSize totalBytes = 0;
            for (int f = 0; f < kMaxFramesInFlight; ++f) {
                totalBytes = align_up(totalBytes, hdrReq[f].alignment);
                hOff[f] = totalBytes;
                totalBytes += hdrReq[f].size;
            }
            for (int f = 0; f < kMaxFramesInFlight; ++f) {
                totalBytes = align_up(totalBytes, depthReq[f].alignment);
                dOff[f] = totalBytes;
                totalBytes += depthReq[f].size;
            }
            VkMemoryAllocateInfo ai{};
            ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            ai.allocationSize = totalBytes;
            ai.memoryTypeIndex = commonType;
            if (vkAllocateMemory(dev->device, &ai, nullptr, &hdrMemory) ==
                VK_SUCCESS) {
                sceneMemShared_ = true;
                depthLazy_ = false;
                hdrTalliedBytes_ = totalBytes;
                depthTalliedBytes_ = 0;
                mem_tally("кадр HDR+depth (swapchain-sized)", hdrTalliedBytes_);
                for (int f = 0; f < kMaxFramesInFlight; ++f) {
                    VK_TRY(vkBindImageMemory(dev->device, hdrImages_[f],
                                             hdrMemory, hOff[f]));
                    VK_TRY(vkBindImageMemory(dev->device, depthImages_[f],
                                             hdrMemory, dOff[f]));
                }
                depthMemory = hdrMemory;
                sharedOk = true;
            } else {
                hdrMemory = VK_NULL_HANDLE;
            }
        }

        if (!sharedOk) {
            const std::uint32_t hdrType = find_mem_type(
                *dev, hdrCommonBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (hdrType == UINT32_MAX) {
                std::fprintf(stderr,
                             "[vk] no DEVICE_LOCAL memory type for HDR target\n");
                return false;
            }
            VkDeviceSize hOff[kMaxFramesInFlight]{};
            VkDeviceSize hdrTotal = 0;
            for (int f = 0; f < kMaxFramesInFlight; ++f) {
                hdrTotal = align_up(hdrTotal, hdrReq[f].alignment);
                hOff[f] = hdrTotal;
                hdrTotal += hdrReq[f].size;
            }
            VkMemoryAllocateInfo hdrAi{};
            hdrAi.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            hdrAi.allocationSize = hdrTotal;
            hdrAi.memoryTypeIndex = hdrType;
            VK_TRY(vkAllocateMemory(dev->device, &hdrAi, nullptr, &hdrMemory));
            sceneMemShared_ = false;
            hdrTalliedBytes_ = hdrTotal;
            mem_tally("кадр HDR (swapchain-sized)", hdrTalliedBytes_);
            for (int f = 0; f < kMaxFramesInFlight; ++f)
                VK_TRY(vkBindImageMemory(dev->device, hdrImages_[f], hdrMemory,
                                         hOff[f]));

            if (!depthBoundLazy) {
                const std::uint32_t depthType = find_mem_type(
                    *dev, depthCommonBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
                if (depthType == UINT32_MAX) {
                    std::fprintf(
                        stderr,
                        "[vk] no DEVICE_LOCAL memory type for depth target\n");
                    return false;
                }
                VkDeviceSize dOff[kMaxFramesInFlight]{};
                VkDeviceSize dTotal = 0;
                for (int f = 0; f < kMaxFramesInFlight; ++f) {
                    dTotal = align_up(dTotal, depthReq[f].alignment);
                    dOff[f] = dTotal;
                    dTotal += depthReq[f].size;
                }
                VkMemoryAllocateInfo depthAi{};
                depthAi.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
                depthAi.allocationSize = dTotal;
                depthAi.memoryTypeIndex = depthType;
                VK_TRY(vkAllocateMemory(dev->device, &depthAi, nullptr,
                                        &depthMemory));
                depthLazy_ = false;
                depthTalliedBytes_ = dTotal;
                mem_tally("буфер глубины", depthTalliedBytes_);
                for (int f = 0; f < kMaxFramesInFlight; ++f)
                    VK_TRY(vkBindImageMemory(dev->device, depthImages_[f],
                                             depthMemory, dOff[f]));
            }
        }

        if (hdrSampler == VK_NULL_HANDLE) {
            VkSamplerCreateInfo sci{};
            sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            sci.magFilter = VK_FILTER_LINEAR;
            sci.minFilter = VK_FILTER_LINEAR;
            sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            VK_TRY(vkCreateSampler(dev->device, &sci, nullptr, &hdrSampler));
        }

        for (int f = 0; f < kMaxFramesInFlight; ++f) {
            VkImageViewCreateInfo hdrVi{};
            hdrVi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            hdrVi.image = hdrImages_[f];
            hdrVi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            hdrVi.format = hdrFormat;
            hdrVi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            hdrVi.subresourceRange.levelCount = 1;
            hdrVi.subresourceRange.layerCount = 1;
            VK_TRY(vkCreateImageView(dev->device, &hdrVi, nullptr, &hdrViews_[f]));

            VkImageViewCreateInfo depthVi{};
            depthVi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            depthVi.image = depthImages_[f];
            depthVi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            depthVi.format = depthFormat;
            depthVi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            depthVi.subresourceRange.levelCount = 1;
            depthVi.subresourceRange.layerCount = 1;
            VK_TRY(vkCreateImageView(dev->device, &depthVi, nullptr,
                                     &depthViews_[f]));
        }
        hdrImage = hdrImages_[0];
        hdrView = hdrViews_[0];
        depthImage = depthImages_[0];
        depthView = depthViews_[0];
        return true;
    };
    if (!build()) {
        destroy_scene_targets();
        return false;
    }
    return true;
}

void VulkanRenderer::destroy_scene_targets() {
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        boundPostHdrViews_[f] = VK_NULL_HANDLE;
        if (depthViews_[f]) {
            vkDestroyImageView(dev->device, depthViews_[f], nullptr);
            depthViews_[f] = VK_NULL_HANDLE;
        }
        if (hdrViews_[f]) {
            vkDestroyImageView(dev->device, hdrViews_[f], nullptr);
            hdrViews_[f] = VK_NULL_HANDLE;
        }
        if (depthImages_[f]) {
            vkDestroyImage(dev->device, depthImages_[f], nullptr);
            depthImages_[f] = VK_NULL_HANDLE;
        }
        if (hdrImages_[f]) {
            vkDestroyImage(dev->device, hdrImages_[f], nullptr);
            hdrImages_[f] = VK_NULL_HANDLE;
        }
    }
    hdrImage = VK_NULL_HANDLE;
    hdrView = VK_NULL_HANDLE;
    depthImage = VK_NULL_HANDLE;
    depthView = VK_NULL_HANDLE;
    if (sceneMemShared_) {
        if (hdrMemory) {
            if (hdrTalliedBytes_ != 0) {
                mem_untally("кадр HDR+depth (swapchain-sized)", hdrTalliedBytes_);
                hdrTalliedBytes_ = 0;
            }
            vkFreeMemory(dev->device, hdrMemory, nullptr);
        }
        hdrMemory = VK_NULL_HANDLE;
        depthMemory = VK_NULL_HANDLE;
        depthTalliedBytes_ = 0;
        sceneMemShared_ = false;
        depthLazy_ = false;
    } else {
        if (depthMemory) {
            if (depthTalliedBytes_ != 0) {
                mem_untally("буфер глубины", depthTalliedBytes_);
                depthTalliedBytes_ = 0;
            }
            vkFreeMemory(dev->device, depthMemory, nullptr);
            depthMemory = VK_NULL_HANDLE;
        }
        if (hdrMemory) {
            if (hdrTalliedBytes_ != 0) {
                mem_untally("кадр HDR (swapchain-sized)", hdrTalliedBytes_);
                hdrTalliedBytes_ = 0;
            }
            vkFreeMemory(dev->device, hdrMemory, nullptr);
            hdrMemory = VK_NULL_HANDLE;
        }
        depthLazy_ = false;
    }
}

bool VulkanRenderer::create_scene_framebuffers() {
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        VkImageView att[2] = {hdrViews_[f], depthViews_[f]};
        VkFramebufferCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        ci.renderPass = renderPass;
        ci.attachmentCount = 2;
        ci.pAttachments = att;
        ci.width = sceneExtent_.width;
        ci.height = sceneExtent_.height;
        ci.layers = 1;
        VK_TRY(vkCreateFramebuffer(dev->device, &ci, nullptr,
                                   &sceneFramebuffers_[f]));
    }
    return true;
}

void VulkanRenderer::destroy_scene_framebuffers() {
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        if (sceneFramebuffers_[f]) {
            vkDestroyFramebuffer(dev->device, sceneFramebuffers_[f], nullptr);
            sceneFramebuffers_[f] = VK_NULL_HANDLE;
        }
    }
}

bool VulkanRenderer::create_framebuffers() {
    auto build = [&]() -> bool {
        if (!create_scene_framebuffers()) return false;
        postFramebuffers_.assign(swapchain_->views.size(), VK_NULL_HANDLE);
        for (std::size_t i = 0; i < swapchain_->views.size(); ++i) {
            VkFramebufferCreateInfo ci{};
            ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            ci.renderPass = postRenderPass;
            ci.attachmentCount = 1;
            ci.pAttachments = &swapchain_->views[i];
            ci.width = swapchain_->extent.width;
            ci.height = swapchain_->extent.height;
            ci.layers = 1;
            VK_TRY(vkCreateFramebuffer(dev->device, &ci, nullptr, &postFramebuffers_[i]));
        }
        return true;
    };
    if (!build()) {
        destroy_framebuffers();
        return false;
    }
    return true;
}

void VulkanRenderer::destroy_framebuffers() {
    destroy_scene_framebuffers();
    for (auto fb : postFramebuffers_)
        if (fb) vkDestroyFramebuffer(dev->device, fb, nullptr);
    postFramebuffers_.clear();
}

bool VulkanRenderer::create_post_descriptors() {
    VkDescriptorSetLayoutBinding b{};
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo lci{};
    lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    lci.bindingCount = 1;
    lci.pBindings = &b;
    VK_TRY(vkCreateDescriptorSetLayout(dev->device, &lci, nullptr, &postSetLayout_));

    VkDescriptorPoolSize ps{};
    ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps.descriptorCount = static_cast<std::uint32_t>(kMaxFramesInFlight);
    VkDescriptorPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pci.maxSets = static_cast<std::uint32_t>(kMaxFramesInFlight);
    pci.poolSizeCount = 1;
    pci.pPoolSizes = &ps;
    VK_TRY(vkCreateDescriptorPool(dev->device, &pci, nullptr, &postPool_));

    VkDescriptorSetLayout layouts[kMaxFramesInFlight]{};
    for (int f = 0; f < kMaxFramesInFlight; ++f) layouts[f] = postSetLayout_;
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = postPool_;
    ai.descriptorSetCount = static_cast<std::uint32_t>(kMaxFramesInFlight);
    ai.pSetLayouts = layouts;
    VK_TRY(vkAllocateDescriptorSets(dev->device, &ai, postSets_));

    write_post_descriptor();
    return true;
}

void VulkanRenderer::write_post_descriptor() {
    if (hdrSampler == VK_NULL_HANDLE) return;
    VkDescriptorImageInfo ii[kMaxFramesInFlight]{};
    VkWriteDescriptorSet w[kMaxFramesInFlight]{};
    std::uint32_t wn = 0;
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        if (postSets_[f] == VK_NULL_HANDLE || hdrViews_[f] == VK_NULL_HANDLE ||
            hdrViews_[f] == boundPostHdrViews_[f])
            continue;
        ii[wn].sampler = hdrSampler;
        ii[wn].imageView = hdrViews_[f];
        ii[wn].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        w[wn].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[wn].dstSet = postSets_[f];
        w[wn].dstBinding = 0;
        w[wn].descriptorCount = 1;
        w[wn].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[wn].pImageInfo = &ii[wn];
        boundPostHdrViews_[f] = hdrViews_[f];
        ++wn;
    }
    if (wn > 0u)
        vkUpdateDescriptorSets(dev->device, wn, w, 0, nullptr);
}

bool VulkanRenderer::create_post_pipeline(const char* shaderDir) {
    if (!shaderDir ||
        dev->props.limits.maxPushConstantsSize < sizeof(PostPush))
        return false;
    std::vector<char> vsrc, fsrc;
    const std::string dir(shaderDir);
    if (!read_spv(dir + "/post_pass.vert.spv", vsrc)) return false;
    if (!read_spv(dir + "/post_pass.frag.spv", fsrc)) return false;

    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    if (!make_module(dev->device, vsrc, &vs)) return false;
    if (!make_module(dev->device, fsrc, &fs)) {
        vkDestroyShaderModule(dev->device, vs, nullptr);
        return false;
    }

    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.size = sizeof(PostPush);

    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &postSetLayout_;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    const VkResult lr =
        vkCreatePipelineLayout(dev->device, &plci, nullptr, &postLayout_);
    if (lr != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] post pipeline layout failed: %s (%d)\n",
                     vk_result_str(lr), static_cast<int>(lr));
        vkDestroyShaderModule(dev->device, vs, nullptr);
        vkDestroyShaderModule(dev->device, fs, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vin{};
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vps{};
    vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vps.viewportCount = 1;
    vps.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                         | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vin;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vps;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &ds;
    ci.layout = postLayout_;
    ci.renderPass = postRenderPass;
    const VkResult pr = vkCreateGraphicsPipelines(
        dev->device, VK_NULL_HANDLE, 1, &ci, nullptr, &postPipeline_);
    vkDestroyShaderModule(dev->device, vs, nullptr);
    vkDestroyShaderModule(dev->device, fs, nullptr);
    if (pr != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] post graphics pipeline failed: %s (%d)\n",
                     vk_result_str(pr), static_cast<int>(pr));
        return false;
    }
    return true;
}

bool VulkanRenderer::create_commands() {
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = dev->families.graphics;
    VK_TRY(vkCreateCommandPool(dev->device, &pci, nullptr, &cmdPool));

    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = cmdPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = kMaxFramesInFlight;
    VK_TRY(vkAllocateCommandBuffers(dev->device, &ai, cmd));
    return true;
}

bool VulkanRenderer::create_frame_sync() {
    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        VK_TRY(vkCreateSemaphore(dev->device, &sci, nullptr, &imageAvailable[i]));
        VK_TRY(vkCreateFence(dev->device, &fci, nullptr, &inFlight[i]));
    }
    return true;
}

bool VulkanRenderer::recreate_image_available_semaphores() {
    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        if (imageAvailable[i]) {
            vkDestroySemaphore(dev->device, imageAvailable[i], nullptr);
            imageAvailable[i] = VK_NULL_HANDLE;
        }
        VK_TRY(vkCreateSemaphore(dev->device, &sci, nullptr, &imageAvailable[i]));
    }
    return true;
}

bool VulkanRenderer::create_present_semaphores() {
    auto build = [&]() -> bool {
        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        renderFinished.assign(swapchain_->images.size(), VK_NULL_HANDLE);
        for (auto& s : renderFinished)
            VK_TRY(vkCreateSemaphore(dev->device, &sci, nullptr, &s));
        imagesInFlight.assign(swapchain_->images.size(), VK_NULL_HANDLE);
        return true;
    };
    if (!build()) {
        destroy_present_semaphores();
        return false;
    }
    return true;
}

void VulkanRenderer::destroy_present_semaphores() {
    for (auto s : renderFinished)
        if (s) vkDestroySemaphore(dev->device, s, nullptr);
    renderFinished.clear();
    imagesInFlight.clear();
}

namespace {

bool frame_ok(VkResult r, bool& lost, const char* what) {
    if (r == VK_SUCCESS) return true;
    if (r == VK_ERROR_DEVICE_LOST) lost = true;
    std::fprintf(stderr, "[vk] %s failed: %s\n", what, vk_result_str(r));
    return false;
}

}

bool VulkanRenderer::acquire_frame(SDL_Window* window) {
    if (deviceLost || !dev || dev->device == VK_NULL_HANDLE || !swapchain_ || !window)
        return false;
    int w = 0, h = 0;
    drawable_size(window, &w, &h);
    if (w <= 0 || h <= 0) return false;

    if (imageAcquired_) framebufferResized = true;
    if (imagesInFlight.empty() || swapchain_->handle == VK_NULL_HANDLE ||
        framebufferResized) {
        if (!recreate(window)) {
            std::fprintf(stderr, "[vk] пересоздание свапчейна отказало — кадр "
                                 "пропущен, попытка повторится\n");
            return false;
        }
        if (imagesInFlight.empty() || swapchain_->handle == VK_NULL_HANDLE ||
            framebufferResized)
            return false;
    }
    if (sceneScaleDirty_) {
        if (!apply_scene_scale()) return false;
    }
    if (!frame_ok(vkWaitForFences(dev->device, 1, &inFlight[currentFrame], VK_TRUE,
                                  UINT64_MAX),
                  deviceLost, "vkWaitForFences(inFlight)"))
        return false;

    timer.collect(currentFrame);

    VkResult acq = vkAcquireNextImageKHR(
        dev->device, swapchain_->handle, UINT64_MAX,
        imageAvailable[currentFrame], VK_NULL_HANDLE, &currentImageIndex);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        if (!recreate(window))
            std::fprintf(stderr, "[vk] пересоздание свапчейна отказало "
                                 "(OUT_OF_DATE на acquire)\n");
        return false;
    }
    if (acq == VK_SUBOPTIMAL_KHR) {
        framebufferResized = true;
    } else if (!frame_ok(acq, deviceLost, "acquire")) {
        return false;
    }
    imageAcquired_ = true;
    if (currentImageIndex >= imagesInFlight.size() ||
        currentImageIndex >= renderFinished.size()) {
        framebufferResized = true;
        return false;
    }

    if (imagesInFlight[currentImageIndex] != VK_NULL_HANDLE &&
        imagesInFlight[currentImageIndex] != inFlight[currentFrame]) {
        if (!frame_ok(vkWaitForFences(dev->device, 1,
                                      &imagesInFlight[currentImageIndex], VK_TRUE,
                                      UINT64_MAX),
                      deviceLost, "vkWaitForFences(image)")) {
            if (!deviceLost) framebufferResized = true;
            return false;
        }
    }
    imagesInFlight[currentImageIndex] = inFlight[currentFrame];

    VkCommandBuffer c = cmd[currentFrame];
    if (!frame_ok(vkResetCommandBuffer(c, 0), deviceLost,
                  "vkResetCommandBuffer")) {
        if (!deviceLost) framebufferResized = true;
        return false;
    }
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (!frame_ok(vkBeginCommandBuffer(c, &bi), deviceLost,
                  "vkBeginCommandBuffer")) {
        if (!deviceLost) framebufferResized = true;
        return false;
    }
    inScenePass_ = false;
    inPostPass_ = false;
    return true;
}

void VulkanRenderer::begin_render_pass(float r, float g, float b) {
    if (sceneFramebuffers_[currentFrame] == VK_NULL_HANDLE) return;
    VkCommandBuffer c = cmd[currentFrame];
    VkClearValue clears[2]{};
    clears[0].color.float32[0] = r;
    clears[0].color.float32[1] = g;
    clears[0].color.float32[2] = b;
    clears[0].color.float32[3] = 1.0f;
    clears[1].depthStencil.depth = 1.0f;
    clears[1].depthStencil.stencil = 0;

    VkRenderPassBeginInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = renderPass;
    rp.framebuffer = sceneFramebuffers_[currentFrame];
    rp.renderArea.offset = {0, 0};
    rp.renderArea.extent = sceneExtent_;
    rp.clearValueCount = 2;
    rp.pClearValues = clears;
    vkCmdBeginRenderPass(c, &rp, VK_SUBPASS_CONTENTS_INLINE);
    inScenePass_ = true;

    VkViewport vp{};
    vp.x = 0.0f; vp.y = 0.0f;
    vp.width = static_cast<float>(sceneExtent_.width);
    vp.height = static_cast<float>(sceneExtent_.height);
    vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
    vkCmdSetViewport(c, 0, 1, &vp);
    VkRect2D sc{};
    sc.offset = {0, 0};
    sc.extent = sceneExtent_;
    vkCmdSetScissor(c, 0, 1, &sc);
}

bool VulkanRenderer::begin_frame_cmd(SDL_Window* window) {
    if (!acquire_frame(window)) return false;
    timer.frame_begin(cmd[currentFrame], currentFrame);
    return true;
}

void VulkanRenderer::begin_pass(float r, float g, float b) {
    begin_render_pass(r, g, b);
}

bool VulkanRenderer::begin_frame(SDL_Window* window, float r, float g, float b) {
    if (!begin_frame_cmd(window)) return false;
    begin_pass(r, g, b);
    return true;
}

void VulkanRenderer::begin_post_pass() {
    VkCommandBuffer c = cmd[currentFrame];
    if (inScenePass_) {
        vkCmdEndRenderPass(c);
        inScenePass_ = false;
    }
    if (currentImageIndex >= postFramebuffers_.size() ||
        postFramebuffers_[currentImageIndex] == VK_NULL_HANDLE)
        return;

    const std::uint32_t skip = raster_skip_mask();
    const bool skipPost = (skip & kSkipPost) != 0u;

    VkClearValue clear{};
    clear.color.float32[3] = 1.0f;
    VkRenderPassBeginInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = postRenderPass;
    rp.framebuffer = postFramebuffers_[currentImageIndex];
    rp.renderArea.offset = {0, 0};
    rp.renderArea.extent = swapchain_->extent;
    rp.clearValueCount = skipPost ? 1u : 0u;
    rp.pClearValues = skipPost ? &clear : nullptr;
    vkCmdBeginRenderPass(c, &rp, VK_SUBPASS_CONTENTS_INLINE);
    inPostPass_ = true;

    VkViewport vp{};
    vp.width = static_cast<float>(swapchain_->extent.width);
    vp.height = static_cast<float>(swapchain_->extent.height);
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(c, 0, 1, &vp);
    VkRect2D sc{};
    sc.extent = swapchain_->extent;
    vkCmdSetScissor(c, 0, 1, &sc);

    if (skipPost) return;

    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipeline_);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, postLayout_, 0, 1,
                            &postSets_[currentFrame], 0, nullptr);

    PostPush push{};
    const float effScanAmp = shotCleanMode ? 0.0f : std::clamp(scanlineAmp, 0.0f, 2.0f);
    const float effAberAmp = shotCleanMode ? 0.0f : std::clamp(aberrationAmp, 0.0f, 2.0f);
    const float effVigAmp = std::clamp(vignetteAmp, 0.0f, 2.0f);
    const float effGamma = std::clamp(gammaLift, 0.70f, 1.45f);
    const std::uint32_t styleFlags =
        (safeNoFlicker ? 1u : 0u) | (shotCleanMode ? 2u : 0u);
    const bool crtActive =
        crtEnabled && !stereo3d && !shotCleanMode && ((skip & kSkipCrt) == 0u);
    push.params0[0] = static_cast<float>(SDL_GetTicks()) / 1000.0f;
    push.params0[1] = 0.0f;
    push.params0[2] = crtActive ? 1.0f : 0.0f;
    push.params0[3] = chromaticAberration * effAberAmp;
    push.params1[0] = crtActive ? crtCurvature : 0.0f;
    push.params1[1] = scanlineIntensity * effScanAmp;
    push.params1[2] = vignettePower * effVigAmp;
    push.params1[3] = crtActive ? phosphorWash : 0.0f;
    push.resolution[0] = vp.width;
    push.resolution[1] = vp.height;
    push.resolution[2] = vp.width > 0.0f ? 1.0f / vp.width : 0.0f;
    push.resolution[3] = vp.height > 0.0f ? 1.0f / vp.height : 0.0f;
    push.style0[0] = 0.0f;
    push.style0[1] = effGamma;
    push.style0[2] = std::clamp(psi01, 0.0f, 1.0f);
    push.style0[3] = static_cast<float>(styleFlags);
    push.style1[0] = (crtActive && effScanAmp > 0.01f) ? 1.0f : 0.0f;
    push.style1[1] = effAberAmp;
    push.style1[2] = 0.0f;
    push.style1[3] = 0.0f;
    vkCmdPushConstants(c, postLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(PostPush), &push);
    vkCmdDraw(c, 3, 1, 0, 0);
}

bool VulkanRenderer::end_frame(SDL_Window* window) {
    VkCommandBuffer c = cmd[currentFrame];
    if (inPostPass_) {
        vkCmdEndRenderPass(c);
        inPostPass_ = false;
    } else if (inScenePass_) {
        vkCmdEndRenderPass(c);
        inScenePass_ = false;
    }

    bool captureRecorded = false;
    if (captureTo_ != VK_NULL_HANDLE &&
        (!swapchain_->supportsTransferSrc ||
         currentImageIndex >= swapchain_->images.size() ||
         swapchain_->extent.width != captureExtent_.width ||
         swapchain_->extent.height != captureExtent_.height)) {
        std::fprintf(stderr,
                     "[shot] capture dropped: swapchain %ux%u (transferSrc=%d) != "
                     "requested %ux%u\n",
                     swapchain_->extent.width, swapchain_->extent.height,
                     swapchain_->supportsTransferSrc ? 1 : 0,
                     captureExtent_.width, captureExtent_.height);
        clear_capture();
    }
    if (captureTo_ != VK_NULL_HANDLE) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = swapchain_->images[currentImageIndex];
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &b);

        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {swapchain_->extent.width, swapchain_->extent.height, 1};
        vkCmdCopyImageToBuffer(c, swapchain_->images[currentImageIndex],
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, captureTo_, 1,
                               &region);

        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b.srcAccessMask = 0;
        b.dstAccessMask = 0;
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &b);
        captureRecorded = true;
    }

    timer.frame_end(c);
    if (!frame_ok(vkEndCommandBuffer(c), deviceLost, "vkEndCommandBuffer")) {
        if (!deviceLost) framebufferResized = true;
        return false;
    }

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &imageAvailable[currentFrame];
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &c;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &renderFinished[currentImageIndex];
    if (!frame_ok(vkResetFences(dev->device, 1, &inFlight[currentFrame]), deviceLost,
                  "vkResetFences")) {
        if (!deviceLost) framebufferResized = true;
        return false;
    }
    if (!frame_ok(vkQueueSubmit(dev->graphicsQueue, 1, &si, inFlight[currentFrame]),
                  deviceLost, "vkQueueSubmit")) {
        if (!deviceLost) {
            if (!frame_ok(vkDeviceWaitIdle(dev->device), deviceLost, "vkDeviceWaitIdle"))
                return false;
            if (currentImageIndex < imagesInFlight.size())
                imagesInFlight[currentImageIndex] = VK_NULL_HANDLE;
            vkDestroyFence(dev->device, inFlight[currentFrame], nullptr);
            inFlight[currentFrame] = VK_NULL_HANDLE;
            VkFenceCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (vkCreateFence(dev->device, &fci, nullptr,
                              &inFlight[currentFrame]) != VK_SUCCESS)
                deviceLost = true;
            else
                framebufferResized = true;
        }
        return false;
    }
    imageAcquired_ = false;
    timer.frame_submitted();
    if (captureRecorded) captureDone_ = true;

    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &renderFinished[currentImageIndex];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_->handle;
    pi.pImageIndices = &currentImageIndex;
    VkResult pr = vkQueuePresentKHR(dev->presentQueue, &pi);

    currentFrame =
        (currentFrame + 1u) % static_cast<std::uint32_t>(kMaxFramesInFlight);
    update_render_scale_target();

    if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR
        || framebufferResized) {
        if (!recreate(window)) {
            std::fprintf(stderr, "[vk] пересоздание свапчейна отказало "
                                 "(%s на present)\n", vk_result_str(pr));
            return false;
        }
    } else if (pr != VK_SUCCESS) {
        if (pr == VK_ERROR_DEVICE_LOST) deviceLost = true;
        std::fprintf(stderr, "[vk] present failed: %s\n", vk_result_str(pr));
        return false;
    }
    return true;
}

bool VulkanRenderer::recreate(SDL_Window* window) {
    if (deviceLost || !dev || dev->device == VK_NULL_HANDLE || !swapchain_ || !window)
        return false;
    int w = 0, h = 0;
    drawable_size(window, &w, &h);
    if (w <= 0 || h <= 0) {
        framebufferResized = true;
        return true;
    }

    VkSurfaceCapabilitiesKHR caps{};
    const VkResult cr =
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(dev->physical, dev->surface, &caps);
    if (cr != VK_SUCCESS) {
        if (cr == VK_ERROR_DEVICE_LOST) deviceLost = true;
        return false;
    }
    if (caps.maxImageExtent.width == 0 || caps.maxImageExtent.height == 0 ||
        (caps.currentExtent.width != UINT32_MAX &&
         (caps.currentExtent.width == 0 || caps.currentExtent.height == 0))) {
        framebufferResized = true;
        return true;
    }

    if (!frame_ok(vkDeviceWaitIdle(dev->device), deviceLost, "vkDeviceWaitIdle"))
        return false;
    auto teardown_dependents = [&]() {
        destroy_present_semaphores();
        destroy_framebuffers();
        destroy_scene_targets();
    };
    const VkFormat oldFormat = swapchain_->format;
    teardown_dependents();
    if (imageAcquired_) {
        if (!recreate_image_available_semaphores()) {
            swapchain_->destroy(*dev);
            framebufferResized = true;
            return false;
        }
        imageAcquired_ = false;
    }
    activeRenderScale_ =
        (shotCleanMode || stereo3d)
            ? 1.00f
            : (scaleProfileApplied_ ? desiredRenderScale_ : 1.00f);
    if (!swapchain_->create(*dev, w, h) || !create_scene_targets() ||
        !create_framebuffers() || !create_present_semaphores()) {
        teardown_dependents();
        swapchain_->destroy(*dev);
        framebufferResized = true;
        return false;
    }
    if (oldFormat != VK_FORMAT_UNDEFINED && swapchain_->format != oldFormat) {
        std::fprintf(stderr,
                     "[vk] warning: swapchain format changed %d -> %d on recreate\n",
                     static_cast<int>(oldFormat),
                     static_cast<int>(swapchain_->format));
    }
    write_post_descriptor();
    ++sceneTargetGen_;
    sceneScaleDirty_ = false;
    framebufferResized = false;
    inScenePass_ = false;
    inPostPass_ = false;
    currentFrame = 0;
    return true;
}

void VulkanRenderer::destroy() {
    if (!dev) return;
    if (dev->device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(dev->device);
        timer.destroy();
        destroy_present_semaphores();
        for (int i = 0; i < kMaxFramesInFlight; ++i) {
            if (imageAvailable[i]) vkDestroySemaphore(dev->device, imageAvailable[i], nullptr);
            if (inFlight[i]) vkDestroyFence(dev->device, inFlight[i], nullptr);
            imageAvailable[i] = VK_NULL_HANDLE;
            inFlight[i] = VK_NULL_HANDLE;
            cmd[i] = VK_NULL_HANDLE;
        }
        if (cmdPool) { vkDestroyCommandPool(dev->device, cmdPool, nullptr); cmdPool = VK_NULL_HANDLE; }
        destroy_framebuffers();
        destroy_scene_targets();
        if (postPipeline_) { vkDestroyPipeline(dev->device, postPipeline_, nullptr); postPipeline_ = VK_NULL_HANDLE; }
        if (postLayout_) { vkDestroyPipelineLayout(dev->device, postLayout_, nullptr); postLayout_ = VK_NULL_HANDLE; }
        if (postPool_) { vkDestroyDescriptorPool(dev->device, postPool_, nullptr); postPool_ = VK_NULL_HANDLE; }
        if (postSetLayout_) { vkDestroyDescriptorSetLayout(dev->device, postSetLayout_, nullptr); postSetLayout_ = VK_NULL_HANDLE; }
        if (hdrSampler) { vkDestroySampler(dev->device, hdrSampler, nullptr); hdrSampler = VK_NULL_HANDLE; }
        if (postRenderPass) { vkDestroyRenderPass(dev->device, postRenderPass, nullptr); postRenderPass = VK_NULL_HANDLE; }
        if (renderPass) { vkDestroyRenderPass(dev->device, renderPass, nullptr); renderPass = VK_NULL_HANDLE; }
    }
    if (gActiveRenderer == this) gActiveRenderer = nullptr;
    if (swapchain_) {
        swapchain_->destroy(*dev);
        delete swapchain_;
        swapchain_ = nullptr;
    }
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        postSets_[f] = VK_NULL_HANDLE;
        boundPostHdrViews_[f] = VK_NULL_HANDLE;
    }
    sceneExtent_ = {0, 0};
    baseRenderScale_ = 1.0f;
    activeRenderScale_ = 1.0f;
    desiredRenderScale_ = 1.0f;
    scaleProfileApplied_ = false;
    sceneScaleDirty_ = false;
    sceneTargetGen_ = 0u;
    captureTo_ = VK_NULL_HANDLE;
    captureDone_ = false;
    imageAcquired_ = false;
    inScenePass_ = false;
    inPostPass_ = false;
    sceneMemShared_ = false;
    depthLazy_ = false;
    currentFrame = 0;
    currentImageIndex = 0;
    framebufferResized = false;
    deviceLost = false;
    dev = nullptr;
}

}
