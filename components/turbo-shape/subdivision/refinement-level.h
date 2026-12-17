/**
 * @file refinement-level.h
 * @brief Stores the stencils and directed edge order of one Catmull-Clark level.
 */

#ifndef TS_SUBDIVISION_REFINEMENT_LEVEL_H
#define TS_SUBDIVISION_REFINEMENT_LEVEL_H

#include "mem-position-v3-f32.h"
#include "subdivision-channels.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace XOS::TS::Parallel::Detail {

/**
 * @brief Stores one immutable connectivity level, reusable for animated control positions.
 */
class RefinementLevel final {
public:

    using Index = uint32_t;
    using Pair  = std::array<Index, 2>;

    /**
     * @brief Builds face, edge and vertex neighborhoods and the child quad indices.
     * @param count Number of parent points.
     * @param sizes Number of corners per parent face.
     * @param corners Contiguous parent loops.
     * @param edgeOrder Directed order inherited from the preceding level, empty at level zero.
     * @param starts First incident face for each parent vertex and edge, advanced in place.
     * @param output Destination for one child quad per parent corner.
     * @param childOrder Optional edge order for the next refinement.
     * @return False on invalid topology or unrepresentable indices.
     */
    bool Build(
        Index                  count,
        std::span<const Index> sizes,
        std::span<const Index> corners,
        std::span<const Pair>  edgeOrder,
        std::vector<Index>&    starts,
        std::span<Index>       output,
        std::vector<Pair>*     childOrder);

    /**
     * @brief Evaluates all stencils, computing face points before dependent edges and vertices.
     * @param input Parent positions in topology order.
     * @param output Storage for vertex, face and edge points in that order.
     * @param parallel Allows independent batches on the shared pool.
     */
    void Evaluate(const PositionV3F32* input, PositionV3F32* output, bool parallel) const;

    /**
     * @brief Interpolates optional UV domains independently from smooth geometry.
     * @param input Packed parent vertex and corner samples.
     * @param output Replaced after successful evaluation.
     * @param parallel Allow independent ranges to run on the shared pool.
     * @return False if either input domain is malformed.
     */
    [[nodiscard]] bool
    InterpolateUV(const SubdivisionUV& input, SubdivisionChannels& output, bool parallel) const;

    /**
     * @brief Retrieves the output size of the refinement level.
     * @return Output size.
     */
    [[nodiscard]] Index OutputSize() const noexcept {
        return vertex_count_ + static_cast<Index>(face_offsets_.size() - 1 + edges_.size());
    }

private:

    /**
     * @brief Identifies an undirected edge in a surface mesh.
     */
    struct Edge {
        /**
         * @brief Ends.
         */
        Pair ends_;

        /**
         * @brief Polygon data in face order.
         */
        Pair faces_{UINT32_MAX, UINT32_MAX};
    };

    /**
     * @brief Number of vertex entries.
     */
    Index vertex_count_ = 0;

    /**
     * @brief Face offsets in storage order.
     */
    std::vector<Index> face_offsets_;

    /**
     * @brief Corner indices in polygon order.
     */
    std::vector<Index> corners_;

    /**
     * @brief Edges in storage order.
     */
    std::vector<Edge> edges_;

    /**
     * @brief Incident offsets in storage order.
     */
    std::vector<Index> incident_offsets_;

    /**
     * @brief Incident in storage order.
     */
    std::vector<Pair> incident_;

    /**
     * @brief Boundary in storage order.
     */
    std::vector<Pair> boundary_;
};
}

#endif
