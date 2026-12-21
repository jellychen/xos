/**
 * @file step-rim.h
 * @brief Synchronizes angular subdivisions on opposite circular STEP boundaries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_STEP_RIM_H
#define TS_SOLID_IO_STEP_RIM_H

#include "step-space.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief An oriented arc chain. Pairs hold a vertex and its outgoing edge ID.
 * The final pair carries the endpoint and the source circle ID for subdivision.
 */
using RimChain = std::vector<glm::uvec2>;
using RimCuts  = std::unordered_map<unsigned, RimChain>;

/**
 * @brief Circular boundary starting at a wall seam and following increasing common longitude.
 */
struct StepRim {
    /**
     * @brief Local vertices, outgoing edge and circle IDs, including the repeated seam vertex.
     */
    std::vector<unsigned> vertices_, edges_, circles_;

    /**
     * @brief Radian stations measured around the wall axis and a matching circular frame.
     */
    std::vector<double> angles_;
    PlaneForm           frame_;
    double              radius_ = 0.;

    /**
     * @brief Resolves every original vertex in an increasing angular coordinate.
     * @param space Borrowed frame decoder.
     * @param axis Oriented unit normal shared by both rim traversals.
     * @param points Checked shell vertices.
     * @return True for one complete monotonic turn.
     */
    [[nodiscard]] bool
    Measure(const StepSpace& space, const glm::dvec3& axis, std::span<const glm::dvec3> points);

    /**
     * @brief Inserts missing vertices and records the subdivision of each shared edge.
     * @param stations Ordered union of both rim angles including zero and a full turn.
     * @param keys Unused edge identities assigned to additional arcs.
     * @param points Shared shell vertices, extended at new stations.
     * @param cuts Deferred changes to the opposite cap and its exact spatial curves.
     * @return True for a complete corresponding set of vertices and edges.
     */
    [[nodiscard]] bool Refine(
        std::span<const double>   stations,
        std::span<const unsigned> keys,
        std::vector<glm::dvec3>&  points,
        RimCuts&                  cuts);
};

/**
 * @brief Splits original curves and their cap uses with the same new IDs as the wall.
 * @param space Borrowed source circle resolver.
 * @param cuts Subdivision plan keyed by original edge.
 * @param points Final shared positions.
 * @param curves Candidate spatial curves, subdivided in native parameter order.
 * @param faces Candidate faces with plane and hole rings.
 * @param ids Flattened outgoing edge identifiers per face.
 * @return False on a missing neighbor or an off-curve split.
 */
[[nodiscard]] bool ApplyRimCuts(
    const StepSpace&                 space,
    const RimCuts&                   cuts,
    std::span<const glm::dvec3>      points,
    std::vector<CurveEdge>&          curves,
    std::span<PlanarFace>            faces,
    std::span<std::vector<unsigned>> ids);
}

}

#endif
