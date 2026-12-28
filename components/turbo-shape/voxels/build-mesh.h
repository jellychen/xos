/**
 * @file build-mesh.h
 * @brief Build mesh for volume modeling.
 */

#ifndef TS_VOXELS_BUILD_MESH_H
#define TS_VOXELS_BUILD_MESH_H

#include "base/require.h"
#include "voxels.h"
#include "build-mesh-adapter.h"

namespace XOS::TS {

/**
 * @brief Voxels build mesh for level sets.
 */
class VoxelsBuildMesh final {
public:

    /**
     * @brief Builds the voxels build mesh from the current inputs.
     * @param voxels Sparse voxel grid.
     * @param adapter Adapter.
     * @param isovalue Scalar level of the extracted surface.
     * @return True on success, false if the input or operation is invalid.
     */
    static bool Build(Voxels* voxels, VoxelsMeshAdapter* adapter, double isovalue);

    /** @brief March a consistent six-tetrahedron split around the zero surface. */
    static bool BuildTriangles(const Voxels* voxels, VoxelsMeshAdapter* adapter);
};

}

#endif
