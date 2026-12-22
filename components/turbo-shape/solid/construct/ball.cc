/**
 * @file ball.cc
 * @brief Builds a closed two-pole sphere from its original rational generator.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "solid/affine/map.h"
#include "solid/curve/arc-corner.h"
#include "solid/datum/tolerance.h"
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
 * @brief Resolves the scale factors and the right-handed axes used by the placement.
 * @param place Regular placement with orthogonal columns.
 * @param scale Output lengths applied before rotation.
 * @return Normalized placement with the original displacement.
 */
glm::dmat4 Frame(const glm::dmat4& place, Point& scale) noexcept {
    const Point a(place[0]), b(place[1]), c(place[2]);
    scale         = {glm::length(a), glm::length(b), glm::length(c)};
    const Point x = a / scale.x, y = b / scale.y;
    auto        z = glm::cross(x, y);
    z /= glm::length(z);
    return {Weighted(x, 0.), Weighted(y, 0.), Weighted(z, 0.), place[3]};
}

/**
 * @brief Transforms a vertex with displacement first, independently of surface reweighting.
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
    if (form.place_ == glm::dmat4(1.)) {
        return pole;
    }
    Point      scale;
    const auto frame = Frame(form.place_, scale);
    const auto q     = pole * scale;
    return Point(frame[3]) + q.x * Point(frame[0]) + q.y * Point(frame[1]) + q.z * Point(frame[2]);
}

/**
 * @brief Builds the five latitudes in the order used by the original revolution.
 * @param form Canonical sphere and optional placement.
 * @param net Output homogeneous grid with contiguous U indices.
 * @return False if a polar row or one of the three finite radii cannot be resolved.
 */
bool RevolveBall(const Detail::BallForm& form, std::span<Weighted, 45> net) noexcept {
    const Point axis(0., 0., 1.);
    const auto  generator = Arc<2>(form.center_, Point(1., 0., 0.), axis, form.radius_, 270.);
    const bool  moved     = form.place_ != glm::dmat4(1.);
    glm::dmat4  matrix(1.);
    if (moved) {
        Point scale;
        matrix = Frame(form.place_, scale);
        for (int k = 0; k < 3; ++k) {
            matrix[k] *= scale[k];
        }
    }
    for (unsigned j = 0; j < 5; ++j) {
        /*
         * The generator uses reciprocal multiplication in GetCanonical. The
         * swept circle uses direct division in GetPolygon before reweighting.
         */
        const auto   h    = generator[j];
        const Point  p    = Point(h) * (1. / h.w);
        const double zero = 1.e-12 * (1. + std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}));
        const auto   center   = form.center_ + glm::dot(p - form.center_, axis) * axis;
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
            if (moved) {
                q = Placed(matrix, q / w) * w;
            }
            net[9 * j + i] = {q, w};
        }
    }
    return true;
}

/**
 * @brief Checks the right-handed orthogonal placement branch of the native body transform.
 * @param form Requested sphere and placement.
 * @return True if both the source and placed geometry are numerically resolved.
 */
bool Regular(const Detail::BallForm& form) noexcept {
    const auto& m = form.place_;
    if (!(form.radius_ > 1.e-12 && std::isfinite(form.radius_) && Detail::Finite(form.center_)) ||
        !Inverse(m)) {
        return false;
    }
    const Point x(m[0]), y(m[1]), z(m[2]);
    const auto  normal = glm::cross(x, y);
    if (!(std::abs(glm::dot(x, y)) < 1.e-12 &&
          std::abs(glm::dot(x, y)) <= 1.e-12 * glm::length(x) * glm::length(y) &&
          glm::dot(normal, z) > 0. &&
          glm::length(glm::cross(normal, z)) <= 1.e-12 * glm::length(normal) * glm::length(z))) {
        return false;
    }
    const auto   origin = Placed(m, form.center_);
    const double scale  = std::min({glm::length(x), glm::length(y), glm::length(z)});
    return Detail::Finite(origin) && form.radius_ * scale > 1.e-12 * (1. + glm::length(origin));
}

/**
 * @brief Applies the native zone tolerance to the transformed two-vertex box.
 * @param form Source sphere.
 * @return Positive edge distance tolerance.
 */
double EdgeLimit(const Detail::BallForm& form) noexcept {
    if (form.place_ == glm::dmat4(1.)) {
        return 1.e-5;
    }
    return ZoneToleranceForSize(glm::length(Pole(form, true) - Pole(form, false)));
}

/**
 * @brief Checks both uses of the only meridian, including the parameter maps.
 * @param shell Candidate ball boundary.
 * @param g Stored geometry tables.
 * @return True for opposite walks connecting the same two poles.
 */
