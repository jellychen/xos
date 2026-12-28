/**
 * @file variable-time.cc
 * @brief Times the isolated planar band fit for box laws in a common local frame.
 */

#include "variable-input.h"

#include "solid/blend/radius-spline.h"
#include "solid/blend/variable-arc.h"
#include "solid/blend/variable-band.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief Prepared law with the dimensions of the two perpendicular support planes.
 */
struct Request {
    /**
     * @brief Law oriented from the zero end of the spine.
     */
    RadiusSpline law_;
    /**
     * @brief Edge length and available transverse radius.
     */
    double length_, width_;
};

/**
 * @brief Loads the same box dimensions and oriented laws used in the native comparison.
 * @return Inputs expressed in a common frame with Z along the spine.
 */
std::vector<Request> Read() {
    std::vector<Request> rows;
    VariableTests::Input row;
    while (row.Read()) {
        if (row.kind_ != 'B') {
            throw std::runtime_error("expected box input");
        }
        auto law = RadiusSpline::Create(row.degree_, row.knots_, row.radii_).value();
        if (row.reverse_) {
            law = law.Reversed().value();
        }
        const auto i = row.axis_;
        rows.push_back(
            {std::move(law),
             row.size_[i],
             std::min(row.size_[(i + 1) % 3], row.size_[(i + 2) % 3])});
    }
    if (!std::cin.eof() || rows.empty()) {
        throw std::runtime_error("incomplete input");
    }
    return rows;
}

/**
 * @brief Fits every requested band, counting successful surfaces and retained poles.
 * @param rows Prepared requests.
 * @param section Fixed right-angle unit section.
 * @return Number of fits that succeeded and total control count.
 */
std::array<std::size_t, 2> Run(std::span<const Request> rows, const Curve& section) {
    std::array<std::size_t, 2> totals{};
    for (const auto& row : rows) {
        const auto band = Detail::VariableBand(
            row.law_.Profile(), section, {0., 0., 0.}, {0., 0., row.length_}, 2., row.width_);
        if (band) {
            ++totals[0];
            totals[1] += band.ControlNet()->controls_.size();
        }
    }
    return totals;
}

}

/**
 * @brief Warms the fitter and measures five batches without input or output in the timed loop.
 * @return Nonzero if the number of accepted fits or controls changes across repetitions.
 */
int main() {
    const auto rows = Read();
    const auto section =
        Detail::VariableArc({1., 1., 0.}, {-1., 0., 0.}, {0., -1., 0.}, 90., 1.).value();
    const auto expected = Run(rows, section);
    using Clock         = std::chrono::steady_clock;
    const auto start    = Clock::now();
    for (unsigned i = 0; i < 5; ++i) {
        if (Run(rows, section) != expected) {
            return 1;
        }
    }
    const std::chrono::duration<double, std::micro> time = Clock::now() - start;
    std::cout << rows.size() << ' ' << expected[0] << ' ' << expected[1] << ' '
              << time.count() / (5 * rows.size()) << '\n';
}
