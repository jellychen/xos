/**
 * @file msaa-sample-locations.h
 * @brief Use matching 4x MSAA sample locations for Vulkan rasterization and depth.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_MSAA_SAMPLE_LOCATIONS_H
#define NXR_RENDER_ADAPTER_VULKAN_MSAA_SAMPLE_LOCATIONS_H

#include "../../msaa-sample-locations.h"

#include <vulkan/vulkan.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Coordinates in Vulkan's top-down sample location format.
 */
inline constexpr std::array<VkSampleLocationEXT, 4> kVulkanMirroredLocations{
    {
     {kMirroredMsaa4xLocations[0][0], kMirroredMsaa4xLocations[0][1]},
     {kMirroredMsaa4xLocations[1][0], kMirroredMsaa4xLocations[1][1]},
     {kMirroredMsaa4xLocations[2][0], kMirroredMsaa4xLocations[2][1]},
     {kMirroredMsaa4xLocations[3][0], kMirroredMsaa4xLocations[3][1]},
     }
};

/**
 * @brief Use the same pattern in the raster pipeline and the attachment layout transition.
 */
inline constexpr VkSampleLocationsInfoEXT kVulkanMirroredSampleInfo{
    .sType                   = VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT,
    .sampleLocationsPerPixel = VK_SAMPLE_COUNT_4_BIT,
    .sampleLocationGridSize  = {1, 1},
    .sampleLocationsCount    = kVulkanMirroredLocations.size(),
    .pSampleLocations        = kVulkanMirroredLocations.data(),
};

}  // namespace XOS::Nerion::Detail
#endif
