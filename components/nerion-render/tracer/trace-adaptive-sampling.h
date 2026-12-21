/**
 * @file trace-adaptive-sampling.h
 * @brief Estimate per-pixel sampling error and retire converged tiles.
 */

#ifndef NXR_RENDER_TRACER_TRACE_ADAPTIVE_SAMPLING_H
#define NXR_RENDER_TRACER_TRACE_ADAPTIVE_SAMPLING_H

#include "trace-options.h"
#include "trace-sampling.h"
#include "trace-tile-plan.h"
#include "../core/color.h"

#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Measure independent sample groups from either host or GPU path integration.
 * @details The scheduler owns each tile exclusively while merging a group. Statistics
 *          can be queried between full passes, after all outstanding groups are merged.
 */
class TraceAdaptiveSampling final {
public:

    /**
     * @brief Allocate adaptive statistics and configure the tile grid.
     * @param options Validated precision, image and tile settings.
     */
    explicit TraceAdaptiveSampling(const TraceOptions& options);

    /**
     * @brief Borrow the logical adaptive tiles used for all passes.
     * @return Immutable tile plan.
     */
    [[nodiscard]] const TraceTilePlan& Plan() const noexcept {
        return plan_;
    }

    /**
     * @brief Borrow the scratch sums written by the host or device for this pass.
     * @return Full-frame scratch buffer with independent tile regions.
     */
    [[nodiscard]] std::span<Color> Batch() noexcept {
        return batch_;
    }

    /**
     * @brief Check whether a logical tile needs additional samples.
     * @param tile Tile index in Plan().
     * @return True when the tile met its error threshold.
     */
    [[nodiscard]] bool Converged(std::size_t tile) const noexcept {
        return tiles_[tile].converged_;
    }

    /**
     * @brief Stop at the first active tile without computing full sampling statistics.
     */
    [[nodiscard]] bool AllConverged() const noexcept;

    /**
     * @brief Test whether every pixel is still in the initial sampling groups.
     * @param samples Samples completed before this pass.
     */
    [[nodiscard]] bool AllActive(unsigned samples) const noexcept {
        return samples < initial_batch_ * initial_groups_ || samples < min_samples_;
    }

    /**
     * @brief Skip tiles already merged by a rectangular dispatch from a preceding row.
     * @param tile Logical tile in the adaptive grid.
     * @param end Exclusive end sample of the current pass.
     * @return True for an active tile still awaiting work in this pass.
     */
    [[nodiscard]] bool PendingTile(std::size_t tile, unsigned end) const noexcept {
        return !tiles_[tile].converged_ && tiles_[tile].samples_ < end;
    }

    /**
     * @brief Find the next sample count for a convergence check, bounded by the SPP cap.
     * @param samples Current completed sample index, below the cap.
     * @return Next statistical batch boundary.
     */
    [[nodiscard]] unsigned NextCheck(unsigned samples) const noexcept;

    /**
     * @brief Test whether the completed pass ended a statistical batch.
     * @param samples Nonzero completed sample index.
     * @return True when the scratch sums can be merged into the convergence estimate.
     */
    [[nodiscard]] bool CheckDue(unsigned samples) const noexcept {
        return NextCheck(samples - 1) == samples;
    }

    /**
     * @brief Merge one complete tile's sample group and update its error estimate.
     * @param tile Tile index in Plan().
     * @param samples Sample count after the current group.
     * @param pixels Full-frame accumulated sums.
     */
    void Merge(std::size_t tile, unsigned samples, std::span<Color> pixels) noexcept;

    /**
     * @brief Read a pixel's outstanding sum before a statistical batch is complete.
     * @param pixel Row-major image index.
     * @return Four premultiplied channel sums, all zero after a merge.
     */
    [[nodiscard]] Color Pending(std::size_t pixel) const noexcept {
        return batch_[pixel];
    }

    /**
     * @brief Report the number of completed samples at a pixel, including preview splits.
     * @param pixel Row-major image index.
     * @param samples Completed samples in tiles that are still active.
     * @return Sample count of the enclosing tile.
     */
    [[nodiscard]] unsigned Samples(std::size_t pixel, unsigned samples) const noexcept;

    /**
     * @brief Summarize the completed frame work and precision.
     * @param samples Completed samples in tiles that are still active.
     * @return Actual adaptive sampling metadata.
     */
    [[nodiscard]] TraceSampling Summary(unsigned samples) const noexcept;

private:

    /**
     * @brief Require two consecutive successes starting at the fourth group.
     */
    static constexpr unsigned initial_groups_ = 5;

    /**
     * @brief Track equally sampled pixels in one tile across successive groups.
     */
    struct Tile {
        /**
         * @brief Completed pixel sample count, nonempty group count and precision state.
         */
        unsigned samples_{}, groups_{};
        bool     within_target_{}, converged_{};
    };

    /**
     * @brief Frame geometry, sample bounds, group sizes and relative error target.
     */
    PixelSize     frame_, tile_size_;
    TraceTilePlan plan_;
    unsigned      min_samples_, max_samples_, initial_batch_, batch_limit_;
    float         threshold_;

    /**
     * @brief Per-pixel scratch sums and weighted squared deviations in premultiplied RGBA.
     */
    std::vector<Color> batch_, moments_;

    /**
     * @brief Per-tile sample counters and convergence state.
     */
    std::vector<Tile> tiles_;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_ADAPTIVE_SAMPLING_H
