/**
 * @file rail-stock.h
 * @brief Reads axis-aligned box edges independently of the SMLib topology.
 */

#ifndef TS_TEST_SOLID_RAIL_STOCK_H
#define TS_TEST_SOLID_RAIL_STOCK_H

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace RailStock {

using Point = std::array<double, 3>;
using Pair  = std::array<double, 2>;

/**
 * @brief Rejects malformed fixtures before deriving any edge coordinate.
 * @param ok Required input or orientation condition.
 */
inline void Require(bool ok) {
    if (!ok) {
        throw std::runtime_error("invalid two-radius box");
    }
}

/**
 * @brief Defines one picked edge by its midpoint, generator and positive radius.
 */
struct Pick {
    /**
     * @brief World midpoint of the selected generator.
     */
    Point midpoint_;

    /**
     * @brief World coordinate index along the selected edge.
     */
    unsigned axis_;

    /**
     * @brief Constant radius in model units.
     */
    double radius_;
};

/**
 * @brief Reads a complete box edge independently of any upstream topology identifiers.
 * @param size Positive Cartesian dimensions of the stock.
 * @return Validated edge selection in input order.
 */
inline Pick Read(const Point& size) {
    Pick     result{};
    unsigned count = 0;
    for (unsigned i = 0; i < 3; ++i) {
        double x;
        Require(bool(std::cin >> x));
        result.midpoint_[i] = x;
        if (x == .5 * size[i]) {
            result.axis_ = i;
            ++count;
        } else {
            Require(x == 0. || x == size[i]);
        }
    }
    Require(
        count == 1 && (std::cin >> result.radius_) && result.radius_ > 0. &&
        result.radius_ < *std::ranges::min_element(size));
    return result;
}

/**
 * @brief Orders the in-plane coordinates around a generator directed from low to high.
 * @param edge Selected box edge.
 * @return Varying directions of the two supporting trims in rail order.
 */
inline std::array<unsigned, 2> Axes(const Pick& edge) {
    unsigned a = (edge.axis_ + 1) % 3, b = (edge.axis_ + 2) % 3;
    if ((edge.midpoint_[a] == 0.) != (edge.midpoint_[b] == 0.)) {
        std::swap(a, b);
    }
    return {a, b};
}

/**
 * @brief Identifies the planes reflected by the box orientation pass.
 * @param edge Selected box edge.
 * @param fixed Axis normal to the support.
 * @return True on the negative X, positive Y and negative Z faces.
 */
inline bool Swapped(const Pick& edge, unsigned fixed) {
    return (fixed == 1) == (edge.midpoint_[fixed] != 0.);
}

}

#endif
