#include "render/vk_swapchain.h"

#include "render/vk_common.h"
#include "render/vk_device.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace giga::gpu {

namespace {

bool choose_format(VkPhysicalDevice pd, VkSurfaceKHR s,
                   VkSurfaceFormatKHR* out) {
    std::uint32_t n = 0;
    VK_TRY(vkGetPhysicalDeviceSurfaceFormatsKHR(pd, s, &n, nullptr));
    std::vector<VkSurfaceFormatKHR> f(n);
    if (n > 0) {
        const VkResult r = vkGetPhysicalDeviceSurfaceFormatsKHR(pd, s, &n, f.data());
        if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
            std::fprintf(stderr, "[vk] vkGetPhysicalDeviceSurfaceFormatsKHR failed: %s (%d)\n",
                         vk_result_str(r), static_cast<std::int32_t>(r));
            return false;
        }
        f.resize(n);
    }
    for (const auto& x : f)
        if (x.format == VK_FORMAT_B8G8R8A8_UNORM
            && x.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            *out = x;
            return true;
        }
    if (!f.empty()) {
        *out = f[0];
        return true;
    }
    *out = VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM,
                              VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    return true;
}

PresentPolicy resolve_present_policy(PresentPolicy fallback) {
    const char* e = std::getenv("GIGA_VSYNC");
    if (!e || !*e) return fallback;
    if (std::strcmp(e, "0") == 0 || std::strcmp(e, "off") == 0 ||
        std::strcmp(e, "immediate") == 0)
        return PresentPolicy::Immediate;
    if (std::strcmp(e, "fifo") == 0 || std::strcmp(e, "strict") == 0)
        return PresentPolicy::StrictVsync;
    if (std::strcmp(e, "1") == 0 || std::strcmp(e, "on") == 0 ||
        std::strcmp(e, "mailbox") == 0)
        return PresentPolicy::LowLatencyVsync;
    return fallback;
}

