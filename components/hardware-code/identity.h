/**
 * @file identity.h
 * @brief Internal platform identity readers and bounded firmware decoding.
 */

#ifndef XOS_HARDWARE_CODE_IDENTITY_H
#define XOS_HARDWARE_CODE_IDENTITY_H

#include "hardware-code.h"

namespace XOS::HardwareCode::Detail {

/**
 * @brief Domain-separates installation-only requests from hardware-bound requests.
 * @param product Permanent application namespace.
 * @param seed Random installation token persisted by the selected platform.
 * @param hash Borrowed SHA-256 implementation.
 * @return Owned installation digest or no value for invalid inputs.
 */
[[nodiscard]] std::optional<Code>
FromInstallation(std::string_view product, const Identifier& seed, Hash& hash) noexcept;

/**
 * @brief Parses exactly 32 hexadecimal digits with optional standard UUID separators.
 * @param text Borrowed ASCII identifier.
 * @return Canonical bytes or no value on malformed input.
 */
[[nodiscard]] std::optional<Identifier> ParseId(std::string_view text) noexcept;

/**
 * @brief Reads a type-one UUID from Windows raw SMBIOS data.
 * @param raw Complete borrowed RSMB response including its eight-byte header.
 * @return Canonical UUID or no value on malformed or missing records.
 */
[[nodiscard]] std::optional<Identifier> ParseFirmware(std::span<const std::uint8_t> raw) noexcept;

}
#endif
