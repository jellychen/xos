/**
 * @file skia-context.cc
 * @brief Vulkan image sharing and layout transitions for Skia layers.
 */

#include "skia-context.h"
#include "../../skia/paint.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkSurface.h"
#include "include/gpu/MutableTextureState.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkDirectContext.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include "include/gpu/vk/VulkanBackendContext.h"
#include "include/gpu/vk/VulkanMutableTextureState.h"

#if __has_include("include/core/SkMilestone.h")
#include "include/core/SkMilestone.h"
#endif
#if defined(SK_MILESTONE) && SK_MILESTONE >= 159
#include "skia-allocator.h"
#endif

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Share a Vulkan device and graphics queue with Ganesh.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 * @return A Ganesh context sharing the Vulkan graphics queue.
 * @throws std::runtime_error When Ganesh cannot create a context for the backend.
 */
sk_sp<GrDirectContext> CreateVulkanSkiaContext(const VulkanContext& context) {
    // Ganesh receives the same Vulkan handles and resolves symbols through the same loader.
    skgpu::VulkanBackendContext native;
    native.fInstance           = context.instance_;
    native.fPhysicalDevice     = context.physical_;
    native.fDevice             = context.device_;
    native.fQueue              = context.graphics_queue_;
    native.fGraphicsQueueIndex = context.graphics_family_;
    native.fMaxAPIVersion      = VK_API_VERSION_1_1;
    native.fGetProc            = [](const char* name, VkInstance instance, VkDevice device) {
        return device ? vkGetDeviceProcAddr(device, name) : vkGetInstanceProcAddr(instance, name);
    };
#if defined(SK_MILESTONE) && SK_MILESTONE >= 159
    native.fMemoryAllocator = sk_make_sp<VulkanSkiaAllocator>(context);
#endif
    auto skia = GrDirectContexts::MakeVulkan(native);
    if (!skia) {
        throw std::runtime_error("Creating the Skia Vulkan context failed");
    }
    return skia;
}

/**
 * @brief Paint and transition the borrowed Vulkan color image for fragment sampling.
 * @param skia Ganesh state or the setting selecting Skia-compatible backing storage.
 * @param context Borrowed Vulkan context providing the target device and graphics queue.
 * @param target Destination selected for this pass.
 * @param pass Recorded pass data, including the view bounds and render settings.
 * @param previous Vulkan image layout before the Skia pass.
 */
void PaintVulkanSkia(
    GrDirectContext&         skia,
    const VulkanContext&     context,
    const VulkanSceneTarget& target,
    const SkiaPass&          pass,
    VkImageLayout            previous) {
    // Wrap the image with its actual incoming layout so Ganesh orders prior sampling and writes.
    GrVkImageInfo native;
    native.fImage              = target.color_.image_;
    native.fFormat             = VulkanSceneTarget::ColorFormat(target.hdr_);
    native.fImageUsageFlags    = VulkanSceneTarget::color_usage_;
    native.fLevelCount         = 1;
    native.fImageLayout        = previous;
    native.fCurrentQueueFamily = context.graphics_family_;
    const auto size            = target.color_.size_;
    const auto wrapped         = GrBackendRenderTargets::MakeVk(size.width_, size.height_, native);
    auto       surface         = SkSurfaces::WrapBackendRenderTarget(
        &skia,
        wrapped,
        kTopLeft_GrSurfaceOrigin,
        target.hdr_ ? kRGBA_F16_SkColorType : kRGBA_8888_SkColorType,
        SkColorSpace::MakeSRGBLinear(),
        nullptr);
    if (!surface) {
        throw std::runtime_error("Wrapping the Skia Vulkan image failed");
    }
    try {
        PaintSkiaSurface(*surface, pass);
    } catch (...) {
        // A failed frame will never signal its regular fence. Drain submitted and pending paint.
        skia.flushAndSubmit(GrSyncCpu::kYes);
        throw;
    }
    const auto sampled = skgpu::MutableTextureStates::MakeVulkan(
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, context.graphics_family_);
    skia.flush(surface.get(), GrFlushInfo{}, &sampled);
}

}  // namespace XOS::Nerion::Detail
