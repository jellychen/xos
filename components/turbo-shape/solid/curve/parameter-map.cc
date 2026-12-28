/**
 * @file parameter-map.cc
 * @brief Matches patch boundary parameterizations by constrained projection and whole-span tests.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "parameter-map.h"
#include "span-gap.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point                      = glm::dvec3;
using Node                       = glm::dvec2;
using Nodes                      = std::vector<Node>;
using Samples                    = std::vector<std::pair<double, Point>>;
constexpr std::size_t kMaxPoints = 4096, kMaxPieces = 3900, kPerSpan = 24;
constexpr double      kLimit = .001;

/**
 * @brief Evaluates either coordinate of an invertible piecewise linear correspondence.
 * @param nodes Ordered map points.
 * @param axis Zero for edge parameters, one for patch parameters.
 * @param value Query on the selected axis.
 * @return Interpolated coordinate or no value outside the closed domain.
 */
std::optional<double> Interpolate(std::span<const Node> nodes, int axis, double value) noexcept {
    if (nodes.size() < 2 || !std::isfinite(value)) {
        return {};
    }
    const auto output     = 1 - axis;
    const bool increasing = nodes.front()[axis] < nodes.back()[axis];
    const auto it         = std::lower_bound(
        nodes.begin(), nodes.end(), value, [axis, increasing](const Node& p, double t) {
            return increasing ? p[axis] < t : p[axis] > t;
        });
    if (it == nodes.end()) {
        return {};
    }
    if ((*it)[axis] == value) {
        return (*it)[output];
    }
    if (it == nodes.begin()) {
        return {};
    }
    const auto a = *(it - 1), b = *it;
    return std::lerp(a[output], b[output], (value - a[axis]) / (b[axis] - a[axis]));
}

/**
 * @brief Requires interpolating endpoints, positive weights and a continuous curve.
 * @param curve Candidate curve.
 * @param rational Set when controls carry non-unit weights.
 * @return True when eligible for span comparison.
 */
bool Eligible(const Curve& curve, bool& rational) noexcept {
    const auto& basis = curve.Space();
    if (!basis.IsClamped() || basis.Count() > kMaxPoints || !basis.Degree() ||
        basis.Degree() > 16) {
        return false;
    }
    const auto knots = basis.Knots();
    for (auto i = basis.Degree() + 1; i < basis.Count(); ++i) {
        if (knots[i] == knots[i - basis.Degree()]) {
            return false;
        }
    }
    for (const auto& p : curve.Controls()) {
        if (!(p.w > 0.)) {
            return false;
        }
        rational |= p.w != 1.;
    }
    return true;
}

/**
 * @brief Uses the common positive rational basis to bound a full edge by its control gaps.
 * @param edge Spatial spline.
 * @param iso Parameter boundary spline.
 * @param reversed True when the boundary is traversed backwards.
 * @return An upper bound or infinity when the bases cannot be identified.
 */
double RationalGap(const Curve& edge, const Curve& iso, bool reversed) noexcept {
    constexpr double kFailure = std::numeric_limits<double>::infinity();
    const auto&      a        = edge.Space();
    const auto&      b        = iso.Space();
    if (a.Degree() != b.Degree() || a.Count() != b.Count()) {
        return kFailure;
    }
    const auto x = a.Range(), y = b.Range();
    const auto knots = b.Knots();
    for (std::size_t i = 0; i < knots.size(); ++i) {
        const auto t = knots[reversed ? knots.size() - 1 - i : i];

        /*
         * Preserve native knots for identical or exactly negated domains.
         * A legacy negative domain can lose a low bit when a long helix
         * is normalized and rescaled.
         */
        if (reversed ? (x.x == -y.y && x.y == -y.x) : x == y) {
            if (a.Knots()[i] != (reversed ? -t : t)) {
                return kFailure;
            }
            continue;
        }
        const double f      = (reversed ? y.y - t : t - y.x) / (y.y - y.x);
        const auto   target = f == 1. ? x.y : x.x + f * (x.y - x.x);
        if (a.Knots()[i] != target) {
            return kFailure;
        }
    }
    double bound = 0., size = 0.;
    for (std::size_t i = 0; i < a.Count(); ++i) {
        const auto p = edge.Controls()[i], q = iso.Controls()[reversed ? a.Count() - 1 - i : i];
        if (p.w != q.w) {
            return kFailure;
        }
        const auto u = Point(p) / p.w, v = Point(q) / q.w;
        size  = std::max({size, glm::length(u), glm::length(v)});
        bound = std::max(bound, glm::length(u - v));
    }
    return (bound + 8. * Detail::Gamma(2) * size) * (1. + Detail::Gamma(8));
}

