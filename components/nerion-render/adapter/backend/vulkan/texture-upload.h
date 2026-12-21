/**
 * @file texture-upload.h
 * @brief Record one staged Vulkan material image subresource.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_TEXTURE_UPLOAD_H
#define NXR_RENDER_ADAPTER_VULKAN_TEXTURE_UPLOAD_H

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Name the destination and staging address of one mip level, including 3D level zero.
 */
struct VulkanTextureUpload {
    /**
     * @brief Destination index in the current frame's immutable image list.
     */
    std::size_t image_index_;

    /**
     * @brief Byte offset from the start of the transfer buffer.
     */
    VkDeviceSize offset_;

    /**
     * @brief Zero-based mip level. Copies of the same image are recorded in level order.
     */
    std::uint32_t level_;
};

}  // namespace XOS::Nerion::Detail
#endif
