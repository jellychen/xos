/**
 * @file knot-check.cc
 * @brief Bounds displacement after simultaneous polynomial knot removal.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "knot-check.h"
#include "diagnostics.h"
#include "refit.h"
#include "solid/curve/joints.h"
#include "solid/nurbs/elevation-weights.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {

namespace {
using XYZ     = glm::dvec3;
using Polygon = std::array<XYZ, Basis::MaxDegree() + 1>;

/**
 * @brief Accumulates rounding growth for the indicated number of operations.
 * @param n Arithmetic operations.
 * @return Relative rounding allowance.
 */
double Gamma(std::size_t n) noexcept {
    const double x = static_cast<double>(n) * (.5 * std::numeric_limits<double>::epsilon());
    return x / (1. - x);
}

/**
 * @brief Returns the largest absolute coordinate.
 * @param v Cartesian vector.
 * @return Infinity norm.
 */
double MaxAbs(XYZ v) noexcept {
    return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
}

/**
 * @brief Restores missing distinct stations in reverse order using the native bulk insertion
 * recurrence.
 * @param net Translated U-fast controls updated in place.
 * @param width Current U count, updated when inserting along U.
 * @param axis U or V index.
 * @param basis Reduced direction.
 * @param cuts Required distinct stations in increasing order.
 * @return Expanded knot sequence or no value on an invalid blend.
 */

std::optional<std::vector<double>> Restore(
    std::vector<XYZ>&       net,
    std::size_t&            width,
    unsigned                axis,
    const Basis&            basis,
    std::span<const double> cuts) {
    const auto          knots = basis.Knots();
    std::vector<double> missing;
    auto                it = knots.begin();
    for (const double t : cuts) {
        while (it != knots.end() && *it < t) {
            ++it;
        }
        if (it == knots.end() || *it != t) {
            missing.push_back(t);
        }
    }
    if (missing.empty()) {
        return std::vector<double>(knots.begin(), knots.end());
    }
    const auto count = basis.Count(), p = static_cast<std::size_t>(basis.Degree());
    const auto lines = net.size() / count, extra = missing.size();
    if (count + extra > net.max_size() / lines) {
        return {};
    }
    std::vector<XYZ>    result(lines * (count + extra));
    std::vector<double> expanded(knots.size() + extra);
    const auto          newWidth = axis ? width : width + extra;
    const auto          a = basis.Span(missing.front()), b = basis.Span(missing.back()) + 1;
    if (a < p || a >= b || b > count) {
        return {};
    }
    std::copy_n(knots.begin(), a + 1, expanded.begin());
    std::copy(knots.begin() + b + p, knots.end(), expanded.begin() + b + p + extra);
    const auto at = [&](std::size_t index, std::size_t line) -> XYZ& {
        return result[axis ? line + index * newWidth : index + line * newWidth];
    };
    const auto copy = [&](std::size_t source, std::size_t target) {
        for (std::size_t line = 0; line < lines; ++line) {
            at(target, line) = net[axis ? line + source * width : source + line * width];
        }
    };
    for (std::size_t i = 0; i <= a - p; ++i) {
        copy(i, i);
    }
    for (std::size_t i = b - 1; i < count; ++i) {
        copy(i, i + extra);
    }
    auto i = b + p - 1, k = i + extra;
    for (auto pos = missing.rbegin(); pos != missing.rend(); ++pos) {
        const double t = *pos;
        while (i > a && t <= knots[i]) {
            copy(i - p - 1, k - p - 1);
            expanded[k--] = knots[i--];
        }
        for (std::size_t line = 0; line < lines; ++line) {
            at(k - p - 1, line) = at(k - p, line);
        }
        for (std::size_t l = 1; l <= p; ++l) {
            const auto   j    = k - p + l;
            const auto   high = expanded[k + l], delta = high - t;
            const double alpha = delta == 0. ? 0. : delta / (high - knots[i - p + l]);
            if (!(alpha >= 0. && alpha <= 1.)) {
                return {};
            }
            for (std::size_t line = 0; line < lines; ++line) {
                auto& left = at(j - 1, line);
                left       = alpha * left + (1. - alpha) * at(j, line);
            }
        }
        expanded[k--] = t;
    }
    net.swap(result);
    width = newWidth;
    return expanded;
}

