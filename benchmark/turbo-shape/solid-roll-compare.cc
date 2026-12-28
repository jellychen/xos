/**
 * @file solid-roll-compare.cc
 * @brief Replays extended fillet supports and their local contacts from unextended rail points.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "solid/roll-samples.h"
#include "solid/blend/fillet-roll.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <string>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid;
using Detail::FilletRoll;
using Point = glm::dvec3;

/**
 * @brief Rejects malformed test records and failed invariants.
 * @param ok Condition to enforce.
 */
void Check(bool ok) {
    if (!ok) {
        throw std::runtime_error("invalid fillet roll replay");
    }
}

/**
 * @brief Writes native binary doubles once per result and preserves signed zeros.
 */
class Output {
public:

    /**
     * @brief Records a finite coordinate or measurement.
     * @param value Output scalar.
     */
    void Emit(double value) {
        Check(std::isfinite(value) && size_ < data_.size());
        data_[size_++] = value;
    }

    /**
     * @brief Records a world vector in Cartesian order.
     * @param p Coordinate triple.
     */
    void Emit(Point p) {
        Emit(p.x);
        Emit(p.y);
        Emit(p.z);
    }

    /**
     * @brief Compares the initialized scalars locally or writes them to the full report.
     * @param expected Optional reference stream at the current record, null for standard output.
     */
    void Write(std::istream* expected) const {
        const auto bytes = std::streamsize(size_ * sizeof(double));
        if (expected) {
            decltype(data_) reference;
            expected->read(reinterpret_cast<char*>(reference.data()), bytes);
            Check(*expected && std::memcmp(reference.data(), data_.data(), bytes) == 0);
        } else {
            std::cout.write(reinterpret_cast<const char*>(data_.data()), bytes);
            Check(bool(std::cout));
        }
    }

private:

    /**
     * @brief Storage for the 49 cylinder values and 55 Cartesian triples.
     */
    std::array<double, 49 + 55 * 3> data_;

    /**
     * @brief Number of recorded scalars.
     */
    std::size_t size_ = 0;
};

/**
 * @brief Reads one complete binary block from the test driver input.
 * @tparam N Number of expected coordinates.
 * @return Contiguous coordinates in native double format.
 */
template <std::size_t N>
std::array<double, N> ReadValues() {
    std::array<double, N> values;
    std::cin.read(reinterpret_cast<char*>(values.data()), N * sizeof(double));
    Check(bool(std::cin));
    return values;
}

/**
 * @brief Reads six points and emits the recovered patch and both frames.
 * @param roll Destination retained through subsequent contact queries.
 * @param output Record for the new cylinder.
 */
void Build(std::optional<FilletRoll>& roll, Output& output) {
    const auto input = ReadValues<18>();
    const auto point = [&](int i) { return Point(input[i], input[i + 1], input[i + 2]); };
    roll = FilletRoll::Create({point(0), point(3)}, {point(6), point(9)}, {point(12), point(15)});
    Check(roll.has_value());
    const auto& chart = roll->chart_;
    const auto* net   = roll->surface_.ControlNet();
    Check(net && chart.Supports(*net));
    for (const auto& pole : net->controls_) {
        output.Emit(Point(pole));
        output.Emit(pole.w);
    }
    output.Emit(chart.cylinder_.origin_);
    output.Emit(chart.cylinder_.du_);
    output.Emit(chart.cylinder_.dv_);
    output.Emit(chart.axis_);
    output.Emit(chart.radius_);
    output.Emit(chart.length_);
    output.Emit(chart.degrees_);
    output.Emit(chart.polar_.origin_);
    output.Emit(chart.polar_.du_);
    output.Emit(chart.polar_.dv_);
    output.Emit(roll->polar_radius_);
    SampleRoll([&](double u, double v) { output.Emit(chart.Point(*net, {u, v})); });
}

/**
 * @brief Computes a search rectangle from two unmodified intersection stations.
 * @param roll Rebuilt cylinder.
 * @param output Receives bounds and seed for comparison with the native solver.
 * @return Seed borrowing the given cylinder for the duration of the query.
 */
SurfaceSeed ReadSeed(const FilletRoll& roll, Output& output) {
    const auto p    = ReadValues<4>();
    const auto seed = roll.Predict({p[0], p[1]}, {p[2], p[3]});
    Check(seed && seed->bounds_);
    const auto& bounds = *seed->bounds_;
    output.Emit(bounds[0].x);
    output.Emit(bounds[1].x);
    output.Emit(bounds[0].y);
    output.Emit(bounds[1].y);
    output.Emit(seed->uv_.x);
    output.Emit(seed->uv_.y);
    return *seed;
}

