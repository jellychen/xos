/**
 * @file lldiv-result.h
 * @brief Signed division result for long long operands.
 */

#ifndef MINIOS_USER_LLDIV_RESULT_H
#define MINIOS_USER_LLDIV_RESULT_H

/**
 * @brief Stores the signed result of lldiv in its native width.
 */
typedef struct {
    /**
     * @brief Integral quotient rounded toward zero.
     */
    long long quot;

    /**
     * @brief Remainder with the sign of the dividend when nonzero.
     */
    long long rem;
} lldiv_t;

#endif
