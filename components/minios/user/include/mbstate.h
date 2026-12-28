/**
 * @file mbstate.h
 * @brief Caller-owned state for restartable character conversions.
 */

#ifndef MINIOS_USER_MBSTATE_H
#define MINIOS_USER_MBSTATE_H

#include <stdint.h>

/**
 * @brief One decoder prefix or one pending UTF-16 surrogate. Zero selects the initial state.
 */
typedef struct {
    /**
     * @brief Significant payload bits accumulated from the current UTF-8 prefix.
     */
    uint32_t scalar_;

    /**
     * @brief Pending low unit for decoding or high unit for encoding, zero when idle.
     */
    uint16_t surrogate_;

    /**
     * @brief Number of continuation bytes needed to finish this character.
     */
    uint8_t remaining_;

    /**
     * @brief Total length in bytes of the current multibyte character.
     */
    uint8_t length_;
} mbstate_t;

#endif
