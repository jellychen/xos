/**
 * @file bits.h
 * @brief Bits for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_BITS_H
#define TS_BASE_CONTAINERS_BITS_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Computes the bit fit2 pow result for geometry.
 * @param value Value to store or compare.
 * @return Bit fit2 pow.
 */
inline constexpr uint32_t BitFit2Pow(uint32_t value) {
    if (0 == value) {
        return 1;
    } else {
        auto n = value - 1;
        n |= n >> 1;
        n |= n >> 2;
        n |= n >> 4;
        n |= n >> 8;
        n |= n >> 16;
        return n + 1;
    }
}

/**
 * @brief Returns true iff |value| is a power of 2.
 * @param value Value to store or compare.
 * @return True when the input is power of two.
 */
template <typename t, typename = std::enable_if<std::is_integral<t>::value>>
constexpr bool IsPowerOfTwo(t value) {
    /*
     * From "Hacker's Delight": Section 2.1 Manipulating Rightmost Bits.
     */

    /*
     * Only positive integers with a single bit set are powers of two. If only one bit is set in x
     * (e.g. 0b00000100000000) then |x-1| will have that bit set to zero and all bits to its right
     * set to 1 (e.g. 0b00000011111111). Hence |x & (x-1)| is 0 iff x is a power of two.
     */
    return value > 0 && (value & (value - 1)) == 0;
}

/**
 * @brief Round up |size| to a multiple of alignment, which must be a power of two.
 * @param size Number of elements.
 * @param alignment Alignment.
 * @return Align.
 */
inline constexpr size_t Align(size_t size, size_t alignment) {
    assert(IsPowerOfTwo(alignment));
    return (size + alignment - 1) & ~(alignment - 1);
}

/**
 * @brief Advance |ptr| to the next multiple of alignment, which must be a power of two. Defined
 * for types where sizeof(T) is one byte.
 * @param ptr Pointer to the referenced object.
 * @param alignment Alignment.
 * @return Borrowed pointer to the align, valid while its owner retains the storage.
 */
template <typename t, typename = typename std::enable_if<sizeof(t) == 1>::type>
inline t* Align(t* ptr, size_t alignment) {
    return reinterpret_cast<t*>(Align(reinterpret_cast<size_t>(ptr), alignment));
}

/**
 * @brief Round down |size| to a multiple of alignment, which must be a power of two.
 * @param size Number of elements.
 * @param alignment Alignment.
 * @return Align down.
 */
inline size_t AlignDown(size_t size, size_t alignment) {
    assert(IsPowerOfTwo(alignment));
    return size & ~(alignment - 1);
}

/**
 * @brief Of two. Defined for types where sizeof(T) is one byte.
 * @param ptr Pointer to the referenced object.
 * @param alignment Alignment.
 * @return Borrowed pointer to the align down, valid while its owner retains the storage.
 */
template <typename t, typename = typename std::enable_if<sizeof(t) == 1>::type>
inline t* AlignDown(t* ptr, size_t alignment) {
    return reinterpret_cast<t*>(AlignDown(reinterpret_cast<size_t>(ptr), alignment));
}

}

#endif
