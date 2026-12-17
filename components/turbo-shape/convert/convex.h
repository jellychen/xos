/**
 * @file convex.h
 * @brief Convex for model conversion.
 */

#ifndef TS_CONVERT_CONVEX_H
#define TS_CONVERT_CONVEX_H

#include "base/require.h"
#include "base/math/vector.h"
#include "require.h"

namespace XOS::TS::Convert {

/**
 * @brief Convex for representation conversion.
 */
struct Convex {
    /**
     * @brief Exports positions and indexed polygon loops into a soup.
     * @param hull Convex hull geometry.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Soup> ToSoup(const ConvexHull* hull);

    /**
     * @brief Builds a spatial index over the input geometry.
     * @param hull Convex hull geometry.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Bvh> ToBvh(const ConvexHull* hull);

    /**
     * @brief Builds an editable halfedge mesh from the input geometry.
     * @param hull Convex hull geometry.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Surface::Mesh> ToMesh(const ConvexHull* hull);

    /**
     * @brief Samples a narrow-band signed distance field from the surface.
     * @param hull Convex hull geometry.
     * @param voxelSize World-space length of one voxel edge.
     * @param band Half-width of the narrow band in voxels.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Voxels>
    ToVoxel(const ConvexHull* hull, float voxelSize = 1.0, float band = 1.0);

    /**
     * @brief Builds the polygon representation used by the boolean evaluator.
     * @param hull Convex hull geometry.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<CsgPolygon> ToCsgPolygon(const ConvexHull* hull);
};

}

#endif
