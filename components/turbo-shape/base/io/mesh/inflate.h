/**
 * @file inflate.h
 * @brief Bounded RFC 1951 decoding of compressed model parts.
 */

#ifndef TS_BASE_IO_MESH_INFLATE_H
#define TS_BASE_IO_MESH_INFLATE_H

#include <string>
#include <string_view>

namespace XOS::TS::Detail::Model {

/**
 * @brief Expands one raw DEFLATE stream without a declared output length.
 * @param bytes Entire compressed payload without a container header.
 * @param limit Maximum number of decoded bytes.
 * @return All decoded bytes, including an empty string for an empty stream.
 * @throws std::invalid_argument On malformed data, trailing bytes or a limit violation.
 */
[[nodiscard]] std::string InflateBounded(std::string_view bytes, size_t limit);

/**
 * @brief Inflates a single raw DEFLATE stream against an expected byte count.
 * @param bytes Raw compressed bytes.
 * @param size Expected output length, already checked against caller limits.
 * @return Fully decoded data, never a partial prefix.
 */
[[nodiscard]] std::string Inflate(std::string_view bytes, size_t size);

}

#endif
