/**
 * @file uv-spherical.cc
 * @brief Uv spherical for polygon soup.
 */

#include "uv.h"

#include "soup/soup.h"
#include "soup/misc/utilities.h"

namespace XOS::TS {

/**
 * @brief Retrieves the spherical of the soup UV.
 * @return True if the requested operation succeeds.
 */
bool SoupUV::Spherical() {
    if (nullptr == soup_ || soup_->Empty()) {
        return false;
    }

    auto box = SoupUtilities::Bounds(soup_);

    auto center = box.GetCenter();

    soup_->faces_vertices_uv_.Clear();
    const auto& vertices      = soup_->vertices_;
    const auto  verticesCount = vertices.Count();
    if (verticesCount <= 0) {
        return false;
    }

    auto& verticesUv = soup_->vertices_uv_;
    verticesUv.Resize(verticesCount);

    for (size_t i = 0; i < verticesCount; ++i) {
        const auto& position    = vertices[i];
        auto        relativePos = position - center;
        auto        relativeLen = glm::length(relativePos);
        relativePos =
            XOS::TS::Base::IsZero(relativeLen) ? glm::vec3(0, 1, 0) : relativePos / relativeLen;

        /*
         * Longitude in radians from minus pi to pi.
         */
        float theta = atan2(relativePos.z, relativePos.x);

        /*
         * Polar angle in radians from zero to pi.
         */
        float phi = acos(std::clamp(relativePos.y, -1.0f, 1.0f));

        /*
         * Normalize the angular coordinates to the unit square.
         */
        float u = (theta + glm::pi<float>()) / (2.0f * glm::pi<float>());

        /*
         * Normalize the angular coordinates to the unit square.
         */
        float v = phi / glm::pi<float>();

        verticesUv[i] = glm::vec2(u, v);
    }

    return true;
}

}
