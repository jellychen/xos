/**
 * @file ball.cc
 * @brief Builds a closed two-pole sphere from its original rational generator.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "solid/affine/map.h"
#include "solid/curve/arc-corner.h"
#include "solid/curve/recognition.h"
#include "solid/held/body-motion.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/topo/ball-form.h"
#include "solid/topo/patch-shell.h"

#include <array>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid {
namespace {
using Point    = glm::dvec3;
using Weighted = glm::dvec4;

/**
 * @brief Full quadratic knot sequences of the sweep and meridian.
 */
constexpr std::array kSweep    = {0., 0., 0., .25, .25, .5, .5, .75, .75, 1., 1., 1.};
constexpr std::array kMeridian = {0., 0., 0., .5, .5, 1., 1., 1.};

/**
 * @brief Constructs consecutive quadratic quarter arcs from their endpoint tangents.
 * @param center Circle center.
 * @param x First radial axis.
 * @param y Second radial axis.
 * @param radius Circle radius.
 * @param start Starting angle in degrees.
 * @return Homogeneous points including both ends.
 */
template <unsigned Segments>
std::array<Weighted, 2 * Segments + 1>
Arc(Point center, Point x, Point y, double radius, double start) noexcept {
    /*
     * Each circle constructor normalizes the two supplied axes independently.
     * Advance the angle by a quarter turn even when crossing zero degrees.
     */
    x *= 1. / glm::length(x);
    y *= 1. / glm::length(y);
    constexpr double                       kStep  = std::numbers::pi * 90. / 180.;
    const double                           weight = std::cos(.5 * kStep);
    double                                 angle  = std::numbers::pi * start / 180.;
    std::array<Weighted, 2 * Segments + 1> result;
    Point                                  previous{}, tangent{};
    for (unsigned i = 0; i <= Segments; ++i) {
        const double c = std::cos(angle), s = std::sin(angle);
        const Point  end       = center + (radius * c) * x + (radius * s) * y;
        const Point  direction = -s * x + c * y;
        if (i) {
            const auto corner = Detail::ArcCorner(previous, tangent, end, direction);
            result[2 * i - 1] = {corner * weight, weight};
        }
        result[2 * i] = {end, 1.};
        previous      = end;
        tangent       = direction;
        angle += kStep;
    }
    if constexpr (Segments == 4) {
        result.back() = result.front();
    }
    return result;
}

/**
 * @brief Applies the three rows of the native control point transformation.
 * @param place Affine placement in GLM column order.
 * @param point Cartesian model point.
 * @return Placed Cartesian point.
 */
Point Placed(const glm::dmat4& place, Point point) noexcept {
    return point.x * Point(place[0]) + point.y * Point(place[1]) + point.z * Point(place[2]) +
           Point(place[3]);
}

/**
 * @brief Computes a pole in the unplaced frame before any scaling.
 * @param form Generating sphere.
 * @param north Selects the last generator endpoint.
 * @return Transformed endpoint using the native vertex operation order.
 */
Point Pole(const Detail::BallForm& form, bool north) noexcept {
    constexpr double kStep  = std::numbers::pi * 90. / 180.;
    constexpr double kStart = std::numbers::pi * 270. / 180.;
    const double     angle  = north ? kStart + kStep + kStep : kStart;
    const Point      pole =
        form.center_ + Point(form.radius_ * std::cos(angle), 0., form.radius_ * std::sin(angle));
    return pole;
}

/**
 * @brief Records the edge and vertex data kept separately from the swept patch.
 */
struct BallChart {
    /**
     * @brief South and north vertices in model space.
     */
    std::array<Point, 2> poles_;
    /**
     * @brief Independent edge transformed without rebuilding the surface.
     */
    std::array<Weighted, 5> meridian_;
    /**
     * @brief Edge resolution from the last scale stage.
     */
    double zone_ = 1.e-5;
    /**
     * @brief Whether a reflected meridian exceeded the half-circle threshold.
     */
    bool revolution_ = false;
};

/**
 * @brief Sweeps the control polygon about the recovered axis.
 * @param origin Reference point on the axis.
 * @param axis Unit direction of revolution.
 * @param generator Weighted meridian.
 * @param net Destination with consecutive U controls.
 * @return False if a polar or interior row cannot be resolved.
 */
