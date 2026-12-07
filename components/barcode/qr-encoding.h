/**
 * @file qr-encoding.h
 * @brief Converts QR byte segments to UTF-8 or retains explicitly binary content.
 */

#ifndef NXR_COMPONENTS_BARCODE_QR_ENCODING_H
#define NXR_COMPONENTS_BARCODE_QR_ENCODING_H

#include <cstdint>
#include <span>
#include <string>

namespace XOS::Barcode::Detail {

/**
 * @brief Appends one QR segment using its Extended Channel Interpretation.
 * @param output Destination for UTF-8 or binary bytes.
 * @param bytes Source segment.
 * @param eci Character set designator, or -1 for automatic interpretation.
 * @return True on successful conversion.
 */
[[nodiscard]] bool AppendQrBytes(std::string& output, std::span<const std::uint8_t> bytes, int eci);

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_QR_ENCODING_H
