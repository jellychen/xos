/**
 * @file variable-origin.cc
 * @brief Starts projection walks using only the support, curve, domain and tolerance.
 */

#include "variable-reader.h"
#include "solid/query/drop-walk.h"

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
    glm::dvec2 low, high;
    double     t, approximation;
    while (std::cin >> low.x) {
        bool rational;
        if (!(std::cin >> low.y >> high.x >> high.y >> t >> approximation >> rational) ||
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
        using Evaluator = Detail::TensorEvaluator;
        Evaluator        patch(net, Evaluator::Form::Polynomial);
        Detail::DropWalk walk(patch, *edge, low, high, glm::dvec2(0.));
        const auto       start = walk.BeginProjected(t, approximation);
        if (!start) {
            std::cout << "refused\n";
            continue;
        }
        std::cout << start->suspicious_;
        for (auto uv : {start->polygon_, start->rough_, start->refined_, start->minimum_.uv_}) {
            std::cout << ' ' << uv.x << ' ' << uv.y;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
