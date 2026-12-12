/**
 * @file ir-array-sizes.h
 * @brief Preserves array dimensions and specialization-constant expressions.
 */

#ifndef GLSL_IR_ARRAY_SIZES_H
#define GLSL_IR_ARRAY_SIZES_H

#include <memory_resource>
#include <vector>

namespace GLSL {

/**
 * @brief A specialization constant is a graph reference, not an owned syntax child.
 */
class IrTyped;

/**
 * @brief One outer-to-inner array dimension; size zero denotes an unsized dimension.
 */
struct IrArraySize {
    /**
     * @brief Nominal dimension size; specialization defaults remain paired with node_.
     */
    unsigned int size_ = 0;

    /**
     * @brief Borrowed specialization expression; null for an ordinary dimension.
     */
    IrTyped* node_ = nullptr;
};

/**
 * @brief Complete TArraySizes payload, including implicit-size and indexing state.
 */
struct IrArraySizes {
    /**
     * @brief Binds dimension storage to the lifetime chosen by the tree owner.
     * @param resource Allocator supplying vector element storage.
     */
    explicit IrArraySizes(std::pmr::memory_resource* resource = std::pmr::get_default_resource())
        : sizes_(resource) {
    }

    /**
     * @brief Dimensions ordered from outermost to innermost.
     */
    std::pmr::vector<IrArraySize> sizes_;

    /**
     * @brief Maximum statically referenced outer dimension bound.
     */
    int implicit_array_size_ = 0;

    /**
     * @brief Whether the outer size is still inferred.
     */
    bool implicitly_sized_ = true;

    /**
     * @brief Whether a nonconstant index prevents implicit sizing.
     */
    bool variably_indexed_ = false;
};

}  // namespace GLSL

#endif
