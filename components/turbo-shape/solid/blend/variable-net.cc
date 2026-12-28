/**
 * @file variable-net.cc
 * @brief Interpolates variable fillet sections with exact boundary rails.
 * @details Adapted from NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable-net.h"
#include "variable-knots.h"
#include "solid/construct/skin.h"
#include "solid/nurbs/interpolation-system.h"

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Computes the cubic interpolation basis without changing the domain.
 * @param t Native cross-section parameters, including the extensions.
 * @return Averaged interior knots with four copies of each end.
 */
std::optional<Basis> TravelSpace(std::span<const double> t) {
    if (t.size() < 4 || t.size() > Basis::MaxKnots() - 4) {
        return {};
    }
    for (std::size_t i = 1; i < t.size(); ++i) {
        if (!(t[i] > t[i - 1])) {
            return {};
        }
    }
    std::vector<double> knots(t.size() + 4, t.front());
    for (std::size_t i = 1; i + 3 < t.size(); ++i) {
        knots[i + 3] = (t[i] + t[i + 1] + t[i + 2]) / 3.;
    }
    std::fill_n(knots.begin() + t.size(), 4, t.back());
    return Basis::Adopt(3, std::move(knots));
}

}

Surface FitVariableNet(const CircularSections& sections, double tolerance) {
    const auto& t     = sections.parameters_;
    const auto& rails = sections.rails_;
    if (t.size() != sections.curves_.size() || !(tolerance > 0.) || !std::isfinite(tolerance) ||
        rails[0].Space().Degree() != 3 || rails[0].Space() != rails[1].Space() ||
        WorkScope::Cancelled()) {
        return {};
    }
    const auto          travel = TravelSpace(t);
    const auto          rail   = rails[0].Space().Knots();
    std::vector<double> inner, outer, merged;
    if (!travel || !VariableInsertions(travel->Knots(), rail, inner, outer)) {
        return {};
    }
    merged.reserve(travel->Knots().size() + inner.size());
    std::ranges::merge(travel->Knots(), inner, std::back_inserter(merged));
    auto u = Basis::Adopt(3, std::move(merged));
    if (!u) {
        return {};
    }
    // A matched rail knot can differ from its interior counterpart by an ULP.
    // Refine each row in its own merged space before adopting the interior knots.
    std::vector<double> boundaryKnots;
    boundaryKnots.reserve(rail.size() + outer.size());
    std::ranges::merge(rail, outer, std::back_inserter(boundaryKnots));
    auto boundarySpace = Basis::Adopt(3, std::move(boundaryKnots));
    if (!boundarySpace || boundarySpace->Count() != u->Count()) {
        return {};
    }
    std::vector<glm::dvec4> grid;
    auto                    v = PrepareSkinGrid(sections.curves_, grid);
    if (!v || v->Degree() != 3 || u->Count() > (1u << 20) / v->Count()) {
        return {};
    }

    // Factor the travel matrix once, with one contiguous right-hand side per interior row.
    const auto              n = t.size(), width = v->Count(), count = u->Count();
    std::vector<glm::dvec4> columns((width - 2) * n);
    for (std::size_t j = 1; j + 1 < width; ++j) {
        for (std::size_t i = 0; i < n; ++i) {
            columns[(j - 1) * n + i] = grid[i * width + j];
        }
    }
    std::vector<double> scratch;
    if (!SolveAxis<glm::dvec3>({*travel, t}, false, false, n > 6 ? 3 : 2, scratch, columns, 1)) {
        return {};
    }
    auto poles = std::move(grid);
    poles.resize(width * count);
    for (std::size_t j = 0; j < width; ++j) {
        auto       row      = std::span(poles).subspan(j * count, count);
        const bool boundary = j == 0 || j + 1 == width;
        if (WorkScope::Cancelled()) {
            return {};
        }
        if (boundary) {
            if (!RefineSkinRow(rails[j != 0].Controls(), rail, outer, *boundarySpace, row)) {
                return {};
            }
        } else if (!RefineSkinRow(
                       std::span(columns).subspan((j - 1) * n, n),
                       travel->Knots(),
                       inner,
                       *u,
                       row)) {
            return {};
        }
    }
    const auto skin = Surface::Nurbs(
        Tensor{
            {std::move(*u), std::move(*v)},
            std::move(poles)
    });
    return skin ? skin.RemoveKnotsConstrained(tolerance, rail, {}, 0) : Surface{};
}

}
