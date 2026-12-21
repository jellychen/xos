/**
 * @file step-space.cc
 * @brief Checks STEP line geometry and resolves spatial curve wrappers.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-space.h"

#include "solid/surface/cylinder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Vector = glm::dvec3;

/**
 * @brief Parses the three components of a geometric vector.
 * @param cursor Named entity attributes.
 * @param out Finite spatial coordinates.
 * @return True when all values are finite.
 */
bool Components(StepCursor cursor, Vector& out) noexcept {
    out = {};
    if (!cursor.Label() || !cursor.Take("(")) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if ((i && !cursor.Take(",")) || !Number(cursor.Next(), out[i])) {
            return false;
        }
    }
    return cursor.Take(")") && cursor.Done();
}

/**
 * @brief Resolves an optional normalized direction.
 * @param model Source table.
 * @param fields Placement cursor before the comma.
 * @param axis Fallback on an omitted direction, normalized result otherwise.
 * @return True for a valid direction or an explicit default.
 */
bool Direction(const StepModel& model, StepCursor& fields, Vector& axis) noexcept {
    if (!fields.Take(",")) {
        return false;
    }
    if (fields.Take("$") || fields.Take("*")) {
        return true;
    }
    unsigned id;
    if (!fields.Reference(id) || !Components(model.Args(id, "DIRECTION"), axis)) {
        return false;
    }
    const double length = glm::length(axis);
    if (!(length > 0. && std::isfinite(length))) {
        return false;
    }
    axis /= length;
    return true;
}

/**
 * @brief Resolves a LINE through its point and positive-magnitude vector.
 * @param model Source table.
 * @param id Line identifier.
 * @param origin Native point before unit conversion.
 * @param direction Unit direction of increasing parameter.
 * @param scale Magnitude in source units per parameter.
 * @return True if the vector has a finite nonzero length.
 */
bool Line(
    const StepModel& model,
    unsigned         id,
    Vector&          origin,
    Vector&          direction,
    double&          scale) noexcept {
    auto     fields = model.Args(id, "LINE");
    unsigned point, vector, axis;
    if (!fields.Label() || !fields.Reference(point) || !fields.Link(vector) || !fields.Done() ||
        !Components(model.Args(point, "CARTESIAN_POINT"), origin)) {
        return false;
    }
    auto v = model.Args(vector, "VECTOR");
    if (!v.Label() || !v.Reference(axis) || !v.Take(",") || !Number(v.Next(), scale) ||
        !(scale > 0.) || !v.Done() || !Components(model.Args(axis, "DIRECTION"), direction)) {
        return false;
    }
    const double length = glm::length(direction);
    if (!(length > 0. && std::isfinite(length))) {
        return false;
    }
    direction /= length;
    return true;
}

/**
 * @brief Compares finite endpoints to an oriented infinite line without requiring a unit interval.
 * @param origin World line origin.
 * @param axis Unit forward direction.
 * @param start First endpoint.
 * @param end Last endpoint.
 * @return True if offsets, direction and segment length are resolved.
 */
bool Matches(
    const Vector& origin,
    const Vector& axis,
    const Vector& start,
    const Vector& end) noexcept {
    const auto span      = end - start;
    const auto length    = glm::length(span);
    const auto magnitude = std::max({glm::length(origin), glm::length(start), glm::length(end)});
    const auto tolerance =
        1e-10 * length + 64. * std::numeric_limits<double>::epsilon() * magnitude;
    return length > tolerance && glm::dot(axis, span) > 0. &&
           glm::length(glm::cross(axis, span)) <= tolerance &&
           glm::length(glm::cross(axis, start - origin)) <= tolerance &&
           glm::length(glm::cross(axis, end - origin)) <= tolerance;
}
}

/**
 * @brief Converts a finite 3D point into millimeters.
 * @param id Point record.
 * @param point Output position.
 * @return True for exactly three representable coordinates.
 */
