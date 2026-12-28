/**
 * @file ldiv-result.h
 * @brief Signed division result for long operands.
 */

#ifndef MINIOS_USER_LDIV_RESULT_H
#define MINIOS_USER_LDIV_RESULT_H

/**
 * @brief Stores the signed result of ldiv in its native width.
 */
typedef struct {
    /**
     * @brief Integral quotient rounded toward zero.
     */
    long quot;

    /**
     * @brief Remainder with the sign of the dividend when nonzero.
     */
    long rem;
} ldiv_t;

#endif
