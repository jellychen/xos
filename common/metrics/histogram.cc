/**
 * @file histogram.cc
 * @brief Implements bucket lookup and consistent counter snapshots.
 */

#include "histogram.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Increment one telemetry counter without wrapping.
 * @param counter Count updated in place.
 */
void Increment(std::uint64_t& counter) noexcept {
    if (counter != std::numeric_limits<std::uint64_t>::max()) {
        ++counter;
    }
}

}  // namespace

/**
 * @brief Store strictly ascending sample thresholds and initialize the counters.
 * @param upperBounds Inclusive limits in the caller's measurement units.
 * @throws std::invalid_argument If the supplied order is invalid.
 * @throws std::bad_alloc If counter storage cannot be allocated.
 */
Histogram::Histogram(std::vector<std::int64_t> upperBounds)
    : upper_bounds_(std::move(upperBounds)), bucket_counts_(upper_bounds_.size() + 1, 0) {
    if (std::adjacent_find(upper_bounds_.begin(), upper_bounds_.end(), std::greater_equal<>{}) !=
        upper_bounds_.end()) {
        throw std::invalid_argument("Histogram bounds must be strictly ascending");
    }
}

/**
 * @brief Select one bucket and update its counter and the observed extremes.
 * @param sample Measurement to record.
 */
void Histogram::Record(std::int64_t sample) {
    // Lookup needs no lock because thresholds do not change over the lifetime of the histogram.
    const auto bound = std::lower_bound(upper_bounds_.begin(), upper_bounds_.end(), sample);
    const auto index = static_cast<std::size_t>(bound - upper_bounds_.begin());
    const std::lock_guard lock(mutex_);
    Increment(bucket_counts_[index]);
    Increment(count_);
    min_ = std::min(min_.value_or(sample), sample);
    max_ = std::max(max_.value_or(sample), sample);
}

/**
 * @brief Read an internally consistent histogram sample.
 * @return Independent copy of the thresholds, counts and observed range.
 * @throws std::bad_alloc If the copied vectors cannot be allocated.
 */
HistogramSnapshot Histogram::Snapshot() const {
    // Threshold allocation can happen before acquiring the mutable counters' lock.
    HistogramSnapshot snapshot;
    snapshot.upper_bounds_ = upper_bounds_;
    snapshot.bucket_counts_.resize(upper_bounds_.size() + 1);
    {
        const std::lock_guard lock(mutex_);
        std::copy(bucket_counts_.begin(), bucket_counts_.end(), snapshot.bucket_counts_.begin());
        snapshot.count_ = count_;
        snapshot.min_   = min_;
        snapshot.max_   = max_;
    }
    return snapshot;
}

}  // namespace XOS::Common
