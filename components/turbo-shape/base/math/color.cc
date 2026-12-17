/**
 * @file color.cc
 * @brief Color for geometry primitives.
 */

#include "color.h"

#include "css-color-parser.h"

namespace XOS::TS::Math {

/**
 * @brief Retrieves the r of the color.
 * @return Computed uint8 t.
 */
uint8_t Color::R() const {
    /*
     * Multiply the red component by 255 to get the actual value.
     */
    return (uint8_t)(r_ * 255);
}

/**
 * @brief Retrieves the g of the color.
 * @return Computed uint8 t.
 */
uint8_t Color::G() const {
    /*
     * Multiply the green value by 255 and return the result.
     */
    return (uint8_t)(g_ * 255);
}

/**
 * @brief Retrieves the b of the color.
 * @return Computed uint8 t.
 */
uint8_t Color::B() const {
    /*
     * Multiply the blue value by 255 to get the correct value.
     */
    return (uint8_t)(b_ * 255);
}

/**
 * @brief Retrieves the a of the color.
 * @return Computed uint8 t.
 */
uint8_t Color::A() const {
    /*
     * Multiply the alpha value by 255 to get the actual alpha value.
     */
    return (uint8_t)(a_ * 255);
}

/**
 * @brief Computes the source over result for geometry.
 * @param source Source geometry or buffer.
 * @return Source over.
 */
XOS::TS::Math::Color Color::SourceOver(const XOS::TS::Math::Color& source) const {
    auto a = (source.a_ + (1 - source.a_) * a_);

    /*
     * Multiply the source color by the alpha value, then divide it by the alpha value.
     */
    auto r = (source.r_ * source.a_ + r_ * a_ * (1 - source.a_)) / a;
    auto g = (source.g_ * source.a_ + g_ * a_ * (1 - source.a_)) / a;
    auto b = (source.b_ * source.a_ + b_ * a_ * (1 - source.a_)) / a;

    return {r, g, b, a};
}

/**
 * @brief Computes the mul alpha result for geometry.
 * @param alpha Blending factor or opacity.
 * @return Mul alpha.
 */
XOS::TS::Math::Color Color::MulAlpha(float alpha) const {
    return {r_, g_, b_, a_ * alpha};
}

/**
 * @brief Retrieves the transparency of the color.
 * @return True if the requested operation succeeds.
 */
bool Color::Transparency() const {
    return XOS::TS::Base::IsZero(a_);
}

/**
 * @brief Creates the from css str.
 * @param str Text to process.
 * @return From css str.
 */
Color Color::MakeFromCSSStr(const char* str) {
    Color result{};
    CssColorParser(str, &result);
    return result;
}

/**
 * @brief Creates the RGBA.
 * @param r Radius in model units.
 * @param g Scalar used for this operation.
 * @param b Second operand.
 * @param a First operand.
 * @return Computed color.
 */
Color Color::MakeRGBA(const Scalar r, const Scalar g, const Scalar b, const Scalar a) {
    return {r, g, b, a};
}

/**
 * @brief Computes the hex32 result for geometry.
 * @param hex Hex.
 * @return Hex32.
 */
Color Color::Hex32(uint32_t hex) {
    float a = (hex & 0xFF) / 255.0f;
    hex >>= 8;
    float b = (hex & 0xFF) / 255.0f;
    hex >>= 8;
    float g = (hex & 0xFF) / 255.0f;
    hex >>= 8;
    float r = (hex & 0xFF) / 255.0f;
    return {r, g, b, a};
}

/**
 * @brief Computes the hex64 result for geometry.
 * @param hex Hex.
 * @return Hex64.
 */
Color Color::Hex64(uint64_t hex) {
    float a = (hex & 0xFFFF) / 65535.0f;
    hex >>= 16;
    float b = (hex & 0xFFFF) / 65535.0f;
    hex >>= 16;
    float g = (hex & 0xFFFF) / 65535.0f;
    hex >>= 16;
    float r = (hex & 0xFFFF) / 65535.0f;
    return {r, g, b, a};
}

}
