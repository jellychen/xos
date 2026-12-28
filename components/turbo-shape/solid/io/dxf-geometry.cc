/**
 * @file dxf-geometry.cc
 * @brief Converts DXF coordinates and encloses analytic supports.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "dxf-geometry.h"

#include "solid/curve/drawing-angle.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Checks both scalar fields.
 * @param point Drawing coordinates.
 * @return True for finite coordinates.
 */
bool Finite(glm::dvec2 point) noexcept {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

/**
 * @brief Rounds one binary64 step outward.
 * @param value Rounded operation result.
 * @return The adjacent value toward positive infinity.
 */
double Up(double value) noexcept {
    return std::nextafter(value, std::numeric_limits<double>::infinity());
}

/**
 * @brief Computes outward limits of a symmetric enclosure.
 * @param center Support center.
 * @param extent Nonnegative half size.
 * @return A finite box or no value after overflow.
 */
std::optional<DxfBounds> Enclose(glm::dvec2 center, glm::dvec2 extent) noexcept {
    const auto a = center - extent, b = center + extent;
    DxfBounds  bounds{
         {-Up(-a.x), -Up(-a.y)},
         {  Up(b.x),   Up(b.y)}
    };
    if (!Finite(bounds.min_) || !Finite(bounds.max_)) {
        return {};
    }
    return bounds;
}
}

/**
 * @brief Checks the degree fields and the difference before sampling.
 * @param start First angle in degrees.
 * @param end Last angle in degrees.
 * @return Whether both fields and their span are representable.
 */
bool DxfGeometry::ArcFieldsFinite(double start, double end) noexcept {
    return FiniteDegrees(start) && FiniteDegrees(end) && FiniteSpan(start, end);
}

/**
 * @brief Compares endpoints modulo one turn.
 * @param start First angle in degrees.
 * @param end Last angle in degrees.
 * @return Whether the finite difference is nonzero modulo 360.
 */
bool DxfGeometry::DistinctDegrees(double start, double end) noexcept {
    const double span = end - start;
    return std::isfinite(span) && std::fmod(span, 360.) != 0.;
}

/**
 * @brief Checks conversion from degrees to radians.
 * @param angle Source angle in degrees.
 * @return True if the input and its radian value are finite.
 */
bool DxfGeometry::FiniteDegrees(double angle) noexcept {
    return std::isfinite(angle) && std::isfinite(angle * (std::numbers::pi / 180.));
}

/**
 * @brief Checks the stored parameter difference.
 * @param start First parameter.
 * @param end Last parameter.
 * @return True when subtraction produces a finite result.
 */
bool DxfGeometry::FiniteSpan(double start, double end) noexcept {
    return std::isfinite(end - start);
}

/**
 * @brief Converts a stored scalar without translation.
 * @param value Source value.
 * @param scale Source unit multiplier.
 * @return The rounded product.
 */
double DxfGeometry::ScaleValue(double value, double scale) noexcept {
    return value * scale;
}

/**
 * @brief Converts both stored coordinates independently.
 * @param point Source coordinates.
 * @param scale Source unit multiplier.
 * @return The scaled coordinates before validation.
 */
glm::dvec2 DxfGeometry::ScalePoint(glm::dvec2 point, double scale) noexcept {
    return point * scale;
}

/**
 * @brief Detects underflow of a nonzero coordinate.
 * @param source Original point.
 * @param scaled Converted point.
 * @return True if either nonzero coordinate became zero.
 */
bool DxfGeometry::CollapsedCoordinate(glm::dvec2 source, glm::dvec2 scaled) noexcept {
    return (source.x != 0. && scaled.x == 0.) || (source.y != 0. && scaled.y == 0.);
}

/**
 * @brief Moves a retained anchor using one rounding per coordinate.
 * @param point Original anchor.
 * @param scale Uniform multiplier.
 * @param translation Offset after scaling.
 * @return Transformed anchor without validation.
 */
glm::dvec2
DxfGeometry::TransformAnchor(glm::dvec2 point, double scale, glm::dvec2 translation) noexcept {
    return {std::fma(point.x, scale, translation.x), std::fma(point.y, scale, translation.y)};
}

