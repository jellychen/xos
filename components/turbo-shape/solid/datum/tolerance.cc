/**
 * @file tolerance.cc
 * @brief Selects the spatial coincidence tolerance from a model size.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "tolerance.h"

#include <cmath>

namespace XOS::TS::Solid {

/**
 * @brief Applies the ordered size bands of SmTol, including its default-size sentinel.
 * @param size Characteristic size in model units.
 * @return Zone distance in the same units.
 */
double ZoneToleranceForSize(double size) noexcept {
    if (size == 9876543.21 || (size >= .5 && size <= 500.)) {
        return 1.e-5;
    }
    if (size > 500. && size <= 50000.) {
        return 1.e-4;
    }
    if (size >= .005 && size < .5) {
        return 1.e-6;
    }
    if (size > 50000. && size <= 5.e6) {
        return 1.e-3;
    }
    if (size >= .00005 && size < .005) {
        return 1.e-7;
    }
    return size == 0. ? 0. : std::pow(10., std::floor(.5 * std::log10(std::abs(size)))) * 1.e-5;
}

}
