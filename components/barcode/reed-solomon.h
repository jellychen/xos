/**
 * @file reed-solomon.h
 * @brief Verifies and repairs one QR Code error correction block.
 */

#ifndef NXR_COMPONENTS_BARCODE_REED_SOLOMON_H
#define NXR_COMPONENTS_BARCODE_REED_SOLOMON_H

#include <cstdint>
#include <span>

namespace XOS::Barcode::Detail {

/**
 * @brief Corrects a received QR block over GF(256) in place.
 * @param block At most 255 codewords, with parity following data.
 * @param parity Number of parity codewords, from 1 through 30.
 * @return True for a verified block, or false when it cannot be corrected.
 */
[[nodiscard]] bool CorrectQrBlock(std::span<std::uint8_t> block, int parity) noexcept;

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_REED_SOLOMON_H
