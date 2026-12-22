/**
 * @file cell.h
 * @brief Common prefix of all managed slots.
 */

#ifndef COMPONENTS_MEMORA_CELL_H
#define COMPONENTS_MEMORA_CELL_H

#include <cstddef>
#include <cstdint>

#ifndef MEMORA_EXPLICIT_INDEX
#if !defined(UINTPTR_MAX) || defined(__CHERI_PURE_CAPABILITY__)
#define MEMORA_EXPLICIT_INDEX 1
#else
#define MEMORA_EXPLICIT_INDEX 0
#endif
#endif

// Consumers and the collector must agree on the prefix of every managed slot.
#if defined(_MSC_VER)
#if MEMORA_EXPLICIT_INDEX
#pragma detect_mismatch("MEMORA_EXPLICIT_INDEX", "1")
#else
#pragma detect_mismatch("MEMORA_EXPLICIT_INDEX", "0")
#endif
#endif

namespace XOS::Memora::Detail {

struct Span;

/**
 * @brief Identifies the span owning a live slot. Only the heap constructs cells.
 */
struct Cell {
    /**
     * @brief Stable owner for the complete lifetime of this allocation.
     */
    Span* span_;
#if MEMORA_EXPLICIT_INDEX

    /**
     * @brief Exact slot number on targets lacking a flat pointer representation.
     */
    std::size_t index_ = 0;
#endif
};

}

#endif
