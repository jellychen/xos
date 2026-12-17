/**
 * @file csg-polygon.h
 * @brief Csg polygon for model conversion.
 */

#ifndef TS_CONVERT_CSG_POLYGON_H
#define TS_CONVERT_CSG_POLYGON_H

#include "base/require.h"
#include "base/math/vector.h"
#include "require.h"

namespace XOS::TS::Convert {

/**
 * @brief Polygon conversion for representation conversion.
 */
struct PolygonConversion {
    /**
     * @brief Exports positions and indexed polygon loops into a soup.
     * @param polygon Polygon boundary.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Soup> ToSoup(const CsgPolygon* polygon);

    /**
     * @brief Builds an editable halfedge mesh from the input geometry.
     * @param polygon Polygon boundary.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Surface::Mesh> ToMesh(const CsgPolygon* polygon);

    /**
     * @brief Samples a narrow-band signed distance field from the surface.
     * @param polygon Polygon boundary.
     * @param voxelSize World-space length of one voxel edge.
     * @param band Half-width of the narrow band in voxels.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Voxels>
    ToVoxel(const CsgPolygon* polygon, float voxelSize = 1.0, float band = 1.0);

    /**
     * @brief Constructs the convex hull of the input positions.
     * @param polygon Polygon boundary.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<ConvexHull> ToConvex(const CsgPolygon* polygon);
};

}

#endif
