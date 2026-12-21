/**
 * @file edge-exact.h
 * @brief Carries a named edge and its unmodified parameter representation.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore edge queries. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_EDGE_EXACT_H
#define TS_SOLID_TOPO_EDGE_EXACT_H

#include "solid/curve/segment.h"

#include <memory>
#include <variant>

namespace XOS::TS::Solid {

/**
 * @brief Geometry available from a retained native edge.
 */
enum class EdgeKind {
    /**
     * @brief One straight segment.
     */
    LINE,
    /**
     * @brief Degree-one spline with multiple consecutive segments.
     */
    POLYLINE,
    /**
     * @brief Rational quadratic passing the native analytic circle test.
     */
    CIRCLE,
    /**
     * @brief General polynomial or rational B-spline.
     */
    SPLINE
};

/**
 * @brief Describes an edge independently of the lifetime of its source body.
 */
struct EdgeExact {
    /**
     * @brief Endpoints, oriented circle or immutable spline with its native parameters.
     */
    std::variant<SpatialLine, SpatialArc, std::shared_ptr<const Curve>> curve_;

    /**
     * @brief Exact parameter form of an analytically labelled spline, otherwise empty.
     */
    std::shared_ptr<const Curve> form_;

    /**
     * @brief Increasing edge range on the parameter form, or on the named curve.
     */
    glm::dvec2 interval_{0., 1.};

    /**
     * @brief Gets the authoritative parameter spline, even for a recognized circle.
     * @return Shared form or an empty handle for an implicit unit-interval segment.
     */
    [[nodiscard]] std::shared_ptr<const Curve> Parameters() const noexcept {
        if (const auto* spline = std::get_if<std::shared_ptr<const Curve>>(&curve_)) {
            return *spline;
        }
        return form_;
    }
};

}

#endif
