/**
 * @file build-mesh-adapter.h
 * @brief Build mesh adapter for volume modeling.
 */

#ifndef TS_VOXELS_BUILD_MESH_ADAPTER_H
#define TS_VOXELS_BUILD_MESH_ADAPTER_H

#include "base/require.h"

namespace XOS::TS {

/**
 * @brief Voxels mesh adapter for level sets.
 */
class VoxelsMeshAdapter {
public:

    /**
     * @brief Releases the resources held by this voxels mesh adapter.
     */
    virtual ~VoxelsMeshAdapter() = default;

    /**
     * @brief Reserves the vertices.
     * @param count Number of entries to process.
     */
    virtual void ReserveVertices(size_t count) {
    }

    /**
     * @brief Reserves the faces.
     * @param count Number of entries to process.
     */
    virtual void ReserveFaces(size_t count) {
    }

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    virtual void NewVertex(float x, float y, float z) {
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     */
    virtual void NewFace(int a, int b, int c) {
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     * @param d Fourth corner in boundary order.
     */
    virtual void NewFace(int a, int b, int c, int d) {
    }
};

}

#endif
