/**
 * @file knot-removal.cc
 * @brief Evaluates native curve removal residuals and edits clamped knot vectors.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "knot-removal.h"

#include "basis-extrema.h"
#include "degree-span.h"
#include "removal-error.h"
#include "solid/curve/joints.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::TS::Solid {

namespace {
using Pole     = glm::dvec4;
using Knots    = std::span<const double>;
using Controls = std::span<const Pole>;

/**
 * @brief Matches the sentinel that excludes previously rejected knots.
 */
constexpr double kBlocked = 1.e25;

/**
 * @brief Holds both ends of an inverse insertion before the middle is reconciled.
 */
struct Trial {
    /**
     * @brief The two reconstructed control runs including unchanged neighbors.
     */
    std::array<Pole, 33> values_;

    /**
     * @brief Original index of the left neighbor and the two inner cursors.
     */
    std::size_t offset_, i_, j_;

    /**
     * @brief Last inverse coefficients, forward fraction and homogeneous residual.
     */
    double alpha_ = .5, beta_ = .5, fraction_, error_;

    /**
     * @brief Inverts from opposite ends in the original N_CrvRemoveKnot order.
     * @param u Working knots.
     * @param controls Working control polygon.
     * @param p Degree from one through sixteen.
     * @param r Original last copy of the selected knot.
     * @param s Original multiplicity.
     * @param pass Number of previously removed copies in this call.
     * @param polynomial Whether weights can be omitted.
     */
    Trial(
        Knots       u,
        Controls    controls,
        unsigned    p,
        std::size_t r,
        unsigned    s,
        unsigned    pass,
        bool        polynomial) noexcept {
        const double t            = u[r - pass];
        i_                        = r - p - pass;
        j_                        = r - s + pass;
        offset_                   = i_ - 1;
        values_[0]                = controls[offset_];
        values_[j_ + 1 - offset_] = controls[j_ + 1];
        while (j_ > i_ + pass) {
            const auto x = i_ - offset_, y = j_ - offset_;
            const auto k = j_ - pass;
            alpha_       = (u[i_ + p + 1] - u[i_]) / (t - u[i_]);
            beta_        = (u[k + p + 1] - u[k]) / (u[k + p + 1] - t);
            values_[x]   = Detail::MixRemoval(alpha_, controls[i_], values_[x - 1], polynomial);
            values_[y]   = Detail::MixRemoval(beta_, controls[j_], values_[y + 1], polynomial);
            ++i_;
            --j_;
        }
        fraction_         = (t - u[i_]) / (u[i_ + p + 1] - u[i_]);
        const auto& left  = values_[i_ - 1 - offset_];
        const auto& right = values_[j_ + 1 - offset_];
        error_            = Detail::RemovalResidual(
            j_ < i_ + pass ? left - right
                           : controls[i_] - Detail::MixRemoval(fraction_, right, left, polynomial),
            polynomial);
    }

    /**
     * @brief Stores the weighted middle on the side kept by polygon compaction.
     * @param weight Weight of the right estimate.
     * @param polynomial Whether to preserve implicit unit weights.
     */
    void Merge(double weight, bool polynomial) noexcept {
        auto& right = values_[j_ + 1 - offset_];
        right       = Detail::MixRemoval(weight, right, values_[i_ - 1 - offset_], polynomial);
    }