/**
 * @brief Evaluates projection probes from the polynomial Bezier spans already extracted.
 * @details The cubic path uses the same control polygon for position, tangent and
 * curvature. Certification still uses the original controls on every common interval.
 */
class ProbeCurve {
public:

    /**
     * @brief Borrows a polynomial curve and its complete ordered knot spans.
     * @param curve Original edge or side.
     * @param pieces Clamped spans in increasing order, valid until matching completes.
     */
    ProbeCurve(const Curve& curve, std::span<const Curve> pieces) : curve_(curve), pieces_(pieces) {
    }

    /**
     * @brief Returns the original full knot space.
     * @return Borrowed native basis.
     */
    [[nodiscard]] const Basis& Space() const noexcept {
        return curve_.Space();
    }

    /**
     * @brief Evaluates derivatives through second order from the left at interior knots.
     * @param t Parameter inside the curve domain.
     * @param order Last derivative needed for the probe.
     * @return Position and derivatives or a failed sample.
     */
    [[nodiscard]] std::optional<std::array<Point, 3>> Evaluate(double t, unsigned order)
        const noexcept {
        if (curve_.Space().Degree() != 3) {
            const auto jet = curve_.Jet(t, order, true);
            if (!jet) {
                return {};
            }
            return std::array<Point, 3>{(*jet)[0], (*jet)[1], (*jet)[2]};
        }
        const auto it =
            std::lower_bound(pieces_.begin(), pieces_.end(), t, [](const Curve& span, double x) {
                return span.Space().Range().y < x;
            });
        if (it == pieces_.end()) {
            return {};
        }
        const auto           r = it->Space().Range();
        const auto           h = 1. / (r.y - r.x);
        const auto           x = (t - r.x) * h, y = 1. - x;
        const auto           p = it->Controls();
        const Point          a(p[0]), b(p[1]), c(p[2]), d(p[3]);
        const auto           ab = b - a, bc = c - b, cd = d - c;
        std::array<Point, 3> jet{};
        jet[0] = a + x * (3. * ab + x * (3. * (bc - ab) + x * (cd - 2. * bc + ab)));
        if (order) {
            jet[1] = (3. * h) * (y * y * ab + 2. * x * y * bc + x * x * cd);
            if (order == 2) {
                jet[2] = (6. * h * h) * (y * (bc - ab) + x * (cd - bc));
            }
        }
        return jet;
    }

    /**
     * @brief Evaluates one point along the matched polynomial.
     * @param t Native parameter.
     * @return Position or failure.
     */
    [[nodiscard]] std::optional<Point> At(double t) const noexcept {
        const auto jet = Evaluate(t, 0);
        return jet ? std::optional<Point>((*jet)[0]) : std::nullopt;
    }

private:

    /**
     * @brief Borrowed spline and its already allocated Bezier restrictions.
     */
    const Curve&           curve_;
    std::span<const Curve> pieces_;
};

/**
 * @brief Projects a spatial point using a sampled bracket and at most six Newton iterations.
 * @param iso Boundary to project onto.
 * @param samples Native coordinates and positions in traversal order.
 * @param point Target spatial position.
 * @param start First sample to consider, replaced by the closest sample index.
 * @param stop Exclusive upper bound on the search.
 * @param result Native coordinate of the refined candidate.
 * @return False if the edge lies too far from the boundary or evaluation fails.
 */
