/**
 * @file color.h
 * @brief Color for geometry primitives.
 */

#ifndef TS_BASE_MATH_COLOR_H
#define TS_BASE_MATH_COLOR_H

#include "base/require.h"
#include "scalar.h"

namespace XOS::TS::Math {

/**
 * @brief Color for geometry.
 */
class Color {
public:

    /**
     * @brief Named color channels and indexed access to the same components.
     */
    union {
        /**
         * @brief Groups the named components of the same stored value.
         */
        struct {
            /**
             * @brief Component R.
             */
            Scalar r_;

            /**
             * @brief Component G.
             */
            Scalar g_;

            /**
             * @brief Second component.
             */
            Scalar b_;

            /**
             * @brief First component.
             */
            Scalar a_;
        };

        /**
         * @brief Contiguous coordinate components.
         */
        Scalar v_[4];
    };

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Color& other) const {
        return XOS::TS::Base::Equal(r_, other.r_) && XOS::TS::Base::Equal(g_, other.g_) &&
               XOS::TS::Base::Equal(b_, other.b_) && XOS::TS::Base::Equal(a_, other.a_);
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Color& other) const {
        return !operator==(other);
    }

    /**
     * @brief Retrieves the r of the color.
     * @return Computed uint8 t.
     */
    uint8_t R() const;

    /**
     * @brief Retrieves the g of the color.
     * @return Computed uint8 t.
     */
    uint8_t G() const;

    /**
     * @brief Retrieves the b of the color.
     * @return Computed uint8 t.
     */
    uint8_t B() const;

    /**
     * @brief Retrieves the a of the color.
     * @return Computed uint8 t.
     */
    uint8_t A() const;

    /**
     * @brief Retrieves the transparency of the color.
     * @return True if the requested operation succeeds.
     */
    bool Transparency() const;

    /**
     * @brief Computes the source over result for geometry.
     * @param color Color value.
     * @return Source over.
     */
    XOS::TS::Math::Color SourceOver(const XOS::TS::Math::Color& color) const;

    /**
     * @brief Computes the mul alpha result for geometry.
     * @param alpha Blending factor or opacity.
     * @return Mul alpha.
     */
    XOS::TS::Math::Color MulAlpha(float alpha) const;

    /**
     * @brief Creates the from css str.
     * @param str Text to process.
     * @return From css str.
     */
    static Color MakeFromCSSStr(const char* str);

    /**
     * @brief Creates the RGBA.
     * @param r Radius in model units.
     * @param g Scalar used for this operation.
     * @param b Second operand.
     * @param a First operand.
     * @return Computed color.
     */
    static Color MakeRGBA(const Scalar r, const Scalar g, const Scalar b, const Scalar a);

    /**
     * @brief Computes the hex32 result for geometry.
     * @param hex Hex.
     * @return Hex32.
     */
    static Color Hex32(uint32_t hex);

    /**
     * @brief Computes the hex64 result for geometry.
     * @param hex Hex.
     * @return Hex64.
     */
    static Color Hex64(uint64_t hex);
};

}

#endif
