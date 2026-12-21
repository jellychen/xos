/**
 * @file occlusion.h
 * @brief Model-space triangle BVH for point visibility and closest world-space ray hits.
 */

#ifndef TS_OCCLUSION_OCCLUSION_H
#define TS_OCCLUSION_OCCLUSION_H

#include "arena.h"
#include "view.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace XOS::TS {
namespace Detail {
struct OcclusionNode;
}

/**
 * @brief Selects when the submitted local mesh becomes a traversable hierarchy.
 */
enum class OcclusionBuildMode {
    /**
     * @brief Finish all ordering and hierarchy work before Build returns.
     */
    EAGER,

    /**
     * @brief Own and validate the input now, then build on the first real query.
     */
    LAZY
};

/**
 * @brief Controls the spatial order used for consecutive four-triangle leaves.
 */
enum class OcclusionOrder {
    /**
     * @brief Keep compact triangle runs and sort spatially scattered imports.
     */
    AUTO,

    /**
     * @brief Skip sorting when the caller already supplies a spatial traversal.
     */
    INPUT,

    /**
     * @brief Sort all triangles by model-space Morton codes.
     */
    MORTON,

    /**
     * @brief Reuse the active face permutation for a deformation with unchanged face count.
     */
    REFIT
};

/**
 * @brief Caller-owned closest hit, written only when a ray intersects the mesh.
 */
struct OcclusionHit {
    /**
     * @brief World-space point on the closest intersected triangle.
     */
    glm::dvec3 position_;

    /**
     * @brief Unit world-space geometric normal following transformed vertex winding.
     */
    glm::dvec3 normal_;

    /**
     * @brief Euclidean distance from the ray origin in world units.
     */
    double distance_;

    /**
     * @brief Zero-based triangle number in the original index buffer.
     */
    std::uint32_t triangle_;
};

/**
 * @brief Build from local XYZ triples and query any number of independently movable views.
 * @details Build requires exclusive access. Const queries are reentrant.
 * @code
 * XOS::TS::Occlusion tree;
 * tree.Build(vertices, vertexCount, indices, triangleCount);
 * XOS::TS::OcclusionView view(modelToWorld, eye);
 * bool visible = tree.IsVisible(view, target);
 * @endcode
 */
class Occlusion final {
public:

    /**
     * @brief Creates an empty scene with no allocated storage.
     */
    Occlusion() noexcept;

    /**
     * @brief Preallocates an empty hierarchy for a known maximum workload.
     * @param capacity Triangle capacity to reserve, zero for deferred allocation.
     * @throws std::length_error If the requested arrays exceed the supported range.
     * @throws std::bad_alloc If the requested storage cannot be allocated.
     */
    explicit Occlusion(std::size_t capacity);

    /**
     * @brief Releases the shared storage of the hierarchy and geometry arrays.
     */
    ~Occlusion();

    /**
     * @brief Packs a validated triangle list into an owned, bottom-up four-way hierarchy.
     * @param vertices Borrowed packed XYZ floats, nullable only for an empty mesh.
     * @param vertexCount Number of three-float vertices.
     * @param indices Borrowed triples of zero-based indices, nullable for zero triangles.
     * @param triangleCount Number of triangles, each consuming three indices.
     * @param parallel Allow shared workers for large builds unless TS_SERIAL is enabled.
     * @param order Locality policy. REFIT requires the previous nonzero triangle count.
     * @param mode LAZY defers spatial sorting and all node writes until traversal is needed.
     * @details Inputs may be released on return in either mode. An empty list clears the tree.
     * @throws std::invalid_argument For a refit size mismatch, missing inputs or invalid faces.
     * @throws std::length_error If the buffers exceed the supported address range.
     * @throws std::bad_alloc If growing the reusable storage fails.
     */
    void Build(
        const float*         vertices,
        std::size_t          vertexCount,
        const std::uint32_t* indices,
        std::size_t          triangleCount,
        bool                 parallel = true,
        OcclusionOrder       order    = OcclusionOrder::AUTO,
        OcclusionBuildMode   mode     = OcclusionBuildMode::EAGER);

