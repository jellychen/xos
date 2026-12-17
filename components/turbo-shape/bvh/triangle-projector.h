/**
 * @file triangle-projector.h
 * @brief Projects repair and remeshing samples onto the original triangle surface.
 */

#ifndef TS_BVH_TRIANGLE_PROJECTOR_H
#define TS_BVH_TRIANGLE_PROJECTOR_H

#include "box-tree.h"

namespace XOS::TS::Detail {

/**
 * @brief Borrows immutable point and triangle buffers for the lifetime of a search tree.
 */
class TriangleProjector final {
public:

    using Triangle = std::array<glm::dvec3, 3>;

    /**
     * @brief Initializes the triangle projector from the supplied parameters.
     * @param points Points in model coordinates.
     * @param indices Ordered index buffer.
     */
    TriangleProjector(std::span<const glm::vec3> points, std::span<const uint32_t> indices);

    /**
     * @brief Computes the face result for spatial queries.
     * @param index Zero-based element index.
     * @return Computed triangle.
     */
    [[nodiscard]] Triangle Face(size_t index) const;

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    [[nodiscard]] size_t Count() const noexcept {
        return indices_.size() / 3;
    }

    /**
     * @brief Projects a model-space point onto the target geometry.
     * @param point Point in model coordinates.
     * @param face Face to process or null when omitted.
     * @return Projected point in the target coordinate frame.
     */
    [[nodiscard]] glm::dvec3 Project(const glm::dvec3& point, size_t* face = nullptr) const;

    /**
     * @brief Returns the spatial limits of the indexed geometry.
     * @return Borrowed extents reference, valid while the underlying storage is unchanged.
     */
    [[nodiscard]] const Bounds& Extents() const noexcept {
        return extents_;
    }

private:

    /**
     * @brief Point coordinates in model space.
     */
    std::span<const glm::vec3> points_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::span<const uint32_t> indices_;

    /**
     * @brief Extents.
     */
    Bounds extents_;

    /**
     * @brief Tree.
     */
    BoxTree tree_;
};

}

#endif
