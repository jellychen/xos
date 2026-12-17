/**
 * @file uv-heavy.h
 * @brief Builds large connected surfaces with independent topology and seam patterns.
 */

#ifndef TS_TEST_UV_HEAVY_H
#define TS_TEST_UV_HEAVY_H

#include "uv-shapes.h"

#include <stdexcept>

namespace XOS::TS::Test {

/**
 * @brief Heavy families.
 */
inline constexpr std::array kHeavyFamilies = {
    "perforated",
    "annular",
    "comb",
    "torus-cuts",
    "junction",
    "tube-slits",
    "bridge",
    "cross-cuts",
    "pinched",
    "folded-shell"};

/**
 * @brief Creates a mesh with over 100,000 triangles, including shared-edge and pinched cases.
 * @param id Zero-based family and variant number in the range from 0 through 99.
 * @return One model whose faces use a common vertex index space.
 * @throws std::invalid_argument If the requested case is outside the suite.
 * @throws std::runtime_error If the model would not meet the face-count threshold.
 */
inline Shape GenerateHeavy(unsigned id) {
    if (id >= 100) {
        throw std::invalid_argument("Unknown heavy UV case");
    }

    /*
     * Pi.
     */
    constexpr double kPi    = std::numbers::pi;
    const unsigned   family = id / 10, variant = id % 10;
    const unsigned   width = 248 + variant, height = 233 + (variant * 7) % 13;
    const bool       periodic = family == 1 || family == 3 || family == 5;
    const unsigned   stride = width + !periodic, rows = height + (family != 3);
    auto  index = [&](unsigned x, unsigned y) { return (y % rows) * stride + x % stride; };
    Shape shape;
    shape.points_.reserve(stride * rows);
    shape.triangles_.reserve(width * height * 2);
    const double phase = variant * .31;
    std::mt19937 diagonal(0xa671u + id);
    for (unsigned j = 0; j < rows; ++j) {
        for (unsigned i = 0; i < stride; ++i) {
            const double u = double(i) / width, v = double(j) / height, t = 2 * kPi * u,
                         h = 2 * kPi * v;
            double x = 2 * u - 1, y = 2 * v - 1,
                   z = .065 * std::sin(10 * u + phase) * std::cos(9 * v);
            if (family == 1) {
                const double r = .4 + v + .06 * std::cos(7 * t + phase);
                x              = r * std::cos(t);
                y              = -r * std::sin(t);
                z              = .04 * std::cos(4 * t + h);
            } else if (family == 3) {
                const double minor = .22 + .01 * variant, r = 1 + minor * std::cos(h);
                x = r * std::cos(t);
                y = r * std::sin(t);
                z = minor * std::sin(h);
            } else if (family == 5) {
                const double r = .55 + .1 * std::cos(3 * t + h + phase);
                x              = r * std::cos(t);
                y              = r * std::sin(t);
                z              = 2 * v;
            } else if (family == 9) {
                z = .14 * std::abs(std::sin(15 * u + phase)) +
                    .11 * std::abs(std::cos(11 * v + phase));
            }
            shape.points_.push_back({float(x), float(y), float(z)});
        }
    }

    for (unsigned j = 0; j < height; ++j) {
        for (unsigned i = 0; i < width; ++i) {
            const int dx = int(i) - int(width / 2), dy = int(j) - int(height / 2);
            if (family == 0 && (i + variant) % 37 < 7 && (j + variant) % 31 < 6 && i > 8 && j > 8) {
                continue;
            }
            if (family == 1 && i % 61 < 6 && j % 47 < 4 && j > 10 && j + 8 < height) {
                continue;
            }
            if (family == 2 && i % 32 < 3 && j > height / 3 + variant) {
                continue;
            }
            if (family == 6 && std::abs(dx) < 7 && std::abs(dy) > 4 + int(variant)) {
                continue;
            }
            if (family == 8 && ((dx < 0 && dy >= 0) || (dx >= 0 && dy < 0)) && std::abs(dx) < 18 &&
                std::abs(dy) < 18) {
                continue;
            }
            const unsigned a = index(i, j), b = index(i + 1, j), c = index(i + 1, j + 1),
                           d = index(i, j + 1);
            Quad(shape, a, b, c, d, (diagonal() & 1) != 0);
            if ((family == 3 && i == 0) || (family == 5 && i % 42 == 0 && j > 6 + variant) ||
                (family == 7 && i % 47 == 0) ||
                (family == 9 && i == width / 2 && j < height * 2 / 3)) {
                shape.seams_.push_back({a, d});
            }
            if ((family == 3 && j == 0) || (family == 7 && j % 53 == 0)) {
                shape.seams_.push_back({a, b});
            }
        }
    }
    if (family == 4) {
        /*
         * The first row of the fin borrows an interior edge chain. Each edge on
         * that chain now has three incident faces instead of a manifold pair.
         */
        unsigned previous = index(0, height / 2);
        for (unsigned k = 1; k <= 18 + variant; ++k) {
            const unsigned current = static_cast<unsigned>(shape.points_.size());
            for (unsigned i = 0; i <= width; ++i) {
                auto point = shape.points_[index(i, height / 2)];
                point[2] += float(k) * .01f;
                shape.points_.push_back(point);
                if (i) {
                    Quad(
                        shape, previous + i - 1, previous + i, current + i, current + i - 1, false);
                }
            }
            previous = current;
        }
    }
    if (shape.triangles_.size() <= 100000) {
        throw std::runtime_error("UV stress model too small");
    }

    return shape;
}
}

#endif
