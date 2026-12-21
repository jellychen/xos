/**
 * @file volume-layer.cc
 * @brief GPU-only reuse of complete depth-independent volume layers.
 */

#include "volume-layer.h"
#include "../adapter/clip-shift.h"

#include <algorithm>
#include <cstring>

namespace XOS::Nerion::Detail {

/**
 * @brief Capture on the second consecutive request and reuse the resolved color thereafter.
 * @param frame Completed raster plan. Effects after the projection still run on every frame.
 */
void VolumeLayer::Prepare(Frame& frame) {
    /*
     * Keep all geometry and depth interactions in their native pass. Multiple
     * camera samples, mixed scenes and guide buffers require genuine depth.
     */
    const auto* pass =
        frame.passes_.empty() ? nullptr : std::get_if<DrawPass>(&frame.passes_.front());
    if (!pass || pass->count_ != 1 || frame.draws_.size() != 1 || pass->screen_lighting_ ||
        pass->transmission_start_ || pass->shadows_ ||
        std::any_of(frame.passes_.begin() + 1, frame.passes_.end(), [](const auto& op) {
            return std::holds_alternative<DrawPass>(op);
        })) {
        *this = {};
        return;
    }
    const auto& item   = frame.draws_.front();
    const auto& source = item.PointSettings().volume_;
    const auto  target = pass->target_;
    const auto& layer  = frame.targets_[target];
    const auto  size   = layer.size_;
    if (!source || item.raster_material_ || layer.sample_depth_ || layer.canvas_average_ ||
        layer.reversed_depth_ || layer.bottom_up_readback_ || layer.transmission_backdrop_ ||
        pass->clip_ != PixelRect{0, 0, size.width_, size.height_} ||
        std::int64_t(size.width_) * size.height_ * (layer.hdr_ ? 8 : 4) > 32 * 1024 * 1024) {
        *this = {};
        return;
    }

    /*
     * A volume ignores surface lights, but display transfer and atmospheric
     * attenuation both live in the raster block. Include clear alpha as well.
     */
    const auto  clip   = ShiftClip(item.transform_, pass->clip_shift_);
    const auto& raster = frame.lighting_[pass->lighting_].raster_;
    if (source_.lock() != source || clip_ != clip || size_ != size || samples_ != layer.samples_ ||
        hdr_ != layer.hdr_ || mirrored_ != layer.mirrored_msaa_ ||
        display_ != layer.srgb_resolved_ || std::memcmp(&raster_, &raster, sizeof(raster)) ||
        std::memcmp(&background_, &pass->clear_color_, sizeof(Color))) {
        source_     = source;
        clip_       = clip;
        raster_     = raster;
        background_ = pass->clear_color_;
        size_       = size;
        samples_    = layer.samples_;
        hdr_        = layer.hdr_;
        mirrored_   = layer.mirrored_msaa_;
        display_    = layer.srgb_resolved_;
        valid_      = false;
        image_.reset();
        return;
    }

    /*
     * The cache is a distinct single-sample surface. Copy before any output
     * transform or post effect so changes to the stack stay independently visible.
     */
    if (!image_) {
        image_ = std::make_shared<const std::byte>();
    }
    const auto cached = unsigned(frame.targets_.size());
    frame.targets_.push_back(
        {.size_ = size, .image_ = image_, .hdr_ = hdr_, .initialized_ = valid_});
    if (valid_) {
        /*
         * Presentation and readback accept retained output directly. Only an
         * intermediate layer needs to populate the input of subsequent passes.
         */
        if (frame.passes_.size() == 1 && target == frame.output_target_) {
            frame.output_target_ = cached;
            frame.passes_.clear();
        } else if (
            frame.passes_.size() == 2 &&
            (std::holds_alternative<OutputPass>(frame.passes_.back()) ||
             std::holds_alternative<CompositePass>(frame.passes_.back()))) {
            /*
             * A final blend must keep its own background and opacity. It can
             * sample retained color directly without a round trip through the
             * previous raster attachment.
             */
            auto& last  = frame.passes_.back();
            auto* blend = std::get_if<CompositePass>(&last);
            auto& input = blend ? blend->source_ : std::get<OutputPass>(last).source_;
            if (input == target) {
                input                 = cached;
                frame.passes_.front() = std::move(last);
                frame.passes_.pop_back();
            } else {
                frame.passes_.front() = CopyColorPass{cached, target};
            }
        } else {
            frame.passes_.front() = CopyColorPass{cached, target};
        }
        frame.draws_.clear();
    } else {
        frame.passes_.insert(frame.passes_.begin() + 1, CopyColorPass{target, cached});
        pending_ = true;
    }
}

/**
 * @brief A failed recording or submit cannot initialize the retained attachment.
 * @param submitted True after queue acceptance.
 */
void VolumeLayer::Finish(bool submitted) noexcept {
    if (pending_) {
        valid_   = submitted;
        pending_ = false;
    }
    if (source_.expired()) {
        *this = {};
    }
}

}  // namespace XOS::Nerion::Detail
