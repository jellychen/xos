/**
 * @file matrix-3x3-parcel.h
 * @brief Matrix 3x3 parcel for geometry primitives.
 */

#ifndef TS_BASE_MATH_MATRIX_3X3_PARCEL_H
#define TS_BASE_MATH_MATRIX_3X3_PARCEL_H

#include "base/require.h"
#include "matrix.h"

namespace XOS::TS::Math {

/**
 * @brief Matrix3x3 parcel for geometry.
 */
class Matrix3x3Parcel {
public:

    /**
     * @brief Initializes the matrix3x3 parcel with its default state.
     */
    Matrix3x3Parcel() = default;

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Matrix3x3Parcel* GetPtr() {
        return this;
    }

    /**
     * @brief Converts the stored components to a mat3.
     * @return Converted value with independent storage.
     */
    operator const glm::mat3() const {
        return matrix_;
    }

    /**
     * @brief Converts the stored components to a mat3.
     * @return Converted value with independent storage.
     */
    operator glm::mat3() {
        return matrix_;
    }

    /**
     * @brief Transform in the current coordinate frame.
     */
    glm::mat3 matrix_;
};

}

#endif
