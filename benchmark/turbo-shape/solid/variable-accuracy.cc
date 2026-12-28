/**
 * @file variable-accuracy.cc
 * @brief Replays UV accuracy probes on the original extended support.
 */

#include "variable-reader.h"
#include "solid/query/drop-accuracy.h"

#include <iomanip>
#include <iostream>
#include <limits>
#include <string>

/**
 * @brief Reads each input pair once and tests subsequent Hermite intervals.
 * @return Zero for a complete run and nonzero for damaged spline data.
 */
int main() {
    using namespace XOS::TS::Solid;
    std::cin.tie(nullptr);
    std::ios::sync_with_stdio(false);
    std::cout << std::setprecision(17);
    Surface              support;
    std::optional<Curve> edge;
    std::string          tag;
    while (std::cin >> tag) {
        if (tag == "net") {
            auto u = VariableTests::ReadBasis();
            if (!u && std::cin) {
                edge.reset();
                std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
                continue;
            }
            auto v = VariableTests::ReadBasis();
            if (!u || !v) {
                return 1;
            }
            auto net   = VariableTests::ReadPoles(u->Count() * v->Count());
            support    = Surface::Nurbs(Tensor{
                   {std::move(*u), std::move(*v)},
                   std::move(net)
            });
            auto basis = VariableTests::ReadBasis();
            if (!basis || !support) {
                return 1;
            }
            auto points = VariableTests::ReadPoles(basis->Count());
            edge        = Curve::Adopt(std::move(*basis), std::move(points));
            if (!edge) {
                return 1;
            }
            continue;
        }
        if (tag != "span") {
            return 1;
        }
        glm::dvec2       low, high;
        double           tolerance;
        Detail::DropSpan span;
        std::cin >> low.x >> low.y >> high.x >> high.y >> tolerance;
        for (auto* p : {&span.start_, &span.end_}) {
            if (!(std::cin >> p->parameter_ >> p->point_.x >> p->point_.y >> p->derivative_.x >>
                  p->derivative_.y)) {
                return 1;
            }
        }
        if (!edge) {
            std::cout << "invalid-u\n";
            continue;
        }
        const auto test = Detail::DropAccuracy::Test(support, *edge, span, low, high, tolerance);
        if (!test) {
            std::cout << "refused\n";
            continue;
        }
        std::cout << test->accepted_ << ' ' << test->distance_ << ' ' << test->parameter_ << ' '
                  << test->deviation_ << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