/**
 * @brief Splits one line into consecutive Bernstein polygons while carrying the previous right
 * boundary.
 * @param knots Full clamped vector.
 * @param p Degree.
 * @param source First control of the row or column.
 * @param stride Distance between successive controls.
 * @param destination Storage for all spans of one line.
 * @return True when every distinct span has been written.
 */

bool Decompose(
    std::span<const double> knots,
    unsigned                p,
    const XYZ*              source,
    std::size_t             stride,
    std::span<XYZ>          destination) noexcept {
    Polygon row, next;
    for (unsigned j = 0; j <= p; ++j) {
        row[j] = source[j * stride];
    }
    std::size_t start = p;
    const auto  last  = knots.size() - 1;
    while (start < last) {
        auto end = start + 1;
        while (end < last && knots[end + 1] == knots[end]) {
            ++end;
        }
        const auto mult = end - start;
        if (destination.size() < p + 1 || (end != last && mult > p)) {
            return false;
        }
        const auto rounds = mult < p ? p - mult : 0;
        for (std::size_t i = 1; i <= rounds; ++i) {
            for (std::size_t j = p; j >= mult + i; --j) {
                const auto high  = knots[start + j - i + 1];
                const auto alpha = (knots[end] - knots[start]) / (high - knots[start]);
                if (!(alpha >= 0. && alpha <= 1.)) {
                    return false;
                }
                row[j] = alpha * row[j] + (1. - alpha) * row[j - 1];
            }
            next[rounds - i] = row[p];
        }
        std::copy_n(row.begin(), p + 1, destination.begin());
        destination = destination.subspan(p + 1);
        if (end == last) {
            break;
        }
        for (auto j = rounds; j <= p; ++j) {
            next[j] = source[(end - p + j) * stride];
        }
        std::copy_n(next.begin(), p + 1, row.begin());
        start = end;
    }
    return destination.empty();
}

/**
 * @brief Prepares the U polygons after both knot insertions, deferring V expansion to one column at
 * a time.
 * @param net Polynomial tensor.
 * @param origin Shared translation.
 * @param cuts Common distinct stations.
 * @param columns Receives U polygons by V row.
 * @param v Receives the refined V knots.
 * @return True on a complete decomposition.
 */

