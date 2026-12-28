/**
 * @file roll-reader.h
 * @brief Reconstructs rolling supports from independent replay inputs.
 */

#ifndef TS_TEST_SOLID_ROLL_READER_H
#define TS_TEST_SOLID_ROLL_READER_H

#include "solid/blend/fillet-roll.h"

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {

using XOS::TS::Solid::Detail::FilletRoll;
using Point = glm::dvec3;

/**
 * @brief Rejects an invalid record or a failed independent check.
 * @param valid Required condition.
 */
void Check(bool valid) {
    if (!valid) {
        throw std::runtime_error("invalid roll replay");
    }
}

/**
 * @brief Reads native double coordinates without decimal text conversions.
 * @tparam N Number of doubles per record.
 * @return Complete finite record.
 */
template <std::size_t N>
std::array<double, N> Read() {
    std::array<double, N> values;
    std::cin.read(reinterpret_cast<char*>(values.data()), N * sizeof(double));
    Check(bool(std::cin));
    for (double value : values) {
        Check(std::isfinite(value));
    }
    return values;
}

/**
 * @brief Builds a cylinder from the two rail segments and the spine.
 * @return Reconstructed cylinder with its own control net.
 */
FilletRoll Build() {
    const auto values = Read<18>();
    const auto point  = [&](int i) { return Point(values[i], values[i + 1], values[i + 2]); };
    auto       result =
        FilletRoll::Create({point(0), point(3)}, {point(6), point(9)}, {point(12), point(15)});
    Check(result.has_value());
    return std::move(*result);
}

}

#endif
