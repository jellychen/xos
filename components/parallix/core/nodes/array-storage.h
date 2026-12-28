/**
 * @file array-storage.h
 * @brief Share recorded storage metadata between array and atomic accesses.
 */

#ifndef PARALLIX_CORE_NODES_ARRAY_STORAGE_H
#define PARALLIX_CORE_NODES_ARRAY_STORAGE_H

#include "array.h"

#include <array>

namespace XOS::Parallix::Detail {

/**
 * @brief Recording-only array descriptor. Private aliases share a per-lane allocation.
 */
struct ArrayStorage {
    /**
     * @brief Original input or word table. A missing binding denotes private storage.
     */
    std::optional<Value> binding_;

    /**
     * @brief Absolute private word offset, or zero for a binding.
     */
    std::uint32_t base_;

    /**
     * @brief Runtime word offset relative to the binding or private allocation.
     */
    Value offset_;

    /**
     * @brief Number of logical scalar elements in the view.
     */
    std::uint32_t count_;

    /**
     * @brief Logical extents in row-major order.
     */
    ArrayShape shape_;

    /**
     * @brief Arithmetic representation of each stored element.
     */
    ScalarType type_;

    /**
     * @brief True for a private Zeros allocation and its aliases during reverse replay.
     */
    bool zero_initialized_ = false;
};

/**
 * @brief Count words per element without relying on platform scalar sizes.
 * @param type Declared scalar format.
 * @return Two for a 64-bit scalar or one for a narrower scalar.
 * @throws std::invalid_argument For an unknown format.
 */
[[nodiscard]] std::uint32_t ElementWords(ScalarType type);

/**
 * @brief Compute the logical element count after checking the physical allocation.
 * @param shape Positive dimensions in row-major order.
 * @param type Element representation.
 * @return Number of scalar elements.
 * @throws std::invalid_argument For invalid rank, dimensions, type or word count.
 */
[[nodiscard]] std::uint32_t ArrayElements(const ArrayShape& shape, ScalarType type);

/**
 * @brief Enforce exact element types before storing values or comparing search keys.
 * @param value Scalar snapshot.
 * @param type Declared array type.
 * @throws std::logic_error For a type or scope mismatch.
 */
void CheckElement(Value value, ScalarType type);

/**
 * @brief Interpret a checked scalar slot without a numeric conversion.
 * @param type Declared array type.
 * @param low First storage word.
 * @param high Most significant word, used only by wide elements.
 * @return Typed snapshot with the same payload.
 * @throws std::logic_error For invalid word types, format or scope.
 */
[[nodiscard]] Value UnpackElement(ScalarType type, Value low, Value high = {});

/**
 * @brief Extract storage words for an already type-checked scalar snapshot.
 * @param type Declared array type.
 * @param value Matching scalar.
 * @return Low word first. The second handle is unused for a single-word element.
 * @throws std::logic_error For invalid scalar snapshots or format.
 */
[[nodiscard]] std::array<Value, 2> PackElement(ScalarType type, Value value);

}  // namespace XOS::Parallix::Detail

#endif
