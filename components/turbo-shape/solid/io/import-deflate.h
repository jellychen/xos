/**
 * @file import-deflate.h
 * @brief Encodes the independent DEFLATE stream of a cached STEP import.
 * @details C++20 adaptation of SolidCraft STEP imports. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_IMPORT_DEFLATE_H
#define TS_SOLID_IO_IMPORT_DEFLATE_H

#include <string>
#include <string_view>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Encodes a raw RFC 1951 stream with no container or checksum.
 * @param bytes Payload bounded by the geometry IO limit.
 * @return The smaller of fixed Huffman and stored blocks.
 */
[[nodiscard]] std::string DeflateImport(std::string_view bytes);

}

#endif