    /**
     * @brief Checks whether a submitted mesh still awaits its first traversal setup.
     * @return True until shared range data is published. Later nodes remain demand-driven.
     */
    [[nodiscard]] bool IsBuildPending() const noexcept {
        return stage_.load(std::memory_order_acquire) != Stage::READY;
    }

    /**
     * @brief Counts completed four-way nodes without triggering any construction.
     * @return Zero before first use in lazy mode, the full count after an eager build.
     */
    [[nodiscard]] std::size_t BuiltNodeCount() const noexcept {
        return built_nodes_.load(std::memory_order_relaxed);
    }

    /**
     * @brief Returns the maximum number of nodes required by this active mesh.
     * @return Zero for an empty mesh. Unvisited lazy nodes are included in this count.
     */
    [[nodiscard]] std::size_t TotalNodeCount() const noexcept {
        return count_ ? std::size_t(root_) + 1 : 0;
    }

    /**
     * @brief Updates a shared vertex table and refits all boxes in the existing leaf order.
     * @param vertices Borrowed local XYZ triples, released by the caller after return.
     * @param vertexCount Vertex count used by the last successful build.
     * @param parallel Allow shared workers for large updates.
     * @return False without changes for empty or expanded meshes, or a different vertex count.
     * @throws std::invalid_argument For a null buffer or invalid referenced geometry.
     * @details Requires exclusive access. On false use Build with the source index buffer.
     */
    [[nodiscard]] bool
    RefitVertices(const float* vertices, std::size_t vertexCount, bool parallel = true);

    /**
     * @brief Reports the number of triangles in the last successful build.
     * @return Active triangle count, initially zero.
     */
    [[nodiscard]] std::size_t TriangleCount() const noexcept {
        return count_;
    }

    /**
     * @brief Reports the order actually used by the last successful build.
     * @return INPUT or MORTON after automatic selection, or REFIT after reusing a permutation.
     */
    [[nodiscard]] OcclusionOrder Order() const noexcept {
        return order_;
    }

    /**
     * @brief Reports owned buffer capacity, including space retained after smaller builds.
     * @return Number of bytes excluding allocator overhead and shared worker storage.
     */
    [[nodiscard]] std::size_t StorageBytes() const noexcept;

    /**
     * @brief Tests the open camera-to-target segment against both sides of each triangle.
     * @param view Cached camera and model transforms.
     * @param point Target in world coordinates.
     * @return True for an unobstructed target inside the optional frustum. Nonfinite points fail.
     */
    [[nodiscard]] bool IsVisible(const OcclusionView& view, glm::vec3 point) const noexcept;

    /**
     * @brief Writes one visibility byte per world point without allocating result storage.
     * @param view Cached camera and model transforms, borrowed until return.
     * @param points Packed XYZ floats in input order, disjoint from the output.
     * @param visible Caller-provided bytes, one per point, set to zero or one.
     * @param parallel Allow parallel execution of independent contiguous blocks.
     * @throws std::invalid_argument When the input does not contain three floats per output.
     */
    void Visibility(
        const OcclusionView&    view,
        std::span<const float>  points,
        std::span<std::uint8_t> visible,
        bool                    parallel = true) const;

    /**
     * @brief Finds the closest two-sided hit independently of the view's camera and clipping.
     * @param view Instance supplying the model transform.
     * @param origin Ray origin in world coordinates.
     * @param direction Nonzero world-space direction, normalization is optional.
     * @param hit Caller-owned result, unchanged on a miss.
     * @param maxDistance Inclusive world-space distance limit, positive infinity by default.
     * @return True for a hit in [0, maxDistance]. Invalid rays return false.
     */
    [[nodiscard]] bool Intersect(
        const OcclusionView& view,
        glm::vec3            origin,
        glm::vec3            direction,
        OcclusionHit&        hit,
        double               maxDistance = std::numeric_limits<double>::infinity()) const noexcept;

private:

