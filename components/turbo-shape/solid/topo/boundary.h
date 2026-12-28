/**
 * @file boundary.h
 * @brief Stores exact shell incidence independently of render triangles.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_BOUNDARY_H
#define TS_SOLID_TOPO_BOUNDARY_H

#include "edge-use.h"
#include "face.h"
#include "inspection.h"
#include "loop.h"
#include "planar-seams.h"
#include "trim-geometry.h"

#include <memory>
#include <vector>

namespace XOS::TS::Solid {

class Body;
class HeldKernel;

/**
 * @brief One connected shell with dense zero-based indices valid within its snapshot.
 * @details Edge endpoints are the start vertices of the two opposite uses. No triangulation
 * diagonals or auxiliary connections are part of this representation.
 */
struct Boundary {
    /**
     * @brief World vertices and pairs of opposite directed use indices per undirected edge.
     */
    std::vector<glm::dvec3> vertices_;
    std::vector<glm::uvec2> edges_;

    /**
     * @brief Directed edge occurrences grouped by loop, loops by face and outward faces.
     */
    std::vector<EdgeUse> uses_;
    std::vector<Loop>    loops_;
    std::vector<Face>    faces_;

    /**
     * @brief Native supports and spatial curves shared between snapshot copies when present.
     */
    std::shared_ptr<const TrimGeometry> geometry_;

    /**
     * @brief Optional original planar trims and the tolerance of each sewn vertex.
     */
    std::shared_ptr<const Detail::PlanarSeams> seams_;

    /**
     * @brief Evaluates the shared spatial edge in its stored positive direction.
     * @param edge Edge index.
     * @param fraction Normalized parameter in [0,1], independent of face winding.
     * @return World position, empty on invalid input.
     */
    [[nodiscard]] std::optional<glm::dvec3> EdgePoint(std::size_t edge, double fraction)
        const noexcept;

    /**
     * @brief Evaluates an oriented trim in its supporting surface's own parameters.
     * @param use Directed edge-use index.
     * @param fraction Fraction of the native edge parameter along this use.
     * @return Native UV on success. Two sides at a collapsed pole can have different UVs.
     */
    [[nodiscard]] std::optional<glm::dvec2> TrimPoint(std::size_t use, double fraction)
        const noexcept;

    /**
     * @brief Lifts surface coordinates to the exact native support.
     * @param face Face index.
     * @param uv Parameter pair, without clipping to the face loops.
     * @return World position on success.
     */
    [[nodiscard]] std::optional<glm::dvec3> FacePoint(std::size_t face, glm::dvec2 uv)
        const noexcept;

    /**
     * @brief Checks closed cycles, reciprocal edge pairs, one vertex fan and shell connectivity.
     * @return True for a connected oriented topological two-manifold. Does not test geometry.
     */
    [[nodiscard]] bool IsClosedManifold() const;

    /**
     * @brief Locates short edges and measures the three-dimensional residual of face trims.
     * @param level Full shell recheck by default.
     * @param shortEdge Optional advisory length threshold in model units.
     * @param tolerance Maximum trim gap. Defaults to the stored edge tolerance or 1e-7.
     * @return Report whose indices refer to this boundary.
     */
    [[nodiscard]] Inspection Check(
        CheckLevel            level     = CheckLevel::ALL,
        double                shortEdge = 0.,
        std::optional<double> tolerance = std::nullopt) const;

private:

    friend class HeldKernel;

    /**
     * @brief Retains the independently rebuilt body when importing a boundary.
     * @param level Requested inspection depth.
     * @param shortEdge Advisory length threshold.
     * @param tolerance Optional trim agreement limit.
     * @param rebuilt Optional full reconstruction destination, untouched on failure.
     * @return Inspection with indices in this boundary.
     */
    [[nodiscard]] Inspection Inspect(
        CheckLevel            level,
        double                shortEdge,
        std::optional<double> tolerance,
        Body*                 rebuilt) const;
};

}

#endif
