/**
 * @file trs.h
 * @brief Trs for geometry primitives.
 */

#ifndef TS_BASE_MATH_TRS_H
#define TS_BASE_MATH_TRS_H

#include "base/require.h"
#include "scalar.h"
#include "vector.h"
#include "matrix.h"

namespace XOS::TS::Math {

/**
 * @brief Trs for geometry.
 */
class TRS final {
public:

    /**
     * @brief Initializes the trs with its default state.
     */
    TRS() = default;

    /**
     * @brief Retrieves the matrix.
     * @return Borrowed matrix reference, valid while the underlying storage is unchanged.
     */
    const glm::mat4& GetMatrix();

    /**
     * @brief Retrieves the translation of the trs.
     * @return Borrowed translation reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& Translation() const;

    /**
     * @brief Retrieves the rotation of the trs.
     * @return Borrowed rotation reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& Rotation() const;

    /**
     * @brief Retrieves the scale of the trs.
     * @return Scale.
     */
    const glm::vec3 Scale() const;

    /**
     * @brief Updates the translation.
     * @param t Interpolation or ray parameter.
     */
    void SetTranslation(glm::vec3 t);

    /**
     * @brief Updates the rotation.
     * @param r Radius or right operand.
     */
    void SetRotation(glm::vec3 r);

    /**
     * @brief Updates the scale.
     * @param s Scalar or source value.
     */
    void SetScale(glm::vec3 s);

private:

    /**
     * @brief Translation.
     */
    glm::vec3 translation_ = {0, 0, 0};

    /**
     * @brief Rotation.
     */
    glm::vec3 rotation_ = {0, 0, 0};

    /**
     * @brief Scale relative to the input geometry.
     */
    glm::vec3 scale_ = {1, 1, 1};

    /**
     * @brief Flag controlling data changed.
     */
    bool data_changed_ = false;

    /**
     * @brief Transform in the current coordinate frame.
     */
    glm::mat4 matrix_ = glm::identity<glm::mat4>();
};

}

#endif
