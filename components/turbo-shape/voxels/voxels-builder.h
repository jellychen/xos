/**
 * @file voxels-builder.h
 * @brief Voxels builder for volume modeling.
 */

#ifndef TS_VOXELS_VOXELS_BUILDER_H
#define TS_VOXELS_VOXELS_BUILDER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "require.h"
#include "voxels.h"

namespace XOS::TS {

/**
 * @brief Voxels builder for level sets.
 */
class VoxelsBuilder final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the voxels builder with its default state.
     */
    VoxelsBuilder() = default;

    /**
     * @brief Counts positions supplied to the voxelizer.
     * @return Number of point in the active range.
     */
    size_t PointCount() const;

    /**
     * @brief Counts polygons supplied to the voxelizer.
     * @return Number of polygon in the active range.
     */
    size_t PolygonCount() const;

    /**
     * @brief Reports the number of vertex.
     * @param n Number of elements.
     * @return Number of vertex in the active range.
     */
    size_t VertexCount(size_t n) const;

    /**
     * @brief Maps an input corner to voxel index coordinates.
     * @param n Number of elements.
     * @param v Component value.
     * @param pos Pos.
     */
    void GetIndexSpacePoint(size_t n, size_t v, glm::dvec3& pos) const;

    /**
     * @brief Updates the voxel size.
     * @param voxelSize World-space length of one voxel edge.
     */
    void SetVoxelSize(float voxelSize);

    /**
     * @brief Reserves the vertices.
     * @param count Number of entries to process.
     */
    void ReserveVertices(size_t count);

    /**
     * @brief Reserves the faces.
     * @param count Number of entries to process.
     */
    void ReserveFaces(size_t count);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Index assigned to the new element.
     */
    int AddVertex(float x, float y, float z);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param position Position in model coordinates.
     * @return Index assigned to the new element.
     */
    int AddVertex(const float position[3]);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param v Vector in the active coordinate frame.
     * @return Index assigned to the new element.
     */
    int AddVertex(const glm::vec3& v);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param indices Ordered index buffer.
     */
    void AddFace(const std::vector<int>& indices);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param indices Ordered index buffer.
     * @param count Number of entries to process.
     */
    void AddFace(const int* indices, size_t count);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param indices Ordered index buffer.
     * @param count Number of entries to process.
     */
    void AddFace(const uint32_t* indices, size_t count);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param a First operand.
     * @param b Second operand.
     * @param c Third operand.
     */
    void AddFace(int a, int b, int c);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param a First operand.
     * @param b Second operand.
     * @param c Third operand.
     * @param d Distance or scalar coefficient.
     */
    void AddFace(int a, int b, int c, int d);

    /**
     * @brief Builds the voxels builder from the current inputs.
     * @param voxelSize World-space length of one voxel edge.
     * @param band Half-width of the narrow band in voxels.
     * @return Build.
     */
    Voxels Build(float voxelSize = 1.0, float band = 1.0);

    /**
     * @brief Build a solid from the outer shell, discarding sealed internal cavities.
     * @param voxelSize World length of a lattice step.
     * @param band Half width of the active band in lattice steps.
     * @return An empty field when the exterior can reach every sample.
     */
    [[nodiscard]] Voxels BuildSolid(float voxelSize, float band = 2.0f);

private:

    /**
     * @brief Voxel size.
     */
    float voxel_size_ = 1.0;

    /**
     * @brief Voxel size reciprocal.
     */
    float voxel_size_reciprocal_ = 1.0;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<glm::dvec3> vertices_;

    /**
     * @brief Polygons vertices in storage order.
     */
    std::vector<std::array<int, 2>> polygons_vertices_;

    /**
     * @brief Polygons vertices indices in storage order.
     */
    std::vector<int> polygons_vertices_indices_;
};

}

#endif
