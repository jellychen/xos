/**
 * @file op-contort-context.cc
 * @brief Op contort context for polygon soup.
 */

#include "op-contort-context.h"

#include <cmath>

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
 * @brief Recomputes the twist from its original positions.
 * @param angle Absolute twist angle in degrees.
 */
void SoupContortContext::RotateTo(float angle) {
    if (!std::isfinite(angle) || vs_.empty() || !soup_ || soup_->VerticesCount() != vertex_count_) {
        return;
    }
    if (rotate_angle_ == angle) {
        return;
    }

    auto positions = soup_->vertices_;
    for (const auto& v : vs_) {
        if (v.vertex_ >= vertex_count_) {
            return;
        }
        const auto matrix =
            glm::rotate(glm::mat4(1), glm::radians(angle) * v.weight_, axis_of_rotation_);
        positions[v.vertex_] =
            angle == 0 ? v.start_ : XOS::TS::Math::Transform(matrix, v.start_, true);
    }
    if (soup_->TryCommitPositions(positions)) {
        rotate_angle_ = angle;
    }
}

}
