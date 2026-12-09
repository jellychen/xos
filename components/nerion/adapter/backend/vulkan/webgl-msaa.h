/**
 * @file webgl-msaa.h
 * @brief Bind Vulkan's static multisample and depth layout to the WebGL coverage grid.
 */

#ifndef NXR_ADAPTER_VULKAN_WEBGL_MSAA_H
#define NXR_ADAPTER_VULKAN_WEBGL_MSAA_H

#include "../../webgl-msaa.h"

#include <vulkan/vulkan.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Coordinates in Vulkan's top-down sample location format.
 */
inline constexpr std::array<VkSampleLocationEXT, 4> kVulkanWebGlSamples{{
    {kWebGlSamples[0][0], kWebGlSamples[0][1]},
    {kWebGlSamples[1][0], kWebGlSamples[1][1]},
    {kWebGlSamples[2][0], kWebGlSamples[2][1]},
    {kWebGlSamples[3][0], kWebGlSamples[3][1]},
}};

/**
 * @brief Use the same pattern in the raster pipeline and the attachment layout transition.
 */
inline constexpr VkSampleLocationsInfoEXT kVulkanWebGlSampleInfo{
    .sType                   = VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT,
    .sampleLocationsPerPixel = VK_SAMPLE_COUNT_4_BIT,
    .sampleLocationGridSize  = {1, 1},
    .sampleLocationsCount    = kVulkanWebGlSamples.size(),
    .pSampleLocations        = kVulkanWebGlSamples.data(),
};

}  // namespace XOS::Nerion::Detail
#endif
