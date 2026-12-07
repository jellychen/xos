/**
 * @file wide-line-range.h
 * @brief Contiguous instance range in an authored wide-line buffer.
 */

#ifndef NXR_ADAPTER_WIDE_LINE_RANGE_H
#define NXR_ADAPTER_WIDE_LINE_RANGE_H

#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Submit surviving instances without copying endpoints or changing their order.
 */
struct WideLineRange {
    /**
     * @brief Index of the first instance in the immutable geometry buffer.
     */
    std::uint32_t first_;

    /**
     * @brief Number of consecutive instances beginning at first_.
     */
    std::uint32_t count_;
};

}  // namespace XOS::Nerion::Detail
#endif
