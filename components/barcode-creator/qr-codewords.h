/**
 * @file qr-codewords.h
 * @brief Packs payload bits and constructs the interleaved QR codeword stream.
 */

#ifndef XOS_COMPONENTS_BARCODE_CREATOR_QR_CODEWORDS_H
#define XOS_COMPONENTS_BARCODE_CREATOR_QR_CODEWORDS_H

#include "creator.h"

#include "../barcode/qr-layout.h"

#include <array>

namespace XOS::BarcodeCreator::Detail {

/**
 * @brief One complete interleaved stream with the metadata needed to lay out its symbol.
 */
struct QrCodewords {
    /**
     * @brief Transmitted codewords in order, followed by unused storage.
     */
    std::array<std::uint8_t, Barcode::Detail::kMaxQrCodewords> bytes_;

    /**
     * @brief Occupied bytes, symbol version 1 through 40, and correction level 0 through 3.
     */
    int size_;
    int version_;
    int level_;
};

/**
 * @brief Selects an encoding mode and creates data and parity codewords.
 * @param text Borrowed UTF-8 bytes.
 * @param maxVersion Highest version permitted by the canvas, between 1 and 40.
 * @param correction Minimum correction level.
 * @param output Destination populated on success.
 * @return True when the text is valid and fits a permitted version.
 */
[[nodiscard]] bool EncodeQrCodewords(
    std::string_view  text,
    int               maxVersion,
    QrErrorCorrection correction,
    QrCodewords&      output) noexcept;

}  // namespace XOS::BarcodeCreator::Detail

#endif  // XOS_COMPONENTS_BARCODE_CREATOR_QR_CODEWORDS_H