    /**
     * @brief Publication state for a submitted mesh shared by concurrent const queries.
     */
    enum class Stage : std::uint8_t {
        /**
         * @brief Empty, eagerly built, or ready to expand individual nodes on demand.
         */
        READY,

        /**
         * @brief The next valid query may claim the deferred build.
         */
        PENDING,

        /**
         * @brief One querying thread owns the shared setup until it publishes the root range.
         */
        BUILDING
    };

    /**
     * @brief Prepares shared ranges once or waits for another reader to publish them.
     * @details Called only after an acquire load in IsBuildPending. Never borrows user input.
     */
    void PrepareRanges() const noexcept;

    /**
     * @brief Clips a world target and prepares its model-space visibility segment.
     * @param view Cached camera and instance transforms.
     * @param point World-space target.
     * @param origin Receives the local eye or near-plane position for accepted targets.
     * @param direction Receives the displacement ending at the target at parameter one.
     * @return False for nonfinite or clipped targets. A zero displacement is valid.
     */
    [[nodiscard]] static bool PrepareSegment(
        const OcclusionView& view,
        glm::vec3            point,
        glm::dvec3&          origin,
        glm::dvec3&          direction) noexcept;

    /**
     * @brief Partitions retained capacity or acquires one larger block before an overwrite.
     * @param count Validated positive triangle count.
     * @param words Number of 32-bit words needed in the geometry array.
     * @param retainIds Copy the active permutation when refitting into a larger array.
     * @throws std::bad_alloc If a larger block cannot be allocated.
     * @throws std::length_error If the combined layout overflows the addressable range.
     */
    void Reserve(std::size_t count, std::size_t words, bool retainIds);

    /**
     * @brief Sole owner of the aligned block containing nodes followed by geometry words.
     */
    Detail::Arena arena_;

    /**
     * @brief Borrowed ordinal and geometry ranges inside arena_, null before reservation.
     */
    std::uint32_t* data_ = nullptr;

    /**
     * @brief Borrowed four-way records at the beginning of arena_, null before reservation.
     */
    Detail::OcclusionNode* nodes_ = nullptr;

    /**
     * @brief Number of records in the current node slice, determining the geometry offset.
     */
    std::size_t node_capacity_ = 0;

    /**
     * @brief Number of retained shared vertices, zero for expanded or empty geometry.
     */
    std::size_t shared_vertices_ = 0;

    /**
     * @brief True when packed faces need the stored mapping back to source ordinals.
     */
    bool permuted_ = false;

    /**
     * @brief Active triangle count, zero when no root may be traversed.
     */
    std::uint32_t count_ = 0;

    /**
     * @brief Index of the last constructed node, meaningful only for a nonempty tree.
     */
    std::uint32_t root_ = 0;

    /**
     * @brief Resolved construction policy for performance diagnostics.
     */
    OcclusionOrder order_ = OcclusionOrder::INPUT;

    /**
     * @brief Lower corner of the validated input used for deferred Morton quantization.
     */
    glm::vec3 pending_low_{0};

    /**
     * @brief Upper corner of the validated input used for deferred Morton quantization.
     */
    glm::vec3 pending_high_{0};

    /**
     * @brief Whether the submitted build may use shared workers on first traversal.
     */
    bool pending_parallel_ = false;

    /**
     * @brief Release-publishes the retained ordering and coarse ranges to waiting readers.
     */
    mutable std::atomic<Stage> stage_{Stage::READY};

    /**
     * @brief Number of initialized four-way nodes, incremented once per successful expansion.
     */
    mutable std::atomic<std::uint32_t> built_nodes_{0};

    /**
     * @brief True for a mesh whose descendants are individually built during traversal.
     */
    bool lazy_ = false;
};

}

#endif