bool Project(
    const ProbeCurve& iso,
    const Samples&    samples,
    const Point&      point,
    std::size_t&      start,
    std::size_t       stop,
    double&           result) noexcept {
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = start; i < stop; ++i) {
        const auto   delta    = samples[i].second - point;
        const double distance = glm::dot(delta, delta);
        if (distance < best) {
            best  = distance;
            start = i;
        }
    }
    const auto a = samples[start ? start - 1 : start].first;
    const auto b = samples[std::min(start + 1, samples.size() - 1)].first;
    result       = samples[start].first;
    for (unsigned i = 0; i < 6; ++i) {
        const auto jet = iso.Evaluate(result, 2);
        if (!jet) {
            return false;
        }
        const auto   delta     = (*jet)[0] - point;
        const auto&  tangent   = (*jet)[1];
        const double slope     = glm::dot(delta, tangent);
        const double curvature = glm::dot(tangent, tangent) + glm::dot(delta, (*jet)[2]);
        if (!(curvature > 0.) || !std::isfinite(slope)) {
            break;
        }
        const auto next = std::clamp(result - slope / curvature, std::min(a, b), std::max(a, b));
        const bool done = std::abs(next - result) <= 1e-15 * (1. + std::abs(result));
        result          = next;
        if (done) {
            break;
        }
    }
    const auto on = iso.At(result);
    return on && glm::length(*on - point) <= 4. * kLimit;
}

/**
 * @brief Adds crossed boundary knots so each affine lift stays inside a single polynomial span.
 * @param nodes Monotone sampled map in edge order.
 * @param pieces Boundary Bezier spans in increasing coordinate order.
 * @param reversed Boundary direction.
 * @param temporary True only when the returned knots are discarded after an affine gap test.
 * @return Breakpoint list, empty if the knots cannot be kept separate.
 */
Nodes Crossings(const Nodes& nodes, std::span<const Curve> pieces, bool reversed, bool temporary) {
    // Two fitted knot sequences can interleave more closely than a stored map permits.
    // Keep each distinct span for the affine proof, with room for its inverse-map rounding.
    const auto   scale = 1. + std::max(std::abs(nodes.front().x), std::abs(nodes.back().x));
    const double spacing =
        (temporary ? 16. * std::numeric_limits<double>::epsilon() : 1e-12) * scale;
    Nodes out;
    out.reserve(nodes.size() + pieces.size());
    out.push_back(nodes.front());
    std::size_t knot = 1;
    for (std::size_t i = 1; i < nodes.size(); ++i) {
        const auto a = nodes[i - 1], b = nodes[i];
        bool       keep = a.x - out.back().x >= spacing && nodes.back().x - a.x >= spacing;
        while (knot < pieces.size()) {
            const auto s = pieces[reversed ? pieces.size() - knot : knot].Space().Range().x;
            if (reversed ? s <= b.y : s >= b.y) {
                break;
            }
            ++knot;
            if (reversed ? s >= a.y : s <= a.y) {
                continue;
            }
            const auto t = a.x + (s - a.y) / (b.y - a.y) * (b.x - a.x);
            if (keep && t - a.x >= spacing) {
                out.push_back(a);
            }
            keep = false;
            if (!(t >= a.x && t <= b.x && t - out.back().x >= spacing)) {
                return {};
            }
            out.emplace_back(t, s);
        }
        if (keep) {
            out.push_back(a);
        }
    }
    if (nodes.back().x - out.back().x < spacing || out.size() >= kMaxPoints) {
        return {};
    }
    out.push_back(nodes.back());
    return out;
}

/**
 * @brief Refines unsettled map segments in breadth-first order within the point budget.
 * @param edge Spatial spline.
 * @param iso Natural spline side.
 * @param samples Projector brackets in traversal order.
 * @param nodes Monotone map to refine.
 * @param target Maximum linearization error in model units.
 * @param reversed Boundary direction.
 * @return True when the candidate may proceed to the independent span bound.
 */
