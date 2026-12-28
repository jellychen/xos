/**
 * @file plane-loops.h
 * @brief Collects directed curve cycles for planar face construction.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_PLANE_LOOPS_H
#define TS_SOLID_CONSTRUCT_PLANE_LOOPS_H

#include "solid/curve/curve.h"
#include "solid/query/planar-chart.h"
#include "solid/topo/held-topology.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Temporary loop order, extrema and joining diagnostics for one construction.
 */
struct PlaneLoops {
    using Cycle = std::vector<std::pair<HeldTopology::Id, bool>>;
    /**
     * @brief Directed uses in original discovery order.
     */
    std::vector<Cycle> cycles_;

    /**
     * @brief Partner endpoint for each input start and end.
     */
    std::vector<unsigned> mate_;

    /**
     * @brief Shared surface corners and the unit parameter chart.
     */
    std::array<glm::dvec3, 4> corners_{};
    PlanarChart               chart_;

    /**
     * @brief Maximum geometric displacement incurred by projection and joining.
     */
    double residual_ = 0.;

    /**
     * @brief Orders endpoint pairs, accumulates oriented plane samples and fits the shared support.
     * @param edges Valid clamped spatial curves in input order.
     * @param support Optional fixed support for retrimming an existing sheet.
     * @return True when every curve belongs to one unambiguous planar cycle.
     */
    [[nodiscard]] bool Order(std::span<const Curve> edges, const PlanarChart* support = nullptr);
};
}

}

#endif
