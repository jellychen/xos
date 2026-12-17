/**
 * @file constants.h
 * @brief Constants for solid boolean operations.
 */

#ifndef TS_BOOLEAN_CONSTANTS_H
#define TS_BOOLEAN_CONSTANTS_H

#include "base/require.h"

namespace XOS::TS {

/**
 * @brief Selects the occupied regions retained by a solid boolean operation.
 */
enum class Boolean {
    /**
     * @brief Points in either operand.
     */
    UNION,

    /**
     * @brief Points common to both operands.
     */
    INTERSECTION,

    /**
     * @brief First operand with the second removed.
     */
    A_NOT_B,

    /**
     * @brief Second operand with the first removed.
     */
    B_NOT_A,

    /**
     * @brief Points in exactly one operand.
     */
    XOR,
};

}

#endif
