/**
 * @file patch-mass.cc
 * @brief Measures native UV fillets and the remaining exact or tolerance-closed faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-shell.h"
#include "fillet-chart.h"
#include "wall-trim.h"

#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/quadrature.h"
#include "solid/surface/tensor-evaluator.h"
#include "solid/query/face-integrals.h"
#include "solid/query/drop-loop.h"
#include "solid/blend/variable-chart.h"
#include "solid/blend/variable-trace.h"
#include "solid/query/drop-schedule.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Area, volume, first moments, squared coordinates and products yz, zx, xy.
 */
using Values = std::array<double, 11>;

/**
 * @brief Packs the Z-flux moments using the common shell origin.
 * @param value Oriented face integral.
 * @return Values in patch mass accumulation order.
 */
Values Contribution(const FaceIntegrals& value) noexcept {
    Values part{value.area_, value.volume_};
    for (unsigned j = 0; j < 3; ++j) {
        const auto m    = value.moments_[4 + j];
        part[2 + 3 * j] = m.x;
        part[3 + 3 * j] = m.y;
        part[4 + 3 * j] = m.z;
    }
    return part;
}

/**
 * @brief Drops shared spatial edges on an outward polynomial band for boundary integration.
 * @details Reversing V places the contact rail on the first row. The terminal
 * intersection follows the cap march before the edge is stored in increasing V.
 * @param shell Validated shell with all side maps already certified.
 * @param face Index of the traced tensor patch.
 * @param origin Common computation origin.
 * @param chart Restricted native support retained by the fillet builder.
 * @param estimate Area scale for quadrature.
 * @return Complete integral or no value if projection or loop closure fails.
 */
std::optional<FaceIntegrals> ProjectedBand(
    const Boundary&      shell,
    unsigned             face,
    Point                origin,
    const VariableChart& chart,
    double               estimate) {
    const auto& g    = *shell.geometry_;
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    if (loop.size_ < 3 || loop.size_ > 4) {
        return {};
    }
    if (!g.reversed_[face]) {
        return {};
    }
    const auto&    support       = chart.support_;
    constexpr auto approximation = kVariableApproximation;
    const auto     tolerance     = DropSchedule::Tolerance(support, approximation);
    if (!tolerance) {
        return {};
    }
    const auto&                         net = *support.ControlNet();
    const auto                          u = chart.range_, v = net.basis_[1].Range();
    std::array<std::optional<Curve>, 4> trims;
    std::array<DropLoop, 4>             uses{};
    unsigned                            first = 0;
    for (unsigned j = 0; j < loop.size_; ++j) {
        const auto  h    = loop.first_ + j;
        const auto  side = g.sides_[h];
        const auto  id   = shell.uses_[h].edge_;
        const auto& edge = g.curves_[id];
        if (!edge || side > 3) {
            return {};
        }
        const bool backward = shell.edges_[id].x != h;
        const auto opposite = shell.edges_[id][backward ? 0 : 1];
        const bool cap      = side >= 2 && g.sides_[opposite] == 4;
        const auto reversed = cap && backward ? edge->ReversedChecked() : std::optional<Curve>{};
        if (cap && backward && !reversed) {
            return {};
        }
        // Recover physical rail knots before the iso test. Using normalized
        // knots changes the endpoint tangent scale on short terminal spans.
        std::optional<Curve> rail;
        if (side < 2) {
            const auto full = support.IsoCurveChecked(1, v[1 - side]);
            if (!full) {
                return {};
            }
            rail = full->Segment(chart.contacts_.x, chart.contacts_.y);
            if (!rail || !MatchBoundary(*edge, *rail, false, approximation)) {
                return {};
            }
        }
        const auto& curve = rail ? *rail : reversed ? *reversed : *edge;
        const auto  spatial =
            cap ? std::max(approximation, 2. * chart.gaps_[side - 2]) : approximation;
        const auto uv =
            spatial == approximation ? tolerance : DropSchedule::Tolerance(support, spatial);
        if (!uv) {
            return {};
        }
        trims[j] = DropSchedule::Project(
            support, curve, curve.Space().Range(), {u.x, v.x}, {u.y, v.y}, *uv, spatial);
        if (!trims[j]) {
            return {};
        }
        uses[j] = {&*trims[j], backward && !cap};
        if (side == unsigned(g.reversed_[face])) {
            first = j;
        }
    }
    std::rotate(uses.begin(), uses.begin() + first, uses.begin() + loop.size_);
    const auto boundary = DropLoop::Orient(support, std::span(uses).first(loop.size_));
    if (!boundary) {
        return {};
    }
    return FaceIntegrals::Compute(support, *boundary, v.x, estimate, origin);
}

/**
 * @brief Adds a weighted group of integrals without intermediate heap storage.
 * @param sum Accumulated area, volume and moments through order two.
 * @param value Current sample.
 * @param factor Quadrature weight.
 */
void Accumulate(Values& sum, const Values& value, double factor = 1.) noexcept {
    for (std::size_t i = 0; i < sum.size(); ++i) {
        sum[i] += value[i] * factor;
    }
}

/**
 * @brief Integrates a smooth interval with embedded error estimates and a shared work cap.
 * @param a Left endpoint.
 * @param b Right endpoint.
 * @param eval Integrand writing a group of local moments.
 * @param total Accumulator receiving successful intervals.
 * @param work Remaining quadrature evaluations.
 * @param noise Roundoff estimate for cancellation between nearly coincident rails.
 * @param depth Number of interval halvings so far.
 * @return False for unresolved error, evaluation failure or nonfinite results.
 */