bool Columns(
    const Tensor&                             net,
    XYZ                                       origin,
    const std::array<std::vector<double>, 2>& cuts,
    std::vector<XYZ>&                         columns,
    std::vector<double>&                      v) {
    std::vector<XYZ> local;
    local.reserve(net.controls_.size());
    for (const auto& h : net.controls_) {
        local.push_back(XYZ(h) - origin);
    }
    auto width = net.basis_[0].Count();
    auto u     = Restore(local, width, 0, net.basis_[0], cuts[0]);
    if (!u) {
        return false;
    }
    auto expanded = Restore(local, width, 1, net.basis_[1], cuts[1]);
    if (!expanded) {
        return false;
    }
    v               = std::move(*expanded);
    const auto rows = local.size() / width;
    const auto p    = net.basis_[0].Degree();
    const auto size = (cuts[0].size() - 1) * (p + 1);
    if (size > columns.max_size() / rows) {
        return false;
    }
    columns.resize(size * rows);
    for (std::size_t j = 0; j < rows; ++j) {
        if (!Decompose(
                *u, p, local.data() + j * width, 1, std::span(columns).subspan(j * size, size))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Merges two sorted knot vectors, retaining distinct interval boundaries.
 * @param a First basis.
 * @param b Second basis.
 * @return Union of knots, empty for incompatible domains.
 */
std::vector<double> Partition(const Basis& a, const Basis& b) {
    if (a.Range() != b.Range() || a.Knots().front() != a.Range().x ||
        b.Knots().front() != b.Range().x || a.Knots().back() != a.Range().y ||
        b.Knots().back() != b.Range().y) {
        return {};
    }
    std::vector<double> cuts;
    cuts.reserve(a.Knots().size() + b.Knots().size());
    std::set_union(
        a.Knots().begin(),
        a.Knots().end(),
        b.Knots().begin(),
        b.Knots().end(),
        std::back_inserter(cuts));
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    return cuts;
}

/**
 * @brief Elevates the independent Bezier segments of a single strided line.
 * @param values Input line beginning at the first control.
 * @param stride Control stride.
 * @param p Input degree.
 * @param q Common degree.
 * @param weights Native elevation table.
 * @param out Contiguous output of the elevated segments.
 */
void Raise(
    const XYZ*            values,
    std::size_t           stride,
    unsigned              p,
    unsigned              q,
    const ElevationTable& weights,
    std::span<XYZ>        out) {
    for (std::size_t base = 0; base < out.size(); base += q + 1) {
        if (base) {
            values += stride * (p + 1);
        }
        out[base] = values[0];
        for (unsigned i = 1; i <= q; ++i) {
            XYZ value(0.);
            for (unsigned j = i > q - p ? i - (q - p) : 0; j <= std::min(i, p); ++j) {
                value += weights[i][j] * values[j * stride];
            }
            out[base + i] = value;
        }
    }
}

/**
 * @brief Decomposes before raising U, leaving V elevation to the final column comparison.
 * @param net Input tensor.
 * @param origin Common translation.
 * @param cuts Merged interval endpoints along both axes.
 * @param degree Common U degree.
 * @param out U-fast rows of Bezier patches.
 * @param v V knots when columns have not yet been decomposed.
 * @return True when the control partition succeeded.
 */
bool PartitionU(
    const Tensor&                             net,
    XYZ                                       origin,
    const std::array<std::vector<double>, 2>& cuts,
    unsigned                                  degree,
    std::vector<XYZ>&                         out,
    std::vector<double>&                      v) {
    if (!Columns(net, origin, cuts, out, v)) {
        return false;
    }
    const auto p = net.basis_[0].Degree(), q = net.basis_[1].Degree();
    if (p == degree) {
        return true;
    }
    const auto width = (cuts[0].size() - 1) * (p + 1), height = (cuts[1].size() - 1) * (q + 1);
    std::vector<XYZ> columns(width * height);
    for (std::size_t i = 0; i < width; ++i) {
        if (!Decompose(
                v, q, out.data() + i, width, std::span(columns).subspan(i * height, height))) {
            return false;
        }
    }
    const auto weights = ElevationWeights(p, degree);
    const auto size    = (cuts[0].size() - 1) * (degree + 1);
    out.resize(size * height);
    for (std::size_t j = 0; j < height; ++j) {
        Raise(
            columns.data() + j, height, p, degree, weights, std::span(out).subspan(j * size, size));
    }
    v.clear();
    return true;
}

/**
 * @brief Decomposes or gathers one column and raises V when needed.
 * @param first First value in a U-fast array.
 * @param stride Row width.
 * @param v Refined V knots or an empty range for Bezier rows.
 * @param q Source degree.
 * @param degree Target degree.
 * @param weights V elevation coefficients.
 * @param work Reusable column storage.
 * @param out Matched control column.
 * @return True for a complete column.
 */
bool PartitionV(
    const XYZ*              first,
    std::size_t             stride,
    std::span<const double> v,
    unsigned                q,
    unsigned                degree,
    const ElevationTable&   weights,
    std::span<XYZ>          work,
    std::span<XYZ>          out) {
    auto row = q == degree ? out : work.first(out.size() / (degree + 1) * (q + 1));
    if (v.empty()) {
        for (std::size_t j = 0; j < row.size(); ++j) {
            row[j] = first[j * stride];
        }
    } else if (!Decompose(v, q, first, stride, row)) {
        return false;
    }
    if (q != degree) {
        Raise(row.data(), 1, q, degree, weights, out);
    }
    return true;
}
}

/**
 * @brief Places a boundary exactly in the proposed basis, including rounded knot coincidences.
 * @param source Original tensor.
 * @param side Native side index.
 * @param target Proposed uniform basis, updated only after an exact match.
 * @return Held control row or no value if the boundary needs to move.
 */
std::optional<std::vector<glm::dvec4>>
HeldBoundary(const Tensor& source, unsigned side, Basis& target) {
    if (side >= 4) {
        return {};
    }
    const auto  d    = side / 2;
    const auto& axis = source.basis_[d];
    if (axis.Degree() > target.Degree() || axis.Count() > target.Count() ||
        axis.Range() != target.Range()) {
        return {};
    }
    const auto              fixed = (source.basis_[1 - d].Count() - 1) * (side % 2);
    std::vector<glm::dvec4> row(axis.Count());
    for (std::size_t i = 0; i < row.size(); ++i) {
        row[i] = source.controls_[(d ? fixed : i) + source.basis_[0].Count() * (d ? i : fixed)];
    }
    auto curve = Curve::Create(axis, row);
    if (curve && axis.Degree() < target.Degree()) {
        curve = ElevateDegree(*curve, target.Degree());
    }
    if (!curve || curve->Controls().size() > target.Count()) {
        return {};
    }
    const auto range = axis.Range();
    const auto slack = 8. * std::numeric_limits<double>::epsilon() *
                       std::max({std::abs(range.x), std::abs(range.y), range.y - range.x});
    const auto          p = target.Degree();
    std::vector<double> placed(target.Knots().begin(), target.Knots().end());
    std::size_t         j = p + 1;
    for (std::size_t i = p + 1; i < curve->Space().Count(); ++i) {
        const auto t = curve->Space().Knots()[i];
        while (j < target.Count() && placed[j] < t - slack) {
            ++j;
        }
        if (j == target.Count() || std::abs(placed[j] - t) > slack) {
            return {};
        }
        placed[j++] = t;
    }
    std::vector<XYZ> points;
    points.reserve(target.Count());
    for (const auto& h : curve->Controls()) {
        points.emplace_back(h);
    }
    auto       width    = points.size();
    const auto expanded = Restore(
        points, width, 0, curve->Space(), std::span(placed).subspan(p, target.Count() - p + 1));
    if (!expanded || *expanded != placed) {
        return {};
    }
    auto matched = Basis::Adopt(p, std::move(placed));
    if (!matched) {
        return {};
    }
    target = std::move(*matched);
    row.resize(width);
    for (std::size_t i = 0; i < width; ++i) {
        row[i] = glm::dvec4(points[i], 1.);
    }
    return row;
}

/**
 * @brief Counts the control points in the common Bezier partition before allocating it.
 * @param source Original polynomial tensor.
 * @param target Requested parameter spaces.
 * @return Count of patch points or zero for incompatible domains.
 */
std::size_t CertificateSize(const Tensor& source, const std::array<Basis, 2>& target) {
    std::size_t size = 1;
    for (unsigned d = 0; d < 2; ++d) {
        const auto& basis  = source.basis_[d];
        const auto  values = Partition(basis, target[d]);
        if (values.size() < 2) {
            return 0;
        }
        const auto count = (values.size() - 1) * (std::max(basis.Degree(), target[d].Degree()) + 1);
        if (size > std::numeric_limits<std::size_t>::max() / count) {
            return 0;
        }
        size *= count;
    }
    return size;
}

/**
 * @brief Bounds pointwise movement by matching elevated Bezier nets on the union of both knot sets.
 * @param a Original polynomial tensor.
 * @param b Candidate on the same parameter box.
 * @return Conservative distance or no value for invalid inputs or overflow.
 */
std::optional<double> NetDistance(const Tensor& a, const Tensor& b) {
    if (a.controls_.empty() || b.controls_.empty()) {
        return {};
    }
    const XYZ                          origin(a.controls_.front());
    const auto                         p     = std::max(a.basis_[0].Degree(), b.basis_[0].Degree());
    const auto                         q     = std::max(a.basis_[1].Degree(), b.basis_[1].Degree());
    double                             scale = 0., largest = 0.;
    std::array<std::vector<double>, 2> cuts;
    for (unsigned d = 0; d < 2; ++d) {
        cuts[d] = Partition(a.basis_[d], b.basis_[d]);
        if (cuts[d].size() < 2) {
            return {};
        }
    }
    const auto width = (cuts[0].size() - 1) * (p + 1), height = (cuts[1].size() - 1) * (q + 1);
    if (width > std::vector<XYZ>().max_size() / height) {
        return {};
    }
    for (const auto* net : {&a, &b}) {
        if (net->controls_.size() != net->basis_[0].Count() * net->basis_[1].Count()) {
            return {};
        }
        for (const auto& h : net->controls_) {
            if (h.w != 1.) {
                return {};
            }
            scale = std::max(scale, MaxAbs(XYZ(h) - origin));
        }
    }

    std::vector<XYZ>    first, second;
    std::vector<double> va, vb;
    if (!PartitionU(a, origin, cuts, p, first, va) || !PartitionU(b, origin, cuts, p, second, vb)) {
        return {};
    }
    const auto       qa = a.basis_[1].Degree(), qb = b.basis_[1].Degree();
    const auto       wa = ElevationWeights(qa, q), wb = ElevationWeights(qb, q);
    std::vector<XYZ> x(height), y(height), work(qa == qb ? 0 : height);
    for (std::size_t i = 0; i < width; ++i) {
        if (!PartitionV(first.data() + i, width, va, qa, q, wa, work, x) ||
            !PartitionV(second.data() + i, width, vb, qb, q, wb, work, y)) {
            return {};
        }
        for (std::size_t j = 0; j < height; ++j) {
            const auto diff = x[j] - y[j];
            const auto size = MaxAbs(diff);
            if (size == 0.) {
                continue;
            }
            const auto len = size * glm::length(diff / size) * (1. + Gamma(8)) +
                             4. * std::numeric_limits<double>::denorm_min();
            if (!std::isfinite(len)) {
                return {};
            }
            largest = std::max(largest, len);
        }
    }

    const auto allowance = [&](const Tensor& net) {
        std::size_t inserted = 0;
        for (unsigned d = 0; d < 2; ++d) {
            const auto& space  = net.basis_[d];
            const auto  joined = (cuts[d].size() - 2) * space.Degree() + 2 * (space.Degree() + 1);
            if (joined > space.Knots().size()) {
                inserted += joined - space.Knots().size();
            }
        }
        auto err = Gamma(12 * (inserted + 1)) * 2. * scale;
        if (net.basis_[0].Degree() != p || net.basis_[1].Degree() != q) {
            err += Gamma(8 * (p + q)) * (scale + err);
        }
        return err;
    };
    const auto   ea = allowance(a), eb = allowance(b);
    const double moved  = Gamma(2) * scale;
    const double result = (largest + 2. * (ea + eb + 2. * moved)) * (1. + Gamma(2));
    return std::isfinite(result) ? std::optional(result) : std::nullopt;
}

namespace {
/**
 * @brief Subtracts sorted knot multiplicities in one pass.
 * @param before Original knot sequence.
 * @param after Reduced subsequence.
 * @param removed Removed values and multiplicities in increasing order.
 */
void Removed(
    std::span<const double>                      before,
    std::span<const double>                      after,
    std::vector<std::pair<double, std::size_t>>& removed) {
    std::size_t i = 0, j = 0;
    while (i < before.size()) {
        const auto value = before[i];
        const auto a = i, b = j;
        while (i < before.size() && before[i] == value) {
            ++i;
        }
        while (j < after.size() && after[j] == value) {
            ++j;
        }
        const auto count = (i - a) - (j - b);
        if (count) {
            removed.emplace_back(value, count);
        }
    }
}
}

/**
 * @brief Applies the two-direction native removal sweep and checks the full reduced net.
 * @param surface Original tensor support.
 * @param net Read metadata.
 * @param tolerance Requested deviation limit.
 * @return Certified plan or reason that no removal is available.
 */
KnotCheck InspectKnots(const Surface& surface, const ControlNet& net, double tolerance) {
    KnotCheck result;
    if (!(tolerance > 0. && std::isfinite(tolerance))) {
        result.status_ = KnotStatus::TOLERANCE;
        return result;
    }
    if (net.rational_) {
        result.status_ = KnotStatus::RATIONAL;
        return result;
    }
    if (!net.clamped_[0] || !net.clamped_[1]) {
        result.status_ = KnotStatus::UNCLAMPED;
        return result;
    }
    const auto  candidate = surface.RemoveKnots(tolerance);
    const auto* reduced   = candidate.ControlNet();
    if (!reduced) {
        return result;
    }
    const NetIndex count{reduced->basis_[0].Count(), reduced->basis_[1].Count()};
    if (count == net.count_) {
        result.status_ = KnotStatus::NONE_REMOVABLE;
        return result;
    }
    const auto bound = NetDistance(*surface.ControlNet(), *reduced);
    if (!bound) {
        return result;
    }
    if (*bound > tolerance) {
        result.status_ = KnotStatus::PAST_TOLERANCE;
        return result;
    }
    result.status_ = KnotStatus::REMOVABLE;
    result.count_  = count;
    result.bound_  = *bound;
    for (unsigned d = 0; d < 2; ++d) {
        Removed(net.knots_[d], reduced->basis_[d].Knots(), result.removed_[d]);
    }
    return result;
}
}

}
