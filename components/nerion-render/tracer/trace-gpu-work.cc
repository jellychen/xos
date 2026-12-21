/**
 * @file trace-gpu-work.cc
 * @brief Collect the guide planes from completed device tiles without retracing camera rays.
 */

#include "trace-gpu-work.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Normalize per-pass first hits into the same world-space convention as CPU guides.
 * @param first First destination index for dense tiles.
 * @param extent Number of output pixels in the tile.
 * @param width Row stride of the full-resolution buffers.
 * @param planes Mapped device sums or the adapter's existing staging buffer.
 */
void TraceGpuWork::AccumulateGuides(
    std::size_t      first,
    PixelSize        extent,
    unsigned         width,
    const glm::vec4* planes) const {
    if (!guides_) {
        return;
    }
    const auto count = static_cast<std::size_t>(extent.width_) * extent.height_;
    const auto add   = [this](Color& guide, const glm::vec4& sum) {
        guide.r_ += sum.x * weight_;
        guide.g_ += sum.y * weight_;
        guide.b_ += sum.z * weight_;
    };
    std::size_t index = 0;
    for (int y = 0; y < extent.height_; ++y) {
        const auto row = first + static_cast<std::size_t>(y) * width;
        for (int x = 0; x < extent.width_; ++x, ++index) {
            /*
             * Compacted adaptive submissions can span multiple rows and omit
             * converged pixels. Only the device's original index list is valid.
             */
            const auto pixel = indices_.empty() ? row + x : indices_[index];
            add(guides_->albedo_[pixel], planes[count + index]);
            add(guides_->normal_[pixel], planes[2 * count + index]);
        }
    }
}

}  // namespace XOS::Nerion::Detail
