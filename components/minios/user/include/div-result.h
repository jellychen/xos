/**
 * @file div-result.h
 * @brief Signed division result for int operands.
 */

#ifndef MINIOS_USER_DIV_RESULT_H
#define MINIOS_USER_DIV_RESULT_H

/**
 * @brief Stores the signed result of div in its native width.
 */
typedef struct {
    /**
     * @brief Integral quotient rounded toward zero.
     */
    int quot;

    /**
     * @brief Remainder with the sign of the dividend when nonzero.
     */
    int rem;
} div_t;

#endif
