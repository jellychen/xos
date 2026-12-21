/**
 * @file plane-section.cc
 * @brief Intersects exact rational spline intervals with an oriented plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "plane-section.h"

#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/bezier-span.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Model distance and parameter tolerances are deliberately independent.
 */
constexpr double kZone  = ZoneTolerance();
constexpr double kParam = 1.e-12;

/**
 * @brief A scalar Bernstein polynomial through the kernel maximum degree.
 */
using Row = std::array<double, 17>;

/**
 * @brief Checks the unit axes used for plane coordinates.
 * @param plane Borrowed section frame.
 * @return True when the origin and orthonormal axes are usable.
 */
bool ValidFrame(const PlaneForm& plane) noexcept {
    return Detail::Finite(plane.origin_) && std::abs(glm::length(plane.du_) - 1.) <= 1.e-8 &&
           std::abs(glm::length(plane.dv_) - 1.) <= 1.e-8 &&
           std::abs(glm::dot(plane.du_, plane.dv_)) <= 1.e-8;
}

/**
 * @brief Evaluates a signed homogeneous distance by de Casteljau interpolation.
 * @param coeff Bernstein coefficients copied as local scratch.
 * @param degree Active degree.
 * @param u Unit parameter.
 * @param slope Receives the unit-parameter derivative if requested.
 * @return Interpolated scalar.
 */
double Value(Row coeff, unsigned degree, double u, double* slope = nullptr) noexcept {
    const auto blend = [u](double a, double b) { return (1. - u) * a + u * b; };
    for (unsigned count = degree; count > 3; --count) {
        for (unsigned j = 0; j < count; ++j) {
            coeff[j] = (1. - u) * coeff[j] + u * coeff[j + 1];
        }
    }
    if (degree >= 3) {
        coeff[0] = blend(coeff[0], coeff[1]);
        coeff[1] = blend(coeff[1], coeff[2]);
        coeff[2] = blend(coeff[2], coeff[3]);
    }
    if (degree >= 2) {
        coeff[0] = blend(coeff[0], coeff[1]);
        coeff[1] = blend(coeff[1], coeff[2]);
    }
    if (slope) {
        *slope = degree * (coeff[1] - coeff[0]);
    }
    return blend(coeff[0], coeff[1]);
}

/**
 * @brief Resolves a single sign change between two stationary parameters.
 * @param coeff Signed Bernstein coefficients.
 * @param degree Active degree.
 * @param a Lower unit parameter.
 * @param b Upper unit parameter.
 * @param fa Value at the lower limit.
 * @param fb Value at the upper limit.
 * @return A root in the supplied bracket.
 */
double
Isolate(const Row& coeff, unsigned degree, double a, double b, double fa, double fb) noexcept {
    if (degree == 1) {
        return std::lerp(a, b, fa / (fa - fb));
    }
    double mid = std::midpoint(a, b);
    for (unsigned i = 0; i < 80; ++i) {
        if (mid == a || mid == b) {
            break;
        }
        double       slope;
        const double f = Value(coeff, degree, mid, &slope);
        if (f == 0.) {
            return mid;
        }
        if (std::signbit(f) == std::signbit(fa)) {
            a  = mid;
            fa = f;
        } else {
            b  = mid;
            fb = f;
        }
        if (i < 16 && slope != 0.) {
            const auto next = mid - f / slope;
            if (next == mid) {
                return mid;
            }
            if (next > a && next < b) {
                mid = next;
                continue;
            }
        }
        mid = std::midpoint(a, b);
    }
    return std::abs(fa) < std::abs(fb) ? a : b;
}

/**
 * @brief Separates simple and multiple roots using derivative roots as monotonic boundaries.
 * @param coeff Bernstein coefficients on the unit domain.
 * @param degree Polynomial degree.
 * @param roots Output interior parameters in ascending order.
 * @return Number of distinct roots found.
 */
unsigned Interior(const Row& coeff, unsigned degree, Row& roots) noexcept {
    unsigned changes = 0;
    double   last = 0., scale = 0.;
    for (unsigned i = 0; i <= degree; ++i) {
        const auto c = coeff[i];
        scale        = std::max(scale, std::abs(c));
        if (c == 0.) {
            continue;
        }
        changes += last != 0. && std::signbit(c) != std::signbit(last);
        last = c;
    }
    if (!changes) {
        return 0;
    }
    if (changes == 1 && coeff[0] != 0. && coeff[degree] != 0.) {
        roots[0] = Isolate(coeff, degree, 0., 1., coeff[0], coeff[degree]);
        return 1;
    }

    /*
     * A zero at a stationary parameter is a contact even if the signs
     * on its two sides agree. Only use roundoff here, never a model
     * distance as a parameter tolerance.
     */
    Row differences{}, critical{};
    for (unsigned i = 0; i < degree; ++i) {
        differences[i] = coeff[i + 1] - coeff[i];
    }
    const auto count = Interior(differences, degree - 1, critical);
    const auto noise = 16. * degree * std::numeric_limits<double>::epsilon() * scale;
    unsigned   used  = 0;
    double     a = 0., fa = coeff[0];
    for (unsigned i = 0; i <= count; ++i) {
        const double b  = i < count ? critical[i] : 1.;
        double       fb = i < count ? Value(coeff, degree, b) : coeff[degree];
        if (i < count && std::abs(fb) <= noise) {
            roots[used++] = b;
            fb            = 0.;
        } else if (fa != 0. && fb != 0. && std::signbit(fa) != std::signbit(fb)) {
            roots[used++] = Isolate(coeff, degree, a, b, fa, fb);
        }
        a  = b;
        fa = fb;
    }
    return used;
}

