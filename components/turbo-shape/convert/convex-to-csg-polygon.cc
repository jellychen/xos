/**
 * @file convex-to-csg-polygon.cc
 * @brief Convex to csg polygon for model conversion.
 */

#include "convex.h"

#include "boolean/csg-polygon-builder.h"
#include "boolean/csg-polygon.h"
#include "bvh/convex-hull.h"

namespace XOS::TS::Convert {

/**
 * @brief Builds the polygon representation used by the boolean evaluator.
 * @param hull Convex hull geometry.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<CsgPolygon> Convex::ToCsgPolygon(const ConvexHull* hull) {
    if (!hull || 0 == hull->GetHullFacesCount()) {
        return {};
    }

    auto vc = hull->GetHullVerticesCount();
    auto fc = hull->GetHullFacesCount();

    CsgPolygonBuilder builder;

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
     * Build the CsgPolygon.
     */
    return builder.Build();
}

}
