/**
 * @file roll-samples.h
 * @brief Shared parameters for native and reconstructed cylindrical positions.
 */

#ifndef TS_TEST_SOLID_ROLL_SAMPLES_H
#define TS_TEST_SOLID_ROLL_SAMPLES_H

#include <array>

namespace {

/**
 * @brief Visits ends, nominal rail limits, the arc interior and both sides of the polar cutoff.
 * @tparam Visitor Callable accepting generator and angular coordinates.
 * @param visit Synchronous consumer of each parameter pair.
 */
template <class Visitor>
void SampleRoll(const Visitor& visit) {
    constexpr std::array kRows{0., .25, .5, .75, 1.};
    constexpr std::array kAngles{
        0., 1.e-12, 2.e-12, .125, .375, .5, .625, .875, 1. - 2.e-12, 1. - 1.e-12, 1.};
    for (double u : kRows) {
        for (double v : kAngles) {
            visit(u, v);
        }
    }
}

}

#endif
