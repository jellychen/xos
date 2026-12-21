/**
 * @file temporal-aa.cc
 * @brief Advance the Three.js r187 TAA sample series without re-traversing the scene per sample.
 */

#include "temporal-aa.h"
#include "supersampling.h"
#include "../../adapter/scene-raster.h"
#include "taa-history.h"
#include "../taa-options.h"
#include "../../adapter/frame.h"

#include <algorithm>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Add a retained half-float attachment with a key that survives between updates.
 * @param frame Render sequence borrowing the resource until native submission.
 * @param key Persisted key, initialized for the first use.
 * @param size Physical View extent.
 * @return Index of the attachment within this frame.
 */
unsigned AddHistoryTarget(Frame& frame, std::shared_ptr<const std::byte>& key, PixelSize size) {
    const bool initialized = static_cast<bool>(key);
    if (!initialized) {
        key = std::make_shared<const std::byte>();
    }
    const auto target = static_cast<unsigned>(frame.targets_.size());
    frame.targets_.push_back(
        {.size_ = size, .image_ = key, .hdr_ = true, .initialized_ = initialized});
    return target;
}

}  // namespace

/**
 * @brief Mix the samples collected so far with a fading contribution from the initial image.
 * @param frame Native passes for the next submission.
 * @param pass Retained View target and unjittered scene draw range.
 * @param options Per-update sample count and baseline weighting.
 * @param retainDepth Whether to preserve a centered depth image for Bokeh.
 * @param history Staged image keys and sample count.
 */
void AppendTemporalAa(
    Frame&            frame,
    const DrawPass&   pass,
    const TaaOptions& options,
    bool              retainDepth,
    TaaHistory&       history) {
    constexpr auto  kSamples = TaaHistory::sample_limit_;
    constexpr Color kEmpty{0, 0, 0, 0};
    const auto      start  = history.completed_;
    const auto      end    = std::min(start + options.samples_per_frame_, kSamples);
    const auto      size   = pass.clip_.Size();
    const auto      sum    = AddHistoryTarget(frame, history.sum_, size);
    const bool      warmup = end < kSamples;
    unsigned        hold{};
    if (warmup) {
        hold = AddHistoryTarget(frame, history.hold_, size);
    }
    frame.targets_[pass.target_].sample_depth_ = retainDepth;
    if (start == 0) {
        // Centered depth stays valid while this shot's camera and View size stay fixed.
        if (retainDepth) {
            frame.passes_.emplace_back(pass);
        }
        if (warmup) {
            auto initial                       = pass;
            initial.target_                    = hold;
            frame.targets_[hold].sample_depth_ = pass.screen_lighting_.has_value();
            // The first View approximates offsets that have not been sampled yet.
            if (options.samples_per_frame_ == 1) {
                AppendSceneRaster(frame, initial);
            } else {
                AppendSupersampling(
                    frame, initial, {options.samples_per_frame_, options.unbiased_}, false);
            }
        }
        frame.passes_.emplace_back(ClearPass{sum, kEmpty});
    }
    AppendJitteredSamples(frame, pass, sum, {kSamples, false}, start, end);
    frame.passes_.emplace_back(ClearPass{pass.target_, kEmpty});
    frame.passes_.emplace_back(
        CompositePass{sum, pass.target_, pass.clip_, pass.clip_, 0, 1, true});
    if (warmup) {
        const float remaining = static_cast<float>(kSamples - end) / kSamples;
        frame.passes_.emplace_back(
            CompositePass{hold, pass.target_, pass.clip_, pass.clip_, 0, remaining, true});
    } else {
        // The completed View is sufficient for future composition. The frame still owns both
        // history bindings needed by this submission.
        history.sum_.reset();
        history.hold_.reset();
    }
    history.completed_ = end;
}

}  // namespace XOS::Nerion::Detail
