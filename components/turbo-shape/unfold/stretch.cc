/**
 * @file stretch.cc
 * @brief Reduces edge-length distortion while preserving pins and triangle orientation.
 */

#include "chart.h"

#include <algorithm>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Computes the orientation result for UV parameterization.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @return Orientation.
 */
double Orientation(const Texel& a, const Texel& b, const Texel& c) {
    return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
}
}

/**
 * @brief Optimizes the UV coordinates of one connected chart.
 * @param chart UV island in solver-local coordinates.
 * @param iterations Number of update passes.
 * @param blend Blend.
 */
void RelaxChart(Chart& chart, unsigned iterations, double blend) {
    auto&               values = chart.coordinates_;
    std::vector<Texel>  deltas(values.size());
    std::vector<double> sums(values.size());
    for (unsigned pass = 0; pass < iterations; ++pass) {
        std::fill(deltas.begin(), deltas.end(), Texel::Zero());
        std::fill(sums.begin(), sums.end(), 0.0);
        for (const auto& tri : chart.triangles_) {
            const auto [a, b, c] = tri;
            const double area    = (chart.positions_[a] - chart.positions_[b])
                                    .cross(chart.positions_[c] - chart.positions_[a])
                                    .norm();
            if (area <= 0) {
                continue;
            }
            const double scale =
                std::sqrt(std::abs(Orientation(values[a], values[b], values[c])) / area);
            for (int k = 0; k < 3; ++k) {
                const int   i = tri[k], j = tri[(k + 1) % 3];
                const Texel edge = values[j] - values[i];
                if (edge.squaredNorm() == 0) {
                    continue;
                }
                const double desired = (chart.positions_[j] - chart.positions_[i]).norm() * scale;
                const Texel  correction = edge * float(1 - desired / edge.norm());
                deltas[i] += correction;
                deltas[j] -= correction;
                ++sums[i];
                ++sums[j];
            }
        }

        for (size_t i = 0; i < values.size(); ++i) {
            if (chart.pinned_[i] || !chart.selected_[i] || chart.boundary_[i] || !sums[i]) {
                deltas[i].setZero();
            } else {
                deltas[i] *= blend / sums[i];
            }
        }
        double step = 1;
        for (; step > 1e-6; step *= 0.5) {
            bool flipped = false;
            for (const auto& [a, b, c] : chart.triangles_) {
                if (Orientation(values[a], values[b], values[c]) *
                        Orientation(
                            values[a] + step * deltas[a],
                            values[b] + step * deltas[b],
                            values[c] + step * deltas[c]) <=
                    0) {
                    flipped = true;
                    break;
                }
            }
            if (!flipped) {
                break;
            }
        }
        if (step <= 1e-6) {
            break;
        }

        for (size_t i = 0; i < values.size(); ++i) {
            values[i] += step * deltas[i];
        }
    }
}
}
