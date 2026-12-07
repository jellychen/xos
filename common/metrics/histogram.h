/**
 * @file histogram.h
 * @brief Aggregates signed integer measurements into fixed buckets.
 */

#ifndef COMMON_METRICS_HISTOGRAM_H
#define COMMON_METRICS_HISTOGRAM_H

#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

namespace XOS::Common {

/**
 * @brief Consistent snapshot of a histogram's counts and observed range.
 */
struct HistogramSnapshot {
    /**
     * @brief Inclusive bucket upper bounds in ascending order.
     */
    std::vector<std::int64_t> upper_bounds_;

    /**
     * @brief Counters for the bounded buckets, followed by one counter above the last bound.
     */
    std::vector<std::uint64_t> bucket_counts_;

    /**
     * @brief Total sample count, saturated at UINT64_MAX.
     */
    std::uint64_t count_ = 0;

    // The observed extremes remain empty until a sample has been recorded.
    std::optional<std::int64_t> min_;
    std::optional<std::int64_t> max_;
};

/**
 * @brief Records process-local integer samples with consistent concurrent snapshots.
 * @details Bucket thresholds and sample units are chosen by the caller. A sample equal to a
 *          threshold belongs to that threshold's bucket. Every counter saturates at UINT64_MAX.
 */
class Histogram final {
public:

    /**
     * @brief Create a histogram with a fixed set of inclusive bucket thresholds.
     * @param upperBounds Strictly ascending thresholds. An empty list creates one bucket.
     * @throws std::invalid_argument If thresholds repeat or are out of order.
     * @throws std::bad_alloc If bucket storage cannot be allocated.
     */
    explicit Histogram(std::vector<std::int64_t> upperBounds);

    /**
     * @brief Add one measurement to the appropriate bucket and update the observed range.
     * @param sample Measurement in the units used by the thresholds.
     */
    void Record(std::int64_t sample);

    /**
     * @brief Copy all counts and extremes from a single point in time.
     * @return Owned snapshot suitable for exporting or aggregating elsewhere.
     * @throws std::bad_alloc If the snapshot cannot allocate storage.
     */
    [[nodiscard]] HistogramSnapshot Snapshot() const;

private:

    /**
     * @brief Guards writes and snapshots of the counters and sample extremes.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Fixed bucket thresholds, read concurrently after construction.
     */
    const std::vector<std::int64_t> upper_bounds_;

    /**
     * @brief Counts, with one overflow bucket beyond the supplied thresholds.
     */
    std::vector<std::uint64_t> bucket_counts_;

    // The mutex guards the total number of samples and the two observed extremes.
    std::uint64_t               count_ = 0;
    std::optional<std::int64_t> min_;
    std::optional<std::int64_t> max_;
};

}  // namespace XOS::Common

#endif  // COMMON_METRICS_HISTOGRAM_H
