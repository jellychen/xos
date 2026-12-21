/**
 * @file terminal.cc
 * @brief Native terminal operations shared by every full user ABI.
 */

#include "user/include/termios.h"

#include "abi/terminal.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/limits.h"
#include "user/include/stdlib.h"
#if MINIOS_MODULE_epoll && !defined(MINIOS_FOREGROUND_USER)
#include "user/include/sys/epoll.h"
#endif
#include "user/include/sys/ioctl.h"
#include "user/include/unistd.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "user/foreground-call.h"
#else
#include "arch/arm64/user-call.h"
#endif

#include <stdarg.h>

namespace {

using XOS::MiniOS::Abi::Syscall;
#if defined(MINIOS_FOREGROUND_USER)
constexpr auto Invoke = XOS::MiniOS::User::InvokeForeground;
#else
using XOS::MiniOS::User::Invoke;
#endif

using XOS::MiniOS::Abi::kBaudMask;
using XOS::MiniOS::Abi::kInputShift;

/**
 * @brief Converts a raw terminal syscall result to the native error convention.
 * @param value Zero, descriptor or negative errno.
 * @return Nonnegative result or -1 with errno.
 */
int PosixResult(intptr_t value) noexcept {
    if (value < 0) {
        errno = static_cast<int>(-value);
        return -1;
    }
    return static_cast<int>(value);
}

/**
 * @brief Validates the speed before modifying either baud field.
 * @param attributes Writable settings snapshot.
 * @param speed Requested rate.
 * @param shift Location of the requested field.
 * @return Zero or -1 with EINVAL and the original flags intact.
 */
int StoreSpeed(termios* attributes, speed_t speed, unsigned shift) noexcept {
    if (!XOS::MiniOS::Abi::ValidSpeed(speed)) {
        errno = EINVAL;
        return -1;
    }
    attributes->c_cflag = (attributes->c_cflag & ~(kBaudMask << shift)) | (speed << shift);
    return 0;
}

/**
 * @brief Formats a checked device number without touching a short destination.
 * @param id Device index or an unnumbered device tag.
 * @param buffer Destination path buffer.
 * @param size Available bytes including the terminator.
 * @return Zero or a positive error.
 */
int TerminalName(int id, char* buffer, size_t size) noexcept {
    using namespace XOS::MiniOS::Abi;
    if (!buffer) {
        return EINVAL;
    }
    const char* prefix = id == kSerialIdentity   ? "/dev/console"
                         : id == kMasterIdentity ? "/dev/ptmx"
                                                 : "/dev/pts/";
    size_t      length = 0;
    while (prefix[length]) {
        ++length;
    }
    char   digits[10];
    size_t count = 0;
    if (id >= 0) {
        auto number = static_cast<unsigned>(id);
        do {
            digits[count++] = static_cast<char>('0' + number % 10);
            number /= 10;
        } while (number);
    }
    if (size <= length + count) {
        return ERANGE;
    }
    __builtin_memcpy(buffer, prefix, length);
    while (count) {
        buffer[length++] = digits[--count];
    }
    buffer[length] = 0;
    return 0;
}

}  // namespace

/**
 * @brief Resolves a terminal descriptor into a caller-owned pathname.
 * @param fd Open terminal.
 * @param buffer Destination for a terminated path.
 * @param size Available bytes including the terminator.
 * @return Zero or an error number without changing errno.
 */
extern "C" int ttyname_r(int fd, char* buffer, size_t size) noexcept {
    int        id;
    const auto result = Invoke(
        Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTtyIdentity, reinterpret_cast<uintptr_t>(&id));
    return result < 0 ? static_cast<int>(-result) : TerminalName(id, buffer, size);
}

/**
 * @brief Returns the terminal device name in reusable storage.
 * @param fd Open terminal.
 * @return Terminal pathname or null with errno.
 */
extern "C" char* ttyname(int fd) noexcept {
    static char path[TTY_NAME_MAX];
    const int   error = ttyname_r(fd, path, sizeof(path));
    if (error) {
        errno = error;
        return nullptr;
    }
    return path;
}

/**
 * @brief Gets the input speed recorded in an attribute snapshot.
 * @param attributes Terminal settings.
 * @return Input speed, using the output speed for a linked input rate.
 */
extern "C" speed_t cfgetispeed(const struct termios* attributes) noexcept {
    const auto speed = (attributes->c_cflag >> kInputShift) & kBaudMask;
    return speed ? speed : cfgetospeed(attributes);
}

/**
 * @brief Gets the output speed recorded in an attribute snapshot.
 * @param attributes Terminal settings.
 * @return Output baud constant.
 */
