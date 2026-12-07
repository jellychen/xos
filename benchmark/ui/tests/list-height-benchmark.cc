/**
 * @file list-height-benchmark.cc
 * @brief Checks and measures bulk updates to a virtual list's geometry index.
 */

#include "ui/view/container/list-row-heights.h"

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
           index.GetTop(kEstimatedRows + 1) == 1600060 && CheckEstimatedHeightBatches();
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
    return true;
}

}
