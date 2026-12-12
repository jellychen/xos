/**
 * @file qr-support.h
 * @brief Selects the portable encoder or its unavailable implementation for all translation units.
 */

#ifndef XOS_COMPONENTS_BARCODE_CREATOR_QR_SUPPORT_H
#define XOS_COMPONENTS_BARCODE_CREATOR_QR_SUPPORT_H

#include <climits>
#include <cstdint>
#include <version>

/**
 * @brief The bit writer needs a 32-bit int, canvas dimensions must fit size_t, and the mask
 *     scorer counts bits in exact 64-bit words. The field tables also use exact 16-bit indices.
 */
#if defined(XOS_BARCODE_CREATOR_DISABLE_QR) || INT_MAX < 2147483647 || SIZE_MAX < UINT_MAX || \
    !defined(UINT16_MAX) || !defined(UINT64_MAX) || !defined(__cpp_lib_bitops)
#define XOS_BARCODE_CREATOR_HAS_QR 0
#else
#define XOS_BARCODE_CREATOR_HAS_QR 1
#endif

#endif  // XOS_COMPONENTS_BARCODE_CREATOR_QR_SUPPORT_H