bool Seam(const Boundary& shell, const TrimGeometry& g) noexcept {
    if (shell.faces_.size() != 1 || shell.faces_[0].first_ != 0 || shell.faces_[0].size_ != 1 ||
        shell.loops_.size() != 1 || shell.loops_[0].face_ != 0 || shell.loops_[0].first_ != 0 ||
        shell.loops_[0].size_ != 2 || shell.edges_.size() != 1 ||
        shell.edges_[0] != glm::uvec2(1, 0) || shell.uses_.size() != 2 ||
        shell.vertices_.size() != 2 || shell.vertices_[0] == shell.vertices_[1] ||
        g.surfaces_.size() != 1 || g.reversed_.size() != 1 || g.reversed_[0] || !g.bands_.empty() ||
        g.curves_.size() != 1 || !g.curves_[0] || g.maps_.size() != 2 || g.sides_.size() != 2 ||
        g.transverse_.size() != 2 || g.gap_ != 0. || g.uncertainty_ != 0.) {
        return false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto& u   = shell.uses_[i];
        const auto& map = g.maps_[i];
        if (u.vertex_ != 1 - i || u.edge_ != 0 || u.loop_ != 0 || u.next_ != 1 - i ||
            u.twin_ != 1 - i || u.uv_ != glm::dvec2(i, 1 - i) || g.sides_[i] != 2 + i ||
            g.transverse_[i] != glm::dvec2(i) || map.gap_ != 0. || map.nodes_.size() != 2 ||
            map.nodes_[0] != glm::dvec2(0.) || map.nodes_[1] != glm::dvec2(1.)) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Creates the weighted biquadratic sphere with unit parameter domains.
 * @return Owned patch or invalid surface on an unresolved axis or pole.
 */
Surface Detail::BallForm::Patch() const {
    if (!Regular(*this)) {
        return {};
    }
    std::vector<Weighted> net(45);
    if (!RevolveBall(*this, std::span<Weighted, 45>(net))) {
        return {};
    }
    return Surface::Nurbs(Tensor{
        {*Basis::Create(2, kSweep), *Basis::Create(2, kMeridian)},
        std::move(net)
    });
}

/**
 * @brief Recovers the placed sphere when all three scale factors agree.
 * @return Analytic tag or no tag for an ellipsoid.
 */
std::optional<AxialForm> Detail::BallForm::Support() const noexcept {
    const Point  x(place_[0]), y(place_[1]), z(place_[2]);
    const double scale = glm::length(x);
    const double eps   = 8. * std::numeric_limits<double>::epsilon() * scale;
    if (std::abs(glm::length(y) - scale) > eps || std::abs(glm::length(z) - scale) > eps) {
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
    if (g.tolerances_.size() != 1 || g.tolerances_[0] != EdgeLimit(*this)) {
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
        edge.Controls().size() != 5 || !Regular(*this) || !RevolveBall(*this, expected) ||
        !std::ranges::equal(net->controls_, expected)) {
        return false;
    }
    for (unsigned j = 0; j < 5; ++j) {
        if (edge.Controls()[j] != expected[9 * j] || expected[9 * j] != expected[9 * j + 8]) {
            return false;
        }
    }
    return shell.vertices_[0] == Pole(*this, false) && shell.vertices_[1] == Pole(*this, true);
}

/**
 * @brief Creates a closed one-face sphere with one shared meridian and two poles.
 * @param center Center before placement, in model units.
 * @param radius Positive radius above the primitive tolerance.
 * @param place Right-handed orthogonal axes with optional positive scales and translation.
 * @return Verified solid or a failure handle for invalid or unresolved geometry.
 */
Body Ball(const glm::dvec3& center, double radius, const glm::dmat4& place) {
    auto geometry       = std::make_shared<TrimGeometry>();
    geometry->ball_     = std::make_shared<const Detail::BallForm>(center, radius, place);
    const auto& form    = *geometry->ball_;
    auto        surface = form.Patch();
    const auto* net     = surface.ControlNet();
    if (!net) {
        return Body(BodyStatus::INVALID_PROFILE);
    }
    /*
     * The edge points from south to north. Record order walks the U minimum
     * backward and the U maximum forward, identifying the two pole rows.
     */
    std::array<Weighted, 5> meridian;
    for (unsigned j = 0; j < 5; ++j) {
        meridian[j] = net->controls_[9 * j];
    }
    auto  data      = std::make_shared<Detail::BodyData>();
    auto& shell     = data->shell_;
    shell.vertices_ = {Pole(form, false), Pole(form, true)};
    shell.edges_    = {
        {1, 0}
    };
    shell.uses_ = {
        {1, 0, 0, 1, 1, {0., 1.}},
        {0, 0, 0, 0, 0, {1., 0.}}
    };
    shell.loops_ = {
        {0, 0, 2}
    };
    shell.faces_ = {
        {{}, 0, 1}
    };
    geometry->curves_.push_back(Curve::Create(net->basis_[1], meridian));
    geometry->surfaces_.push_back(std::move(surface));
    geometry->reversed_   = {0};
    geometry->sides_      = {2, 3};
    geometry->transverse_ = {glm::dvec2(0.), glm::dvec2(1.)};
    geometry->tolerances_ = {EdgeLimit(form)};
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
