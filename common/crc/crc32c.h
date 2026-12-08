/**
 * @file crc32c.h
 * @brief Provides the upstream Abseil crc32c API.
 */

#ifndef COMMON_CRC_CRC32C_H
#define COMMON_CRC_CRC32C_H

#include <absl/crc/crc32c.h>

namespace XOS::Common {

/**
 * @brief Holds a typed CRC32C checksum.
 */
using Crc32c = absl::crc32c_t;

/**
 * @brief Computes a CRC32C checksum over borrowed bytes.
 */
using absl::ComputeCrc32c;

/**
 * @brief Extends a checksum with borrowed bytes.
 */
using absl::ExtendCrc32c;

/**
 * @brief Extends a checksum by a specified number of zero bytes.
 */
using absl::ExtendCrc32cByZeroes;

/**
 * @brief Combines checksums of two consecutive byte ranges.
 */
using absl::ConcatCrc32c;

/**
 * @brief Copies a disjoint byte range and computes its checksum.
 */
using absl::MemcpyCrc32c;

/**
 * @brief Removes a known prefix checksum from a complete checksum.
 */
using absl::RemoveCrc32cPrefix;

/**
 * @brief Removes a known suffix checksum from a complete checksum.
 */
using absl::RemoveCrc32cSuffix;

}  // namespace XOS::Common

#endif  // COMMON_CRC_CRC32C_H
