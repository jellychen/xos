/**
 * @file uv-cylindrical.cc
 * @brief Uv cylindrical for polygon soup.
 */

#include "uv.h"

#include "soup/soup.h"
#include "soup/misc/utilities.h"

namespace XOS::TS {

/**
 * @brief Retrieves the cylindrical of the soup UV.
 * @return True if the requested operation succeeds.
 */
bool SoupUV::Cylindrical() {
    if (nullptr == soup_ || soup_->Empty()) {
        return false;
    }

    auto        box  = SoupUtilities::Bounds(soup_);
    const auto& min  = box.GetMin();
    const auto& max  = box.GetMax();
    float       zMax = max.z;
    float       zMin = min.z;
    float       zLen = zMax - zMin;
    if (XOS::TS::Base::IsZero(zLen)) {
        zLen = 1;
    }
    const auto center = box.GetCenter();

    soup_->faces_vertices_uv_.Clear();
    const auto& vertices      = soup_->vertices_;
    const auto  verticesCount = vertices.Count();
    if (verticesCount <= 0) {
        return false;
    }

    auto& verticesUv = soup_->vertices_uv_;
    verticesUv.Resize(verticesCount);

    for (size_t i = 0; i < verticesCount; ++i) {
        const auto& position = vertices[i];

        glm::vec2 uv = {0, 0};
        uv.x =
            (std::atan2(position.y - center.y, position.x - center.x) / (2.0 * std::numbers::pi)) +
            0.5f;
        uv.y = (position.z - zMin) / zLen;

        verticesUv[i] = uv;
    }

    return true;
}

}
