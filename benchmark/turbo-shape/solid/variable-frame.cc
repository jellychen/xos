/**
 * @file variable-frame.cc
 * @brief Replays projection starts without supplying native velocities or surface derivatives.
 */

#include "variable-reader.h"
#include "solid/query/drop-walk.h"

#include <iomanip>
#include <limits>
#include <string>

namespace {

/**
 * @brief Checks cache limits, rollback and zero-dot side selection on a creased sheet.
 * @return True only when a failed trial leaves pending endpoints and the start unchanged.
 */
bool CheckTransitions() {
    using namespace XOS::TS::Solid;
    auto u    = Basis::Adopt(1, {0., 0., .5, 1., 1.});
    auto v    = Basis::Adopt(1, {0., 0., 1., 1.});
    auto edge = Curve::Line({0., .25, 0.}, {1., .25, 0.});
    if (!u || !v || !edge) {
        return false;
    }
    Tensor net{
        {std::move(*u), std::move(*v)},
        {{0., 0., 0., 1.},
         {.5, 0., 0., 1.},
         {1., 0., .5, 1.},
         {0., 1., 0., 1.},
         {.5, 1., 0., 1.},
         {1., 1., .5, 1.}}
    };
    using Evaluator = Detail::TensorEvaluator;
    Evaluator        patch(net, Evaluator::Form::Polynomial);
    const glm::dvec2 knot(.5, .25);
    for (unsigned i = 0; i < 8; ++i) {
        const bool lower = i % 2 != 0;
        const auto jet   = patch.NonzeroTangents(knot, {lower, false});
        if (!jet || jet->du_.z != (lower ? 0. : 1.)) {
            return false;
        }
        const auto fresh = Detail::DropJet::LowerSide(*jet, {1., 0., 0.}, false);
        const auto carry = Detail::DropJet::LowerSide(*jet, {1., 0., 0.}, true);
        if (!fresh || !carry || fresh->y || !carry->y) {
            return false;
        }
    }
    Detail::DropWalk walk(patch, *edge, glm::dvec2(0.), glm::dvec2(1.), glm::dvec2(1.e-10));
    if (walk.Trial(.5) || walk.Accept(.5) || !walk.Begin(0., {0., .25}) || !walk.Trial(.5) ||
        !walk.Trial(.25) || walk.Begin(2., knot) || walk.Trial(-.25) || walk.Accept(.75) ||
        !walk.Current() || walk.Current()->start_.parameter_ != 0. || !walk.Pending() ||
        walk.Pending()->start_.parameter_ != .25 || !walk.Accept(.5) || walk.Pending() ||
        walk.Accept(.25) || walk.Current()->point_ != glm::dvec3(.5, .25, 0.)) {
        return false;
    }
    return !Detail::DropFrame::Project(patch, 0., knot, glm::dvec3(0.), glm::dvec3(0.), false);
}

}

/**
 * @brief Promotes locally solved endpoints according to the proposed parameter sequence.
 * @return Zero when the candidate history and spline inputs were complete.
 */
int main() {
    using namespace XOS::TS::Solid;
    if (!CheckTransitions()) {
        return 6;
    }
    std::cin.tie(nullptr);
    std::ios::sync_with_stdio(false);
    std::cout << std::setprecision(17);
    std::optional<Tensor>                  net;
    std::optional<Detail::TensorEvaluator> patch;
    std::optional<Curve>                   edge;
    std::optional<Detail::DropWalk>        walk;
    std::string                            tag;
    while (std::cin >> tag) {
        if (tag == "net") {
            walk.reset();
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
            auto basis = VariableTests::ReadBasis();
            if (!basis) {
                return 1;
            }
            auto controls = VariableTests::ReadPoles(basis->Count());
            edge          = Curve::Adopt(std::move(*basis), std::move(controls));
            if (!edge) {
                return 1;
            }
            continue;
        }
        if (tag != "next") {
            return 1;
        }
        glm::dvec2 low, high, tolerance;
        double     t, end;
        if (!(std::cin >> low.x >> low.y >> high.x >> high.y >> t >> end >> tolerance.x >>
              tolerance.y)) {
            return 1;
        }
        double approximation;
        if (!walk && !(std::cin >> approximation)) {
            return 1;
        }
        if (!patch) {
            std::cout << "invalid-u\n";
            continue;
        }
        if (!walk) {
            walk.emplace(*patch, *edge, low, high, tolerance);
            if (!walk->BeginProjected(t, approximation)) {
                return 3;
            }
        } else if (walk->Current()->start_.parameter_ != t && !walk->Accept(t)) {
            return 4;
        }
        const auto  current = walk->Current();
        const auto& jet     = current->surface_;
        const auto& start   = current->start_;
        const auto  step    = walk->Trial(end);
        if (!step) {
            return 5;
        }
        std::cout << !current->lower_.x << ' ' << !current->lower_.y << ' ' << start.point_.x << ' '
                  << start.point_.y << ' ' << start.derivative_.x << ' ' << start.derivative_.y;
        const auto emit = [](const glm::dvec3& v) {
            std::cout << ' ' << v.x << ' ' << v.y << ' ' << v.z;
        };
        emit(current->point_);
        emit(current->normal_);
        emit(jet.du_);
        emit(jet.dv_);
        emit(jet.duu_);
        emit(jet.duv_);
        emit(jet.dvv_);
        std::cout << ' ' << step->seed_.x << ' ' << step->seed_.y << ' ' << step->minimum_.uv_.x
                  << ' ' << step->minimum_.uv_.y;
        emit(walk->Pending()->point_);
        emit(walk->Pending()->normal_);
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
