/**
 * @file soup-to-voxel.cc
 * @brief Soup to voxel for model conversion.
 */

#include "soup.h"

#include "voxels/voxels-builder.h"
#include "soup/soup.h"
#include "soup/soup-face-iterator.h"
#include "voxels/voxels.h"

namespace XOS::TS::Convert {

/**
 * @brief Samples a narrow-band signed distance field from the surface.
 * @param soup Polygon soup borrowed for the operation.
 * @param voxelSize World-space length of one voxel edge.
 * @param band Half-width of the narrow band in voxels.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Voxels> SoupConversion::ToVoxels(const Soup* soup, float voxelSize, float band) {
    if (!soup || soup->Empty() || voxelSize < 0 || band <= 0) {
        return {};
    }

    /*
     * Accumulate the input into the existing voxel builder.
     */
    VoxelsBuilder builder;

    const Span::XContainer<Span::Vec3F32>& vertices      = soup->Vertices();
    const size_t                           verticesCount = vertices.Count();
    assert(verticesCount > 0);
    builder.ReserveVertices(verticesCount);
    for (size_t i = 0; i < verticesCount; ++i) {
        builder.AddVertex(vertices[i]);
    }

    /*
     * Track whether at least one valid face reaches the builder.
     */
    bool hasContent = false;

    SoupFaceIterator iter(soup);
    while (true) {
        auto indices      = iter.GetVerticesIndicesBuffer();
        auto indicesCount = iter.GetVerticesCount();
        if (indices && indicesCount >= 3) {
            builder.AddFace(indices, indicesCount);
            hasContent = true;
        }

        if (!iter.Next()) {
            break;
        }
    }

    /*
     * Do not build an empty volume.
     */
    if (!hasContent) {
        return {};
    }

    return std::make_shared<Voxels>(builder.Build(voxelSize, band));
}

}
