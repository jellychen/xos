/**
 * @file convex-hull.h
 * @brief Indexed convex boundary of an unordered point cloud.
 */

#ifndef TS_BVH_CONVEX_HULL_H
#define TS_BVH_CONVEX_HULL_H

#include <array>
#include <span>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS {

/**
 * @brief Accumulates points and publishes compact hull geometry after Calc.
 * @details Empty input has no hull. Points and lines have no triangles. A planar cloud
 * yields a single triangulated polygon and spatial inputs yield outward-facing triangles.
 */
class ConvexHull final {
public:

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    ConvexHull* GetPtr() noexcept {
        return this;
    }

    /**
     * @brief Discards the current contents.
     */
    void Clear() noexcept;

    /**
     * @brief Adds the point.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void AddPoint(float x, float y, float z);

    /**
     * @brief Adds the point.
     * @param point Point in model coordinates.
     */
    void AddPoint(const glm::vec3& point);

    /**
     * @brief Adds the point XYZ.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void AddPointXYZ(float x, float y, float z);

    /**
     * @brief Retrieves the calc of the convex hull.
     * @return True if the requested operation succeeds.
     */
    bool Calc();

    /**
     * @brief Provides the vertices in storage or incident order.
     * @return Vertices.
     */
    [[nodiscard]] std::span<const glm::vec3> Vertices() const noexcept {
        return vertices_;
    }

    /**
     * @brief Provides the faces in storage or incident order.
     * @return Range borrowing the stored faces.
     */
    [[nodiscard]] std::span<const std::array<size_t, 3>> Faces() const noexcept {
        return faces_;
    }

    /**
     * @brief Retrieves the hull vertices count.
     * @return Number of get hull vertices in the active range.
     */
    [[nodiscard]] size_t GetHullVerticesCount() const noexcept {
        return vertices_.size();
    }

    /**
     * @brief Retrieves the hull faces count.
     * @return Number of get hull faces in the active range.
     */
    [[nodiscard]] size_t GetHullFacesCount() const noexcept {
        return faces_.size();
    }

    /**
     * @brief Retrieves the hull vertex.
     * @param index Zero-based element index.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return True if a matching element was found.
     */
    [[nodiscard]] bool GetHullVertex(size_t index, float* x, float* y, float* z) const noexcept;

    /**
     * @brief Retrieves the hull vertex.
     * @param index Zero-based element index.
     * @param position Position in model coordinates.
     * @return True if a matching element was found.
     */
    [[nodiscard]] bool GetHullVertex(size_t index, float position[3]) const noexcept;

    /**
     * @brief Retrieves the hull face.
     * @param index Zero-based element index.
     * @param indices Ordered index buffer.
     * @return True if a matching element was found.
     */
    [[nodiscard]] bool GetHullFace(size_t index, size_t indices[3]) const noexcept;

private:

    /**
     * @brief Input in storage order.
     */
    std::vector<glm::vec3> input_;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<glm::vec3> vertices_;

    /**
     * @brief Polygon data in face order.
     */
    std::vector<std::array<size_t, 3>> faces_;
};
}

#endif
