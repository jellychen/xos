/**
 * @file qr-symbol.h
 * @brief Places QR codewords, function patterns and format information on a module grid.
 */

#ifndef XOS_COMPONENTS_BARCODE_CREATOR_QR_SYMBOL_H
#define XOS_COMPONENTS_BARCODE_CREATOR_QR_SYMBOL_H

#include "qr-codewords.h"

namespace XOS::BarcodeCreator::Detail {

/**
 * @brief Square QR matrix stored as tightly packed, row-major grayscale modules.
 */
struct QrSymbol {
    /**
     * @brief Black (0) and white (255) modules, followed by unused storage.
     */
    std::array<std::uint8_t, Barcode::Detail::kMaxQrSide * Barcode::Detail::kMaxQrSide> modules_;

    /**
     * @brief Symbol side in modules, before the quiet zone.
     */
    int side_;
};

/**
 * @brief Builds the matrix and applies the lowest-penalty data mask.
 * @param words Interleaved codewords and QR metadata.
 * @param symbol Destination grayscale module grid.
 */
void BuildQrSymbol(const QrCodewords& words, QrSymbol& symbol) noexcept;

}  // namespace XOS::BarcodeCreator::Detail

#endif  // XOS_COMPONENTS_BARCODE_CREATOR_QR_SYMBOL_H
