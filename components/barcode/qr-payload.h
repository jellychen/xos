/**
 * @file qr-payload.h
 * @brief Interprets the corrected QR data codewords as text or binary payload.
 */

#ifndef NXR_COMPONENTS_BARCODE_QR_PAYLOAD_H
#define NXR_COMPONENTS_BARCODE_QR_PAYLOAD_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace XOS::Barcode::Detail {

/**
 * @brief Reads and concatenates the QR data segments.
 * @param codewords Corrected data bytes in segment order.
 * @param version Symbol version, which determines the segment length fields.
 * @return Decoded content or std::nullopt for invalid or unsupported segments.
 */
[[nodiscard]] std::optional<std::string> ReadQrPayload(
    std::span<const std::uint8_t> codewords,
    int                           version);

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_QR_PAYLOAD_H
