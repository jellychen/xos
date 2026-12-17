/**
 * @file manifold.h
 * @brief Shape-preserving conversion from indexed triangle corners to oriented vertex fans.
 */

#ifndef TS_TRIS_MANIFOLD_H
#define TS_TRIS_MANIFOLD_H

#include "manifold-report.h"
#include "tris.h"

namespace XOS::TS {

/**
 * @brief Stateless triangle diagnostics and topology-only repair with vertex provenance.
 */
class TrisManifold final {
public:

    /**
     * @brief Finds singular edges and vertex fans including boundary pinches.
     * @param input Mesh borrowed for this call. An empty index buffer implies sequential triples.
     * @return Diagnostics in source index space.
     */
    [[nodiscard]] static TrisManifoldReport Inspect(const Tris& input);

    /**
     * @brief Splits incompatible fans without moving a corner, flipping or deleting a triangle.
     * @param input Read-only triangle mesh.
     * @param sourceVertices Optional output mapping each new vertex to the source vertex.
     * @param requireClosed Reject an output with any remaining open seam.
     * @return Audited independent triangle mesh, or null with both arguments unchanged.
     * @details Splitting preserves the original point set of every triangle exactly. Coincident
     * sheets may still touch geometrically. Use the surface doctor before solid export.
     */
    [[nodiscard]] static std::shared_ptr<Tris> Split(
        const Tris&            input,
        std::vector<uint32_t>* sourceVertices = nullptr,
        bool                   requireClosed  = false);

    /**
     * @brief Removes redundant collapsed triangles and splits incompatible vertex fans.
     * @param input Immutable source triangles.
     * @param sourceVertices Optional source vertex per output vertex.
     * @param sourceFaces Optional source face per retained triangle, in input order.
     * @param requireClosed Reject open output.
     * @return An independent mesh, or null without changing either mapping.
     * @details A zero-area triangle can be removed only when its complete point or segment
     * already exists on a retained triangle. No vertex is moved to force a repair.
     */
    [[nodiscard]] static std::shared_ptr<Tris> Repair(
        const Tris&            input,
        std::vector<uint32_t>* sourceVertices = nullptr,
        std::vector<uint32_t>* sourceFaces    = nullptr,
        bool                   requireClosed  = false);
};

}

#endif
