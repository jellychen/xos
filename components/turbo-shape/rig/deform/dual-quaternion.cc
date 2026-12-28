/**
 * @file dual-quaternion.cc
 * @brief Blends hemisphere-aligned rigid transforms with independent joint-relative stretch.
 */

#include "dual-quaternion.h"

#include <algorithm>
#include <cmath>

#include <Eigen/SVD>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Extracts the polar rotation only when the frame includes stretch or shear.
 * @param frame Solved transform.
 * @param head Rest-space pivot.
 * @param output Fresh palette entry.
 * @return True when the rotation is finite and orientation preserving.
 */
bool MakeDual(const BoneTransform& frame, const glm::dvec3& head, DualQuaternion& output) {
    const glm::dmat3 linear(frame.deformation_);
    const auto       delta    = glm::transpose(linear) * linear - glm::dmat3(1);
    glm::dmat3       rotation = linear;
    if (glm::dot(delta[0], delta[0]) + glm::dot(delta[1], delta[1]) + glm::dot(delta[2], delta[2]) >
        1e-24) {
        /*
         * A parent with nonuniform scale can shear a rotated child. The polar
         * decomposition recovers a proper rotation without discarding shear.
         */
        Eigen::Matrix3d matrix;
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                matrix(i, j) = linear[j][i];
            }
        }
        const Eigen::JacobiSVD<Eigen::Matrix3d> svd(
            matrix, Eigen::ComputeFullU | Eigen::ComputeFullV);
        if (svd.info() != Eigen::Success) {
            return false;
        }
        const Eigen::Matrix3d orthogonal = svd.matrixU() * svd.matrixV().transpose();
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                rotation[j][i] = orthogonal(i, j);
            }
        }
        if (!(glm::determinant(rotation) > 0)) {
            return false;
        }
        output.stretch_ = glm::transpose(rotation) * linear - glm::dmat3(1);
        output.offset_  = -(output.stretch_ * head);
        output.scaled_  = true;
    }
    output.real_           = glm::normalize(glm::quat_cast(rotation));
    const auto translation = frame.head_ - rotation * head;
    output.dual_           = 0.5 * (glm::dquat(0, translation) * output.real_);
    return std::isfinite(glm::dot(output.dual_, output.dual_));
}

/**
 * @brief Aligns the signs of both quaternion parts with the dominant influence.
 * @param rest Rest position.
 * @param row Normalized weights sorted by stable bone ID.
 * @param palette Frame-local dual quaternions.
 * @return Deformed point before corrective offsets.
 */
glm::dvec3 DualBlend(
    const glm::dvec3&               rest,
    std::span<const Influence>      row,
    std::span<const DualQuaternion> palette) {
    const auto  reference = std::ranges::max_element(row, {}, &Influence::weight_);
    const auto& anchor    = palette[reference->bone_].real_;
    glm::dquat  real(0, 0, 0, 0);
    glm::dquat  dual(0, 0, 0, 0);
    auto        point = rest;
    for (const auto& entry : row) {
        if (entry.weight_ == 0) {
            continue;
        }
        const auto&  bone   = palette[entry.bone_];
        const double weight = glm::dot(anchor, bone.real_) < 0 ? -entry.weight_ : entry.weight_;
        real += bone.real_ * weight;
        dual += bone.dual_ * weight;
        if (bone.scaled_) {
            point += (bone.stretch_ * rest + bone.offset_) * entry.weight_;
        }
    }

    /*
     * The anchor has positive weight so the real part cannot cancel. A dual
     * component parallel to the real part affects only the discarded scalar.
     */
    const double inverse = 1 / std::sqrt(glm::dot(real, real));
    real *= inverse;
    const auto offset = dual * glm::conjugate(real);
    return real * point + (2 * inverse) * glm::dvec3(offset.x, offset.y, offset.z);
}

}
