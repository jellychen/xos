/**
 * @file inflate-zlib.h
 * @brief Bounded decoding of zlib-wrapped data for internal asset importers.
 */

#ifndef NXR_RENDER_CORE_INFLATE_ZLIB_H
#define NXR_RENDER_CORE_INFLATE_ZLIB_H

#include <cstdint>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Inflate a complete stream into a caller-sized destination or throw on size mismatch.
 */
void InflateZlib(std::span<const std::uint8_t> source, std::span<std::uint8_t> destination);

}  // namespace XOS::Nerion::Detail
#endif