VkPresentModeKHR choose_present_mode(VkPhysicalDevice pd, VkSurfaceKHR s,
                                     PresentPolicy policy) {
    std::uint32_t n = 0;
    if (vkGetPhysicalDeviceSurfacePresentModesKHR(pd, s, &n, nullptr) != VK_SUCCESS ||
        n == 0)
        return VK_PRESENT_MODE_FIFO_KHR;
    std::vector<VkPresentModeKHR> modes(n);
    const VkResult r =
        vkGetPhysicalDeviceSurfacePresentModesKHR(pd, s, &n, modes.data());
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return VK_PRESENT_MODE_FIFO_KHR;
    modes.resize(n);
    auto has = [&modes](VkPresentModeKHR want) {
        return std::find(modes.begin(), modes.end(), want) != modes.end();
    };
    const PresentPolicy eff = resolve_present_policy(policy);
    if (eff == PresentPolicy::Immediate) {
        if (has(VK_PRESENT_MODE_IMMEDIATE_KHR)) return VK_PRESENT_MODE_IMMEDIATE_KHR;
        if (has(VK_PRESENT_MODE_MAILBOX_KHR)) return VK_PRESENT_MODE_MAILBOX_KHR;
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    if (eff == PresentPolicy::LowLatencyVsync) {
        if (has(VK_PRESENT_MODE_MAILBOX_KHR)) return VK_PRESENT_MODE_MAILBOX_KHR;
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

const char* present_mode_name(VkPresentModeKHR m) {
    switch (m) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR: return "IMMEDIATE";
    case VK_PRESENT_MODE_MAILBOX_KHR:   return "MAILBOX";
    case VK_PRESENT_MODE_FIFO_KHR:      return "FIFO";
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "FIFO_RELAXED";
    default: return "OTHER";
    }
}

VkCompositeAlphaFlagBitsKHR choose_composite_alpha(
    VkCompositeAlphaFlagsKHR supported) {
    constexpr VkCompositeAlphaFlagBitsKHR kOrder[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
    };
    for (const auto bit : kOrder) {
        if ((supported & bit) != 0) return bit;
    }
    return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
}

} // namespace

bool VulkanSwapchain::create(const VulkanDevice& d, int fbWidth, int fbHeight) {
    if (d.device == VK_NULL_HANDLE || d.physical == VK_NULL_HANDLE
        || d.surface == VK_NULL_HANDLE)
        return false;

    VkSurfaceCapabilitiesKHR caps{};
    VK_TRY(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(d.physical, d.surface,
                                                     &caps));

    if (caps.maxImageExtent.width == 0 || caps.maxImageExtent.height == 0 ||
        caps.minImageExtent.width > caps.maxImageExtent.width ||
        caps.minImageExtent.height > caps.maxImageExtent.height)
        return false;

    VkExtent2D nextExtent{};
    if (caps.currentExtent.width != UINT32_MAX) {
        nextExtent = caps.currentExtent;
    } else {
        if (fbWidth <= 0 || fbHeight <= 0) return false;
        nextExtent.width = std::clamp(static_cast<std::uint32_t>(fbWidth),
                                      caps.minImageExtent.width,
                                      caps.maxImageExtent.width);
        nextExtent.height = std::clamp(static_cast<std::uint32_t>(fbHeight),
                                       caps.minImageExtent.height,
                                       caps.maxImageExtent.height);
    }
    if (nextExtent.width == 0 || nextExtent.height == 0) return false;
    if ((caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0)
        return false;

    VkSurfaceFormatKHR sf{};
    if (!choose_format(d.physical, d.surface, &sf)) return false;

    const VkPresentModeKHR chosenMode =
        choose_present_mode(d.physical, d.surface, presentPolicy);

    std::uint32_t imageCount = caps.minImageCount < 3u
                                   ? caps.minImageCount + 1u
                                   : caps.minImageCount;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount)
        imageCount = caps.maxImageCount;
    if (imageCount < caps.minImageCount)
        imageCount = caps.minImageCount;

    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    const bool xferSrc =
        (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    if (xferSrc) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    } else {
        std::fprintf(stderr,
                     "[render] swapchain lacks TRANSFER_SRC_BIT; screenshot "
                     "capture unavailable\n");
    }

    const VkSwapchainKHR oldHandle = handle;

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = d.surface;
    ci.minImageCount = imageCount;
    ci.imageFormat = sf.format;
    ci.imageColorSpace = sf.colorSpace;
    ci.imageExtent = nextExtent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = usage;

    std::uint32_t qf[2] = {d.families.graphics, d.families.present};
    if (d.families.graphics != d.families.present) {
        ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        ci.queueFamilyIndexCount = 2;
        ci.pQueueFamilyIndices = qf;
    } else {
        ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = choose_composite_alpha(caps.supportedCompositeAlpha);
    ci.presentMode = chosenMode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = oldHandle;

    VkSwapchainKHR newHandle = VK_NULL_HANDLE;
    const VkResult cr = vkCreateSwapchainKHR(d.device, &ci, nullptr, &newHandle);
    for (auto v : views)
        if (v) vkDestroyImageView(d.device, v, nullptr);
    views.clear();
    images.clear();
    if (oldHandle != VK_NULL_HANDLE)
        vkDestroySwapchainKHR(d.device, oldHandle, nullptr);
    handle = VK_NULL_HANDLE;

    if (cr != VK_SUCCESS) {
        format = VK_FORMAT_UNDEFINED;
        extent = {};
        presentMode = VK_PRESENT_MODE_FIFO_KHR;
        supportsTransferSrc = false;
        std::fprintf(stderr, "[vk] vkCreateSwapchainKHR failed: %s (%d)\n",
                     vk_result_str(cr), static_cast<std::int32_t>(cr));
        return false;
    }

    handle = newHandle;
    format = sf.format;
    extent = nextExtent;
    presentMode = chosenMode;
    supportsTransferSrc = xferSrc;

    std::fprintf(stderr, "[render] swapchain %ux%u (%.1f Mpx, %s, %u imgs)\n",
                 extent.width, extent.height,
                 extent.width * extent.height * 1e-6,
                 present_mode_name(presentMode), imageCount);

    std::uint32_t n = 0;
    VkResult sr = vkGetSwapchainImagesKHR(d.device, handle, &n, nullptr);
    if (sr != VK_SUCCESS || n == 0) {
        std::fprintf(stderr, "[vk] vkGetSwapchainImagesKHR(count) failed: %s (%d)\n",
                     vk_result_str(sr), static_cast<std::int32_t>(sr));
        destroy(d);
        return false;
    }
    images.resize(n);
    sr = vkGetSwapchainImagesKHR(d.device, handle, &n, images.data());
    if (sr != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkGetSwapchainImagesKHR(data) failed: %s (%d)\n",
                     vk_result_str(sr), static_cast<std::int32_t>(sr));
        destroy(d);
        return false;
    }
    images.resize(n);

    views.resize(n, VK_NULL_HANDLE);
    for (std::uint32_t i = 0; i < n; ++i) {
        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = images[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = format;
        vci.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
        vci.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
        vci.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
        vci.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
        vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vci.subresourceRange.baseMipLevel = 0;
        vci.subresourceRange.levelCount = 1;
        vci.subresourceRange.baseArrayLayer = 0;
        vci.subresourceRange.layerCount = 1;
        const VkResult vr = vkCreateImageView(d.device, &vci, nullptr, &views[i]);
        if (vr != VK_SUCCESS) {
            std::fprintf(stderr, "[vk] vkCreateImageView failed: %s (%d)\n",
                         vk_result_str(vr), static_cast<std::int32_t>(vr));
            destroy(d);
            return false;
        }
    }
    return true;
}

void VulkanSwapchain::destroy(const VulkanDevice& d) {
    if (d.device != VK_NULL_HANDLE) {
        for (auto v : views)
            if (v) vkDestroyImageView(d.device, v, nullptr);
        if (handle) vkDestroySwapchainKHR(d.device, handle, nullptr);
    }
    views.clear();
    handle = VK_NULL_HANDLE;
    images.clear();
    format = VK_FORMAT_UNDEFINED;
    extent = {};
    presentMode = VK_PRESENT_MODE_FIFO_KHR;
    supportsTransferSrc = false;
}

} // namespace giga::gpu
