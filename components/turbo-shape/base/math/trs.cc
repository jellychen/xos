/**
 * @file trs.cc
 * @brief Trs for geometry primitives.
 */

#include "trs.h"

namespace XOS::TS::Math {

/**
 * @brief Retrieves the matrix.
 * @return Borrowed matrix reference, valid while the underlying storage is unchanged.
 */
const glm::mat4& TRS::GetMatrix() {
    if (data_changed_) {
        data_changed_ = false;

        glm::mat4 tM = glm::translate(glm::identity<glm::mat4>(), translation_);
        glm::mat4 rM = glm::eulerAngleYXZ(
            glm::radians(rotation_.y), glm::radians(rotation_.x), glm::radians(rotation_.z));
        glm::mat4 sM = glm::scale(glm::identity<glm::mat4>(), scale_);
        matrix_      = tM * rM * sM;
    }

    return matrix_;
}

/**
 * @brief Retrieves the translation of the trs.
 * @return Borrowed translation reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& TRS::Translation() const {
    return translation_;
}

/**
 * @brief Retrieves the rotation of the trs.
 * @return Borrowed rotation reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& TRS::Rotation() const {
    return rotation_;
}

/**
 * @brief Retrieves the scale of the trs.
 * @return Scale.
 */
const glm::vec3 TRS::Scale() const {
    return scale_;
}

/**
 * @brief Updates the translation.
 * @param t Interpolation or ray parameter.
 */
void TRS::SetTranslation(glm::vec3 t) {
    if (!XOS::TS::Math::Equals(translation_, t)) {
        translation_ = t;

        data_changed_ = true;
    }
}

/**
 * @brief Updates the rotation.
 * @param r Radius or right operand.
 */
void TRS::SetRotation(glm::vec3 r) {
    if (!XOS::TS::Math::Equals(rotation_, r)) {
        rotation_ = r;

        data_changed_ = true;
    }
}

/**
 * @brief Updates the scale.
 * @param s Scalar or source value.
 */
void TRS::SetScale(glm::vec3 s) {
    if (!XOS::TS::Math::Equals(scale_, s)) {
        scale_ = s;

        data_changed_ = true;
    }
}

}