/**
 * @brief Transforms a written point and checks the result.
 * @param point Source coordinates.
 * @param scale Uniform multiplier.
 * @param translation Offset after scaling.
 * @return A finite point or no value on overflow or invalid input.
 */
std::optional<glm::dvec2>
DxfGeometry::TransformedPoint(glm::dvec2 point, double scale, glm::dvec2 translation) noexcept {
    const auto result = TransformAnchor(point, scale, translation);
    if (!Finite(point) || !Finite(result)) {
        return {};
    }
    return result;
}

/**
 * @brief Checks a dimension after unit conversion.
 * @param value Original dimension.
 * @param scale Unit multiplier.
 * @return The finite positive product or no value.
 */
std::optional<double> DxfGeometry::ScaledPositive(double value, double scale) noexcept {
    const double result = ScaleValue(value, scale);
    if (!(result > 0. && std::isfinite(result))) {
        return {};
    }
    return result;
}

/**
 * @brief Scales an axis without translating it.
 * @param axis Original direction vector.
 * @param scale Unit multiplier.
 * @return A finite vector or no value.
 */
std::optional<glm::dvec2> DxfGeometry::ScaledAxis(glm::dvec2 axis, double scale) noexcept {
    const auto result = ScalePoint(axis, scale);
    if (!Finite(result)) {
        return {};
    }
    return result;
}

/**
 * @brief Tests whether an axis has a usable length.
 * @param axis Candidate axis.
 * @return True for a finite positive length.
 */
bool DxfGeometry::AxisNonzero(glm::dvec2 axis) noexcept {
    const double length = std::hypot(axis.x, axis.y);
    return std::isfinite(length) && length > 0.;
}

/**
 * @brief Validates both source ellipse axes without changing them.
 * @param center Ellipse center.
 * @param major Major radius vector.
 * @param ratio Minor radius divided by major radius.
 * @return The failing support field or valid status.
 */
DxfEllipseSupport
DxfGeometry::EllipseSupport(glm::dvec2 center, glm::dvec2 major, double ratio) noexcept {
    const auto length = std::hypot(major.x, major.y);
    if (!Finite(center) || !std::isfinite(length) || !(length > 0. && ratio > 0. && ratio <= 1.)) {
        return DxfEllipseSupport::INVALID_MAJOR;
    }
    const glm::dvec2 minor(-major.y * ratio, major.x * ratio);
    if (!Finite(minor) || minor == glm::dvec2(0.) || !(length * ratio > 0.)) {
        return DxfEllipseSupport::COLLAPSED_MINOR;
    }
    return DxfEllipseSupport::VALID;
}

/**
 * @brief Unites two already validated rectangles.
 * @param a First rectangle.
 * @param b Second rectangle.
 * @return Componentwise enclosure.
 */
DxfBounds DxfGeometry::UnionBounds(DxfBounds a, DxfBounds b) noexcept {
    return {
        {std::min(a.min_.x, b.min_.x), std::min(a.min_.y, b.min_.y)},
        {std::max(a.max_.x, b.max_.x), std::max(a.max_.y, b.max_.y)}
    };
}

/**
 * @brief Bounds stored points in one pass without allocating a converted copy.
 * @param points Input coordinates subject to the 64 MiB record budget.
 * @return Finite limits or no value for empty, invalid or oversized input.
 */
std::optional<DxfBounds> DxfGeometry::PointBounds(std::span<const glm::dvec2> points) noexcept {
    if (points.empty() || points.size() > (64U << 20) / sizeof(glm::dvec2)) {
        return {};
    }
    DxfBounds bounds{points.front(), points.front()};
    for (const auto& p : points) {
        if (!Finite(p)) {
            return {};
        }
        bounds = UnionBounds(bounds, {p, p});
    }
    return bounds;
}

/**
 * @brief Encloses a complete circle with outward rounding.
 * @param center Circle center.
 * @param radius Positive radius.
 * @return The enclosure or no value if a bound cannot be represented.
 */
