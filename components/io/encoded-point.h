/**
 * @file encoded-point.h
 * @brief Holds one encoded Unicode scalar without dynamic allocation.
 */

#ifndef NXR_IO_ENCODED_POINT_H
#define NXR_IO_ENCODED_POINT_H

#include <array>
#include <cstddef>

namespace XOS::IO::Detail {

/**
 * @brief Encoded bytes for one scalar in a native text codec.
 */
struct EncodedPoint {
    /**
     * @brief Inline encoder output.
     */
    std::array<std::byte, 4> bytes_{};

    /**
     * @brief Number of valid output bytes. Zero denotes ignored input.
     */
    std::size_t count_ = 0;
};

}  // namespace XOS::IO::Detail

#endif  // NXR_IO_ENCODED_POINT_H
