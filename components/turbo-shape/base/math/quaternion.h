/**
 * @file quaternion.h
 * @brief Quaternion for geometry primitives.
 */

#ifndef TS_BASE_MATH_QUATERNION_H
#define TS_BASE_MATH_QUATERNION_H

#include "base/require.h"
#include "scalar.h"
#include "matrix.h"

namespace XOS::TS::Math {

/**
 * @brief Quat for geometry.
 */
class Quat final {
public:

    /**
     * @brief Initializes the quat with its default state.
     */
    Quat() = default;

    /**
     * @brief Computes the make result for geometry.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @param w Fourth component.
     * @return Computed quat.
     */
    static Quat Make(Scalar x, Scalar y, Scalar z, Scalar w);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Quat* GetPtr() {
        return this;
    }

    /**
     * @brief Stores the supplied quat value.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @param w Fourth component.
     */
    void Set(Scalar x, Scalar y, Scalar z, Scalar w);

    /**
     * @brief Performs the from step for geometry.
     * @param matrix Transformation matrix.
     */
    void From(const glm::mat4& matrix);

    /**
     * @brief Converts the input to mat4.
     * @return Computed mat4.
     */
    glm::mat4 ToMat4() const;

    /**
     * @brief Interpolates directions along a spherical arc.
     * @param other Instance to copy or compare.
     * @param factor Factor.
     * @return Slerp.
     */
    Quat Slerp(const Quat& other, float factor) const;

private:

    /**
     * @brief Quat.
     */
    glm::quat quat_;
};

}

#endif
