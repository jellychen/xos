/**
 * @file element.h
 * @brief Describe the static layout of a scalar array or cooperative tile.
 */

#ifndef PARALLIX_CORE_NODES_ELEMENT_H
#define PARALLIX_CORE_NODES_ELEMENT_H

#include <vector>

namespace XOS::Parallix {

/**
 * @brief Static dimensions, coordinates or strides copied at recording time.
 */
using ArrayShape = std::vector<int>;

/**
 * @brief Scalar array formats. Each value occupies one u32 slot or two for 64-bit types.
 */
enum class ScalarType {
    /**
     * @brief IEEE binary32.
     */
    F32,

    /**
     * @brief Unsigned 32-bit integer.
     */
    U32,

    /**
     * @brief Signed 32-bit integer stored in one two's-complement word.
     */
    I32,

    /**
     * @brief Signed 8-bit integer stored in the low bits of one word.
     */
    I8,

    /**
     * @brief Unsigned 8-bit integer stored in the low bits of one word.
     */
    U8,

    /**
     * @brief Signed 16-bit integer stored in the low bits of one word.
     */
    I16,

    /**
     * @brief Unsigned 16-bit integer stored in the low bits of one word.
     */
    U16,

    /**
     * @brief IEEE binary16 stored in the low bits of one word.
     */
    F16,

    /**
     * @brief Brain floating point stored in the low bits of one word.
     */
    BF16,

    /**
     * @brief Signed 64-bit integer stored low word first.
     */
    I64,

    /**
     * @brief Unsigned 64-bit integer stored low word first.
     */
    U64,

    /**
     * @brief IEEE binary64 stored low word first.
     */
    F64
};

}  // namespace XOS::Parallix

#endif
