/**
 * @file ir-fragment-depth.h
 * @brief Describes the fragment shader's declared depth-write constraint.
 */

#ifndef GLSL_IR_FRAGMENT_DEPTH_H
#define GLSL_IR_FRAGMENT_DEPTH_H

namespace GLSL {

/**
 * @brief Values follow the pinned frontend's depth layout enumeration.
 */
enum class IrFragmentDepth : unsigned char {
    /**
     * @brief No depth layout was written.
     */
    UNSPECIFIED,

    /**
     * @brief Depth writes may change the current fragment depth in either direction.
     */
    ANY,

    /**
     * @brief The written depth is greater than or equal to the current fragment depth.
     */
    GREATER,

    /**
     * @brief The written depth is less than or equal to the current fragment depth.
     */
    LESS,

    /**
     * @brief The written depth equals the current fragment depth.
     */
    UNCHANGED,
};

}

#endif