extern "C" speed_t cfgetospeed(const struct termios* attributes) noexcept {
    return attributes->c_cflag & kBaudMask;
}

/**
 * @brief Updates only the input rate in the caller's copy.
 * @param attributes Writable terminal settings.
 * @param speed Baud constant or zero to follow the output rate.
 * @return Zero on success or -1 with EINVAL.
 */
extern "C" int cfsetispeed(struct termios* attributes, speed_t speed) noexcept {
    return StoreSpeed(attributes, speed, kInputShift);
}

/**
 * @brief Updates only the output rate in the caller's copy.
 * @param attributes Writable terminal settings.
 * @param speed Baud constant.
 * @return Zero on success or -1 with EINVAL.
 */
extern "C" int cfsetospeed(struct termios* attributes, speed_t speed) noexcept {
    return StoreSpeed(attributes, speed, 0);
}

/**
 * @brief Suspends or resumes output or transmits a flow-control character.
 * @param fd Open terminal.
 * @param action TCOOFF, TCOON, TCIOFF or TCION.
 * @return Zero or -1 with errno.
 */
extern "C" int tcflow(int fd, int action) noexcept {
    return PosixResult(Invoke(Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTcFlow, action));
}

/**
 * @brief Reads the terminal window dimensions.
 * @param fd Open terminal.
 * @param size Destination for the current dimensions.
 * @return Zero or -1 with errno.
 */
extern "C" int tcgetwinsize(int fd, struct winsize* size) noexcept {
    return PosixResult(Invoke(
        Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTtyGetSize, reinterpret_cast<uintptr_t>(size)));
}

/**
 * @brief Changes terminal dimensions and signals the foreground group on change.
 * @param fd Open terminal.
 * @param size Dimensions to install.
 * @return Zero or -1 with errno.
 */
extern "C" int tcsetwinsize(int fd, const struct winsize* size) noexcept {
    return PosixResult(Invoke(
        Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTtySetSize, reinterpret_cast<uintptr_t>(size)));
}

/**
 * @brief Sends a terminal control request to a descriptor.
 * @param fd Terminal descriptor.
 * @param request Ioctl number. An additional argument depends on the request.
 * @return Request result or -1 with errno set.
 */
extern "C" int ioctl(int fd, unsigned long request, ...) noexcept {
    using namespace XOS::MiniOS::Abi;
    uintptr_t value = 0;
    va_list   arguments;
    va_start(arguments, request);
    switch (request) {
#if MINIOS_MODULE_epoll && !defined(MINIOS_FOREGROUND_USER)
    case EPIOCSPARAMS:
    case EPIOCGPARAMS:
        value = reinterpret_cast<uintptr_t>(va_arg(arguments, struct epoll_params*));
        break;
#endif
    case kTtySetControlling:
    case kTtyPtyPeer:
    case kTcFlow:
    case kTcBreak:
    case kTcFlush:           value = static_cast<unsigned>(va_arg(arguments, int)); break;
    case kTcGet:
    case kTcSet:
    case kTcSetDrain:
    case kTcSetFlush:
        value = reinterpret_cast<uintptr_t>(va_arg(arguments, struct termios*));
        break;
    case kTtyGetSize:
    case kTtySetSize:
        value = reinterpret_cast<uintptr_t>(va_arg(arguments, struct winsize*));
        break;
    case kTtyGetGroup:
    case kTtySetGroup:
    case kTtyGetSession:
    case kTtyBytes:
    case kTtyPtyLock:    value = reinterpret_cast<uintptr_t>(va_arg(arguments, int*)); break;
    case kTtyPtyNumber:  value = reinterpret_cast<uintptr_t>(va_arg(arguments, unsigned*)); break;
    default:             break;
    }
    va_end(arguments);
    return static_cast<int>(PosixResult(Invoke(Syscall::TERMINAL, fd, request, value)));
}

#if MINIOS_MODULE_pty
/**
 * @brief Opens a fresh pseudoterminal master.
 * @param flags File status flags such as O_RDWR and O_NOCTTY.
 * @return Master descriptor or -1 with errno set.
 */
extern "C" int posix_openpt(int flags) noexcept {
    if ((flags & O_ACCMODE) != O_RDWR ||
        (flags & ~(O_RDWR | O_NOCTTY | O_CLOEXEC | O_CLOFORK | O_NONBLOCK))) {
        errno = EINVAL;
        return -1;
    }
    const int fd = open("/dev/ptmx", flags);
    if (fd < 0 && (errno == ENOSPC || errno == ENOMEM)) {
        errno = EAGAIN;
    }
    return fd;
}

/**
 * @brief Grants the owner read and write access and the group write access to the slave.
 * @param fd Master descriptor.
 * @return Zero or -1 with errno set.
 */
