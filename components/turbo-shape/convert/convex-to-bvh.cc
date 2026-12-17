/**
 * @file convex-to-bvh.cc
 * @brief Convex to bvh for model conversion.
 */

#include "convex.h"

#include "bvh/convex-hull.h"
#include "bvh/bvh.h"

namespace XOS::TS::Convert {

/**
 * @brief Builds a spatial index over the input geometry.
 * @param hull Convex hull geometry.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Bvh> Convex::ToBvh(const ConvexHull* hull) {
    if (!hull || 0 == hull->GetHullFacesCount()) {
        return {};
    }

    auto vc = hull->GetHullVerticesCount();
    auto fc = hull->GetHullFacesCount();

    auto bvh = std::make_shared<Bvh>();
    bvh->BeginBuild();
    bvh->ConstructVertexCount(0, vc);
    bvh->ConstructTriangleCount(0, fc);

    float position[3] = {0, 0, 0};

    for (int i = 0; i < vc; ++i) {
        if (!hull->GetHullVertex(i, &position[0], &position[1], &position[2])) {
            return {};
        }
        bvh->SetVertex(0, i, position);
    }

    size_t indices[3] = {0, 0, 0};
    for (int i = 0; i < fc; ++i) {
        if (!hull->GetHullFace(i, indices)) {
            return {};
        }
        bvh->SetTriangle(0, i, (int)indices[0], (int)indices[1], (int)indices[2]);
    }

    /*
     * Commit changes.
     */
    bvh->Commit();

    return bvh;
}

}
