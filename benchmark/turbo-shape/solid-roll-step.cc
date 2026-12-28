/**
 * @file solid-roll-step.cc
 * @brief Replays normal-plane Newton iterations using raw rail endpoints and predicted UVs.
 */

#include "solid/blend/roll-step.h"

#include "solid/roll-reader.h"

#include <limits>

namespace {

using XOS::TS::Solid::Detail::RollStep;

/**
 * @brief Exercises invalid directions and coordinates independently of the native corpus.
 * @param a First valid support.
 * @param b Second valid support.
 */
void CheckInputs(const FilletRoll& a, const FilletRoll& b) {
    const auto trial = [&](double u, Point tangent, double tol) {
        return RollStep::Solve(a, b, {u, .5}, {.5, .5}, tangent, RollStep::Anchor::MIDPOINT, tol);
    };
    const Point x{1., 0., 0.};
    Check(!trial(.5, Point(0.), 4.e-5));
    Check(!trial(2., x, 4.e-5));
    Check(!trial(.5, x, 0.));
    Check(!trial(.5, x, std::numeric_limits<double>::infinity()));
    Check(!trial(.5, Point(std::numeric_limits<double>::quiet_NaN()), 4.e-5));
}

/**
 * @brief Emits the Newton decision and four returned parameters before any secondary correction.
 * @param a First roll in native order.
 * @param b Second roll in native order.
 */
void Solve(const FilletRoll& a, const FilletRoll& b) {
    const auto p = Read<9>();
    Check(p[0] == 0. || p[0] == 1. || p[0] == 2.);
    const auto answer = RollStep::Solve(
        a,
        b,
        {p[5], p[6]},
        {p[7], p[8]},
        {p[2], p[3], p[4]},
        static_cast<RollStep::Anchor>(int(p[0])),
        p[1]);
    std::cout.put(answer ? '1' : '0');
    if (answer) {
        const std::array uv{
            answer->first_.x, answer->first_.y, answer->second_.x, answer->second_.y};
        std::cout.write(reinterpret_cast<const char*>(uv.data()), 4 * sizeof(double));
    }
}

}

/**
 * @brief Reads a sequence of paired rolls and prescribed normal-plane steps.
 * @return Zero after all input records and invariant checks pass.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::array<std::optional<FilletRoll>, 2> rolls;
    std::size_t                              count = 0, steps = 0;
    char                                     kind{};
    while (std::cin.get(kind)) {
        if (kind == 'R') {
            rolls[count % 2] = Build();
            if (++count == 2) {
                CheckInputs(*rolls[0], *rolls[1]);
            }
        } else {
            Check((kind == '0' || kind == '1') && count && count % 2 == 0);
            const auto side = kind - '0';
            Solve(*rolls[side], *rolls[1 - side]);
            ++steps;
        }
    }
    Check(count % 2 == 0 && steps && std::cin.eof() && std::cout);
    return 0;
}
