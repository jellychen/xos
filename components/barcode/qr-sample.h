/**
 * @file qr-sample.h
 * @brief Samples a symbol from three finder centers and an optional alignment anchor.
 */

#ifndef NXR_COMPONENTS_BARCODE_QR_SAMPLE_H
#define NXR_COMPONENTS_BARCODE_QR_SAMPLE_H

#include "bit-matrix.h"
#include "qr-point.h"

#include <optional>
#include <string>

namespace XOS::Barcode::Detail {

/**
 * @brief Estimates and decodes a symbol from a finder triangle.
 * @param image Binarized source image.
 * @param corner Center of the finder common to both timing axes.
 * @param right Center at the other end of the first axis.
 * @param bottom Center at the other end of the second axis.
 * @param approximatePitch Module width estimated by the finder.
 * @return Payload or std::nullopt if sampling or validation fails.
 */
[[nodiscard]] std::optional<std::string> SampleQr(
    const BitMatrix& image,
    QrPoint          corner,
    QrPoint          right,
    QrPoint          bottom,
    float            approximatePitch);

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_QR_SAMPLE_H