std::optional<DxfBounds> DxfGeometry::SupportingCircle(glm::dvec2 center, double radius) noexcept {
    if (!(radius > 0. && std::isfinite(radius)) || !Finite(center)) {
        return {};
    }
    return Enclose(center, glm::dvec2(radius));
}

/**
 * @brief Encloses the full supporting ellipse even for a trimmed interval.
 * @param center Ellipse center.
 * @param major Major radius vector.
 * @param ratio Radius ratio in (0, 1].
 * @param start First native parameter.
 * @param end Last native parameter.
 * @return Outward bounds or no value for invalid input or overflow.
 */
std::optional<DxfBounds> DxfGeometry::EllipseBounds(
    glm::dvec2 center,
    glm::dvec2 major,
    double     ratio,
    double     start,
    double     end) noexcept {
    if (!Finite(center) || !Finite(major) || major == glm::dvec2(0.) ||
        !(ratio > 0. && ratio <= 1.) || !std::isfinite(start) || !std::isfinite(end)) {
        return {};
    }
    const double x = std::abs(major.x), y = std::abs(major.y);
    return Enclose(center, {Up(x + Up(ratio * y)), Up(y + Up(ratio * x))});
}

/**
 * @brief Reconstructs an oriented circular edge from its chord and signed bulge.
 * @param from Departing vertex.
 * @param to Arriving vertex.
 * @param bulge Signed tangent of one quarter of the sweep.
 * @return An arc for nonzero bulges up to a semicircle or no value.
 */
std::optional<CircularArc>
DxfGeometry::BulgeArc(glm::dvec2 from, glm::dvec2 to, double bulge) noexcept {
    if (!Finite(from) || !Finite(to) || !(std::abs(bulge) <= 1.) || bulge == 0.) {
        return {};
    }
    const auto   chord  = to - from;
    const double length = Detail::DrawingLength(chord);
    if (!(length > 0. && std::isfinite(length))) {
        return {};
    }
    const double     scaled = (length * .25) / bulge;
    const double     radius = std::abs(scaled) * (1. + bulge * bulge);
    const glm::dvec2 normal(-chord.y / length, chord.x / length);
    const auto       center = from * .5 + to * .5 + normal * (scaled * (1. - bulge * bulge));
    const auto       radial = from - center;
    if (!(radius > 0.) || !Finite(center - glm::dvec2(radius)) ||
        !Finite(center + glm::dvec2(radius)) || !Finite(radial) || radial == glm::dvec2(0.)) {
        return {};
    }
    return CircularArc{center, radius, Detail::DrawingAngle(radial), Detail::DrawingSweep(bulge)};
}

/**
 * @brief Collects endpoints and cardinal extrema in angular order from the positive X axis.
 * @param from Departing vertex.
 * @param to Arriving vertex.
 * @param bulge Signed outgoing bulge, zero for a line.
 * @return Up to six points in fixed storage or no value if the arc is invalid.
 */
std::optional<DxfEdgePoints>
DxfGeometry::BulgedEdgePoints(glm::dvec2 from, glm::dvec2 to, double bulge) noexcept {
    DxfEdgePoints result{
        {from, to},
        2
    };
    if (bulge == 0.) {
        return result;
    }
    const auto arc = BulgeArc(from, to, bulge);
    if (!arc) {
        return {};
    }
    constexpr double                kQuarter = std::numbers::pi * .5;
    const auto                      r        = arc->radius_;
    const std::array<glm::dvec2, 4> offset{
        {{r, 0.}, {0., r}, {-r, 0.}, {0., -r}}
    };
    for (unsigned i = 0; i < 4; ++i) {
        const double angle = i * kQuarter;
        double       delta =
            std::fmod(arc->sweep_ > 0. ? angle - arc->start_ : arc->start_ - angle, 4. * kQuarter);
        if (delta < 0.) {
            delta += 4. * kQuarter;
        }
        if (delta <= std::abs(arc->sweep_)) {
            const auto p = arc->center_ + offset[i];
            if (!Finite(p)) {
                return {};
            }
            result.points_[result.count_++] = p;
        }
    }
    return result;
}
}
