/**
 * @file drop-iso.h
 * @brief Detects a spatial spline following a surface parameter direction.
 */

#ifndef TS_SOLID_QUERY_DROP_ISO_H
#define TS_SOLID_QUERY_DROP_ISO_H

#include "solid/curve/curve.h"
#include "solid/surface/tensor-evaluator.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Linear UV trim and maximum sampled normal offset and lateral deviation.
 */
struct DropIso {
    Curve  line_;
    double distance_, deviation_;

    /**
     * @brief Tests a constant-speed isoparametric drop on a regular polynomial chart.
     * @param patch Surface evaluation cache.
     * @param edge Original spatial spline.
     * @param interval Active curve interval.
     * @param start Initial projection in surface parameters.
     * @param low Lower UV bound.
     * @param high Upper UV bound.
     * @param approximation Spatial deviation limit.
     * @return A line on the original interval or no value if a regular walk is needed.
     */
    [[nodiscard]] static std::optional<DropIso> Find(
        TensorEvaluator& patch,
        const Curve&     edge,
        glm::dvec2       interval,
        glm::dvec2       start,
        glm::dvec2       low,
        glm::dvec2       high,
        double           approximation);

    /**
     * @brief Tests the other side of a natural seam for an axis-aligned linear trim.
     * @param patch Polynomial support of the first projection.
     * @param edge Spatial spline already projected onto the boundary.
     * @param line First linear UV projection on the original curve interval.
     * @param approximation Spatial tolerance for closure and projection.
     * @return Opposite linear trim, excluding short or unconfirmed seams.
     */
    [[nodiscard]] static std::optional<DropIso>
    Opposite(TensorEvaluator& patch, const Curve& edge, const Curve& line, double approximation);

    /**
     * @brief Selected side, normal evaluation parameters and cross-boundary angles in line order.
     */
    struct Seam {
        bool       opposite_;
        glm::dvec2 parameter_;
        glm::dvec2 angles_;
    };

    /**
     * @brief Selects a directed seam by the interior binormal of the upward face.
     * @param patch Polynomial support.
     * @param edge Original spatial edge.
     * @param first Initial UV line on the active edge interval.
     * @param second Confirmed opposite isoparametric line.
     * @param reversed Whether the edge use opposes its curve.
     * @param tolerance Spatial point search tolerance.
     * @return Selected seam on a regular polynomial chart or no value on failure.
     */
    [[nodiscard]] static std::optional<Seam> SelectSeam(
        TensorEvaluator& patch,
        const Curve&     edge,
        const Curve&     first,
        const Curve&     second,
        bool             reversed,
        double           tolerance);
};

}

#endif