bool StepSpace::Point(unsigned id, Vector& point) const noexcept {
    if (!Components(model_.Args(id, "CARTESIAN_POINT"), point)) {
        return false;
    }
    point *= scale_;
    return std::isfinite(glm::length(point));
}

/**
 * @brief Builds the unit Cartesian basis of the supporting plane.
 * @param id Plane entity.
 * @param plane Decoded native frame.
 * @return True for a finite placement with independent axes.
 */
bool StepSpace::Plane(unsigned id, PlaneForm& plane) const noexcept {
    auto     surface = model_.Args(id, "PLANE");
    unsigned frame;
    return surface.Label() && surface.Reference(frame) && surface.Done() && Placement(frame, plane);
}

/**
 * @brief Evaluates the circle's placement and applies the representation length unit.
 * @param id Circle entity.
 * @param frame Center and orthonormal axes.
 * @param radius Positive converted radius.
 * @return True for a valid finite circle.
 */
bool StepSpace::Circle(unsigned id, PlaneForm& frame, double& radius) const noexcept {
    return Radial(model_.Args(id, "CIRCLE"), frame, radius);
}

/**
 * @brief Decodes the shared placement and radius fields of circles and cylinders.
 * @param fields Entity attributes.
 * @param frame Center and orthonormal radial axes.
 * @param radius Positive radius converted to millimeters.
 * @return True for a resolved finite record.
 */
bool StepSpace::Radial(StepCursor fields, PlaneForm& frame, double& radius) const noexcept {
    unsigned placement;
    if (!fields.Label() || !fields.Reference(placement) || !fields.Take(",") ||
        !Number(fields.Next(), radius) || !fields.Done()) {
        return false;
    }
    radius *= scale_;
    return std::isfinite(radius) && radius > 0. && Placement(placement, frame);
}

/**
 * @brief Selects the positive interval of a circular edge, unwrapping across zero if needed.
 * @param id Circle entity.
 * @param start First vertex in increasing curve order.
 * @param end Last vertex in increasing curve order.
 * @param wall Optional round support whose quadrant directions define the rational spans.
 * @param uniform Use equal angular spans for natural boundaries of tensor charts.
 * @return Exact segment whose endpoints are verified by the shell builder.
 */
std::optional<Curve> StepSpace::Arc(
    unsigned      id,
    const Vector& start,
    const Vector& end,
    unsigned      wall,
    bool          uniform) const {
    PlaneForm frame;
    double    radius;
    if (!Circle(id, frame, radius)) {
        return {};
    }
    if (wall) {
        /*
         * A STEP circle is invariant under a change of longitude origin. The
         * rational quarter spans are not. Rephase the exact arc on the circle's
         * own plane so its parameter agrees with the wall on each quadrant.
         */
        StepCursor fields(model_.Get(wall).fields_);
        unsigned   placement;
        PlaneForm  basis;
        if (!fields.Label() || !fields.Reference(placement) || !Placement(placement, basis)) {
            return {};
        }
        const auto normal = glm::normalize(glm::cross(frame.du_, frame.dv_));
        const auto y      = glm::cross(normal, basis.du_);
        if (!(glm::length(y) > 1e-12)) {
            return {};
        }
        frame.dv_ = glm::normalize(y);
        frame.du_ = glm::cross(frame.dv_, normal);
    }
    const auto a = RimParameter(frame, start), b = RimParameter(frame, end);
    if (!a || !b || *a == *b) {
        return {};
    }
    if (uniform && (*a != std::round(*a) || *b != std::round(*b))) {
        const auto axis = glm::normalize(glm::cross(frame.du_, frame.dv_));
        const auto from = start - frame.origin_, to = end - frame.origin_;
        const auto x     = glm::normalize(from - glm::dot(axis, from) * axis);
        auto       angle = std::atan2(glm::dot(glm::cross(axis, x), to), glm::dot(x, to));
        if (angle < 0.) {
            angle += 2. * std::numbers::pi;
        }
        constexpr auto quarter = .5 * std::numbers::pi;
        const auto     snapped = quarter * std::round(angle / quarter);
        if (std::abs(angle - snapped) < 1e-13) {
            angle = snapped;
        }
        return Curve::Arc(frame.origin_, radius * x, axis, angle);
    }
    return RimCurve(frame, radius, {*a, *b < *a ? *b + 4. : *b});
}

