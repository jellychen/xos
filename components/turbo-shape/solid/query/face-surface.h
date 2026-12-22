/**
 * @file face-surface.h
 * @brief Analytic face descriptors shared by axis and level queries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_FACE_SURFACE_H
#define TS_SOLID_QUERY_FACE_SURFACE_H

#include "solid/topo/rotation-axis.h"

namespace XOS::TS::Solid {

/**
 * @brief Supported non-trimmed analytic surface families.
 */
enum class FaceSurfaceKind {
    /**
     * @brief Plane through a point with a unit normal.
     */
    PLANE,

    /**
     * @brief Right circular cylinder.
     */
    CYLINDER,

    /**
     * @brief Cone specified at its apex.
     */
    CONE,

    /**
     * @brief Sphere about a centre.
     */
    SPHERE,

    /**
     * @brief Circular ring about an axis.
     */
    TORUS
};

/**
 * @brief World-space parameters independent of trims and parameterization.
 */
struct FaceSurface {
    /**
     * @brief Surface family.
     */
    FaceSurfaceKind kind_ = FaceSurfaceKind::PLANE;

    /**
     * @brief Plane point, axis origin, apex or centre.
     */
    glm::dvec3 origin_{};

    /**
     * @brief Unit axis or plane normal. Ignored for spheres.
     */
    glm::dvec3 axis_{0., 0., 1.};

    /**
     * @brief Cylinder or sphere radius, or the major radius of a torus.
     */
    double radius_ = 0.;

    /**
     * @brief Torus tube radius.
     */
    double minor_ = 0.;

    /**
     * @brief Cone half-angle in radians.
     */
    double half_angle_ = 0.;
};

/**
 * @brief Reads a plane or a certified analytic surface of revolution.
 * @param body Immutable snapshot.
 * @param face Zero-based face index.
 * @return Recognized support or no value.
 */
[[nodiscard]] std::optional<FaceSurface> AnalyticFace(const Body& body, std::size_t face);

/**
 * @brief Compares the underlying analytic surfaces over a finite box.
 * @param a First support.
 * @param b Second support.
 * @param tolerance Nonnegative model distance.
 * @param low Lower box corner.
 * @param high Upper box corner.
 * @return True when both definitions agree within the requested region.
 */
[[nodiscard]] bool SameSurface(
    const FaceSurface& a,
    const FaceSurface& b,
    double             tolerance,
    glm::dvec3         low,
    glm::dvec3         high) noexcept;

/**
 * @brief Compares exact labels or corresponding spline knots and poles without resampling.
 * @param a First face record.
 * @param b Second face record.
 * @param tolerance Maximum Euclidean control-point displacement.
 * @return True for matching records.
 */
[[nodiscard]] bool
SameExactSurface(const FaceExact& a, const FaceExact& b, double tolerance) noexcept;

/**
 * @brief Tests both origins and four offset stations against the opposite placement axis.
 * @param a First axis.
 * @param b Second axis.
 * @param tolerance Spatial tolerance.
 * @param reach Offset from each placement origin.
 * @return True if every distance is within tolerance.
 */
[[nodiscard]] bool
AreCoaxial(const RotationAxis& a, const RotationAxis& b, double tolerance, double reach) noexcept;

/**
 * @brief Tests the recorded rotation line of an analytic or placed revolved face.
 * @param face Exact face with original analytic label when available.
 * @param axis Proposed rotation line.
 * @param tolerance Spatial tolerance.
 * @param reach Distance used to test angular divergence.
 * @return True if the two lines are coaxial.
 */
[[nodiscard]] bool TurnsAbout(
    const FaceExact&    face,
    const RotationAxis& axis,
    double              tolerance,
    double              reach) noexcept;

/**
 * @brief Returns line meeting levels with the conservative torus envelope.
 * @param surface Analytic support.
 * @param plane Reference frame.
 * @param points World-space starting points.
 * @return Finite offsets in reference traversal order.
 */
[[nodiscard]] std::vector<double> ExtendedLevels(
    const FaceSurface&          surface,
    const PlaneForm&            plane,
    std::span<const glm::dvec3> points);

/**
 * @brief Intersects each normal line with the analytic support including actual torus roots.
 * @param surface Analytic support.
 * @param plane Reference frame.
 * @param points World-space starting points.
 * @return Finite offsets in reference traversal order.
 */
[[nodiscard]] std::vector<double> MeetingLevels(
    const FaceSurface&          surface,
    const PlaneForm&            plane,
    std::span<const glm::dvec3> points);

/**
 * @brief Intersects a single oriented line with the analytic support.
 * @param surface Analytic support.
 * @param axis Origin and direction of the line.
 * @return Signed distances or no value for an unusable axis.
 */
[[nodiscard]] std::optional<std::vector<double>> MeetingLevelsOnAxis(
    const FaceSurface&  surface,
    const RotationAxis& axis);

}

#endif
