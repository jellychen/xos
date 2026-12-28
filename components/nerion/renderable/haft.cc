/**
 * @file haft.cc
 * @brief Align a fixed-screen-length slider to a local surface normal.
 */

#include "haft.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Construct the slider with the same size for both projection types.
 * @param position Local origin.
 * @param direction Input normal.
 */
Haft::Haft(Vec3 position, Vec3 direction) : EditorControl(30) {
    SetPositionInfo(position, direction);
}

/**
 * @brief Define a parent-local frame without inheriting scale from the input normal.
 * @param position Node pivot.
 * @param direction Nonzero local positive Z direction.
 * @return This handle.
 * @throws std::invalid_argument If the origin or normal is unusable.
 */
Haft& Haft::SetPositionInfo(Vec3 position, Vec3 direction) {
    /*
     * Normalize in double precision and let the two-vector quaternion constructor
     * handle an antiparallel normal without dividing by a zero cross product.
     */
    const glm::dvec3 axis{direction.x_, direction.y_, direction.z_};
    const auto       length = glm::length(axis);
    if (!(length > 0 && std::isfinite(length)) || !std::isfinite(position.x_) ||
        !std::isfinite(position.y_) || !std::isfinite(position.z_)) {
        throw std::invalid_argument("Haft requires a finite origin and nonzero direction");
    }
    const glm::quat q{
        glm::vec3{0, 0, 1},
        glm::vec3{axis / length}
    };
    Cancel();
    matrix_.reset();
    position_   = position;
    quaternion_ = {q.x, q.y, q.z, q.w};
    return *this;
}

/**
 * @brief Extract only the point and the axis actually used for sliding.
 * @param matrix Column-major parent-space transform.
 * @return This handle.
 * @throws std::invalid_argument If its origin or Z axis is invalid.
 */
Haft& Haft::SetMatrix(const std::array<float, 16>& matrix) {
    return SetPositionInfo(
        {matrix[12], matrix[13], matrix[14]}, {matrix[8], matrix[9], matrix[10]});
}

}
