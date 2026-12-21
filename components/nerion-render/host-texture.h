/**
 * @file host-texture.h
 * @brief Describes a single-sample texture supplied by the host for offscreen rendering.
 */

#ifndef NXR_RENDER_HOST_TEXTURE_H
#define NXR_RENDER_HOST_TEXTURE_H

#include "adapter/backend/backend.h"
#include "core/pixel-size.h"

#include <cstdint>
#include <memory>

namespace XOS::Nerion {

/**
 * @brief Destination for the resolved premultiplied color produced by Isolated::RenderToTexture.
 * @details Allocate a 2D single-sample image in the same device or context as the renderer.
 *          Metal expects BGRA8Unorm with RenderTarget and ShaderRead usage. GLES expects RGBA8
 *          level zero and a bottom-left origin. Vulkan expects R8G8B8A8_UNORM with TRANSFER_DST
 *          and SAMPLED usage. D3D12 accepts copyable RGBA8 and BGRA8 textures on the host direct
 *          queue, including the UNORM, SRGB and typeless forms of those layouts.
 *          Metal, Vulkan and D3D12 use a top-left origin. The configured output
 *          transform controls the encoding of the color channels.
 *          Keep the texture alive until both the producer and consumer GPU work completes.
 */
struct HostTexture {
    /**
     * @brief Backend for the native image handle.
     */
    Backend backend_{Backend::AUTOMATIC};

    /**
     * @brief Destination width and height in physical pixels.
     */
    PixelSize size_;

    /**
     * @brief Native id<MTLTexture> pointer bits, GLuint texture name, VkImage handle bits or
     * ID3D12Resource pointer.
     */
    std::uint64_t handle_{};

    /**
     * @brief Indicate that Vulkan can transition from the image's known sampling layout.
     * @details The default discards old texels and works for both first use and reuse. All
     *          writes finish in SHADER_READ_ONLY_OPTIMAL. The host samples in the fragment
     *          stage on the shared queue. Metal and GLES disregard this hint.
     */
    bool sampleable_{};

    /**
     * @brief Optional backing owner held through Vulkan or D3D12 submission completion.
     * @details Use this to pin a Vulkan image owner or an application's D3D12 backing object
     *          while its texture is in flight. Metal and GLES retain their native resources.
     */
    std::shared_ptr<const void> lifetime_;

    /**
     * @brief D3D12 resource state at handoff and after the producer returns the texture.
     * @details Zero represents COMMON. Only the D3D12 host path reads this field.
     */
    std::uint32_t d3d12_state_{};

    /**
     * @brief Supply a Windows GPU destination for rendering on the host direct queue.
     * @param resource Single-mip, single-sample copyable RGBA8 or BGRA8 ID3D12Resource.
     * @param size Physical texture extent.
     * @param state D3D12_RESOURCE_STATES bits at handoff. The producer restores this state.
     * @return Destination for RenderToTexture. Submit subsequent reads on the same queue.
     */
    [[nodiscard]] static HostTexture
    D3D12(const void* resource, PixelSize size, std::uint32_t state = 0) noexcept {
        return {
            .backend_     = Backend::D3D12,
            .size_        = size,
            .handle_      = reinterpret_cast<std::uintptr_t>(resource),
            .d3d12_state_ = state};
    }

    /**
     * @brief Wrap a host Metal texture for rendering on its owning command queue.
     * @param texture Native id<MTLTexture> bridged to void* in Objective-C++.
     * @param size Level-zero extent in physical pixels.
     * @return Borrowed BGRA8 render target.
     */
    [[nodiscard]] static HostTexture Metal(const void* texture, PixelSize size) noexcept {
        return {Backend::METAL, size, reinterpret_cast<std::uintptr_t>(texture)};
    }

    /**
     * @brief Wrap a 2D texture name from the current host EGL context.
     * @param texture Native GLuint texture name.
     * @param size Level-zero extent in physical pixels.
     * @return Borrowed RGBA8 render target.
     */
    [[nodiscard]] static HostTexture Gles(std::uint32_t texture, PixelSize size) noexcept {
        return {Backend::GLES, size, texture};
    }

    /**
     * @brief Wrap a VkImage on Vulkan ABIs that use an integer handle.
     * @param image Native image on the host graphics device.
     * @param size Level-zero extent in physical pixels.
     * @return Borrowed image suitable for repeated full-frame rendering.
     */
    [[nodiscard]] static HostTexture Vulkan(std::uint64_t image, PixelSize size) noexcept {
        return {Backend::VULKAN, size, image};
    }

    /**
     * @brief Wrap a VkImage on Vulkan ABIs that use an opaque pointer handle.
     * @param image Native image on the host graphics device.
     * @param size Level-zero extent in physical pixels.
     * @return Borrowed image suitable for repeated full-frame rendering.
     */
    [[nodiscard]] static HostTexture Vulkan(const void* image, PixelSize size) noexcept {
        return Vulkan(reinterpret_cast<std::uintptr_t>(image), size);
    }
};

}

#endif
