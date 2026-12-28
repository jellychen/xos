/**
 * @file variable-drop.cc
 * @brief Replays projected UV spans before the edge use takes ownership of the curve.
 */

#include "solid/query/drop-span.h"

#include <iomanip>
#include <iostream>
#include <limits>

namespace {

using XOS::TS::Solid::Detail::DropSpan;

/**
 * @brief Checks endpoint clamping, interior alignment and rejected runs.
 * @return True if ordinary and invalid inputs follow the expected branches.
 */
bool Smoke() {
    constexpr glm::dvec2    low{0.}, high{1.}, tolerance{1.e-5};
    std::array<DropSpan, 2> spans{
        DropSpan{   {0., {0., 0.}, {-1., 1.}}, {1., {1.e-6, .5}, {2., 1.}}},
        DropSpan{{1., {1.e-6, .5}, {-1., 1.}},   {2., {1., 1.}, {-2., 1.}}}
    };
    const auto result = DropSpan::Join(spans, low, high, tolerance);
    if (!result || result->Controls().size() != 7 || result->Controls()[1].x != 0. ||
        result->Controls()[2].x != 1.e-6 || result->Controls()[4].x != 1.e-6 ||
        result->Controls()[5].x != 1. || DropSpan::Join({}, low, high, tolerance) ||
        DropSpan::Join(spans, high, low, tolerance)) {
        return false;
    }
    spans[1].start_.parameter_ = 1.1;
    if (DropSpan::Join(spans, low, high, tolerance)) {
        return false;
    }
    spans[1].start_.parameter_ = 1.;
    spans[1].start_.point_.x   = .5;
    if (DropSpan::Join(spans, low, high, tolerance)) {
        return false;
    }
    spans[1].start_.point_.x    = 1.e-6;
    spans[1].end_.derivative_.y = std::numeric_limits<double>::infinity();
    return !DropSpan::Join(spans, low, high, tolerance);
}

}

/**
 * @brief Prints all knots and homogeneous poles without rounding to a tolerance.
 * @return Zero after a complete replay, nonzero on invalid input or smoke failure.
 */
int main() {
    if (!Smoke()) {
        return 1;
    }
    std::cout << std::setprecision(17);
    unsigned              count;
    std::vector<DropSpan> spans;
    while (std::cin >> count) {
        if (!count || count > 3332) {
            return 1;
        }
        glm::dvec2 low, high, tolerance;
        std::cin >> low.x >> low.y >> high.x >> high.y >> tolerance.x >> tolerance.y;
        spans.resize(count);
        for (auto& span : spans) {
            for (auto* end : {&span.start_, &span.end_}) {
                if (!(std::cin >> end->parameter_ >> end->point_.x >> end->point_.y >>
                      end->derivative_.x >> end->derivative_.y)) {
                    return 1;
                }
            }
        }
        const auto result = DropSpan::Join(spans, low, high, tolerance);
        if (!result) {
            std::cout << "refused\n";
            continue;
        }
        const auto& basis = result->Space();
        std::cout << basis.Degree() << ' ' << basis.Knots().size();
        for (double t : basis.Knots()) {
            std::cout << ' ' << t;
        }
        for (const auto& p : result->Controls()) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
