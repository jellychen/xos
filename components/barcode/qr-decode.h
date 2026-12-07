/**
 * @file qr-decode.h
 * @brief Decodes a sampled, row-major QR Model 2 module grid.
 */

#ifndef NXR_COMPONENTS_BARCODE_QR_DECODE_H
#define NXR_COMPONENTS_BARCODE_QR_DECODE_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace XOS::Barcode::Detail {

/**
 * @brief Reads format, codewords, and payload from a sampled symbol.
 * @param modules Row-major grid with each module represented by zero or one.
 * @param side Side of the square grid, in modules.
 * @return The decoded payload, or std::nullopt when neither orientation is valid.
 */
[[nodiscard]] std::optional<std::string> DecodeQrGrid(
    std::span<const std::uint8_t> modules,
    int                           side);

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_QR_DECODE_H
