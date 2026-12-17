/**
 * @file op-transform.cc
 * @brief Op transform for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 */
void SoupOP::Transform(const glm::mat4& matrix) {
    if (!soup_ || soup_->Empty()) {
        return;
    }

    soup_->Transform(matrix);
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param callback Callback.
 */
void SoupOP::Transform(std::function<glm::vec3(const glm::vec3&)> callback) {
    if (!callback || !soup_ || soup_->Empty()) {
        return;
    }

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    /*
     * User callbacks may throw or return an invalid point after earlier
     * vertices have moved. Publish coordinates only after the last callback.
     */
    auto candidate   = vertices;
    bool dataChanged = false;

    for (size_t i = 0; i < verticesCount; ++i) {
        const auto& p0 = vertices[i];
        auto        p  = callback(p0);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return;
        }
        if (!XOS::TS::Math::Equals(p, p0)) {
            candidate[i] = p;
            dataChanged  = true;
        }
    }

    if (dataChanged) {
        std::copy_n(candidate.Data(), verticesCount, vertices.Data());
        soup_->vertices_normal_.Clear();
        soup_->faces_normal_.Clear();
    }
}

}
