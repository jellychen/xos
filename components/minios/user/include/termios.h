/**
 * @file termios.h
 * @brief POSIX serial line attributes and terminal group operations.
 */

#ifndef MINIOS_USER_TERMIOS_H
#define MINIOS_USER_TERMIOS_H

#include "user/include/features.h"
#include "user/include/sys/types.h"

#include "user/include/sys/winsize.h"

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
#define VSTART 8
#define VSTOP 9
#define VSUSP 10
#define VEOL 11
#define VEOL2 16

#define IGNBRK 0000001
#define BRKINT 0000002
#define IGNPAR 0000004
#define PARMRK 0000010
#define INPCK 0000020
#define ISTRIP 0000040
#define INLCR 0000100
#define IGNCR 0000200
#define ICRNL 0000400
#define IXON 0002000
#define IXANY 0004000
#define IXOFF 0010000

#define OPOST 0000001
#define ONLCR 0000004
#define OCRNL 0000010
#define ONOCR 0000020
#define ONLRET 0000040
#define OFILL 0000100
#define OFDEL 0000200
#define NLDLY 0000400
#define NL0 0000000
#define NL1 0000400
#define CRDLY 0003000
#define CR0 0000000
#define CR1 0001000
#define CR2 0002000
#define CR3 0003000
#define TABDLY 0014000
#define TAB0 0000000
#define TAB1 0004000
#define TAB2 0010000
#define TAB3 0014000
#define BSDLY 0020000
#define BS0 0000000
#define BS1 0020000
#define VTDLY 0040000
#define VT0 0000000
#define VT1 0040000
#define FFDLY 0100000
#define FF0 0000000
#define FF1 0100000

#define B0 0000000
#define B50 0000001
#define B75 0000002
#define B110 0000003
#define B134 0000004
#define B150 0000005
#define B200 0000006
#define B300 0000007
#define B600 0000010
#define B1200 0000011
#define B1800 0000012
#define B2400 0000013
#define B4800 0000014
#define B9600 0000015
#define B19200 0000016
#define B38400 0000017
#define B57600 0010001
#define B115200 0010002

#define CSIZE 0000060
#define CS5 0000000
#define CS6 0000020
#define CS7 0000040
#define CS8 0000060
#define CSTOPB 0000100
#define CREAD 0000200
#define PARENB 0000400
#define PARODD 0001000
#define HUPCL 0002000
#define CLOCAL 0004000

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
#define TCOOFF 0
#define TCOON 1
#define TCIOFF 2
#define TCION 3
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
 * @brief Gets the input speed recorded in an attribute snapshot.
 * @param attributes Terminal settings.
 * @return Input speed, using the output speed for a linked input rate.
 */
speed_t cfgetispeed(const struct termios* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Gets the output speed recorded in an attribute snapshot.
 * @param attributes Terminal settings.
 * @return Output baud constant.
 */
speed_t cfgetospeed(const struct termios* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Updates only the input rate in the caller's copy.
 * @param attributes Writable terminal settings.
 * @param speed Baud constant or zero to follow the output rate.
 * @return Zero on success or -1 with EINVAL.
 */
int cfsetispeed(struct termios* attributes, speed_t speed) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Updates only the output rate in the caller's copy.
 * @param attributes Writable terminal settings.
 * @param speed Baud constant.
 * @return Zero on success or -1 with EINVAL.
 */
int cfsetospeed(struct termios* attributes, speed_t speed) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Suspends or resumes output or transmits a flow-control character.
 * @param fd Open terminal.
 * @param action TCOOFF, TCOON, TCIOFF or TCION.
 * @return Zero or -1 with errno.
 */
int tcflow(int fd, int action) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the terminal window dimensions.
 * @param fd Open terminal.
 * @param size Destination for the current dimensions.
 * @return Zero or -1 with errno.
 */
int tcgetwinsize(int fd, struct winsize* size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes terminal dimensions and signals the foreground group on change.
 * @param fd Open terminal.
 * @param size Dimensions to install.
 * @return Zero or -1 with errno.
 */
int tcsetwinsize(int fd, const struct winsize* size) MINIOS_POSIX_NOEXCEPT;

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
