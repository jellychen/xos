/**
 * @file variable-schedule.cc
 * @brief Starts projection walks using only the support, curve, domain and tolerance.
 */

#include "variable-reader.h"
#include "solid/query/drop-schedule.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <iomanip>
#include <limits>

/**
 * @brief Writes each stage without reading a reference UV or spatial point.
 * @return Zero for a complete sequence of spline records.
 */
int main() {
    using namespace XOS::TS::Solid;
    std::cin.tie(nullptr);
    std::ios::sync_with_stdio(false);
    std::cout << std::setprecision(17);
    glm::dvec2 low, high, tolerance, interval;
    double     approximation;
    while (std::cin >> low.x) {
        bool rational;
        if (!(std::cin >> low.y >> high.x >> high.y >> tolerance.x >> tolerance.y >> interval.x >>
              interval.y >> approximation >> rational) ||
            rational) {
            return 1;
        }
        auto u = VariableTests::ReadBasis();
        if (!u && std::cin) {
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            std::cout << "invalid-u\n";
            continue;
        }
        auto v = VariableTests::ReadBasis();
        if (!u || !v) {
            return 1;
        }
        const auto count = u->Count() * v->Count();
        auto       poles = VariableTests::ReadPoles(count);
        if (poles.size() != count) {
            return 1;
        }
        Tensor net{
            {std::move(*u), std::move(*v)},
            std::move(poles)
        };
        auto basis = VariableTests::ReadBasis();
        if (!basis) {
            return 1;
        }
        auto       controls = VariableTests::ReadPoles(basis->Count());
        const auto edge     = Curve::Adopt(std::move(*basis), std::move(controls));
        if (!edge) {
            return 1;
        }
        auto support = Surface::Nurbs(std::move(net));
        if (!support) {
            return 2;
        }
        Detail::DropSchedule log;
        const auto           result = Detail::DropSchedule::Project(
            support, *edge, interval, low, high, tolerance, approximation, &log);
        const auto direct = Detail::DropSchedule::Project(
            support, *edge, interval, low, high, tolerance, approximation);
        if (bool(result) != bool(direct) || (result && log.shortfall_)) {
            return 3;
        }
        if (result) {
            const auto equal = [](double a, double b) {
                return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
            };
            if (result->Space().Degree() != direct->Space().Degree() ||
                !std::ranges::equal(result->Space().Knots(), direct->Space().Knots(), equal) ||
                !std::ranges::equal(result->Controls(), direct->Controls(), [&](auto a, auto b) {
                    return equal(a.x, b.x) && equal(a.y, b.y) && equal(a.z, b.z) && equal(a.w, b.w);
                })) {
                return 4;
            }
        }
        for (const auto& [range, step] : log.trials_) {
            std::cout << "trial " << range.x << ' ' << range.y << ' ' << step.seed_.x << ' '
                      << step.seed_.y << ' ' << step.minimum_.uv_.x << ' ' << step.minimum_.uv_.y
                      << '\n';
        }
        for (const auto& [span, test] : log.tests_) {
            std::cout << "test " << test.accepted_ << ' ' << test.distance_ << ' '
                      << test.parameter_ << ' ' << test.deviation_;
            for (const auto* p : {&span.start_, &span.end_}) {
                std::cout << ' ' << p->parameter_ << ' ' << p->point_.x << ' ' << p->point_.y << ' '
                          << p->derivative_.x << ' ' << p->derivative_.y;
            }
            std::cout << '\n';
        }
        if (!result) {
            std::cout << (log.shortfall_ ? "shortfall\n" : "refused\n");
            continue;
        }
        const auto& space = result->Space();
        std::cout << "curve " << space.Degree() << ' ' << space.Knots().size();
        for (double t : space.Knots()) {
            std::cout << ' ' << t;
        }
        for (auto p : result->Controls()) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
