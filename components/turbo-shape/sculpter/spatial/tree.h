/**
 * @file tree.h
 * @brief Mutable point hierarchy for overlapping mirror footprints on fixed topology.
 */

#ifndef TS_SCULPTER_SPATIAL_TREE_H
#define TS_SCULPTER_SPATIAL_TREE_H

#include "sculpter/geo/geometry.h"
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
    explicit VertexTree(const SculptMesh& mesh);

    /** @brief Connectivity shared by all bounds versions until the next refinement. */
    [[nodiscard]] const std::shared_ptr<const Rings>& Topology() const {
        return rings_;
    }

    /**
     * @brief Reuse the original Morton order when preparing a fixed-topology display.
     * @return Shared order, or empty after refinement appended new vertex slots.
     */
    [[nodiscard]] std::shared_ptr<const std::vector<Surface::Vertex>> Order() const noexcept {
        return extra_roots_.empty() ? order_ : nullptr;
    }

    /**
     * @brief Spatial interval and conservative brush membership for up to eight tips.
     * @details A candidate bit permits testing. An inside bit guarantees every
     * vertex in the interval is strictly inside that sphere.
     */
    struct Range {
        size_t       first_, end_;
        std::uint8_t candidates_, inside_;
    };

    /**
     * @brief Find the first closest vertex in the original spatial order.
     * @param mesh Immutable positions matching this tree.
     * @param center Reflected brush center in model space.
     * @param radius Strict inclusion radius in model units.
     * @return Invalid if the sphere is empty or the tree contains appended roots.
     */
    [[nodiscard]] Surface::Vertex
    Nearest(const SculptMesh& mesh, const glm::dvec3& center, double radius) const;

    /**
     * @brief Collect contiguous blocks touching at least one sphere, in permutation order.
     * @param centers Brush centers, including reflections in the same model frame.
     * @param radius Shared sphere radius in model units.
     * @param blockSize Number of spatial slots per block.
     * @param limit Maximum number of slots for this query.
     * @param ranges Receives sorted, disjoint half-open intervals.
     * @param visited Receives tree nodes in parent-first order for refitting.
     * @return Total slots or zero when the general query is required.
     * @details Callers still test the original positions for partially covered spheres.
     * A joined interval can span empty space between two visited leaves.
     */
    [[nodiscard]] size_t GatherBlocks(
        std::span<const glm::dvec3> centers,
        double                      radius,
        size_t                      blockSize,
        size_t                      limit,
        std::vector<Range>&         ranges,
        std::vector<size_t>&        visited) const;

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
        const SculptMesh&           mesh,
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
    void Refit(const SculptMesh& mesh, std::span<const size_t> visited, double longestSquared);

    /**
     * @brief Extends the hierarchy with consecutively appended refinement vertices.
     * @param mesh Refined mesh retaining all previous vertex slots.
     * @param first First appended slot.
     * @param longestSquared Longest squared edge length of the new triangles.
     */
    void Append(const SculptMesh& mesh, size_t first, double longestSquared);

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
    void Partition(const SculptMesh& mesh, size_t node, size_t begin, size_t end);

    /**
     * @brief Recomputes the bounds from the current vertices or the two child boxes.
     * @param mesh Geometry with unchanged vertex handles.
     * @param node Index updated after both children.
     */
    void Update(const SculptMesh& mesh, size_t node);

    /**
     * @brief Recompute a leaf in a page already owned by the caller.
     * @param mesh Immutable position source.
     * @param entry Nonempty leaf, uniquely assigned to this worker.
     */
    void UpdateLeaf(const SculptMesh& mesh, Node& entry) const;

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
    std::shared_ptr<const Rings> rings_;
    size_t                       original_slots_ = 0;
    std::vector<size_t>          extra_roots_;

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
