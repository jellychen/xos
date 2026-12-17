/**
 * @file voxels-soup-builder.h
 * @brief Voxels soup builder for volume modeling.
 */

#ifndef TS_VOXELS_VOXELS_SOUP_BUILDER_H
#define TS_VOXELS_VOXELS_SOUP_BUILDER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "soup/soup.h"
#include "require.h"
#include "voxels.h"

namespace XOS::TS {

/**
 * @brief Voxels soup builder for level sets.
 */
class VoxelsSoupBuilder final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the voxels soup builder from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    VoxelsSoupBuilder(Soup* soup);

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
     * @brief Builds the voxels soup builder from the current inputs.
     * @param voxelSize World-space length of one voxel edge.
     * @param band Half-width of the narrow band in voxels.
     * @return Build.
     */
    Voxels Build(float voxelSize = 1.0, float band = 1.0);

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
     * @brief Polygon soup associated with the current operation.
     */
    Soup* soup_ = nullptr;
};

}

#endif