/**
 * @brief Solves the actual bounded local query on the two independently recovered charts.
 * @param a First cylinder in solver order.
 * @param b Second cylinder in solver order.
 * @param output Record for both search rectangles and the contact.
 */
void Contact(const FilletRoll& a, const FilletRoll& b, Output& output) {
    const auto first  = ReadSeed(a, output);
    const auto second = ReadSeed(b, output);
    const auto hit    = Detail::SolveRollPair(first, second, a.chart_, b.chart_);
    output.Emit(hit ? 1. : 0.);
    if (hit) {
        output.Emit(hit->first_.x);
        output.Emit(hit->first_.y);
        output.Emit(hit->second_.x);
        output.Emit(hit->second_.y);
        output.Emit(hit->distance_);
    }
}

/**
 * @brief Checks both rail orders, translated stock and invalid configurations separately from the
 * oracle.
 */
void CheckInputs() {
    const Point origin{7., -5., -9.}, x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 4.};
    const auto  line = [&](Point offset) {
        return FilletRoll::Segment{origin + offset, origin + z + offset};
    };
    const auto center = line(Point(0.)), first = line(x), second = line(y);
    for (bool swap : {false, true}) {
        const auto roll = FilletRoll::Create(center, swap ? second : first, swap ? first : second);
        Check(roll.has_value());
        Check(!roll->Predict({-.1, .5}, {.2, .3}));
        Check(!roll->Predict({0., .5}, {.2, std::numeric_limits<double>::quiet_NaN()}));
        for (double u : {0., .25, .5, .75, 1.}) {
            const auto p = origin + (2. * u - .5) * z;
            for (double v : {0., .5, 1.}) {
                const auto q        = roll->surface_.Point(u, v);
                const auto expected = p + (v == 0. ? x : v == 1. ? y : (x + y) / std::sqrt(2.));
                Check(q && glm::distance(*q, expected) < 1.e-12);
                Check(
                    glm::distance(
                        roll->chart_.Point(*roll->surface_.ControlNet(), {u, v}), expected) <
                    1.e-12);
            }
        }
    }
    for (const double height : {1.e-6, 2.e-6}) {
        const Point p{0., 0., height};
        const auto  roll = FilletRoll::Create({Point(0.), p}, {x, x + p}, {y, y + p});
        Check(bool(roll) == (height == 2.e-6));
    }
    Check(!FilletRoll::Create(center, first, first));
    Check(!FilletRoll::Create(center, first, line(-x)));
    Check(!FilletRoll::Create(center, center, second));
    Check(!FilletRoll::Create(center, first, line(2. * y)));
    Check(!FilletRoll::Create({origin, origin}, first, second));
    Check(!FilletRoll::Create(center, first, {second[0], second[1] + x}));
    Check(!FilletRoll::Create(center, line(x + z), second));
    Check(
        !FilletRoll::Create(center, first, line(Point(std::numeric_limits<double>::quiet_NaN()))));
    Check(
        !FilletRoll::Create(center, line(Point(std::numeric_limits<double>::infinity())), second));
}

}

/**
 * @brief Reads two rail records per body followed by zero or more bounded searches.
 * @param argc One for full output or three for local comparison.
 * @param argv Program name, optional prepared file and its byte offset to expected records.
 * @return Zero after all independent checks and complete records pass.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    CheckInputs();
    Check(argc == 1 || argc == 3);
    std::ifstream oracle;
    if (argc == 3) {
        oracle.open(argv[1], std::ios::binary);
        oracle.seekg(std::stoll(argv[2]));
        Check(bool(oracle));
    }
    std::size_t queries = 0;

    std::array<std::optional<FilletRoll>, 2> rolls;
    std::size_t                              count = 0;
    char                                     kind{};
    while (std::cin.get(kind)) {
        Output output;
        if (kind == 'R') {
            Build(rolls[count % 2], output);
            ++count;
        } else {
            Check((kind == '0' || kind == '1') && count && count % 2 == 0);
            const auto index = kind - '0';
            Contact(*rolls[index], *rolls[1 - index], output);
            ++queries;
        }
        output.Write(oracle.is_open() ? &oracle : nullptr);
    }
    Check(std::cin.eof() && count && count % 2 == 0);
    if (oracle.is_open()) {
        Check(oracle.peek() == std::char_traits<char>::eof() && !oracle.bad());
        std::cout << count << ' ' << queries << '\n';
    }
    return 0;
}
