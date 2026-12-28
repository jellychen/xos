/**
 * @file skin-net.cc
 * @brief Synchronizes profiles for an exact interpolating surface in either direction.
 * @details Adapted from SMLib N_CrvsMakeCompatibleKnotTol and N_CrvRefine. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "skin.h"
#include "solid/curve/joints.h"
#include "solid/runtime/work-scope.h"
#include "solid/surface/surface.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid {
namespace {
using Control = glm::dvec4;

/**
 * @brief Keeps knot edits private while borrowing controls for unchanged profiles.
 */
struct Profile {
    std::optional<Curve>     raised_;
    std::span<const Control> poles_;
    std::vector<double>      knots_;
    std::vector<double>      extra_;
    std::size_t              next_ = 0;
    std::size_t              run_  = 0;
};

/**
 * @brief Makes one private knot sequence and raises only lower degree curves.
 * @param curve Original clamped input.
 * @param degree Highest input degree.
 * @param unit Map the entire family to the unit interval.
 * @param out Prepared source for reverse refinement.
 * @return False if the elevation cannot be represented.
 */
bool Prepare(const Curve& curve, unsigned degree, bool unit, Profile& out) {
    const auto knots = curve.Space().Knots();
    out.knots_.assign(knots.begin(), knots.end());
    if (unit) {
        const double a = knots.front(), b = knots.back(), scale = 1. / (b - a);
        for (auto& t : out.knots_) {
            t = t == a ? 0. : (t == b ? 1. : (t - a) * scale);
        }
    }
    out.poles_ = curve.Controls();
    if (curve.Space().Degree() == degree) {
        return true;
    }
    std::vector<Control> poles(out.poles_.begin(), out.poles_.end());
    bool                 rational = false;
    auto                 basis    = Basis::Adopt(curve.Space().Degree(), std::move(out.knots_));
    if (!basis || !Detail::PrepareSkinRow(poles, rational)) {
        return false;
    }
    auto input = Curve::Adopt(std::move(*basis), std::move(poles));
    if (!input || !(out.raised_ = XOS::TS::Solid::ElevateDegree(*input, degree))) {
        return false;
    }
    out.poles_        = out.raised_->Controls();
    const auto raised = out.raised_->Space().Knots();
    out.knots_.assign(raised.begin(), raised.end());
    return true;
}

/**
 * @brief Matches each next distinct knot to the lowest pending one, preserving narrow spans.
 * @param rows Mutable knot cursors and per-row insertions.
 * @param tolerance Domain-scaled matching tolerance.
 * @param limit Maximum expanded knot count for each row.
 * @param result Common expanded sequence with the largest input multiplicities.
 * @return False on exhausted budget, collapsed intervals or cancellation.
 */
bool MergeKnots(
    std::span<Profile>   rows,
    double               tolerance,
    std::size_t          limit,
    std::vector<double>& result) {
    while (rows.front().next_ < rows.front().knots_.size()) {
        if (WorkScope::Cancelled()) {
            return false;
        }
        const Profile* lowest = &rows.front();
        for (const auto& row : rows) {
            if (row.next_ == row.knots_.size()) {
                return false;
            }
            if (row.knots_[row.next_] < lowest->knots_[lowest->next_]) {
                lowest = &row;
            }
        }
        const auto seed = lowest->knots_[lowest->next_];
        auto       next = lowest->next_ + 1;
        while (next < lowest->knots_.size() && lowest->knots_[next] == seed) {
            ++next;
        }
        double window = tolerance;
        if (next < lowest->knots_.size() && lowest->knots_[next] - seed < window) {
            window = .99999 * (lowest->knots_[next] - seed);
        }
        double      sum   = 0.;
        std::size_t count = 0, repeats = 0;
        for (auto& row : rows) {
            row.run_     = 0;
            const auto t = row.knots_[row.next_];
            if (t != seed && t - seed >= window) {
                continue;
            }
            ++count;
            sum += t;
            do {
                ++row.run_;
            } while (row.next_ + row.run_ < row.knots_.size() &&
                     row.knots_[row.next_ + row.run_] == t);
            repeats = std::max(repeats, row.run_);
        }
        const auto value = sum / count;
        if (!std::isfinite(value) || (!result.empty() && !(value > result.back())) ||
            result.size() + repeats > limit) {
            return false;
        }
        result.insert(result.end(), repeats, value);
        for (auto& row : rows) {
            std::fill_n(row.knots_.begin() + row.next_, row.run_, value);
            row.next_ += row.run_;
            row.extra_.insert(row.extra_.end(), repeats - row.run_, value);
        }
    }
    return std::ranges::all_of(
        rows, [](const Profile& row) { return row.next_ == row.knots_.size(); });
}

}

/**
 * @brief Inserts all missing knots right to left, directly into one skin row.
 * @param poles Source controls in projective coordinates.
 * @param old Source knots after domain alignment.
 * @param add Sorted interior knots missing from the source.
 * @param basis Clamped target basis obtained by merging old and add.
 * @param out Destination row with one slot per target control.
 * @return False for incompatible dimensions, weights or a collapsed denominator.
 */
