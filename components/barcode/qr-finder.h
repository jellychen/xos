/**
 * @file qr-finder.h
 * @brief Finds and reads a QR symbol in a dark-on-light bit matrix.
 */

#ifndef NXR_COMPONENTS_BARCODE_QR_FINDER_H
#define NXR_COMPONENTS_BARCODE_QR_FINDER_H

#include "bit-matrix.h"

#include <optional>
#include <string>

namespace XOS::Barcode::Detail {

/**
 * @brief Searches for a finder triangle and verifies the symbol it describes.
 * @param image Source bits, with the desired scan polarity already selected.
 * @return The first verified payload, or std::nullopt.
 */
[[nodiscard]] std::optional<std::string> FindQr(const BitMatrix& image);

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_QR_FINDER_H
