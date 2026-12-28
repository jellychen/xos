/**
 * @file solid-roll-station.cc
 * @brief Checks the first crossing independently before replaying regular predictors.
 */

#include "solid/blend/roll-station.h"

#include "solid/roll-reader.h"

#include <limits>

namespace {

using XOS::TS::Solid::Detail::RollStation;

/**
 * @brief Exercises reversed, singular and invalid requests outside the reference corpus.
 * @param a Larger roll.
 * @param b Smaller roll.
 * @param first Known regular point for the negative tests.
 */
void Validate(const FilletRoll& a, const FilletRoll& b, const RollStation& first) {
    constexpr double kBad = std::numeric_limits<double>::quiet_NaN();
    Check(!RollStation::Start(b, a, 4.e-5));
    Check(!RollStation::Start(a, a, 4.e-5));
    Check(!RollStation::Start(a, b, 0.));
    Check(!RollStation::Start(a, b, kBad));
    Check(!RollStation::At(a, a, first.first_, first.first_));
    Check(!RollStation::At(a, b, {-1., 0.}, first.second_));
    Check(!RollStation::At(a, b, first.first_, {0., kBad}));
    auto outward        = first;
    outward.first_      = {.5, 1. - 1.5e-12};
    outward.first_rate_ = {0., .1};
    Check(!outward.Predict(.2));
    outward.first_.y = 1. - 3.e-12;
    Check(outward.Predict(.2).has_value());
    Check(!first.Predict(0.) && !first.Predict(-1.) && !first.Predict(kBad));
}

/**
 * @brief Solves the initial station with no input UVs, then replays each independent trial.
 * @param a Larger cylinder rebuilt from the six raw points.
 * @param b Smaller cylinder rebuilt from the six raw points.
 * @param validate Run invalid requests on the first pair.
 */
void Replay(const FilletRoll& a, const FilletRoll& b, bool validate) {
    const auto start = RollStation::Start(a, b, 4.e-5);
    Check(start.has_value());
    if (validate) {
        Validate(a, b, *start);
    }
    bool first = true;
    while (std::cin.peek() == 'P') {
        std::cin.get();
        auto station = start;
        if (!first) {
            const auto p = Read<4>();
            station      = RollStation::At(a, b, {p[0], p[1]}, {p[2], p[3]});
        }
        Check(station.has_value());
        const auto prediction = station->Predict(Read<1>()[0]);
        Check(prediction.has_value());
        const auto&      s = *station;
        const auto&      y = *prediction;
        const std::array answer{
            s.first_.x,
            s.first_.y,
            s.first_rate_.x,
            s.first_rate_.y,
            s.second_.x,
            s.second_.y,
            s.second_rate_.x,
            s.second_rate_.y,
            s.point_.x,
            s.point_.y,
            s.point_.z,
            s.tangent_.x,
            s.tangent_.y,
            s.tangent_.z,
            y.step_,
            y.first_.x,
            y.first_.y,
            y.second_.x,
            y.second_.y};
        std::cout.write(
            reinterpret_cast<const char*>(answer.data()), answer.size() * sizeof(double));
        first = false;
    }
    Check(!first);
}

}

/**
 * @brief Reads roll pairs in decreasing radius order and writes all 19 fields per attempt.
 * @return Zero only after all records were consumed.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    bool empty = true;
    while (std::cin.peek() == 'R') {
        std::cin.get();
        const auto large = Build();
        const auto small = Build();
        Replay(large, small, empty);
        empty = false;
    }
    Check(!empty && std::cin.eof() && !std::cin.bad() && std::cout);
    return 0;
}
