/**
 * @file msaa-samples.h
 * @brief Validates scene multisampling requests before backend negotiation.
 */

#ifndef NXR_RENDER_CORE_MSAA_SAMPLES_H
#define NXR_RENDER_CORE_MSAA_SAMPLES_H

#include <bit>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Require a sample count accepted by the scene settings.
 * @param samples Requested samples per pixel. One disables multisampling.
 * @throws std::invalid_argument If the count is outside 1, 2, 4 and 8.
 */
inline void ValidateMsaaSamples(unsigned samples) {
    if (samples > 8 || !std::has_single_bit(samples)) {
        throw std::invalid_argument("MSAA samples must be 1, 2, 4 or 8");
    }
}

}  // namespace XOS::Nerion::Detail
#endif
