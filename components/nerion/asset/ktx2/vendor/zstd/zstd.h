/**
 * @file zstd.h
 * @brief Bind Basis Universal to the three private Zstandard functions it uses.
 */

#ifndef NXR_ASSET_KTX2_VENDOR_ZSTD_H
#define NXR_ASSET_KTX2_VENDOR_ZSTD_H

#include <stddef.h>

namespace XOS::Nerion::Detail {

extern "C" {

/**
 * @brief Decode one Zstandard frame into the caller's buffer.
 * @param destination Writable output bytes.
 * @param capacity Output buffer size in bytes.
 * @param source Encoded frame bytes.
 * @param size Encoded size in bytes.
 * @return Number of decoded bytes, or an encoded error.
 */
size_t nxr_ZSTD_decompress(void* destination, size_t capacity, const void* source, size_t size);

/**
 * @brief Interpret a Zstandard result code.
 * @param code Value returned by the decoder.
 * @return Nonzero for a decoder error.
 */
unsigned nxr_ZSTD_isError(size_t code);

/**
 * @brief Read the declared decoded size from a Zstandard frame.
 * @param source Encoded frame bytes.
 * @param size Encoded size in bytes.
 * @return Declared size, or one of the upstream unknown and error sentinels.
 */
unsigned long long nxr_ZSTD_getFrameContentSize(const void* source, size_t size);

}  // extern "C"

}  // namespace XOS::Nerion::Detail

#define ZSTD_decompress ::XOS::Nerion::Detail::nxr_ZSTD_decompress
#define ZSTD_isError ::XOS::Nerion::Detail::nxr_ZSTD_isError
#define ZSTD_getFrameContentSize ::XOS::Nerion::Detail::nxr_ZSTD_getFrameContentSize
#define ZSTD_CONTENTSIZE_UNKNOWN (0ULL - 1)
#define ZSTD_CONTENTSIZE_ERROR (0ULL - 2)

#endif
