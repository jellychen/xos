/**
 * @file roll-cut.cc
 * @brief Splits a quarter roll by preserving both rational rims and the cylinder chart.
 */

#include "roll-cut.h"

#include "solid/blend/rounded-stock.h"
#include "solid/surface/cylinder.h"

#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <vector>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point = glm::dvec3;

/**
 * @brief Closes two corresponding rings, each starting with a rational rim.
 * @param vertices Lower ring followed by the upper ring in the same order.
 * @param bottom Lower cap plane with normal towards the upper ring.
 * @param top Upper cap plane with normal away from the lower ring.
 * @param wall Exact tensor surface spanning the two rims.
 * @param height Upper parameter of the ruling direction.
 * @return Validated closed shell, or failure on an inconsistent trim.
 */
Body CloseRoll(
    std::span<const Point> vertices,
    const PlaneForm&       bottom,
    const PlaneForm&       top,
    const Surface&         wall,
    double                 height) {
    if (!wall) {
        return {};
    }
    auto lower = wall.IsoCurveChecked(1, 0.);
    auto upper = wall.IsoCurveChecked(1, height);
    if (!lower || !upper) {
        return {};
    }
    const auto               n = static_cast<unsigned>(vertices.size() / 2);
    std::vector<TrimmedFace> faces(n + 2);
    faces[0].surface_  = Surface::Plane(bottom);
    faces[0].reversed_ = true;
    faces[1].surface_  = Surface::Plane(top);
    faces[0].outer_.reserve(n);
    faces[1].outer_.reserve(n);
    for (unsigned i = 0; i < n; ++i) {
        const auto j      = (i + 1) % n;
        const auto travel = vertices[i + n] - vertices[i];
        faces[0].outer_.push_back(n - 1 - i);
        faces[1].outer_.push_back(n + i);
        auto& side  = faces[i + 2];
        side.outer_ = {i, j, j + n, i + n};
        side.surface_ =
            i == 0 ? wall : Surface::Plane({vertices[i], vertices[j] - vertices[i], travel});
        if (!side.surface_) {
            return {};
        }
    }
    std::array<CurveEdge, 2> arcs{
        CurveEdge{    {0, 1}, std::move(*lower)},
        CurveEdge{{n, n + 1}, std::move(*upper)}
    };
    return Body::FromPatches(vertices, faces, arcs);
}

/**
 * @brief Closes a partial cylinder with planar longitudinal faces and two trimmed caps.
 * @param frame Circle center and outward radial axes on the starting cap.
 * @param radius Original roll radius.
 * @param height Full extrusion length.
 * @param range Increasing interval of the rational quarter circle.
 * @param ring Counterclockwise base polygon starting with the circular edge.
 * @return Checked solid or an empty handle for an unresolved trim.
 */
Body RollPiece(
    const PlaneForm&       frame,
    double                 radius,
    double                 height,
    glm::dvec2             range,
    std::span<const Point> ring) {
    const auto     wall   = Surface::CylinderPatch(frame, radius, range, {0., height});
    const unsigned n      = static_cast<unsigned>(ring.size());
    const auto     travel = height * glm::cross(frame.du_, frame.dv_);
    auto           top    = frame;
    top.origin_ += travel;
    std::vector<Point> vertices(2 * n);
    for (unsigned i = 0; i < n; ++i) {
        vertices[i]     = ring[i];
        vertices[i + n] = ring[i] + travel;
    }
    return CloseRoll(vertices, frame, top, wall, height);
}

/**
 * @brief Splits along a generator where the plane separates the two tangent rails.
 * @param frame Oriented circle on the starting cap.
 * @param base Original cap vertices in positive order, starting with the arc.
 * @param normal Tool normal perpendicular to the extrusion.
 * @param origin Point on the tool.
 * @param radius Original roll radius.
 * @param height Axial length.
 * @return Paired partial cylinders sharing the section rectangle.
 */