bool Refine(
    const ProbeCurve& edge,
    const ProbeCurve& iso,
    const Samples&    samples,
    Nodes&            nodes,
    double            target,
    bool              reversed) {
    constexpr std::size_t      kWindow = 3 * kPerSpan;
    std::vector<unsigned char> settled(nodes.size());
    std::vector<unsigned char> flags;
    Nodes                      next;
    while (true) {
        next.clear();
        flags.clear();
        for (std::size_t i = 1; i < nodes.size(); ++i) {
            const auto a = nodes[i - 1], b = nodes[i];
            next.push_back(a);
            flags.push_back(1);
            const auto mid = .5 * (a.x + b.x);
            if (settled[i - 1] || !(a.x < mid && mid < b.x)) {
                continue;
            }
            double center = 0.;
            bool   split  = false;

            /*
             * Probes away from dyadic fractions catch periodic changes of speed whose
             * midpoint lies on the affine interpolant at every bisection.
             */
            for (const double f : {.5, .2113, .7887}) {
                const auto point = edge.At(a.x + (b.x - a.x) * f);
                const auto guess = a.y + (b.y - a.y) * f;
                const auto near  = std::partition_point(
                    samples.begin(), samples.end(), [guess, reversed](const auto& item) {
                        return reversed ? item.first > guess : item.first < guess;
                    });
                const auto hint = std::min(std::size_t(near - samples.begin()), samples.size() - 1);
                auto       first = hint > kWindow ? hint - kWindow : 0;
                double     s;
                if (!point ||
                    !Project(
                        iso, samples, *point, first, std::min(hint + kWindow, samples.size()), s)) {
                    return false;
                }
                const auto jet = iso.Evaluate(s, 1);
                if (!jet) {
                    return false;
                }
                split |=
                    std::abs(s - guess) * glm::length((*jet)[1]) * (1. + Detail::Gamma(8)) > target;
                if (f == .5) {
                    center = std::clamp(s, std::min(a.y, b.y), std::max(a.y, b.y));
                }
            }
            if (split) {
                if (center == a.y || center == b.y) {
                    return false;
                }
                flags.back() = 0;
                flags.push_back(0);
                next.emplace_back(mid, center);
            }
        }
        next.push_back(nodes.back());
        if (next.size() == nodes.size() || next.size() > kMaxPieces) {
            return true;
        }
        nodes.swap(next);
        settled.swap(flags);
    }
}

/**
 * @brief Builds a monotone initial projection from eight equal edge intervals.
 * @param edge Spatial spline.
 * @param iso Boundary spline.
 * @param sides Natural Bezier spans.
 * @param reversed Native boundary direction.
 * @param samples Receives the search grid.
 * @param nodes Receives the coarse correspondence.
 * @return True when all projected interior points remain ordered.
 */
bool Initialize(
    const ProbeCurve&      edge,
    const ProbeCurve&      iso,
    std::span<const Curve> sides,
    bool                   reversed,
    Samples&               samples,
    Nodes&                 nodes) {
    samples.reserve(kPerSpan * sides.size() + 1);
    for (const auto& side : sides) {
        const auto range = side.Space().Range();
        for (unsigned j = 0; j < kPerSpan; ++j) {
            const auto s = range.x + (range.y - range.x) * (double(j) / kPerSpan);
            const auto p = iso.At(s);
            if (!p) {
                return false;
            }
            samples.emplace_back(s, *p);
        }
    }
    const auto x = edge.Space().Range(), y = iso.Space().Range();
    const auto end = iso.At(y.y);
    if (!end) {
        return false;
    }
    samples.emplace_back(y.y, *end);
    if (reversed) {
        std::reverse(samples.begin(), samples.end());
    }
    nodes.emplace_back(x.x, samples.front().first);
    std::size_t start = 0;
    for (unsigned i = 1; i < 8; ++i) {
        const auto t = x.x + (x.y - x.x) * (double(i) / 8.);
        const auto p = edge.At(t);
        double     s;
        if (!p || !Project(iso, samples, *p, start, samples.size(), s) ||
            !(reversed ? s < nodes.back().y : s > nodes.back().y)) {
            return false;
        }
        nodes.emplace_back(t, s);
    }
    nodes.emplace_back(x.y, samples.back().first);
    return nodes[nodes.size() - 2].y != nodes.back().y;
}
}

