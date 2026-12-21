/**
 * @file list-height-benchmark.cc
 * @brief Checks and measures bulk updates to a virtual list's geometry index.
 */

#include "ui/view/controller/container/list-row-heights.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <ostream>
#include <vector>

namespace XOS::UI {
namespace {

/**
 * @brief Validate known heights, estimated gaps and lookup after overlapping batch updates.
 * @return True when the estimated index agrees with a direct calculation.
 */
bool CheckEstimatedHeightBatches() {
    constexpr std::size_t kRows     = 1025;
    constexpr double      kInfinity = std::numeric_limits<double>::infinity();
    Detail::ListRowHeights index;
    std::vector<float>     known(kRows);
    if (!index.AssignEstimated(kRows, 28)) {
        return false;
    }
    for (const std::size_t size : {1, 2, 3, 63, 64, 65, 511, 512, 513, 1025}) {
        for (std::size_t pass = 0; pass < 5; ++pass) {
            const auto         first = (pass * 71 + size) % (kRows - size + 1);
            std::vector<float> batch(size);
            std::size_t        changed = 0;
            for (std::size_t row = 0; row < size; ++row) {
                auto& old  = known[first + row];
                batch[row] = row % 3 == 0 && old > 0 ? old : 8.25f + (row + 7 * pass) % 59;
                changed += old != batch[row];
                old = batch[row];
            }
            if (index.SetRange(first, batch) != changed || index.SetRange(first, batch) != 0) {
                return false;
            }
            index.UpdateEstimate();
            double      measuredExtent = 0;
            std::size_t measuredCount  = 0;
            for (const auto height : known) {
                measuredExtent += height;
                measuredCount += height > 0;
            }
            const auto estimate = measuredExtent / measuredCount;
            double     top      = 0;
            for (std::size_t row = 0; row < kRows; ++row) {
                const auto height   = known[row] > 0 ? known[row] : estimate;
                const auto middle   = top + height / 2;
                const auto boundary = index.GetTop(row);
                if (index.GetKnownHeight(row) != known[row] ||
                    index.GetHeight(row) != static_cast<float>(height) ||
                    std::abs(boundary - top) > 1e-7 || index.Find(middle, false) != row ||
                    index.Find(middle, true) != row + 1 || index.Find(boundary, false) != row ||
                    index.Find(boundary, true) != row) {
                    return false;
                }
                // The neighboring doubles still belong to opposite sides of the boundary.
                if (row != 0 &&
                    (index.Find(std::nextafter(boundary, 0.0), false) != row - 1 ||
                     index.Find(std::nextafter(boundary, kInfinity), true) != row + 1)) {
                    return false;
                }
                top += height;
            }
            const auto end = index.GetTop(kRows);
            if (std::abs(end - top) > 1e-7 ||
                index.Find(std::nextafter(end, 0.0), false) != kRows - 1 ||
                index.Find(std::nextafter(end, 0.0), true) != kRows) {
                return false;
            }
        }
    }
    const auto  end = index.GetTop(kRows);
    const float invalid[]{42, std::numeric_limits<float>::infinity()};
    return !index.SetRange(13, invalid) && index.GetHeight(13) == known[13] &&
           index.SetRange(kRows, {}) == 0 && index.GetTop(kRows) == end && index.Append(80.5f) &&
           index.GetTop(kRows) == end && index.GetTop(kRows + 1) == end + 80.5;
}

/**
 * @brief Compare rolling indices against a direct model, including compaction and repopulation.
 * @param estimated True to mix measured rows and estimated gaps.
 * @return True when height changes and exact boundaries survive prefix removal.
 */
bool CheckRollingHeightIndex(bool estimated) {
    constexpr std::size_t  kCount    = 1025;
    constexpr double       kInfinity = std::numeric_limits<double>::infinity();
    Detail::ListRowHeights index;
    std::vector<float>     sampled(kCount, estimated ? 0.f : 28.f);
    if (!(estimated ? index.AssignEstimated(kCount, 28) : index.Assign(sampled))) {
        return false;
    }
    for (std::size_t pass = 0; pass < 26; ++pass) {
        const auto         dropped  = pass + 1 == 26 ? sampled.size() : 3 + (pass * 91) % 700;
        const auto         appended = pass + 1 == 26 ? 0 : (dropped + 17);
        const bool         known    = !estimated || pass % 2 != 0;
        std::vector<float> batch(appended, known ? 31.25f : 0.f);
        if (!(known ? index.Append(batch) : index.AppendEstimated(appended))) {
            return false;
        }
        index.DropPrefix(dropped);
        sampled.erase(sampled.begin(), sampled.begin() + dropped);
        sampled.insert(sampled.end(), batch.begin(), batch.end());
        if (sampled.empty()) {
            break;
        }
        const std::array change{16.25f, 33.75f, 42.5f};
        const auto       first = (pass * 67) % (sampled.size() - change.size() + 1);
        if (!index.SetRange(first, change)) {
            return false;
        }
        std::ranges::copy(change, sampled.begin() + first);
        index.UpdateEstimate();

        double      knownExtent = 0;
        std::size_t measured    = 0;
        for (const auto height : sampled) {
            knownExtent += height;
            measured += height != 0;
        }
        const auto estimatedHeight = knownExtent / measured;
        double     top             = 0;
        for (std::size_t row = 0; row < sampled.size(); ++row) {
            const auto boundary = index.GetTop(row);
            if (std::abs(top - boundary) > 1e-7 || index.GetKnownHeight(row) != sampled[row] ||
                index.Find(boundary, false) != row || index.Find(boundary, true) != row ||
                (row != 0 && (index.Find(std::nextafter(boundary, 0.0), false) != row - 1 ||
                              index.Find(std::nextafter(boundary, kInfinity), true) != row + 1))) {
                return false;
            }
            top += sampled[row] != 0 ? sampled[row] : estimatedHeight;
        }
        if (std::abs(top - index.GetTop(sampled.size())) > 1e-7) {
            return false;
        }
    }
    const std::array invalid{42.f, 0.f};
    const std::array restart{15.5f, 23.25f};
    return sampled.empty() && !index.IsEmpty() && index.GetTop(0) == 0 && !index.Append(invalid) &&
           index.Append(restart) && index.GetTop(2) == 38.75 && index.IsEstimated() == estimated;
}
}

/**
 * @brief Validate row boundaries against a direct sum after unaligned, overlapping updates.
 * @return True when the cumulative geometry agrees with the reference model.
 */
bool CheckListHeightIndex() {
    const float            tallBlocks[]{40000.f, 60000.f};
    Detail::ListRowHeights textIndex(100000.f);
    Detail::ListRowHeights regularIndex;
    if (regularIndex.Assign(tallBlocks) || !textIndex.Assign(tallBlocks) ||
        textIndex.Find(55000, false) != 1 || textIndex.GetTop(2) != 100000) {
        return false;
    }
    constexpr std::size_t  kRows = 1025;
    Detail::ListRowHeights index;
    std::vector<float>     heights(kRows, 20.25f);
    if (!index.Assign(heights)) {
        return false;
    }
    // Include update sizes along both sides of powers of two, plus the complete index.
    for (const std::size_t size : {1, 2, 3, 63, 64, 65, 511, 512, 513, 1025}) {
        for (std::size_t pass = 0; pass < 16; ++pass) {
            const auto  first   = (pass * 571 + size) % (heights.size() - size + 1);
            auto        batch   = std::vector<float>(size);
            std::size_t changed = 0;
            for (std::size_t row = 0; row < size; ++row) {
                auto& old  = heights[first + row];
                batch[row] = row % 3 == 0 ? old : 1.25f + (row + 9 * pass) % 59;
                changed += old != batch[row];
                old = batch[row];
            }
            if (index.SetRange(first, batch) != changed) {
                return false;
            }
            double top = 0;
            for (std::size_t row = 0; row < heights.size(); ++row) {
                if (index.GetHeight(row) != heights[row] || index.GetTop(row) != top ||
                    index.Find(top, false) != row || index.Find(top, true) != row ||
                    index.Find(top + 0.5, false) != row || index.Find(top + 0.5, true) != row + 1) {
                    return false;
                }
                top += heights[row];
            }
            if (index.GetTop(heights.size()) != top || index.Find(top, false) != heights.size()) {
                return false;
            }
        }
    }
    const auto  end = index.GetTop(heights.size());
    const float invalid[]{3.f, std::numeric_limits<float>::quiet_NaN()};
    if (index.SetRange(127, invalid) || index.GetHeight(127) != heights[127] ||
        index.GetTop(heights.size()) != end || !index.Append(70.5f) ||
        index.GetTop(heights.size()) != end || index.GetTop(heights.size() + 1) != end + 70.5) {
        return false;
    }

    constexpr std::size_t kEstimatedRows = 50000;
    const float           measured[]{16, 48};
    if (!index.AssignEstimated(kEstimatedRows, 30) || index.GetTop(kEstimatedRows) != 1500000 ||
        index.SetRange(10, measured) != 2) {
        return false;
    }
    index.UpdateEstimate();
    return index.GetHeight(10) == 16 && index.GetHeight(20) == 32 && index.GetTop(11) == 336 &&
           index.Find(340, false) == 11 && index.Find(384, true) == 12 &&
           index.GetTop(kEstimatedRows) == 1600000 && index.Append(60) &&
           index.GetTop(kEstimatedRows + 1) == 1600060 && CheckEstimatedHeightBatches() &&
           CheckRollingHeightIndex(false) && CheckRollingHeightIndex(true);
}

/**
 * @brief Measure height changes in isolation from widget binding, layout and Skia.
 * @param output Stream receiving per-update time on a fifty-thousand-row index.
 * @return True when every batch changed the expected number of rows and total extent.
 */
bool CheckListHeightPerformance(std::ostream& output) {
    using Clock                    = std::chrono::steady_clock;
    using Microseconds             = std::chrono::duration<double, std::micro>;
    constexpr std::size_t    kRows = 50000;
    const std::vector<float> initial(kRows, 20.f);
    for (const bool estimated : {false, true}) {
        for (const std::size_t size : {1, 24, 512, 50000}) {
            const auto               first = size == kRows ? 0 : 113;
            const auto               runs  = size == kRows ? 500 : 100000;
            const std::vector<float> compact(size, 20.f);
            const std::vector<float> expanded(size, 32.f);
            Detail::ListRowHeights   index;
            const bool               ready = estimated ? index.AssignEstimated(kRows, 20) &&
                                               index.SetRange(first, compact) == size
                                                       : index.Assign(initial);
            if (!ready) {
                return false;
            }
            const auto start = Clock::now();
            for (int run = 0; run < runs; ++run) {
                const auto& batch = run % 2 == 0 ? expanded : compact;
                if (index.SetRange(first, batch) != size) {
                    return false;
                }
            }
            const auto elapsed = Microseconds(Clock::now() - start).count();
            if (index.GetTop(kRows) != kRows * 20 ||
                index.GetTop(first + size) != (first + size) * 20) {
                return false;
            }
            output << size << " rows per update, " << runs << " updates on " << kRows
                   << (estimated ? " estimated" : " indexed") << " heights (us/update) "
                   << std::fixed << std::setprecision(3) << elapsed / runs << '\n';
        }
    }
    constexpr std::size_t    kRollingRows = 200000;
    constexpr std::size_t    kBatch       = 512;
    constexpr std::size_t    kBatches     = 2000;
    const std::vector<float> steady(kRollingRows, 28.5f);
    const std::vector<float> suffix(kBatch, 28.5f);
    for (const bool estimated : {false, true}) {
        Detail::ListRowHeights index;
        std::vector<double>    times(kBatches);
        if (!(estimated ? index.AssignEstimated(kRollingRows, 28.5f) : index.Assign(steady))) {
            return false;
        }
        for (auto& elapsed : times) {
            const auto start = Clock::now();
            if (!(estimated ? index.AppendEstimated(kBatch) : index.Append(suffix))) {
                return false;
            }
            index.DropPrefix(kBatch);
            elapsed = Microseconds(Clock::now() - start).count();
            if (index.GetTop(kRollingRows) != kRollingRows * 28.5 ||
                index.Find(100000 * 28.5 + .5, false) != 100000) {
                return false;
            }
        }
        std::ranges::sort(times);
        output << kRollingRows << (estimated ? " estimated" : " indexed")
               << " rows, append and expire " << kBatch << " (us/batch) p50 " << times[kBatches / 2]
               << " p95 " << times[kBatches * 95 / 100 - 1] << " max " << times.back() << '\n';
    }
    return true;
}

}
