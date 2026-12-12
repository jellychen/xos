/**
 * @file scene-raster.cc
 * @brief Add a reusable raster only when visible double-sided glass needs a second backdrop.
 */

#include "scene-raster.h"
#include "frame.h"

#include <algorithm>
#include <span>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Record the opaque and rear-glass capture immediately before its associated beauty pass.
 * @param frame Submission that owns the shared transforms and transient attachments.
 * @param pass Beauty draw using the camera and pixel footprint to capture.
 */
void AppendSceneRaster(Frame& frame, const DrawPass& pass) {
    if (!pass.transmission_backfaces_enabled_ || !pass.transmission_start_) {
        frame.passes_.emplace_back(pass);
        return;
    }

    // Transmissive packets form a contiguous range between the opaque and blended queues.
    const auto firstGlass = *pass.transmission_start_;
    const auto suffix = std::span{frame.draws_}.subspan(firstGlass,
        pass.first_ + pass.count_ - firstGlass);
    const auto endGlass = std::ranges::find_if_not(suffix, [](const Draw& draw) {
        return draw.Material().Transmissive();
    });
    if (std::ranges::none_of(suffix.begin(), endGlass, &Draw::CapturesTransmissionBackface)) {
        frame.passes_.emplace_back(pass);
        return;
    }

    // Match the beauty pass's viewport and color encoding, and retain depth for screen lighting.
    const auto&    beautyTarget = frame.targets_[pass.target_];
    const auto     extent       = beautyTarget.size_;
    const bool     hdr          = beautyTarget.hdr_;
    const bool     guides       = pass.screen_lighting_.has_value();
    const unsigned samples      = guides ? 1u : std::max(4u, beautyTarget.samples_);
    const bool     mirroredSamples = samples == 4 && beautyTarget.mirrored_msaa_;
    // Screen lighting samples the base image before refraction generates its mips, and a clipped
    // View cannot let its mips filter outside the rectangle. Keep either path on a separate copy.
    const bool wholeBackdrop = !guides &&
        pass.clip_ == PixelRect{0, 0, extent.width_, extent.height_};
    // A scratch attachment can also be reused by another View with a matching depth layout.
    const auto reusable = std::ranges::find_if(frame.transmission_scratch_, [&](unsigned slot) {
        const auto& target = frame.targets_[slot];
        return target.size_ == extent && target.hdr_ == hdr && target.samples_ == samples &&
               target.sample_depth_ == guides && target.mirrored_msaa_ == mirroredSamples &&
               target.transmission_backdrop_ == wholeBackdrop;
    });
    unsigned   target;
    if (reusable != frame.transmission_scratch_.end()) {
        target = *reusable;
    } else {
        target = static_cast<unsigned>(frame.targets_.size());
        frame.targets_.push_back(
            {.size_         = extent,
             .image_        = {},
             .hdr_          = hdr,
             .sample_depth_ = guides,
             .samples_      = samples,
             .mirrored_msaa_   = mirroredSamples,
             .transmission_backdrop_ = wholeBackdrop});
        frame.transmission_scratch_.push_back(target);
    }

    // Both passes borrow the same packets, including animated data and the light-space shadow plan.
    auto capture = pass;
    capture.target_                      = target;
    capture.count_                       = firstGlass - pass.first_ +
                                           static_cast<std::size_t>(endGlass - suffix.begin());
    capture.transmission_backfaces_only_ = true;
    frame.passes_.emplace_back(std::move(capture));

    auto beauty = pass;
    beauty.transmission_source_ = target;
    frame.passes_.emplace_back(std::move(beauty));
}

}  // namespace XOS::Nerion::Detail
