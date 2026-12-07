/**
 * @file qr-point.h
 * @brief Image coordinates used to fit and sample a QR symbol.
 */

#ifndef NXR_COMPONENTS_BARCODE_QR_POINT_H
#define NXR_COMPONENTS_BARCODE_QR_POINT_H

namespace XOS::Barcode::Detail {

/**
 * @brief Point or displacement in source pixel coordinates.
 */
struct QrPoint {
    /**
     * @brief Horizontal and vertical components, in pixels.
     */
    float x_;
    float y_;
};

/**
 * @brief Adds a displacement to a point.
 * @param a First coordinate or displacement.
 * @param b Second coordinate or displacement.
 * @return Component-wise sum.
 */
inline QrPoint operator+(QrPoint a, QrPoint b) noexcept {
    return {a.x_ + b.x_, a.y_ + b.y_};
}

/**
 * @brief Takes the displacement from b to a.
 * @param a End of the displacement.
 * @param b Start of the displacement.
 * @return Component-wise difference.
 */
inline QrPoint operator-(QrPoint a, QrPoint b) noexcept {
    return {a.x_ - b.x_, a.y_ - b.y_};
}

/**
 * @brief Scales a displacement.
 * @param point Displacement.
 * @param scale Scalar multiplier.
 * @return Scaled displacement.
 */
inline QrPoint operator*(QrPoint point, float scale) noexcept {
    return {point.x_ * scale, point.y_ * scale};
}

/**
 * @brief Measures the component of one vector against another.
 * @param a First vector.
 * @param b Second vector.
 * @return Their scalar product.
 */
inline float Dot(QrPoint a, QrPoint b) noexcept {
    return a.x_ * b.x_ + a.y_ * b.y_;
}

/**
 * @brief Measures the signed area spanned by two vectors.
 * @param a First vector.
 * @param b Second vector.
 * @return Two-dimensional cross product.
 */
inline float Cross(QrPoint a, QrPoint b) noexcept {
    return a.x_ * b.y_ - a.y_ * b.x_;
}

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_QR_POINT_H
