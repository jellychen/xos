/**
 * @file csg-polygon-mesh-adapter.h
 * @brief Csg polygon mesh adapter for solid boolean operations.
 */

#ifndef TS_BOOLEAN_CSG_POLYGON_MESH_ADAPTER_H
#define TS_BOOLEAN_CSG_POLYGON_MESH_ADAPTER_H

#include "base/require.h"

namespace XOS::TS {

/**
 * @brief CSG polygon mesh adapter for boundary representation booleans.
 */
class CsgPolygonMeshAdapter {
public:

    /**
     * @brief Releases the resources held by this CSG polygon mesh adapter.
     */
    virtual ~CsgPolygonMeshAdapter() = default;

    /**
     * @brief Reserves the vertices.
     * @param count Number of entries to process.
     */
    virtual void ReserveVertices(size_t count) {};

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    virtual void NewVertex(float x, float y, float z) {};

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param indices Ordered index buffer.
     * @param count Number of entries to process.
     */
    virtual void NewFace(const int* indices, unsigned int count) {
    }
};

}

#endif
