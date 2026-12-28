/**
 * @file variable-circular.cc
 * @brief Replays the binary SMLib circular generator observations from variable-circular.py.
 */

#include "variable-binary.h"
#include "solid/blend/variable-net.h"
#include "solid/blend/variable-loop.h"
#include <limits>

#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace XOS::TS::Solid;
using namespace XOS::TS::Solid::Detail;

namespace {

using namespace VariableTests;

/** @brief Checks cubic sampling, unsupported frames and transactional cancellation. */
bool CheckFrames() {
    auto line = [](double x, double y) {
        std::vector<glm::dvec4> controls;
        for (int i = 0; i < 4; ++i) {
            controls.emplace_back(x, y, i, 1.);
        }
        return Curve::Adopt(Basis::Uniform(3).value(), std::move(controls)).value();
    };
    const auto center = line(0., 0.);
    const auto a      = line(1., 0.);
    const auto b      = line(0., 1.);
    const auto valid  = MakeCircularSections(center, {a, b}, 1.e-5);
    if (!valid || valid->curves_.size() != 4 || MakeCircularSections(center, {a, b}, 0.) ||
        MakeCircularSections(center, {center, b}, 1.e-5) ||
        MakeCircularSections(center, {a, line(0., 1.01)}, 1.e-5) ||
        MakeCircularSections(center, {a, b.Insert(.5).value()}, 1.e-5)) {
        return false;
    }
    const auto support = VariableSupport(center, {a, b}, 1.e-5);
    if (!support || VariableSupport(center, {a, b}, 0.)) {
        return false;
    }
    auto invalid           = *valid;
    invalid.parameters_[2] = invalid.parameters_[1];
    if (FitVariableNet(invalid, 1.e-5)) {
        return false;
    }
    const auto                u   = support.ControlNet()->basis_[0].Range();
    const double              mid = (u.x + u.y) * .5;
    std::array<glm::dvec2, 2> bounds{
        {{u.x - 1., 0.}, {mid, 1.}}
    };
    const auto clipped = VariableChart::Boundary(support, bounds);
    if (clipped != glm::dvec2(u.x, mid)) {
        return false;
    }
    bounds[1].y = .5;
    if (VariableChart::Boundary(support, bounds)) {
        return false;
    }
    bounds[1] = {u.x - 0.5, 1.};
    if (VariableChart::Boundary(support, bounds)) {
        return false;
    }
    bounds[1].x = std::numeric_limits<double>::quiet_NaN();
    std::array<VariableEdgeUse, 3> uses{};
    if (VariableChart::Boundary(support, bounds) || ProjectVariableEdges(support, u, uses)) {
        return false;
    }
    uses.fill({
        &a, {1., 0.},
         1.e-5, false
    });
    if (ProjectVariableEdges(support, u, uses)) {
        return false;
    }
    VariableChart chart{support, *clipped};
    CancelToken   token;
    WorkScope     scope(token);
    token.Cancel();
    return !chart.Shrink() && chart.range_ == *clipped &&
           chart.support_.ControlNet() == support.ControlNet() &&
           !MakeCircularSections(center, {a, b}, 1.e-5) && !FitVariableNet(*valid, 1.e-5) &&
           !VariableSupport(center, {a, b}, 1.e-5);
}

/** @brief Tallies exact comparisons for one model across both paths. */
struct Audit {
    unsigned paths = 0, failed = 0, sections = 0, layout = 0, poles = 0, different = 0, signs = 0;
    double   error    = 0.;
    unsigned rejected = 0;

    /** @brief Counts signed zeros separately from unequal numbers. */
    void Compare(double a, double b) {
        if (a != b) {
            ++different;
            error = std::max(error, std::abs(a - b));
        } else if (std::signbit(a) != std::signbit(b)) {
            ++signs;
        }
    }

    /** @brief Reads the returned native tensor only after constructing the local one. */
    void Net(const Surface& result, const Surface& intermediate, unsigned model) {
        if (Read<unsigned>() != 3) {
            std::abort();
        }
        const auto* net        = result ? result.ControlNet() : intermediate.ControlNet();
        bool        decreasing = false;
        if (!net) {
            ++failed;
        }
        std::size_t size       = 1;
        bool        compatible = net != nullptr;
        for (int axis = 0; axis < 2; ++axis) {
            const auto n = Read<unsigned>(), d = Read<unsigned>();
            if (n > Basis::MaxKnots() || d > Basis::MaxDegree()) {
                std::abort();
            }
            size *= n;
            compatible =
                compatible && net->basis_[axis].Count() == n && net->basis_[axis].Degree() == d;
            const auto raw      = (!result && compatible) ? VariableKnotSpacing(net->basis_[axis])
                                                          : std::vector<double>{};
            double     previous = 0.;
            for (unsigned i = 0; i < n + d + 1; ++i) {
                const auto t = Read<double>();
                if (i && t < previous) {
                    decreasing = true;
                    std::fprintf(
                        stderr,
                        "0x5EED03%u,%u,%u,%d,%u,%.17g,%.17g\n",
                        1 + model / 1024,
                        model % 1024,
                        paths - 1,
                        axis,
                        i,
                        previous,
                        t);
                }
                previous = t;
                if (compatible) {
                    Compare(result ? net->basis_[axis].Knots()[i] : raw[i], t);
                }
            }
        }
        if (decreasing && !result) {
            ++rejected;
        } else if (decreasing || !result) {
            ++failed;
        }
        if (net && !compatible) {
            ++layout;
        }
        for (std::size_t i = 0; i < size; ++i) {
            const glm::dvec4 p{Read<double>(), Read<double>(), Read<double>(), 1.};
            if (compatible) {
                ++poles;
                for (int k = 0; k < 4; ++k) {
                    Compare(net->controls_[i][k], p[k]);
                }
            }
        }
    }