/**
 * @brief Unwraps STEP surface and seam curves using the spatial carrier.
 * @details As in SolidCore, the adjacent faces rebuild their own UV trims from
 * the 3D geometry. A preferred PCURVE must not displace a shared edge.
 * @param id Source ID, updated on each wrapper.
 * @return True when a finite chain resolves to a real record.
 */
bool StepSpace::Carrier(unsigned& id) const noexcept {
    for (unsigned depth = 0; depth <= 4; ++depth) {
        const auto type    = model_.Get(id).type_;
        const bool trimmed = type == "TRIMMED_CURVE";
        if (!trimmed && type != "SURFACE_CURVE" && type != "SEAM_CURVE" &&
            type != "INTERSECTION_CURVE" && type != "BOUNDED_SURFACE_CURVE") {
            return !type.empty() || model_.Contains(id);
        }
        auto             fields = model_.Args(id, type);
        std::string_view group;
        if (!fields.Label() || !fields.Reference(id) || !fields.Take(",") || !fields.Group(group) ||
            !fields.Take(",")) {
            return false;
        }
        if (trimmed) {
            bool sense;
            if (!fields.Group(group) || !fields.Take(",") || !fields.Flag(sense) ||
                !fields.Take(",")) {
                return false;
            }
        }
        const auto preferred = fields.Next();
        if (preferred.empty() || !fields.Done() ||
            (!trimmed && preferred != ".CURVE_3D." && preferred != ".PCURVE_S1." &&
             preferred != ".PCURVE_S2.")) {
            return false;
        }
    }
    return false;
}

/**
 * @brief Resolves one unambiguous spatial carrier and keeps both halves of its turn.
 * @param id Resolved circle or rational spline.
 * @param start Source seam position.
 * @param budget Remaining control count for the complete document.
 * @return Increasing pair sharing a new vertex. Final checks bind both to the wall.
 */
std::optional<std::pair<Curve, Curve>>
StepSpace::SplitTurn(unsigned id, const Vector& start, std::size_t& budget) const {
    if (model_.Get(id).type_ == "CIRCLE") {
        PlaneForm frame;
        double    radius;
        if (!Circle(id, frame, radius)) {
            return {};
        }
        const auto u = RimParameter(frame, start);
        if (!u) {
            return {};
        }
        const auto circle = RimCurve(frame, radius, {*u, *u + 4.});
        return circle ? circle->Split(*u + 2.) : std::nullopt;
    }

    Geometry data;
    if (!SplineEntity(id, false, budget, data)) {
        return {};
    }
    const auto& curve = data.curves_.front();
    const auto  range = curve.Space().Range();
    return curve.Split(std::midpoint(range.x, range.y));
}

/**
 * @brief Derives increasing native U and V intervals from a circular wall loop.
 * @param id Cylindrical or conical support entity.
 * @param ring Ordered loop corners.
 * @param points Validated vertex table.
 * @param reversed Use the opposite surface normal.
 * @return Rational chart for the wall. Shared edges must still pass full interval matching.
 */
