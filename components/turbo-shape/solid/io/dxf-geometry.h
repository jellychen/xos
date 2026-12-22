/**
 * @file dxf-geometry.h
 * @brief Provides checked DXF geometry conversion and support bounds.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_DXF_GEOMETRY_H
#define TS_SOLID_IO_DXF_GEOMETRY_H

#include "dxf-edge-points.h"
#include "solid/curve/circular-arc.h"

#include <optional>

namespace XOS::TS::Solid {

/**
 * @brief Result of inspecting the unmodified ellipse support.
 */
enum class DxfEllipseSupport {
    /**
     * @brief Both axes are usable.
     */
    VALID,
    /**
     * @brief The center, major vector or ratio is invalid.
     */
    INVALID_MAJOR,
    /**
     * @brief The minor vector or its length underflows.
     */
    COLLAPSED_MINOR
};

/**
 * @brief Closed axis-aligned rectangle in drawing coordinates.
 */
struct DxfBounds {
    /**
     * @brief Componentwise lower and upper endpoints.
     */
    glm::dvec2 min_{}, max_{};
};

/**
 * @brief Geometry operations shared by DXF import and export clients.
 */
class DxfGeometry {
public:

    /**
     * @brief Checks the degree fields and the difference before sampling.
     * @param start First angle in degrees.
     * @param end Last angle in degrees.
     * @return Whether both fields and their span are representable.
     */
    [[nodiscard]] static bool ArcFieldsFinite(double start, double end) noexcept;

    /**
     * @brief Compares endpoints modulo one turn.
     * @param start First angle in degrees.
     * @param end Last angle in degrees.
     * @return Whether the finite difference is nonzero modulo 360.
     */
    [[nodiscard]] static bool DistinctDegrees(double start, double end) noexcept;

    /**
     * @brief Checks conversion from degrees to radians.
     * @param angle Source angle in degrees.
     * @return True if the input and its radian value are finite.
     */
    [[nodiscard]] static bool FiniteDegrees(double angle) noexcept;

    /**
     * @brief Checks the stored parameter difference.
     * @param start First parameter.
     * @param end Last parameter.
     * @return True when subtraction produces a finite result.
     */
    [[nodiscard]] static bool FiniteSpan(double start, double end) noexcept;

    /**
     * @brief Converts a stored scalar without translation.
     * @param value Source value.
     * @param scale Source unit multiplier.
     * @return The rounded product.
     */
    [[nodiscard]] static double ScaleValue(double value, double scale) noexcept;

    /**
     * @brief Converts both stored coordinates independently.
     * @param point Source coordinates.
     * @param scale Source unit multiplier.
     * @return The scaled coordinates before validation.
     */
    [[nodiscard]] static glm::dvec2 ScalePoint(glm::dvec2 point, double scale) noexcept;

    /**
     * @brief Detects underflow of a nonzero coordinate.
     * @param source Original point.
     * @param scaled Converted point.
     * @return True if either nonzero coordinate became zero.
     */
    [[nodiscard]] static bool CollapsedCoordinate(glm::dvec2 source, glm::dvec2 scaled) noexcept;

    /**
     * @brief Moves a retained anchor using one rounding per coordinate.
     * @param point Original anchor.
     * @param scale Uniform multiplier.
     * @param translation Offset after scaling.
     * @return Transformed anchor without validation.
     */
    [[nodiscard]] static glm::dvec2
    TransformAnchor(glm::dvec2 point, double scale, glm::dvec2 translation) noexcept;

    /**
     * @brief Transforms a written point and checks the result.
     * @param point Source coordinates.
     * @param scale Uniform multiplier.
     * @param translation Offset after scaling.
     * @return A finite point or no value on overflow or invalid input.
     */
    [[nodiscard]] static std::optional<glm::dvec2>
    TransformedPoint(glm::dvec2 point, double scale, glm::dvec2 translation) noexcept;

    /**
     * @brief Checks a dimension after unit conversion.
     * @param value Original dimension.
     * @param scale Unit multiplier.
     * @return The finite positive product or no value.
     */
    [[nodiscard]] static std::optional<double> ScaledPositive(double value, double scale) noexcept;

    /**
     * @brief Scales an axis without translating it.
     * @param axis Original direction vector.
     * @param scale Unit multiplier.
     * @return A finite vector or no value.
     */
    [[nodiscard]] static std::optional<glm::dvec2> ScaledAxis(
        glm::dvec2 axis,
        double     scale) noexcept;

    /**
     * @brief Tests whether an axis has a usable length.
     * @param axis Candidate axis.
     * @return True for a finite positive length.
     */
    [[nodiscard]] static bool AxisNonzero(glm::dvec2 axis) noexcept;

    /**
     * @brief Validates both source ellipse axes without changing them.
     * @param center Ellipse center.
     * @param major Major radius vector.
     * @param ratio Minor radius divided by major radius.
     * @return The failing support field or valid status.
     */
    [[nodiscard]] static DxfEllipseSupport
    EllipseSupport(glm::dvec2 center, glm::dvec2 major, double ratio) noexcept;

    /**
     * @brief Unites two already validated rectangles.
     * @param a First rectangle.
     * @param b Second rectangle.
     * @return Componentwise enclosure.
     */
    [[nodiscard]] static DxfBounds UnionBounds(DxfBounds a, DxfBounds b) noexcept;

    /**
     * @brief Bounds stored points in one pass without allocating a converted copy.
     * @param points Input coordinates subject to the 64 MiB record budget.
     * @return Finite limits or no value for empty, invalid or oversized input.
     */
    [[nodiscard]] static std::optional<DxfBounds> PointBounds(
        std::span<const glm::dvec2> points) noexcept;

    /**
     * @brief Encloses a complete circle with outward rounding.
     * @param center Circle center.
     * @param radius Positive radius.
     * @return The enclosure or no value if a bound cannot be represented.
     */
    [[nodiscard]] static std::optional<DxfBounds> SupportingCircle(
        glm::dvec2 center,
        double     radius) noexcept;

    /**
     * @brief Encloses the full supporting ellipse even for a trimmed interval.
     * @param center Ellipse center.
     * @param major Major radius vector.
     * @param ratio Radius ratio in (0, 1].
     * @param start First native parameter.
     * @param end Last native parameter.
     * @return Outward bounds or no value for invalid input or overflow.
     */
    [[nodiscard]] static std::optional<DxfBounds> EllipseBounds(
        glm::dvec2 center,
        glm::dvec2 major,
        double     ratio,
        double     start,
        double     end) noexcept;

    /**
     * @brief Reconstructs an oriented circular edge from its chord and signed bulge.
     * @param from Departing vertex.
     * @param to Arriving vertex.
     * @param bulge Signed tangent of one quarter of the sweep.
     * @return An arc for nonzero bulges up to a semicircle or no value.
     */
    [[nodiscard]] static std::optional<CircularArc>
    BulgeArc(glm::dvec2 from, glm::dvec2 to, double bulge) noexcept;

    /**
     * @brief Collects endpoints and cardinal extrema in angular order from the positive X axis.
     * @param from Departing vertex.
     * @param to Arriving vertex.
     * @param bulge Signed outgoing bulge, zero for a line.
     * @return Up to six points in fixed storage or no value if the arc is invalid.
     */
    [[nodiscard]] static std::optional<DxfEdgePoints>
    BulgedEdgePoints(glm::dvec2 from, glm::dvec2 to, double bulge) noexcept;
};
}

#endif