/**
 * @brief Checks one complete or clipped Bezier span against the plane.
 * @param controls Positive-weight Bezier polygon.
 * @param range Native parameter interval.
 * @param plane Orthonormal frame.
 * @param normal Unit plane normal.
 * @param result Ordered raw parameters and coplanar parts.
 * @return False if distances cannot be represented.
 */
bool CutSpan(
    std::span<const glm::dvec4> controls,
    glm::dvec2                  range,
    const PlaneForm&            plane,
    glm::dvec3                  normal,
    PlaneSection&               result) {
    const auto degree = unsigned(controls.size() - 1);
    Row        coeff{};
    bool       coplanar = true;
    double     scale    = 0.;
    for (unsigned i = 0; i <= degree; ++i) {
        const auto h        = controls[i];
        const auto distance = glm::dot(glm::dvec3(h) - plane.origin_ * h.w, normal);
        if (!(h.w > 0. && std::isfinite(distance))) {
            return false;
        }
        coeff[i] = distance;
        scale    = std::max(scale, std::abs(distance));
        coplanar &= std::abs(distance) <= kZone * h.w;
    }
    if (coplanar) {
        const auto a = glm::dvec3(controls.front()) / controls.front().w,
                   b = glm::dvec3(controls.back()) / controls.back().w;
        if (!Detail::Finite(a) || !Detail::Finite(b)) {
            return false;
        }
        if (!result.parts_.empty() && result.parts_.back().range_.y == range.x) {
            result.parts_.back().range_.y = range.y;
            result.parts_.back().ends_[1] = b;
        } else {
            result.parts_.push_back({
                range, {a, b}
            });
        }
        return true;
    }
    if (std::abs(coeff[0]) <= controls[0].w * kZone) {
        result.parameters_.push_back(range.x);
    }
    const bool end = std::abs(coeff[degree]) <= controls[degree].w * kZone;
    if (degree == 1) {
        if (coeff[0] != 0. && coeff[1] != 0. && std::signbit(coeff[0]) != std::signbit(coeff[1])) {
            const auto a = coeff[0] / scale, b = coeff[1] / scale;
            result.parameters_.push_back(std::lerp(range.x, range.y, a / (a - b)));
        }
    } else {
        for (unsigned i = 0; i <= degree; ++i) {
            coeff[i] /= scale;
        }
        Row        roots{};
        const auto count = Interior(coeff, degree, roots);
        for (unsigned i = 0; i < count; ++i) {
            result.parameters_.push_back(std::lerp(range.x, range.y, roots[i]));
        }
    }
    if (end) {
        result.parameters_.push_back(range.y);
    }
    return true;
}

/**
 * @brief Preserves first-hit order while bounding duplicate searches on long sections.
 */
class HitSet {
public:

    /**
     * @brief Records a point only if it is outside every earlier coincidence ball.
     * @param p Model or planar point.
     * @return True for the first contact at this location.
     */
    bool Insert(glm::dvec3 p) {
        for (unsigned i = 0; i < count_; ++i) {
            if (glm::distance(p, local_[i]) <= kZone) {
                return false;
            }
        }
        if (count_ < local_.size()) {
            local_[count_++] = p;
            return true;
        }
        const auto x = std::floor(p.x / (2. * kZone)), y = std::floor(p.y / (2. * kZone));
        for (int i = -1; i <= 1; ++i) {
            for (int j = -1; j <= 1; ++j) {
                const auto bucket = bins_.find({x + i, y + j});
                if (bucket == bins_.end()) {
                    continue;
                }
                for (const auto q : bucket->second) {
                    if (glm::distance(p, q) <= kZone) {
                        return false;
                    }
                }
            }
        }
        bins_[{x, y}].push_back(p);
        return true;
    }

private:

    /**
     * @brief Short sections need no heap-allocated spatial buckets.
     */
    std::array<glm::dvec3, 8> local_;
    unsigned                  count_ = 0;

    /**
     * @brief Spatial buckets for hits beyond the inline capacity.
     */
    std::map<std::pair<double, double>, std::vector<glm::dvec3>> bins_;
};

