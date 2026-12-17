/**
 * @file utilities-bounds.cc
 * @brief Utilities bounds for polygon soup.
 */

#include "utilities.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Computes the axis-aligned extent of the supplied positions.
 * @param soup Polygon soup borrowed for the operation.
 * @return Bounds.
 */
XOS::TS::Math3D::AABB::Box SoupUtilities::Bounds(const Soup* soup) {
    XOS::TS::Math3D::AABB::Box box;
    if (nullptr == soup || soup->Empty()) {
        return box;
    }

    const auto& vertices           = soup->Vertices();
    const auto& facesIndices       = soup->FacesIndices();
    const auto& facesVerticesStart = soup->FacesVerticesStart();
    const auto& facesVerticesCount = soup->FacesVerticesCount();

    const auto facesCount = facesVerticesCount.Count();
    assert(facesCount > 0);

    if (facesVerticesStart.Empty()) {
        size_t offset = 0;
        for (int i = 0; i < facesCount; ++i) {
            const auto start = offset;
            const auto count = facesVerticesCount[i];

            for (int j = 0; j < count; ++j) {
                box.UpdateMinMax(vertices[facesIndices[start + j]]);
            }

            offset += count;
        }
    } else {
        for (int i = 0; i < facesCount; ++i) {
            const auto start = facesVerticesStart[i];
            const auto count = facesVerticesCount[i];

            for (int j = 0; j < count; ++j) {
                box.UpdateMinMax(vertices[facesIndices[start + j]]);
            }
        }
    }

    return box;
}

}