template <class Evaluate>
bool Integrate(
    double          a,
    double          b,
    const Evaluate& eval,
    Values&         total,
    std::size_t&    work,
    const Values&   noise = {},
    unsigned        depth = 0) {
    if (!(b > a) || work < 15) {
        return false;
    }
    work -= 15;
    const auto half = .5 * (b - a), mid = a + half;
    Values     high{}, low{}, scale{};
    for (unsigned i = 0; i < 8; ++i) {
        for (int sign = i ? -1 : 1; sign <= 1; sign += 2) {
            Values sample{};
            if (!eval(mid + sign * half * Quadrature::kNodes[i], sample)) {
                return false;
            }
            Accumulate(high, sample, Quadrature::kKronrod[i]);
            Accumulate(low, sample, Quadrature::kGauss[i]);
            for (std::size_t j = 0; j < scale.size(); ++j) {
                scale[j] += Quadrature::kKronrod[i] * std::abs(sample[j]);
            }
        }
    }
    for (std::size_t j = 0; j < high.size(); ++j) {
        if (!std::isfinite(high[j]) || !std::isfinite(low[j])) {
            return false;
        }
        if (std::abs(high[j] - low[j]) > 2e-10 * scale[j] + noise[j] + 1e-14) {
            /*
             * An eccentric conic concentrates speed variation near its short axis.
             * Resolve that endpoint without relaxing the error test or work budget.
             * Stop if rounding leaves no representable interior subdivision.
             */
            if (depth >= 20 || !(a < mid && mid < b)) {
                return false;
            }
            return Integrate(a, mid, eval, total, work, noise, depth + 1) &&
                   Integrate(mid, b, eval, total, work, noise, depth + 1);
        }
    }
    Accumulate(total, high, half);
    return true;
}

/**
 * @brief Integrates only nonempty knot spans, preserving interior derivative breaks.
 * @param space Valid native knot vector.
 * @param eval Smooth integrand on each span.
 * @param total Accumulated properties.
 * @param work Remaining evaluations.
 * @param noise Absolute cancellation estimate for individual components.
 * @param limits Optional trimmed subinterval within the active domain.
 * @return True after all spans meet the error criterion.
 */