Surface StepSpace::Wall(
    unsigned                       id,
    std::span<const std::uint32_t> ring,
    std::span<const Vector>        points,
    bool                           reversed) const {
    PlaneForm frame;
    double    radius;
    if (ring.size() < 4 || ring.size() > 4096) {
        return {};
    }
    const bool cone  = model_.Get(id).type_ == "CONICAL_SURFACE";
    double     slope = 0.;
    if (cone) {
        auto     fields = model_.Args(id, "CONICAL_SURFACE");
        unsigned placement;
        double   angle;
        if (!fields.Label() || !fields.Reference(placement) || !fields.Take(",") ||
            !Number(fields.Next(), radius) || !fields.Take(",") || !Number(fields.Next(), angle) ||
            !fields.Done() || !Placement(placement, frame)) {
            return {};
        }
        radius *= scale_;
        angle *= angle_;
        if (!(radius >= 0. && std::isfinite(radius) && ValidConeAngle(angle))) {
            return {};
        }
        slope = std::tan(angle);
    } else if (!Radial(model_.Args(id, "CYLINDRICAL_SURFACE"), frame, radius)) {
        return {};
    }
    const auto axis = glm::cross(frame.du_, frame.dv_);
    if (ring.size() > 4) {
        if (cone) {
            return {};
        }
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (const auto id : ring) {
            if (id >= points.size()) {
                return {};
            }
            const auto z = glm::dot(points[id] - frame.origin_, axis);
            low          = std::min(low, z);
            high         = std::max(high, z);
        }
        return Surface::Axial(
            {AxialKind::LINEAR,
             radius,
             radius,
             high - low,
             frame.origin_ + low * axis,
             frame.du_,
             axis});
    }
    std::array<double, 4> levels;
    for (unsigned i = 0; i < 4; ++i) {
        if (ring[i] >= points.size()) {
            return {};
        }
        levels[i] = glm::dot(points[ring[i]] - frame.origin_, axis);
    }
    const auto [low, high] = std::minmax_element(levels.begin(), levels.end());
    const auto middle      = std::midpoint(*low, *high);
    for (unsigned i = 0; i < 4; ++i) {
        const auto next = (i + (reversed ? 3 : 1)) % 4;
        if (levels[i] < middle && levels[next] < middle) {
            const auto a = RimParameter(frame, points[ring[i]]);
            const auto b = RimParameter(frame, points[ring[next]]);
            if (!a || !b || *a == *b) {
                return {};
            }
            auto end = *b < *a ? *b + 4. : *b;
            /*
             * Projecting two antipodes independently can round the interval
             * just above a half turn. Clamp only within angular roundoff.
             * The complete curves must still agree on both incident faces.
             */
            if (end - *a > 2. && end - *a <= 2. + 1e-12) {
                end = *a + 2.;
                if (end - *a > 2.) {
                    end = std::nextafter(end, *a);
                }
            }
            /*
             * A longer arc or a moving side cannot use the half-turn tensor
             * chart. Keep the periodic support until the complete spatial
             * curves are available for choosing the cut in longitude.
             */
            const auto ray = [&](unsigned j) {
                return glm::normalize(glm::cross(axis, points[ring[j]] - frame.origin_));
            };
            if (end - *a > 2. || glm::distance(ray(i), ray((next + 2) % 4)) > 1e-11 ||
                glm::distance(ray(next), ray((i + 2) % 4)) > 1e-11) {
                return Surface::Axial(
                    {AxialKind::LINEAR,
                     std::fma(*low, slope, radius),
                     std::fma(*high, slope, radius),
                     *high - *low,
                     frame.origin_ + *low * axis,
                     frame.du_,
                     axis});
            }
            if (cone) {
                frame.origin_ += *low * axis;
                const auto bottom = std::fma(*low, slope, radius);
                const auto top    = std::fma(*high, slope, radius);
                if (bottom == top) {
                    return {};
                }
                return Surface::FrustumPatch(frame, bottom, top, *high - *low, {*a, end});
            }
            return Surface::CylinderPatch(frame, radius, {*a, end}, {*low, *high});
        }
    }
    return {};
}

/**
 * @brief Recovers a cylinder bounded by two translated rational screw traces.
 * @param id Analytic cylinder record.
 * @param left Increasing angular trace at the first generator endpoint.
 * @param right Increasing angular trace at the second generator endpoint.
 * @param reversed Whether the face normal points toward the cylinder axis.
 * @return Exact tensor chart or an empty surface on a placement, radius or orientation mismatch.
 */
