/**
 * @file bvh.h
 * @brief Nearest surface and first-hit queries over indexed triangle objects.
 */

#ifndef TS_BVH_BVH_H
#define TS_BVH_BVH_H

#include "box-tree.h"
#include "base/math/spatial/ray.h"

#include <array>
#include <vector>

namespace XOS::TS {

/**
 * @brief Call BeginBuild, provide object geometry and Commit before concurrent read-only queries.
 */
class Bvh final {
public:

    /**
     * @brief Initializes the BVH with its default state.
     */
    Bvh() = default;

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Bvh* GetPtr() noexcept {
        return this;
    }

    /**
     * @brief Clears previous build state before accepting geometry.
     */
    void BeginBuild() noexcept;

    /**
     * @brief Constructs the vertex count.
     * @param objectIndex Object identifier in the scene.
     * @param verticesCount Number of stored vertices.
     */
    void ConstructVertexCount(int objectIndex, int verticesCount);

    /**
     * @brief Constructs the triangle count.
     * @param objectIndex Object identifier in the scene.
     * @param count Number of entries to process.
     */
    void ConstructTriangleCount(int objectIndex, int count);

    /**
     * @brief Updates the vertex XYZ.
     * @param objectIndex Object identifier in the scene.
     * @param vertexIndex Zero-based vertex index within its object.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void SetVertexXYZ(int objectIndex, int vertexIndex, float x, float y, float z);

    /**
     * @brief Updates the vertex.
     * @param objectIndex Object identifier in the scene.
     * @param vertexIndex Zero-based vertex index within its object.
     * @param position Position in model coordinates.
     */
    void SetVertex(int objectIndex, int vertexIndex, const float position[3]);

    /**
     * @brief Updates the vertex.
     * @param objectIndex Object identifier in the scene.
     * @param vertexIndex Zero-based vertex index within its object.
     * @param position Position in model coordinates.
     */
    void SetVertex(int objectIndex, int vertexIndex, const glm::vec3& position);

    /**
     * @brief Updates the triangle.
     * @param objectIndex Object identifier in the scene.
     * @param triangleIndex Zero-based triangle index within its object.
     * @param indices Ordered index buffer.
     */
    void SetTriangle(int objectIndex, int triangleIndex, const int indices[3]);

    /**
     * @brief Updates the triangle.
     * @param objectIndex Object identifier in the scene.
     * @param triangleIndex Zero-based triangle index within its object.
     * @param i0 Int used for this operation.
     * @param i1 Int used for this operation.
     * @param i2 Int used for this operation.
     */
    void SetTriangle(int objectIndex, int triangleIndex, int i0, int i1, int i2);

    /**
     * @brief Updates the triangle indices.
     * @param objectIndex Object identifier in the scene.
     * @param triangleIndex Zero-based triangle index within its object.
     * @param i0 Int used for this operation.
     * @param i1 Int used for this operation.
     * @param i2 Int used for this operation.
     */
    void SetTriangleIndices(int objectIndex, int triangleIndex, int i0, int i1, int i2);

    /**
     * @brief Submits the supplied work for execution.
     */
    void Commit();

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param ray Query ray in model coordinates.
     * @param closestPoint Closest point or null when omitted.
     * @param objectIndex Object identifier in the scene or null when omitted.
     * @return True if an intersection was found.
     */
    [[nodiscard]] bool Intersect(
        const Math3D::Ray& ray,
        glm::vec3*         closestPoint = nullptr,
        int*               objectIndex  = nullptr) const;

    /**
     * @brief Finds the nearest point on the indexed geometry.
     * @param position Position in model coordinates.
     * @param closestPoint Closest point or null when omitted.
     * @param objectIndex Object identifier in the scene or null when omitted.
     * @return True if a matching element was found.
     */
    [[nodiscard]] bool Closest(
        const glm::vec3& position,
        glm::vec3*       closestPoint = nullptr,
        int*             objectIndex  = nullptr) const;

private:

    /**
     * @brief Object for spatial queries.
     */
    struct Object {
        /**
         * @brief Vertex data in storage order.
         */
        std::vector<glm::vec3> vertices_;

        /**
         * @brief Triangle data in traversal order.
         */
        std::vector<std::array<int, 3>> triangles_;
    };

    /**
     * @brief Computes the prepare result for spatial queries.
     * @param index Zero-based element index.
     * @param count Number of entries to process.
     * @return Borrowed prepare reference, valid while the underlying storage is unchanged.
     */
    Object& Prepare(int index, int count);

    /**
     * @brief Visits candidates that can still improve the current search bound.
     * @param origin Origin in model coordinates.
     * @param direction Direction in model coordinates.
     * @param point Point in model coordinates.
     * @param object Geometry associated with the operation.
     * @return True if the requested operation succeeds.
     */
    [[nodiscard]] bool Search(
        const glm::dvec3& origin,
        const glm::dvec3* direction,
        glm::vec3*        point,
        int*              object) const;

    /**
     * @brief Objects in storage order.
     */
    std::vector<Object> objects_;

    /**
     * @brief Primitives in storage order.
     */
    std::vector<std::pair<int, int>> primitives_;

    /**
     * @brief Tree.
     */
    Detail::BoxTree tree_;

    /**
     * @brief Flag controlling ready.
     */
    bool ready_ = false;
};
}

#endif