bool Spans(
    const Basis&              space,
    const auto&               eval,
    Values&                   total,
    std::size_t&              work,
    const Values&             noise  = {},
    std::optional<glm::dvec2> limits = {}) {
    const auto range = limits.value_or(space.Range());
    const auto knots = space.Knots();
    for (auto i = space.Degree(); i < space.Count(); ++i) {
        const auto a = std::max(range.x, knots[i]), b = std::min(range.y, knots[i + 1]);
        if (a < b && !Integrate(a, b, eval, total, work, noise)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Evaluates the axial divergence fields for moments through second order.
 * @param p Position relative to a common nearby origin.
 * @param n Oriented area vector per unit parameter.
 * @param area Signed surface area density, zero on a tolerance strip.
 * @return Contributions in the shared property order of Values.
 */
Values Flux(const Point& p, const Point& n, double area) noexcept {
    const auto volume = p.z * n.z;
    const auto x = p.x * volume, y = p.y * volume, z = p.z * volume;
    return {
        area,
        volume,
        x,
        y,
        .5 * z,
        p.x * x,
        p.y * y,
        (p.z * z) / 3.,
        .5 * p.y * z,
        .5 * p.x * z,
        p.x * y};
}

/**
 * @brief Contracts a tensor along a quadrature column once for all inner samples.
 * @details Single linear and quadratic spans use Bernstein weights directly. Other
 * directions keep the general NURBS evaluator. Derivatives use a nearby common origin.
 */
class MassLine {
public:

    /**
     * @brief Prepares positions and outer derivatives in homogeneous coordinates.
     * @param net Exact support net.
     * @param outer Parameter of the current quadrature column.
     * @param t Fixed column coordinate.
     * @param origin Reference for the volume integrals.
     * @param polar True for a full two-pole primitive with a quadratic meridian.
     * @return True for a line, a quadratic span or two joined quadratic spans.
     */
    bool
    Prepare(const Tensor& net, unsigned outer, double t, const Point& origin, bool polar) noexcept {
        const auto& inner = net.basis_[1 - outer];
        const auto  count = inner.Count();
        /*
         * The polar generator has two quadratic pieces sharing the middle
         * control. Contract the outer basis just once per integration column.
         */
        paired_ = polar && count == 5 && inner.Degree() == 2 && inner.IsClamped() &&
                  inner.Knots()[3] == inner.Knots()[4] &&
                  inner.Knots()[3] == std::midpoint(inner.Range().x, inner.Range().y);
        if (!paired_ && (count > 3 || inner.Degree() + 1 != count)) {
            return false;
        }
        const auto row = net.basis_[outer].Evaluate(t, 1);
        if (!row) {
            return false;
        }
        const auto width = net.basis_[0].Count();
        for (std::size_t i = 0; i < count; ++i) {
            glm::dvec4 p(0.), d(0.);
            for (unsigned j = 0; j <= net.basis_[outer].Degree(); ++j) {
                const auto at    = row->first_ + j;
                auto       value = net.controls_[outer ? i + at * width : at + i * width];
                value -= glm::dvec4(origin * value.w, 0.);
                p += row->rows_[0][j] * value;
                d += row->rows_[1][j] * value;
            }
            points_[i]   = p;
            tangents_[i] = d;
        }
        const auto range = inner.Range();
        start_           = range.x;
        inverse_         = paired_ ? 1. / (inner.Knots()[3] - range.x) : 1. / (range.y - range.x);
        quadratic_       = count >= 3;
        middle_          = paired_ ? inner.Knots()[3] : range.y;
        if (paired_ && middle_ - range.x != range.y - middle_) {
            return false;
        }
        return std::isfinite(inverse_);
    }

    /**
     * @brief Evaluates local moments with the same rational quotient rule as Surface::Jet.
     * @param v Coordinate along the column.
     * @param orientation Signed normal orientation in outer then inner order.
     * @param sample Output densities.
     * @return True when the projective divisor is nonzero.
     */
    bool Evaluate(double v, double orientation, Values& sample) const noexcept {
        const bool   upper       = paired_ && v > middle_;
        const auto*  positions   = points_.data() + (upper ? 2 : 0);
        const auto*  derivatives = tangents_.data() + (upper ? 2 : 0);
        const double t = (v - (upper ? middle_ : start_)) * inverse_, s = 1. - t;
        auto         p = s * positions[0] + t * positions[1];
        auto         u = s * derivatives[0] + t * derivatives[1];
        auto         d = positions[1] - positions[0];
        if (quadratic_) {
            const auto q = s * positions[1] + t * positions[2];
            d            = 2. * (q - p);
            p            = s * p + t * q;
            u            = s * u + t * (s * derivatives[1] + t * derivatives[2]);
        }
        if (!(p.w > 1e-300 && std::isfinite(p.w))) {
            return false;
        }
        const auto inv      = 1. / p.w;
        const auto position = Point(p) * inv;
        const auto du       = (Point(u) - position * u.w) * inv;
        const auto dv       = (Point(d) - position * d.w) * (inverse_ * inv);
        const auto n        = orientation * glm::cross(du, dv);
        sample              = Flux(position, n, glm::length(n));
        return true;
    }

    /**
     * @brief Recognizes an affine ruling with parallel same-sense endpoint normals.
     * @return True if the area density is linear and all moment densities are polynomial.
     */
    bool Polynomial() const noexcept {
        if (quadratic_ || points_[0].w != points_[1].w || tangents_[0].w != tangents_[1].w ||
            !(points_[0].w > 1e-300)) {
            return false;
        }
        const auto v      = Point(points_[1] - points_[0]);
        const auto normal = [&](unsigned i) {
            const auto u =
                Point(tangents_[i]) - Point(points_[i]) * (tangents_[i].w / points_[i].w);
            return glm::cross(u, v);
        };
        const auto   a = normal(0), b = normal(1);
        const double dot = glm::dot(a, b);
        return dot > 0. && std::isfinite(dot) && glm::length(glm::cross(a, b)) <= 1e-12 * dot;
    }

private:

    /**
     * @brief Homogeneous controls and their derivatives with respect to the outer parameter.
     */
    std::array<glm::dvec4, 5> points_, tangents_;

    /**
     * @brief Affine native-to-unit parameter transformation and degree selection.
     */
    double start_, middle_, inverse_;
    bool   quadratic_, paired_;
};

/**
 * @brief Integrates a ruled strip exactly across its width with three Gauss points.
 * @param first First rail and its derivative with respect to the shared parameter.
 * @param last Second rail and its derivative.
 * @param orientation Positive or negative edge direction around this face.
 * @param normal Optional plane normal for signed face area. Null for gap closure.
 * @param result Moment densities along the rail.
 */
void Column(
    const std::array<Point, 2>& first,
    const std::array<Point, 2>& last,
    double                      orientation,
    const Point*                normal,
    Values&                     result) noexcept {
    constexpr double kOffsets[] = {.11270166537925831148, .5, .88729833462074168852};
    constexpr double kWeights[] = {5. / 18., 4. / 9., 5. / 18.};
    const auto       width      = last[0] - first[0];
    for (unsigned j = 0; j < 3; ++j) {
        const auto   w       = kOffsets[j];
        const auto   p       = first[0] + w * width;
        const auto   tangent = first[1] + w * (last[1] - first[1]);
        const auto   n       = orientation * glm::cross(tangent, width);
        const double area    = normal ? glm::dot(*normal, n) : 0.;
        Accumulate(result, Flux(p, normal ? area * (*normal) : n, area), kWeights[j]);
    }
}

/**
 * @brief Propagates a roundoff estimate to the first and second moments.
 * @param area Absolute noise in surface area.
 * @param volume Absolute noise in volume.
 * @param arm Local moment arm in model units.
 * @return Error floors in the order of the quadrature components.
 */
Values MomentNoise(double area, double volume, double arm) noexcept {
    const double first = volume * arm, second = first * arm;
    return {area, volume, first, first, first, second, second, second, second, second, second};
}

/**
 * @brief Integrates angular flux exactly through the fourth Fourier harmonic.
 * @details Position and normal are affine in cosine and sine. Even second
 * moments therefore have order at most four. Nine equally spaced directions
 * determine the integral from the middle longitude to either curved boundary.
 * @param wall Oriented rotation frame at the base.
 * @param r Radius of the current parallel.
 * @param uv End of the directed arc at a fixed axial height.
 * @param origin Common moment reference.
 * @param tangent Radial and axial derivatives per meridian parameter.
 * @param rate Signed rate of that parameter along the oriented rail.
 * @param orientation Sign of the outward support normal.
 * @param values Accumulator for one edge parameter.
 */
void ArcFlux(
    const AxialForm& wall,
    double           r,
    glm::dvec2       uv,
    const Point&     origin,
    glm::dvec2       tangent,
    double           rate,
    double           orientation,
    Values&          values) noexcept {
    constexpr double   kPi        = std::numbers::pi;
    constexpr unsigned kCount     = 9;
    static const auto  directions = [] {
        std::array<glm::dvec2, kCount> table;
        for (unsigned j = 0; j < kCount; ++j) {
            const auto phase = (2. * kPi / kCount) * j;
            table[j]         = {std::cos(phase), std::sin(phase)};
        }
        return table;
    }();
    const auto                delta  = uv.x - kPi;
    const auto                center = (wall.origin_ - origin) + uv.y * wall.z_;
    const auto                y      = glm::cross(wall.z_, wall.x_);
    std::array<glm::dvec2, 4> primitive;
    const auto                c = std::cos(delta), s = std::sin(delta);
    double                    x = c, v = s;
    for (unsigned i = 0; i < 4; ++i) {
        primitive[i]    = (2. / (i + 1)) * glm::dvec2{v, 1. - x};
        const auto next = c * x - s * v;
        v               = s * x + c * v;
        x               = next;
    }
    const auto area = orientation * r * glm::length(tangent);
    for (unsigned j = 0; j < kCount; ++j) {
        double weight = delta;
        for (unsigned i = 0; i < 4; ++i) {
            weight += glm::dot(primitive[i], directions[((i + 1) * j) % kCount]);
        }
        const auto radial = -directions[j].x * wall.x_ - directions[j].y * y;
        const auto normal = r * (tangent.y * radial - tangent.x * wall.z_);
        Accumulate(values, Flux(center + r * radial, normal, area), rate * weight / kCount);
    }
}

/**
 * @brief Integrates the native fitted band between two nonconstant longitudes.
 * @details Use the two rail integrals of the angular primitive. The meridian
 * derivative stays finite even at the horizontal tangent of the small rim.
 * Split the quadrature at every spatial knot and every cubic join.
 * @param shell Closed candidate.
 * @param face Trimmed support.
 * @param band Oriented chart and fitted rails.
 * @param origin Shared moment reference.
 * @param total Receives the surface contribution and closure strips.
 * @param work Remaining global quadrature budget.
 * @return True for a finite positive surface contribution.
 */
bool BandMass(
    const Boundary& shell,
    unsigned        face,
    const TrimBand& band,
    const Point&    origin,
    Values&         total,
    std::size_t&    work) {
    const auto& g     = *shell.geometry_;
    const auto& frame = band.frame_;
    AxialForm   wall;
    wall.origin_   = frame.origin_;
    wall.x_        = frame.du_;
    wall.z_        = glm::cross(frame.du_, frame.dv_);
    const auto arm = glm::length(frame.origin_ - origin) + band.radius_ + 2. * std::abs(band.rise_);
    for (unsigned side = 0; side < 4; ++side) {
        const auto  id     = band.uses_[side];
        const auto  edge   = shell.uses_[id].edge_;
        const auto& curve  = *g.curves_[edge];
        const auto  sign   = shell.edges_[edge].x == id ? 1. : -1.;
        const auto  sample = [&](double t, Values& out) {
            const auto jet = curve.Jet(t, 1);
            if (!jet) {
                return false;
            }
            const auto p = (*jet)[0], d = (*jet)[1];
            if (side < 2) {
                const auto center = wall.origin_ + double(side) * band.rise_ * wall.z_;
                const auto delta  = p - center;
                const auto radial = delta - glm::dot(delta, wall.z_) * wall.z_;
                const auto ratio =
                    (band.radius_ + (side ? 0. : std::abs(band.rise_))) / glm::length(radial);
                const auto tangent = glm::normalize(glm::cross(wall.z_, radial));
                Column(
                    {p - origin, d},
                    {(center - origin) + ratio * radial, ratio * glm::dot(d, tangent) * tangent},
                    sign,
                    nullptr,
                    out);
                return true;
            }
            const auto& fit = *band.rails_[side - 2];
            const auto  uv = fit.Point(t), speed = fit.Derivative(t);
            if (!uv || !speed) {
                return false;
            }
            const auto q = g.surfaces_[face].Jet(uv->x, uv->y, 1);
            if (!q) {
                return false;
            }
            const auto delta  = q->point_ - wall.origin_;
            const auto z      = glm::dot(delta, wall.z_);
            const auto radial = delta - z * wall.z_;
            const auto r      = glm::length(radial);
            const auto angle  = std::atan2(glm::dot(delta, frame.dv_), glm::dot(delta, frame.du_));
            const glm::dvec2 tangent{glm::dot(q->dv_, radial) / r, glm::dot(q->dv_, wall.z_)};
            ArcFlux(
                wall,
                r,
                {angle, z},
                origin,
                tangent,
                sign * speed->y,
                g.reversed_[face] ? -1. : 1.,
                out);
            Column(
                {p - origin, d},
                {q->point_ - origin, q->du_ * speed->x + q->dv_ * speed->y},
                sign,
                nullptr,
                out);
            return true;
        };
        const auto range = curve.Space().Range();
        const auto loss  = 512. * std::numeric_limits<double>::epsilon() * arm *
                          (arm + glm::length(origin)) / (range.y - range.x);
        const auto noise = MomentNoise(loss, loss * arm, arm);
        if (side < 2) {
            if (!Spans(curve.Space(), sample, total, work, noise)) {
                return false;
            }
            continue;
        }
        const auto knots = curve.Space().Knots();
        const auto count = (band.rails_[side - 2]->Controls().size() - 1) / 3;
        auto       k     = curve.Space().Degree() + 1;
        double     a     = range.x;
        for (std::size_t i = 1; i <= count; ++i) {
            const auto b = std::lerp(range.x, range.y, double(i) / count);
            while (k < curve.Space().Count() && knots[k] < b) {
                if (knots[k] > a && !Integrate(a, knots[k], sample, total, work, noise)) {
                    return false;
                }
                a = knots[k++];
            }
            if (!Integrate(a, b, sample, total, work, noise)) {
                return false;
            }
            a = b;
        }
    }
    return total[0] > 0.;
}

/**
 * @brief Applies Green's theorem on a periodic chart with two varying longitudes.
 * @details Integrate directly in the native spline parameter. The two oriented
 * rails cancel the common meridian. Narrow ruled strips join the projected
 * boundaries to the spatial curves without adding fictitious surface area.
 * @param shell Complete wall with certified rails and circular ends.
 * @param face Index of the periodic support.
 * @param wall Native placement and dimensions.
 * @param origin Common moment reference.
 * @param total Face contribution to area, volume and moments.
 * @param work Remaining quadrature budget.
 * @return True for converged integrals with strictly positive surface area.
 */
bool WallMass(
    const Boundary&  shell,
    unsigned         face,
    const AxialForm& wall,
    const Point&     origin,
    Values&          total,
    std::size_t&     work) {
    const auto& g     = *shell.geometry_;
    const auto& loop  = shell.loops_[shell.faces_[face].first_];
    const auto  slope = (wall.end_radius_ - wall.radius_) / wall.height_;
    const auto  arm   = glm::length(wall.origin_ - origin) + wall.height_ +
                     std::max(wall.radius_, wall.end_radius_);
    for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
        const auto  edge   = shell.uses_[id].edge_;
        const auto& curve  = *g.curves_[edge];
        const auto  side   = g.sides_[id];
        const auto  sign   = shell.edges_[edge].x == id ? 1. : -1.;
        const auto  sample = [&](double t, Values& out) {
            const auto jet = curve.Jet(t, 1);
            if (!jet) {
                return false;
            }
            const auto p = (*jet)[0], d = (*jet)[1];
            const auto uv    = WallUV(wall, p, side);
            const auto speed = side < 2 ? 0. : glm::dot(d, wall.z_);
            if (side >= 2) {
                ArcFlux(
                    wall,
                    wall.radius_ + uv.y * slope,
                    uv,
                    origin,
                    {slope, 1.},
                    sign * speed,
                    g.reversed_[face] ? -1. : 1.,
                    out);
            }
            const auto delta  = p - wall.origin_;
            const auto radius = glm::length(glm::cross(wall.z_, delta));
            if (!(radius > 0.)) {
                return false;
            }
            const auto radial  = (delta - glm::dot(delta, wall.z_) * wall.z_) / radius;
            const auto tangent = glm::cross(wall.z_, radial);
            const auto r       = wall.radius_ + slope * uv.y;
            const auto q       = (wall.origin_ - origin) + uv.y * wall.z_ + r * radial;
            const auto dq =
                speed * (wall.z_ + slope * radial) + (r / radius) * glm::dot(d, tangent) * tangent;
            Column({p - origin, d}, {q, dq}, sign, nullptr, out);
            return true;
        };
        const auto range = curve.Space().Range();
        const auto loss  = 256. * std::numeric_limits<double>::epsilon() * arm *
                          (arm + glm::length(origin)) / (range.y - range.x);
        if (!Spans(curve.Space(), sample, total, work, MomentNoise(loss, loss * arm, arm))) {
            return false;
        }
    }
    return total[0] > 0.;
}

/**
 * @brief Integrates a planar face by oriented fans from its first boundary vertex.
 * @param shell Exact closed shell.
 * @param face Face index.
 * @param origin Common moment reference.
 * @param total Combined properties.
 * @param work Shared evaluation budget.
 * @return True when the outer loop exceeds the signed hole area.
 */
bool PlaneMass(
    const Boundary& shell,
    unsigned        face,
    const Point&    origin,
    Values&         total,
    std::size_t&    work) {
    const auto&                g      = *shell.geometry_;
    const auto&                f      = shell.faces_[face];
    const auto                 normal = glm::cross(f.plane_.du_, f.plane_.dv_);
    const auto                 vertex = shell.uses_[shell.loops_[f.first_].first_].vertex_;
    const std::array<Point, 2> center{shell.vertices_[vertex] - origin, Point{}};
    Values                     sum{};
    for (auto l = f.first_; l < f.first_ + f.size_; ++l) {
        const auto&  ring  = shell.loops_[l];
        const double start = sum[0];
        for (unsigned j = 0; j < ring.size_; ++j) {
            const auto  id       = ring.first_ + j;
            const auto& use      = shell.uses_[id];
            const auto& curve    = g.curves_[use.edge_];
            const auto  triangle = [&](const Point& a, const Point& b) {
                const auto area = .5 * glm::cross(a - center[0], b - center[0]);
                /*
                 * The axial field of a second volume moment is cubic. This
                 * symmetric four-point rule integrates it exactly on a flat
                 * triangle, including signed contributions from inner rings.
                 */
                const auto triple = a + b + center[0];
                const auto weight = glm::dot(normal, area);
                Accumulate(sum, Flux(triple / 3., area, weight), -27. / 48.);
                for (const auto corner : {a, b, center[0]}) {
                    Accumulate(sum, Flux(.2 * triple + .4 * corner, area, weight), 25. / 48.);
                }
            };
            const auto a = shell.vertices_[use.vertex_] - origin;
            const auto b = shell.vertices_[shell.uses_[use.next_].vertex_] - origin;
            if (!curve) {
                triangle(a, b);
                continue;
            }
            const double direction = shell.edges_[use.edge_].x == id ? 1. : -1.;
            if (!g.bands_.empty()) {
                // Close the planar fan through the actual topology vertices
                // when its two trimmed arc endpoints disagree slightly.
                const auto poles = curve->Controls();
                const auto p = poles.front(), q = poles.back();
                const auto x = Point(p) / p.w - origin, y = Point(q) / q.w - origin;
                triangle(a, direction > 0. ? x : y);
                triangle(direction > 0. ? y : x, b);
            }
            const auto fan = [&](double t, Values& value) {
                const auto jet = curve->Jet(t, 1);
                if (!jet) {
                    return false;
                }
                Column({(*jet)[0] - origin, (*jet)[1]}, center, direction, &normal, value);
                return true;
            };
            const auto extents = curve->Space().Range();
            const auto arm     = std::max(
                {glm::length(center[0]),
                     glm::length(shell.vertices_[use.vertex_] - origin),
                     glm::length(shell.vertices_[shell.uses_[use.next_].vertex_] - origin)});
            const auto noise = [&](double radius) {
                const auto loss = 128. * std::numeric_limits<double>::epsilon() *
                                  (glm::length(origin) + radius) * radius / (extents.y - extents.x);
                return MomentNoise(loss, loss * radius, radius);
            };
            const auto before = sum;
            if (!Spans(curve->Space(), fan, sum, work, noise(arm))) {
                // A major arc can leave the ball through the two endpoints.
                // With positive weights the rational basis is a convex
                // combination of the Cartesian poles. Their furthest distance
                // bounds the whole fan, including its interior parameter spans.
                double radius = arm;
                for (auto p : curve->Controls()) {
                    if (!(p.w > 0.)) {
                        return false;
                    }
                    const auto distance = glm::length(Point(p) / p.w - origin);
                    if (!std::isfinite(distance)) {
                        return false;
                    }
                    radius = std::max(radius, distance);
                }
                // Discard any completed spans and keep the original work cap.
                sum                   = before;
                const auto outerNoise = noise(radius);
                if (!(radius > arm) ||
                    !std::ranges::all_of(outerNoise, [](double v) { return std::isfinite(v); }) ||
                    !Spans(curve->Space(), fan, sum, work, outerNoise)) {
                    return false;
                }
            }
        }
        if (!(l == f.first_ ? sum[0] > start : sum[0] < start)) {
            return false;
        }
    }
    Accumulate(total, sum);
    return sum[0] > 0.;
}

/**
 * @brief Closes a curved support to one spatial edge without inflating its area.
 * @param shell Checked topology.
 * @param index Directed use.
 * @param net Support parameters.
 * @param origin Common reference point.
 * @param total Solid integrals.
 * @param work Remaining evaluations.
 * @return True for a finite strip over all correspondence and curve breaks.
 */
bool CloseTrim(
    const Boundary& shell,
    unsigned        index,
    const Tensor&   net,
    const Point&    origin,
    Values&         total,
    std::size_t&    work) {
    const auto&  g           = *shell.geometry_;
    const auto&  use         = shell.uses_[index];
    const auto&  curve       = g.curves_[use.edge_];
    const auto   pair        = shell.edges_[use.edge_];
    const double orientation = pair.x == index ? 1. : -1.;
    const auto&  map         = g.maps_[index];
    const auto   side        = g.sides_[index];
    const auto&  support     = g.surfaces_[shell.loops_[use.loop_].face_];
    const auto   a           = shell.vertices_[shell.uses_[pair.x].vertex_] - origin;
    const auto   b           = shell.vertices_[shell.uses_[pair.y].vertex_] - origin;

    /*
     * A vertical strip in a coordinate plane has identically zero axial flux.
     * Test the complete control polygons, including weights, without a tolerance.
     */
    const auto ends = g.transverse_[index];
    const auto iso =
        ends.x == ends.y ? support.IsoCurveChecked(side < 2 ? 1 : 0, ends.x) : std::nullopt;
    if (curve && iso) {
        for (int axis = 0; axis < 2; ++axis) {
            const auto value = shell.vertices_[shell.uses_[pair.x].vertex_][axis];
            const auto fixed = [&](const auto& p) { return p[axis] == value * p.w; };
            if (std::ranges::all_of(curve->Controls(), fixed) &&
                std::ranges::all_of(iso->Controls(), fixed)) {
                return true;
            }
        }
    }

    /*
     * The knot union prevents integrating across a kink of the piecewise-linear
     * correspondence. Every nonempty interval lifts into one smooth tensor span.
     */
    std::vector<double> knots;
    const auto&         basis = net.basis_[side < 2 ? 0 : 1];
    knots.reserve(map.nodes_.size() + basis.Count() + (curve ? curve->Space().Count() : 0));
    for (const auto node : map.nodes_) {
        knots.push_back(node.x);
    }
    if (curve) {
        const auto k = curve->Space().Knots();
        knots.insert(
            knots.end(),
            k.begin() + curve->Space().Degree() + 1,
            k.begin() + curve->Space().Count());
    }
    if (map.nodes_.size() == 2) {
        for (auto i = basis.Degree() + 1; i < basis.Count(); ++i) {
            const auto t = map.Inverse(basis.Knots()[i]);
            if (!t) {
                return false;
            }
            knots.push_back(*t);
        }
    }
    std::sort(knots.begin(), knots.end());
    for (std::size_t i = 1; i < knots.size(); ++i) {
        const auto l = knots[i - 1], r = knots[i];
        if (r == l) {
            continue;
        }
        const auto from = map.Value(l), to = map.Value(r);
        if (!from || !to) {
            return false;
        }
        const auto speed = (*to - *from) / (r - l);
        const auto strip = [&](double t, Values& out) {
            const auto           s = *from + (t - l) * speed;
            std::array<Point, 2> lifted;
            if (iso) {
                const auto jet = iso->Jet(s, 1);
                if (!jet) {
                    return false;
                }
                lifted = {(*jet)[0] - origin, speed * (*jet)[1]};
            } else {
                auto       uv        = SideUV(net, side, s);
                const auto range     = basis.Range();
                uv[side < 2 ? 1 : 0] = Transverse(range, ends, s);
                const auto rate      = (ends.y - ends.x) / (range.y - range.x);
                const auto jet       = support.Jet(uv.x, uv.y, 1);
                if (!jet) {
                    return false;
                }
                lifted = {
                    jet->point_ - origin,
                    speed * (side < 2 ? jet->du_ + rate * jet->dv_ : jet->dv_ + rate * jet->du_)};
            }
            std::array<Point, 2> spatial;
            if (curve) {
                const auto c = curve->Jet(t, 1);
                if (!c) {
                    return false;
                }
                spatial = {(*c)[0] - origin, (*c)[1]};
            } else {
                spatial = {a + t * (b - a), b - a};
            }
            Column(spatial, lifted, orientation, nullptr, out);
            return true;
        };
        /*
         * Subtracting rails loses digits on the scale of each world coordinate.
         * Estimate that roundoff in the flux and moments, never in the surface area.
         */
        const auto arm  = std::max(glm::length(a), glm::length(b));
        const auto rate = glm::length(b - a) / (map.nodes_.back().x - map.nodes_.front().x);
        const auto loss = 128. * std::numeric_limits<double>::epsilon() *
                          (glm::length(origin) + arm) * rate * arm;
        const auto noise = MomentNoise(0., loss, arm);
        if (!Integrate(l, r, strip, total, work, noise)) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Integrates a spatial spline's speed over each active knot span.
 * @param curve Bounded native curve.
 * @return Arc length or zero when integration failed.
 */
double CurveLength(const Curve& curve) {
    Values      total{};
    std::size_t work  = 1u << 20;
    const auto  speed = [&](double t, Values& value) {
        const auto jet = curve.Jet(t, 1);
        if (!jet) {
            return false;
        }
        value[0] = glm::length((*jet)[1]);
        return true;
    };
    return Spans(curve.Space(), speed, total, work) ? total[0] : 0.;
}

/**
 * @brief Measures exact native charts plus the ruled closures on their shared boundaries.
 * @param data Complete oriented solid awaiting final validation.
 * @return True for a finite positive volume, surface area and centroid.
 */
bool MeasurePatches(BodyData& data) {
    const auto& shell    = data.shell_;
    const auto& g        = *shell.geometry_;
    auto        origin   = shell.vertices_.front();
    double      estimate = 0., epsilon = 0.;
    /*
     * A projected mitre is measured on its two original UV loops. Moving the
     * origin with the edited first vertex would change their combined Z flux.
     * Use the stock bounds for a stable, translation-local frame on every face.
     */
    const auto mitre = [&](const auto& edge) {
        return g.sides_[edge.x] == kProfileArc && g.sides_[edge.y] == kProfileArc;
    };
    if (std::ranges::any_of(g.surfaces_, VariableChart::Find) ||
        std::ranges::any_of(shell.edges_, mitre)) {
        auto hi = origin;
        for (auto p : shell.vertices_) {
            origin = glm::min(origin, p);
            hi     = glm::max(hi, p);
        }
        const auto   extent = hi - origin;
        const double side   = std::max({extent.x, extent.y, extent.z});
        estimate            = side * side / 100.;
        epsilon             = std::max(
            1.e-11 * glm::length(extent), 2.e-14 * std::max(glm::length(origin), glm::length(hi)));
    }
    Values      total{};
    std::size_t work = 8u << 20;
    auto        mass = std::make_unique<PatchMass>();
    mass->areas_.reserve(shell.faces_.size());
    for (unsigned i = 0; i < shell.faces_.size(); ++i) {
        Values      part{};
        const auto& surface = g.surfaces_[i];
        const auto* net     = std::get_if<Tensor>(surface.Form());
        if (const auto* band = g.Band(i)) {
            if (!BandMass(shell, i, *band, origin, part, work)) {
                return false;
            }
            mass->areas_.push_back(part[0]);
            Accumulate(total, part);
            continue;
        }
        const auto* projected = VariableChart::Find(surface);
        if (projected) {
            const auto value = ProjectedBand(shell, i, origin, *projected, estimate);
            if (!value) {
                return false;
            }
            part = Contribution(*value);
        } else if (!net) {
            const auto* wall = std::get_if<AxialForm>(surface.Form());
            const auto  shared =
                wall && epsilon > 0. ? FilletChart::SharedUse(shell, i, epsilon) : std::nullopt;
            if (shared) {
                const auto chart = FilletChart::Create(shell, *shared);
                if (!chart) {
                    return false;
                }
                const auto value = FaceIntegrals::Compute(
                    chart->support_, chart->boundary_, chart->minimum_v_, estimate, origin);
                if (!value) {
                    return false;
                }
                part = Contribution(*value);
            } else if (!(wall ? WallMass(shell, i, *wall, origin, part, work)
                              : PlaneMass(shell, i, origin, part, work))) {
                return false;
            }
        }
        if (!net || projected) {
            mass->areas_.push_back(part[0]);
            Accumulate(total, part);
            continue;
        }
        const auto&             loop  = shell.loops_[shell.faces_[i].first_];
        const auto&             basis = net->basis_;
        unsigned                outer = basis[0].Count() <= 3 && basis[1].Count() > 3 ? 1 : 0;
        std::optional<unsigned> trim;
        for (unsigned j = 0; j < loop.size_; ++j) {
            const auto id    = loop.first_ + j;
            const auto side  = g.sides_[id];
            const auto fixed = side < 2 ? 1 : 0;
            const auto value = basis[fixed].Range()[side % 2];
            if (g.transverse_[id] != glm::dvec2(value)) {
                if (trim) {
                    return false;
                }
                trim  = id;
                outer = 1 - fixed;
            }
        }
        const double orientation = g.reversed_[i] ? -1. : 1.;

        /*
         * A signed moment can cancel even on an ordinary bicubic patch,
         * for example at the midplane of a variable-radius round. Bound
         * roundoff with the local control hull, preserving the area test.
         */
        double arm = 0.;
        if (const auto* cylinder = surface.CylinderSupport()) {
            arm = glm::length(cylinder->origin_ - origin) + cylinder->height_ + cylinder->radius_;
        } else {
            for (const auto p : net->controls_) {
                arm = std::max(arm, glm::length(Point(p) / p.w - origin));
            }
        }
        const auto span = basis[outer].Range(), cross = basis[1 - outer].Range();
        const auto loss =
            32. * std::numeric_limits<double>::epsilon() * arm * arm / (span.y - span.x);
        const auto outerNoise = MomentNoise(0., loss * arm, arm);
        const auto innerNoise = MomentNoise(0., loss * arm / (cross.y - cross.x), arm);
        // Each quadrature column uses the same U basis and visits V spans consecutively.
        // Keep the evaluator local so neither the reduction order nor the shared surface changes.
        TensorEvaluator evaluator(*net);
        const auto      column = [&](double u, Values& values) {
            MassLine   line;
            const bool prepared = line.Prepare(*net, outer, u, origin, bool(g.ball_));
            std::array<std::array<double, 17>, 3> rows;
            std::size_t                           span = 0;
            if (!prepared && !outer) {
                span = basis[0].Span(u);
                if (!FillShortRows<false, false>(basis[0], span, u, rows)) {
                    return false;
                }
            }
            const auto density = [&](double v, Values& sample) {
                if (prepared) {
                    return line.Evaluate(v, outer ? -orientation : orientation, sample);
                }
                const auto jet =
                    outer ? evaluator.Evaluate(v, u, false) : evaluator.Column(span, rows, v);
                if (!jet) {
                    return false;
                }
                const auto n = orientation * glm::cross(jet->du_, jet->dv_);
                sample       = Flux(jet->point_ - origin, n, glm::length(n));
                return true;
            };
            auto range = basis[1 - outer].Range();
            if (trim) {
                range[g.sides_[*trim] % 2] =
                    Transverse(basis[outer].Range(), g.transverse_[*trim], u);
            }
            if (!(range.x < range.y)) {
                return false;
            }

            /*
             * Along an affine generator the normal is affine. Parallel endpoint
             * normals make its length linear. The second moments have degree
             * at most four, integrated exactly by the three Gauss nodes.
             */
            if (prepared && line.Polynomial() && work >= 3) {
                work -= 3;
                const double     half = .5 * (range.y - range.x), mid = range.x + half;
                constexpr double kNode = 0.77459666924148337704;
                for (int j = -1; j <= 1; ++j) {
                    Values sample{};
                    if (!density(mid + j * kNode * half, sample)) {
                        return false;
                    }
                    Accumulate(values, sample, half * (j ? 5. / 9. : 8. / 9.));
                }
                return true;
            }
            return Spans(basis[1 - outer], density, values, work, innerNoise, range);
        };
        if (!Spans(basis[outer], column, part, work, outerNoise)) {
            return false;
        }
        for (unsigned j = 0; j < loop.size_; ++j) {
            const auto use = loop.first_ + j;
            if (g.maps_[use].gap_ > 1e-10 && !CloseTrim(shell, use, *net, origin, part, work)) {
                return false;
            }
        }
        if (!(part[0] > 0. && std::isfinite(part[0]))) {
            return false;
        }
        mass->areas_.push_back(part[0]);
        Accumulate(total, part);
    }
    if (!(total[0] > 0. && total[1] > 0. && std::isfinite(total[0]) && std::isfinite(total[1]))) {
        return false;
    }
    data.area_   = total[0];
    data.volume_ = total[1];

    /*
     * Subtract the parallel-axis term before translating the centroid back to
     * the world. Large placement coordinates never enter the squared moments.
     */
    const auto center = Point{total[2], total[3], total[4]} / total[1];
    for (int i = 0; i < 3; ++i) {
        const auto j = (i + 1) % 3, k = (i + 2) % 3;
        mass->squares_[i]  = std::fma(-center[i], total[2 + i], total[5 + i]);
        mass->products_[i] = std::fma(-center[j], total[2 + k], total[8 + i]);
        if (!std::isfinite(mass->squares_[i]) || !std::isfinite(mass->products_[i])) {
            return false;
        }
    }
    data.patch_mass_ = std::move(mass);
    data.centroid_   = origin + center;
    return std::isfinite(glm::length(data.centroid_));
}
}

}
