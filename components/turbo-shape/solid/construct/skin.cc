/**
 * @file skin.cc
 * @brief Averages homogeneous chord lengths and solves a clamped spline interpolation system.
 * @details Adapted from SMLib N_CreateSkinSrfBoundaryContinuity and NL_SrfFit. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "skin.h"
#include "solid/nurbs/interpolation-system.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
using Control = glm::dvec4;

/**
 * @brief Converts a nearly constant weight row to polynomial controls before fitting.
 * @param row One positive-weight section in homogeneous coordinates.
 * @param rational Set on encountering nonconstant weights.
 * @return False for invalid coordinates or weights outside the rational fit interval.
 */
bool PrepareSkinRow(std::span<Control> row, bool& rational) {
    double low = row.front().w, high = low;
    for (const auto h : row) {
        if (!(h.w > 0.) || !std::isfinite(h.w)) {
            return false;
        }
        low  = std::min(low, h.w);
        high = std::max(high, h.w);
    }
    if (high - low >= 1.e-3) {
        rational = true;
        return low >= .001 && high <= 100.;
    }
    if (low != 1. || high != 1.) {
        for (auto& h : row) {
            h = Control(glm::dvec3(h) * (1. / h.w), 1.);
        }
    }
    return true;
}

namespace {
/**
 * @brief Averages normalized cumulative distances across all moving columns.
 * @param rows Rows of compatible section controls.
 * @param t Receives strictly increasing parameters in the unit interval.
 * @return False for identical or unresolved neighbouring sections.
 */
bool Parameterize(std::span<const Control> rows, std::span<double> t) {
    const auto             width = rows.size() / t.size();
    std::array<double, 64> local{};
    std::vector<double>    extra;
    if (t.size() > local.size()) {
        extra.resize(t.size());
    }
    auto     length = extra.empty() ? std::span(local).first(t.size()) : std::span(extra);
    unsigned moving = 0;
    for (std::size_t j = 0; j < width; ++j) {
        if ((j % 128 == 0) && WorkScope::Cancelled()) {
            return false;
        }
        for (std::size_t i = 1; i < t.size(); ++i) {
            const auto k = i * width + j;
            const auto d = rows[k - width] - rows[k];
            length[i]    = length[i - 1] + std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z + d.w * d.w);
        }
        if (!std::isfinite(length.back())) {
            return false;
        }
        if (length.back() <= 1.e-7) {
            continue;
        }
        ++moving;
        for (std::size_t i = 1; i + 1 < t.size(); ++i) {
            t[i] += length[i] / length.back();
        }
    }
    if (!moving) {
        return false;
    }
    t.back() = 1.;
    for (std::size_t i = 1; i + 1 < t.size(); ++i) {
        t[i] /= moving;
    }
    for (std::size_t i = 1; i < t.size(); ++i) {
        if (!(t[i] > t[i - 1])) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Fits the section direction of a skin using averaged column chord parameters.
 * @param rows Section-major homogeneous coordinates, replaced by spline controls on success.
 * @param count Number of sections with the same nonzero row width.
 * @param degree Requested degree, one through three, lowered for short sequences.
 * @param parameters Strictly increasing parameters from zero to one, empty for chord lengths.
 * @return Interpolating basis or no value when the row system cannot be certified.
 */
std::optional<Basis> FitSkin(
    std::span<Control>      rows,
    unsigned                count,
    unsigned                degree,
    std::span<const double> parameters) {
    if (count < 2 || count > 4096 || degree < 1 || degree > 3 || rows.empty() ||
        rows.size() % count) {
        return {};
    }
    const auto width    = rows.size() / count;
    bool       rational = false;
    for (std::size_t i = 0; i < rows.size(); i += width) {
        auto row = rows.subspan(i, width);
        if (WorkScope::Cancelled() || !PrepareSkinRow(row, rational)) {
            return {};
        }
    }
    if (count == 2 && parameters.empty()) {
        return Basis::Uniform(1);
    }
    if (!parameters.empty()) {
        if (parameters.size() != count || parameters.front() != 0. || parameters.back() != 1.) {
            return {};
        }
        for (unsigned i = 1; i < count; ++i) {
            if (!(parameters[i] - parameters[i - 1] > 1.e-13)) {
                return {};
            }
        }
    }
    degree = std::min(count - 1, degree);
    std::array<double, 64> local{};
    std::vector<double>    scratch;
    if (parameters.empty()) {
        if (count > local.size()) {
            scratch.resize(count);
        }
        auto chords = scratch.empty() ? std::span(local).first(count) : std::span(scratch);
        if (!Parameterize(rows, chords)) {
            return {};
        }
        parameters = chords;
    }
    const auto          t = parameters;
    std::vector<double> knots(count + degree + 1);
    std::fill(knots.begin() + count, knots.end(), 1.);
    for (unsigned i = 1; i + degree < count; ++i) {
        knots[i + degree] = std::accumulate(t.begin() + i, t.begin() + i + degree, 0.) / degree;
    }
    auto space = Basis::Adopt(degree, std::move(knots));
    if (!space || degree == 1) {
        return space;
    }

    /*
     * The reference solves the original homogeneous rows. Changing the
     * origin, factoring a scaled system or normalizing after the solve
     * changes both chord parameters and the last bits of the surface.
     */
    const auto              band = count > 2 * degree ? degree : degree - 1;
    const InterpolationAxis axis{*space, t};
    std::vector<double>     factors;
    const bool              solved = rational
                                         ? SolveAxis<Control>(axis, false, false, band, factors, rows, width)
                                         : SolveAxis<glm::dvec3>(axis, false, false, band, factors, rows, width);
    if (!solved || WorkScope::Cancelled() || std::ranges::any_of(rows, [](const auto h) {
            return !(h.w >= .001 && h.w <= 100.) || !std::isfinite(h.x) || !std::isfinite(h.y) ||
                   !std::isfinite(h.z);
        })) {
        return {};
    }
    return space;
}

}
