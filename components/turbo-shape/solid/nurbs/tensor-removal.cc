/**
 * @file tensor-removal.cc
 * @brief Implements conditional and minimum-residual tensor knot removal.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "degree-span.h"
#include "removal-stencil.h"
#include "tensor-budget.h"

#include "solid/surface/surface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::TS::Solid {

namespace {
using Pole    = glm::dvec4;
using Stencil = Detail::RemovalStencil;
using Knots   = std::span<const double>;

/**
 * @brief Native sentinels for a missing candidate and a permanently rejected knot.
 */
constexpr double kMissing = std::numeric_limits<double>::max();
constexpr double kBlocked = 1.e25;

/**
 * @brief Checks both tensor directions and classifies the weight representation.
 * @param net Borrowed surface net or null for other surface forms.
 * @param polynomial Receives whether all weights are implicit.
 * @return True for continuous clamped positive-weight tensors.
 */
bool Supported(const Tensor* net, bool& polynomial) noexcept {
    return net && Detail::DegreeSpanCount(net->basis_[0]) &&
           Detail::DegreeSpanCount(net->basis_[1]) &&
           Detail::DegreeWeights(net->controls_, polynomial);
}

/**
 * @brief Checks a nondecreasing sequence of existing rail knots in one linear pass.
 * @param source Full knot vector of the original tensor.
 * @param keep Protected coordinates, possibly repeated.
 * @return True if every requested value occurs exactly in the source.
 */