bool Sweep(
    Point                          origin,
    Point                          axis,
    const std::array<Weighted, 5>& generator,
    std::span<Weighted, 45>        net) noexcept {
    for (unsigned j = 0; j < 5; ++j) {
        /*
         * The generator uses reciprocal multiplication in GetCanonical. The
         * swept circle uses direct division in GetPolygon before reweighting.
         */
        const auto   h    = generator[j];
        const Point  p    = Point(h) * (1. / h.w);
        const double zero = 1.e-12 * (1. + std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}));
        const auto   center   = origin + glm::dot(p - origin, axis) * axis;
        const auto   radial   = p - center;
        const auto   distance = glm::length(radial);
        const bool   pole     = distance < zero;
        if (pole != (j == 0 || j == 4) || !std::isfinite(distance)) {
            return false;
        }
        std::array<Weighted, 9> sweep;
        if (!pole) {
            const auto x = radial / distance;
            auto       y = glm::cross(axis, x);
            y /= glm::length(y);
            sweep = Arc<4>(center, x, y, distance, 0.);
        }
        for (unsigned i = 0; i < 9; ++i) {
            const double w = h.w * (pole ? (i % 2 ? generator[1].w : 1.) : sweep[i].w);
            auto         q = (pole ? p : Point(sweep[i]) / sweep[i].w) * w;
            net[9 * j + i] = {q, w};
        }
    }

    return true;
}

/**
 * @brief Recovers the two reference circles of a reflected canonical ball.
 * @param net Reflected controls replaced by the reconstructed revolution.
 * @param revolution Whether the reference keeps the general revolution tag.
 * @return True if the meridian and first nonpolar latitude determine a regular surface.
 */
bool ReflectedSweep(std::span<Weighted, 45> net, bool& revolution) {
    const auto surface  = Surface::Nurbs(Tensor{
         {*Basis::Create(2, kSweep), *Basis::Create(2, kMeridian)},
        std::vector<Weighted>(net.begin(), net.end())
    });
    const auto meridian = surface.IsoCurveChecked(0, 0.);
    const auto latitude = surface.IsoCurveChecked(1, 1. / 6.);
    if (!meridian || !latitude) {
        return false;
    }
    const auto magnitude = [](Weighted h) {
        const auto p = glm::abs(Point(h) / h.w);
        return std::max({p.x, p.y, p.z});
    };
    const double tolerance = 100. * 1.e-12 * (1. + magnitude(net.front()) + magnitude(net.back()));
    double       angle, turn;
    const auto   arc    = Detail::CircleAtTolerance(*meridian, tolerance, angle);
    const auto   circle = Detail::CircleAtTolerance(*latitude, tolerance, turn);
    if (!arc || !circle || turn != 360.) {
        return false;
    }
    /*
     * SmSphere uses the common meridian center. If the measured sweep exceeds
     * the half-circle limit, SmSurfOfRevolution uses the latitude center.
     * Both retain the original generating curve.
     */
    revolution        = angle > 180. + 1.e-12;
    const auto origin = revolution ? circle->center_ : arc->center_;
    auto       axis   = circle->axis_;
    axis /= glm::length(axis);
    std::array<Weighted, 5> generator;
    std::ranges::copy(meridian->Controls(), generator.begin());
    return Sweep(origin, axis, generator, net);
}

/**
 * @brief Maps the vertices, edge and patch using the same sequence of frames.
 * @param form Generating sphere and placement.
 * @param chart Resulting poles, meridian, tolerance and recognition flag.
 * @param net Output homogeneous grid with contiguous U indices.
 * @return False for an unresolved placement or inconsistent seam.
 */
