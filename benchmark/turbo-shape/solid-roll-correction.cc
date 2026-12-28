/**
 * @file solid-roll-correction.cc
 * @brief Replays native cylindrical boundary candidates without providing finished supports.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "solid/blend/roll-correction.h"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace {

using namespace XOS::TS::Solid::Detail;

/**
 * @brief Rejects malformed test records or unexpected kernel responses.
 * @param valid Test invariant.
 */
void Check(bool valid) {
    if (!valid) {
        throw std::runtime_error("invalid roll correction replay");
    }
}

/**
 * @brief Reads a complete fixed-size binary record.
 * @tparam N Number of native doubles.
 * @return Finite input coordinates.
 */
template <std::size_t N>
std::array<double, N> Read() {
    std::array<double, N> row;
    std::cin.read(reinterpret_cast<char*>(row.data()), N * sizeof(double));
    Check(bool(std::cin));
    for (double value : row) {
        Check(std::isfinite(value));
    }
    return row;
}

/**
 * @brief Reconstructs the cylindrical chart using only the two contact lines and center path.
 * @return The new support in the original parametrization.
 */
FilletRoll ReadRoll() {
    const auto values = Read<18>();
    const auto point  = [&](int offset) {
        return glm::dvec3(values[offset], values[offset + 1], values[offset + 2]);
    };
    auto roll =
        FilletRoll::Create({point(0), point(3)}, {point(6), point(9)}, {point(12), point(15)});
    Check(roll.has_value());
    return std::move(*roll);
}

/**
 * @brief Verifies invalid inputs and strict acceptance at an exactly measured gap.
 * @param first Valid large roll.
 * @param second Valid small roll.
 */
void CheckLimits(const FilletRoll& first, const FilletRoll& second) {
    const glm::dvec2 a{.5, .5};
    const glm::dvec3 z{0., 0., 1.};
    const auto       nan = std::numeric_limits<double>::quiet_NaN();
    Check(!RollCorrection::Solve(first, second, {-1., 0.}, a, z, 1.));
    Check(!RollCorrection::Solve(first, second, a, {nan, 1.}, z, 1.));
    Check(!RollCorrection::Solve(first, second, a, a, {}, 1.));
    Check(!RollCorrection::Solve(first, second, a, a, z, 0.));
    Check(!RollCorrection::Solve(first, second, a, a, z, nan));
    const auto measured = RollCorrection::Solve(first, second, a, a, z, 1.);
    Check(measured && measured->hit_.distance_ > 0.);
    const auto exact = RollCorrection::Solve(first, second, a, a, z, measured->hit_.distance_);
    Check(exact && !exact->accepted_);
}

/**
 * @brief Writes all solver flags and measured distances, including rejected candidates.
 * @param first Large cylindrical roll.
 * @param second Small cylindrical roll.
 */
void Measure(const FilletRoll& first, const FilletRoll& second) {
    const auto in = Read<8>();
    const auto r  = RollCorrection::Solve(
        first, second, {in[0], in[1]}, {in[2], in[3]}, {in[4], in[5], in[6]}, in[7]);
    Check(r.has_value());
    const auto& hit = r->hit_;
    Check(hit.distance_ <= r->plane_distance_ && r->plane_distance_ <= r->initial_distance_);
    const std::array values{
        r->initial_distance_,
        double(r->plane_solved_),
        r->plane_distance_,
        double(r->normal_solved_),
        hit.first_.x,
        hit.first_.y,
        hit.second_.x,
        hit.second_.y,
        hit.distance_,
        double(r->accepted_)};
    std::cout.write(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(double));
    Check(bool(std::cout));
}

}

/**
 * @brief Reads two cylinder records per body and a variable number of Newton candidates.
 * @return Zero on a complete, well-formed replay.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::array<std::optional<FilletRoll>, 2> rolls;
    unsigned                                 count = 0, queries = 0;
    char                                     kind;
    while (std::cin.get(kind)) {
        if (kind == 'R') {
            rolls[count % 2] = ReadRoll();
            ++count;
            continue;
        }
        Check(kind == 'G' && count && count % 2 == 0);
        const auto  side  = rolls[0]->chart_.radius_ > rolls[1]->chart_.radius_ ? 0 : 1;
        const auto& large = *rolls[side];
        const auto& small = *rolls[1 - side];
        Check(large.chart_.radius_ > small.chart_.radius_);
        if (!queries) {
            CheckLimits(large, small);
        }
        Measure(large, small);
        ++queries;
    }
    Check(std::cin.eof() && count % 2 == 0 && queries);
    return 0;
}
