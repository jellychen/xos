/**
 * @file termios.h
 * @brief POSIX serial line attributes and terminal group operations.
 */

#ifndef MINIOS_USER_TERMIOS_H
#define MINIOS_USER_TERMIOS_H

#include "user/include/features.h"
#include "user/include/sys/types.h"

typedef unsigned char cc_t;
typedef unsigned int  speed_t;
typedef unsigned int  tcflag_t;

#define NCCS 19
#define VINTR 0
#define VQUIT 1
#define VERASE 2
#define VKILL 3
#define VEOF 4
#define VTIME 5
#define VMIN 6
#define VSUSP 10
#define VEOL 11
#define VEOL2 16

#define ISTRIP 0000040
#define INLCR 0000100
#define IGNCR 0000200
#define ICRNL 0000400
#define OPOST 0000001
#define ONLCR 0000004
#define B115200 0010002
#define CS8 0000060
#define CREAD 0000200
#define ISIG 0000001
#define ICANON 0000002
#define ECHO 0000010
#define ECHOE 0000020
#define ECHOK 0000040
#define ECHONL 0000100
#define NOFLSH 0000200
#define TOSTOP 0000400
#define IEXTEN 0100000

#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
#define TCIFLUSH 0
#define TCOFLUSH 1
#define TCIOFLUSH 2

/**
 * @brief Native terminal modes. The attributes use the same layout as the kernel transfer.
 */
struct termios {
    /**
     * @brief Input modes.
     */
    tcflag_t c_iflag;

    /**
     * @brief Output modes.
     */
    tcflag_t c_oflag;

    /**
     * @brief Serial line controls.
     */
    tcflag_t c_cflag;

    /**
     * @brief Local line discipline options.
     */
    tcflag_t c_lflag;

    /**
     * @brief Selected line discipline.
     */
    cc_t c_line;

    /**
     * @brief Control characters and noncanonical read thresholds.
     */
    cc_t c_cc[NCCS];
};

MINIOS_POSIX_BEGIN

/**
 * @brief Retrieves the active terminal settings.
 * @param fd Open terminal descriptor.
 * @param attributes Writable settings output.
 * @return Zero or -1 with errno.
 */
int tcgetattr(int fd, struct termios* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Installs new terminal settings.
 * @param fd Open terminal descriptor.
 * @param action TCSANOW, TCSADRAIN or TCSAFLUSH.
 * @param attributes Borrowed settings.
 * @return Zero or -1 with errno.
 */
int tcsetattr(int fd, int action, const struct termios* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for already-written output to finish.
 * @param fd Open terminal descriptor.
 * @return Zero or -1 with errno.
 */
int tcdrain(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Discards pending input, output or both.
 * @param fd Open terminal descriptor.
 * @param selector TCIFLUSH, TCOFLUSH or TCIOFLUSH.
 * @return Zero or -1 with errno.
 */
int tcflush(int fd, int selector) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the session ID of the controlling terminal.
 * @param fd Open terminal descriptor.
 * @return Session ID or -1 with errno.
 */
pid_t tcgetsid(int fd) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
