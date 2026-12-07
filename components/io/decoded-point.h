/**
 * @file decoded-point.h
 * @brief Defines the result of inspecting a single Unicode sequence.
 */

#ifndef NXR_IO_DECODED_POINT_H
#define NXR_IO_DECODED_POINT_H

#include <cstddef>
#include <optional>

namespace XOS::IO::Detail {

/**
 * @brief Decoded scalar and source byte count.
 */
struct DecodedPoint {
    /**
     * @brief Output scalar, empty for ignored input or an incomplete sequence.
     */
    std::optional<char32_t> point_;

    /**
     * @brief Consumed source bytes. Zero means EOF or more input is required.
     */
    std::size_t count_ = 0;
};

}  // namespace XOS::IO::Detail

#endif  // NXR_IO_DECODED_POINT_H