bool Detail::RefineSkinRow(
    std::span<const glm::dvec4> poles,
    std::span<const double>     old,
    std::span<const double>     add,
    const Basis&                basis,
    std::span<glm::dvec4>       out) {
    if (old.size() != poles.size() + basis.Degree() + 1 || out.size() != basis.Count() ||
        out.size() != poles.size() + add.size() || poles.size() <= basis.Degree()) {
        return false;
    }
    std::copy(poles.begin(), poles.end(), out.begin());
    bool rational = false;
    auto src      = out.first(poles.size());
    if (!Detail::PrepareSkinRow(src, rational)) {
        return false;
    }
    if (add.empty()) {
        return true;
    }
    const auto knots  = basis.Knots();
    const auto degree = basis.Degree();
    if (!(add.front() > old[degree] && add.back() < old[poles.size()]) ||
        !std::ranges::is_sorted(add)) {
        return false;
    }
    const auto last = std::upper_bound(old.begin(), old.end(), add.back()) - old.begin();
    if (last <= degree || static_cast<std::size_t>(last) > poles.size()) {
        return false;
    }
    std::copy_backward(src.begin() + last - 1, src.end(), out.end());
    std::size_t i = last + degree - 1, k = i + add.size();
    for (auto it = add.rbegin(); it != add.rend(); ++it) {
        if (!std::isfinite(*it)) {
            return false;
        }
        while (i > degree && *it <= old[i]) {
            out[k - degree - 1] = src[i - degree - 1];
            --k;
            --i;
        }
        out[k - degree - 1] = out[k - degree];
        for (unsigned j = 1; j <= degree; ++j) {
            const auto right = k - degree + j;
            const auto top   = knots[k + j] - *it;
            if (top == 0.) {
                out[right - 1] = out[right];
                continue;
            }
            const auto bottom = knots[k + j] - old[i - degree + j];
            if (!(bottom > 0.)) {
                return false;
            }
            const auto alpha = top / bottom;
            out[right - 1]   = alpha * out[right - 1] + (1. - alpha) * out[right];
        }
        --k;
    }
    return true;
}

std::optional<Basis> Detail::PrepareSkinGrid(
    std::span<const Curve> sections,
    std::vector<Control>&  grid) {
    const auto n = sections.size();
    if (n < 2 || n > 4096 || !grid.empty() || WorkScope::Cancelled()) {
        return {};
    }
    const auto width   = (1u << 20) / n;
    unsigned   highest = 0;
    bool       unit    = false;
    for (const auto& c : sections) {
        if (c.Controls().empty() || !c.Space().IsClamped() || c.Controls().size() > width) {
            return {};
        }
        const auto diff = c.Space().Range() - sections.front().Space().Range();
        unit |= std::abs(diff.x) > 1.e-12 || std::abs(diff.y) > 1.e-12;
        highest = std::max(highest, c.Space().Degree());
    }
    const auto& common = sections.front().Space();
    /*
     * Quarter-span knots in the sketch domain have an exact repeated mean.
     */
    const bool           shared = !unit && std::ranges::all_of(common.Knots(), [](double t) {
        return std::abs(t) <= 262144. && 4. * t == std::trunc(4. * t);
    }) && std::ranges::all_of(sections, [&](const Curve& c) { return c.Space() == common; });
    std::optional<Basis> profile;
    if (shared) {
        profile = common;
        grid.reserve(n * common.Count());
        for (const auto& c : sections) {
            const auto row = c.Controls();
            grid.insert(grid.end(), row.begin(), row.end());
        }
    } else {
        const auto           range = sections.front().Space().Range();
        std::vector<Profile> rows(n);
        for (std::size_t i = 0; i < n; ++i) {
            if (WorkScope::Cancelled() || !Prepare(sections[i], highest, unit, rows[i]) ||
                rows[i].poles_.size() > width) {
                return {};
            }
        }
        std::vector<double> knots;
        knots.reserve(rows.front().knots_.size());
        const auto tol = unit ? .001 : (range.y - range.x) / 1000.;
        if (!MergeKnots(
                rows,
                std::max(1.e-8, tol),
                std::min(Basis::MaxKnots(), width + highest + 1),
                knots)) {
            return {};
        }
        profile = Basis::Adopt(highest, std::move(knots));
        if (!profile) {
            return {};
        }
        const auto m = profile->Count();
        grid.resize(n * m);
        for (std::size_t i = 0; i < n; ++i) {
            if (WorkScope::Cancelled() || !Detail::RefineSkinRow(
                                              rows[i].poles_,
                                              rows[i].knots_,
                                              rows[i].extra_,
                                              *profile,
                                              std::span(grid).subspan(i * m, m))) {
                return {};
            }
        }
    }
    return profile;
}

/**
 * @brief Interpolates clamped profiles after degree elevation and knot refinement.
 * @param sections Ordered positive-weight curves, with corresponding endpoints.
 * @param degree Degree across the profiles, one through three, limited by their count.
 * @param acrossU True for sections at constant U, false for constant V.
 * @return Tensor support or an empty handle for incompatible or singular data.
 */
Surface Surface::SkinNurbs(std::span<const Curve> sections, unsigned degree, bool acrossU) {
    if (degree < 1 || degree > 3) {
        return {};
    }
    const auto           n = sections.size();
    std::vector<Control> grid;
    auto                 profile = Detail::PrepareSkinGrid(sections, grid);
    if (!profile) {
        return {};
    }
    const auto m    = profile->Count();
    auto       path = Detail::FitSkin(grid, unsigned(n), degree);
    if (!path) {
        return {};
    }
    if (!acrossU) {
        return Nurbs(
            Tensor{
                {std::move(*profile), std::move(*path)},
                std::move(grid)
        });
    }
    std::vector<Control> transposed(n * m);
    for (std::size_t j = 0; j < m; ++j) {
        for (std::size_t i = 0; i < n; ++i) {
            transposed[j * n + i] = grid[i * m + j];
        }
    }
    return Nurbs(
        Tensor{
            {std::move(*path), std::move(*profile)},
            std::move(transposed)
    });
}
}
