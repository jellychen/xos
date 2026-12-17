/**
 * @file voxels-soup-builder.cc
 * @brief Voxels soup builder for volume modeling.
 */

#include "voxels-soup-builder.h"

#include "sample-surface.h"

namespace XOS::TS {

/**
 * @brief Initializes the voxels soup builder from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @throws std::invalid_argument Soup is invalid.
 */
VoxelsSoupBuilder::VoxelsSoupBuilder(Soup* soup) {
    soup_ = soup;
    if (nullptr == soup_) {
        throw std::invalid_argument("soup is invalid");
    }
    soup_->CalcFacesVerticesStartIfNeed();
}

/**
 * @brief Counts positions supplied to the voxelizer.
 * @return Number of point in the active range.
 */
size_t VoxelsSoupBuilder::PointCount() const {
    return soup_->VerticesCount();
}

/**
 * @brief Counts polygons supplied to the voxelizer.
 * @return Number of polygon in the active range.
 */
size_t VoxelsSoupBuilder::PolygonCount() const {
    return soup_->FacesCount();
}

/**
 * @brief Reports the number of vertex.
 * @param n Number of elements.
 * @return Number of vertex in the active range.
 */
size_t VoxelsSoupBuilder::VertexCount(size_t n) const {
    return soup_->FacesVerticesCount()[n];
}

/**
 * @brief Maps an input corner to voxel index coordinates.
 * @param n Number of elements.
 * @param v Component value.
 * @param pos Pos.
 */
void VoxelsSoupBuilder::GetIndexSpacePoint(size_t n, size_t v, glm::dvec3& pos) const {
    const auto& vertices         = soup_->Vertices();
    const auto  faceIndicesStart = soup_->FacesVerticesStart()[n];
    const auto& faceIndices      = soup_->FacesIndices();
    const auto  vertexIndex      = faceIndices[faceIndicesStart + v];
    const auto& position         = vertices[vertexIndex];
    pos[0]                       = position.x;
    pos[1]                       = position.y;
    pos[2]                       = position.z;
    pos *= double(voxel_size_reciprocal_);
}

/**
 * @brief Updates the voxel size.
 * @param voxelSize World-space length of one voxel edge.
 */
void VoxelsSoupBuilder::SetVoxelSize(float voxelSize) {
    voxel_size_            = voxelSize;
    voxel_size_reciprocal_ = 1.0 / voxel_size_;
}

/**
 * @brief Builds the voxels soup builder from the current inputs.
 * @param voxelSize World-space length of one voxel edge.
 * @param band Half-width of the narrow band in voxels.
 * @return Build.
 */
Voxels VoxelsSoupBuilder::Build(float voxelSize, float band) {
    if (voxelSize <= 0 || band <= 0) {
        return {};
    }
    SetVoxelSize(voxelSize);
    return Detail::SampleSurface(*this, voxelSize, band);
}
}
