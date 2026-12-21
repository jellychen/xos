/**
 * @file rim-trial.h
 * @brief Replays shared rational rim cases and records binary64 certificates and work debits.
 */

#ifndef TS_TEST_SOLID_RIM_TRIAL_H
#define TS_TEST_SOLID_RIM_TRIAL_H

#include <solid/curve/rim-gap.h>

#include <bit>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Retains raw knots and weighted points even for deliberately invalid inputs.
 */
struct RimInput {
    /**
     * @brief Logical parameter interval.
     */
    glm::dvec2 range_;

    /**
     * @brief Spline degree.
     */
    unsigned degree_;

    /**
     * @brief Input knots.
     */
    std::vector<double> knots_;

    /**
     * @brief Homogeneous coefficients.
     */
    std::vector<glm::dvec4> poles_;
};

/**
 * @brief Loads a boundary as borrowed spans, excluding input handling from the timer.
 * @param data Owners of the arrays.
 * @param pieces Corresponding borrowed curves.
 */
inline void ReadRim(std::vector<RimInput>& data, std::vector<RimPiece>& pieces) {
    pieces.reserve(data.size());
    for (auto& entry : data) {
        unsigned n, k;
        if (!(std::cin >> entry.range_.x >> entry.range_.y >> entry.degree_ >> k >> n) ||
            k > 16384 || n > 16384) {
            throw std::runtime_error("invalid rim dimensions");
        }
        entry.knots_.resize(k);
        entry.poles_.resize(n);
        for (auto& t : entry.knots_) {
            std::cin >> t;
        }
        for (auto& p : entry.poles_) {
            std::cin >> p.x >> p.y >> p.z >> p.w;
        }
        if (!std::cin) {
            throw std::runtime_error("truncated rim");
        }
        pieces.emplace_back(
            entry.range_, RationalCurveView(entry.degree_, entry.knots_, entry.poles_));
    }
}

/**
 * @brief Emits one row per case with exact bound bits and the remaining allowance.
 * @param timing Repeat every query eight times for performance comparisons.
 */
inline void RimTrial(bool timing) {
    std::size_t id;
    while (std::cin >> id) {
        unsigned    native, mask, n, m;
        double      tolerance;
        std::size_t budget;
        if (!(std::cin >> native >> mask >> tolerance >> budget >> n >> m) || n > 513 || m > 513 ||
            (native && m != 1)) {
            throw std::runtime_error("invalid rim case");
        }
        std::vector<RimInput> a(n), b(m);
        std::vector<RimPiece> first, second;
        ReadRim(a, first);
        ReadRim(b, second);
        const std::array reversed{bool(mask & 1), bool(mask & 2)};
        const unsigned   count = timing ? 8 : 1;
        std::size_t      work  = 0;
        RimProof         result;
        const auto       start = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < count; ++i) {
            work   = budget;
            result = native ? RationalRimToNativeGap(
                                  first, second.front().second, reversed, tolerance, work)
                            : RationalRimGap(first, second, reversed, tolerance, work);
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        const auto bits    = result ? std::bit_cast<std::uint64_t>(result.gap_) : 0;
        std::cout << id << ' ' << static_cast<unsigned>(result.status_) << ' ' << bits << ' '
                  << work << ' '
                  << (timing ? std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()
                             : 0)
                  << '\n';
    }
}

}

#endif