std::optional<BodyParts> DivideRim(
    const PlaneForm&            frame,
    const std::array<Point, 5>& base,
    Point                       normal,
    Point                       origin,
    double                      radius,
    double                      height) {
    const double length = glm::length(normal);
    if (!(length > 0. && std::isfinite(length))) {
        return {};
    }
    normal /= length;
    const double          scale     = glm::length(base[3] - frame.origin_) + radius;
    const double          tolerance = 32. * std::numeric_limits<double>::epsilon() * scale;
    std::array<double, 5> distances;
    for (unsigned k = 0; k < base.size(); ++k) {
        const double distance = glm::dot(normal, base[k] - origin);
        distances[k]          = std::abs(distance) <= tolerance ? 0. : distance;
    }
    if (!(distances[0] * distances[1] < 0.)) {
        return {};
    }

    /* Only one of the two circle intersections lies in the open quadrant. */
    const auto delta   = glm::dot(normal, origin - frame.origin_);
    const auto half    = std::sqrt((radius - delta) * (radius + delta));
    const auto tangent = glm::cross(glm::cross(frame.du_, frame.dv_), normal);
    const auto hit = frame.origin_ + delta * normal + (distances[0] > 0. ? half : -half) * tangent;
    const auto t   = RimParameter(frame, hit);
    if (!t || !(*t > 0. && *t < 1.)) {
        return {};
    }

    std::vector<Point> first{base[0], hit}, second{hit, base[1]};
    bool               crossing = false;
    for (unsigned k = 1; k < base.size(); ++k) {
        const auto   next = (k + 1) % base.size();
        const double a = distances[k], b = distances[next];
        if (a * b < 0. || b == 0.) {
            if (crossing) {
                return {};
            }
            crossing = true;
            const auto intersection =
                b == 0. ? base[next] : base[k] + (a / (a - b)) * (base[next] - base[k]);
            first.push_back(intersection);
            second.push_back(intersection);
        }
        if (next && b != 0.) {
            (crossing ? first : second).push_back(base[next]);
        }
    }
    if (!crossing || first.size() < 3 || second.size() < 3) {
        return {};
    }
    auto back  = RollPiece(frame, radius, height, {0., *t}, first);
    auto front = RollPiece(frame, radius, height, {*t, 1.}, second);
    if (!back || !front) {
        return {};
    }
    if (distances[0] > 0.) {
        std::swap(back, front);
    }
    return BodyParts{{back}, {front}};
}

}

/**
 * @brief Places the roll in a radial frame with the cut at constant local X.
 * @param stock Verified quarter roll.
 * @param axis Normal coordinate.
 * @param position Interior cutting coordinate.
 * @param positive Direction of the tool normal.
 * @return Both closed components or no result.
 */
std::optional<BodyParts>
SplitRoundedStock(const RoundedStock& stock, int axis, double position, bool positive) {
    const auto   sign   = stock.corner_[axis];
    const double outer  = sign > 0. ? stock.high_[axis] : stock.low_[axis];
    const double radius = stock.radius_;
    const double center = outer - sign * radius;
    const double x      = sign * (position - center);
    Body         back, front;
    if (axis == stock.axis_ || x < 0.) {
        back  = stock.Resize(axis, true, position);
        front = stock.Resize(axis, false, position);
    } else {
        const int  other = 3 - axis - stock.axis_;
        const auto side  = stock.corner_[other];
        Point      u{}, v{};
        u[axis]           = sign;
        v[other]          = side;
        const auto normal = glm::cross(u, v);
        Point      origin{};
        origin[axis]  = center;
        origin[other] = (side > 0. ? stock.high_[other] : stock.low_[other]) - side * radius;
        origin[stock.axis_] =
            normal[stock.axis_] > 0. ? stock.low_[stock.axis_] : stock.high_[stock.axis_];
        const PlaneForm frame{origin, u, v};
        const auto      size   = stock.high_ - stock.low_;
        const auto      height = size[stock.axis_];

        /* Share the exact intersection generator between both pieces. */
        const double y   = std::sqrt((radius - x) * (radius + x));
        Point        hit = origin + y * v;
        hit[axis]        = position;
        const auto t     = RimParameter(frame, hit);
        if (!t || !(*t > 0. && *t <= 1.)) {
            return {};
        }
        Point far  = origin;
        far[axis]  = sign > 0. ? stock.low_[axis] : stock.high_[axis];
        far[other] = side > 0. ? stock.low_[other] : stock.high_[other];
        Point seam = far, corner = far;
        seam[axis]   = position;
        corner[axis] = outer;
        const std::array strip{origin + radius * u, hit, seam, corner};
        front = RollPiece(frame, radius, height, {0., *t}, strip);
        if (x == 0.) {
            /* A tangent cut leaves no circular interval in the opposite piece. */
            auto low = stock.low_, high = stock.high_;
            (sign > 0. ? high : low)[axis] = position;
            back                           = Box(high - low, low);
        } else {
            corner[axis]  = far[axis];
            corner[other] = side > 0. ? stock.high_[other] : stock.low_[other];
            const std::array remainder{hit, origin + radius * v, corner, far, seam};
            back = RollPiece(frame, radius, height, {*t, 1.}, remainder);
        }
        if (sign < 0.) {
            std::swap(back, front);
        }
    }
    if (!back || !front) {
        return {};
    }
    if (!positive) {
        std::swap(back, front);
    }
    return BodyParts{{back}, {front}};
}

