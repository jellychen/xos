/**
 * @file sparse-voxels.h
 * @brief Sparse voxels for polygon soup.
 */

#ifndef TS_SOUP_REMESHER_SPARSE_VOXELS_H
#define TS_SOUP_REMESHER_SPARSE_VOXELS_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "soup/soup.h"

namespace XOS::TS::Remesher {

/**
 * @brief Sparse voxels for polygon soup.
 */
class SparseVoxels final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Reconstructs the surface at the requested resolution.
     * @param soup Polygon soup borrowed for the operation.
     * @param voxelSize World-space length of one voxel edge.
     * @param band Half-width of the narrow band in voxels.
     * @param isovalue Scalar level of the extracted surface.
     * @return Shared ownership of the resulting soup.
     */
    static std::shared_ptr<Soup>
    Remesh(const Soup* soup, float voxelSize = 1.0, float band = 1.0, double isovalue = 0);
};

}

#endif
