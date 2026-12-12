/**
 * @file qr-support.h
 * @brief Selects the QR decoder from target capabilities at compile time.
 */

#ifndef NXR_COMPONENTS_BARCODE_QR_SUPPORT_H
#define NXR_COMPONENTS_BARCODE_QR_SUPPORT_H

#include <climits>
#include <cstdint>
#include <version>

/**
 * @brief Coordinates and byte offsets need at least 32 bits. Tile ranges and packed rows use
 *     exact 16- and 32-bit words. Run detection and BCH decoding use C++20 bit operations.
 */
#if defined(XOS_BARCODE_DISABLE_QR) || INT_MAX < 2147483647 || SIZE_MAX < 4294967295U || \
    !defined(UINT16_MAX) || !defined(UINT32_MAX) || !defined(__cpp_lib_bitops) ||        \
    !defined(__cpp_lib_int_pow2)
#define XOS_BARCODE_HAS_QR 0
#else
#define XOS_BARCODE_HAS_QR 1
#endif

#endif  // NXR_COMPONENTS_BARCODE_QR_SUPPORT_H
