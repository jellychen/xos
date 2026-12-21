/**
 * @file capture-prefilter.h
 * @brief Select the Vulkan cubemap filter stage for a captured environment.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_CAPTURE_PREFILTER_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_CAPTURE_PREFILTER_H

#include <adapter-vulkan/capture-prefilter-spirv.h>

#include <cstdint>
#include <iterator>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Prepare the Vulkan fragment stage for the fullscreen pass.
 * @param convolution Integrate roughness when true, build the mip pyramid otherwise.
 * @return Code for the requested stage, retained by the fullscreen program.
 */
inline std::vector<std::uint32_t> VulkanCapturePrefilter(bool convolution) {
    if (convolution) {
        return {std::begin(capturePrefilterSpirv), std::end(capturePrefilterSpirv)};
    }
    return {std::begin(capturePyramidSpirv), std::end(capturePyramidSpirv)};
}

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_CAPTURE_PREFILTER_H