extern "C" int grantpt(int fd) noexcept {
    const auto result = Invoke(Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTtyGrant, 0);
    return PosixResult(result == -ENOTTY ? -EINVAL : result);
}

/**
 * @brief Unlocks a pseudoterminal slave so that it can be opened.
 * @param fd Master descriptor.
 * @return Zero or -1 with errno set.
 */
extern "C" int unlockpt(int fd) noexcept {
    int        locked = 0;
    const auto result = Invoke(
        Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTtyPtyLock, reinterpret_cast<uintptr_t>(&locked));
    return PosixResult(result == -ENOTTY ? -EINVAL : result);
}

/**
 * @brief Returns the pathname of the master descriptor's slave.
 * @param fd Master descriptor.
 * @param buffer Writable pathname buffer.
 * @param size Buffer bytes.
 * @return Zero or a positive errno value.
 */
extern "C" int ptsname_r(int fd, char* buffer, size_t size) noexcept {
    unsigned   number;
    const auto result = Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kTtyPtyNumber,
        reinterpret_cast<uintptr_t>(&number));
    return result < 0 ? static_cast<int>(-result)
                      : TerminalName(static_cast<int>(number), buffer, size);
}

/**
 * @brief Returns the slave pathname using storage valid until the next call.
 * @param fd Master descriptor.
 * @return Pathname or null with errno set.
 */
extern "C" char* ptsname(int fd) noexcept {
    static char path[TTY_NAME_MAX];
    const int   error = ptsname_r(fd, path, sizeof(path));
    if (error != 0) {
        errno = error;
        return nullptr;
    }

    return path;
}

#endif

static_assert(sizeof(termios) == sizeof(XOS::MiniOS::Abi::TerminalAttributes));

/**
 * @brief Reads the active line discipline settings.
 * @param fd Terminal descriptor.
 * @param attributes Destination settings buffer.
 * @return Zero or -1 with errno.
 */
extern "C" int tcgetattr(int fd, struct termios* attributes) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTcGet, reinterpret_cast<uintptr_t>(attributes))));
}

/**
 * @brief Writes the current terminal settings using the requested queue policy.
 * @param fd Terminal descriptor.
 * @param action POSIX attribute update mode.
 * @param attributes Borrowed settings buffer.
 * @return Zero or -1 with errno.
 */
extern "C" int tcsetattr(int fd, int action, const struct termios* attributes) noexcept {
    if (action < TCSANOW || action > TCSAFLUSH) {
        errno = EINVAL;
        return -1;
    }

    return static_cast<int>(PosixResult(Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kTcSet + action,
        reinterpret_cast<uintptr_t>(attributes))));
}

/**
 * @brief Waits for queued UART output to drain.
 * @param fd Terminal descriptor.
 * @return Zero or -1 with errno.
 */
extern "C" int tcdrain(int fd) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTcBreak, 1)));
}

/**
 * @brief Discards pending bytes in the selected direction.
 * @param fd Terminal descriptor.
 * @param selector POSIX input or output queue selector.
 * @return Zero or -1 with errno.
 */
extern "C" int tcflush(int fd, int selector) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTcFlush, selector)));
}

/**
 * @brief Tests terminal membership through an ordinary attribute query.
 * @param fd Candidate descriptor.
 * @return One for a terminal or zero with errno.
 */
extern "C" int isatty(int fd) noexcept {
    termios attributes;
    return tcgetattr(fd, &attributes) == 0;
}

/**
 * @brief Reads the terminal's foreground process group.
 * @param fd Controlling terminal descriptor.
 * @return Group ID or -1 with errno.
 */
extern "C" pid_t tcgetpgrp(int fd) noexcept {
    pid_t         group;
    const int64_t result = PosixResult(Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kControlGetGroup,
        reinterpret_cast<uintptr_t>(&group)));
    return result == 0 ? group : -1;
}

/**
 * @brief Changes the foreground process group.
 * @param fd Controlling terminal descriptor.
 * @param group New foreground group.
 * @return Zero or -1 with errno.
 */
extern "C" int tcsetpgrp(int fd, pid_t group) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kControlSetGroup,
        reinterpret_cast<uintptr_t>(&group))));
}

/**
 * @brief Reads the terminal's controlling session ID.
 * @param fd Controlling terminal descriptor.
 * @return Session ID or -1 with errno.
 */
extern "C" pid_t tcgetsid(int fd) noexcept {
    pid_t         session;
    const int64_t result = PosixResult(Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kControlGetSession,
        reinterpret_cast<uintptr_t>(&session)));
    return result == 0 ? session : -1;
}
