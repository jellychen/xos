/**
 * @file convex-to-voxel.cc
 * @brief Convex to voxel for model conversion.
 */

#include "convex.h"

#include "voxels/voxels-builder.h"
#include "bvh/convex-hull.h"
#include "voxels/voxels.h"

namespace XOS::TS::Convert {

/**
 * @brief Samples a narrow-band signed distance field from the surface.
 * @param hull Convex hull geometry.
 * @param voxelSize World-space length of one voxel edge.
 * @param band Half-width of the narrow band in voxels.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Voxels> Convex::ToVoxel(const ConvexHull* hull, float voxelSize, float band) {
    if (!hull || 0 == hull->GetHullFacesCount() || band <= 0) {
        return {};
    }

    auto vc = hull->GetHullVerticesCount();
    auto fc = hull->GetHullFacesCount();

    VoxelsBuilder builder;
    builder.ReserveVertices(vc);
    builder.ReserveFaces(fc);

    float position[3] = {0, 0, 0};
    for (int i = 0; i < vc; ++i) {
        if (!hull->GetHullVertex(i, &position[0], &position[1], &position[2])) {
            return {};
        }
        builder.AddVertex(position);
    }

    size_t indices[3] = {0, 0, 0};
    for (int i = 0; i < fc; ++i) {
        if (!hull->GetHullFace(i, indices)) {
            return {};
        }
        builder.AddFace((int)indices[0], (int)indices[1], (int)indices[2]);
    }

    /*
     * Build the voxels and return them.
     */
    return std::make_shared<Voxels>(builder.Build(voxelSize, band));
}

}
