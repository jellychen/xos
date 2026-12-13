/**
 * @file scan-edge.h
 * @brief Incremental crossing state for the binary scan converter.
 */

#ifndef XOS_PICASSO_GEOMETRY_SCAN_EDGE_H
#define XOS_PICASSO_GEOMETRY_SCAN_EDGE_H

#include <cstdint>

namespace XOS::Picasso::Detail {

/**
 * @brief Holds the current intersection and one-row increment of a nonhorizontal edge.
 */
struct ScanEdge {
    /**
     * @brief First visible row touched by the edge.
     */
    int first_;

    /**
     * @brief Exclusive last visible row.
     */
    int end_;

    /**
     * @brief Current x intersection with sixteen fractional bits.
     */
    std::int64_t x_;

    /**
     * @brief Signed horizontal step per row with sixteen fractional bits.
     */
    std::int64_t step_;

    /**
     * @brief Signed winding contribution before reversal to increasing y.
     */
    int winding_;

    /**
     * @brief Round a crossing to its half-open column boundary.
     * @return Integer column with exact half pixels rounded upwards.
     */
    [[nodiscard]] int Column() const noexcept {
        return static_cast<int>((x_ + 32768) >> 16);
    }
};

}

#endif
