/**
 * @file vertex-tree.h
 * @brief Mutable point hierarchy for overlapping mirror footprints on fixed topology.
 */

#ifndef TS_SCULPTER_VERTEX_TREE_H
#define TS_SCULPTER_VERTEX_TREE_H

#include "geometry.h"
#include "base/mem/cow-segments-container.h"

#include <cstdint>
#include <span>
#include <utility>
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
     * @brief Live vertex and the mask of spheres containing it, in stable tree order.
     */
    using Candidate = std::pair<Surface::Vertex, std::uint8_t>;

    /**
     * @brief Collects each vertex at most once across all mirror copies.
     * @param mesh Geometry matching this index.
     * @param centers Reflected tip centers in model coordinates.
     * @param radius Positive query radius.
     * @param axes Optional unit axes for projected grabs.
     * @param hits Reusable output buffer held outside history.
     * @param visited Nodes to refit after an accepted deformation.
     */
    void Gather(
        const Surface::Mesh&        mesh,
        std::span<const glm::dvec3> centers,
        double                      radius,
        std::span<const glm::dvec3> axes,
        std::vector<Candidate>&     hits,
        std::vector<size_t>&        visited) const;

    /**
     * @brief Updates only intersected leaves and their ancestors.
     * @param mesh Surface with the final positions.
     * @param visited Parent-first node indices from Gather.
     * @param longestSquared Maximum squared edge length in the edited patch.
     */
    void Refit(const Surface::Mesh& mesh, std::span<const size_t> visited, double longestSquared);

    /**
     * @brief Extends the hierarchy with consecutively appended refinement vertices.
     * @param mesh Refined mesh retaining all previous vertex slots.
     * @param first First appended slot.
     * @param longestSquared Longest squared edge length of the new triangles.
     */
    void Append(const Surface::Mesh& mesh, size_t first, double longestSquared);

    /**
     * @brief Bounds the distance of an edge midpoint from either endpoint.
     * @return Half the largest observed edge length in this branch.
     */
    [[nodiscard]] double MidpointReach() const noexcept {
        return 0.5 * std::sqrt(longest_squared_);
    }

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
         * @brief Left child for a branch or first logical permutation slot for a leaf.
         */
        size_t first_ = 0;

        /**
         * @brief Positive vertex count for leaves, zero for internal nodes.
         */
        size_t count_ = 0;

        /**
         * @brief Right child of an internal node. Appended siblings need not be consecutive.
         */
        size_t right_ = 0;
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
     * @brief Original slot extent and a binary forest of appended vertex ranges.
     * @details A nonzero root at level i covers 2^i leaves. Zero is the original root.
     */
    size_t              original_slots_ = 0;
    std::vector<size_t> extra_roots_;

    /**
     * @brief Conservative upper bound shared by mirrored midpoint queries.
     */
    double longest_squared_ = 0;

    /**
     * @brief Translates appended logical slots without copying the original permutation.
     * @param index Logical vertex offset.
     * @return Source or appended handle.
     */
    [[nodiscard]] Surface::Vertex At(size_t index) const {
        return index < order_->size() ? (*order_)[index]
                                      : Surface::Vertex(original_slots_ + (index - order_->size()));
    }
};

}

#endif
