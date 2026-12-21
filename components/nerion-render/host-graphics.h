/**
 * @file host-graphics.h
 * @brief Supplies the graphics command stream for embedded offscreen rendering.
 */

#ifndef NXR_RENDER_HOST_GRAPHICS_H
#define NXR_RENDER_HOST_GRAPHICS_H

#include "adapter/backend/backend.h"

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Selects a host-owned graphics command stream instead of an independent renderer device.
 * @details Use IsolatedOptions::host_ and keep the native objects alive until Isolated is
 * destroyed. Create, render and destroy Isolated on one submission thread. Submit the consuming GPU
 *          work on the same queue or current context. Serialize access to the shared queue.
 */
struct HostGraphics {
    /**
     * @brief Automatic lets Nerion create its own device. Other values select host graphics.
     */
    Backend backend_{Backend::AUTOMATIC};

    /**
     * @brief VkInstance supplied by the host, or null for Metal and GLES.
     */
    void* instance_{};

    /**
     * @brief VkPhysicalDevice used to create the host device, or null for Metal and GLES.
     */
    void* physical_device_{};

    /**
     * @brief VkDevice supplied by the host, or null for Metal and GLES.
     */
    void* device_{};

    /**
     * @brief VkQueue or the bridged id<MTLCommandQueue>. GLES uses the current EGL or EAGL context.
     */
    void* queue_{};

    /**
     * @brief Family of the Vulkan graphics queue. Vulkan 1.1 or newer is required.
     */
    std::uint32_t queue_family_{};

    /**
     * @brief Vulkan portability device enabled independent alpha factors in RGB blending.
     * @details Core Vulkan devices support these factors without optional feature negotiation.
     */
    bool vulkan_constant_alpha_color_blend_{};

    /**
     * @brief Request display-encoded RGB when the consuming host labels its texture as sRGB.
     * @details UI windows set this for their Skia textures. Leave it disabled for a linear
     *          render graph that owns the final display conversion. Alpha always stays linear.
     */
    bool display_srgb_{};

    /**
     * @brief Render using the host's existing Windows direct queue.
     * @param queue Borrowed ID3D12CommandQueue on a direct graphics queue. The device retains it.
     * @return Configuration to pass through IsolatedOptions before submitting host textures.
     */
    [[nodiscard]] static HostGraphics D3D12(void* queue) noexcept {
        return {.backend_ = Backend::D3D12, .queue_ = queue};
    }

    /**
     * @brief Use a retained reference to the host Metal command queue and its device.
     * @param queue Native id<MTLCommandQueue> converted with __bridge void*.
     * @return Configuration for GPU texture rendering on that queue.
     */
    [[nodiscard]] static HostGraphics Metal(void* queue) noexcept {
        return {.backend_ = Backend::METAL, .queue_ = queue};
    }

    /**
     * @brief Use the current GLES 3 context, from the configured EGL provider or native iOS EAGL.
     * @details Keep the context current for creation, submission and destruction. Flush host
     *          renderers before handing over the context and reset their cached GL state after
     *          Nerion changes it. Resume host rendering with its own framebuffer and bindings.
     * @return Configuration for GPU texture rendering in that context.
     */
    [[nodiscard]] static HostGraphics CurrentGles() noexcept {
        return {.backend_ = Backend::GLES};
    }

    /**
     * @brief Use an existing Vulkan 1.1 device and graphics queue with the same Vulkan loader.
     * @param instance Native VkInstance.
     * @param physicalDevice Native VkPhysicalDevice.
     * @param device Native VkDevice.
     * @param queue Native VkQueue used for both producer and consumer submissions.
     * @param queueFamily Graphics family owning the queue.
     * @param constantAlphaColorBlend True when a portability host enabled the corresponding
     *        device feature at creation.
     * @return Configuration for GPU texture rendering on the supplied device.
     */
    [[nodiscard]] static HostGraphics Vulkan(
        void*         instance,
        void*         physicalDevice,
        void*         device,
        void*         queue,
        std::uint32_t queueFamily,
        bool          constantAlphaColorBlend = false) noexcept {
        return {
            Backend::VULKAN,
            instance,
            physicalDevice,
            device,
            queue,
            queueFamily,
            constantAlphaColorBlend};
    }
};

}

#endif
