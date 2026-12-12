/**
 * @file epoll-params.h
 * @brief Shared compatibility AArch64 eventpoll ioctl layout.
 */
#ifndef MINIOS_ABI_EPOLL_PARAMS_H
#define MINIOS_ABI_EPOLL_PARAMS_H

#include <stdint.h>

/** @brief Compatibility eventpoll device polling parameters. */
struct epoll_params {
    uint32_t busy_poll_usecs;
    uint16_t busy_poll_budget;
    uint8_t  prefer_busy_poll;
    uint8_t  __pad;
};

#define EPIOCSPARAMS 0x40088a01u
#define EPIOCGPARAMS 0x80088a02u

#endif
