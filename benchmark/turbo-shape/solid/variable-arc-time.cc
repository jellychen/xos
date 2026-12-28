/**
 * @file variable-arc-time.cc
 * @brief Measures independent cubic sections under both executive radius tolerances.
 */

#include "variable-input.h"
#include "solid/blend/variable-arc.h"

#include <chrono>
#include <iostream>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using VariableTests::Input;

/**
 * @brief Fits the same sections as the binary64 control comparison, without serializing them.
 * @param rows Complete shared and per-edge request streams.
 * @return Total control count and a checksum of every coordinate.
 */
std::pair<std::size_t, double> Run(std::span<const Input> rows) {
    std::size_t count = 0;
    double      sum   = 0.;
    for (const auto& row : rows) {
        const auto r   = row.radius_;
        const auto arc = XOS::TS::Solid::Detail::VariableArc(
            {r, r, 0.}, {0., -1., 0.}, {-1., 0., 0.}, row.degrees_, r, row.kind_ == 'P');
        if (!arc) {
            throw std::runtime_error("missing section");
        }
        count += arc->Controls().size();
        for (const auto p : arc->Controls()) {
            sum += p.x + p.y + p.z;
        }
    }
    return {count, sum};
}

}

/**
 * @brief Warms all systems before timing sixteen repetitions.
 * @return Nonzero on changed inputs, coefficients or counts.
 */
int main() {
    std::vector<Input> rows;
    Input              row;
    while (row.Read()) {
        if (row.kind_ != 'A' && row.kind_ != 'P') {
            return 1;
        }
        rows.push_back(row);
    }
    const auto expected = Run(rows);
    if (!std::cin.eof() || rows.size() != 2400 || expected.first != 14397) {
        return 1;
    }
    using Clock      = std::chrono::steady_clock;
    const auto start = Clock::now();
    for (unsigned i = 0; i < 16; ++i) {
        if (Run(rows) != expected) {
            return 1;
        }
    }
    const std::chrono::duration<double, std::nano> elapsed = Clock::now() - start;
    std::cout << expected.first;
    VariableTests::Bits(expected.second);
    std::cout << ' ' << elapsed.count() / (rows.size() * 16) << '\n';
}
