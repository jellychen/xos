/**
 * @file render-pixelated.cc
 * @brief Render the same scene projection at low resolution before its normal-aware resolve.
 */

#include "render-pixelated.h"
#include "normal-guide.h"
#include "scratch.h"
#include "../../adapter/scene-raster.h"
#include "../../adapter/frame.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Validate a finite outline multiplier and a usable physical-pixel divisor.
 * @param options Optional configuration inherited from a scene or set on a View.
 * @throws std::invalid_argument When a supplied setting is outside the supported range.
 */
void ValidateRenderPixelated(const std::optional<RenderPixelatedOptions>& options) {
    if (options &&
        (options->pixel_size_ == 0 || options->pixel_size_ > unsigned(maxFramebufferExtent) ||
         !(options->normal_edge_strength_ >= 0) || !std::isfinite(options->normal_edge_strength_) ||
         !(options->depth_edge_strength_ >= 0 && options->depth_edge_strength_ <= 1))) {
        throw std::invalid_argument("Invalid RenderPixelated pixel size or outline strength");
    }
}

/**
 * @brief Retain a nonempty reduced raster even for clipped or tiny Views.
 * @param full Full physical View extent.
 * @param options Validated reduction divisor.
 * @return Reduced raster dimensions in physical pixels.
 */
PixelSize PixelatedRasterSize(PixelSize full, const RenderPixelatedOptions& options) noexcept {
    const auto divisor = static_cast<int>(options.pixel_size_);
    return {std::max(1, full.width_ / divisor), std::max(1, full.height_ / divisor)};
}

/**
 * @brief Rasterize the scene and guide at the same reduced extent, then expand it into the View.
 * @param frame Frame owning the recorded draws and their scratch storage.
 * @param draw Full-resolution scene metadata shared by both reduced stages.
 * @param options Validated size and outline controls.
 * @param retainDepth Whether later composition samples centered full-resolution depth.
 */
void AppendRenderPixelated(
    Frame&                        frame,
    const DrawPass&               draw,
    const RenderPixelatedOptions& options,
    bool                          retainDepth) {
    const auto full = draw.clip_.Size();
    const auto reduced = PixelatedRasterSize(full, options);
    const auto beauty = AcquireScratch(frame, reduced, true, std::array{draw.target_});
    frame.targets_[beauty].sample_depth_       = true;
    frame.targets_[draw.target_].sample_depth_ = retainDepth;
    if (retainDepth) {
        // Later effects keep their established centered depth even though the color is pixelated.
        frame.passes_.emplace_back(draw);
    }
    // Preserve the clipped projection and rescale screen-sized primitives to the new raster.
    auto low    = draw;
    low.target_ = beauty;
    low.clip_   = {0, 0, reduced.width_, reduced.height_};
    low.pixel_ratio_ *= static_cast<float>(reduced.height_) / full.height_;
    AppendSceneRaster(frame, low);

    auto normals = beauty;
    if (options.normal_edge_strength_ > 0) {
        // Only the opaque guide material is overridden. The beauty pass keeps authored materials,
        // scene order and depth. The same prepared geometry supplies both passes.
        normals = AcquireScratch(frame, reduced, true, std::array{beauty, draw.target_});
        AppendNormalGuide(frame, low, normals, low.clear_color_);
    }
    frame.passes_.emplace_back(RenderPixelatedPass{
        beauty,
        draw.target_,
        normals,
        {options.normal_edge_strength_, options.depth_edge_strength_, 0, 0}
    });
}

}  // namespace XOS::Nerion::Detail
