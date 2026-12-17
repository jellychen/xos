/**
 * @file size.h
 * @brief Two-dimensional extent with nonnegative construction helpers.
 */

#ifndef TS_BASE_MATH_SIZE_H
#define TS_BASE_MATH_SIZE_H

#include "base/require.h"
#include "scalar.h"

namespace XOS::TS::Math {

/**
 * @brief Stores horizontal and vertical lengths in model units.
 */
class Size {
public:

    /**
     * @brief Width and height in the order used by indexed access.
     */
    union {
        /**
         * @brief Groups the named components of the same stored value.
         */
        struct {
            /**
             * @brief Horizontal extent.
             */
            Scalar w_;

            /**
             * @brief Vertical extent.
             */
            Scalar h_;
        };

        /**
         * @brief Contiguous coordinate components.
         */
        Scalar v_[2];
    };

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Size& other) const {
        return XOS::TS::Base::Equal(w_, other.w_) && XOS::TS::Base::Equal(h_, other.h_);
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Size& other) const {
        return !operator==(other);
    }

    /**
     * @brief Clamps negative dimensions to zero.
     */
    void MakeValid() {
        w_ = std::max(w_, 0.0f);
        h_ = std::max(h_, 0.0f);
    }

    /**
     * @brief Constructs an extent with each dimension clamped independently.
     * @param w Requested width in model units.
     * @param h Requested height in model units.
     * @return Nonnegative width and height.
     */
    static Size Make(Scalar w, Scalar h) {
        return {std::max(w, 0.0f), std::max(h, 0.0f)};
    }
};

}

#endif
