/**
 * @file variable-seam.cc
 * @brief Replays each native seam choice independently of the downstream trim loop.
 */

#include "variable-binary.h"
#include "solid/query/drop-iso.h"
#include "solid/surface/surface.h"

namespace {
using namespace XOS::TS::Solid;
using namespace XOS::TS::Solid::Detail;
using namespace VariableTests;

/** @brief Reads the unchanged polynomial basis on one axis. */
Basis Axis() {
    const auto n = Read<unsigned>(), degree = Read<unsigned>();
    if (n > Basis::MaxKnots() || degree > Basis::MaxDegree()) {
        std::abort();
    }
    std::vector<double> knots(n + degree + 1);
    for (auto& t : knots) {
        t = Read<double>();
    }
    return Basis::Adopt(degree, std::move(knots)).value();
}

/** @brief Verifies both the reference side and its reversal on an upward face. */
bool Check() {
    const auto              u = Axis(), v = Axis();
    std::vector<glm::dvec4> poles(u.Count() * v.Count());
    for (auto& p : poles) {
        p = {Read<double>(), Read<double>(), Read<double>(), 1.};
    }
    const auto surface = Surface::Nurbs(u, v, poles);
    if (!surface) {
        return false;
    }
    TensorEvaluator patch(*surface.ControlNet(), TensorEvaluator::Form::Polynomial);
    const auto      edge = Profile(), first = Profile(), second = Profile();
    const bool      reversed  = Read<unsigned>() != 0;
    const auto      tolerance = Read<double>();
    const auto      choice  = DropIso::SelectSeam(patch, edge, first, second, reversed, tolerance);
    const auto      reverse = DropIso::SelectSeam(patch, edge, first, second, !reversed, tolerance);
    const glm::dvec2 uv{Read<double>(), Read<double>()};
    const glm::dvec2 a{Read<double>(), Read<double>()}, b{Read<double>(), Read<double>()};
    const auto       angles   = first.Controls()[0].x == first.Controls()[1].x ? a : b;
    const auto       expected = Read<unsigned>();
    if (!choice || !reverse ||
        DropIso::SelectSeam(patch, edge, first, first, reversed, tolerance) ||
        DropIso::SelectSeam(patch, edge, first, second, reversed, 0.)) {
        return false;
    }
    const auto delta = choice->angles_ - angles;
    std::printf(
        "%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%u,%d,%d\n",
        uv.x,
        uv.y,
        choice->parameter_.x - uv.x,
        choice->parameter_.y - uv.y,
        delta.x,
        delta.y,
        expected,
        choice->opposite_,
        reverse->opposite_);
    return choice->opposite_ == expected && choice->opposite_ != reverse->opposite_ &&
           choice->parameter_ == uv && choice->angles_ == angles;
}
}

int main() {
    unsigned tag = 0, models = 0, calls = 0;
    bool     valid = true;
    std::puts("seed,id,u,v,du,dv,angle1_delta,angle2_delta,expected,actual,reversed");
    while (std::fread(&tag, sizeof(tag), 1, stdin) == 1) {
        if (tag == 0) {
            if (VariableTests::Read<unsigned>() != models % 1024) {
                return 1;
            }
            ++models;
        } else if (tag == 3 && models) {
            std::printf("0x5EED03%u,%u,", 1 + (models - 1) / 1024, (models - 1) % 1024);
            valid = Check() && valid;
            ++calls;
        } else {
            return 1;
        }
    }
    return valid && std::feof(stdin) && models == 2048 && calls == 5 ? 0 : 1;
}
