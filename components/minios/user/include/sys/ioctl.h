/**
 * @file ioctl.h
 * @brief Terminal and pseudoterminal control requests.
 */

#ifndef MINIOS_USER_SYS_IOCTL_H
#define MINIOS_USER_SYS_IOCTL_H

#include "user/include/features.h"

#define TIOCSCTTY 0x540e
#define TIOCGPGRP 0x540f
#define TIOCSPGRP 0x5410
#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414
#define FIONREAD 0x541b
#define TIOCGSID 0x5429
#define TIOCGPTN 0x80045430
#define TIOCSPTLCK 0x40045431
#define TIOCGPTPEER 0x5441

/**
 * @brief Character and pixel dimensions of a terminal window.
 */
struct winsize {
    /**
     * @brief Rows of character cells.
     */
    unsigned short ws_row;

    /**
     * @brief Columns of character cells.
     */
    unsigned short ws_col;

    /**
     * @brief Display width in pixels, or zero when unspecified.
     */
    unsigned short ws_xpixel;

    /**
     * @brief Display height in pixels, or zero when unspecified.
     */
    unsigned short ws_ypixel;
};

/**
 * @brief Sends a terminal control request to a descriptor.
 * @param fd Terminal descriptor.
 * @param request Ioctl number. An additional argument depends on the request.
 * @return Request result or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int ioctl(int fd, unsigned long request, ...) MINIOS_POSIX_NOEXCEPT;

#endif
