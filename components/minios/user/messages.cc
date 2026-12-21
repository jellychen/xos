/**
 * @file messages.cc
 * @brief Static C locale descriptions for native errors and signals.
 */

#include "user/include/errno.h"
#include "user/include/signal.h"
#include "user/include/string.h"

namespace {

/**
 * @brief Maps an error without touching thread state or allocating storage.
 * @param number Native error code.
 * @return Immutable description or null for an unknown code.
 */
const char* ErrorText(int number) noexcept {
    switch (number) {
    case 0:               return "Success";
    case EPERM:           return "Operation not permitted";
    case ENOLCK:          return "No locks available";
    case ENOENT:          return "No such file or directory";
    case EINTR:           return "Interrupted system call";
    case EIO:             return "Input or output error";
    case E2BIG:           return "Argument list too long";
    case ENOEXEC:         return "Invalid executable format";
    case ESRCH:           return "No such process";
    case EBADF:           return "Bad file descriptor";
    case ECHILD:          return "No child processes";
    case EAGAIN:          return "Resource temporarily unavailable";
    case ENOMEM:          return "Cannot allocate memory";
    case EFAULT:          return "Bad address";
    case EBUSY:           return "Resource busy";
    case EEXIST:          return "File exists";
    case EXDEV:           return "Cross-device operation";
    case ENODEV:          return "No such device";
    case ENOTDIR:         return "Not a directory";
    case EISDIR:          return "Is a directory";
    case EINVAL:          return "Invalid argument";
    case EMFILE:          return "Too many open files";
    case ENOTTY:          return "Inappropriate operation for device";
    case EFBIG:           return "File too large";
    case ESPIPE:          return "Invalid seek";
    case EPIPE:           return "Broken pipe";
    case ERANGE:          return "Result out of range";
    case ENOSPC:          return "No space left on device";
    case EROFS:           return "Read-only file system";
    case EACCES:          return "Permission denied";
    case EDEADLK:         return "Resource deadlock avoided";
    case ENAMETOOLONG:    return "File name too long";
    case ENOSYS:          return "Function not implemented";
    case ENOTEMPTY:       return "Directory not empty";
    case ELOOP:           return "Too many symbolic links";
    case EDOM:            return "Argument outside domain";
    case EOVERFLOW:       return "Value too large for destination";
    case EILSEQ:          return "Invalid byte sequence";
    case EDESTADDRREQ:    return "Destination address required";
    case EMSGSIZE:        return "Message too large";
    case ENOPROTOOPT:     return "Protocol option unavailable";
    case ENOTSOCK:        return "Socket operation on non-socket";
    case EPROTONOSUPPORT: return "Protocol not supported";
    case ESOCKTNOSUPPORT: return "Socket type not supported";
    case ENOTSUP:         return "Operation not supported";
    case EAFNOSUPPORT:    return "Address family not supported";
    case ECANCELED:       return "Operation canceled";
    case EADDRINUSE:      return "Address already in use";
    case EADDRNOTAVAIL:   return "Address not available";
    case ENETUNREACH:     return "Network unreachable";
    case ECONNRESET:      return "Connection reset";
    case EISCONN:         return "Socket already connected";
    case ENOTCONN:        return "Socket not connected";
    case ETIMEDOUT:       return "Operation timed out";
    case ECONNREFUSED:    return "Connection refused";
    case EALREADY:        return "Operation already in progress";
    case EINPROGRESS:     return "Operation in progress";
    default:              return nullptr;
    }
}

/**
 * @brief Looks up a signal description without changing errno.
 * @param number Signal identifier.
 * @return Immutable description shared by readers.
 */
const char* SignalText(int number) noexcept {
    switch (number) {
    case SIGHUP:   return "Hangup";
    case SIGINT:   return "Interrupt";
    case SIGQUIT:  return "Quit";
    case SIGILL:   return "Illegal instruction";
    case SIGTRAP:  return "Trace trap";
    case SIGABRT:  return "Aborted";
    case SIGBUS:   return "Bus error";
    case SIGFPE:   return "Arithmetic exception";
    case SIGKILL:  return "Killed";
    case SIGUSR1:  return "User signal 1";
    case SIGSEGV:  return "Segmentation fault";
    case SIGUSR2:  return "User signal 2";
    case SIGPIPE:  return "Broken pipe";
    case SIGALRM:  return "Alarm expired";
    case SIGTERM:  return "Terminated";
    case SIGCHLD:  return "Child status changed";
    case SIGCONT:  return "Continued";
    case SIGSTOP:  return "Stopped";
    case SIGTSTP:  return "Terminal stop";
    case SIGTTIN:  return "Background terminal input";
    case SIGTTOU:  return "Background terminal output";
    case SIGURG:   return "Urgent data available";
    case SIGXCPU:  return "CPU time limit exceeded";
    case SIGXFSZ:  return "File size limit exceeded";
    case SIGWINCH: return "Terminal size changed";
    default:
        return number >= SIGRTMIN && number <= SIGRTMAX ? "Real-time signal" : "Unknown signal";
    }
}

}  // namespace

/**
 * @brief Looks up the C locale text for an error.
 * @param number Native error number.
 * @return Borrowed read-only description, including a fallback for unknown errors.
 */
extern "C" char* strerror(int number) noexcept {
    const char* message = ErrorText(number);
    if (!message) {
        errno   = EINVAL;
        message = "Unknown error";
    }
    return const_cast<char*>(message);
}

/**
 * @brief Copies an error description into caller-owned storage.
 * @param number Native error number.
 * @param buffer Writable output array.
 * @param capacity Available bytes including the terminator.
 * @return Zero on success, EINVAL for unknown errors or ERANGE for insufficient space.
 */
extern "C" int strerror_r(int number, char* buffer, size_t capacity) noexcept {
    const char* message = ErrorText(number);
    if (!message) {
        return EINVAL;
    }
    const size_t length = strlen(message);
    if (length >= capacity) {
        return ERANGE;
    }
    memcpy(buffer, message, length + 1);
    return 0;
}

/**
 * @brief Describes a native signal in the C locale.
 * @param number Signal number.
 * @return Borrowed read-only text, including a fallback for unknown signals.
 */
extern "C" char* strsignal(int number) noexcept {
    return const_cast<char*>(SignalText(number));
}
