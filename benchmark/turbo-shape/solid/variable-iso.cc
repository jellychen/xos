/**
 * @file variable-iso.cc
 * @brief Rebuilds band trims from spatial splines and evaluates oriented face integrals.
 */

#include "variable-reader.h"
#include "solid/query/drop-iso.h"
#include "solid/query/drop-loop.h"
#include "solid/query/face-integrals.h"
#include "solid/query/drop-schedule.h"

#include <array>
#include <iomanip>
#include <limits>
#include <vector>
#include <string_view>

namespace {
/**
 * @brief Checks that a missing parameter side cannot hide an open spatial boundary.
 * @return True only if the collapsed case closes and both open cases fail.
 */
bool CheckGap() {
    using namespace XOS::TS::Solid;
    const auto u = Basis::Adopt(1, {0., 0., 1., 1.});
    const auto v = Basis::Adopt(2, {0., 0., 0., 1., 1., 1.});
    const auto a = Curve::LineChecked({0., 0., 0.}, {1., 0., 0.});
    const auto b = Curve::LineChecked({1., 0., 0.}, {1., 1., 0.});
    const auto c = Curve::LineChecked({0., 1., 0.}, {1., 1., 0.});
    if (!u || !v || !a || !b || !c) {
        return false;
    }
    const std::array<Detail::DropLoop, 3> uses{
        {{&*a, false}, {&*b, false}, {&*c, true}}
    };
    std::array<glm::dvec4, 6> net{
        {{0., 0., 0., 1.},
         {1., 0., 0., 1.},
         {0., .5, 0., 1.},
         {1., .5, 0., 1.},
         {0., 1., 0., 1.},
         {1., 1., 0., 1.}}
    };
    if (Detail::DropLoop::Orient(Surface::Nurbs(*u, *v, net), uses)) {
        return false;
    }
    net[4] = net[0];
    if (Detail::DropLoop::Orient(Surface::Nurbs(*u, *v, net), uses)) {
        return false;
    }
    net[2]          = net[0];
    const auto loop = Detail::DropLoop::Orient(Surface::Nurbs(*u, *v, net), uses);
    return loop && loop->size() == 4;
}

/**
 * @brief Emits the full native parameterization for a bit comparison.
 * @param curve Independently computed UV edge.
 */
void Emit(const XOS::TS::Solid::Curve& curve) {
    std::cout << ' ' << curve.Space().Degree() << ' ' << curve.Space().Knots().size();
    for (auto t : curve.Space().Knots()) {
        std::cout << ' ' << t;
    }
    for (auto p : curve.Controls()) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
    }
    std::cout << '\n';
}
}

/**
 * @brief Writes each stage without reading a reference UV curve or integral.
 * @param argc Argument count.
 * @param argv Optional second-side or parameter tolerance check.
 * @return Zero for a complete sequence of spline records.
 */
int main(int argc, char** argv) {
    using namespace XOS::TS::Solid;
    const bool gaps       = argc == 2 && std::string_view(argv[1]) == "--gaps";
    const bool paired     = argc == 2 && std::string_view(argv[1]) == "--paired";
    const bool tolerances = argc == 2 && std::string_view(argv[1]) == "--tolerance";
    if (!CheckGap()) {
        return 3;
    }
    std::cin.tie(nullptr);
    std::ios::sync_with_stdio(false);
    std::cout << std::setprecision(17);
    glm::dvec2 low, high, tolerance, interval;
    double     approximation;
    unsigned   n, faces;
    while (std::cin >> n >> faces) {
        if (n > 4096 || faces > n) {
            return 1;
        }
        std::vector<Surface>              supports(n);
        std::vector<std::optional<Curve>> trims(n);
        for (unsigned i = 0; i < n; ++i) {
            if (!(std::cin >> low.x)) {
                return 1;
            }
            bool rational;
            if (!(std::cin >> low.y >> high.x >> high.y >> tolerance.x >> tolerance.y >>
                  interval.x >> interval.y >> approximation >> rational) ||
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
            auto& support = supports[i];
            support       = Surface::Nurbs(std::move(net));
            if (!support) {
                return 2;
            }
            if (tolerances) {
                const auto value = Detail::DropSchedule::Tolerance(support, approximation);
                if (!value) {
                    std::cout << "refused\n";
                } else {
                    std::cout << value->x << ' ' << value->y << '\n';
                }
                continue;
            }
            glm::dvec2           peak{};
            Detail::DropSchedule log;
            auto                 result = Detail::DropSchedule::Project(
                support,
                *edge,
                interval,
                low,
                high,
                tolerance,
                approximation,
                &log,
                gaps ? &peak : nullptr);
            if (!result) {
                std::cout << (log.shortfall_ ? "shortfall" : "refused") << '\n';
                continue;
            }
            if (gaps) {
                std::cout << (log.iso_ ? "iso " : "flush ") << peak.x << ' ' << peak.y << '\n';
                continue;
            }
            if (paired && log.iso_) {
                Detail::TensorEvaluator patch(
                    *support.ControlNet(), Detail::TensorEvaluator::Form::Polynomial);
                auto other = Detail::DropIso::Opposite(patch, *edge, *result, approximation);
                if (other) {
                    std::cout << "second " << other->distance_ << ' ' << other->deviation_;
                    Emit(other->line_);
                }
            }
            if (log.iso_) {
                std::cout << "iso " << log.iso_->x << ' ' << log.iso_->y;
            } else {
                std::cout << "flush";
            }
            Emit(*result);
            trims[i] = std::move(result);
        }
        for (unsigned j = 0; j < faces; ++j) {
            double   sign, minimum, estimate, distance;
            unsigned count;
            if (!(std::cin >> sign >> minimum >> estimate >> distance >> count) || count < 3 ||
                count > n) {
                return 2;
            }
            std::vector<Detail::DropLoop> uses;
            unsigned                      first = 0;
            for (unsigned k = 0; k < count; ++k) {
                unsigned index;
                bool     reverse;
                if (!(std::cin >> index >> reverse) || index >= n) {
                    return 2;
                }
                if (!k) {
                    first = index;
                }
                uses.push_back({trims[index] ? &*trims[index] : nullptr, reverse});
            }
            const auto& support = supports[first];
            auto        loop    = Detail::DropLoop::Orient(support, uses);
            if (!loop) {
                std::cout << "open\n";
                continue;
            }
            auto result =
                FaceIntegrals::Compute(support, *loop, minimum, estimate, {}, distance, sign < 0.);
            if (!result) {
                std::cout << "failed\n";
                continue;
            }
            std::cout << "face " << result->area_ << ' ' << result->volume_ << ' ' << loop->size()
                      << '\n';
            for (const auto& edge : *loop) {
                std::cout << "trim";
                Emit(edge);
            }
        }
    }
    return std::cin.eof() ? 0 : 1;
}