/**
 * @brief Evaluates the monotone map at one native edge parameter.
 * @param t Edge coordinate.
 * @return Boundary coordinate on success.
 */
std::optional<double> ParameterMap::Value(double t) const noexcept {
    return Interpolate(nodes_, 0, t);
}

/**
 * @brief Inverts the map in either boundary direction.
 * @param s Native boundary coordinate.
 * @return Matching spatial edge coordinate on success.
 */
std::optional<double> ParameterMap::Inverse(double s) const noexcept {
    return Interpolate(nodes_, 1, s);
}

/**
 * @brief Tries the exact affine parameterization before adaptive projection and lifting.
 * @param edge Spatial spline.
 * @param iso Natural boundary of the supporting surface.
 * @param reversed Whether their parameter directions oppose.
 * @param tolerance Requested spatial error cap.
 * @return Whole-edge correspondence or an empty map on failure.
 */
ParameterMap MatchBoundary(const Curve& edge, const Curve& iso, bool reversed, double tolerance) {
    bool rational = false;
    if (!(tolerance > 0. && std::isfinite(tolerance)) || !Eligible(edge, rational) ||
        !Eligible(iso, rational)) {
        return {};
    }
    tolerance    = std::min(tolerance, kLimit);
    const auto x = edge.Space().Range(), y = iso.Space().Range();
    Nodes      endpoints{
             {x.x, reversed ? y.y : y.x},
             {x.y, reversed ? y.x : y.y}
    };
    for (const auto& p : endpoints) {
        const auto a = edge.Point(p.x), b = iso.Point(p.y);
        if (!a || !b || !(glm::length(*a - *b) <= tolerance)) {
            return {};
        }
    }
    /*
     * A polynomial skin also has a common positive basis. Use its
     * control differences directly to avoid accumulating knot insertion
     * roundoff along hundreds of otherwise identical spatial spans.
     */
    if (rational || (edge.Space().Count() > 2 && edge.Space().Count() == iso.Space().Count())) {
        const double gap = RationalGap(edge, iso, reversed);
        if (gap <= tolerance) {
            return {std::move(endpoints), gap};
        }
    }
    const auto pieces = edge.BezierPieces(), sides = iso.BezierPieces();
    if (pieces.empty() || sides.empty()) {
        return {};
    }
    const auto direct = Crossings(endpoints, sides, reversed, true);
    const auto linear = Detail::SpanGap(pieces, sides, direct, rational);
    if (linear <= tolerance) {
        return {std::move(endpoints), linear};
    }
    if (rational) {
        return {};
    }
    const ProbeCurve spatial(edge, pieces), boundary(iso, sides);
    Samples          samples;
    Nodes            nodes;
    if (!Initialize(spatial, boundary, sides, reversed, samples, nodes)) {
        return {};
    }
    ParameterMap best;
    for (double target : {kLimit / 10., kLimit / 100., kLimit / 1000., kLimit / 10000.}) {
        if (!Refine(spatial, boundary, samples, nodes, target, reversed)) {
            return {};
        }
        auto       crossed = Crossings(nodes, sides, reversed, false);
        const auto bound   = Detail::SpanGap(pieces, sides, crossed);
        if (!std::isfinite(bound) || (!best && bound > 2. * kLimit) ||
            (best && bound >= .9 * best.gap_)) {
            break;
        }
        best = {std::move(crossed), bound};
        if (bound <= kLimit / 10. || nodes.size() >= kMaxPieces) {
            break;
        }
    }
    return best.gap_ <= tolerance ? std::move(best) : ParameterMap{};
}

}
