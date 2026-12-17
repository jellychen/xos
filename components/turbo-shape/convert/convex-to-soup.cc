/**
 * @file convex-to-soup.cc
 * @brief Convex to soup for model conversion.
 */

#include "convex.h"

#include "soup/soup-creator.h"
#include "bvh/convex-hull.h"
#include "soup/soup.h"

namespace XOS::TS::Convert {

/**
 * @brief Exports positions and indexed polygon loops into a soup.
 * @param hull Convex hull geometry.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Soup> Convex::ToSoup(const ConvexHull* hull) {
    if (!hull || 0 == hull->GetHullFacesCount()) {
        return {};
    }

    auto vc = hull->GetHullVerticesCount();
    auto fc = hull->GetHullFacesCount();

    SoupCreator creator;

    glm::vec3 position = {0, 0, 0};
    for (int i = 0; i < vc; ++i) {
        if (!hull->GetHullVertex(i, &position.x, &position.y, &position.z)) {
            return {};
        }
        creator.AddVertex(position);
    }

    size_t indices[3] = {0, 0, 0};
    for (int i = 0; i < fc; ++i) {
        if (!hull->GetHullFace(i, indices)) {
            return {};
        }
        creator.AddTriangle(indices[0], indices[1], indices[2]);
    }

    return creator.Build();
}

}
