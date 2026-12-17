/**
 * @file op-contort-context.cc
 * @brief Op contort context for polygon soup.
 */

#include "op-contort-context.h"

namespace XOS::TS {

/**
 * @brief Retains shared ownership of the soup for the lifetime of this soup contort context.
 * @param soup Shared soup handle.
 * @throws std::invalid_argument Soup is invalid.
 */
SoupContortContext::SoupContortContext(std::shared_ptr<Soup> soup) {
    if (!soup) {
        throw std::invalid_argument("soup is invalid");
    }
    soup_ = std::move(soup);
}

/**
 * @brief Retrieves the rotate angle.
 * @return Rotate angle.
 */
float SoupContortContext::GetRotateAngle() const {
    return rotate_angle_;
}

/**
 * @brief Rotates the to.
 * @param angle Rotation or opening angle in radians.
 */
void SoupContortContext::RotateTo(float angle) {
    if (vs_.empty() || !soup_ || soup_->Empty()) {
        return;
    }

    if (XOS::TS::Base::Equal(rotate_angle_, angle)) {
        return;
    }

    /*
     * Offset.
     */
    auto offsetAngle = angle - rotate_angle_;

    rotate_angle_ = angle;

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    for (const auto& v : vs_) {
        if (v.vertex_ >= verticesCount) {
            continue;
        }

        auto& position = vertices[v.vertex_];
        auto  m =
            glm::rotate(glm::mat4(1.0), glm::radians(offsetAngle) * v.weight_, axis_of_rotation_);
        position = XOS::TS::Math::Transform(m, position, true);
    }

    soup_->vertices_normal_.Clear();
    soup_->faces_normal_.Clear();
}

}
