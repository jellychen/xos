/**
 * @file matrix-2x2-parcel.h
 * @brief Matrix 2x2 parcel for geometry primitives.
 */

#ifndef TS_BASE_MATH_MATRIX_2X2_PARCEL_H
#define TS_BASE_MATH_MATRIX_2X2_PARCEL_H

#include "base/require.h"
#include "matrix.h"

namespace XOS::TS::Math {

/**
 * @brief Matrix2x2 parcel for geometry.
 */
class Matrix2x2Parcel {
public:

    /**
     * @brief Initializes the matrix2x2 parcel with its default state.
     */
    Matrix2x2Parcel() = default;

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Matrix2x2Parcel* GetPtr() {
        return this;
    }

    /**
     * @brief Converts the stored components to a mat2.
     * @return Converted value with independent storage.
     */
    operator const glm::mat2() const {
        return matrix_;
    }

    /**
     * @brief Converts the stored components to a mat2.
     * @return Converted value with independent storage.
     */
    operator glm::mat2() {
        return matrix_;
    }

    /**
     * @brief Transform in the current coordinate frame.
     */
    glm::mat2 matrix_;
};

}

#endif
