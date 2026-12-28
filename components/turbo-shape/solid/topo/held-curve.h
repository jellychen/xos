/**
 * @file held-curve.h
 * @brief Retains a native edge for repeated exact point and tangent queries.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore edge queries. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_HELD_CURVE_H
#define TS_SOLID_TOPO_HELD_CURVE_H

#include "edge-exact.h"

namespace XOS::TS::Solid {

namespace Detail {
struct SeamLine;
}

class Body;

/**
 * @brief Immutable edge snapshot returned by Body::EdgeCurve, safe across edits and undo.
 * @details Implicit edges keep both endpoints. Spline edges share the immutable trim storage.
 */
class HeldCurve {
public:

    /**
     * @brief Reads the original edge parameter domain.
     * @return Start and end parameters in increasing order.
     */
    [[nodiscard]] glm::dvec2 Interval() const noexcept;

    /**
     * @brief Samples the original curve without converting the parameter to a fraction.
     * @param t Parameter in Interval().
     * @return Exact position or no value outside the interval or at a pole.
     */
    [[nodiscard]] std::optional<glm::dvec3> Point(double t) const noexcept;

    /**
     * @brief Computes the unit direction of increasing parameter.
     * @param t Parameter in Interval().
     * @return Direction or no value for an invalid parameter or a vanishing derivative.
     */
    [[nodiscard]] std::optional<glm::dvec3> Tangent(double t) const noexcept;

    /**
     * @brief Classifies the edge using its stored representation and analytic circle test.
     * @return Native geometry family. Unlabelled conics retain their spline representation.
     */
    [[nodiscard]] EdgeKind Kind() const noexcept;

    /**
     * @brief Queries the oriented center, radius and sweep of a circular edge.
     * @return Circle data with angles in radians or no value if recognition fails.
     */
    [[nodiscard]] std::optional<SpatialArc> Circle() const noexcept;

    /**
     * @brief Returns an independently retained exchange value without resampling.
     * @return Named geometry, optional original spline form and parameter interval.
     */
    [[nodiscard]] EdgeExact Exact() const noexcept;

private:

    friend class Body;

    /**
     * @brief Allows creation only from a validated source edge.
     */
    HeldCurve() = default;

    /**
     * @brief Positions on the supporting line for implicit straight segments.
     */
    SpatialLine line_{glm::dvec3(0.), glm::dvec3(0.)};

    /**
     * @brief Aliasing handle to a stored native curve, absent for implicit segments.
     */
    std::shared_ptr<const Curve> spline_;

    /**
     * @brief Aliasing handle to the parameter intervals of a retained straight segment.
     */
    std::shared_ptr<const Detail::SeamLine> span_;
};

}

#endif
