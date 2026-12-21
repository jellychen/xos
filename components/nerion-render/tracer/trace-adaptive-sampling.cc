/**
 * @file trace-adaptive-sampling.cc
 * @brief Accumulate precision estimates across sample groups to skip converged tiles.
 */

#include "trace-adaptive-sampling.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Choose default adaptive tiles small enough to retire locally.
 * @param options Frame constraints, device dispatch bound and explicit tile settings.
 * @return Croppable tile dimensions.
 */
PixelSize AdaptiveTileSize(const TraceOptions& options) noexcept {
    if (options.tile_size_.width_) {
        return options.tile_size_;
    }
    const auto width = std::min(16u, options.gpu_batch_size_);
    return {
        static_cast<int>(width), static_cast<int>(std::min(16u, options.gpu_batch_size_ / width))};
}

/**
 * @brief Shared normalization weights for all channels and pixels in a sample group.
 */
struct GroupWeights {
    /**
     * @brief Inverse previous, incoming and combined sample counts.
     */
    double previous_, batch_, combined_;

    /**
     * @brief Weighted moment factor and squared convergence bound for a unit signal.
     */
    double moment_, error_;
};

/**
 * @brief Merge a new group into the channel sum and its weighted second central moment.
 * @param total Sum of the previous samples, updated in place.
 * @param batch Sum of the current group.
 * @param moment Accumulated weighted squared deviations.
 * @param weights Shared group normalization and error weights.
 * @param minimumSignal Reference signal floor for the requested precision.
 * @return True when the channel's estimated error meets the requested precision.
 */
bool MergeChannel(
    float&              total,
    float               batch,
    float&              moment,
    const GroupWeights& weights,
    float               minimumSignal) noexcept {
    if (weights.moment_ > 0) {
        const auto delta = batch * weights.batch_ - total * weights.previous_;
        moment += static_cast<float>(delta * delta * weights.moment_);
    }
    total += batch;
    const auto signal = std::max(double(minimumSignal), std::abs(total * weights.combined_));
    return std::isfinite(total) && std::isfinite(moment) &&
           moment <= weights.error_ * signal * signal;
}

}  // namespace

/**
 * @brief Initialize frame-wide scratch buffers and an independently addressable tile grid.
 * @param options Render options already validated by the public entry point.
 */
TraceAdaptiveSampling::TraceAdaptiveSampling(const TraceOptions& options)
    : frame_(options.size_),
      tile_size_(AdaptiveTileSize(options)),
      plan_(frame_, tile_size_, options.gpu_batch_size_),
      min_samples_(std::min(options.min_samples_per_pixel_, options.samples_per_pixel_)),
      max_samples_(options.samples_per_pixel_),
      initial_batch_(std::clamp(
          (min_samples_ - std::min(1u, min_samples_)) / 4 + 1,
          1u,
          options.adaptive_batch_spp_)),
      batch_limit_(options.adaptive_batch_spp_),
      threshold_(options.noise_threshold_),
      batch_(static_cast<std::size_t>(frame_.width_) * frame_.height_, Color{0, 0, 0, 0}),
      moments_(batch_.size(), Color{0, 0, 0, 0}),
      tiles_(plan_.Count()) {
}

/**
 * @brief Use five smaller groups for the initial error estimates, then amortize readbacks.
 * @param samples Completed sample index below the cap.
 * @return Next group boundary, including the final partial group at the cap.
 */
unsigned TraceAdaptiveSampling::NextCheck(unsigned samples) const noexcept {
    const auto initialEnd = initial_batch_ * initial_groups_;
    const auto untilCheck = samples < initialEnd
                                ? initial_batch_ - samples % initial_batch_
                                : batch_limit_ - (samples - initialEnd) % batch_limit_;
    return samples + std::min(untilCheck, max_samples_ - samples);
}

/**
 * @brief Update the standard error of all four channels in a completed tile.
 * @param tile Tile index in the adaptive grid.
 * @param samples Completed samples per active pixel.
 * @param pixels Image sums in row-major order.
 */