bool ContainsRail(Knots source, Knots keep) noexcept {
    auto it = source.begin();
    for (const auto knot : keep) {
        while (it != source.end() && *it < knot) {
            ++it;
        }
        if (it == source.end() || *it != knot) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Accumulates the maximum one-copy residual over an inclusive line range.
 * @param controls U-major control net.
 * @param width Current number of U controls.
 * @param axis Zero for U, one for V.
 * @param step Factored one-copy reconstruction.
 * @param polynomial Whether to omit weight arithmetic.
 * @param first First line to inspect.
 * @param last Last line to inspect.
 * @param prior Previous native maximum or the missing sentinel.
 * @return Updated ranking, retaining earlier maxima as in N_SrfRemoveOneKnot.
 */
double Measure(
    std::span<const Pole> controls,
    std::size_t           width,
    unsigned              axis,
    const Stencil&        step,
    bool                  polynomial,
    std::size_t           first,
    std::size_t           last,
    double                prior) noexcept {
    const auto stride = axis ? width : 1, jump = axis ? 1 : width;
    double     error = prior == kMissing ? -1. : prior;
    for (auto line = first; line <= last; ++line) {
        const double d = step.Evaluate(controls.data() + jump * line, stride, polynomial, nullptr);
        error          = std::max(error, d);
    }
    return error;
}

/**
 * @brief Compacts accepted rows or columns without another control net.
 * @param controls Mutable working controls in U-major order.
 * @param width Current U control count.
 * @param axis Selected direction.
 * @param start First omitted control along this direction.
 * @param count Number of consecutive controls to omit.
 */
void Compact(
    std::vector<Pole>& controls,
    std::size_t        width,
    unsigned           axis,
    std::size_t        start,
    unsigned           count) {
    if (axis) {
        const auto begin = controls.begin() + start * width;
        controls.erase(begin, begin + count * width);
        return;
    }
    const auto rows = controls.size() / width;
    for (std::size_t j = 0; j < rows; ++j) {
        auto from = controls.begin() + j * width;
        auto to   = controls.begin() + j * (width - count);
        if (j) {
            std::move(from, from + start, to);
        }
        std::move(from + start + count, from + width, to + start);
    }
    controls.resize(rows * (width - count));
}

/**
 * @brief Tracks one knot's rank, multiplicity and active error cell.
 */
struct Rank {
    /**
     * @brief Maximum residual, persistent budget slot and current multiplicity.
     */
    double      error_  = kMissing;
    std::size_t slot_   = 0;
    unsigned    copies_ = 0;
};

/**
 * @brief Maintains a single control net and the original Cartesian span budgets.
 */
class Sweep {
    /**
     * @brief Mutable axes, ranking entries, degrees and active dimensions.
     */
    std::array<std::vector<double>, 2> knots_;
    std::array<std::vector<Rank>, 2>   ranks_;
    std::array<unsigned, 2>            degree_;
    std::array<std::size_t, 2>         count_;

    /**
     * @brief Reusable control storage and staged inverse insertions.
     */
    std::vector<Pole> controls_, scratch_;

    /**
     * @brief Error cells for nonempty spans with stable indices across compaction.
     */
    std::vector<double> spent_;
    std::size_t         pitch_;
    unsigned            mode_;
    bool                polynomial_, failed_ = false;

    /**
     * @brief Refreshes only ranks whose supports intersect the affected lines.
     * @param axis Direction to evaluate.
     * @param begin First candidate index.
     * @param end Exclusive end of the candidate range.
     * @param first First affected line.
     * @param last Last affected line.
     */
    void Refresh(
        unsigned    axis,
        std::size_t begin,
        std::size_t end,
        std::size_t first,
        std::size_t last) noexcept {
        const auto& u = knots_[axis];
        for (auto i = begin; i < end; ++i) {
            auto& rank = ranks_[axis][i];
            if (u[i] != u[i + 1] && rank.error_ != kBlocked) {
                const Stencil step(u, degree_[axis], i, rank.copies_, 0);
                rank.error_ = Measure(
                    controls_, count_[0], axis, step, polynomial_, first, last, rank.error_);
            }
        }
    }

    /**
     * @brief Selects the first minimum on a single axis.
     * @param axis Active direction.
     * @return Knot index or zero for no remaining candidate.
     */
    std::size_t Best(unsigned axis) const noexcept {
        if (mode_ == 1 - axis || count_[axis] == degree_[axis] + 1) {
            return 0;
        }
        const auto& ranks = ranks_[axis];
        const auto  it    = std::min_element(
            ranks.begin() + degree_[axis] + 1,
            ranks.begin() + count_[axis],
            [](const auto& a, const auto& b) { return a.error_ < b.error_; });
        if (it->error_ == kMissing) {
            return 0;
        }
        return it - ranks.begin();
    }

    /**
     * @brief Visits each nonempty crossing interval, sharing a scalar on single-axis sweeps.
     * @param axis Active direction.
     * @param low First active slot.
     * @param high Optional second slot for an interval merge.
     * @param action Returns whether to continue with the next error cell.
     * @return True if all cells were processed.
     */
    template <class Action>
    bool Visit(unsigned axis, std::size_t low, std::size_t high, const Action& action) noexcept {
        if (mode_ != 2) {
            return action(spent_[low], spent_[high]);
        }
        const auto  cross = 1 - axis;
        const auto& v     = knots_[cross];
        for (auto j = std::size_t(degree_[cross]); j < count_[cross]; ++j) {
            if (v[j] == v[j + 1]) {
                continue;
            }
            const auto k = ranks_[cross][j].slot_;
            const auto a = axis ? low * pitch_ + k : k * pitch_ + low;
            const auto b = axis ? high * pitch_ + k : k * pitch_ + high;
            if (!action(spent_[a], spent_[b])) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Tests every affected cell before charging the native residual.
     * @param axis Active direction.
     * @param r Last copy.
     * @param budget Homogeneous tolerance.
     * @param weight Receives the paired center coefficient.
     * @return True after charging all nonempty cells, before the weight test.
     */
    bool Charge(unsigned axis, std::size_t r, double budget, double& weight) noexcept {
        const auto&            u     = knots_[axis];
        const auto&            ranks = ranks_[axis];
        const auto             p = degree_[axis], s = ranks[r].copies_;
        const auto             start = r - (p + s + 1) / 2;
        std::array<double, 18> costs;
        const auto             length = Detail::RemovalCosts(
            u, p, r, s, 1.e-5 * std::abs(u.back() - u.front()), weight, failed_, costs);

        /*
         * Two passes avoid a second tensor-sized tentative error matrix.
         */
        for (bool write : {false, true}) {
            for (unsigned j = 0; j < length; ++j) {
                const auto i = start + j;
                if (u[i] == u[i + 1]) {
                    continue;
                }
                const auto   slot = ranks[i].slot_;
                const double cost = costs[j] * ranks[r].error_;
                if (!Visit(axis, slot, slot, [&](double& value, double) {
                        if (write) {
                            value += cost;
                            return true;
                        }
                        return !(value + cost > budget);
                    })) {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     * @brief Stages all reconstructed lines, checking weights before the native merge.
     * @param axis Active direction.
     * @param step Shared coefficients for this attempt.
     * @param weight Right center coefficient.
     * @return False if any weight disqualifies the entire edit.
     */
    bool Reconstruct(unsigned axis, const Stencil& step, double weight) {
        const auto stride = axis ? count_[0] : 1, jump = axis ? 1 : count_[0];
        const auto lines = count_[1 - axis];
        const auto size  = 2 * step.steps_;
        if (!size) {
            return true;
        }
        /*
         * Polynomial lines cannot fail a weight check and can be written
         * immediately. A rational edit is staged until every line passes.
         */
        if (polynomial_) {
            std::array<Pole, 32> row;
            for (std::size_t line = 0; line < lines; ++line) {
                auto* origin = controls_.data() + line * jump;
                step.Evaluate(origin, stride, true, row.data());
                step.Merge(row.data(), weight, true);
                step.Store(origin, stride, row.data());
            }
            return true;
        }
        scratch_.resize(size * lines);
        for (std::size_t line = 0; line < lines; ++line) {
            auto* out = scratch_.data() + size * line;
            step.Evaluate(controls_.data() + jump * line, stride, false, out);
            if (!step.Valid(out)) {
                return false;
            }
            step.Merge(out, weight, false);
        }
        for (std::size_t line = 0; line < lines; ++line) {
            step.Store(controls_.data() + jump * line, stride, scratch_.data() + size * line);
        }
        return true;
    }

    /**
     * @brief Updates neighboring ranks, retaining prior maxima on both axes.
     * @param axis Direction being compacted.
     * @param r Last copy of the omitted knot.
     * @param step Reconstruction range before compaction.
     */
    void Accept(unsigned axis, std::size_t r, const Stencil& step) {
        auto&      ranks = ranks_[axis];
        auto&      u     = knots_[axis];
        const auto p = degree_[axis], s = ranks[r].copies_;
        if (s == 1) {
            Visit(axis, ranks[r - 1].slot_, ranks[r].slot_, [](double& left, double right) {
                left = std::max(left, right);
                return true;
            });
        } else {
            ranks[r - 1].copies_ = s - 1;
            /*
             * The preceding zero-width interval becomes active. The native
             * array drops the removed interval rather than carrying its cost.
             */
            ranks[r - 1].slot_ = ranks[r].slot_;
            Visit(axis, ranks[r].slot_, ranks[r].slot_, [](double& value, double) {
                value = 0.;
                return true;
            });
        }
        ranks.erase(ranks.begin() + r);
        u.erase(u.begin() + r);
        Compact(controls_, count_[0], axis, (2 * r - s - p) / 2, 1);
        --count_[axis];

        const unsigned cross = 1 - axis;
        Refresh(
            axis,
            std::max<std::size_t>(p + 1, r - p),
            std::min(count_[axis], r + p - s + 1),
            0,
            count_[cross] - 1);
        if (mode_ == 2) {
            Refresh(cross, degree_[cross] + 1, count_[cross], step.first_, step.last_);
        }
    }

public:

    /**
     * @brief Copies the tensor once and initializes enabled ranks in knot order.
     * @param net Immutable input.
     * @param mode Selected direction or two for joint removal.
     * @param polynomial Whether to omit weight arithmetic.
     * @param rails Sorted knot values retained throughout rank refresh and compaction.
     */
    Sweep(const Tensor& net, unsigned mode, bool polynomial, std::array<Knots, 2> rails)
        : controls_(net.controls_), mode_(mode), polynomial_(polynomial) {
        std::array<std::size_t, 2> cells{1, 1};
        for (unsigned axis = 0; axis < 2; ++axis) {
            const auto& space = net.basis_[axis];
            const auto  u     = space.Knots();
            degree_[axis]     = space.Degree();
            count_[axis]      = space.Count();
            knots_[axis].assign(u.begin(), u.end());
            if (mode == 1 - axis) {
                continue;
            }
            auto& ranks = ranks_[axis];
            ranks.resize(count_[axis]);
            const auto keep          = rails[axis];
            auto       protectedKnot = keep.begin();
            for (std::size_t i = degree_[axis] + 1; i < count_[axis];) {
                const auto first = i++;
                while (u[i] == u[first]) {
                    ++i;
                }
                ranks[i - 1].copies_ = unsigned(i - first);
                ranks[i - 1].slot_   = cells[axis]++;

                /*
                 * The final copy owns the whole run. The blocked rank survives both
                 * directional refreshes, even when a neighboring knot disappears.
                 */
                while (protectedKnot != keep.end() && *protectedKnot < u[first]) {
                    ++protectedKnot;
                }
                if (protectedKnot != keep.end() && *protectedKnot == u[first]) {
                    ranks[i - 1].error_ = kBlocked;
                }
            }
        }
        pitch_ = cells[0];
        spent_.resize(cells[0] * cells[1]);
        for (unsigned axis = 0; axis < 2; ++axis) {
            if (mode != 1 - axis) {
                Refresh(axis, degree_[axis] + 1, count_[axis], 0, count_[1 - axis] - 1);
            }
        }
    }

    /**
     * @brief Executes the native sweep, preferring V on ties between directions.
     * @param source Original surface handle for an unchanged result.
     * @param budget Homogeneous tolerance.
     * @return Compacted surface or an empty handle on a native error.
     */
    Surface Run(const Surface& source, double budget) {
        for (;;) {
            const auto u = Best(0), v = Best(1);
            if ((!u || ranks_[0][u].error_ == kBlocked) &&
                (!v || ranks_[1][v].error_ == kBlocked)) {
                break;
            }
            const unsigned axis = !u || (v && ranks_[1][v].error_ <= ranks_[0][u].error_);
            const auto     r    = axis ? v : u;
            const Stencil  step(knots_[axis], degree_[axis], r, ranks_[axis][r].copies_, 0);
            double         weight = 0.;
            if (Charge(axis, r, budget, weight) && Reconstruct(axis, step, weight)) {
                Accept(axis, r, step);
            } else if (ranks_[axis][r].error_ == kBlocked) {
                /*
                 * An opposite-axis residual above NOREM can select the same
                 * rejected knot forever. Fail without publishing a partial net.
                 */
                return {};
            } else {
                ranks_[axis][r].error_ = kBlocked;
            }
        }
        /*
         * The native compression resets the final status only after a removal.
         */
        if (controls_.size() == source.ControlNet()->controls_.size()) {
            return failed_ ? Surface{} : source;
        }
        auto u = Basis::Adopt(degree_[0], std::move(knots_[0]));
        auto v = Basis::Adopt(degree_[1], std::move(knots_[1]));
        if (!u || !v) {
            return {};
        }
        return Surface::Nurbs(Tensor{
            {std::move(*u), std::move(*v)},
            std::move(controls_)
        });
    }
};
}

/**
 * @brief Measures the native maximum residual on a complete set of tensor lines.
 * @param axis Zero for U, one for V.
 * @param t Existing interior knot.
 * @return Maximum residual or no value for unsupported input.
 */
std::optional<double> Surface::KnotRemovalError(unsigned axis, double t) const noexcept {
    const auto* net = ControlNet();
    bool        polynomial;
    if (axis > 1 || !Supported(net, polynomial)) {
        return {};
    }
    const auto u = net->basis_[axis].Knots();
    if (!(t > u.front() && t < u.back())) {
        return {};
    }
    const auto [first, last] = std::equal_range(u.begin(), u.end(), t);
    if (first == last) {
        return {};
    }
    const Stencil step(
        u, net->basis_[axis].Degree(), last - u.begin() - 1, unsigned(last - first), 0);
    return Measure(
        net->controls_,
        net->basis_[0].Count(),
        axis,
        step,
        polynomial,
        0,
        net->basis_[1 - axis].Count() - 1,
        kMissing);
}

/**
 * @brief Applies N_SrfRemoveKnotConditional in the original line and pass order.
 * @param axis Zero for U, one for V.
 * @param t Interior parameter.
 * @param copies Maximum number of copies to remove.
 * @param tolerance Native nonnegative tolerance.
 * @param removed Optional output for the number of completed passes.
 * @return Raw candidate including partial writes, or an empty handle on failure.
 */
Surface Surface::RemoveKnot(
    unsigned  axis,
    double    t,
    unsigned  copies,
    double    tolerance,
    unsigned* removed) const {
    if (removed) {
        *removed = 0;
    }
    const auto* net = ControlNet();
    bool        polynomial;
    if (axis > 1 || !(tolerance >= 0. && std::isfinite(tolerance)) || !Supported(net, polynomial)) {
        return {};
    }
    const auto& space = net->basis_[axis];
    const auto  u     = space.Knots();
    if (!(t > u.front() && t < u.back())) {
        return {};
    }
    const auto [first, last] = std::equal_range(u.begin(), u.end(), t);
    if (first == last || !copies) {
        return *this;
    }
    const auto           p = space.Degree(), s = unsigned(last - first);
    const auto           r     = std::size_t(last - u.begin() - 1);
    const auto           width = net->basis_[0].Count(), lines = net->basis_[1 - axis].Count();
    const auto           stride = axis ? width : 1, jump = axis ? 1 : width;
    const double         search = 1.e-5 * std::abs(u.back() - u.front());
    const double         budget = Detail::TensorBudget(*net, polynomial, tolerance);
    std::vector<double>  knots(u.begin(), u.end());
    std::vector<Pole>    controls;
    std::array<Pole, 32> scratch;
    unsigned             pass   = 0;
    bool                 failed = false;
    for (; pass < std::min(s, copies); ++pass) {
        const Stencil step(knots, p, r, s, pass);
        double        weight = 0.;
        const auto    scale  = step.Scale(knots, p, search, weight, failed);

        /*
         * The reference writes accepted lines immediately. A later refusal does not
         * undo those writes. Preserve that behavior only in the raw candidate.
         */
        std::size_t line = 0;
        for (; line < lines; ++line) {
            const auto* src  = controls.empty() ? net->controls_.data() : controls.data();
            const auto error = step.Evaluate(src + jump * line, stride, polynomial, scratch.data());
            if (scale * error > budget) {
                break;
            }
            step.Merge(scratch.data(), weight, polynomial);
            if (!polynomial && !step.Valid(scratch.data())) {
                break;
            }
            if (step.steps_) {
                if (controls.empty()) {
                    controls = net->controls_;
                }
                step.Store(controls.data() + jump * line, stride, scratch.data());
            }
        }
        if (line != lines) {
            break;
        }
        std::move(knots.begin() + r - pass + 1, knots.end() - pass, knots.begin() + r - pass);
    }
    /*
     * A failed peak search uses the unit bound. The last search sets
     * the return status, even if an earlier pass needed that fallback.
     */
    if (failed) {
        return {};
    }
    if (!pass && controls.empty()) {
        return *this;
    }
    if (pass) {
        if (controls.empty()) {
            controls = net->controls_;
        }
        Compact(controls, width, axis, (2 * r - s - p) / 2 - (pass - 1) / 2, pass);
        knots.resize(knots.size() - pass);
    }
    auto reduced = Basis::Adopt(p, std::move(knots));
    if (!reduced) {
        return {};
    }
    const auto& other  = net->basis_[1 - axis];
    auto        result = axis ? Nurbs(Tensor{
                                    {other, std::move(*reduced)},
                                    std::move(controls)
    })
                              : Nurbs(Tensor{{std::move(*reduced), other}, std::move(controls)});
    if (result && removed) {
        *removed = pass;
    }
    return result;
}

/**
 * @brief Runs one native sweep across one or both parameter directions.
 * @param tolerance Finite nonnegative native budget.
 * @param axis Zero for U, one for V, two for both.
 * @return Candidate tensor or an empty handle for invalid input or native failure.
 */
Surface Surface::RemoveKnots(double tolerance, unsigned axis) const {
    return RemoveKnotsConstrained(tolerance, {}, {}, axis);
}

/**
 * @brief Marks constrained rail knots before the first minimum-residual sweep.
 * @param tolerance Maximum native error.
 * @param keepU Protected U coordinates.
 * @param keepV Protected V coordinates.
 * @param axis Sweep direction or two for both.
 * @return Independently owned candidate, the unchanged source or an empty handle on failure.
 */
Surface Surface::RemoveKnotsConstrained(double tolerance, Knots keepU, Knots keepV, unsigned axis)
    const {
    const auto* net = ControlNet();
    bool        polynomial;
    if (axis > 2 || !(tolerance >= 0. && std::isfinite(tolerance)) || !Supported(net, polynomial)) {
        return {};
    }
    if (!ContainsRail(net->basis_[0].Knots(), keepU) ||
        !ContainsRail(net->basis_[1].Knots(), keepV)) {
        return {};
    }
    if ((axis == 1 || net->basis_[0].Count() == net->basis_[0].Degree() + 1) &&
        (axis == 0 || net->basis_[1].Count() == net->basis_[1].Degree() + 1)) {
        return *this;
    }
    return Sweep(*net, axis, polynomial, {keepU, keepV})
        .Run(*this, Detail::TensorBudget(*net, polynomial, tolerance));
}

}