bool RevolveBall(const Detail::BallForm& form, BallChart& chart, std::span<Weighted, 45> net) {
    const auto motion = Detail::BodyMotion::Create(form.place_);
    chart.poles_      = {Pole(form, false), Pole(form, true)};
    if (!motion || !motion->Place(chart.poles_, chart.zone_)) {
        return false;
    }
    const Point axis(0., 0., 1.);
    const auto  generator = Arc<2>(form.center_, Point(1., 0., 0.), axis, form.radius_, 270.);
    if (!Sweep(form.center_, axis, generator, net)) {
        return false;
    }
    for (unsigned j = 0; j < 5; ++j) {
        chart.meridian_[j] = net[9 * j];
    }
    motion->MapControls(chart.meridian_);
    for (const auto& step : motion->Steps()) {
        step.MapControls(net);
        if (!step.mirror_) {
            continue;
        }
        const auto scale = step.scale_;
        const auto high  = std::max({scale.x, scale.y, scale.z});
        const auto low   = std::min({scale.x, scale.y, scale.z});
        if (high - low <= 1.e-12 * (1. + high) && !ReflectedSweep(net, chart.revolution_)) {
            return false;
        }
    }
    for (unsigned j = 0; j < 5; ++j) {
        const auto h = net[9 * j];
        const auto e = chart.meridian_[j];
        if (h != net[9 * j + 8] || h.w != e.w ||
            !(glm::distance(Point(h), Point(e)) <= chart.zone_ * h.w)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Bounds the smallest thickness using the inverse linear map.
 * @param form Requested sphere and placement.
 * @return True if both the source and placed geometry are numerically resolved.
 */
bool Regular(const Detail::BallForm& form) noexcept {
    const auto& m       = form.place_;
    const auto  inverse = Inverse(m);
    if (!inverse ||
        !(form.radius_ > 1.e-12 && std::isfinite(form.radius_) && Detail::Finite(form.center_))) {
        return false;
    }
    const auto       origin = Placed(m, form.center_);
    const glm::dmat3 linear(*inverse);
    const double     bound = std::sqrt(
        glm::dot(linear[0], linear[0]) + glm::dot(linear[1], linear[1]) +
        glm::dot(linear[2], linear[2]));
    return Detail::Finite(origin) && bound > 0. &&
           form.radius_ > 1.e-12 * (1. + glm::length(origin)) * bound;
}

/**
 * @brief Checks both uses of the only meridian, including the parameter maps.
 * @param shell Candidate ball boundary.
 * @param g Stored geometry tables.
 * @return True for opposite walks connecting the same two poles.
 */
bool Seam(const Boundary& shell, const TrimGeometry& g) noexcept {
    if (!g.ball_) {
        return false;
    }
    const unsigned reversed = glm::determinant(glm::dmat3(g.ball_->place_)) < 0.;
    if (shell.faces_.size() != 1 || shell.faces_[0].first_ != 0 || shell.faces_[0].size_ != 1 ||
        shell.loops_.size() != 1 || shell.loops_[0].face_ != 0 || shell.loops_[0].first_ != 0 ||
        shell.loops_[0].size_ != 2 || shell.edges_.size() != 1 ||
        shell.edges_[0] != glm::uvec2(1, 0) || shell.uses_.size() != 2 ||
        shell.vertices_.size() != 2 || shell.vertices_[0] == shell.vertices_[1] ||
        g.surfaces_.size() != 1 || g.reversed_.size() != 1 || g.reversed_[0] != reversed ||
        !g.bands_.empty() || g.curves_.size() != 1 || !g.curves_[0] || g.maps_.size() != 2 ||
        g.sides_.size() != 2 || g.transverse_.size() != 2 || g.gap_ != 0. || g.uncertainty_ != 0.) {
        return false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto  side = i ^ reversed;
        const auto& u    = shell.uses_[i];
        const auto& map  = g.maps_[i];
        if (u.vertex_ != 1 - i || u.edge_ != 0 || u.loop_ != 0 || u.next_ != 1 - i ||
            u.twin_ != 1 - i || u.uv_ != glm::dvec2(side, 1 - i) || g.sides_[i] != 2 + side ||
            g.transverse_[i] != glm::dvec2(side) || map.gap_ != 0. || map.nodes_.size() != 2 ||
            map.nodes_[0] != glm::dvec2(0.) || map.nodes_[1] != glm::dvec2(1.)) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Recovers the placed sphere when all three scale factors agree.
 * @return Analytic tag or no tag for an ellipsoid.
 */
std::optional<AxialForm> Detail::BallForm::Support() const noexcept {
    const Point  x(place_[0]), y(place_[1]), z(place_[2]);
    const double scale = glm::length(x);
    const double eps   = 8. * std::numeric_limits<double>::epsilon() * scale;
    if (revolution_ || std::abs(glm::length(y) - scale) > eps ||
        std::abs(glm::length(z) - scale) > eps || std::abs(glm::dot(x, y)) > eps * scale ||
        std::abs(glm::dot(y, z)) > eps * scale || std::abs(glm::dot(z, x)) > eps * scale) {
        return {};
    }
    return AxialForm{
        .kind_   = AxialKind::SPHERE,
        .radius_ = radius_ * scale,
        .origin_ = Placed(place_, center_),
        .x_      = x / scale,
        .z_      = z / scale};
}

/**
 * @brief Verifies the native singular shell without relaxing polygon or open-patch checks.
 * @param shell Candidate boundary.
 * @return True for a matching surface, meridian, two poles and opposite seam uses.
 */
bool Detail::BallForm::Closed(const Boundary& shell) const {
    if (!shell.geometry_ || shell.geometry_->ball_.get() != this ||
        !Seam(shell, *shell.geometry_)) {
        return false;
    }
    const auto& g = *shell.geometry_;
    BallChart   chart;
    if (g.tolerances_.size() != 1) {
        return false;
    }
    /*
     * Reconstruct the full patch. Merely testing endpoints or samples could
     * admit a folded interior with the same meridian and pole positions.
     */
    std::array<Weighted, 45> expected;
    const auto*              net  = g.surfaces_[0].ControlNet();
    const auto&              edge = *g.curves_[0];
    if (!net || net->basis_[0].Degree() != 2 || net->basis_[1].Degree() != 2 ||
        !std::ranges::equal(net->basis_[0].Knots(), kSweep) ||
        !std::ranges::equal(net->basis_[1].Knots(), kMeridian) || edge.Space() != net->basis_[1] ||
        edge.Controls().size() != 5 || !Regular(*this) || !RevolveBall(*this, chart, expected) ||
        g.tolerances_[0] != chart.zone_ || chart.revolution_ != revolution_ ||
        !std::ranges::equal(net->controls_, expected)) {
        return false;
    }
    return std::ranges::equal(edge.Controls(), chart.meridian_) &&
           std::ranges::equal(shell.vertices_, chart.poles_);
}

/**
 * @brief Creates a closed one-face sphere with one shared meridian and two poles.
 * @param center Center before placement, in model units.
 * @param radius Positive radius above the primitive tolerance.
 * @param place Finite nonsingular affine placement, including mirrors and shear.
 * @return Verified solid or a failure handle for invalid or unresolved geometry.
 */
Body Ball(const glm::dvec3& center, double radius, const glm::dmat4& place) {
    Detail::BallForm      form{center, radius, place};
    BallChart             chart;
    std::vector<Weighted> controls(45);
    if (!Regular(form) || !RevolveBall(form, chart, std::span<Weighted, 45>(controls))) {
        return Body(BodyStatus::INVALID_PROFILE);
    }
    form.revolution_    = chart.revolution_;
    auto        surface = Surface::Nurbs(Tensor{
               {*Basis::Create(2, kSweep), *Basis::Create(2, kMeridian)},
               std::move(controls)
    });
    const auto* net     = surface.ControlNet();
    if (!net) {
        return Body(BodyStatus::INVALID_PROFILE);
    }
    auto geometry   = std::make_shared<TrimGeometry>();
    geometry->ball_ = std::make_shared<const Detail::BallForm>(form);
    auto  data      = std::make_shared<Detail::BodyData>();
    auto& shell     = data->shell_;
    shell.vertices_.assign(chart.poles_.begin(), chart.poles_.end());
    const unsigned reversed = glm::determinant(glm::dmat3(place)) < 0.;
    shell.edges_            = {
        {1, 0}
    };
    shell.uses_ = {
        {1, 0, 0, 1, 1, {double(reversed), 1.}},
        {0, 0, 0, 0, 0,    {1. - reversed, 0.}}
    };
    shell.loops_ = {
        {0, 0, 2}
    };
    shell.faces_ = {
        {{}, 0, 1}
    };
    geometry->curves_.push_back(Curve::Create(net->basis_[1], chart.meridian_));
    geometry->surfaces_.push_back(std::move(surface));
    geometry->reversed_   = {static_cast<unsigned char>(reversed)};
    geometry->sides_      = {2, 3};
    geometry->transverse_ = {glm::dvec2(0.), glm::dvec2(1.)};
    if (reversed) {
        std::swap(geometry->sides_[0], geometry->sides_[1]);
        std::swap(geometry->transverse_[0], geometry->transverse_[1]);
    }
    geometry->tolerances_ = {chart.zone_};
    geometry->maps_.resize(2);
    for (auto& map : geometry->maps_) {
        map.nodes_ = {
            {0., 0.},
            {1., 1.}
        };
    }
    shell.geometry_ = std::move(geometry);
    /*
     * The newly generated patch already has the canonical interior. Validate
     * incidence and the two distinct ends here. Reconstructing all controls
     * is reserved for the public audit of an independently supplied copy.
     */
    if (!Seam(shell, *shell.geometry_) ||
        !(glm::length(shell.vertices_[1] - shell.vertices_[0]) > 0.)) {
        return Body(BodyStatus::TOPOLOGY);
    }
    if (const auto sphere = form.Support()) {
        const auto r        = sphere->radius_;
        data->centroid_     = sphere->origin_;
        data->area_         = 4. * std::numbers::pi * r * r;
        data->volume_       = data->area_ * r / 3.;
        const double moment = data->volume_ * r * r / 5.;
        if (!(moment > 0. && std::isfinite(moment))) {
            return Body(BodyStatus::PRECISION);
        }
        auto mass         = std::make_unique<Detail::PatchMass>();
        mass->areas_      = {data->area_};
        mass->squares_    = Point(moment);
        data->patch_mass_ = std::move(mass);
    } else if (!Detail::MeasurePatches(*data)) {
        return Body(BodyStatus::PRECISION);
    }
    return Body(std::move(data));
}

}
