/**
 * @file epoll-params.h
 * @brief Shared compatibility AArch64 eventpoll ioctl layout.
 */

#ifndef MINIOS_ABI_EPOLL_PARAMS_H
#define MINIOS_ABI_EPOLL_PARAMS_H

#include <stdint.h>

/**
 * @brief Compatibility eventpoll device polling parameters.
 */
struct epoll_params {
    /**
     * @brief Maximum busy polling interval in microseconds.
     */
    uint32_t busy_poll_usecs;

    /**
     * @brief Maximum work budget per polling pass.
     */
    uint16_t busy_poll_budget;

    /**
     * @brief Nonzero to prefer polling over interrupt delivery.
     */
    uint8_t prefer_busy_poll;

    /**
     * @brief ABI padding that callers must zero.
     */
    uint8_t __pad;
};

#define EPIOCSPARAMS 0x40088a01u
#define EPIOCGPARAMS 0x80088a02u

#endif
