/**
 * @file frame-target.h
 * @brief Describes the native backing image assigned to a frame target.
 */

#ifndef NXR_ADAPTER_FRAME_TARGET_H
#define NXR_ADAPTER_FRAME_TARGET_H

#include "../core/pixel-size.h"

#include <cstddef>
#include <memory>

namespace XOS::Nerion::Detail {

/**
 * @brief CPU-side framebuffer limit, with native backend limits checked at allocation.
 */
inline constexpr int maxFramebufferExtent = 16384;

/**
 * @brief Identifies a retained image and how it enters the submission.
 */
struct FrameTarget {
    /**
     * @brief Physical extent of the attachment.
     */
    PixelSize size_;

    /**
     * @brief Ownership key for a retained image, empty for a transient target.
     */
    std::shared_ptr<const std::byte> image_;

    /**
     * @brief Whether this target uses floating-point linear color.
     */
    bool hdr_{};

    /**
     * @brief Whether only Skia paints into this image, so no scene attachments are needed.
     */
    bool skia_{};

    /**
     * @brief Whether the image already contains pixels left in sampleable state.
     */
    bool initialized_{};

    /**
     * @brief Retain a shader-readable scene depth attachment through the consuming pass.
     */
    bool sample_depth_{};

    /**
     * @brief Requested scene raster samples. The published color image is single-sample.
     */
    unsigned samples_{1};

    /**
     * @brief Color stores resolved display sRGB and must be decoded before linear composition.
     */
    bool srgb_resolved_{};

    /**
     * @brief Request mirrored coverage independently of the target's color space.
     */
    bool mirrored_msaa_{};

    /**
     * @brief Average four display samples in floating point on compatible devices.
     * @details Only a complete, private canvas can omit the intermediate native resolve.
     */
    bool canvas_average_{};

    /**
     * @brief Clear depth to zero for a pass whose near plane maps to one.
     */
    bool reversed_depth_{};

    /**
     * @brief Private canvas rows start at the bottom. Reverse their order during export.
     */
    bool bottom_up_readback_{};

    /**
     * @brief Resolve a whole auxiliary transmission capture into a mipmapped color attachment.
     */
    bool transmission_backdrop_{};

    /**
     * @brief Resolve the requested sample positions before pipeline and depth allocation.
     * @return True when a backend that resolves to four samples should use the mirrored pattern.
     */
    [[nodiscard]] bool UsesMirroredSampleLocations() const noexcept {
        return mirrored_msaa_ || srgb_resolved_;
    }
};

}  // namespace XOS::Nerion::Detail
#endif
