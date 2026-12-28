/**
 * @file variable-next.cc
 * @brief Compares the projected endpoint before seam and pole corrections.
 */

#include "variable-reader.h"
#include "solid/curve/curve-values.h"
#include "solid/query/drop-step.h"
#include "solid/nurbs/basis-rows.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <string>

namespace {

/**
 * @brief Checks the polynomial cache across query paths and rejects invalid steps.
 * @return True if the planar fixture and the rational fallback both agree.
 */
bool CheckForms() {
    using namespace XOS::TS::Solid;
    using Evaluator  = Detail::TensorEvaluator;
    const auto space = Basis::Adopt(1, {0., 0., 1., 1.});
    if (!space) {
        return false;
    }
    Tensor net{
        {*space, *space},
        {{0., 0., 0., 1.}, {1., 0., 0., 1.}, {0., 1., 0., 1.}, {1., 1., 0., 1.}}
    };
    {
        Evaluator                       patch(net, Evaluator::Form::Polynomial);
        constexpr std::array<double, 3> nodes{0., .375, 1.};
        std::array<SurfaceJet, 9>       grid;
        if (!patch.Grid({}, nodes, nodes, grid, true)) {
            return false;
        }
        for (std::size_t j = 0; j < nodes.size(); ++j) {
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                const glm::dvec2 uv(nodes[i], nodes[j]);
                const glm::dvec3 point(uv, 0.), u(1., 0., 0.), v(0., 1., 0.), zero(0.);
                SurfacePartials  partials{};
                const auto&      sample = grid[j * nodes.size() + i];
                const auto       iso    = patch.IsoJet(0, uv);
                std::array<std::array<double, 17>, 3> rows;
                if (!Detail::FillShortRows<false, false>(*space, 1, uv.x, rows)) {
                    return false;
                }
                const auto column = patch.Column(1, rows, uv.y);
                if (!patch.Partials(uv, partials) || partials[0][0] != point ||
                    partials[1][0] != u || partials[0][1] != v || partials[1][1] != zero ||
                    partials[4][0] != zero || !iso || (*iso)[0] != point || (*iso)[1] != v ||
                    (*iso)[2] != zero || !column || column->point_ != point || column->du_ != u ||
                    column->dv_ != v || sample.point_ != point || sample.du_ != u ||
                    sample.dv_ != v || sample.duv_ != zero) {
                    return false;
                }
            }
        }
        const glm::dvec2 low(0.), high(1.);
        const glm::dvec3 target(.5, .5, 0.);
        Detail::DropJet  start{
            0., {.25, .25},
             { 2.,  0.}
        };
        const auto attempt = [&](double end) {
            return Detail::DropStep::Solve(
                patch, start, grid[0], glm::dvec3(0.), end, target, low, high);
        };
        const auto reset = attempt(1.), clipped = attempt(.75);
        if (!reset || reset->seed_ != start.point_ || !clipped ||
            clipped->seed_ != glm::dvec2(1., .25) ||
            attempt(std::numeric_limits<double>::infinity())) {
            return false;
        }
        start.point_.x = -.5;
        if (attempt(.5)) {
            return false;
        }
    }
    net.controls_[3] *= 2.;
    Evaluator  weighted(net), requested(net, Evaluator::Form::Polynomial);
    const auto a = weighted.Evaluate(.5, .5, true), b = requested.Evaluate(.5, .5, true);
    return a && b && a->point_ == b->point_ && a->du_ == b->du_ && a->duv_ == b->duv_ &&
           a->point_.x > .5;
}

}

/**
 * @brief Reads original supports and sided start data in projection order.
 * @return Zero after consuming the complete trace.
 */
int main() {
    using namespace XOS::TS::Solid;
    if (!CheckForms()) {
        return 2;
    }
    std::cin.tie(nullptr);
    std::ios::sync_with_stdio(false);
    std::cout << std::setprecision(17);
    std::optional<Tensor>                  net;
    std::optional<Detail::TensorEvaluator> patch;
    std::optional<Basis>                   edge;
    std::vector<glm::dvec4>                controls;
    bool                                   weighted = false;
    std::string                            tag;
    while (std::cin >> tag) {
        if (tag == "net") {
            patch.reset();
            bool rational;
            if (!(std::cin >> rational)) {
                return 1;
            }
            auto u = VariableTests::ReadBasis();
            if (!u && std::cin) {
                std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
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
            net.emplace(Tensor{
                {std::move(*u), std::move(*v)},
                std::move(poles)
            });
            using Form = Detail::TensorEvaluator::Form;
            patch.emplace(*net, rational ? Form::Rational : Form::Polynomial);
            edge = VariableTests::ReadBasis();
            if (!edge) {
                return 1;
            }
            controls = VariableTests::ReadPoles(edge->Count());
            if (controls.size() != edge->Count()) {
                return 1;
            }
            weighted = std::ranges::any_of(controls, [](const auto& p) { return p.w != 1.; });
            continue;
        }
        if (tag != "next") {
            return 1;
        }
        glm::dvec2      low, high;
        Detail::DropJet start;
        SurfaceJet      surface;
        glm::dvec3      acceleration, target;
        double          end;
        std::cin >> low.x >> low.y >> high.x >> high.y >> start.parameter_ >> start.point_.x >>
            start.point_.y >> start.derivative_.x >> start.derivative_.y >> end;
        for (auto* p :
             {&surface.du_,
              &surface.dv_,
              &surface.duu_,
              &surface.duv_,
              &surface.dvv_,
              &acceleration,
              &target}) {
            if (!(std::cin >> p->x >> p->y >> p->z)) {
                return 1;
            }
        }
        if (!patch) {
            std::cout << "invalid-u\n";
            continue;
        }
        const auto from = Detail::CurveDerivatives<glm::dvec3>(
            *edge, controls, start.parameter_, 2, false, weighted);
        const auto to =
            Detail::CurveDerivatives<glm::dvec3>(*edge, controls, end, 2, false, weighted);
        const auto base = patch->Evaluate(start.point_.x, start.point_.y, true);
        if (!from || !to || !base) {
            return 3;
        }
        const auto equal = [](const auto& a, const auto& b) {
            for (int j = 0; j < 3; ++j) {
                if (std::bit_cast<std::uint64_t>(a[j]) != std::bit_cast<std::uint64_t>(b[j])) {
                    return false;
                }
            }
            return true;
        };
        if (!equal((*from)[2], acceleration) || !equal((*to)[0], target)) {
            return 4;
        }
        // Report the default span separately until the original side flags are available.
        const bool direct = equal(base->du_, surface.du_) && equal(base->dv_, surface.dv_) &&
                            equal(base->duu_, surface.duu_) && equal(base->duv_, surface.duv_) &&
                            equal(base->dvv_, surface.dvv_);
        const auto step =
            Detail::DropStep::Solve(*patch, start, surface, (*from)[2], end, (*to)[0], low, high);
        if (!step) {
            std::cout << "refused\n";
            continue;
        }
        std::cout << direct << ' ' << step->seed_.x << ' ' << step->seed_.y << ' '
                  << step->minimum_.uv_.x << ' ' << step->minimum_.uv_.y << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