Surface StepSpace::ScrewWall(unsigned id, const Curve& left, const Curve& right, bool reversed)
    const {
    const auto& space = left.Space();
    if (space.Degree() != 2 || !space.IsClamped() || space.Count() > 4095 ||
        space.Count() % 2 != 1 || space != right.Space()) {
        return {};
    }
    PlaneForm frame;
    double    radius;
    if (!Radial(model_.Args(id, "CYLINDRICAL_SURFACE"), frame, radius)) {
        return {};
    }

    /*
     * In the projected homogeneous circle each even pole is a unit
     * weight point on the cylinder. Each inner pole has the half-angle
     * cosine weight and projects to the tangent intersection. Prove
     * these identities over every span before replacing the support.
     */
    const auto axis = glm::cross(frame.du_, frame.dv_);
    const auto a = left.Controls(), b = right.Controls();
    const auto knots   = space.Knots();
    const auto epsilon = radius * 1.e-11;
    const auto delta   = Vector(b.front() - a.front());
    const auto height  = glm::dot(delta, axis);
    const auto rise    = glm::dot(Vector(a.back() - a.front()), axis);
    if (!(std::abs(height) > epsilon && std::abs(rise) > epsilon &&
          glm::length(delta - height * axis) <= epsilon)) {
        return {};
    }
    const auto radial = [&](glm::dvec4 p) {
        const auto d = Vector(p) - p.w * frame.origin_;
        return d - glm::dot(d, axis) * axis;
    };
    const auto start = radial(a.front());
    if (std::abs(glm::length(start) - radius) > epsilon) {
        return {};
    }
    const double sign    = (height > 0.) == reversed ? 1. : -1.;
    const auto   tangent = sign * glm::cross(axis, start);
    for (unsigned i = 0; i < a.size(); ++i) {
        const auto lo = knots[i + 1], hi = knots[i + 2];
        if (!(i % 2 ? hi > lo && hi - lo <= std::numbers::pi / 4. + 1.e-12 : lo == hi)) {
            return {};
        }
        const auto angle = .5 * (lo + hi) - knots.front();
        const auto lift  = glm::dot(Vector(a[i]) - a[i].w * Vector(a.front()), axis);
        if (!(std::abs(lift - a[i].w * rise * (angle / (knots.back() - knots.front()))) <=
                  epsilon &&
              std::abs(a[i].w - std::cos(.5 * (hi - lo))) <= 1.e-13 && a[i].w == b[i].w &&
              glm::length(Vector(b[i] - a[i]) - a[i].w * delta) <= epsilon &&
              glm::distance(radial(a[i]), std::cos(angle) * start + std::sin(angle) * tangent) <=
                  epsilon)) {
            return {};
        }
    }
    Tensor net{
        {*Basis::Uniform(1), space},
        {}
    };
    net.controls_.reserve(2 * a.size());
    for (unsigned i = 0; i < a.size(); ++i) {
        net.controls_.push_back(a[i]);
        net.controls_.push_back(b[i]);
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Preserves the column orientation and independent scales of assembly operators.
 * @param id Placement or 3D transformation operator.
 * @param matrix Receives the full affine map with translation converted to millimeters.
 * @return False for a degenerate linear part, missing axis or malformed scale.
 */
bool StepSpace::Frame(unsigned id, glm::dmat4& matrix) const noexcept {
    const auto row = model_.Get(id);
    if (row.type_ == "AXIS2_PLACEMENT_3D") {
        PlaneForm frame;
        if (!Placement(id, frame)) {
            return false;
        }
        matrix    = glm::dmat4(glm::dmat3(frame.du_, frame.dv_, glm::cross(frame.du_, frame.dv_)));
        matrix[3] = glm::dvec4(frame.origin_, 1.);
        return true;
    }
    const bool nonuniform = row.type_ == "CARTESIAN_TRANSFORMATION_OPERATOR_3D_NON_UNIFORM";
    if (!nonuniform && row.type_ != "CARTESIAN_TRANSFORMATION_OPERATOR_3D") {
        return false;
    }

    /*
     * Exporters supply one to three inherited labels. Count the remaining scalar
     * attributes first so omitted axes cannot be mistaken for empty descriptions.
     */
    StepCursor count(row.fields_);
    unsigned   fields = 0;
    do {
        if (++fields > 10 || count.Next().empty()) {
            return false;
        }
    } while (count.Take(","));
    const unsigned required = nonuniform ? 7 : 5;
    if (!count.Done() || fields <= required || fields > required + 3) {
        return false;
    }
    StepCursor input(row.fields_);
    for (unsigned i = 0; i < fields - required; ++i) {
        if (i && !input.Take(",")) {
            return false;
        }
        const auto label = input.Next();
        if (!label.starts_with('\'') && label != "$" && label != "*") {
            return false;
        }
    }
    const auto scale = [&](double& value) {
        return input.Take(",") &&
               (input.Take("$") || input.Take("*") || (Number(input.Next(), value) && value != 0.));
    };
    Vector   origin, x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    unsigned point;
    double   sx = 1.;
    if (!Direction(model_, input, x) || !Direction(model_, input, y) || !input.Link(point) ||
        !Point(point, origin) || !scale(sx) || !Direction(model_, input, z)) {
        return false;
    }
    double sy = sx, sz = sx;
    if ((nonuniform && (!scale(sy) || !scale(sz))) || !input.Done()) {
        return false;
    }
    const glm::dmat3 linear(x * sx, y * sy, z * sz);
    const auto       det = glm::determinant(linear);
    matrix               = glm::dmat4(linear);
    matrix[3]            = glm::dvec4(origin, 1.);
    return std::isfinite(det) && det != 0.;
}

/**
 * @brief Resolves one 3D placement with independent optional directions.
 * @param frame Placement identifier.
 * @param plane Output orthonormal basis in millimeters.
 * @return True if both axes are resolved.
 */
bool StepSpace::Placement(unsigned frame, PlaneForm& plane) const noexcept {
    unsigned point;
    auto     fields = model_.Args(frame, "AXIS2_PLACEMENT_3D");
    Vector   z{0., 0., 1.};
    if (!fields.Label() || !fields.Reference(point) || !Point(point, plane.origin_) ||
        !Direction(model_, fields, z)) {
        return false;
    }
    Vector x = std::abs(z.x) < .9 ? Vector{1., 0., 0.} : Vector{0., 1., 0.};
    if (!Direction(model_, fields, x) || !fields.Done()) {
        return false;
    }
    const auto y      = glm::cross(z, x);
    const auto length = glm::length(y);
    if (!(length > 1e-12)) {
        return false;
    }
    plane.dv_ = y / length;
    plane.du_ = glm::cross(plane.dv_, z);
    return true;
}

/**
 * @brief Resolves the 3D basis as in SolidCore. The face projection rebuilds the trims.
 * @param id Spatial curve, or zero for an implicit plane intersection.
 * @param start First endpoint in parameter order.
 * @param end Last endpoint in parameter order.
 * @param surfaces Incident planes used to recover a missing curve.
 * @param interval Receives the interval in the supporting line's parameter units.
 * @return True when the endpoints have a consistent line support.
 */
bool StepSpace::Edge(
    unsigned      id,
    const Vector& start,
    const Vector& end,
    glm::uvec2    surfaces,
    glm::dvec2&   interval) const noexcept {
    if (!id) {
        PlaneForm a, b;
        if (!Plane(surfaces.x, a) || !Plane(surfaces.y, b)) {
            return false;
        }
        const auto axis   = glm::cross(glm::cross(a.du_, a.dv_), glm::cross(b.du_, b.dv_));
        const auto length = glm::length(axis);
        return length > 1e-12 && glm::length(glm::cross(axis / length, end - start)) <=
                                     1e-10 * glm::length(end - start);
    }
    Vector origin, direction;
    double magnitude;
    if (!Line(model_, id, origin, direction, magnitude) ||
        !Matches(origin * scale_, direction, start, end)) {
        return false;
    }
    origin *= scale_;
    interval = glm::dvec2{glm::dot(start - origin, direction), glm::dot(end - origin, direction)} /
               (scale_ * magnitude);
    return true;
}
}

}
