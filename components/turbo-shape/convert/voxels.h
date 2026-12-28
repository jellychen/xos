/**
 * @file voxels.h
 * @brief Voxels for model conversion.
 */

#ifndef TS_CONVERT_VOXELS_H
#define TS_CONVERT_VOXELS_H

#include "base/require.h"
#include "base/math/vector.h"
#include "require.h"

namespace XOS::TS::Convert {

/**
 * @brief Voxel conversion for representation conversion.
 */
struct VoxelConversion {
    /**
     * @brief Exports positions and indexed polygon loops into a soup.
     * @param voxels Sparse voxel grid.
     * @param isovalue Scalar level of the extracted surface.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Soup> ToSoup(const Voxels* voxels, double isovalue = 0);

    /**
     * @brief Builds an editable halfedge mesh from the input geometry.
     * @param voxels Sparse voxel grid.
     * @param isovalue Scalar level of the extracted surface.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Surface::Mesh> ToMesh(const Voxels* voxels, double isovalue = 0);

    /** @brief Extract a conforming triangle surface when dual quads cannot represent a cell. */
    static std::shared_ptr<Surface::Mesh> ToTriangles(const Voxels* voxels);

    /**
     * @brief Constructs the convex hull of the input positions.
     * @param voxels Sparse voxel grid.
     * @param isovalue Scalar level of the extracted surface.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<ConvexHull> ToConvex(const Voxels* voxels, double isovalue = 0);

    /**
     * @brief Builds the polygon representation used by the boolean evaluator.
     * @param voxels Sparse voxel grid.
     * @param isovalue Scalar level of the extracted surface.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<CsgPolygon> ToCsgPolygon(const Voxels* voxels, double isovalue = 0);
};

}

#endif
