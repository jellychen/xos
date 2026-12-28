/**
 * @file scan-float.h
 * @brief Optional floating-point conversions for the byte input family.
 */

#ifndef MINIOS_USER_SCAN_FLOAT_H
#define MINIOS_USER_SCAN_FLOAT_H

#include "user/scan-field.h"
#include "user/scan-input.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Reads a decimal, hexadecimal or special floating-point value in the C locale.
 * @param input Source after any leading white space.
 * @param field Field width and target representation.
 * @param arguments Cursor at the destination, unused for suppressed fields.
 * @return Match, incomplete prefix or insufficient working storage.
 */
[[nodiscard]] ScanResult
ScanFloat(ScanInput& input, const ScanField& field, va_list& arguments) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