/**
 * @brief Filters isolated points in curve order and removes coplanar endpoints.
 * @param curve Original curve.
 * @param plane Local projection frame.
 * @param normal Unit plane normal.
 * @param result Ordered candidate parameters and ranges.
 * @return True on finite evaluations.
 */
bool Collect(const Curve& curve, const PlaneForm& plane, glm::dvec3 normal, PlaneSection& result) {
    HitSet      seen;
    std::size_t kept = 0, part = 0;
    for (const double t : result.parameters_) {
        while (part < result.parts_.size() && result.parts_[part].range_.y + kParam < t) {
            ++part;
        }
        if (part < result.parts_.size() && result.parts_[part].range_.x - kParam <= t) {
            continue;
        }
        const auto p = curve.Point(t);
        if (!p) {
            return false;
        }
        const auto       delta = *p - plane.origin_;
        const glm::dvec3 local(
            glm::dot(delta, plane.du_), glm::dot(delta, plane.dv_), glm::dot(delta, normal));
        if (!Detail::Finite(local) || std::abs(local.z) > kZone * 1.000001) {
            return false;
        }
        if (seen.Insert(local)) {
            result.parameters_[kept++] = t;
            result.points_.emplace_back(local);
        }
    }
    result.parameters_.resize(kept);
    return true;
}

}

/**
 * @brief Resolves plane crossings, tangencies and coplanar portions without tessellation.
 * @param curve Continuous positive-weight native spline.
 * @param plane Orthonormal section frame.
 * @param limits Optional ordered interval within the native domain.
 * @return Section including an empty miss, or no value for invalid or unresolved geometry.
 */
std::optional<PlaneSection>
SectionByPlane(const Curve& curve, const PlaneForm& plane, std::optional<glm::dvec2> limits) {
    const auto& space  = curve.Space();
    const auto  domain = space.Range(), range = limits.value_or(domain);
    if (!ValidFrame(plane) || !(domain.x <= range.x && range.x <= range.y && range.y <= domain.y) ||
        std::ranges::any_of(curve.Controls(), [](auto h) { return !(h.w > 0.); })) {
        return {};
    }
    const auto   normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
    PlaneSection result;
    if (range.x == range.y) {
        const auto point = curve.Point(range.x);
        if (!point) {
            return {};
        }
        if (std::abs(glm::dot(*point - plane.origin_, normal)) <= kZone) {
            result.parameters_.push_back(range.x);
        }
    } else {
        const auto knots = space.Knots();
        for (auto i = Detail::SupportSpan(space, range.x); i < space.Count() && knots[i] < range.y;
             ++i) {
            const auto a = std::max(range.x, knots[i]), b = std::min(range.y, knots[i + 1]);
            if (!(a < b)) {
                continue;
            }
            if (a > range.x && knots[i - space.Degree()] == a) {
                return {};
            }
            const auto                 d = space.Degree();
            std::array<glm::dvec4, 17> net;
            std::copy_n(curve.Controls().begin() + (i - d), d + 1, net.begin());
            if (!Detail::BezierSpan(space, i, a, b, net) ||
                !CutSpan(std::span(net).first(d + 1), {a, b}, plane, normal, result)) {
                return {};
            }
        }
    }
    if (result.parts_.size() == 1 && result.parts_[0].range_ == range) {
        result.in_plane_ = true;
        result.parts_.clear();
        result.parameters_.clear();
    } else if (!Collect(curve, plane, normal, result)) {
        return {};
    }
    return result;
}

/**
 * @brief Finds only isolated point contacts with a plane.
 * @param curve Continuous positive-weight native spline.
 * @param plane Orthonormal section frame.
 * @param limits Optional ordered interval within the native domain.
 * @return Local points in curve order or no value on invalid geometry.
 */
std::optional<std::vector<glm::dvec2>>
PlaneCrossings(const Curve& curve, const PlaneForm& plane, std::optional<glm::dvec2> limits) {
    auto section = SectionByPlane(curve, plane, limits);
    if (!section) {
        return {};
    }
    return std::move(section->points_);
}

/**
 * @brief Collects isolated contacts across pieces, retaining the first point at a shared end.
 * @param pieces Intervals borrowed for this query, in the desired traversal order.
 * @param plane Orthonormal section frame.
 * @return Ordered unique planar points or no value if any piece is invalid.
 */
std::optional<std::vector<glm::dvec2>> PiecePlaneCrossings(
    std::span<const CurveInterval> pieces,
    const PlaneForm&               plane) {
    HitSet                  seen;
    std::vector<glm::dvec2> points;
    for (const auto& [curve, range] : pieces) {
        const auto hits = PlaneCrossings(curve.get(), plane, range);
        if (!hits) {
            return {};
        }
        for (auto p : *hits) {
            if (seen.Insert({p, 0.})) {
                points.push_back(p);
            }
        }
    }
    return points;
}

}
