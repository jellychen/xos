/**
 * @file level-set-filter.cc
 * @brief Evolves a signed narrow band with Godunov gradients and fifth-order WENO stencils.
 */

#include "distance-grid.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Axes.
 */
constexpr std::array<Lattice, 3> kAxes{Lattice(1, 0, 0), Lattice(0, 1, 0), Lattice(0, 0, 1)};

/**
 * @brief Computes the weno result for level sets.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @param d Distance or scalar coefficient.
 * @param e Element index.
 * @return Computed float.
 */
float Weno(float a, float b, float c, float d, float e) {
    auto square = [](auto value) { return value * value; };
    auto weight = [&](double gamma, auto slope, float curvature) {
        const double variation = (13.0 / 12.0) * square(curvature) + 0.25 * square(slope);
        return gamma / square(variation + 1e-6 * double(0.01f));
    };
    const auto left   = weight(0.1, a - 4 * b + 3.0 * c, a - 2 * b + c);
    const auto center = weight(0.6, b - d, b - 2 * c + d);
    const auto right  = weight(0.3, 3.0 * c - 4 * d + e, c - 2 * d + e);
    const auto sum    = left * (2.0 * a - 7.0 * b + 11.0 * c) + center * (5.0 * c - b + 2.0 * d) +
                     right * (2.0 * c + 5.0 * d - e);
    return float(float(sum) / (6.0 * (left + center + right)));
}

/**
 * @brief Computes the gradient result for level sets.
 * @param grid Grid.
 * @param p Sample or position in model space.
 * @param value Value to store or compare.
 * @param firstOrder Flag controlling first order.
 * @return Gradient.
 */
float Gradient(const DistanceGrid& grid, Lattice p, float value, bool firstOrder) {
    float squared = 0;
    for (const auto& axis : kAxes) {
        const float previous = grid.At(p - axis), next = grid.At(p + axis);
        float       left = value - previous, right = next - value;
        if (!firstOrder) {
            const float low = grid.At(p - 2 * axis), high = grid.At(p + 2 * axis);
            const float a = low - grid.At(p - 3 * axis), b = previous - low, c = high - next,
                        d        = grid.At(p + 3 * axis) - high;
            const float backward = Weno(a, b, left, right, c);
            right                = Weno(d, c, right, left, b);
            left                 = backward;
        }
        const float upwind =
            value > 0 ? std::max({0.f, left, -right}) : std::max({0.f, -left, right});
        const float term = upwind * upwind;
        squared += term;
    }

    return squared;
}

/**
 * @brief Evaluates from a stable read-only field and commits only after every worker joins.
 * @param columns Columns.
 * @param evaluate Evaluate.
 */
template <class Operation>
void Update(DistanceGrid::Columns& columns, Operation evaluate) {
    std::vector<std::pair<DistanceGrid::Key, DistanceGrid::Line*>> batch;
    std::vector<size_t>                                            offsets;
    size_t                                                         total = 0;
    for (auto& [key, line] : columns) {
        batch.emplace_back(key, &line);
        offsets.push_back(total);
        total += line.size();
    }
    std::vector<float> next(total);
    Base::ParallelFor(batch.size(), 128, [&](size_t i) {
        const auto [key, line] = batch[i];
        size_t j               = offsets[i];
        for (const auto& [z, value] : *line) {
            next[j++] = evaluate(DistanceGrid::Position(key, z), value);
        }
    });
    for (size_t i = 0; i < batch.size(); ++i) {
        size_t j = offsets[i];
        for (auto& item : *batch[i].second) {
            item.second = next[j++];
        }
    }
}
}

/**
 * @brief Scales a nonzero vector to unit length.
 * @param initial Flag controlling initial.
 */
void DistanceGrid::Normalize(bool initial) {
    const float shift = initial ? 0.8f * spacing_ : 0;
    if (initial) {
        for (auto& [key, line] : lines_) {
            for (auto& sample : line) {
                sample.second -= shift;
            }
        }
    }
    const float dt      = initial ? spacing_ : spacing_ * 0.3f;
    const float inverse = 1.f / spacing_;
    Update(lines_, [&](Lattice p, float value) {
        const auto  gradient  = Gradient(*this, p, value, initial);
        const float length    = std::sqrt(value * value + gradient) + (initial ? 0.f : 1e-8f);
        const float sign      = length > 0 ? value / length : 0;
        const float corrected = value - dt * sign * (std::sqrt(gradient) * inverse - 1.f);
        return initial ? std::min(corrected, value) + (shift - 1e-7f) : corrected;
    });
}

/**
 * @brief Performs the track step for level sets.
 */
void DistanceGrid::Track() {
    Columns added;
    Visit([&](auto p, float) {
        for (const auto& axis : kAxes) {
            for (auto q : {p - axis, p + axis}) {
                if (!Active(q)) {
                    Insert(added[Column(q.x, q.y)], q.z, At(q));
                }
            }
        }
    });
    for (auto& [key, line] : added) {
        auto& destination = lines_[key];
        for (auto [z, value] : line) {
            Insert(destination, z, value);
        }
    }

    for (int iteration = 0; iteration < 3; ++iteration) {
        Normalize(false);
    }
    Trim();
}

/**
 * @brief Returns the current displacement.
 * @param distance Distance in model units.
 */
void DistanceGrid::Offset(float distance) {
    const float step = 0.5f * spacing_;
    for (double remaining = std::abs(distance); remaining > 0.001f * step && !Empty();) {
        const float delta = std::min(step, float(remaining));
        for (auto& [key, line] : lines_) {
            for (auto& sample : line) {
                sample.second += std::copysign(delta, distance);
            }
        }
        Track();
        remaining -= delta;
    }
}

/**
 * @brief Applies a Laplacian smoothing step to the active distance field.
 */
void DistanceGrid::Laplacian() {
    Update(lines_, [&](Lattice p, float value) {
        float sum = 0;
        for (const auto& axis : kAxes) {
            sum += At(p - axis);
            sum += At(p + axis);
        }
        const float square    = spacing_ * spacing_;
        const float laplacian = (1.f / square) * (sum - 6 * value);
        return std::fma(square / 6.f, laplacian, value);
    });
    Track();
}
}
