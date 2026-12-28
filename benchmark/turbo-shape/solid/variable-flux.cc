/**
 * @file variable-flux.cc
 * @brief Rebuilds band geometry from polynomial profiles and spatial edge uses only.
 */

#include "variable-binary.h"
#include "solid/blend/variable-net.h"
#include "solid/blend/variable-loop.h"
#include "solid/query/face-integrals.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {
using namespace VariableTests;
using namespace XOS::TS::Solid;
using namespace XOS::TS::Solid::Detail;

/** @brief Keeps spatial curves alive through all borrowed edge projections. */
struct Loop {
    std::vector<Curve>           curves_;
    std::vector<VariableEdgeUse> uses_;

    Loop() {
        const auto header   = Read<unsigned>();
        const bool vertices = header == 7;
        const auto n        = vertices ? Read<unsigned>() : header;
        if (n < 3 || n > 4) {
            std::abort();
        }
        curves_.reserve(n);
        uses_.reserve(n);
        for (unsigned i = 0; i < n; ++i) {
            const bool       reverse   = Read<unsigned>() != 0;
            const auto       tolerance = Read<double>();
            const glm::dvec2 interval{Read<double>(), Read<double>()};
            curves_.push_back(Profile());
            uses_.push_back({&curves_.back(), interval, tolerance, reverse});
            if (vertices) {
                const glm::dvec3 point{Read<double>(), Read<double>(), Read<double>()};
                const double vertex = Read<double>(), edge = Read<double>(), body = Read<double>();
                uses_.back().start_         = VariableCorner{point, std::max(vertex, body)};
                uses_.back().edgeTolerance_ = edge;
            }
        }
    }
};

/** @brief Tests the original tensor layout and all spline coefficients. */
bool EqualNet(const Surface& surface) {
    if (Read<unsigned>() != 3) {
        std::abort();
    }
    const auto* net   = surface.ControlNet();
    bool        match = net != nullptr;
    std::size_t count = 1;
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto n = Read<unsigned>(), d = Read<unsigned>();
        count *= n;
        match = match && net->basis_[axis].Count() == n && net->basis_[axis].Degree() == d;
        for (unsigned i = 0; i < n + d + 1; ++i) {
            const auto u = Read<double>();
            match        = match && net->basis_[axis].Knots()[i] == u;
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        const glm::dvec4 p{Read<double>(), Read<double>(), Read<double>(), 1.};
        match = match && net->controls_[i] == p;
    }
    return match;
}

/** @brief Reads a full-width domain and returns its travel interval. */
glm::dvec2 Domain() {
    const glm::dvec2 u{Read<double>(), Read<double>()};
    if (Read<double>() != 0. || Read<double>() != 1.) {
        std::abort();
    }
    return u;
}

/** @brief Rejects incomplete, nonfinite and cancelled inputs before any trim can escape. */
void CheckFailures(const Surface& support, glm::dvec2 u, std::vector<VariableEdgeUse> uses) {
    const auto saved = uses.front().start_;
    uses.front().start_.reset();
    if (ProjectVariableBoundary(support, u, uses)) {
        std::abort();
    }
    uses.front().start_           = saved;
    uses.front().start_->point_.x = std::numeric_limits<double>::quiet_NaN();
    if (ProjectVariableBoundary(support, u, uses)) {
        std::abort();
    }
    uses.front().start_ = saved;
    CancelToken token;
    WorkScope   scope(token);
    token.Cancel();
    if (ProjectVariableBoundary(support, u, uses)) {
        std::abort();
    }
}

/** @brief Checks both sets of projections without feeding expected UV data to the kernel. */
void Replay(bool check) {
    const auto tolerance = Read<double>();
    const auto center    = Profile();
    const auto support   = VariableSupport(center, {Profile(), Profile()}, tolerance);
    const bool invalid = Read<unsigned>() != 0, measure = Read<unsigned>() != 0;
    if (invalid) {
        if (support) {
            std::abort();
        }
        std::printf("1,%d,,,,,,,,,,,,\n", measure);
        return;
    }
    const auto initial = Domain();
    const Loop before;
    if (check && before.uses_.front().start_) {
        CheckFailures(support, initial, before.uses_);
    }
    const auto              trims = before.uses_.front().start_
                                        ? ProjectVariableBoundary(support, initial, before.uses_)
                                        : ProjectVariableEdges(support, initial, before.uses_);
    bool                    exact = trims.has_value();
    std::vector<glm::dvec2> controls;
    if (trims) {
        for (const auto& curve : *trims) {
            for (const auto& p : curve.Controls()) {
                controls.emplace_back(p);
            }
        }
    }
    VariableChart chart;
    chart.support_     = support;
    const auto box     = VariableChart::Boundary(support, controls);
    chart.range_       = box.value_or(glm::dvec2(0.));
    const bool trimmed = box && chart.Shrink();
    for (unsigned i = 0; i < before.uses_.size(); ++i) {
        const auto n = Read<unsigned>();
        exact        = exact && (*trims)[i].Controls().size() == n;
        for (unsigned k = 0; k < n; ++k) {
            const glm::dvec2 p{Read<double>(), Read<double>()};
            exact = exact && glm::dvec2((*trims)[i].Controls()[k]) == p;
        }
    }
    const auto raw = Domain(), face = Domain();
    const bool net = EqualNet(chart.support_);
    std::printf(
        "0,%d,%d,%d,%d,%d,%d,",
        measure,
        bool(trims),
        exact,
        box == raw,
        trimmed && chart.range_ == face,
        trimmed && net);
    if (!measure) {
        std::puts(",,,,,,");
        return;
    }
    const Loop       after;
    const auto       sign = Read<double>(), estimate = Read<double>(), distance = Read<double>();
    const glm::dvec3 origin{Read<double>(), Read<double>(), Read<double>()};
    const auto       accuracy = Read<double>();
    const auto       loop     = trimmed ? VariableLoop(chart, after.uses_) : std::nullopt;
    const auto       value =
        loop ? FaceIntegrals::Compute(
                   chart.support_, *loop, 0., estimate, origin, distance, sign < 0., accuracy)
             : std::nullopt;
    const auto n     = Read<unsigned>();
    bool       equal = loop && loop->size() == n;
    for (unsigned i = 0; i < n; ++i) {
        const auto expected = Profile();
        equal               = equal && expected.Space() == (*loop)[i].Space() &&
                              std::ranges::equal(expected.Controls(), (*loop)[i].Controls());
    }
    const auto area = Read<double>(), volume = Read<double>();
    std::printf("%d,%d,%d,%.17g,%.17g,", bool(loop), equal, bool(value), area, volume);
    if (value) {
        std::printf("%.17g,%.17g\n", value->area_ - area, value->volume_ - volume);
    } else {
        std::puts(",");
    }
}
}

int main() {
    unsigned models = 0, face = 0, tag = 0;
    std::puts(
        "seed,id,band,unsafe,measured,projected,polygon,box,domain,net,closed,oriented,integrated,"
        "area,volume,area_delta,volume_delta");
    while (std::fread(&tag, sizeof(tag), 1, stdin) == 1) {
        if (tag == 0) {
            if (Read<unsigned>() != models % 1024) {
                return 1;
            }
            ++models;
            face = 0;
        } else if (tag == 1 && models) {
            std::printf("0x5EED03%u,%u,%u,", 1 + (models - 1) / 1024, (models - 1) % 1024, face++);
            Replay(models == 1 && face == 1);
        } else {
            return 1;
        }
    }
    return models == 2048 && std::feof(stdin) ? 0 : 1;
}
