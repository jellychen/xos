/**
 * @file matrix-4x4-parcel.h
 * @brief Matrix 4x4 parcel for geometry primitives.
 */

#ifndef TS_BASE_MATH_MATRIX_4X4_PARCEL_H
#define TS_BASE_MATH_MATRIX_4X4_PARCEL_H

#include "base/require.h"
#include "matrix.h"

namespace XOS::TS::Math {

/**
 * @brief Matrix4x4 parcel for geometry.
 */
class Matrix4x4Parcel {
public:

    /**
     * @brief Initializes the matrix4x4 parcel with its default state.
     */
    Matrix4x4Parcel() = default;

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Matrix4x4Parcel* GetPtr() {
        return this;
    }

    /**
     * @brief Converts the stored components to a mat4.
     * @return Converted value with independent storage.
     */
    operator const glm::mat4() const {
        return matrix_;
    }

    /**
     * @brief Converts the stored components to a mat4.
     * @return Converted value with independent storage.
     */
    operator glm::mat4() {
        return matrix_;
    }

    /**
     * @brief Transform in the current coordinate frame.
     */
    glm::mat4 matrix_;
};

}

#endif
