/**
 * @file layout.h
 * @brief Immutable description of the slots in one span.
 */

#ifndef COMPONENTS_MEMORA_LAYOUT_H
#define COMPONENTS_MEMORA_LAYOUT_H

#include "cell.h"

#include <cstddef>

namespace XOS::Memora::Detail {

class Marker;
class ParallelMarker;

/**
 * @brief Shares one scanner per C++ type without RTTI or a global type registry.
 */
struct Layout {
    /**
     * @brief Slot size and alignment in bytes, including the cell prefix.
     */
    std::size_t stride_;
    std::size_t alignment_;

    /**
     * @brief Exact number of declared atomic edges per slot, including fixed arrays.
     */
    std::size_t edges_;

    /**
     * @brief Null for leaf objects. Otherwise visits only declared atomic references.
     */
    void (*scan_)(Marker&, std::byte*) noexcept;

    /**
     * @brief Uses a private work stack on hosts that support parallel marking.
     */
    void (*parallel_scan_)(ParallelMarker&, std::byte*) noexcept;

    /**
     * @brief Uses the typed base conversion for an already resolved child without recomputing its
     * index.
     */
    void (*scan_cell_)(ParallelMarker&, Cell*) noexcept;
};

}

#endif
