/**
 * @file variable-input.h
 * @brief Describes a single native law evaluation, section fit or variable round.
 */

#ifndef TS_TEST_SOLID_VARIABLE_INPUT_H
#define TS_TEST_SOLID_VARIABLE_INPUT_H

#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <vector>

namespace VariableTests {

/**
 * @brief Shared raw input only. Neither evaluator borrows geometry from the other.
 */
struct Input {
    /**
     * @brief Operation, stream position and spline degree.
     */
    char     kind_{};
    unsigned id_{}, degree_{};

    /**
     * @brief Raw scalar spline, preserving repeated knots.
     */
    std::vector<double> radii_, knots_;

    /**
     * @brief Edge bounds, law fraction, parameter and orientation for a derivative query.
     */
    double lo_{}, hi_{}, a_{}, b_{}, t_{};
    bool   reverse_{};

    /**
     * @brief Stock dimensions, two corner bits and edge direction, or arc angle and radius.
     */
    std::array<double, 3> size_{};
    unsigned              corner_{}, axis_{};
    double                degrees_{}, radius_{};

    /**
     * @brief Reads a complete input row, rejecting malformed lengths before allocation.
     * @return Whether a full operation was read.
     */
    bool Read() {
        if (!(std::cin >> id_ >> kind_)) {
            return false;
        }
        if (kind_ == 'A' || kind_ == 'P') {
            return bool(std::cin >> degrees_ >> radius_);
        }
        unsigned count;
        if (!(std::cin >> degree_ >> count) || !degree_ || degree_ > 3 || count <= degree_ ||
            count > 100) {
            return false;
        }
        radii_.resize(count);
        knots_.resize(count + degree_ + 1);
        for (auto& r : radii_) {
            std::cin >> r;
        }
        for (auto& k : knots_) {
            std::cin >> k;
        }
        if (kind_ == 'J') {
            return bool(std::cin >> lo_ >> hi_ >> a_ >> b_ >> t_ >> reverse_);
        }
        if (kind_ == 'L') {
            axis_        = 0;
            double width = 0.;
            if (!(std::cin >> width >> reverse_) || !(width > 0. && width < 20.)) {
                return false;
            }
            size_ = {40., width, 15.};
            return true;
        }
        if (kind_ == 'B') {
            return (std::cin >> size_[0] >> size_[1] >> size_[2] >> axis_ >> corner_ >> reverse_) &&
                   axis_ < 3 && corner_ < 4;
        }
        size_   = {20., 20., 20.};
        axis_   = 2;
        corner_ = 0;
        return (kind_ == 'C' || kind_ == 'D') && bool(std::cin >> reverse_);
    }

    /**
     * @brief Returns the midpoint of the selected stock edge.
     * @return Position in world coordinates.
     */
    std::array<double, 3> Pick() const {
        if (kind_ == 'L') {
            return {20., 0., 15.};
        }
        std::array<double, 3> p{};
        p[axis_] = size_[axis_] / 2.;
        for (unsigned i = 0; i < 2; ++i) {
            const auto index = (axis_ + 1 + i) % 3;
            if (corner_ & (1u << i)) {
                p[index] = size_[index];
            }
        }
        return p;
    }
};

/**
 * @brief Prints the full binary64 payload including the sign of zero.
 * @param x Floating result.
 */
inline void Bits(double x) {
    std::cout << ' ' << std::bit_cast<std::uint64_t>(x);
}

}

#endif
