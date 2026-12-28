/**
 * @file voxels-builder.cc
 * @brief Voxels builder for volume modeling.
 */

#include "voxels-builder.h"

#include "sample-surface.h"

namespace XOS::TS {

/**
 * @brief Counts positions supplied to the voxelizer.
 * @return Number of point in the active range.
 */
size_t VoxelsBuilder::PointCount() const {
    return vertices_.size();
}

/**
 * @brief Counts polygons supplied to the voxelizer.
 * @return Number of polygon in the active range.
 */
size_t VoxelsBuilder::PolygonCount() const {
    return polygons_vertices_.size();
}

/**
 * @brief Reports the number of vertex.
 * @param n Number of elements.
 * @return Number of vertex in the active range.
 */
size_t VoxelsBuilder::VertexCount(size_t n) const {
    return polygons_vertices_[n][1];
}

/**
 * @brief Maps an input corner to voxel index coordinates.
 * @param n Number of elements.
 * @param v Component value.
 * @param pos Pos.
 */
void VoxelsBuilder::GetIndexSpacePoint(size_t n, size_t v, glm::dvec3& pos) const {
    const std::array<int, 2>& info   = polygons_vertices_[n];
    auto&                     start  = info[0];
    auto                      offset = polygons_vertices_indices_[start + v];
    pos                              = vertices_.at(offset);
    pos *= double(voxel_size_reciprocal_);
}

/**
 * @brief Updates the voxel size.
 * @param voxelSize World-space length of one voxel edge.
 */
void VoxelsBuilder::SetVoxelSize(float voxelSize) {
    voxel_size_            = voxelSize;
    voxel_size_reciprocal_ = 1.0 / voxel_size_;
}

/**
 * @brief Reserves the vertices.
 * @param count Number of entries to process.
 */
void VoxelsBuilder::ReserveVertices(size_t count) {
    vertices_.reserve(count);
}

/**
 * @brief Reserves the faces.
 * @param count Number of entries to process.
 */
void VoxelsBuilder::ReserveFaces(size_t count) {
    polygons_vertices_.reserve(count);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Index assigned to the new element.
 */
int VoxelsBuilder::AddVertex(float x, float y, float z) {
    glm::dvec3 vec3;
    vec3[0] = x;
    vec3[1] = y;
    vec3[2] = z;
    vertices_.emplace_back(vec3);
    return vertices_.size() - 1;
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param position Position in model coordinates.
 * @return Index assigned to the new element.
 */
int VoxelsBuilder::AddVertex(const float position[3]) {
    return AddVertex(position[0], position[1], position[2]);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param v Vector in the active coordinate frame.
 * @return Index assigned to the new element.
 */
int VoxelsBuilder::AddVertex(const glm::vec3& v) {
    return AddVertex(v.x, v.y, v.z);
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param indices Ordered index buffer.
 */
void VoxelsBuilder::AddFace(const std::vector<int>& indices) {
    int indicesCount = indices.size();
    if (indicesCount < 3) {
        return;
    }
    int start = polygons_vertices_indices_.size();
    polygons_vertices_.emplace_back(std::array<int, 2>{start, indicesCount});
    polygons_vertices_indices_.insert(
        polygons_vertices_indices_.end(), indices.begin(), indices.end());
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param indices Ordered index buffer.
 * @param count Number of entries to process.
 */
void VoxelsBuilder::AddFace(const int* indices, size_t count) {
    if (count < 3) {
        return;
    }
    int start = polygons_vertices_indices_.size();
    polygons_vertices_.emplace_back(std::array<int, 2>{start, (int)count});
    polygons_vertices_indices_.insert(polygons_vertices_indices_.end(), indices, indices + count);
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param indices Ordered index buffer.
 * @param count Number of entries to process.
 */
void VoxelsBuilder::AddFace(const uint32_t* indices, size_t count) {
    if (!indices || count < 3) {
        return;
    }
    int start        = polygons_vertices_indices_.size();
    int indicesCount = count;
    polygons_vertices_.emplace_back(std::array<int, 2>{start, indicesCount});
    for (size_t i = 0; i < count; ++i) {
        polygons_vertices_indices_.emplace_back(indices[i]);
    }
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 */
void VoxelsBuilder::AddFace(int a, int b, int c) {
    int start        = polygons_vertices_indices_.size();
    int indicesCount = 3;
    polygons_vertices_.emplace_back(std::array<int, 2>{start, indicesCount});
    polygons_vertices_indices_.emplace_back(a);
    polygons_vertices_indices_.emplace_back(b);
    polygons_vertices_indices_.emplace_back(c);
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @param d Distance or scalar coefficient.
 */
void VoxelsBuilder::AddFace(int a, int b, int c, int d) {
    int start        = polygons_vertices_indices_.size();
    int indicesCount = 4;
    polygons_vertices_.emplace_back(std::array<int, 2>{start, indicesCount});
    polygons_vertices_indices_.emplace_back(a);
    polygons_vertices_indices_.emplace_back(b);
    polygons_vertices_indices_.emplace_back(c);
    polygons_vertices_indices_.emplace_back(d);
}

/**
 * @brief Builds the voxels builder from the current inputs.
 * @param voxelSize World-space length of one voxel edge.
 * @param band Half-width of the narrow band in voxels.
 * @return Build.
 */
Voxels VoxelsBuilder::Build(float voxelSize, float band) {
    if (voxelSize <= 0 || band <= 0) {
        return {};
    }
    SetVoxelSize(voxelSize);
    return Detail::SampleSurface(*this, voxelSize, band);
}

/** @brief Sample a solid without relying on triangle adjacency or orientation. */
Voxels VoxelsBuilder::BuildSolid(float voxelSize, float band) {
    if (!(voxelSize > 0 && band > 0 && std::isfinite(voxelSize * band))) {
        return {};
    }
    SetVoxelSize(voxelSize);
    return Detail::SampleSurface(*this, voxelSize, band, true);
}
}