    /** @brief Reconstructs the face box and physical chart before consuming either expected domain.
     */
    void Trim(const Surface& support, unsigned model) {
        const bool invalid = Read<unsigned>() != 0;
        if (invalid) {
            if (support) {
                ++failed;
            } else {
                ++rejected;
            }
            return;
        }
        std::vector<glm::dvec2> controls(Read<unsigned>());
        for (auto& p : controls) {
            p = {Read<double>(), Read<double>()};
        }
        const auto    bounds = VariableChart::Boundary(support, controls);
        VariableChart chart;
        chart.support_     = support;
        chart.range_       = bounds.value_or(glm::dvec2(0.));
        const bool trimmed = bounds && chart.Shrink();
        for (const auto range : {bounds.value_or(glm::dvec2(0.)), chart.range_}) {
            Compare(range.x, Read<double>());
            Compare(range.y, Read<double>());
            Compare(0., Read<double>());
            Compare(1., Read<double>());
        }
        Net(trimmed ? chart.support_ : Surface{}, Surface{}, model);
    }

    /** @brief Recomputes every section before reading the expected curves. */
    void Check(bool surface, bool trim, unsigned model) {
        ++paths;
        const auto           tol    = Read<double>();
        const auto           center = Profile();
        std::array<Curve, 2> rails{Profile(), Profile()};
        if (surface) {
            const auto support = VariableSupport(center, rails, tol);
            if (trim) {
                Trim(support, model);
                return;
            }
            Surface intermediate;
            if (!support) {
                const auto sampled = MakeCircularSections(center, rails, tol);
                if (sampled) {
                    intermediate = FitVariableNet(*sampled, tol);
                }
            }
            Net(support, intermediate, model);
            return;
        }
        const auto local = MakeCircularSections(center, std::move(rails), tol);
        if (Read<unsigned>() != 2) {
            std::abort();
        }
        const auto n = Read<unsigned>();
        sections += n;
        if (!local || local->curves_.size() != n) {
            ++failed;
        }
        for (unsigned i = 0; i < n; ++i) {
            const auto t        = Read<double>();
            const auto expected = Profile();
            if (!local || local->curves_.size() != n) {
                continue;
            }
            Compare(local->parameters_[i], t);
            const auto& actual = local->curves_[i];
            if (actual.Space().Degree() != expected.Space().Degree() ||
                actual.Controls().size() != expected.Controls().size()) {
                ++layout;
                continue;
            }
            const auto knots = actual.Space().Knots();
            for (unsigned j = 0; j < knots.size(); ++j) {
                Compare(knots[j], expected.Space().Knots()[j]);
            }
            for (unsigned j = 0; j < actual.Controls().size(); ++j) {
                ++poles;
                for (int k = 0; k < 4; ++k) {
                    Compare(actual.Controls()[j][k], expected.Controls()[j][k]);
                }
            }
        }
    }
};

}

int main(int argc, char** argv) {
    const bool trim    = argc == 2 && std::string_view(argv[1]) == "--trim";
    const bool surface = trim || (argc == 2 && std::string_view(argv[1]) == "--net");
    if (argc != 1 && !surface) {
        return 1;
    }
    if (!CheckFrames()) {
        return 1;
    }
    bool     match = true;
    unsigned id = 0, tag = 0, models = 0;
    Audit    row;
    if (surface) {
        std::fprintf(stderr, "seed,id,band,axis,index,previous,current\n");
    }
    std::puts(
        surface ? "seed,id,paths,failed,unsafe_rejected,layout,poles,different,signs,max_error"
                : "seed,id,paths,failed,sections,layout,poles,different,signs,max_error");
    auto flush = [&] {
        if (models) {
            match = match && !row.failed && !row.layout && !row.different;
            std::printf(
                "0x5EED03%u,%u,%u,%u,%u,%u,%u,%u,%u,%.17g\n",
                1 + (models - 1) / 1024,
                id,
                row.paths,
                row.failed,
                surface ? row.rejected : row.sections,
                row.layout,
                row.poles,
                row.different,
                row.signs,
                row.error);
        }
    };
    while (std::fread(&tag, sizeof(tag), 1, stdin) == 1) {
        if (tag == 0) {
            flush();
            row = {};
            id  = Read<unsigned>();
            if (id != models % 1024) {
                return 1;
            }
            ++models;
        } else if (tag == 1) {
            row.Check(surface, trim, models - 1);
        } else {
            return 1;
        }
    }
    flush();
    return match && models == 2048 && std::feof(stdin) ? 0 : 1;
}