/**
 * @brief Projects the cross section onto a plane strictly between the end caps.
 * @param stock Verified single quarter roll.
 * @param plane Oriented cutting plane.
 * @return Two exact ruled patches and their planar closures in tool order.
 */
std::optional<BodyParts> SplitObliqueRoll(const RoundedStock& stock, const PlaneForm& plane) {
    const int i = (stock.axis_ + 1) % 3, j = (stock.axis_ + 2) % 3;
    Point     u{}, v{};
    u[i]                = stock.corner_[i];
    v[j]                = stock.corner_[j];
    const auto   z      = glm::cross(u, v);
    const auto   normal = glm::cross(plane.du_, plane.dv_);
    const double axial  = glm::dot(normal, z);
    const double radius = stock.radius_;
    const double height = stock.high_[stock.axis_] - stock.low_[stock.axis_];
    Point        origin{}, far{};
    origin[stock.axis_] = z[stock.axis_] > 0. ? stock.low_[stock.axis_] : stock.high_[stock.axis_];
    far[stock.axis_]    = origin[stock.axis_];
    for (int k : {i, j}) {
        const double sign = stock.corner_[k];
        origin[k]         = (sign > 0. ? stock.high_[k] : stock.low_[k]) - sign * radius;
        far[k]            = sign > 0. ? stock.low_[k] : stock.high_[k];
    }
    const PlaneForm frame{origin, u, v};
    Point           a = origin + radius * u, b = origin + radius * v;
    Point           c = far, d = far;
    c[j] = b[j];
    d[i] = a[i];
    const std::array base{a, b, c, far, d};
    if (axial == 0.) {
        return DivideRim(frame, base, normal, plane.origin_, radius, height);
    }
    const auto distance = [&](Point p) { return glm::dot(normal, plane.origin_ - p) / axial; };
    std::array<Point, 10> lower, upper;
    for (unsigned k = 0; k < base.size(); ++k) {
        const double h = distance(base[k]);
        if (!(h > 0. && h < height)) {
            return {};
        }
        lower[k]     = base[k];
        lower[k + 5] = upper[k] = base[k] + h * z;
        upper[k + 5]            = base[k] + height * z;
    }
    const auto rim = RimCurve(frame, radius, {0., 1.});
    if (!rim || rim->Controls().size() != 3) {
        return {};
    }

    /*
     * Axial projection is affine. Transform the weighted control points
     * without changing their weights to obtain the exact elliptical section.
     */
    std::array<glm::dvec4, 6> lowNet, highNet;
    for (unsigned k = 0; k < 3; ++k) {
        const auto   pole = rim->Controls()[k];
        const double h    = glm::dot(normal, plane.origin_ * pole.w - Point(pole)) / axial;
        if (!(h > 0. && h < height * pole.w)) {
            return {};
        }
        lowNet[k]     = pole;
        lowNet[k + 3] = highNet[k] = pole + glm::dvec4(h * z, 0.);
        highNet[k + 3]             = pole + glm::dvec4(height * pole.w * z, 0.);
    }
    const auto linear = Basis::Create(1, std::array{0., 0., 1., 1.});
    if (!linear) {
        return {};
    }
    auto section = plane;
    if (axial < 0.) {
        section.dv_ = -section.dv_;
    }
    const PlaneForm top{origin + height * z, u, v};
    auto back = CloseRoll(lower, frame, section, Surface::Nurbs(rim->Space(), *linear, lowNet), 1.);
    auto front = CloseRoll(upper, section, top, Surface::Nurbs(rim->Space(), *linear, highNet), 1.);
    if (!back || !front) {
        return {};
    }
    if (axial < 0.) {
        std::swap(back, front);
    }
    return BodyParts{{back}, {front}};
}

}
