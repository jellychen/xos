/**
 * @file vertex-tree.h
 * @brief Mutable point hierarchy for overlapping mirror footprints on fixed topology.
 */

#ifndef TS_SCULPTER_VERTEX_TREE_H
#define TS_SCULPTER_VERTEX_TREE_H

#include "geometry.h"
#include "base/mem/cow-segments-container.h"

#include <span>
#include <vector>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Splits live vertex handles once and refits only branches visited by a successful dab.
 */
class VertexTree final {
public:

    /**
     * @brief Constructs a balanced spatial partition over the live vertex slots.
     * @param mesh Nonempty validated surface borrowed during construction.
     */
    explicit VertexTree(const Surface::Mesh& mesh);

    /**
     * @brief Shares the immutable permutation and page directory, leaving query buffers empty.
     * @param other Index for a retained geometry snapshot.
     */
    VertexTree(const VertexTree& other) noexcept : nodes_(other.nodes_), order_(other.order_) {
    }

    /**
     * @brief Collects vertices in reflected spherical or cylindrical footprints once each.
     * @param mesh Current coordinates or the original grab geometry.
     * @param centers One center per mirrored copy.
     * @param radius Positive brush radius.
     * @param axes Optional unit projection axes, one per center for a cylindrical query.
     * @return Candidate handles valid until the next query.
     */
    [[nodiscard]] std::span<const Surface::Vertex> Gather(
        const Surface::Mesh&        mesh,
        std::span<const glm::dvec3> centers,
        double                      radius,
        std::span<const glm::dvec3> axes = {});

    /**
     * @brief Updates visited leaf bounds and ancestors from the applied deformation.
     * @param mesh Surface after the most recent query's vertex updates.
     */
    void Refit(const Surface::Mesh& mesh);

private:

    /**
     * @brief Bounding box and a vertex range for a leaf or a pair of consecutive child nodes.
     */
    struct Node {
        /**
         * @brief Inclusive model-space limits.
         */
        glm::dvec3 lower_{0.0}, upper_{0.0};

        /**
         * @brief First child for a branch or first vertex permutation slot for a leaf.
         */
        size_t first_ = 0;

        /**
         * @brief Positive vertex count for leaves, zero for internal nodes.
         */
        size_t count_ = 0;
    };

    /**
     * @brief Bisects the spatial permutation and stores the two children consecutively.
     * @param mesh Initial validated geometry.
     * @param node Index of the preallocated parent slot.
     * @param begin First included vertex slot.
     * @param end First excluded vertex slot.
     */
    void Partition(const Surface::Mesh& mesh, size_t node, size_t begin, size_t end);

    /**
     * @brief Recomputes the bounds from the current vertices or the two child boxes.
     * @param mesh Geometry with unchanged vertex handles.
     * @param node Index updated after both children.
     */
    void Update(const Surface::Mesh& mesh, size_t node);

    /**
     * @brief Parent nodes precede children for bottom-up refitting.
     */
    Base::Storage::CowSegmentsContainer<Node, 32> nodes_;

    /**
     * @brief Permutation of live vertices without deleted slots.
     */
    std::shared_ptr<const std::vector<Surface::Vertex>> order_;

    /**
     * @brief Traversal order of nodes intersecting the latest brush query.
     */
    std::vector<size_t> visited_;

    /**
     * @brief Reusable output storage shared by the query and the deformation phase.
     */
    std::vector<Surface::Vertex> hits_;
};

}

#endif
