/**
 * @file uv-triplanar.cc
 * @brief Uv triplanar for polygon soup.
 */

#include "uv.h"

#include "soup/soup.h"
#include "soup/misc/utilities.h"

namespace XOS::TS {

/**
 * @brief Retrieves the triplanar of the soup UV.
 * @return True if the requested operation succeeds.
 */
bool SoupUV::Triplanar() {
    if (nullptr == soup_ || soup_->Empty()) {
        return false;
    }

    auto        box  = SoupUtilities::Bounds(soup_);
    const auto& min  = box.GetMin();
    const auto& max  = box.GetMax();
    auto        xLen = max.x - min.x;
    auto        yLen = max.y - min.y;
    auto        zLen = max.z - min.z;
    if (XOS::TS::Base::IsZero(xLen)) {
        xLen = 1;
    }
    if (XOS::TS::Base::IsZero(yLen)) {
        yLen = 1;
    }
    if (XOS::TS::Base::IsZero(zLen)) {
        zLen = 1;
    }

    soup_->CalcVerticesNormalIfNeed();

    soup_->faces_vertices_uv_.Clear();
    const auto& vertices       = soup_->vertices_;
    const auto& verticesNormal = soup_->vertices_normal_;
    const auto  verticesCount  = vertices.Count();
    if (verticesCount <= 0) {
        return false;
    }

    auto& verticesUv = soup_->vertices_uv_;
    verticesUv.Resize(verticesCount);

    for (size_t i = 0; i < verticesCount; ++i) {
        const auto& position = vertices[i];

        const auto n = glm::abs(verticesNormal[i]);

        /*
         * UV.
         */
        glm::vec2 uv = {0, 0};

        if (n.x >= n.y && n.x >= n.z) {
            uv.x = (position.z - min.z) / zLen;
            uv.y = (position.y - min.y) / yLen;
        } else if (n.y >= n.x && n.y >= n.z) {
            uv.x = (position.x - min.x) / xLen;
            uv.y = (position.z - min.z) / zLen;
        } else {
            uv.x = (position.x - min.x) / xLen;
            uv.y = (position.y - min.y) / yLen;
        }

        verticesUv[i] = uv;
    }

    return true;
}

}
