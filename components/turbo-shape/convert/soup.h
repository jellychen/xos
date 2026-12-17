/**
 * @file soup.h
 * @brief Soup for model conversion.
 */

#ifndef TS_CONVERT_SOUP_H
#define TS_CONVERT_SOUP_H

#include <memory>

namespace XOS::TS {
class CsgPolygon;
class Soup;
class Voxels;

namespace Surface {
class Mesh;
}
}

namespace XOS::TS::Convert {

/**
 * @brief Soup conversion for representation conversion.
 */
struct SoupConversion {
    /**
     * @brief Builds an editable halfedge mesh from the input geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Surface::Mesh> ToMesh(const Soup* soup);

    /**
     * @brief Samples a narrow-band signed distance field from the surface.
     * @param soup Polygon soup borrowed for the operation.
     * @param voxelSize World-space length of one voxel edge.
     * @param band Half-width of the narrow band in voxels.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Voxels>
    ToVoxels(const Soup* soup, float voxelSize = 1.0, float band = 3.0);

    /**
     * @brief Builds the polygon representation used by the boolean evaluator.
     * @param soup Polygon soup borrowed for the operation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<CsgPolygon> ToCsgPolygon(const Soup* soup);
};

}

#endif