void TraceAdaptiveSampling::Merge(
    std::size_t      tile,
    unsigned         samples,
    std::span<Color> pixels) noexcept {
    auto&      state            = tiles_[tile];
    const auto added            = samples - state.samples_;
    const auto [origin, extent] = plan_.At(tile);
    ++state.groups_;
    // Group means are weighted by path count. With unequal group sizes, the residual
    // sum of squares still has groups - 1 degrees of freedom.
    const GroupWeights weights{
        state.samples_ ? 1.0 / state.samples_ : 0,
        1.0 / added,
        1.0 / samples,
        double(state.samples_) * added / samples,
        double(threshold_) * threshold_ * (state.groups_ - 1) * samples};
    bool withinTarget = samples >= min_samples_ && state.groups_ >= initial_groups_ - 1;
    for (int y = 0; y < extent.height_; ++y) {
        const auto first = origin + static_cast<std::size_t>(y) * frame_.width_;
        for (auto i = first; i < first + extent.width_; ++i) {
            auto&      sum    = pixels[i];
            auto&      moment = moments_[i];
            const auto batch  = batch_[i];
            withinTarget &= MergeChannel(sum.r_, batch.r_, moment.r_, weights, 0.01f);
            withinTarget &= MergeChannel(sum.g_, batch.g_, moment.g_, weights, 0.01f);
            withinTarget &= MergeChannel(sum.b_, batch.b_, moment.b_, weights, 0.01f);
            withinTarget &= MergeChannel(sum.a_, batch.a_, moment.a_, weights, 1);
            batch_[i] = {0, 0, 0, 0};
        }
    }
    state.samples_       = samples;
    state.converged_     = state.within_target_ && withinTarget;
    state.within_target_ = withinTarget;
}

/**
 * @brief Look up the actual sample count used to normalize one adaptive pixel.
 * @param pixel Row-major pixel offset.
 * @param samples Current completed pass, including samples pending for the next check.
 * @return Number of samples traced at the pixel.
 */
unsigned TraceAdaptiveSampling::Samples(std::size_t pixel, unsigned samples) const noexcept {
    auto index = pixel;
    if (tiles_.size() != batch_.size()) {
        const auto x = pixel % frame_.width_ / tile_size_.width_;
        const auto y = pixel / frame_.width_ / tile_size_.height_;
        index        = y * plan_.Columns() + x;
    }
    const auto& tile = tiles_[index];
    return tile.converged_ ? tile.samples_ : samples;
}

/**
 * @brief Check for an unfinished tile before building a full statistical summary.
 * @return True when all pixels have passed their convergence checks.
 */
bool TraceAdaptiveSampling::AllConverged() const noexcept {
    return std::all_of(
        tiles_.begin(), tiles_.end(), [](const Tile& tile) { return tile.converged_; });
}

/**
 * @brief Count completed paths and all pixels that passed the precision checks.
 * @param samples Current completed pass, including samples pending for the next check.
 * @return Sampling statistics for the current complete pass.
 */
TraceSampling TraceAdaptiveSampling::Summary(unsigned samples) const noexcept {
    TraceSampling result{.min_spp_ = std::numeric_limits<unsigned>::max()};
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        const auto  extent = plan_.At(i).second;
        const auto  pixels = std::uint64_t(extent.width_) * extent.height_;
        const auto& tile   = tiles_[i];
        const auto  count  = tile.converged_ ? tile.samples_ : samples;
        result.min_spp_    = std::min(result.min_spp_, count);
        result.max_spp_    = std::max(result.max_spp_, count);
        result.paths_ += pixels * count;
        if (tile.converged_) {
            result.converged_pixels_ += pixels;
        }
    }
    result.average_spp_ = double(result.paths_) / batch_.size();
    result.target_met_  = result.converged_pixels_ == batch_.size();
    return result;
}

}  // namespace XOS::Nerion::Detail