    /**
     * @brief Checks only the newly computed weights on both sides of the deletion.
     * @param last Index of the rightmost affected control.
     * @return True when all participating weights fall within the native range.
     */
    bool ValidWeights(std::size_t last) const noexcept {
        for (std::size_t k = 1; k < i_ - offset_; ++k) {
            const auto a = values_[k].w, b = values_[last + 1 - offset_ - k].w;
            if (!(a >= .001 && a <= 100. && b >= .001 && b <= 100.)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Copies reconstructed runs without touching the controls pending compaction.
     * @param controls Mutable polygon.
     * @param last Rightmost affected index.
     */
    void Commit(std::span<Pole> controls, std::size_t last) const noexcept {
        for (std::size_t k = 1; k < i_ - offset_; ++k) {
            controls[offset_ + k]  = values_[k];
            controls[last + 1 - k] = values_[last + 1 - offset_ - k];
        }
    }
};

/**
 * @brief Owns the working copy until all native removal passes finish.
 */
struct Polygon {
    /**
     * @brief Full clamped basis and control polygon, compacted in place.
     */
    std::vector<double> knots_;
    std::vector<Pole>   controls_;

    /**
     * @brief Degree, implicit weight convention, and fixed basis search threshold.
     */
    unsigned degree_;
    bool     polynomial_;
    double   search_;

    /**
     * @brief Copies the immutable input once for the entire edit.
     * @param curve Valid continuous input.
     * @param polynomial Whether all input weights equal one.
     */
    Polygon(const Curve& curve, bool polynomial)
        : knots_(curve.Space().Knots().begin(), curve.Space().Knots().end()),
          controls_(curve.Controls().begin(), curve.Controls().end()),
          degree_(curve.Space().Degree()),
          polynomial_(polynomial),
          search_(1.e-5 * std::abs(knots_.back() - knots_.front())) {
    }

    /**
     * @brief Applies the minimum weight multiplier used after the native radius reset.
     * @param tolerance Nominal tolerance.
     * @return Homogeneous budget for the current curve.
     */
    double Budget(double tolerance) const noexcept {
        if (polynomial_) {
            return tolerance;
        }
        return tolerance * std::ranges::min_element(controls_, {}, &Pole::w)->w;
    }

    /**
     * @brief Tests the native peak and weights before updating the two affected runs.
     * @param r Original last copy of the knot.
     * @param s Multiplicity at the start of this native call.
     * @param pass Copies already accepted in the same call.
     * @param budget Homogeneous tolerance for this call.
     * @return True when the controls can be compacted.
     */
    bool TryRemoval(std::size_t r, unsigned s, unsigned pass, double budget) noexcept {
        const auto p    = degree_;
        const auto peak = [&](std::size_t index) {
            return Detail::BasisMaximum(knots_, unsigned(index), p, search_);
        };
        Trial      trial(knots_, controls_, p, r, s, pass, polynomial_);
        const auto i = trial.i_;
        if (trial.j_ < i + pass) {
            const double w = trial.alpha_ / (trial.alpha_ + trial.beta_);
            const double a = w * trial.alpha_ * peak(i - 1);
            const double b = (1. - w) * (1. - trial.fraction_) * peak(i);
            if (std::max(a, b) * trial.error_ > budget) {
                return false;
            }
            trial.Merge(w, polynomial_);
        } else if (peak(i) * trial.error_ > budget) {
            return false;
        }
        const auto last = r - s + pass;
        if (!polynomial_ && !trial.ValidWeights(last)) {
            return false;
        }
        trial.Commit(controls_, last);
        return true;
    }

    /**
     * @brief Applies the single-knot native peak test and defers control compaction.
     * @param r Final copy of the knot.
     * @param s Multiplicity.
     * @param limit Requested number of copies.
     * @param tolerance Unscaled per-pass tolerance.
     * @return Number of accepted removals.
     */
    unsigned Remove(std::size_t r, unsigned s, unsigned limit, double tolerance) {
        const auto   p      = degree_;
        const double budget = Budget(tolerance);
        unsigned     pass   = 0;
        for (; pass < std::min(limit, s); ++pass) {
            if (!TryRemoval(r, s, pass, budget)) {
                break;
            }

            /*
             * Keep the original logical length for the next peak search.
             */
            std::move(
                knots_.begin() + r - pass + 1, knots_.end() - pass, knots_.begin() + r - pass);
        }
        if (pass) {
            const auto first = (2 * r - s - p) / 2 - (pass - 1) / 2;
            controls_.erase(controls_.begin() + first, controls_.begin() + first + pass);
            knots_.resize(knots_.size() - pass);
        }
        return pass;
    }

    /**
     * @brief Removes original full breaks while keeping each unedited suffix in place.
     * @param tolerance Unscaled tolerance restored before every single-copy call.
     */
    void Smooth(double tolerance) {
        /*
         * At a full break ending at r, no trial changes controls at or beyond r.
         * Store one suffix minimum per break in reverse order for rational input.
         */
        const auto          p = degree_;
        const auto          n = controls_.size();
        std::vector<double> suffix;
        if (!polynomial_) {
            double minimum = std::numeric_limits<double>::infinity();
            for (auto r = n; r-- > 2 * p;) {
                minimum = std::min(minimum, controls_[r].w);
                if (knots_[r] == knots_[r - p + 1]) {
                    suffix.push_back(minimum);
                }
            }
        }

        /*
         * The gap of removed entries ends at cursor. Only the range before the
         * gap is final. The last 2p controls before r can still be needed when
         * successive calls each lose one copy and shift their left support.
         */
        std::size_t cursor = 0, removed = 0;
        double      prefix = std::numeric_limits<double>::infinity();
        for (std::size_t r = 2 * p; r < n; ++r) {
            if (knots_[r] != knots_[r - p + 1]) {
                continue;
            }

            const auto begin   = r - 2 * p;
            double     outside = 1.;
            if (!polynomial_) {
                for (auto i = cursor; i < begin; ++i) {
                    prefix = std::min(prefix, controls_[i].w);
                }
                outside = std::min(prefix, suffix.back());
                suffix.pop_back();
            }
            if (removed && cursor < begin) {
                std::move(
                    controls_.begin() + cursor,
                    controls_.begin() + begin,
                    controls_.begin() + cursor - removed);
                std::move(
                    knots_.begin() + cursor,
                    knots_.begin() + begin,
                    knots_.begin() + cursor - removed);
            }
            cursor = begin;

            /*
             * Keep r fixed by shifting only the left side of the local window.
             * All native peak searches see the original distance to the end.
             */
            for (auto copies = p; copies; --copies) {
                double budget = tolerance;
                if (!polynomial_) {
                    double minimum = outside;
                    for (auto i = cursor; i < r; ++i) {
                        minimum = std::min(minimum, controls_[i].w);
                    }
                    budget *= minimum;
                }
                if (!TryRemoval(r, copies, 0, budget)) {
                    break;
                }

                const auto drop = (2 * r - copies - p) / 2;
                std::move_backward(
                    controls_.begin() + cursor,
                    controls_.begin() + drop,
                    controls_.begin() + drop + 1);
                std::move_backward(
                    knots_.begin() + cursor, knots_.begin() + r, knots_.begin() + r + 1);
                ++cursor;
                ++removed;
            }
            r += p - 1;
        }

        /*
         * Close the last gap once, including the clamped end knots.
         */
        if (removed) {
            controls_.erase(controls_.begin() + cursor - removed, controls_.begin() + cursor);
            knots_.erase(knots_.begin() + cursor - removed, knots_.begin() + cursor);
        }
    }

    /**
     * @brief Transfers the working buffers after final finite and dimension checks.
     * @return Result or no curve when the native candidate cannot be represented.
     */
    std::optional<Curve> Finish() {
        auto basis = Basis::Adopt(degree_, std::move(knots_));
        if (!basis) {
            return {};
        }
        return Curve::Adopt(std::move(*basis), std::move(controls_));
    }
};

/**
 * @brief Checks original support windows for point and tangent constraints.
 * @param u Current knot vector.
 * @param p Curve degree.
 * @param r Last copy of the knot.
 * @param s Multiplicity.
 * @param constraints Borrowed native parameters.
 * @return True if any constraint lies strictly inside its protected window.
 */
bool Protected(
    Knots                           u,
    unsigned                        p,
    std::size_t                     r,
    unsigned                        s,
    std::span<const KnotConstraint> constraints) noexcept {
    const auto end = u.size() - p - 1;
    for (const auto& item : constraints) {
        const unsigned pad   = item.kind_ == KnotConstraint::Kind::DERIVATIVE ? 0 : 1;
        const auto     left  = std::max<std::size_t>(p, r - p - pad);
        const auto     right = std::min(end, r + p - s + 1 + pad);
        if (u[left] < item.parameter_ && item.parameter_ < u[right]) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Tracks the error estimate, accumulated span charge and current multiplicity.
 */
struct Candidate {
    /**
     * @brief Native ranking value and error already charged to this span.
     */
    double error_ = std::numeric_limits<double>::max(), spent_ = 0.;
    /**
     * @brief Number of copies, set only on the last occurrence.
     */
    unsigned copies_ = 0;
};

/**
 * @brief Charges a removal to each affected nonempty interval in the original order.
 * @param polygon Current knot and control arrays.
 * @param candidates Current rankings and accumulated errors.
 * @param r Last copy of the selected knot.
 * @param budget Homogeneous budget.
 * @param weight Receives the central blend for an odd removal.
 * @param failed Receives the last native basis search status.
 * @return True when all affected intervals remain within tolerance.
 */
bool Charge(
    const Polygon&       polygon,
    std::span<Candidate> candidates,
    std::size_t          r,
    double               budget,
    double&              weight,
    bool&                failed) noexcept {
    const auto&            u = polygon.knots_;
    const auto             p = polygon.degree_, s = candidates[r].copies_;
    const auto             start = r - (p + s + 1) / 2;
    std::array<double, 18> maximum;
    const auto count = Detail::RemovalCosts(u, p, r, s, polygon.search_, weight, failed, maximum);
    for (unsigned i = 0; i < count; ++i) {
        const auto h = start + i;
        if (u[h] != u[h + 1]) {
            maximum[i] = candidates[h].spent_ + maximum[i] * candidates[r].error_;
            if (maximum[i] > budget) {
                return false;
            }
        }
    }
    /*
     * The reference charges before testing reconstructed rational weights.
     */
    for (unsigned i = 0; i < count; ++i) {
        const auto h = start + i;
        if (u[h] != u[h + 1]) {
            candidates[h].spent_ = maximum[i];
        }
    }
    return true;
}

/**
 * @brief Runs the native minimum-residual sweep, retaining leftmost ties and blocked knots.
 * @param curve Continuous positive-weight curve.
 * @param constraints Optional position and derivative constraints.
 * @param tolerance Finite nonnegative native budget.
 * @return Raw result or no value for invalid input or computational failure.
 */
std::optional<Curve>
SweepKnots(const Curve& curve, std::span<const KnotConstraint> constraints, double tolerance) {
    bool polynomial;
    if (!(tolerance >= 0. && std::isfinite(tolerance)) || !Detail::DegreeSpanCount(curve.Space()) ||
        !Detail::DegreeWeights(curve.Controls(), polynomial)) {
        return {};
    }
    Polygon                polygon(curve, polynomial);
    auto&                  u        = polygon.knots_;
    auto&                  controls = polygon.controls_;
    const auto             p        = polygon.degree_;
    const double           budget   = polygon.Budget(tolerance);
    std::vector<Candidate> candidates(u.size());
    const auto             estimate = [&](std::size_t i) {
        return Trial(u, controls, p, i, candidates[i].copies_, 0, polynomial).error_;
    };
    for (std::size_t i = p + 1; i < controls.size();) {
        const auto first = i++;
        while (u[i] == u[first]) {
            ++i;
        }
        candidates[i - 1].copies_ = unsigned(i - first);
        candidates[i - 1].error_  = estimate(i - 1);
    }
    bool failed = false;
    while (controls.size() > p + 1) {
        const auto begin = candidates.begin() + p + 1, end = candidates.begin() + controls.size();
        const auto it = std::min_element(
            begin, end, [](const Candidate& a, const Candidate& b) { return a.error_ < b.error_; });
        if (it->error_ == std::numeric_limits<double>::max() || it->error_ == kBlocked) {
            break;
        }
        const auto r      = std::size_t(it - candidates.begin());
        const auto s      = it->copies_;
        double     weight = 0.;
        if (Protected(u, p, r, s, constraints) ||
            !Charge(polygon, candidates, r, budget, weight, failed)) {
            it->error_ = kBlocked;
            continue;
        }
        Trial trial(u, controls, p, r, s, 0, polynomial);
        if (!polynomial && !trial.ValidWeights(r - s)) {
            it->error_ = kBlocked;
            continue;
        }
        if ((p + s) % 2) {
            trial.Merge(weight, polynomial);
        }
        trial.Commit(controls, r - s);
        if (s == 1) {
            candidates[r - 1].spent_ = std::max(candidates[r - 1].spent_, it->spent_);
        } else {
            candidates[r - 1].copies_ = s - 1;
        }
        candidates.erase(it);
        u.erase(u.begin() + r);
        controls.erase(controls.begin() + (2 * r - s - p) / 2);
        const auto first = std::max<std::size_t>(r - p, p + 1);
        const auto last  = std::min(controls.size() - 1, r + p - s);
        for (auto i = first; i <= last; ++i) {
            if (u[i] != u[i + 1] && candidates[i].error_ != kBlocked) {
                candidates[i].error_ = estimate(i);
            }
        }
    }
    if (failed && controls.size() == curve.Controls().size()) {
        return {};
    }
    return polygon.Finish();
}
}

namespace Detail {

/**
 * @brief Compacts the two reconstructed runs for the joint editor's displacement check.
 * @param knots Working knot prefix.
 * @param poles Working polygon with right support.
 * @param degree Original degree.
 * @param index Last copy of the knot.
 * @param copies Current multiplicity.
 * @param polynomial Whether the input weights are implicitly one.
 * @param trial Receives the compacted local controls and unchanged neighbors.
 * @return True when the native weight check passes.
 */
bool InvertKnot(
    Knots                 knots,
    Controls              poles,
    unsigned              degree,
    std::size_t           index,
    unsigned              copies,
    bool                  polynomial,
    std::array<Pole, 18>& trial) noexcept {
    Trial step(knots, poles, degree, index, copies, 0, polynomial);
    if (step.j_ < step.i_) {
        step.Merge(step.alpha_ / (step.alpha_ + step.beta_), polynomial);
    }
    if (!polynomial && !step.ValidWeights(index - copies)) {
        return false;
    }
    const auto drop = (degree - copies) / 2 + 1;
    std::copy_n(step.values_.begin(), drop, trial.begin());
    std::copy_n(step.values_.begin() + drop + 1, degree - copies + 2 - drop, trial.begin() + drop);
    return true;
}
}

/**
 * @brief Returns the native unscaled homogeneous residual.
 * @param curve Clamped positive-weight curve.
 * @param t Exact interior knot.
 * @return Estimated error or no value for invalid or absent knots.
 */
std::optional<double> KnotRemovalError(const Curve& curve, double t) noexcept {
    const auto& basis = curve.Space();
    const auto  u     = basis.Knots();
    bool        polynomial;
    if (!(t > u.front() && t < u.back()) || !Detail::DegreeSpanCount(basis) ||
        !Detail::DegreeWeights(curve.Controls(), polynomial)) {
        return {};
    }
    const auto [first, last] = std::equal_range(u.begin(), u.end(), t);
    if (first == last) {
        return {};
    }
    return Trial(
               u,
               curve.Controls(),
               basis.Degree(),
               last - u.begin() - 1,
               unsigned(last - first),
               0,
               polynomial)
        .error_;
}

/**
 * @brief Performs a native removal at an exact interior parameter.
 * @param curve Continuous clamped input with positive weights.
 * @param t Interior parameter.
 * @param copies Upper limit on removals.
 * @param tolerance Native per-pass tolerance.
 * @param removed Optional destination for the number accepted.
 * @return Result or no value for unsupported input.
 */
std::optional<Curve>
RemoveKnot(const Curve& curve, double t, unsigned copies, double tolerance, unsigned* removed) {
    if (removed) {
        *removed = 0;
    }
    const auto u = curve.Space().Knots();
    bool       polynomial;
    if (!(t > u.front() && t < u.back() && tolerance >= 0. && std::isfinite(tolerance)) ||
        !Detail::DegreeSpanCount(curve.Space()) ||
        !Detail::DegreeWeights(curve.Controls(), polynomial)) {
        return {};
    }
    const auto [first, last] = std::equal_range(u.begin(), u.end(), t);
    if (!copies || first == last) {
        return curve;
    }
    Polygon    polygon(curve, polynomial);
    const auto accepted =
        polygon.Remove(last - u.begin() - 1, unsigned(last - first), copies, tolerance);
    auto result = polygon.Finish();
    if (removed && result) {
        *removed = accepted;
    }
    return result;
}

/**
 * @brief Runs the unrestricted SMLib knot sweep.
 * @param curve Clamped positive-weight input.
 * @param tolerance Native budget.
 * @return Raw candidate or no value for invalid input or failed search.
 */
std::optional<Curve> RemoveKnots(const Curve& curve, double tolerance) {
    return SweepKnots(curve, {}, tolerance);
}

/**
 * @brief Applies N_CrvRemoveKnotsParams with strict open support windows.
 * @param curve Clamped positive-weight input.
 * @param constraints Point, derivative or combined constraints.
 * @param tolerance Native budget.
 * @return Raw candidate or no value on invalid input or failed search.
 */
std::optional<Curve> RemoveKnotsConstrained(
    const Curve&                    curve,
    std::span<const KnotConstraint> constraints,
    double                          tolerance) {
    const auto u = curve.Space().Knots();
    for (const auto& c : constraints) {
        if (!(c.parameter_ >= u.front() && c.parameter_ <= u.back()) ||
            c.kind_ < KnotConstraint::Kind::POINT || c.kind_ > KnotConstraint::Kind::BOTH) {
            return {};
        }
    }
    return SweepKnots(curve, constraints, tolerance);
}

/**
 * @brief Composes one native single-copy attempt per original full joint until refusal.
 * @param curve Continuous clamped input with positive weights.
 * @param tolerance Per-copy tolerance.
 * @return Raw candidate or no value for unsupported data.
 */
std::optional<Curve> RemoveSmoothJoints(const Curve& curve, double tolerance) {
    bool polynomial;
    if (!(tolerance >= 0. && std::isfinite(tolerance)) || !Detail::DegreeSpanCount(curve.Space()) ||
        !Detail::DegreeWeights(curve.Controls(), polynomial)) {
        return {};
    }
    Polygon polygon(curve, polynomial);
    polygon.Smooth(tolerance);
    return polygon.Finish();
}

}
