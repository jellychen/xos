/**
 * @file surface-mesh.h
 * @brief Surface mesh for model conversion.
 */

#ifndef TS_CONVERT_SURFACE_MESH_H
#define TS_CONVERT_SURFACE_MESH_H

#include "base/require.h"
#include "base/math/vector.h"
#include "require.h"

namespace XOS::TS::Convert {

/**
 * @brief Surface mesh for representation conversion.
 */
struct SurfaceMesh {
    /**
     * @brief Exports positions and indexed polygon loops into a soup.
     * @param mesh Surface mesh borrowed for the operation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Soup> ToSoup(const Surface::Mesh* mesh);

    /**
     * @brief Builds a spatial index over the input geometry.
     * @param mesh Surface mesh borrowed for the operation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Bvh> ToBvh(const Surface::Mesh* mesh);

    /**
     * @brief Constructs the convex hull of the input positions.
     * @param mesh Surface mesh borrowed for the operation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<ConvexHull> ToConvex(const Surface::Mesh* mesh);

    /**
     * @brief Samples a narrow-band signed distance field from the surface.
     * @param mesh Surface mesh borrowed for the operation.
     * @param voxelSize World-space length of one voxel edge.
     * @param band Half-width of the narrow band in voxels.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Voxels>
    ToVoxel(const Surface::Mesh* mesh, float voxelSize = 1.0, float band = 1.0);

    /**
     * @brief Builds the polygon representation used by the boolean evaluator.
     * @param mesh Surface mesh borrowed for the operation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<CsgPolygon> ToCsgPolygon(const Surface::Mesh* mesh);
};

}

#endif
